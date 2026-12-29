/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SAM.
 *
 * Implements the SAM bridge over TCP and UDP: version negotiation,
 * session/subsession management, stream connect/accept/forward,
 * datagram and raw send/receive, destination generation and naming
 * lookups. A persistent bounded input buffer frames pipelined commands,
 * preserves split lines and SEND payloads across reads, and serialises
 * replies so protocol order is unchanged. Version-gated port fields and
 * bounded accept/session tracking keep the protocol replies compatible
 * and the peer-controlled state limited. Control connections are
 * admission-capped and carry a cancellable HELLO and inter-command
 * deadline; private-key and credential operands are never logged.
 *
 */

#include <string.h>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <future>
#include <optional>
#include <vector>
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "FS.h"
#include "PrivateLeaf.h"
#include "Modern.h"
#include "Base.h"
#include "Identity.h"
#include "Log.h"
#include "Destination.h"
#include "TunnelPool.h"
#include "ClientContext.h"
#include "util.h"
#include "SAM.h"
#include "I2CP.h"
#include "Crypto.h"

namespace i2p
{
namespace client
{
	std::shared_ptr<LocalClientAuth> LocalClientAuth::Load (Service service)
	{
		return ReadPrivateLeaf (service == Service::SAM ? "sam.auth" : "i2cp.auth", MaxBytes,
			[service] (std::string_view records) { return std::make_shared<LocalClientAuth> (service, records); });
	}

	std::shared_ptr<LocalClientTLS> LocalClientTLS::Load (Service service)
	{
		return ReadPrivateLeaf (service == Service::SAM ? "sam.crt" : "i2cp.crt", 65536,
			[service] (std::string_view chain)
			{
				return ReadPrivateLeaf (service == Service::SAM ? "sam.key" : "i2cp.key", 16384,
					[service, chain] (std::string_view key)
					{ return std::make_shared<LocalClientTLS> (service, chain, key); });
			});
	}

	LocalClientTLS::LocalClientTLS (Service service, std::string_view chain, std::string_view key)
		: m_Service (service)
	{
		Configure (m_Context, chain, key);
	}

	void LocalClientTLS::Configure (boost::asio::ssl::context & listener, std::string_view chain, std::string_view key)
	{
		using Context = boost::asio::ssl::context;
		auto * ctx = listener.native_handle ();
		if (SSL_CTX_set_min_proto_version (ctx, TLS1_2_VERSION) != 1)
			throw std::runtime_error ("Cannot require listener TLS 1.2");
		listener.set_password_callback ([] (std::size_t, Context::password_purpose) { return std::string { }; });
		boost::system::error_code ec;
		listener.use_certificate_chain (boost::asio::buffer (chain.data (), chain.size ()), ec);
		if (!ec) listener.use_private_key (boost::asio::buffer (key.data (), key.size ()), Context::pem, ec);
		const auto * cert = SSL_CTX_get0_certificate (ctx);
		if (ec || SSL_CTX_check_private_key (ctx) != 1 || !cert
			|| !i2p::crypto::X509TimeWindow (X509_get0_notBefore (cert), X509_get0_notAfter (cert)))
			throw std::runtime_error ("Invalid listener TLS certificate or key");
	}

	bool LocalClientTLS::ValidNow ()
	{
		const auto * cert = SSL_CTX_get0_certificate (m_Context.native_handle ());
		return cert && i2p::crypto::X509TimeWindow (X509_get0_notBefore (cert), X509_get0_notAfter (cert));
	}

	bool ParseSAMPrivateDestination (std::string_view encoded, i2p::data::PrivateKeys & keys)
	{
		keys = i2p::data::PrivateKeys ();
		if (encoded.empty () || encoded.size () % 4 != 0) return false;
		std::vector<uint8_t> buf (encoded.size () / 4 * 3);
		auto cleanse = i2p::modern::ScopeExit (
			[&buf] ()
			{
				if (!buf.empty ()) OPENSSL_cleanse (buf.data (), buf.size ());
			});
		const size_t len = i2p::data::Base64ToByteStream (encoded, buf.data (), buf.size ());
		if (!len) return false;
		const size_t consumed = keys.FromBuffer (buf.data (), len);
		if (consumed != len)
		{
			keys = i2p::data::PrivateKeys ();
			return false;
		}
		return true;
	}

	bool ParseSAMDestinationIdentity (std::string_view encoded, i2p::data::IdentityEx & identity)
	{
		identity = i2p::data::IdentityEx ();
		if (encoded.empty () || encoded.size () % 4 != 0) return false;
		std::vector<uint8_t> buf (encoded.size () / 4 * 3);
		auto cleanse = i2p::modern::ScopeExit (
			[&buf] ()
			{
				if (!buf.empty ()) OPENSSL_cleanse (buf.data (), buf.size ());
			});
		const size_t len = i2p::data::Base64ToByteStream (encoded, buf.data (), buf.size ());
		if (!len) return false;
		const size_t consumed = identity.FromBuffer (buf.data (), len);
		if (consumed != len)
		{
			identity = i2p::data::IdentityEx ();
			return false;
		}
		return true;
	}

	bool ResolveSAMBlindedAuthSecret (const i2p::data::BlindedPublicKey & blinded, std::vector<uint8_t> & secret)
	{
		secret.clear ();
		I2CPBlindingInfo info;
		if (FindI2CPBlindingInfoByBlindedKey (blinded, info))
		{
			auto resolved = GetI2CPBlindingAuthSecret (info);
			if (resolved.size () == 32) secret = std::move (resolved);
		}
		// A public blinded LeaseSet needs no client-auth material. When the
		// b33 advertises client authentication, fail closed instead of
		// issuing a request that cannot decrypt the reply.
		if (!blinded.RequiresClientAuth ()) return true;
		return secret.size () == 32;
	}

	bool ResolveSAMBlindedDestination (
		std::shared_ptr<const i2p::data::BlindedPublicKey> & blinded, std::vector<uint8_t> & secret)
	{
		secret.clear ();
		if (!blinded || !blinded->IsValid ()) return false;
		I2CPBlindingInfo info;
		if (FindI2CPBlindingInfoByBlindedKey (*blinded, info))
		{
			if (info.hasSecret && !info.secret.empty ())
			{
				auto rebound = blinded->WithSecret (info.secret);
				if (!rebound || !rebound->IsValid () || !rebound->HasSecret ()) return false;
				blinded = rebound;
			}
			else if (info.hasSecret && blinded->RequiresSecret ())
				return false;
			auto resolved = GetI2CPBlindingAuthSecret (info);
			if (resolved.size () == 32) secret = std::move (resolved);
		}
		if (blinded->RequiresSecret () && !blinded->HasSecret ()) return false;
		if (!blinded->RequiresClientAuth ()) return true;
		return secret.size () == 32;
	}

	namespace
	{
		bool ResolveSAMCryptoType (const i2p::util::Mapping & params, i2p::data::CryptoKeyType & type)
		{
			if (!params.Contains (SAM_PARAM_CRYPTO_TYPE)) return true;
			uint16_t value = 0;
			if (!ParseSAMNumber (params[SAM_PARAM_CRYPTO_TYPE], value)) return false;
			if (!i2p::crypto::GetCryptoPublicKeyLen (static_cast<i2p::data::CryptoKeyType> (value))) return false;
			type = static_cast<i2p::data::CryptoKeyType> (value);
			return true;
		}
	}

	SAMSocket::SAMSocket (SAMBridge & owner)
		: m_Owner (owner)
		, m_Socket (owner.GetService ())
		, m_Timer (m_Owner.GetService ())
		, m_ControlDeadline (m_Owner.GetService ())
		, m_ProbeTimer (m_Owner.GetService ())
		, m_BufferOffset (0)
		, m_InputSize (0)
		, m_IsWriting (false)
		, m_SocketType (SAMSocketType::eSAMSocketTypeUnknown)
		, m_IsSilent (false)
		, m_IsAccepting (false)
		, m_IsReceiving (false)
		, m_Version (MIN_SAM_VERSION)
		, m_ConnectAttempts (0)
		, m_ConnectFromPort (0)
		, m_ConnectToPort (0)
	{
	}

	SAMSocket::~SAMSocket ()
	{
		OPENSSL_cleanse (m_InputBuffer, sizeof (m_InputBuffer));
		m_Stream = nullptr;
		// Terminate() normally released the slot; a socket dropped without it
		// (io_context already stopped) must not leak the admission count.
		ReleaseControlConnection ();
	}

	void SAMSocket::Terminate (const char *)
	{
		// Terminate is idempotent and may be re-entered by CloseSession() ->
		// CloseStreams() -> Terminate() for the same socket.
		const auto previousType = m_SocketType.load ();
		if (previousType == SAMSocketType::eSAMSocketTypeTerminated) return;
		m_SocketType = SAMSocketType::eSAMSocketTypeTerminated;
		ResetAllDatagramReceivers ();
		CancelControlDeadline ();
		++m_ProbeGeneration;
		++m_ForwardGeneration;
		m_ProbeTimer.cancel ();
		m_Timer.cancel ();
		if (m_ForwardResolver)
		{
			m_ForwardResolver->cancel ();
			m_ForwardResolver.reset ();
		}
		ReleaseControlConnection ();
		m_Wire.CancelWrite ();

		// Revoke only the registrations this socket installed. A token
		// that was already replaced belongs to a live successor and
		// must stay untouched even when the session was erased first.
		auto armedToken = m_ArmedAcceptorToken;
		auto armedDestination = m_ArmedAcceptorDestination.lock ();
		m_ArmedAcceptorToken = 0;
		m_ArmedAcceptorDestination.reset ();
		if (armedToken && armedDestination) armedDestination->RemoveAcceptor (armedToken);
		auto forwardToken = m_ForwardAcceptorToken;
		auto forwardDestination = m_ForwardAcceptorDestination.lock ();
		m_ForwardAcceptorToken = 0;
		m_ForwardAcceptorDestination.reset ();
		if (forwardToken && forwardDestination) forwardDestination->RemoveAcceptor (forwardToken);

		if (m_Stream)
		{
			m_Stream->AsyncClose ();
			m_Stream = nullptr;
		}
		switch (previousType)
		{
		case SAMSocketType::eSAMSocketTypeSession: m_Owner.CloseSession (m_ID, m_Principal.load ()); break;
		case SAMSocketType::eSAMSocketTypeStream: break;
		case SAMSocketType::eSAMSocketTypeAcceptor:
		case SAMSocketType::eSAMSocketTypeForward:
		{
			auto session = m_Owner.FindSession (m_ID, m_Principal.load ());
			if (session)
			{
				const bool wasArmed = m_IsAccepting;
				m_IsAccepting = false;
				session->RemoveAccept (shared_from_this ());
				if (previousType == SAMSocketType::eSAMSocketTypeForward) session->RemoveForwardAcceptor (m_ListenPort);
				// The exact registration was revoked above by
				// token, so no destination-wide reset can clear a
				// successor's acceptor or admission policy.
				// Only the socket that actually owned the armed
				// acceptor may re-arm the next queued ACCEPT on
				// that port. Terminating a merely queued socket
				// must not arm a second acceptor while the current
				// one is still live.
				if (wasArmed) RearmQueuedAccept (m_ListenPort);
			}
			else
				m_IsAccepting = false;
			break;
		}
		default:;
		}
		m_WriteQueue.clear ();
		m_IsWriting = false;
		if (m_Socket.is_open ())
		{
			boost::system::error_code ec;
			m_Socket.shutdown (boost::asio::ip::tcp::socket::shutdown_both, ec);
			m_Socket.close (ec);
		}
		m_Owner.RemoveSocket (shared_from_this ());
	}

	void SAMSocket::TrackDatagramReceiver (
		std::string_view sessionID, i2p::datagram::DatagramDestination::ReceiverRegistration registration)
	{
		m_DatagramReceivers[std::string (sessionID)].push_back (std::move (registration));
	}

	void SAMSocket::ResetDatagramReceivers (std::string_view sessionID)
	{
		auto it = m_DatagramReceivers.find (sessionID);
		if (it == m_DatagramReceivers.end ()) return;
		auto registrations = std::move (it->second);
		m_DatagramReceivers.erase (it);
		for (const auto & registration : registrations) registration.Reset ();
	}

	void SAMSocket::ResetAllDatagramReceivers ()
	{
		auto registrations = std::move (m_DatagramReceivers);
		m_DatagramReceivers.clear ();
		for (const auto & entry : registrations)
			for (const auto & registration : entry.second) registration.Reset ();
	}

	void SAMSocket::ReceiveHandshake ()
	{
		m_HandshakeDeadline = std::chrono::steady_clock::now () + std::chrono::seconds (SAM_CONTROL_HELLO_TIMEOUT);
		if (m_Owner.m_TLS)
		{
			if (!m_Owner.m_TLS->ValidNow ()) return Terminate ("Invalid TLS certificate");
			ArmControlDeadline (SAM_CONTROL_HELLO_TIMEOUT, "TLS timeout");
			m_Wire.Handshake (m_Socket, *m_Owner.m_TLS,
				[s = shared_from_this ()] (const boost::system::error_code & ec)
				{
					if (s->m_SocketType == SAMSocketType::eSAMSocketTypeTerminated) return;
					if (ec || s->m_Owner.m_Stopping.load ()) return s->Terminate ("TLS failed");
					s->Receive ();
				});
			return;
		}
		// The HELLO line is framed from the same bounded control input as the
		// commands that may be pipelined behind it in the same read.
		Receive ();
	}

	void SAMSocket::ArmControlDeadline (int seconds, const char * reason)
	{
		if (!m_Socket.is_open ()) return;
		m_ControlDeadlineReason = reason;
		if (!m_IsHandshakeDone)
			m_ControlDeadline.expires_at (m_HandshakeDeadline);
		else
			m_ControlDeadline.expires_after (std::chrono::seconds (seconds));
		m_ControlDeadline.async_wait (
			[s = shared_from_this (), generation = ++m_DeadlineGeneration] (const boost::system::error_code & ec)
			{
				if (generation == s->m_DeadlineGeneration) s->HandleControlDeadline (ec);
			});
	}

	void SAMSocket::CancelControlDeadline ()
	{
		// cancel() only aborts the wait; the handler still runs and returns
		// on the aborted error code, so a closed/reused timer cannot fire.
		// Use non-deprecated cancel() across the supported Boost range;
		// newer versions remove the timer's error-code overload.
		++m_DeadlineGeneration;
		m_ControlDeadline.cancel ();
	}

	void SAMSocket::HandleControlDeadline (const boost::system::error_code & ecode)
	{
		if (ecode == boost::asio::error::operation_aborted) return;
		if (m_SocketType == SAMSocketType::eSAMSocketTypeTerminated) return;
		LogPrint (eLogInfo, "SAM: Control connection closed: ", m_ControlDeadlineReason ? m_ControlDeadlineReason : "");
		Terminate (m_ControlDeadlineReason);
	}

	void SAMSocket::ArmSessionProbe ()
	{
		if (!SAMSessionProbe::Enabled (m_Owner.m_PingInterval, m_Version, m_SocketType)) return;
		if (m_Probe.expected.empty ())
			m_ProbeTimer.expires_after (std::chrono::seconds (m_Owner.m_PingInterval));
		else
			m_ProbeTimer.expires_at (m_Probe.expires);
		m_ProbeTimer.async_wait (
			[weak = weak_from_this (), generation = ++m_ProbeGeneration] (const boost::system::error_code & ec)
			{
				if (ec) return;
				if (auto socket = weak.lock ()) socket->HandleSessionProbe (generation);
			});
	}

	void SAMSocket::HandleSessionProbe (uint64_t generation)
	{
		if (generation != m_ProbeGeneration || m_Owner.m_Stopping.load ()
			|| !SAMSessionProbe::Enabled (m_Owner.m_PingInterval, m_Version, m_SocketType))
			return;
		if (!m_Probe.expected.empty ()) return Terminate ("SAM: PONG timeout");
		// Probe only between complete frames, on a dedicated SESSION
		// socket. An idle control read is expected while waiting for the
		// next command; only a partial frame, a deferred command/reply or an
		// active write suppresses the probe.
		if (m_InputSize || m_IsCommandPending || m_IsReplyQueued) return;
		if (m_IsWriting) return ArmSessionProbe ();
		if (!m_Probe.Begin (SAMSessionProbe::Clock::now () + std::chrono::seconds (m_Owner.m_PingInterval))) return;
		ArmSessionProbe ();
		const auto ping = "PING " + m_Probe.expected + "\n";
		QueueI2PData (reinterpret_cast<const uint8_t *> (ping.data ()), ping.size ());
	}

	void SAMSocket::ReleaseControlConnection ()
	{
		// Exactly once per admitted socket, whatever terminates it. The
		// counter is shared, so a socket that outlives the bridge stays safe.
		if (!m_IsControlConnectionCounted.exchange (false)) return;
		if (m_ControlConnectionCounter) m_ControlConnectionCounter->fetch_sub (1);
	}

	bool SAMSocket::GetCommandParams (std::string_view buf, i2p::util::Mapping & params)
	{
		auto parsed = ParseSAMParams (buf);
		params = std::move (parsed.values);
		if (!parsed.duplicate && !parsed.malformed && !parsed.malformedQuote) return true;
		// SAMv3Handler lets SAMUtils.parseParams() throw, answers with a
		// SESSION STATUS I2P_ERROR (never echoing the operand) and then
		// closes the control connection.
		LogPrint (eLogError, "SAM: Invalid parameter list in command");
		SendSessionI2PError (parsed.duplicate ? "Duplicate parameter" : "Malformed parameter", true);
		return false;
	}

	static std::string CreateVersion (int ver)
	{
		auto d = std::div (ver, 10);
		return std::to_string (d.quot) + "." + std::to_string (d.rem);
	}

	static bool ParseSAMPort (const i2p::util::Mapping & params, std::string_view name, uint16_t & value)
	{
		if (!params.Contains (name)) return true; // absent, keep default
		return ParseSAMNumber (params[name], value);
	}

	static bool ParseSAMProtocol (const i2p::util::Mapping & params, std::string_view name, uint8_t & value)
	{
		if (!params.Contains (name)) return true; // absent, keep default
		return ParseSAMNumber (params[name], value);
	}

	namespace
	{
		std::string_view SkipSpaces (std::string_view str)
		{
			while (!str.empty () && str.front () == ' ') str.remove_prefix (1);
			return str;
		}

		bool NextToken (std::string_view & str, std::string_view & token)
		{
			str = SkipSpaces (str);
			if (str.empty ()) return false;
			auto pos = str.find (' ');
			if (pos == std::string_view::npos)
			{
				token = str;
				str = { };
			}
			else
			{
				token = str.substr (0, pos);
				str = str.substr (pos);
			}
			return !token.empty ();
		}

		bool IsSAMVersionToken (std::string_view token)
		{
			// SAMv3DatagramServer only accepts first-line versions beginning
			// with "3."; accept exactly that prefix here.
			return token.size () >= 2 && token[0] == '3' && token[1] == '.';
		}
	} // namespace

	bool ParseSAMDatagramHeader (std::string_view line, SAMDatagramHeader & header)
	{
		header = { };
		std::string_view rest = line;
		std::string_view first;
		if (!NextToken (rest, first)) return false;
		if (IsSAMVersionToken (first))
		{
			header.version = first;
			if (!NextToken (rest, header.sessionID)) return false;
		}
		else
			header.sessionID = first;
		if (!NextToken (rest, header.destination)) return false;
		header.options = SkipSpaces (rest);
		return true;
	}

	bool ParseSAMUDPFrame (std::string_view packet, SAMDatagramHeader & header, std::string_view & payload)
	{
		header = { };
		payload = { };
		if (packet.size () > SAM_UDP_PACKET_LIMIT) return false;
		const auto lf = packet.substr (0, SAM_UDP_HEADER_LIMIT).find ('\n');
		if (lf == packet.npos || packet.size () - lf - 1 > SAM_RAW_SEND_MAX_SIZE) return false;
		const auto line = packet.substr (0, lf);
		SAMDatagramHeader parsed;
		if (line.find ('\0') != line.npos || !ParseSAMDatagramHeader (line, parsed)) return false;
		header = parsed;
		payload = packet.substr (lf + 1);
		return true;
	}

	namespace
	{
		bool ApplyDelivery (const i2p::util::Mapping & params, bool udp, SAMDeliveryOptions & settings)
		{
			// Match SendMessageOptions.valToCode: round the first
			// positive value up and subsequent values down.
			auto parseTags = [&params] (std::string_view key, const auto & table, uint16_t & out)
			{
				const auto * raw = FindSAMOption (params, key);
				if (!raw) return true;
				uint32_t value = 0;
				if (!ParseSAMNumber (*raw, value) || value > 0x7fffffffU) return false;
				out = value ? table[1] : 0;
				for (const auto count : table)
					if (count <= value && count > out) out = count;
				return true;
			};
			auto candidate = settings;
			if (!parseTags (udp ? "SEND_TAGS" : "crypto.tagsToSend", I2CPSendPolicy::TagCounts, candidate.garlic.tags)
				|| !parseTags (udp ? "TAG_THRESHOLD" : "crypto.lowTagThreshold", I2CPSendPolicy::TagThresholds,
					candidate.garlic.threshold))
				return false;
			const auto timeout = udp ? "EXPIRES" : "clientMessageTimeout";
			if (const auto * raw = FindSAMOption (params, timeout))
			{
				uint32_t value = 0;
				if (!ParseSAMNumber (*raw, value) || value > 0x7fffffffU) return false;
				candidate.timeoutMillis = udp ? uint64_t (value) * 1000 : value;
			}
			const auto bundle = udp ? "SEND_LEASESET" : "shouldBundleReplyInfo";
			if (const auto * raw = FindSAMOption (params, bundle))
			{
				if (SAMCommandEquals (*raw, SAM_VALUE_FALSE))
					candidate.garlic.bundleLeaseSet = false;
				else if (SAMCommandEquals (*raw, SAM_VALUE_TRUE))
				{
					// An explicit session privacy restriction cannot be
					// re-enabled by a per-datagram override.
					if (settings.garlic.bundleLeaseSet) candidate.garlic.bundleLeaseSet = true;
				}
				else
					return false;
			}
			settings = candidate;
			return true;
		}
	}

	bool SAMDeliveryOptions::ApplyDefaults (const i2p::util::Mapping & params)
	{
		return ApplyDelivery (params, false, *this);
	}

	i2p::datagram::DatagramDelivery SAMDeliveryOptions::ForSend (Clock::time_point now) const
	{
		return { I2CPSendPolicy::FromEpoch (timeoutMillis, 0, now).limit, garlic };
	}

	bool ResolveSAMDatagramOptions (std::string_view options, bool raw, uint16_t & fromPort, uint16_t & toPort,
		uint8_t & protocol, SAMDeliveryOptions & delivery)
	{
		if (options.empty ()) return true;
		const auto parsed = ParseSAMParams (options);
		auto from = fromPort;
		auto to = toPort;
		auto proto = protocol;
		if (parsed.duplicate || parsed.malformed || parsed.malformedQuote
			|| !ParseSAMPort (parsed.values, SAM_PARAM_FROM_PORT, from)
			|| !ParseSAMPort (parsed.values, SAM_PARAM_TO_PORT, to)
			|| !ParseSAMProtocol (parsed.values, SAM_PARAM_PROTOCOL, proto)
			|| !ApplyDelivery (parsed.values, true, delivery))
			return false;
		fromPort = from;
		toPort = to;
		if (raw) protocol = proto;
		return true;
	}

	void SAMSocket::ConsumeInput (size_t len)
	{
		if (len >= m_InputSize)
		{
			OPENSSL_cleanse (m_InputBuffer, m_InputSize);
			m_InputSize = 0;
			return;
		}
		memmove (m_InputBuffer, m_InputBuffer + len, m_InputSize - len);
		m_InputSize -= len;
		OPENSSL_cleanse (m_InputBuffer + m_InputSize, len);
	}

	size_t SAMSocket::GetSAMSendLimit () const
	{
		// SAMv1Handler.checkDatagramSize()/checkSize(): a DATAGRAM SEND frame
		// carries at most 31744 bytes, a RAW SEND frame 32768. 0 tells the
		// framer that this socket has no SEND-capable session, so the line is
		// handed to the handler immediately instead of waiting for a payload
		// the client may never send.
		auto session = m_Owner.FindSession (m_ID, m_Principal.load ());
		if (session && session->Type == SAMSessionType::eSAMSessionTypeRaw) return SAM_RAW_SEND_MAX_SIZE;
		if (session && session->Type == SAMSessionType::eSAMSessionTypeDatagram) return SAM_DATAGRAM_SEND_MAX_SIZE;
		return 0;
	}

	// Parses HELLO credentials with the shared parameter grammar (quoted
	// values, escapes, duplicate refusal) while keeping only MIN/MAX in the
	// negotiation line. Credential operands never reach a log record.
	static LocalClientAuth::Principal AuthenticateHello (
		LocalClientAuth & auth, std::string_view input, std::string & negotiation)
	{
		auto tokens = ParseSAMCommandTokens (input);
		if (!SAMCommandEquals (tokens.first, "HELLO") || !SAMCommandEquals (tokens.second, "VERSION"))
			return auth.Verify ({ }, { });
		const auto parsed = ParseSAMParams (tokens.params);
		if (parsed.duplicate || parsed.malformed || parsed.malformedQuote) return auth.Verify ({ }, { });
		negotiation = "HELLO VERSION";
		std::string_view user, password;
		bool seenUser = false, seenPassword = false;
		for (const auto & [rawKey, value] : parsed.values.GetOptions ())
		{
			if (rawKey == "USER" && !seenUser)
			{
				user = value;
				seenUser = true;
			}
			else if (rawKey == "PASSWORD" && !seenPassword)
			{
				password = value;
				seenPassword = true;
			}
			else if ((rawKey == "MIN" || rawKey == "MAX") && !value.empty ()
				&& value.find_first_not_of ("0123456789.*") == std::string::npos)
				negotiation.append (" ").append (rawKey).append ("=").append (value);
			else
				return auth.Verify ({ }, { });
		}
		return auth.Verify (user, password);
	}

	void SAMSocket::ProcessHandshakeLine (std::string_view line)
	{
		// The HELLO line can carry SAM credentials (AUTH/USER/PASSWORD style
		// clients) and is therefore never logged: only the negotiated version
		// and the outcome are.
		if (line.size () >= SAM_SOCKET_BUFFER_SIZE)
		{
			SendReplyWithMessage (SAM_HANDSHAKE_I2P_ERROR_MESSAGE, "HELLO line too long", true);
			return;
		}
		std::string negotiation;
		if (m_Owner.m_Auth)
		{
			m_Principal.store (AuthenticateHello (*m_Owner.m_Auth, line, negotiation));
			if (!m_Principal.load ())
			{
				SendReplyWithMessage (SAM_HANDSHAKE_I2P_ERROR_MESSAGE, "Authorization failed", true);
				return;
			}
			line = negotiation;
		}
		int selected = MIN_SAM_VERSION;
		const auto result = NegotiateSAMHandshake (line, selected);
		if (result == SAMHandshakeResult::eSAMHandshakeInvalid)
		{
			LogPrint (eLogError, "SAM: Malformed handshake");
			SendReplyWithMessage (SAM_HANDSHAKE_I2P_ERROR_MESSAGE, "Malformed HELLO VERSION", true);
			return;
		}
		if (result == SAMHandshakeResult::eSAMHandshakeNoVersion)
		{
			LogPrint (eLogError, "SAM: Handshake version mismatch");
			SendMessageReply (SAM_HANDSHAKE_NOVERSION, true);
			return;
		}
		m_Version = selected;
		m_IsHandshakeDone = true;
		LogPrint (eLogInfo, "SAM: Handshake done, version ", CreateVersion (m_Version));
		// The HELLO deadline is replaced by the inter-command deadline as
		// soon as the next control read starts.
		SendReplyWithMessage (SAM_HANDSHAKE_REPLY, CreateVersion (m_Version), false);
	}

	void SAMSocket::ContinueProcessing ()
	{
		if (m_SocketType == SAMSocketType::eSAMSocketTypeStream)
		{
			// Stream mode forwards every further client byte to the I2P stream.
			Receive ();
			return;
		}
		if (m_SocketType == SAMSocketType::eSAMSocketTypeForward)
		{
			// A forwarder stays idle for commands, but closing its control
			// connection must release the armed acceptor and session count.
			ReceiveForwardMonitor ();
			return;
		}
		ProcessBufferedCommands ();
	}

	void SAMSocket::ProcessBufferedCommands ()
	{
		if (m_IsDispatching)
		{
			m_IsContinueRequested = true;
			return;
		}
		m_IsDispatching = true;
		for (;;)
		{
			m_IsContinueRequested = false;
			while (ProcessOneBufferedFrame ())
			{
			}
			if (!m_IsContinueRequested) break;
		}
		m_IsDispatching = false;
	}

	bool SAMSocket::ProcessOneBufferedFrame ()
	{
		// A queued reply or a command awaiting an asynchronous reply keeps
		// protocol order: later commands must not produce replies first.
		if (m_IsReplyQueued || m_IsCommandPending) return false;
		// Only a control socket (before or after SESSION CREATE) parses
		// commands. Acceptors and forwarders stay idle until a stream
		// arrives.
		if (m_SocketType != SAMSocketType::eSAMSocketTypeUnknown
			&& m_SocketType != SAMSocketType::eSAMSocketTypeSession)
			return false;

		SAMFrame frame;
		auto status = GetSAMNextFrame ({ m_InputBuffer, m_InputSize }, GetSAMSendLimit (), frame);
		if (status == SAMFrameStatus::eSAMFrameNeedMore)
		{
			Receive ();
			return false;
		}
		if (status == SAMFrameStatus::eSAMFrameTooLong)
		{
			LogPrint (eLogError, "SAM: Command frame exceeds the control buffer ", m_InputSize);
			Terminate ("SAM: command frame too long");
			return false;
		}

		std::string_view line (m_InputBuffer, frame.lineLength);
		line.remove_suffix (1); // '\n'
		if (!line.empty () && line.back () == '\r') line.remove_suffix (1);
		std::string normalizedLine;
		if (line.find ('\r') != std::string_view::npos)
		{
			normalizedLine.assign (line);
			std::erase (normalizedLine, '\r');
			line = normalizedLine;
		}

		if (!SAMCanDispatchCommands (m_IsHandshakeDone))
		{
			ProcessHandshakeLine (line);
			ConsumeInput (frame.lineLength);
			return false; // the HELLO REPLY must precede every command reply
		}

		ProcessControlLine (line, frame.lineLength);
		return !m_IsReplyQueued && !m_IsCommandPending && m_SocketType != SAMSocketType::eSAMSocketTypeTerminated
			&& m_SocketType != SAMSocketType::eSAMSocketTypeStream;
	}

	void SAMSocket::ProcessControlLine (std::string_view line, size_t lineLength)
	{
		while (!line.empty () && IsSAMFieldSeparator (line.front ())) line.remove_prefix (1);
		if (line.empty ())
		{
			// SAMv3Handler ignores empty lines.
			ConsumeInput (lineLength);
			return;
		}

		const auto tokens = ParseSAMCommandTokens (line);
		if (m_Owner.RequiresAuthentication () && SAMCommandEquals (tokens.first, "HELLO"))
		{
			ConsumeInput (lineLength);
			SendReplyWithMessage (SAM_HANDSHAKE_I2P_ERROR_MESSAGE, "Unexpected HELLO", true);
			return;
		}
		std::string_view argument;
		auto control = ParseSAMControlCommand (line, argument);
		if (control != SAMControlCommand::eSAMControlCommandNone)
		{
			auto reply = MakeSAMControlReply (control, tokens.first, argument);
			// Log only the operation: command operands can carry credentials.
			ComponentEvent (DiagnosticComponent::SAM, eLogDebug, "SAM: Control command received");
			// The argument borrows the input that ConsumeInput clears.
			if (control == SAMControlCommand::eSAMControlCommandPong
				&& m_Probe.Accept (argument, SAMSessionProbe::Clock::now ()))
			{
				++m_ProbeGeneration;
				m_ProbeTimer.cancel ();
			}
			ConsumeInput (lineLength);
			switch (control)
			{
			case SAMControlCommand::eSAMControlCommandPong: return; // answer to our PING
			case SAMControlCommand::eSAMControlCommandQuit:
			case SAMControlCommand::eSAMControlCommandStop:
			case SAMControlCommand::eSAMControlCommandExit:
				LogPrint (eLogInfo, "SAM: Client requested shutdown");
				SendMessageReply (reply, true);
				return;
			case SAMControlCommand::eSAMControlCommandPing:
			case SAMControlCommand::eSAMControlCommandHelp: SendMessageReply (reply, false); return;
			case SAMControlCommand::eSAMControlCommandAuth:
				// No application can edit operator credentials.
				LogPrint (eLogWarning, "SAM: AUTH is not supported");
				SendMessageReply (reply, false);
				return;
			case SAMControlCommand::eSAMControlCommandUnknown:
				LogPrint (eLogError, "SAM: Unknown command");
				SendMessageReply (reply, false);
				return;
			default: return;
			}
		}

		auto matches = [&tokens] (std::string_view expected)
		{
			auto separator = expected.find (' ');
			if (separator == std::string_view::npos) return false;
			return SAMCommandEquals (tokens.first, expected.substr (0, separator))
				&& SAMCommandEquals (tokens.second, expected.substr (separator + 1));
		};
		auto params = tokens.params;

		if (matches (SAM_SESSION_CREATE))
		{
			ProcessSessionCreate (params);
			ConsumeInput (lineLength);
		}
		else if (matches (SAM_STREAM_CONNECT))
		{
			// Bytes behind the command line are stream payload, as in
			// SAMv3Handler; copy them into the pre-connect buffer.
			ProcessStreamConnect (params, m_InputBuffer + lineLength, m_InputSize - lineLength);
			ConsumeInput (m_InputSize);
		}
		else if (matches (SAM_STREAM_ACCEPT))
		{
			ProcessStreamAccept (params);
			ConsumeInput (lineLength);
		}
		else if (matches (SAM_STREAM_FORWARD))
		{
			ProcessStreamForward (params);
			ConsumeInput (lineLength);
		}
		else if (matches (SAM_DEST_GENERATE))
		{
			ProcessDestGenerate (params);
			ConsumeInput (lineLength);
		}
		else if (matches (SAM_NAMING_LOOKUP))
		{
			ProcessNamingLookup (params);
			ConsumeInput (lineLength);
		}
		else if (matches (SAM_SESSION_ADD))
		{
			ProcessSessionAdd (params);
			ConsumeInput (lineLength);
		}
		else if (matches (SAM_SESSION_REMOVE))
		{
			ProcessSessionRemove (params);
			ConsumeInput (lineLength);
		}
		else if (matches (SAM_DATAGRAM_SEND) || matches (SAM_RAW_SEND))
		{
			size_t available = m_InputSize - lineLength;
			size_t consumed = ProcessDatagramSend (params, m_InputBuffer + lineLength, available);
			ConsumeInput (lineLength + consumed);
		}
		else
		{
			// The whole line is client input (see
			// MakeSAMUnexpectedMessageLogLine): it may carry DESTINATION
			// private keys or HELLO/AUTH credentials, so it is never logged.
			LogPrint (eLogError, MakeSAMUnexpectedMessageLogLine (line));
			auto reply = MakeSAMUnknownCommandReply (line);
			ConsumeInput (lineLength);
			// Unknown domains and missing subcommands keep the control
			// connection open, like Java SAMv3Handler.
			SendMessageReply (reply, false);
		}
	}

	bool SAMSocket::IsSession (std::string_view id, LocalClientAuth::Principal principal) const
	{
		std::lock_guard<std::mutex> l (m_IDMutex);
		return id == m_ID && principal == m_Principal.load ();
	}

	void SAMSocket::SetID (std::string_view id)
	{
		std::lock_guard<std::mutex> l (m_IDMutex);
		m_ID.assign (id);
	}

	void SAMSocket::SendMessageReply (std::string_view msg, bool close)
	{
		// The reply body may carry secret operands: SESSION STATUS RESULT=OK
		// contains DESTINATION=&lt;private keys&gt; and DEST REPLY contains
		// PRIV=. Log only the size and the close decision, never the bytes.
		LogPrint (eLogDebug, "SAMSocket::SendMessageReply, close=", close ? "true" : "false", ", bytes=", msg.size ());

		// The reply (or the decision not to send one) settles any deferred
		// command: further commands may now be parsed once the write is done.
		m_IsCommandPending = false;
		if ((!m_IsSilent || m_SocketType == SAMSocketType::eSAMSocketTypeForward) && !msg.empty ())
		{
			auto reply = std::make_shared<uint8_t[]> (msg.size ());
			memcpy (reply.get (), msg.data (), msg.size ());
			m_IsReplyQueued = true;
			auto s = shared_from_this ();
			QueueI2PWrite (std::move (reply), msg.size (),
				[s, close] (const boost::system::error_code & ecode) { s->HandleMessageReplySent (ecode, 0, close); });
		}
		else
		{
			if (close)
				Terminate ("SAMSocket::SendMessageReply(close=true)");
			else
				ContinueProcessing ();
		}
	}

	void SAMSocket::HandleMessageReplySent (const boost::system::error_code & ecode, std::size_t, bool close)
	{
		m_IsReplyQueued = false;
		if (ecode)
		{
			LogPrint (eLogError, "SAM: Reply send error: ", ecode.message ());
			if (ecode != boost::asio::error::operation_aborted) Terminate ("SAM: reply send error");
		}
		else
		{
			if (close)
				Terminate ("SAMSocket::HandleMessageReplySent(close=true)");
			else
			{
				// STREAM CONNECT STATUS=OK must reach the client before any payload
				// from the I2P side, so start both directions only after the reply.
				if (m_SocketType == SAMSocketType::eSAMSocketTypeStream && m_Stream) I2PReceive ();
				ContinueProcessing ();
			}
		}
	}

	void SAMSocket::HandleMessage (const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		m_IsReading = false;
		if (m_SocketType == SAMSocketType::eSAMSocketTypeTerminated || m_Owner.m_Stopping.load ()) return;
		if (ecode)
		{
			LogPrint (eLogError, "SAM: Read error: ", ecode.message ());
			if (ecode != boost::asio::error::operation_aborted) Terminate ("SAM: read error");
		}
		else if (m_SocketType == SAMSocketType::eSAMSocketTypeStream)
		{
			// A control read may complete just after the socket switched to
			// stream mode; those bytes are payload, not commands. The read
			// started at m_InputSize, which cannot change while it is pending.
			if (!bytes_transferred)
			{
				Terminate ("SAM: connection closed");
				return;
			}
			if (!m_Stream)
			{
				Terminate ("No Stream Remaining");
				return;
			}
			m_Stream->AsyncSend (reinterpret_cast<uint8_t *> (m_InputBuffer + m_ControlReadOffset), bytes_transferred,
				std::bind (&SAMSocket::HandleStreamSend, shared_from_this (), std::placeholders::_1));
		}
		else
		{
			m_InputSize += bytes_transferred;
			ProcessBufferedCommands ();
		}
	}

	// .i2p host names are case-insensitive, unlike base64 destinations.
	// Java lowercases the name before its ".b32.i2p" check and the naming
	// service matches case-insensitively.
	static bool IsI2PHostName (std::string_view address)
	{
		return address.size () > 4 && SAMCommandEquals (address.substr (address.size () - 4), ".I2P");
	}

	void SAMSocket::ProcessSessionCreate (std::string_view buf)
	{
		if (m_SocketType != SAMSocketType::eSAMSocketTypeUnknown)
		{
			SendSessionI2PError ("Session already exists");
			return;
		}
		// SESSION STATUS may be delayed until the destination is ready; no
		// later command may be dispatched (or answered) before it.
		m_IsCommandPending = true;
		// DESTINATION carries the base64 private keys. The command line is
		// never logged; only the canonical style and whether an ID was
		// supplied are (MakeSAMSessionCreateLogLine).
		i2p::util::Mapping params;
		if (!GetCommandParams (buf, params)) return;
		std::string_view style = params[SAM_PARAM_STYLE];
		std::string_view id = params[SAM_PARAM_ID];
		std::string_view destination = params[SAM_PARAM_DESTINATION];
		LogPrint (eLogDebug, MakeSAMSessionCreateLogLine (style, !id.empty ()));

		if (id.empty ())
		{
			SendSessionI2PError ("ID not specified");
			return;
		}
		if (!IsAcceptableSAMSessionName (id))
		{
			SendSessionI2PError ("Invalid ID");
			return;
		}
		if (m_Owner.FindSession (id, m_Principal.load ()))
		{
			// session exists
			SendMessageReply (SAM_SESSION_CREATE_DUPLICATED_ID, false);
			return;
		}
		if (style.empty ())
		{
			SendSessionI2PError ("No SESSION STYLE specified");
			return;
		}

		SAMSessionType type = SAMSessionType::eSAMSessionTypeUnknown;
		i2p::datagram::DatagramVersion datagramVersion = i2p::datagram::eDatagramV1;
		if (SAMCommandEquals (style, SAM_VALUE_STREAM))
			type = SAMSessionType::eSAMSessionTypeStream;
		else if (SAMCommandEquals (style, SAM_VALUE_DATAGRAM) || SAMCommandEquals (style, SAM_VALUE_DATAGRAM2)
			|| SAMCommandEquals (style, SAM_VALUE_DATAGRAM3))
		{
			type = SAMSessionType::eSAMSessionTypeDatagram;
			if (SAMCommandEquals (style, SAM_VALUE_DATAGRAM2))
				datagramVersion = i2p::datagram::eDatagramV2;
			else if (SAMCommandEquals (style, SAM_VALUE_DATAGRAM3))
				datagramVersion = i2p::datagram::eDatagramV3;
		}
		else if (SAMCommandEquals (style, SAM_VALUE_RAW))
			type = SAMSessionType::eSAMSessionTypeRaw;
		else if (SAMCommandEquals (style, SAM_VALUE_MASTER) || SAMCommandEquals (style, SAM_VALUE_PRIMARY))
		{
			if (m_Version < SAM_VERSION_33) // < SAM 3.3
			{
				SendSessionI2PError ("PRIMARY session is not supported");
				return;
			}
			type = SAMSessionType::eSAMSessionTypeMaster;
		}
		if (type == SAMSessionType::eSAMSessionTypeUnknown)
		{
			// unknown style
			SendSessionI2PError ("Unrecognized SESSION STYLE");
			return;
		}

		// STREAM DIRECTION defaults to BOTH. The value is a closed enum;
		// an invalid value is reported without echoing the operand.
		SAMStreamDirection direction = SAMStreamDirection::eSAMStreamDirectionBoth;
		if (type == SAMSessionType::eSAMSessionTypeStream && !ResolveSAMStreamDirection (params, direction))
		{
			SendSessionI2PError ("Unknown DIRECTION parameter");
			return;
		}

		// SAM 3.2 session defaults. They apply to later CONNECT
		// commands and the UDP datagram server, not v1/v2-compatible
		// control-line SEND commands.
		uint16_t fromPort = 0, toPort = 0;
		uint8_t protocol = i2p::datagram::DATAGRAM_RAW_PROTOCOL; // RAW default, SAMv3 spec
		if (!ParseSAMPort (params, SAM_PARAM_FROM_PORT, fromPort))
		{
			SendSessionI2PError ("Invalid FROM_PORT");
			return;
		}
		if (!ParseSAMPort (params, SAM_PARAM_TO_PORT, toPort))
		{
			SendSessionI2PError ("Invalid TO_PORT");
			return;
		}
		// PROTOCOL is only meaningful for RAW sessions; other styles ignore
		// it.
		if (type == SAMSessionType::eSAMSessionTypeRaw && !ParseSAMProtocol (params, SAM_PARAM_PROTOCOL, protocol))
		{
			SendSessionI2PError ("Invalid PROTOCOL");
			return;
		}
		// SAM 3.3 LISTEN_PROTOCOL selects the effective receive protocol. It
		// is interpreted for RAW, validated and ignored for DATAGRAM (the
		// style selects 17/19/20) and rejected for STREAM/PRIMARY. `PORT`
		// below is only the local UDP forward endpoint (see SAMv3Handler/SAM
		// 3.x), so it can never become the I2CP receive port.
		uint8_t listenProtocol = protocol;
		if (!ResolveSAMListenProtocol (params, type, protocol, listenProtocol))
		{
			SendSessionI2PError ("Invalid LISTEN_PROTOCOL");
			return;
		}
		const uint8_t receiveProtocol = SAMStyleListenProtocol (type, datagramVersion, listenProtocol);
		// I2CP receive port: LISTEN_PORT, default 0 (PORT_ANY). Java uses 0
		// for a single session unless LISTEN_PORT is given.
		uint16_t listenPort = 0;
		if (!ResolveSAMSessionListenPort (params, listenPort))
		{
			SendSessionI2PError ("Invalid LISTEN_PORT");
			return;
		}
		// HEADER=true makes forwarded raw datagrams carry a
		// PROTOCOL/FROM_PORT/ TO_PORT line, as in SAMv3RawSession (SAM 3.2+).
		// A bare HEADER token means true (SAMUtils.getBool).
		bool header = m_Version >= SAM_VERSION_32 && type == SAMSessionType::eSAMSessionTypeRaw
			&& SAMIsParamTrue (params, SAM_PARAM_HEADER);

		std::shared_ptr<boost::asio::ip::udp::endpoint> forward = nullptr;
		if ((type == SAMSessionType::eSAMSessionTypeDatagram || type == SAMSessionType::eSAMSessionTypeRaw)
			&& params.Contains (SAM_PARAM_PORT))
		{
			if (m_Owner.RequiresAuthentication () || m_Owner.RequiresTLS ())
			{
				SendSessionI2PError ("UDP forwarding disabled");
				return;
			}
			// udp forward selected. Like SAMv3RawSession.getSocketAddress(),
			// HOST defaults to the control connection's remote address. SAM v3
			// (`SESSION CREATE`) defines PORT as this local forwarding endpoint
			// and LISTEN_PORT as the I2CP receive port, so PORT never selects
			// the receiver registration below.
			uint16_t port = 0;
			if (!ParseSAMPort (params, SAM_PARAM_PORT, port))
			{
				SendSessionI2PError ("Invalid port");
				return;
			}
			boost::system::error_code e;
			boost::asio::ip::address addr;
			if (params.Contains (SAM_PARAM_HOST))
			{
				// TODO: support hostnames in udp forward
				addr = boost::asio::ip::make_address (params[SAM_PARAM_HOST], e);
				if (e)
				{
					// not an ip address
					SendSessionI2PError ("Invalid IP Address in HOST");
					return;
				}
			}
			else
			{
				auto ep = m_Socket.remote_endpoint (e);
				if (e)
				{
					SendSessionI2PError ("Socket error: cannot get remote endpoint");
					return;
				}
				addr = ep.address ();
			}
			forward = std::make_shared<boost::asio::ip::udp::endpoint> (addr, port);
		}

		//ensure we actually received a destination
		if (destination.empty ())
		{
			SendSessionI2PError ("DESTINATION not specified");
			return;
		}

		if (!SAMCommandEquals (destination, SAM_VALUE_TRANSIENT))
		{
			i2p::data::PrivateKeys keys;
			if (!ParseSAMPrivateDestination (destination, keys))
			{
				SendMessageReply (SAM_SESSION_STATUS_INVALID_KEY, false);
				return;
			}
		}
		else
		{
			if (params.Contains (SAM_PARAM_SIGNATURE_TYPE))
			{
				// SAMv1Handler/SAMv3Handler reject an unsupported SIGNATURE_TYPE
				// instead of silently falling back to DSA-SHA1.
				i2p::data::SigningKeyType signatureType;
				if (!m_Owner.ResolveSignatureType (params[SAM_PARAM_SIGNATURE_TYPE], signatureType))
				{
					// The selected SIGNATURE_TYPE is client input. It is never
					// echoed into the quoted MESSAGE field.
					SendSessionI2PError ("Unsupported SIGNATURE_TYPE");
					return;
				}
			}
			i2p::data::CryptoKeyType cryptoType = i2p::data::CRYPTO_KEY_TYPE_ELGAMAL;
			if (!ResolveSAMCryptoType (params, cryptoType))
			{
				SendSessionI2PError ("Unsupported CRYPTO_TYPE");
				return;
			}
		}

		// Construct the result once. Only creation failures belong
		// to this exception boundary, leaving reply handling outside.
		std::optional<SAMSessionCreateResult> outcome;
		try
		{
			outcome.emplace (
				m_Owner.CreateSession (id, type, SAMCommandEquals (destination, SAM_VALUE_TRANSIENT) ? "" : destination,
					params, m_Principal.load (), direction));
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "SAM: Session creation failed");
			SendSessionI2PError ("Session creation failed");
			return;
		}
		const auto & created = *outcome;
		if (created)
		{
			auto session = *created;
			SetID (id);
			m_SocketType = SAMSocketType::eSAMSocketTypeSession;
			session->FromPort = fromPort;
			session->ToPort = toPort;
			session->Protocol = protocol;
			session->Header = header;
			session->ListenPort = listenPort;
			if (type == SAMSessionType::eSAMSessionTypeDatagram || type == SAMSessionType::eSAMSessionTypeRaw)
			{
				session->DatagramVersion = datagramVersion;
				session->UDPEndpoint = forward;
				auto dest = session->GetLocalDestination ()->CreateDatagramDestination (true, datagramVersion);
				if (type == SAMSessionType::eSAMSessionTypeDatagram)
				{
					// DATAGRAM/DATAGRAM2/DATAGRAM3 register identity receivers
					// under their own I2CP protocol (17/19) and DATAGRAM3 under
					// the sender-hash protocol 20, so the styles can share a
					// listen port.
					if (datagramVersion == i2p::datagram::eDatagramV3)
						TrackDatagramReceiver (m_ID,
							dest->SetHashReceiver (
								std::bind (&SAMSocket::HandleI2PDatagram3Receive, shared_from_this (), m_ID,
									std::placeholders::_1, std::placeholders::_2, std::placeholders::_3,
									std::placeholders::_4, std::placeholders::_5, std::placeholders::_6),
								listenPort, receiveProtocol));
					else
						TrackDatagramReceiver (m_ID,
							dest->SetReceiver (
								std::bind (&SAMSocket::HandleI2PDatagramReceive, shared_from_this (), m_ID,
									std::placeholders::_1, std::placeholders::_2, std::placeholders::_3,
									std::placeholders::_4, std::placeholders::_5, std::placeholders::_6),
								listenPort, receiveProtocol));
				}
				else // raw
					TrackDatagramReceiver (m_ID,
						dest->SetRawReceiver (std::bind (&SAMSocket::HandleI2PRawDatagramReceive, shared_from_this (),
												  m_ID, std::placeholders::_1, std::placeholders::_2,
												  std::placeholders::_3, std::placeholders::_4, std::placeholders::_5),
							listenPort, receiveProtocol));
			}

			if (session->GetLocalDestination ()->IsReady ())
				SendSessionCreateReplyOk ();
			else
			{
				m_Timer.expires_after (std::chrono::seconds (SAM_SESSION_READINESS_CHECK_INTERVAL));
				m_Timer.async_wait (
					[weak = weak_from_this ()] (const boost::system::error_code & ecode)
					{
						if (auto socket = weak.lock ()) socket->HandleSessionReadinessCheckTimer (ecode);
					});
			}
		}
		else
		{
			const auto error = created.error ();
			if (error == SAMSessionCreateError::DuplicateId)
				SendMessageReply (SAM_SESSION_CREATE_DUPLICATED_ID, false);
			else if (error == SAMSessionCreateError::DirectionConflict)
				SendSessionI2PError ("Session direction conflicts with existing destination");
			else
				SendSessionI2PError ("Invalid destination or session options");
		}
	}

	void SAMSocket::HandleSessionReadinessCheckTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			if (m_Socket.is_open ())
			{
				auto session = m_Owner.FindSession (m_ID, m_Principal.load ());
				if (session)
				{
					if (session->GetLocalDestination ()->IsReady ())
						SendSessionCreateReplyOk ();
					else
					{
						m_Timer.expires_after (std::chrono::seconds (SAM_SESSION_READINESS_CHECK_INTERVAL));
						m_Timer.async_wait (
							[weak = weak_from_this ()] (const boost::system::error_code & next)
							{
								if (auto socket = weak.lock ()) socket->HandleSessionReadinessCheckTimer (next);
							});
					}
				}
				else
					SendSessionI2PError ("Session closed", true);
			}
			else
				Terminate ("SAM: session socket closed");
		}
	}

	void SAMSocket::SendSessionCreateReplyOk ()
	{
		auto session = m_Owner.FindSession (m_ID, m_Principal.load ());
		if (!session) return;
		auto destination = session->GetLocalDestination ();
		auto signing = destination ? destination->GetPrivateKeysSnapshot () : nullptr;
		if (!signing)
		{
			SendSessionI2PError ("Session keys unavailable");
			return;
		}
		std::string priv = signing->ToBase64 ();
		const int formatted
			= std::snprintf (m_Buffer, SAM_SOCKET_BUFFER_SIZE, SAM_SESSION_CREATE_REPLY_OK, priv.c_str ());
		const size_t l2
			= formatted <= 0 ? 0 : std::min<size_t> (static_cast<size_t> (formatted), SAM_SOCKET_BUFFER_SIZE - 1);
		SendMessageReply ({ m_Buffer, l2 }, false);
	}

	void SAMSocket::ProcessStreamConnect (std::string_view buf, const char * payload, size_t rem)
	{
		// The reply arrives after the connect completes, so no further
		// command may be parsed (or replied to) in the meantime.
		m_IsCommandPending = true;
		// Parameter names and rejected values remain untrusted operands;
		// record the operation without copying them into diagnostics.
		LogPrint (eLogDebug, "SAM: Stream connect request");
		if (m_SocketType != SAMSocketType::eSAMSocketTypeUnknown)
		{
			SendStreamI2PError ("Socket already in use");
			return;
		}
		i2p::util::Mapping params;
		if (!GetCommandParams (buf, params)) return;
		std::string_view id = params[SAM_PARAM_ID];
		std::string_view destination = params[SAM_PARAM_DESTINATION];
		// SAMv3Handler/SAMv1Handler report a missing ID as I2P_ERROR, not as
		// an unknown session.
		if (id.empty ())
		{
			SendStreamI2PError ("ID not specified");
			return;
		}
		if (destination.empty ())
		{
			SendStreamI2PError ("Destination not specified");
			return;
		}
		if (SAMIsParamTrue (params, SAM_PARAM_SILENT)) m_IsSilent = true;
		SetID (id);
		auto session = m_Owner.FindSession (id, m_Principal.load ());
		m_ConnectFromPort = session ? session->FromPort : 0;
		m_ConnectToPort = session ? session->ToPort : 0;
		if (!ParseSAMPort (params, SAM_PARAM_FROM_PORT, m_ConnectFromPort))
		{
			SendStreamI2PError ("Invalid FROM_PORT");
			return;
		}
		if (!ParseSAMPort (params, SAM_PARAM_TO_PORT, m_ConnectToPort))
		{
			SendStreamI2PError ("Invalid TO_PORT");
			return;
		}
		if (session)
		{
			if (session->Type != SAMSessionType::eSAMSessionTypeStream)
			{
				SendStreamI2PError ("Specified ID is not a STREAM session");
				return;
			}
			if (!SAMStreamDirectionAllowsCreate (session->Direction))
			{
				LogPrint (eLogDebug, "SAM: Stream connect refused for receive-only session");
				SendMessageReply (SAM_STREAM_STATUS_INVALID_DIRECTION, true);
				return;
			}
			if (rem > SAM_SOCKET_BUFFER_SIZE)
			{
				SendStreamI2PError ("Connect payload too long");
				return;
			}
			if (rem > 0) // handle follow on data
			{
				// payload points past the command's line terminator (LF or CRLF).
				memmove (m_Buffer, payload, rem);
				m_BufferOffset = rem;
			}
			else
				m_BufferOffset = 0;

			std::shared_ptr<const Address> addr;
			if (IsI2PHostName (destination))
				addr = context.GetAddressBook ().GetAddress (std::string (destination));
			else
			{
				auto dest = std::make_shared<i2p::data::IdentityEx> ();
				if (ParseSAMDestinationIdentity (destination, *dest))
				{
					context.GetAddressBook ().InsertFullAddress (dest);
					addr = std::make_shared<Address> (dest->GetIdentHash ());
				}
			}

			auto weak = weak_from_this ();
			std::weak_ptr<SAMSession> weakSession = session;
			auto complete = [weak, weakSession] (std::shared_ptr<i2p::data::LeaseSet> leaseSet)
			{
				auto socket = weak.lock ();
				auto owner = weakSession.lock ();
				if (socket && owner)
					socket->HandleConnectLeaseSetRequestComplete (std::move (leaseSet), std::move (owner));
			};
			if (addr && addr->IsValid ())
			{
				auto localDest = session->GetLocalDestination ();
				if (!localDest)
				{
					SendStreamI2PError ("Session destination unavailable");
					return;
				}
				if (addr->IsIdentHash ())
				{
					if (localDest->GetIdentHash () != addr->identHash)
					{
						auto leaseSet = localDest->FindLeaseSet (addr->identHash);
						if (leaseSet)
						{
							// SAMSocket state (stream pointer, timer, buffers) is owned
							// by the SAM service. Only the network operation inside
							// CreateNewOutgoingStream is handed to the destination.
							std::weak_ptr<SAMSession> cachedSession = session;
							boost::asio::post (m_Owner.GetService (),
								[weak, leaseSet, cachedSession] ()
								{
									auto socket = weak.lock ();
									auto owner = cachedSession.lock ();
									if (socket && owner) socket->Connect (leaseSet, owner);
								});
						}
						else
							localDest->RequestDestination (addr->identHash, std::move (complete));
					}
					else
						SendStreamCantReachPeer ("Can't connect to myself");
				}
				else // B33
				{
					if (!addr->blindedPublicKey)
					{
						SendMessageReply (SAM_STREAM_STATUS_INVALID_KEY, true);
						return;
					}
					std::vector<uint8_t> secret;
					auto wipeSecret = i2p::modern::ScopeExit (
						[&secret] ()
						{
							if (!secret.empty ()) OPENSSL_cleanse (secret.data (), secret.size ());
						});
					std::shared_ptr<const i2p::data::BlindedPublicKey> target = addr->blindedPublicKey;
					if (!ResolveSAMBlindedDestination (target, secret))
					{
						LogPrint (eLogWarning, "SAM: Blinded LeaseSet requires client auth or secret");
						SendStreamCantReachPeer ("LeaseSet requires client authentication");
						return;
					}
					localDest->RequestDestinationWithEncryptedLeaseSet (
						target, std::move (complete), secret.empty () ? nullptr : secret.data (), secret.size ());
				}
			}
			else
				SendMessageReply (SAM_STREAM_STATUS_INVALID_KEY, true);
		}
		else
			SendMessageReply (SAM_STREAM_STATUS_INVALID_ID, true);
	}

	void SAMSocket::Connect (std::shared_ptr<const i2p::data::LeaseSet> remote, std::shared_ptr<SAMSession> session)
	{
		if (m_SocketType == SAMSocketType::eSAMSocketTypeTerminated) return;
		if (!session)
			session = m_Owner.FindSession (m_ID, m_Principal.load ());
		else if (m_Owner.FindSession (session->Name, m_Principal.load ()) != session)
		{
			// A removed session name may already belong to a replacement;
			// never complete a stale lookup on the successor.
			SendMessageReply (SAM_STREAM_STATUS_INVALID_ID, true);
			return;
		}
		if (session)
		{
			if (!SAMStreamDirectionAllowsCreate (session->Direction))
			{
				LogPrint (eLogDebug, "SAM: Stream connect refused for receive-only session");
				SendMessageReply (SAM_STREAM_STATUS_INVALID_DIRECTION, true);
				return;
			}
			auto localDest = session->GetLocalDestination ();
			if (!localDest || !remote)
			{
				SendStreamCantReachPeer ("LeaseSet not found");
				return;
			}
			if (localDest->SupportsEncryptionType (remote->GetEncryptionType ()))
			{
				m_SocketType = SAMSocketType::eSAMSocketTypeStream;
				// The control phase is over; stream payload has its own idle
				// handling.
				CancelControlDeadline ();
				uint16_t fromPort = m_ConnectFromPort;
				auto streamingDest = localDest->GetStreamingDestination (fromPort);
				if (!streamingDest && fromPort) streamingDest = localDest->CreateStreamingDestination (fromPort);
				try
				{
					m_Stream = streamingDest ? streamingDest->CreateNewOutgoingStream (remote, m_ConnectToPort)
											 : localDest->CreateStream (remote, m_ConnectToPort);
				}
				catch (const i2p::stream::StreamingDestination::RegistrationError &)
				{
					// A refused local ID has no stream to finish the connect.
					SendStreamCantReachPeer ("Stream registration refused");
					return;
				}
				if (m_Stream)
				{
					m_Stream->Send ((uint8_t *)m_Buffer, m_BufferOffset); // connect and send
					m_BufferOffset = 0;
					m_ConnectAttempts = 0;
					m_Timer.expires_after (std::chrono::milliseconds (100));
					m_Timer.async_wait (
						std::bind (&SAMSocket::HandleStreamConnectTimer, shared_from_this (), std::placeholders::_1));
				}
				else
					SendStreamCantReachPeer ("Stream creation refused");
			}
			else
				SendStreamCantReachPeer ("Incompatible crypto");
		}
		else
			SendMessageReply (SAM_STREAM_STATUS_INVALID_ID, true);
	}

	void SAMSocket::HandleStreamConnectTimer (const boost::system::error_code & ecode)
	{
		if (ecode == boost::asio::error::operation_aborted || !m_Stream) return;
		if (m_Stream->IsEstablished ())
		{
			// SILENT=true has no reply completion handler, so start the
			// I2P->client direction here. For the non-silent case the reply
			// completion does it; I2PReceive is guarded against double reads.
			SendMessageReply (SAM_STREAM_STATUS_OK, false);
			if (m_IsSilent) I2PReceive ();
			return;
		}
		auto status = m_Stream->GetStatus ();
		if (status == i2p::stream::eStreamStatusReset || status == i2p::stream::eStreamStatusClosed
			|| status == i2p::stream::eStreamStatusTerminated)
		{
			SendStreamCantReachPeer ("Connection failed");
			return;
		}
		if (++m_ConnectAttempts * 100 >= SAM_STREAM_CONNECT_TIMEOUT)
		{
			m_Stream->AsyncClose (); // timer runs on the SAM service, not the stream's
			// An expired connect is TIMEOUT; CANT_REACH_PEER is reserved for a
			// reachable-but-failed attempt (no LeaseSet, incompatible crypto).
			SendMessageReply (SAM_STREAM_STATUS_TIMEOUT, true);
			return;
		}
		m_Timer.expires_after (std::chrono::milliseconds (100));
		m_Timer.async_wait (
			std::bind (&SAMSocket::HandleStreamConnectTimer, shared_from_this (), std::placeholders::_1));
	}

	void SAMSocket::HandleConnectLeaseSetRequestComplete (
		std::shared_ptr<i2p::data::LeaseSet> leaseSet, std::shared_ptr<SAMSession> session)
	{
		auto weak = weak_from_this ();
		auto & service = m_Owner.GetService ();
		boost::asio::post (service,
			[weak, leaseSet = std::move (leaseSet), session = std::move (session)] () mutable
			{
				auto s = weak.lock ();
				if (!s || s->m_SocketType == SAMSocketType::eSAMSocketTypeTerminated || s->m_Owner.m_Stopping.load ())
					return;
				if (!session || s->m_Owner.FindSession (session->Name, s->m_Principal.load ()) != session) return;
				if (leaseSet)
					s->Connect (std::move (leaseSet), std::move (session));
				else
				{
					LogPrint (eLogError, "SAM: Destination to connect not found");
					s->SendStreamCantReachPeer ("LeaseSet not found");
				}
			});
	}

	void SAMSocket::ProcessStreamAccept (std::string_view buf)
	{
		LogPrint (eLogDebug, "SAM: Stream accept request");
		if (m_SocketType != SAMSocketType::eSAMSocketTypeUnknown)
		{
			SendStreamI2PError ("Socket already in use");
			return;
		}
		i2p::util::Mapping params;
		if (!GetCommandParams (buf, params)) return;
		std::string_view id = params[SAM_PARAM_ID];
		if (id.empty ())
		{
			SendStreamI2PError ("ID not specified");
			return;
		}
		if (SAMIsParamTrue (params, SAM_PARAM_SILENT)) m_IsSilent = true;
		SetID (id);
		auto session = m_Owner.FindSession (id, m_Principal.load ());
		if (session)
		{
			if (session->Type != SAMSessionType::eSAMSessionTypeStream)
			{
				SendStreamI2PError ("Specified ID is not a STREAM session");
				return;
			}
			if (!SAMStreamDirectionAllowsReceive (session->Direction))
			{
				LogPrint (eLogDebug, "SAM: Stream accept refused for create-only session");
				SendStreamI2PError ("Specified session is not receiving");
				return;
			}
			// A STREAM FORWARD acceptor owns this session's listen port: a
			// concurrent ACCEPT cannot be armed or queued behind it.
			const uint16_t listenPort = session->ListenPort;
			if (session->IsForwarding (listenPort))
			{
				LogPrint (eLogInfo, "SAM: Session ", m_ID, " is forwarding on port ", listenPort);
				SendMessageReply (SAM_STREAM_STATUS_ALREADY_ACCEPTING, false);
				return;
			}
			m_SocketType = SAMSocketType::eSAMSocketTypeAcceptor;
			// The socket now waits for an incoming stream, not for commands: the
			// inter-command deadline no longer applies.
			CancelControlDeadline ();
			m_ListenPort = listenPort;
			auto localDest = session->GetLocalDestination ();
			auto streamDest = localDest ? localDest->GetStreamingDestination (listenPort) : nullptr;
			if (!streamDest && localDest && listenPort)
			{
				streamDest = localDest->CreateStreamingDestination (listenPort);
				if (streamDest) streamDest->Start ();
			}
			if (!streamDest)
			{
				SendStreamI2PError ("Streaming destination is not available");
				return;
			}
			if (!streamDest->IsAcceptorSet ())
			{
				try
				{
					const auto token = streamDest->AcceptOnce (
						std::bind (&SAMSocket::HandleI2PAccept, shared_from_this (), std::placeholders::_1));
					m_ArmedAcceptorDestination = streamDest;
					m_ArmedAcceptorToken = token;
				}
				catch (const std::exception &)
				{
					SendStreamI2PError ("Streaming destination is not available");
					return;
				}
				m_IsAccepting = true;
				SendMessageReply (SAM_STREAM_STATUS_OK, false);
			}
			else
			{
				auto ts = i2p::util::GetSecondsSinceEpoch ();
				if (session->EnqueueAccept (shared_from_this (), ts))
				{
					// already accepting, queue up
					SendMessageReply (SAM_STREAM_STATUS_OK, false);
				}
				else
				{
					LogPrint (
						eLogInfo, "SAM: Session ", m_ID, " accept queue is full ", session->GetAcceptQueueSize ());
					SendStreamI2PError ("Already accepting");
				}
			}
		}
		else
			SendMessageReply (SAM_STREAM_STATUS_INVALID_ID, true);
	}

	void SAMSocket::ProcessStreamForward (std::string_view buf)
	{
		if (m_Owner.RequiresAuthentication () || m_Owner.RequiresTLS ())
		{
			SendStreamI2PError ("Use authenticated STREAM ACCEPT");
			return;
		}
		LogPrint (eLogDebug, "SAM: Stream forward request");
		if (m_SocketType != SAMSocketType::eSAMSocketTypeUnknown)
		{
			SendStreamI2PError ("Socket already in use");
			return;
		}

		i2p::util::Mapping params;
		if (!GetCommandParams (buf, params)) return;
		auto id = params[SAM_PARAM_ID];
		if (id.empty ())
		{
			SendStreamI2PError ("ID not specified");
			return;
		}

		auto session = m_Owner.FindSession (id, m_Principal.load ());
		if (!session)
		{
			SendMessageReply (SAM_STREAM_STATUS_INVALID_ID, true);
			return;
		}
		if (session->Type != SAMSessionType::eSAMSessionTypeStream)
		{
			SendStreamI2PError ("Specified ID is not a STREAM session");
			return;
		}
		if (!SAMStreamDirectionAllowsReceive (session->Direction))
		{
			LogPrint (eLogDebug, "SAM: Stream forward refused for create-only session");
			SendStreamI2PError ("Specified session is not receiving");
			return;
		}
		// SSL forwarding has no configured TLS client trust authority in
		// this implementation. Fail closed before arming an acceptor and
		// never fall back to a plaintext target connection.
		if (ResolveSAMStreamForwardSSL (params))
		{
			LogPrint (eLogWarning, "SAM: STREAM FORWARD SSL is not supported");
			SendStreamI2PError ("SSL forwarding is not supported");
			return;
		}

		auto portStr = params[SAM_PARAM_PORT];
		if (portStr.empty ())
		{
			SendStreamI2PError ("PORT is missing");
			return;
		}

		if (!std::all_of (portStr.begin (), portStr.end (), [] (char c) { return c >= '0' && c <= '9'; }))
		{
			SendStreamI2PError ("Port must be numeric");
			return;
		}

		uint16_t port = 0;
		auto res = std::from_chars (portStr.data (), portStr.data () + portStr.size (), port);
		if (res.ec != std::errc ())
		{
			SendStreamI2PError ("Invalid port");
			return;
		}

		boost::asio::ip::tcp::endpoint ep;
		auto host = params[SAM_PARAM_HOST];
		bool resolveHost = false;
		std::string hostName;
		if (!host.empty ())
		{
			boost::system::error_code ec;
			auto addr = boost::asio::ip::make_address (host, ec);
			if (!ec)
				ep = boost::asio::ip::tcp::endpoint (addr, port);
			else
			{
				if (!IsValidSAMForwardHostname (host))
				{
					SendStreamI2PError ("Invalid hostname in HOST");
					return;
				}
				hostName.assign (host);
				resolveHost = true;
			}
		}
		else
		{
			boost::system::error_code ec;
			ep = m_Socket.remote_endpoint (ec);
			if (ec)
			{
				SendStreamI2PError ("Socket error: cannot get remote endpoint");
				return;
			}
			ep.port (port);
		}

		// Per-port forwarding: only the port-scoped streaming destination of
		// the session is used, so a port-specific forwarder never accepts the
		// traffic of another port. An ACCEPT armed on the same port wins.
		const uint16_t listenPort = session->ListenPort;
		auto localDest = session->GetLocalDestination ();
		auto streamDest = localDest ? localDest->GetStreamingDestination (listenPort) : nullptr;
		if (!streamDest && localDest && listenPort)
		{
			streamDest = localDest->CreateStreamingDestination (listenPort);
			if (streamDest) streamDest->Start ();
		}
		if (!streamDest)
		{
			SendStreamI2PError ("Streaming destination is not available");
			return;
		}
		if (streamDest->IsAcceptorSet () || session->IsForwarding (listenPort))
		{
			SendMessageReply (SAM_STREAM_STATUS_ALREADY_ACCEPTING, false);
			return;
		}

		const bool silent = SAMIsParamTrue (params, SAM_PARAM_SILENT);
		if (!resolveHost)
		{
			CompleteStreamForward (session, listenPort, std::string (id), silent, ep);
			return;
		}

		// Hostname resolution is asynchronous and bounded; no further
		// command may be parsed before the STREAM STATUS reply.
		m_IsCommandPending = true;
		const auto generation = ++m_ForwardGeneration;
		const auto weak = weak_from_this ();
		const std::weak_ptr<SAMSession> weakSession = session;
		m_ForwardResolver = std::make_shared<boost::asio::ip::tcp::resolver> (m_Owner.GetService ());
		m_Timer.expires_after (std::chrono::milliseconds (SAM_STREAM_CONNECT_TIMEOUT));
		m_Timer.async_wait (
			[weak, generation] (const boost::system::error_code & ec)
			{
				if (ec) return;
				auto s = weak.lock ();
				if (!s || generation != s->m_ForwardGeneration
					|| s->m_SocketType == SAMSocketType::eSAMSocketTypeTerminated)
					return;
				if (s->m_ForwardResolver)
				{
					s->m_ForwardResolver->cancel ();
					s->m_ForwardResolver.reset ();
				}
				LogPrint (eLogWarning, "SAM: STREAM FORWARD host resolution timed out");
				s->SendStreamI2PError ("Host resolution timed out");
			});
		m_ForwardResolver->async_resolve (hostName, std::to_string (port),
			[weak, weakSession, listenPort, id = std::string (id), silent, generation] (
				const boost::system::error_code & ec, boost::asio::ip::tcp::resolver::results_type endpoints)
			{
				if (auto s = weak.lock ())
					s->HandleStreamForwardResolved (
						weakSession, listenPort, id, silent, generation, ec, std::move (endpoints));
			});
	}

	void SAMSocket::HandleStreamForwardResolved (std::weak_ptr<SAMSession> session, uint16_t listenPort, std::string id,
		bool silent, uint64_t generation, const boost::system::error_code & ec,
		boost::asio::ip::tcp::resolver::results_type endpoints)
	{
		if (m_SocketType == SAMSocketType::eSAMSocketTypeTerminated || m_Owner.IsStopping ()) return;
		if (generation != m_ForwardGeneration) return;
		m_Timer.cancel ();
		m_ForwardResolver.reset ();
		if (ec || endpoints.empty ())
		{
			LogPrint (eLogWarning, "SAM: STREAM FORWARD host resolution failed");
			SendStreamI2PError ("Host resolution failed");
			return;
		}
		auto lockedSession = session.lock ();
		if (!lockedSession || lockedSession->closed.load ())
		{
			SendStreamI2PError ("Session is closed");
			return;
		}
		CompleteStreamForward (lockedSession, listenPort, id, silent, endpoints.begin ()->endpoint ());
	}

	void SAMSocket::CompleteStreamForward (const std::shared_ptr<SAMSession> & session, uint16_t listenPort,
		const std::string & id, bool silent, const boost::asio::ip::tcp::endpoint & ep)
	{
		if (m_SocketType != SAMSocketType::eSAMSocketTypeUnknown || m_Owner.IsStopping ())
		{
			SendStreamI2PError ("Forwarding failed");
			return;
		}
		if (!session || session->closed.load () || m_Owner.FindSession (id, m_Principal.load ()) != session
			|| !SAMStreamDirectionAllowsReceive (session->Direction))
		{
			SendStreamI2PError ("Forwarding failed");
			return;
		}
		auto localDest = session->GetLocalDestination ();
		auto streamDest = localDest ? localDest->GetStreamingDestination (listenPort) : nullptr;
		if (!streamDest && localDest && listenPort)
		{
			streamDest = localDest->CreateStreamingDestination (listenPort);
			if (streamDest) streamDest->Start ();
		}
		if (!streamDest)
		{
			SendStreamI2PError ("Streaming destination is not available");
			return;
		}
		if (streamDest->IsAcceptorSet () || session->IsForwarding (listenPort))
		{
			SendMessageReply (SAM_STREAM_STATUS_ALREADY_ACCEPTING, false);
			return;
		}

		m_SocketType = SAMSocketType::eSAMSocketTypeForward;
		m_ListenPort = listenPort;
		// A forwarder waits for incoming streams instead of commands.
		CancelControlDeadline ();
		SetID (id);
		m_IsAccepting = true;
		if (silent) m_IsSilent = true;

		session->AddForwardAcceptor (listenPort);
		i2p::stream::StreamingDestination::AcceptorToken token = 0;
		try
		{
			token = streamDest->SetAcceptorWithToken (
				std::bind (&SAMSocket::HandleI2PForward, shared_from_this (), std::placeholders::_1, ep));
		}
		catch (const std::exception &)
		{
			m_IsAccepting = false;
			session->RemoveForwardAcceptor (listenPort);
			SendStreamI2PError ("Forwarding failed");
			return;
		}
		if (!token)
		{
			m_IsAccepting = false;
			session->RemoveForwardAcceptor (listenPort);
			SendStreamI2PError ("Forwarding failed");
			return;
		}
		m_ForwardAcceptorDestination = streamDest;
		m_ForwardAcceptorToken = token;

		SendMessageReply (SAM_STREAM_STATUS_OK, false);
	}

	size_t SAMSocket::ProcessDatagramSend (std::string_view line, const char * payload, size_t available)
	{
		// Neither parameter operands nor payload belong in diagnostics.
		LogPrint (eLogDebug, "SAM: Datagram send request");
		i2p::util::Mapping params;
		if (!GetCommandParams (line, params)) return available;
		// A SEND has no ID parameter: it belongs to the session created on
		// this control connection. Java SAMv1Handler reports a
		// missing/unknown session as an error and closes the connection
		// instead of silently consuming the command and its payload.
		if (m_ID.empty ())
		{
			LogPrint (eLogError, "SAM: DATAGRAM SEND without a session, ID not specified");
			Terminate ("SAM: ID not specified");
			return available;
		}
		auto session = m_Owner.FindSession (m_ID, m_Principal.load ());
		if (!session)
		{
			LogPrint (eLogError, "SAM: DATAGRAM SEND on an unknown session");
			Terminate ("SAM: unknown session");
			return available;
		}
		if (session->Type != SAMSessionType::eSAMSessionTypeRaw
			&& session->Type != SAMSessionType::eSAMSessionTypeDatagram)
		{
			LogPrint (eLogError, "SAM: SEND on a non-datagram session");
			Terminate ("SAM: SEND on a non-datagram session");
			return available;
		}
		bool isRaw = session->Type == SAMSessionType::eSAMSessionTypeRaw;
		size_t size = 0;
		// SAMRawSession/SAMDatagramSession limits. The raw frame ceiling is
		// fixed; datagram framing may have a smaller payload budget, and a
		// Datagram1 session with an offline key has no usable framing at all.
		// Like Java, read the declared payload before dropping that send so a
		// client cannot desynchronise the control stream or lose the session.
		const size_t protocolLimit = isRaw ? SAM_RAW_SEND_MAX_SIZE : SAM_DATAGRAM_SEND_MAX_SIZE;
		if (!ParseSAMNumber (params[SAM_PARAM_SIZE], size) || !size || size > protocolLimit)
		{
			LogPrint (eLogWarning, "SAM: Invalid SEND size");
			Terminate ("SAM: invalid SEND size");
			return available;
		}
		if (size > available)
		{
			LogPrint (eLogWarning, "SAM: Sent datagram size ", size, " exceeds buffered ", available);
			return 0; // try to receive more
		}
		// Java SAMv1Handler.execDgOrRawMessage(): SEND uses
		// I2PSession.PORT_UNSPECIFIED (0) and PROTO_DATAGRAM_RAW for
		// omitted or malformed operands. SESSION CREATE defaults are not
		// inherited by these v1/v2-compatible SEND commands.
		uint16_t fromPort = 0, toPort = 0;
		uint8_t protocol = i2p::datagram::DATAGRAM_RAW_PROTOCOL;
		if (!ParseSAMPort (params, SAM_PARAM_FROM_PORT, fromPort))
		{
			LogPrint (eLogWarning, "SAM: Invalid SEND FROM_PORT, using default");
			fromPort = 0;
		}
		if (!ParseSAMPort (params, SAM_PARAM_TO_PORT, toPort))
		{
			LogPrint (eLogWarning, "SAM: Invalid SEND TO_PORT, using default");
			toPort = 0;
		}
		if (isRaw && !ParseSAMProtocol (params, SAM_PARAM_PROTOCOL, protocol))
		{
			LogPrint (eLogWarning, "SAM: Invalid SEND PROTOCOL, using default");
			protocol = i2p::datagram::DATAGRAM_RAW_PROTOCOL;
		}
		if (params[SAM_PARAM_DESTINATION].empty ())
		{
			LogPrint (eLogError, "SAM: Missing SEND DESTINATION");
			Terminate ("SAM: SEND DESTINATION not specified");
			return available;
		}
		session->SendDatagram (params[SAM_PARAM_DESTINATION], (const uint8_t *)payload, size, fromPort, toPort,
			protocol, session->Delivery.ForSend ());
		return size;
	}

	void SAMSocket::ProcessDestGenerate (std::string_view buf)
	{
		LogPrint (eLogDebug, "SAM: Dest generate");
		i2p::util::Mapping params;
		if (!GetCommandParams (buf, params)) return;
		// extract signature type
		i2p::data::SigningKeyType signatureType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
		i2p::data::CryptoKeyType cryptoType = i2p::data::CRYPTO_KEY_TYPE_ELGAMAL;
		auto signatureTypeStr = params[SAM_PARAM_SIGNATURE_TYPE];
		if (!signatureTypeStr.empty () && !m_Owner.ResolveSignatureType (signatureTypeStr, signatureType))
		{
			// SAMv1Handler.execDestMessage() returns I2P_ERROR for an
			// unsupported SIGNATURE_TYPE rather than generating a DSA key.
			SendMessageReply (SAM_DEST_REPLY_I2P_ERROR, true);
			return;
		}
		if (!ResolveSAMCryptoType (params, cryptoType))
		{
			SendMessageReply (SAM_DEST_REPLY_I2P_ERROR, true);
			return;
		}
		i2p::data::PrivateKeys keys;
		try
		{
			keys = i2p::data::PrivateKeys::CreateRandomKeys (signatureType, cryptoType, true);
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "SAM: Destination key generation failed");
			SendMessageReply (SAM_DEST_REPLY_I2P_ERROR, true);
			return;
		}
		if (!keys.GetPublic ())
		{
			SendMessageReply (SAM_DEST_REPLY_I2P_ERROR, true);
			return;
		}
		const int l = std::snprintf (m_Buffer, SAM_SOCKET_BUFFER_SIZE, SAM_DEST_REPLY,
			keys.GetPublic ()->ToBase64 ().c_str (), keys.ToBase64 ().c_str ());
		if (l <= 0 || static_cast<size_t> (l) >= SAM_SOCKET_BUFFER_SIZE)
		{
			LogPrint (eLogError, "SAM: Destination reply exceeds buffer");
			SendMessageReply (SAM_DEST_REPLY_I2P_ERROR, true);
			return;
		}
		SendMessageReply ({ m_Buffer, static_cast<size_t> (l) }, false);
	}

	namespace
	{
		bool SAMNamingToken (std::string_view text)
		{
			if (text.empty () || text.size () > 1024) return false;
			for (unsigned char c : text)
				if (c <= 0x20 || c >= 0x7f || c == '"' || c == '\\') return false;
			return true;
		}

		bool SAMHashName (std::string_view name)
		{
			if (name.size () > 4 && SAMCommandEquals (name.substr (name.size () - 4), ".alt")) name.remove_suffix (4);
			if (name.size () <= 8) return false;
			auto suffix = name.substr (name.size () - 8);
			return SAMCommandEquals (suffix, ".b32.i2p") || SAMCommandEquals (suffix, ".b33.i2p");
		}

		bool SAMB32Name (std::string_view name)
		{
			return name.size () > 8 && SAMCommandEquals (name.substr (name.size () - 8), ".b32.i2p");
		}
	}

	std::string MakeSAMNamingReply (
		std::string_view name, std::string_view base64, const i2p::util::Mapping * properties)
	{
		if (!SAMNamingToken (name)) return "NAMING REPLY RESULT=INVALID_KEY NAME=\"\"\n";
		if (base64.empty ()) return std::string ("NAMING REPLY RESULT=KEY_NOT_FOUND NAME=").append (name) + '\n';
		constexpr auto invalid = "NAMING REPLY RESULT=I2P_ERROR NAME=\"\"\n";
		if (!SAMNamingToken (base64)) return invalid;
		std::string reply ("NAMING REPLY RESULT=OK NAME=");
		reply.append (name).append (" VALUE=").append (base64);
		if (properties)
		{
			for (const auto & [key, value] : properties->GetOptions ())
			{
				// Proposal 167 has no key escape. Address book metadata
				// and private configuration are never service records.
				if (!SAMNamingToken (key) || key.find ('=') != key.npos
					|| (!SAMB32Name (name) && (key == "a" || key == "s" || key == "v")))
					continue;
				const auto upper = ToUpperSAMCommand (key);
				if (upper.starts_with ("I2CP.") || upper.starts_with ("SAM.") || upper.find ("PASSWORD") != upper.npos
					|| upper.find ("SECRET") != upper.npos || upper.find ("PRIVATEKEY") != upper.npos
					|| upper.find ("TOKEN") != upper.npos)
					continue;
				if (key.size () > 255 || value.size () > 255) return invalid;
				std::string field (" OPTION:");
				field.append (key).append ("=\"");
				for (unsigned char c : value)
				{
					if (c == '"' || c == '\\') field.push_back ('\\');
					field.push_back (c < 0x20 || c == 0x7f ? ' ' : static_cast<char> (c));
				}
				field.push_back ('"');
				if (field.size () >= SAM_SOCKET_BUFFER_SIZE - reply.size ()) return invalid;
				reply.append (field);
			}
		}
		reply.push_back ('\n');
		return reply;
	}

	void SAMSocket::ProcessNamingLookup (std::string_view buf)
	{
		m_IsCommandPending = true;
		i2p::util::Mapping params;
		if (!GetCommandParams (buf, params)) return;
		if (!params.Contains (SAM_PARAM_NAME))
			return SendMessageReply (
				"NAMING REPLY RESULT=KEY_NOT_FOUND NAME=\"\" MESSAGE=\"Must specify NAME\"\n", false);
		std::string name (params[SAM_PARAM_NAME]);
		if (!SAMNamingToken (name)) return SendMessageReply (MakeSAMNamingReply ({ }, { }), false);
		const bool options = SAMCommandEquals (params["OPTIONS"], SAM_VALUE_TRUE);
		auto session = m_Owner.FindSession (m_ID, m_Principal.load ());
		auto dest = session ? session->GetLocalDestination () : context.GetSharedLocalDestination ();
		if (name == "ME" && !session)
			return SendMessageReply ("NAMING REPLY RESULT=KEY_NOT_FOUND NAME=\"\" "
									 "MESSAGE=\"Name=ME requires established session\"\n",
				false);
		if (!dest) return SendMessageReply (MakeSAMNamingReply (name, { }), false);
		if (name == "ME")
		{
			auto identity = dest->GetIdentity ();
			return SendMessageReply (MakeSAMNamingReply (name, identity ? identity->ToBase64 () : ""), false);
		}
		// A cached identity alone cannot answer a service lookup.
		if (!options || !SAMHashName (name))
			if (auto identity = context.GetAddressBook ().GetFullAddress (name))
				return SendMessageReply (MakeSAMNamingReply (name, identity->ToBase64 ()), false);
		auto addr = context.GetAddressBook ().GetAddress (name);
		if (!addr) return SendMessageReply (MakeSAMNamingReply (name, { }), false);
		const bool plain = addr->IsIdentHash ();
		auto complete = [weak = weak_from_this (), name, options, plain] (std::shared_ptr<i2p::data::LeaseSet> ls)
		{
			if (auto owner = weak.lock ())
				boost::asio::post (owner->m_Owner.GetService (),
					[weak, name, options, plain, ls = std::move (ls)]
					{
						auto socket = weak.lock ();
						if (!socket || socket->m_SocketType == SAMSocketType::eSAMSocketTypeTerminated
							|| socket->m_Owner.m_Stopping.load ())
							return;
						if (plain && ls && ls->IsValid () && !ls->IsExpired ())
							if (auto identity = ls->GetIdentity ())
								context.GetAddressBook ().InsertFullAddress (identity);
						socket->SendNamingLookupReply (name, ls, options);
					});
		};
		if (plain)
		{
			if (auto cached = dest->FindLeaseSet (addr->identHash))
				return SendNamingLookupReply (name, cached, options);
			dest->RequestDestination (addr->identHash, std::move (complete));
		}
		else
		{
			if (!addr->blindedPublicKey) return SendMessageReply (MakeSAMNamingReply (name, { }), false);
			std::vector<uint8_t> secret;
			auto wipeSecret = i2p::modern::ScopeExit (
				[&secret] ()
				{
					if (!secret.empty ()) OPENSSL_cleanse (secret.data (), secret.size ());
				});
			std::shared_ptr<const i2p::data::BlindedPublicKey> target = addr->blindedPublicKey;
			if (!ResolveSAMBlindedDestination (target, secret))
			{
				LogPrint (eLogWarning, "SAM: Blinded LeaseSet requires client auth or secret");
				return SendMessageReply (MakeSAMNamingReply (name, { }), false);
			}
			dest->RequestDestinationWithEncryptedLeaseSet (
				target, std::move (complete), secret.empty () ? nullptr : secret.data (), secret.size ());
		}
	}

	void SAMSocket::ProcessSessionAdd (std::string_view buf)
	{
		i2p::util::Mapping params;
		if (!GetCommandParams (buf, params)) return;
		std::string_view id = params[SAM_PARAM_ID];
		if (m_Version < SAM_VERSION_33) // < SAM 3.3
		{
			SendSubsessionError (id, "SESSION ADD is not supported");
			return;
		}
		auto session = m_Owner.FindSession (m_ID, m_Principal.load ());
		if (session && session->Type == SAMSessionType::eSAMSessionTypeMaster)
		{
			// The parameter list can carry DESTINATION=<private keys>; it is
			// refused below, but only after this point has already logged.
			LogPrint (eLogDebug, "SAM: Subsession add request, ", static_cast<int> (buf.size ()), " bytes");
			auto masterSession = std::static_pointer_cast<SAMMasterSession> (session);
			if (id.empty ())
			{
				SendSubsessionError (id, "ID not specified");
				return;
			}
			if (!IsAcceptableSAMSessionName (id))
			{
				// The identifier is echoed in the quoted ID field of SESSION
				// STATUS; an identifier that cannot be represented there is
				// refused before it is registered and is not echoed back.
				SendSubsessionError ({ }, "Invalid ID");
				return;
			}
			if (params.Contains (SAM_PARAM_DESTINATION))
			{
				SendSubsessionError (id, "SESSION ADD may not contain DESTINATION");
				return;
			}
			if (masterSession->subsessions.count (id) > 0)
			{
				SendSubsessionError (id, "Duplicate ID " + std::string (id));
				return;
			}
			std::string_view style = params[SAM_PARAM_STYLE];
			SAMSessionType type = SAMSessionType::eSAMSessionTypeUnknown;
			i2p::datagram::DatagramVersion datagramVersion = i2p::datagram::eDatagramV1;
			if (SAMCommandEquals (style, SAM_VALUE_STREAM))
				type = SAMSessionType::eSAMSessionTypeStream;
			else if (SAMCommandEquals (style, SAM_VALUE_DATAGRAM) || SAMCommandEquals (style, SAM_VALUE_DATAGRAM2)
				|| SAMCommandEquals (style, SAM_VALUE_DATAGRAM3))
			{
				type = SAMSessionType::eSAMSessionTypeDatagram;
				if (SAMCommandEquals (style, SAM_VALUE_DATAGRAM2))
					datagramVersion = i2p::datagram::eDatagramV2;
				else if (SAMCommandEquals (style, SAM_VALUE_DATAGRAM3))
					datagramVersion = i2p::datagram::eDatagramV3;
			}
			else if (SAMCommandEquals (style, SAM_VALUE_RAW))
				type = SAMSessionType::eSAMSessionTypeRaw;
			if (type == SAMSessionType::eSAMSessionTypeUnknown)
			{
				SendSubsessionError (id, "Unrecognized SESSION STYLE");
				return;
			}

			uint16_t fromPort = 0, toPort = 0;
			uint8_t protocol = i2p::datagram::DATAGRAM_RAW_PROTOCOL; // RAW default, SAMv3 spec
			if (!ParseSAMPort (params, SAM_PARAM_FROM_PORT, fromPort))
			{
				SendSubsessionError (id, "Invalid FROM_PORT");
				return;
			}
			if (!ParseSAMPort (params, SAM_PARAM_TO_PORT, toPort))
			{
				SendSubsessionError (id, "Invalid TO_PORT");
				return;
			}
			// PROTOCOL is only meaningful for RAW subsessions.
			if (type == SAMSessionType::eSAMSessionTypeRaw && !ParseSAMProtocol (params, SAM_PARAM_PROTOCOL, protocol))
			{
				SendSubsessionError (id, "Invalid PROTOCOL");
				return;
			}
			// SAM 3.3 LISTEN_PROTOCOL: interpreted for RAW (defaults to
			// PROTOCOL, 0 is the catch-all, streaming/datagram protocols are
			// rejected), validated and ignored for DATAGRAM and rejected for
			// STREAM. The effective protocol of the style then selects the
			// receiver key below.
			uint8_t listenProtocol = protocol;
			if (!ResolveSAMListenProtocol (params, type, protocol, listenProtocol))
			{
				SendSubsessionError (id, "Invalid LISTEN_PROTOCOL");
				return;
			}
			const uint8_t receiveProtocol = SAMStyleListenProtocol (type, datagramVersion, listenProtocol);
			bool header = m_Version >= SAM_VERSION_32 && type == SAMSessionType::eSAMSessionTypeRaw
				&& SAMIsParamTrue (params, SAM_PARAM_HEADER);

			std::shared_ptr<boost::asio::ip::udp::endpoint> forward = nullptr;
			if ((type == SAMSessionType::eSAMSessionTypeDatagram || type == SAMSessionType::eSAMSessionTypeRaw)
				&& params.Contains (SAM_PARAM_PORT))
			{
				if (m_Owner.RequiresAuthentication () || m_Owner.RequiresTLS ())
				{
					SendSubsessionError (id, "UDP forwarding disabled");
					return;
				}
				// udp forward selected; HOST defaults to the control peer
				uint16_t port = 0;
				if (!ParseSAMPort (params, SAM_PARAM_PORT, port))
				{
					SendSubsessionError (id, "Invalid port");
					return;
				}
				boost::system::error_code e;
				boost::asio::ip::address addr;
				if (params.Contains (SAM_PARAM_HOST))
				{
					addr = boost::asio::ip::make_address (params[SAM_PARAM_HOST], e);
					if (e)
					{
						SendSubsessionError (id, "Invalid IP Address in HOST");
						return;
					}
				}
				else
				{
					auto ep = m_Socket.remote_endpoint (e);
					if (e)
					{
						SendSubsessionError (id, "Socket error: cannot get remote endpoint");
						return;
					}
					addr = ep.address ();
				}
				forward = std::make_shared<boost::asio::ip::udp::endpoint> (addr, port);
			}

			// traffic from I2P is routed by port, LISTEN_PORT defaults to
			// FROM_PORT
			uint16_t listenPort = fromPort;
			if (!ParseSAMPort (params, SAM_PARAM_LISTEN_PORT, listenPort))
			{
				SendSubsessionError (id, "Invalid LISTEN_PORT");
				return;
			}
			// Java PrimarySession requires PORT for RAW/DATAGRAM subsessions and
			// rejects a duplicate (protocol, port) pair.
			if ((type == SAMSessionType::eSAMSessionTypeDatagram || type == SAMSessionType::eSAMSessionTypeRaw)
				&& !params.Contains (SAM_PARAM_PORT))
			{
				SendSubsessionError (id, "DATAGRAM/RAW subsession must specify PORT");
				return;
			}
			// Java PrimarySession keys a subsession on (STYLE, effective
			// receive protocol, LISTEN_PORT): two RAW subsessions may share a
			// port on different protocols, and DATAGRAM/DATAGRAM2/DATAGRAM3 may
			// share a port because their styles select 17/19/20.
			const auto candidateKey = MakeSAMSubsessionKey (type, receiveProtocol, listenPort);
			for (const auto & existingId : masterSession->subsessions)
			{
				auto existing = m_Owner.FindSession (existingId, m_Principal.load ());
				auto sub = std::dynamic_pointer_cast<SAMSubSession> (existing);
				if (sub && MakeSAMSubsessionKey (sub->Type, sub->inProtocol, sub->inPort) == candidateKey)
				{
					SendSubsessionError (id, "Duplicate protocol and port");
					return;
				}
			}

			// A subsession shares the primary pool. Check before creating
			// a port-scoped destination or registering any receivers.
			auto primaryDestination = masterSession->GetLocalDestination ();
			if (!primaryDestination || !primaryDestination->MatchesPeerPolicy (params))
			{
				SendSubsessionError (id, "Incompatible tunnel peer policy");
				return;
			}
			// STREAM subsessions route incoming connections by LISTEN_PORT;
			// FROM_PORT remains the outgoing source port.
			auto subsession = std::make_shared<SAMSubSession> (masterSession, id, type, listenPort, receiveProtocol);
			if (type != SAMSessionType::eSAMSessionTypeStream && !subsession->Delivery.ApplyDefaults (params))
			{
				SendSubsessionError (id, "Invalid datagram delivery options");
				return;
			}
			if (m_Owner.AddSession (subsession))
			{
				subsession->FromPort = fromPort;
				subsession->ToPort = toPort;
				subsession->Protocol = protocol;
				subsession->Header = header;
				if (type == SAMSessionType::eSAMSessionTypeDatagram || type == SAMSessionType::eSAMSessionTypeRaw)
				{
					subsession->DatagramVersion = datagramVersion;
					subsession->UDPEndpoint = forward;
					auto dest
						= primaryDestination->CreateDatagramDestination (true, datagramVersion);
					if (type == SAMSessionType::eSAMSessionTypeDatagram)
					{
						// Identity receivers use the style protocol (17/19), the
						// DATAGRAM3 sender-hash receiver protocol 20.
						if (datagramVersion == i2p::datagram::eDatagramV3)
							TrackDatagramReceiver (id,
								dest->SetHashReceiver (
									std::bind (&SAMSocket::HandleI2PDatagram3Receive, shared_from_this (),
										std::string (id), std::placeholders::_1, std::placeholders::_2,
										std::placeholders::_3, std::placeholders::_4, std::placeholders::_5,
										std::placeholders::_6),
									listenPort, receiveProtocol));
						else
							TrackDatagramReceiver (id,
								dest->SetReceiver (std::bind (&SAMSocket::HandleI2PDatagramReceive, shared_from_this (),
													   std::string (id), std::placeholders::_1, std::placeholders::_2,
													   std::placeholders::_3, std::placeholders::_4,
													   std::placeholders::_5, std::placeholders::_6),
									listenPort, receiveProtocol));
					}
					else
						TrackDatagramReceiver (id,
							dest->SetRawReceiver (
								std::bind (&SAMSocket::HandleI2PRawDatagramReceive, shared_from_this (),
									std::string (id), std::placeholders::_1, std::placeholders::_2,
									std::placeholders::_3, std::placeholders::_4, std::placeholders::_5),
								listenPort, receiveProtocol));
				}
				masterSession->subsessions.insert (std::string (id));
				SendSubsessionStatusOk (id);
			}
			else
			{
				// A STREAM subsession constructor creates its port-scoped
				// streaming destination before registration; undo it when the
				// global ID insertion wins by another session.
				subsession->StopLocalDestination ();
				SendSubsessionError (id, "Duplicate ID " + std::string (id));
			}
		}
		else
			SendSubsessionError (id, "Wrong session type");
	}

	void SAMSocket::ProcessSessionRemove (std::string_view buf)
	{
		i2p::util::Mapping params;
		if (!GetCommandParams (buf, params)) return;
		std::string id (params[SAM_PARAM_ID]);
		if (m_Version < SAM_VERSION_33) // < SAM 3.3
		{
			SendSubsessionError (id, "SESSION REMOVE is not supported");
			return;
		}
		auto session = m_Owner.FindSession (m_ID, m_Principal.load ());
		if (session && session->Type == SAMSessionType::eSAMSessionTypeMaster)
		{
			LogPrint (eLogDebug, "SAM: Subsession remove request, ", static_cast<int> (buf.size ()), " bytes");
			auto masterSession = std::static_pointer_cast<SAMMasterSession> (session);
			// An identifier SESSION ADD refuses can never name a subsession.
			// The reply helper keeps an unrepresentable ID out of the quoted
			// field, so it is passed through unchanged here.
			const bool acceptable = !id.empty () && IsAcceptableSAMSessionName (id);
			if (!acceptable || !masterSession->subsessions.erase (id))
			{
				SendSubsessionError (id, "ID not found");
				return;
			}
			ResetDatagramReceivers (id);
			m_Owner.CloseSession (id, m_Principal.load ());
			SendSubsessionStatusOk (id);
		}
		else
			SendSubsessionError (id, "Not a PRIMARY session");
	}

	void SAMSocket::ProcessPing (std::string_view text)
	{
		// The ping payload is arbitrary client input and never needed in a
		// diagnostic.
		LogPrint (eLogDebug, "SAM: Ping request, ", static_cast<int> (text.size ()), " bytes");
		SendMessageReply (MakeSAMControlReply (SAMControlCommand::eSAMControlCommandPing, SAM_PING, text), false);
	}

	void SAMSocket::SendReplyWithMessage (const char * reply, const std::string & msg, bool close)
	{
		const int formatted = std::snprintf (m_Buffer, SAM_SOCKET_BUFFER_SIZE, reply, msg.c_str ());
		const size_t len
			= formatted <= 0 ? 0 : std::min<size_t> (static_cast<size_t> (formatted), SAM_SOCKET_BUFFER_SIZE - 1);
		SendMessageReply ({ m_Buffer, len }, close);
	}

	void SAMSocket::SendSubsessionStatusOk (std::string_view id)
	{
		// The identifier is client input and lands in a quoted SESSION STATUS
		// field. One that cannot be represented there (it can only come from
		// a command SESSION ADD refused) is reported empty instead of
		// splitting the reply line.
		const std::string value (IsAcceptableSAMSessionName (id) ? id : std::string_view ());
		const int formatted
			= std::snprintf (m_Buffer, SAM_SOCKET_BUFFER_SIZE, SAM_SUBSESSION_STATUS_OK, value.c_str ());
		const size_t len
			= formatted <= 0 ? 0 : std::min<size_t> (static_cast<size_t> (formatted), SAM_SOCKET_BUFFER_SIZE - 1);
		SendMessageReply ({ m_Buffer, len }, false);
	}

	void SAMSocket::SendSubsessionError (std::string_view id, std::string_view msg)
	{
		const std::string idValue (IsAcceptableSAMSessionName (id) ? id : std::string_view ()), message (msg);
		const int formatted = std::snprintf (
			m_Buffer, SAM_SOCKET_BUFFER_SIZE, SAM_SUBSESSION_STATUS_ERROR, idValue.c_str (), message.c_str ());
		const size_t len
			= formatted <= 0 ? 0 : std::min<size_t> (static_cast<size_t> (formatted), SAM_SOCKET_BUFFER_SIZE - 1);
		SendMessageReply ({ m_Buffer, len }, false);
	}

	void SAMSocket::SendSessionI2PError (const std::string & msg, bool close)
	{
		LogPrint (eLogError, "SAM: Session I2P error");
		SendReplyWithMessage (SAM_SESSION_STATUS_I2P_ERROR, msg, close);
	}

	void SAMSocket::SendStreamI2PError (const std::string & msg)
	{
		LogPrint (eLogError, "SAM: Stream I2P error");
		SendReplyWithMessage (SAM_STREAM_STATUS_I2P_ERROR, msg, true);
	}

	void SAMSocket::SendStreamCantReachPeer (const std::string & msg)
	{
		SendReplyWithMessage (SAM_STREAM_STATUS_CANT_REACH_PEER, msg, true);
	}

	void SAMSocket::SendNamingLookupReply (
		const std::string & name, const std::shared_ptr<i2p::data::LeaseSet> & leaseSet, bool options)
	{
		if (!leaseSet || !leaseSet->IsValid () || leaseSet->IsExpired () || !leaseSet->GetIdentity ())
			return SendMessageReply (MakeSAMNamingReply (name, { }), false);
		auto identity = leaseSet->GetIdentity ();
		const auto * ls2 = options ? dynamic_cast<const i2p::data::LeaseSet2 *> (leaseSet.get ()) : nullptr;
		SendMessageReply (
			MakeSAMNamingReply (name, identity->ToBase64 (), ls2 ? &ls2->GetProperties () : nullptr), false);
	}

	i2p::util::Mapping SAMSocket::ExtractParams (std::string_view buf)
	{
		// Shared grammar: ParseSAMParams() also reports duplicate keys and
		// treats a bare token as true, which SAMSocket::GetCommandParams()
		// consumes. Admission needs the full result, not this view.
		return ParseSAMParams (buf).values;
	}

	void SAMSocket::Receive ()
	{
		if (m_SocketType == SAMSocketType::eSAMSocketTypeTerminated || m_Owner.m_Stopping.load ()) return;
		if (m_SocketType == SAMSocketType::eSAMSocketTypeStream)
		{
			// A stream socket carries payload, not commands: the control
			// deadlines only apply to the control phases.
			CancelControlDeadline ();
			if (m_IsReceiving) return;
			size_t bufSize = SAM_SOCKET_BUFFER_SIZE;
			size_t unsentSize = m_Stream ? m_Stream->GetSendBufferSize () : 0;
			if (unsentSize)
			{
				if (unsentSize >= SAM_STREAM_MAX_SEND_BUFFER_SIZE) return; // buffer is full
				if (unsentSize > SAM_STREAM_MAX_SEND_BUFFER_SIZE - SAM_SOCKET_BUFFER_SIZE)
					bufSize = SAM_STREAM_MAX_SEND_BUFFER_SIZE - unsentSize;
			}
			m_IsReceiving = true;
			m_Wire.ReadSome (m_Socket, boost::asio::buffer (m_Buffer, bufSize),
				std::bind (
					&SAMSocket::HandleReceived, shared_from_this (), std::placeholders::_1, std::placeholders::_2));
		}
		else
		{
			if (m_IsReading || m_IsReplyQueued || m_IsCommandPending) return;
			if (m_SocketType != SAMSocketType::eSAMSocketTypeUnknown
				&& m_SocketType != SAMSocketType::eSAMSocketTypeSession)
				return; // acceptors/forwarders only start reading when a stream arrives
			size_t capacity = SAM_SOCKET_BUFFER_SIZE - m_InputSize;
			if (!capacity)
			{
				LogPrint (eLogError, "SAM: Control input buffer is full");
				Terminate ("SAM: control input overflow");
				return;
			}
			// By default only HELLO and partial frames have a deadline.
			// Active session probes are a separate opt-in policy.
			if (!m_IsHandshakeDone)
				ArmControlDeadline (SAM_CONTROL_HELLO_TIMEOUT, "HELLO timeout");
			else if (m_InputSize)
				ArmControlDeadline (SAM_CONTROL_PARTIAL_TIMEOUT, "incomplete command");
			else
			{
				CancelControlDeadline ();
				if (m_Probe.expected.empty ()) ArmSessionProbe ();
			}
			m_IsReading = true;
			m_ControlReadOffset = m_InputSize;
			m_Wire.ReadSome (m_Socket, boost::asio::buffer (m_InputBuffer + m_ControlReadOffset, capacity),
				std::bind (
					&SAMSocket::HandleMessage, shared_from_this (), std::placeholders::_1, std::placeholders::_2));
		}
	}

	void SAMSocket::ReceiveForwardMonitor ()
	{
		if (m_SocketType != SAMSocketType::eSAMSocketTypeForward || m_Owner.m_Stopping.load ()) return;
		if (m_IsReading) return;
		m_IsReading = true;
		m_Wire.ReadSome (m_Socket, boost::asio::buffer (m_Buffer, 1),
			std::bind (
				&SAMSocket::HandleForwardMonitor, shared_from_this (), std::placeholders::_1, std::placeholders::_2));
	}

	void SAMSocket::HandleForwardMonitor (const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		m_IsReading = false;
		if (m_SocketType != SAMSocketType::eSAMSocketTypeForward || m_Owner.m_Stopping.load ()) return;
		if (ecode)
		{
			if (ecode != boost::asio::error::operation_aborted) Terminate ("SAM: forward control connection closed");
			return;
		}
		if (!bytes_transferred)
		{
			Terminate ("SAM: connection closed");
			return;
		}
		// Forwarder control sockets carry no commands. Discard unexpected
		// bytes and keep waiting for EOF so peer closure still cleans up.
		ReceiveForwardMonitor ();
	}

	void SAMSocket::HandleReceived (const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		m_IsReceiving = false;
		if (ecode)
		{
			LogPrint (eLogError, "SAM: Read error: ", ecode.message ());
			if (ecode != boost::asio::error::operation_aborted) Terminate ("read error");
		}
		else
		{
			if (!bytes_transferred)
			{
				Terminate ("SAM: connection closed");
				return;
			}
			if (m_Stream)
			{
				m_Stream->AsyncSend ((uint8_t *)m_Buffer, bytes_transferred,
					std::bind (&SAMSocket::HandleStreamSend, shared_from_this (), std::placeholders::_1));
				Receive ();
			}
			else
				Terminate ("No Stream Remaining");
		}
	}

	void SAMSocket::I2PReceive ()
	{
		if (m_Stream && !m_IsI2PReceiving)
		{
			if (m_Stream->GetStatus () == i2p::stream::eStreamStatusNew
				|| m_Stream->GetStatus () == i2p::stream::eStreamStatusOpen) // regular
			{
				m_IsI2PReceiving = true;
				auto weak = weak_from_this ();
				std::weak_ptr<i2p::stream::Stream> expected = m_Stream;
				m_Stream->AsyncReceive (
					boost::asio::buffer (m_StreamBuffer, SAM_STREAM_BUFFER_SIZE),
					[weak, expected] (const boost::system::error_code & ecode, std::size_t bytes_transferred)
					{
						auto socket = weak.lock ();
						if (!socket || socket->m_Owner.IsStopping ()) return;
						boost::asio::post (socket->m_Owner.GetService (),
							[socket, expected, ecode, bytes_transferred] ()
							{
								if (socket->m_SocketType == SAMSocketType::eSAMSocketTypeTerminated
									|| socket->m_Owner.IsStopping ())
									return;
								auto current = expected.lock ();
								if (!current || socket->m_Stream != current) return;
								socket->HandleI2PReceiveOnService (ecode, bytes_transferred);
							});
					},
					SAM_SOCKET_CONNECTION_MAX_IDLE);
			}
			else // closed by peer
			{
				auto buff = std::make_shared<uint8_t[]> (SAM_STREAM_BUFFER_SIZE);
				auto weak = weak_from_this ();
				std::weak_ptr<i2p::stream::Stream> expected = m_Stream;
				// ReadSome owns the receive queue: drain it on the stream's
				// executor and return to the SAM service to finish the socket.
				m_Stream->AsyncReadSome (buff.get (), SAM_STREAM_BUFFER_SIZE,
					[weak, expected, buff] (const boost::system::error_code & ecode, std::size_t len) mutable
					{
						auto socket = weak.lock ();
						if (!socket || socket->m_Owner.IsStopping ()) return;
						boost::asio::post (socket->m_Owner.GetService (),
							[socket, expected, buff = std::move (buff), ecode, len] () mutable
							{
								if (socket->m_SocketType == SAMSocketType::eSAMSocketTypeTerminated
									|| socket->m_Owner.IsStopping ())
									return;
								auto current = expected.lock ();
								if (!current || socket->m_Stream != current) return;
								if (ecode)
								{
									socket->Terminate ("no more data");
									return;
								}
								if (len > 0) // still some data
								{
									auto s = socket;
									socket->QueueI2PWrite (std::move (buff), len,
										[s] (const boost::system::error_code &) { s->Terminate ("no more data"); });
								}
								else // no more data
									socket->Terminate ("no more data");
							});
					});
			}
		}
	}

	void SAMSocket::WriteI2PDataImmediate (std::shared_ptr<uint8_t[]> buff, size_t sz)
	{
		QueueI2PData (std::move (buff), sz);
	}

	void SAMSocket::WriteI2PData (size_t sz)
	{
		QueueI2PData (m_StreamBuffer, sz);
	}

	void SAMSocket::QueueI2PData (const uint8_t * data, size_t len)
	{
		if (!data || !len) return;
		auto buff = std::make_shared<uint8_t[]> (len);
		memcpy (buff.get (), data, len);
		QueueI2PData (std::move (buff), len);
	}

	void SAMSocket::QueueI2PData (std::shared_ptr<uint8_t[]> buff, size_t len)
	{
		QueueI2PWrite (std::move (buff), len, std::function<void (const boost::system::error_code &)> ());
	}

	void SAMSocket::QueueI2PWrite (
		std::shared_ptr<uint8_t[]> buff, size_t len, std::function<void (const boost::system::error_code &)> && onSent)
	{
		if (!buff || !len) return;
		if (m_SocketType == SAMSocketType::eSAMSocketTypeTerminated) return;
		if (m_WriteQueue.size () >= 128) return Terminate ("SAM: write queue full");
		m_WriteQueue.push_back (OutputBuffer { std::move (buff), len, std::move (onSent) });
		if (!m_IsWriting) StartNextI2PWrite ();
	}

	void SAMSocket::StartNextI2PWrite ()
	{
		if (m_IsWriting || m_WriteQueue.empty ()) return;
		if (m_SocketType == SAMSocketType::eSAMSocketTypeTerminated)
		{
			m_WriteQueue.clear ();
			return;
		}
		OutputBuffer buffer = m_WriteQueue.front ();
		m_IsWriting = true;
		m_Wire.ArmWrite (m_Socket,
			[weak = weak_from_this ()]
			{
				if (auto s = weak.lock ()) s->Terminate ("SAM: write timeout");
			});
		m_Wire.Write (m_Socket, boost::asio::buffer (buffer.data.get (), buffer.length),
			[s = shared_from_this (), buffer] (const boost::system::error_code & ec, std::size_t bytes_transferred)
			{
				(void)buffer; // keep the bytes alive until the completion handler runs
				s->m_Wire.CancelWrite ();
				s->HandleI2PWriteCompleted (ec, bytes_transferred);
			});
	}

	void SAMSocket::HandleI2PWriteCompleted (const boost::system::error_code & ec, std::size_t)
	{
		std::function<void (const boost::system::error_code &)> onSent;
		if (!m_WriteQueue.empty ())
		{
			onSent = std::move (m_WriteQueue.front ().onSent);
			m_WriteQueue.pop_front ();
		}
		m_IsWriting = false;
		if (ec)
		{
			m_WriteQueue.clear ();
			if (onSent)
				onSent (ec);
			else if (ec != boost::asio::error::operation_aborted)
			{
				LogPrint (eLogError, "SAM: Socket write error: ", ec.message ());
				Terminate ("socket write error");
			}
			return;
		}
		if (onSent) onSent (ec);
		StartNextI2PWrite ();
	}

	void SAMSocket::HandleI2PReceive (const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		auto s = shared_from_this ();
		boost::asio::post (m_Owner.GetService (),
			[s, ecode, bytes_transferred] () { s->HandleI2PReceiveOnService (ecode, bytes_transferred); });
	}

	void SAMSocket::HandleI2PReceiveOnService (const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		m_IsI2PReceiving = false;
		if (ecode)
		{
			LogPrint (eLogError, "SAM: Stream read error: ", ecode.message ());
			if (ecode != boost::asio::error::operation_aborted)
			{
				if (bytes_transferred > 0)
				{
					auto buff = std::make_shared<uint8_t[]> (bytes_transferred);
					memcpy (buff.get (), m_StreamBuffer, bytes_transferred);
					auto s = shared_from_this ();
					QueueI2PWrite (std::move (buff), bytes_transferred,
						[s] (const boost::system::error_code &) { s->Terminate ("stream read error"); });
				}
				else
					Terminate ("stream read error");
			}
			else
				Terminate ("stream read error (op aborted)");
		}
		else
		{
			if (m_SocketType != SAMSocketType::eSAMSocketTypeTerminated)
			{
				if (bytes_transferred > 0) WriteI2PData (bytes_transferred);
				// The write queue owns the copy, so the next read can start
				// immediately and output order is preserved.
				I2PReceive ();
			}
		}
	}

	void SAMSocket::HandleI2PAccept (std::shared_ptr<i2p::stream::Stream> stream)
	{
		auto s = shared_from_this ();
		boost::asio::post (m_Owner.GetService (),
			[s, stream = std::move (stream)] () mutable { s->HandleI2PAcceptOnService (std::move (stream)); });
	}

	bool SAMSocket::ArmAcceptorOnService (
		const std::shared_ptr<SAMSession> & session, const std::shared_ptr<SAMSocket> & socket)
	{
		if (!session || !socket) return false;
		if (session->closed.load () || session->m_Bridge.IsStopping ()) return false;
		if (socket->m_SocketType != SAMSocketType::eSAMSocketTypeAcceptor) return false;
		if (!SAMStreamDirectionAllowsReceive (session->Direction)) return false;
		auto localDest = session->GetLocalDestination ();
		if (!localDest) return false;
		const uint16_t listenPort = socket->m_ListenPort;
		auto streamDest = localDest->GetStreamingDestination (listenPort);
		if (!streamDest && listenPort)
		{
			streamDest = localDest->CreateStreamingDestination (listenPort);
			if (streamDest) streamDest->Start ();
		}
		if (!streamDest) return false;
		// One SAM ACCEPT is armed per port; queued sockets wait in the
		// session queue until the armed one is consumed or torn down.
		if (streamDest->IsAcceptorSet ()) return false;
		try
		{
			const auto token
				= streamDest->AcceptOnce (std::bind (&SAMSocket::HandleI2PAccept, socket, std::placeholders::_1));
			socket->m_ArmedAcceptorDestination = streamDest;
			socket->m_ArmedAcceptorToken = token;
		}
		catch (const std::exception &)
		{
			return false;
		}
		socket->m_IsAccepting = true;
		return true;
	}

	void SAMSocket::ArmQueuedAcceptOnService (const std::shared_ptr<SAMSession> & session, uint16_t listenPort)
	{
		if (!session || session->closed.load () || session->m_Bridge.IsStopping ()) return;
		if (session->m_Bridge.FindSession (session->Name, session->principal) != session) return;
		for (;;)
		{
			auto next = session->TakeNextAcceptOnPort (listenPort);
			if (!next) return;
			if (next->GetSocketType () == SAMSocketType::eSAMSocketTypeAcceptor && ArmAcceptorOnService (session, next))
				return;
			next->Terminate (nullptr);
		}
	}

	void SAMSocket::RearmQueuedAccept (uint16_t listenPort)
	{
		auto session = m_Owner.FindSession (m_ID, m_Principal.load ());
		if (!session) return;
		LogPrint (eLogDebug, "SAM: Re-arming a queued ACCEPT on port ", listenPort);
		// Arm on the SAM service: Terminate can run inside a destination
		// callback, where the streaming destination must not be touched.
		boost::asio::post (
			m_Owner.GetService (), [session, listenPort] () { ArmQueuedAcceptOnService (session, listenPort); });
	}

	void SAMSocket::HandleI2PAcceptOnService (std::shared_ptr<i2p::stream::Stream> stream)
	{
		// The one-shot registration has been consumed (or reset) before
		// this callback runs; clear its stale token so a later Terminate
		// cannot look up a reused identity.
		m_ArmedAcceptorToken = 0;
		m_ArmedAcceptorDestination.reset ();
		if (stream && (m_SocketType == SAMSocketType::eSAMSocketTypeTerminated || !m_Socket.is_open ()))
		{
			LogPrint (eLogWarning, "SAM: Incoming stream arrived for a closed acceptor");
			stream->AsyncClose ();
			if (m_SocketType != SAMSocketType::eSAMSocketTypeTerminated) Terminate ("SAM: acceptor socket closed");
			return;
		}
		if (!stream)
		{
			if (m_SocketType != SAMSocketType::eSAMSocketTypeTerminated)
			{
				LogPrint (eLogWarning, "SAM: I2P acceptor has been reset");
				Terminate ("SAM: acceptor reset");
			}
			return;
		}
		auto session = m_Owner.FindSession (m_ID, m_Principal.load ());
		if (!session || !SAMStreamDirectionAllowsReceive (session->Direction))
		{
			LogPrint (eLogWarning, "SAM: Incoming stream refused for non-receiving session");
			stream->AsyncClose ();
			// Leave m_IsAccepting set so Terminate re-arms the next queued
			// ACCEPT for this port.
			Terminate ("SAM: incoming stream refused");
			return;
		}
		LogPrint (eLogDebug, "SAM: Incoming I2P connection for session ", m_ID);
		m_SocketType = SAMSocketType::eSAMSocketTypeStream;
		CancelControlDeadline ();
		m_IsAccepting = false;
		m_Stream = stream;
		auto remoteIdentity = stream->GetRemoteIdentity ();
		if (remoteIdentity) context.GetAddressBook ().InsertFullAddress (remoteIdentity);
		// Re-arm the next pending ACCEPT of *this* listen port. Queued
		// acceptors of other ports stay queued; a subsession's ACCEPT must
		// never be armed on another port's destination.
		ArmQueuedAcceptOnService (session, m_ListenPort);
		if (!m_IsSilent)
		{
			if (!remoteIdentity)
			{
				LogPrint (eLogError, "SAM: Incoming stream has no remote identity");
				stream->AsyncClose ();
				Terminate ("SAM: incoming stream missing identity");
				return;
			}
			// get remote peer address
			std::string ident = remoteIdentity->ToBase64 ();
			if (m_Version >= SAM_VERSION_32)
			{
				// SAMv3Handler.notifyStreamIncomingConnection(): peer port then
				// local port
				ident.append (" FROM_PORT=");
				ident.append (std::to_string (stream->GetRemotePort ()));
				ident.append (" TO_PORT=");
				ident.append (std::to_string (stream->GetLocalPort ()));
			}
			ident.push_back ('\n');
			// send remote peer address back to client like received from
			// stream
			QueueI2PData (reinterpret_cast<const uint8_t *> (ident.data ()), ident.size ());
		}
		// The socket was an acceptor and did not read commands; start the
		// client->I2P direction now that it carries stream payload.
		if (m_SocketType != SAMSocketType::eSAMSocketTypeTerminated) Receive ();
		I2PReceive ();
	}

	void SAMSocket::HandleI2PForward (std::shared_ptr<i2p::stream::Stream> stream, boost::asio::ip::tcp::endpoint ep)
	{
		auto s = shared_from_this ();
		boost::asio::post (m_Owner.GetService (),
			[s, stream = std::move (stream), ep] () mutable { s->HandleI2PForwardOnService (std::move (stream), ep); });
	}

	void SAMSocket::HandleI2PForwardOnService (
		std::shared_ptr<i2p::stream::Stream> stream, boost::asio::ip::tcp::endpoint ep)
	{
		auto session = m_Owner.FindSession (m_ID, m_Principal.load ());
		if (!stream)
		{
			if (m_SocketType != SAMSocketType::eSAMSocketTypeTerminated)
			{
				LogPrint (eLogWarning, "SAM: I2P forward acceptor has been reset");
				Terminate ("SAM: forward acceptor reset");
			}
			return;
		}
		if (!session || !SAMStreamDirectionAllowsReceive (session->Direction) || m_Owner.IsStopping ()
			|| m_SocketType == SAMSocketType::eSAMSocketTypeTerminated)
		{
			LogPrint (eLogWarning, "SAM: Incoming forward refused for non-receiving session");
			stream->AsyncClose ();
			return;
		}
		LogPrint (eLogDebug, "SAM: Incoming forward I2P connection for session ", m_ID);
		auto newSocket = std::make_shared<SAMSocket> (m_Owner);
		newSocket->m_Principal.store (m_Principal.load ());
		newSocket->SetSocketType (SAMSocketType::eSAMSocketTypeStream);
		newSocket->SetID (m_ID);
		newSocket->m_Version = m_Version;
		auto weakSelf = weak_from_this ();
		const bool silent = m_IsSilent;
		const int version = m_Version;
		// Retain the accepted I2P stream before connecting so a timeout or
		// late failure closes it through the socket owner.
		newSocket->m_Stream = stream;
		// Add before connecting so bridge stop can terminate the pending
		// socket and cancel the connect.
		m_Owner.AddSocket (newSocket);
		newSocket->m_Timer.expires_after (std::chrono::milliseconds (SAM_STREAM_CONNECT_TIMEOUT));
		newSocket->m_Timer.async_wait (
			[weakNew = newSocket->weak_from_this (), weakSelf] (const boost::system::error_code & ec)
			{
				if (ec) return;
				if (auto socket = weakNew.lock ())
				{
					socket->Terminate ("SAM: forward connect timeout");
					if (auto forwarder = weakSelf.lock ();
						forwarder && forwarder->m_SocketType != SAMSocketType::eSAMSocketTypeTerminated)
						forwarder->Terminate ("SAM: forward connect failed");
				}
			});
		newSocket->GetSocket ().async_connect (ep,
			[weakSelf, newSocket, stream, silent, version, ep] (const boost::system::error_code & ecode)
			{
				newSocket->m_Timer.cancel ();
				if (newSocket->GetSocketType () == SAMSocketType::eSAMSocketTypeTerminated)
				{
					stream->AsyncClose ();
					return;
				}
				auto forwarder = weakSelf.lock ();
				if (ecode || !forwarder || forwarder->m_SocketType == SAMSocketType::eSAMSocketTypeTerminated
					|| forwarder->m_Owner.m_Stopping.load ())
				{
					stream->AsyncClose ();
					newSocket->Terminate ("SAM: forward connect failed");
					if (forwarder && forwarder->m_SocketType != SAMSocketType::eSAMSocketTypeTerminated)
						forwarder->Terminate ("SAM: forward connect failed");
					return;
				}
				{
					std::lock_guard lock (newSocket->m_IDMutex);
					newSocket->m_ConnectedPeer = ep;
				}
				if (!silent)
				{
					auto remoteIdentity = stream->GetRemoteIdentity ();
					if (!remoteIdentity)
					{
						LogPrint (eLogError, "SAM: Forwarded stream has no remote identity");
						stream->AsyncClose ();
						newSocket->Terminate ("SAM: forwarded stream missing identity");
						return;
					}
					std::string dest = remoteIdentity->ToBase64 ();
					if (version >= SAM_VERSION_32)
					{
						dest.append (" FROM_PORT=");
						dest.append (std::to_string (stream->GetRemotePort ()));
						dest.append (" TO_PORT=");
						dest.append (std::to_string (stream->GetLocalPort ()));
					}
					if (dest.length () + 1 > SAM_STREAM_BUFFER_SIZE)
					{
						LogPrint (eLogError, "SAM: Remote identity is too long ", dest.length ());
						newSocket->Terminate ("SAM: remote identity too long");
						return;
					}
					dest.push_back ('\n');
					// send identity like it has been received from stream
					newSocket->QueueI2PData (reinterpret_cast<const uint8_t *> (dest.data ()), dest.size ());
					if (newSocket->GetSocketType () == SAMSocketType::eSAMSocketTypeTerminated) return;
				}
				newSocket->Receive ();
				newSocket->I2PReceive ();
			});
	}

	// Charge the copy before crossing executors. The reservation
	// follows the handler even if the SAM queue is never drained.
	template <typename Origin, typename Handler>
	void SAMSocket::PostDatagram (std::string sessionID, const Origin & origin, uint16_t fromPort, uint16_t toPort,
		const uint8_t * buf, size_t len, Handler handler)
	{
		if (m_Owner.m_Stopping.load () || len > i2p::datagram::MAX_DATAGRAM_SIZE || (len && !buf)) return;
		auto posts = m_Owner.m_DatagramPosts;
		auto count = posts->load ();
		do
		{
			if (count >= SAM_MAX_DATAGRAM_POSTS) return;
		} while (!posts->compare_exchange_weak (count, count + 1));
		auto reservation = i2p::modern::ScopeExit ([posts] { posts->fetch_sub (1); });
		std::weak_ptr<SAMSession> session = m_Owner.FindSession (sessionID, m_Principal.load ());
		if (session.expired ()) return;
		std::vector<uint8_t> payload;
		if (len) payload.assign (buf, buf + len);
		boost::asio::post (m_Owner.GetService (),
			[s = shared_from_this (), session, sessionID = std::move (sessionID), origin, fromPort, toPort, handler,
				reservation = std::move (reservation), payload = std::move (payload)] () mutable
			{
				(void)reservation;
				// Removal can free a name for another subsession
				// on the same live control socket.
				auto original = session.lock ();
				if (!original || s->m_Owner.m_Stopping.load ()
					|| s->GetSocketType () == SAMSocketType::eSAMSocketTypeTerminated
					|| s->m_Owner.FindSession (sessionID, s->m_Principal.load ()) != original)
					return;
				std::invoke (handler, *s, std::move (sessionID), origin, fromPort, toPort, std::move (payload));
			});
	}

	void SAMSocket::HandleI2PDatagramReceive (std::string sessionID, const i2p::data::IdentityEx & from,
		uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len, const i2p::util::Mapping *)
	{
		PostDatagram (
			std::move (sessionID), from, fromPort, toPort, buf, len, &SAMSocket::HandleI2PDatagramReceiveOnService);
	}

	void SAMSocket::HandleI2PDatagramReceiveOnService (std::string sessionID, const i2p::data::IdentityEx & from,
		uint16_t fromPort, uint16_t toPort, std::vector<uint8_t> payload)
	{
		size_t len = payload.size ();
		const uint8_t * buf = payload.empty () ? nullptr : payload.data ();
		LogPrint (eLogDebug, "SAM: Datagram received ", len);
		auto session = m_Owner.FindSession (sessionID, m_Principal.load ());
		if (session)
		{
			auto base64 = (session->DatagramVersion == i2p::datagram::eDatagramV3) ? from.GetIdentHash ().ToBase64 ()
																				   : from.ToBase64 ();
			auto ep = session->UDPEndpoint;
			if (ep)
			{
				// udp forward enabled: destination [FROM_PORT TO_PORT] LF payload
				// (SAMv3DatagramSession.receiveDatagramBytes; SAM 3.2+ ports).
				std::string header = base64;
				if (m_Version >= SAM_VERSION_32)
				{
					header += " FROM_PORT=";
					header += std::to_string (fromPort);
					header += " TO_PORT=";
					header += std::to_string (toPort);
				}
				header.push_back ('\n');
				m_Owner.SendTo ({ { (const uint8_t *)header.data (), header.size () }, { buf, len } }, *ep);
			}
			else
			{
				int l;
				if (m_Version >= SAM_VERSION_32)
				{
					l = std::snprintf ((char *)m_StreamBuffer, SAM_STREAM_BUFFER_SIZE, SAM_DATAGRAM_RECEIVED_PORTS,
						base64.c_str (), (long unsigned int)len, (unsigned)fromPort, (unsigned)toPort);
				}
				else
				{
					l = std::snprintf ((char *)m_StreamBuffer, SAM_STREAM_BUFFER_SIZE, SAM_DATAGRAM_RECEIVED,
						base64.c_str (), (long unsigned int)len);
				}
				if (l < 0 || (size_t)l >= SAM_STREAM_BUFFER_SIZE)
					LogPrint (eLogWarning, "SAM: Datagram header exceeds buffer, dropped");
				else if (len <= SAM_STREAM_BUFFER_SIZE - (size_t)l)
				{
					if (len) memcpy (m_StreamBuffer + l, buf, len);
					WriteI2PData (len + l);
				}
				else
					LogPrint (eLogWarning, "SAM: Received datagram size ", len, " exceeds buffer");
			}
		}
	}

	void SAMSocket::HandleI2PDatagram3Receive (std::string sessionID, const i2p::data::IdentHash & from,
		uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len, const i2p::util::Mapping *)
	{
		PostDatagram (
			std::move (sessionID), from, fromPort, toPort, buf, len, &SAMSocket::HandleI2PDatagram3ReceiveOnService);
	}

	void SAMSocket::HandleI2PDatagram3ReceiveOnService (std::string sessionID, const i2p::data::IdentHash & from,
		uint16_t fromPort, uint16_t toPort, std::vector<uint8_t> payload)
	{
		size_t len = payload.size ();
		const uint8_t * buf = payload.empty () ? nullptr : payload.data ();
		// Datagram3 has only the sender hash
		// (SAMv3DatagramSession.receiveDatagramBytes(Hash,...)).
		LogPrint (eLogDebug, "SAM: Datagram3 received ", len);
		auto session = m_Owner.FindSession (sessionID, m_Principal.load ());
		if (session)
		{
			auto base64 = from.ToBase64 ();
			auto ep = session->UDPEndpoint;
			if (ep)
			{
				// send to remote endpoint: sender hash [FROM_PORT TO_PORT] LF
				// payload
				std::string header = base64;
				if (m_Version >= SAM_VERSION_32)
				{
					header += " FROM_PORT=";
					header += std::to_string (fromPort);
					header += " TO_PORT=";
					header += std::to_string (toPort);
				}
				header.push_back ('\n');
				m_Owner.SendTo ({ { (const uint8_t *)header.data (), header.size () }, { buf, len } }, *ep);
			}
			else
			{
				int l;
				if (m_Version >= SAM_VERSION_32)
				{
					l = std::snprintf ((char *)m_StreamBuffer, SAM_STREAM_BUFFER_SIZE, SAM_DATAGRAM_RECEIVED_PORTS,
						base64.c_str (), (long unsigned int)len, (unsigned)fromPort, (unsigned)toPort);
				}
				else
				{
					l = std::snprintf ((char *)m_StreamBuffer, SAM_STREAM_BUFFER_SIZE, SAM_DATAGRAM_RECEIVED,
						base64.c_str (), (long unsigned int)len);
				}
				if (l < 0 || (size_t)l >= SAM_STREAM_BUFFER_SIZE)
					LogPrint (eLogWarning, "SAM: Datagram3 header exceeds buffer, dropped");
				else if (len <= SAM_STREAM_BUFFER_SIZE - (size_t)l)
				{
					if (len) memcpy (m_StreamBuffer + l, buf, len);
					WriteI2PData (len + l);
				}
				else
					LogPrint (eLogWarning, "SAM: Received datagram3 size ", len, " exceeds buffer");
			}
		}
	}

	void SAMSocket::HandleI2PRawDatagramReceive (
		std::string sessionID, uint8_t protocol, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
	{
		PostDatagram (std::move (sessionID), protocol, fromPort, toPort, buf, len,
			&SAMSocket::HandleI2PRawDatagramReceiveOnService);
	}

	void SAMSocket::HandleI2PRawDatagramReceiveOnService (
		std::string sessionID, uint8_t protocol, uint16_t fromPort, uint16_t toPort, std::vector<uint8_t> payload)
	{
		size_t len = payload.size ();
		const uint8_t * buf = payload.empty () ? nullptr : payload.data ();
		LogPrint (eLogDebug, "SAM: Raw datagram received ", len);
		auto session = m_Owner.FindSession (sessionID, m_Principal.load ());
		if (session)
		{
			auto ep = session->UDPEndpoint;
			if (ep)
			{
				// HEADER=true (SAM 3.2+, RAW only): prepend the I2CP metadata
				// line, matching SAMv3RawSession.receiveRawBytes.
				if (session->Header)
				{
					char header[64];
					int l = std::snprintf (header, sizeof (header), "PROTOCOL=%u FROM_PORT=%u TO_PORT=%u\n",
						(unsigned)protocol, (unsigned)fromPort, (unsigned)toPort);
					if (l > 0 && (size_t)l < sizeof (header))
						m_Owner.SendTo ({ { (const uint8_t *)header, (size_t)l }, { buf, len } }, *ep);
					else
						LogPrint (eLogWarning, "SAM: Raw datagram header too long");
				}
				else
					m_Owner.SendTo ({ { buf, len } }, *ep);
			}
			else
			{
				int l;
				if (m_Version >= SAM_VERSION_32)
				{
					l = std::snprintf ((char *)m_StreamBuffer, SAM_STREAM_BUFFER_SIZE, SAM_RAW_RECEIVED_PORTS,
						(long unsigned int)len, (unsigned)protocol, (unsigned)fromPort, (unsigned)toPort);
				}
				else
				{
					l = std::snprintf (
						(char *)m_StreamBuffer, SAM_STREAM_BUFFER_SIZE, SAM_RAW_RECEIVED, (long unsigned int)len);
				}
				if (l < 0 || (size_t)l >= SAM_STREAM_BUFFER_SIZE)
					LogPrint (eLogWarning, "SAM: Raw received header exceeds buffer, dropped");
				else if (len <= SAM_STREAM_BUFFER_SIZE - (size_t)l)
				{
					if (len) memcpy (m_StreamBuffer + l, buf, len);
					WriteI2PData (len + l);
				}
				else
					LogPrint (eLogWarning, "SAM: Received raw datagram size ", len, " exceeds buffer");
			}
		}
	}

	void SAMSocket::HandleStreamSend (const boost::system::error_code & ec)
	{
		boost::asio::post (m_Owner.GetService (),
			std::bind (!ec ? &SAMSocket::Receive : &SAMSocket::TerminateClose, shared_from_this ()));
	}

	SAMSession::SAMSession (SAMBridge & parent, std::string_view id, SAMSessionType type)
		: m_Bridge (parent)
		, Name (id)
		, Type (type)
		, DatagramVersion (i2p::datagram::eDatagramV1)
	{
	}

	bool SAMSession::EnqueueAccept (const std::shared_ptr<SAMSocket> & socket, uint64_t now)
	{
		if (!socket) return false;
		std::lock_guard<std::mutex> l (acceptQueueMutex);
		if (acceptQueue.size () >= SAM_SESSION_MAX_ACCEPT_QUEUE_SIZE) return false;
		acceptQueue.emplace_back (socket, now);
		return true;
	}

	void SAMSession::RemoveAccept (const std::shared_ptr<SAMSocket> & socket)
	{
		if (!socket) return;
		std::lock_guard<std::mutex> l (acceptQueueMutex);
		acceptQueue.remove_if ([&socket] (const auto & item) { return item.first == socket; });
	}

	std::shared_ptr<SAMSocket> SAMSession::TakeNextAccept (
		uint64_t /*now*/, std::list<std::shared_ptr<SAMSocket>> & /*expired*/)
	{
		std::lock_guard<std::mutex> l (acceptQueueMutex);
		if (acceptQueue.empty ()) return nullptr;
		auto socket = acceptQueue.front ().first;
		acceptQueue.pop_front ();
		return socket;
	}

	std::size_t SAMSession::GetAcceptQueueSize () const
	{
		std::lock_guard<std::mutex> l (acceptQueueMutex);
		return acceptQueue.size ();
	}

	std::shared_ptr<SAMSocket> SAMSession::TakeNextAcceptOnPort (uint16_t port)
	{
		std::lock_guard<std::mutex> l (acceptQueueMutex);
		for (auto it = acceptQueue.begin (); it != acceptQueue.end (); ++it)
		{
			if (it->first && it->first->GetAcceptListenPort () == port)
			{
				auto socket = it->first;
				acceptQueue.erase (it);
				return socket;
			}
		}
		return nullptr;
	}

	bool SAMSession::IsForwarding (uint16_t port) const
	{
		std::lock_guard<std::mutex> l (acceptQueueMutex);
		return forwardAcceptors.find (port) != forwardAcceptors.end ();
	}

	bool SAMSession::IsForwardingAnyPort () const
	{
		std::lock_guard<std::mutex> l (acceptQueueMutex);
		return !forwardAcceptors.empty ();
	}

	void SAMSession::AddForwardAcceptor (uint16_t port)
	{
		std::lock_guard<std::mutex> l (acceptQueueMutex);
		++forwardAcceptors[port];
	}

	void SAMSession::RemoveForwardAcceptor (uint16_t port)
	{
		std::lock_guard<std::mutex> l (acceptQueueMutex);
		auto it = forwardAcceptors.find (port);
		if (it == forwardAcceptors.end ()) return;
		if (--it->second == 0) forwardAcceptors.erase (it);
	}

	void SAMSession::CloseStreams ()
	{
		for (const auto & itr : m_Bridge.ListSockets (Name, principal))
		{
			itr->Terminate (nullptr);
		}
		{
			// CloseSession removes the map entry before Close(), so a
			// terminating acceptor cannot find this session to remove itself
			// from these registries.
			std::lock_guard<std::mutex> l (acceptQueueMutex);
			acceptQueue.clear ();
			forwardAcceptors.clear ();
		}
	}

	size_t SAMSession::DatagramSendLimit ()
	{
		if (Type == SAMSessionType::eSAMSessionTypeRaw)
			return std::min (SAM_RAW_SEND_MAX_SIZE, i2p::datagram::MAX_DATAGRAM_SIZE);
		if (Type != SAMSessionType::eSAMSessionTypeDatagram) return 0;
		const auto local = GetLocalDestination ();
		if (!local) return 0;
		const auto signing = local->GetPrivateKeysSnapshot ();
		if (!signing->GetPublic ()) return 0;
		const auto limit
			= i2p::datagram::DatagramPayloadLimit (DatagramVersion, *signing, signing->GetPublic ()->GetFullLen ());
		return std::min (SAM_DATAGRAM_SEND_MAX_SIZE, limit.value_or (0));
	}

	void SAMSession::SendDatagram (std::string_view destination, const uint8_t * payload, size_t len, uint16_t fromPort,
		uint16_t toPort, uint8_t protocol, i2p::datagram::DatagramDelivery delivery)
	{
		if (delivery.Expired ()) return;
		const auto limit = DatagramSendLimit ();
		if (!limit || len > limit || (!payload && len)) return;
		auto localDest = GetLocalDestination ();
		auto datagramDest = localDest ? localDest->GetDatagramDestination () : nullptr;
		if (!datagramDest)
		{
			LogPrint (eLogError, "SAM: Missing datagram destination for session");
			return;
		}
		// Resolve like a stream connect: a full base64 destination, or a .i2p
		// host that is either a plain b32 (ident hash) or a blinded b33
		// (encrypted leaseset).
		std::shared_ptr<const Address> addr;
		if (IsI2PHostName (destination))
			addr = context.GetAddressBook ().GetAddress (std::string (destination));
		else
		{
			auto dest = std::make_shared<i2p::data::IdentityEx> ();
			if (ParseSAMDestinationIdentity (destination, *dest))
			{
				context.GetAddressBook ().InsertFullAddress (dest);
				addr = std::make_shared<Address> (dest->GetIdentHash ());
			}
		}
		if (!addr || !addr->IsValid ())
		{
			LogPrint (eLogError, "SAM: Datagram invalid destination");
			return;
		}
		// DatagramDestination owns localDest, so retaining it in a callback
		// stored by localDest's LeaseSet request map would form a cycle. The
		// session lifetime token suppresses a lookup that completes after
		// the SAM session closed.
		std::weak_ptr<i2p::datagram::DatagramDestination> weakDatagram = datagramDest;
		std::weak_ptr<std::atomic<bool>> weakLifetime = lifetime;
		auto sendTo = [weakLifetime, weakDatagram, type = Type, version = DatagramVersion, fromPort, toPort, protocol,
						  delivery] (const uint8_t * p, size_t l, const i2p::data::IdentHash & ident)
		{
			auto alive = weakLifetime.lock ();
			if (!alive || alive->load ()) return;
			auto datagram = weakDatagram.lock ();
			if (!datagram || delivery.Expired ()) return;
			if (type == SAMSessionType::eSAMSessionTypeDatagram)
			{
				// The session's SAM style selects the I2CP datagram framing:
				// DATAGRAM3 must never emit Datagram1/Datagram2 payloads.
				datagram->SendDatagramTo (p, l, ident, fromPort, toPort, version, delivery);
			}
			else if (type == SAMSessionType::eSAMSessionTypeRaw)
				datagram->SendRawDatagramTo (p, l, ident, fromPort, toPort, protocol, delivery);
			else
				LogPrint (eLogError, "SAM: Unexpected session type ", (int)type, " for datagram send");
		};
		if (addr->IsIdentHash ())
			sendTo (payload, len, addr->identHash); // plain b32 / full dest: send straight away
		else
		{
			// b33: the leaseset lookup is async and the receive buffer is
			// reused, so copy the payload, then send to the resolved ident hash
			// once the leaseset arrives.
			if (!addr->blindedPublicKey)
			{
				LogPrint (eLogError, "SAM: Datagram invalid blinded destination");
				return;
			}
			std::vector<uint8_t> secret;
			auto wipeSecret = i2p::modern::ScopeExit (
				[&secret] ()
				{
					if (!secret.empty ()) OPENSSL_cleanse (secret.data (), secret.size ());
				});
			std::shared_ptr<const i2p::data::BlindedPublicKey> target = addr->blindedPublicKey;
			if (!ResolveSAMBlindedDestination (target, secret))
			{
				LogPrint (eLogWarning, "SAM: Blinded LeaseSet requires client auth or secret");
				return;
			}
			auto data = std::make_shared<std::vector<uint8_t>> ();
			if (len) data->assign (payload, payload + len);
			localDest->RequestDestinationWithEncryptedLeaseSet (
				target,
				[sendTo, data] (std::shared_ptr<i2p::data::LeaseSet> ls)
				{
					if (ls) sendTo (data->data (), data->size (), ls->GetIdentHash ());
				},
				secret.empty () ? nullptr : secret.data (), secret.size ());
		}
	}

	SAMSingleSession::SAMSingleSession (
		SAMBridge & parent, std::string_view name, SAMSessionType type, std::shared_ptr<ClientDestination> dest)
		: SAMSession (parent, name, type)
		, localDestination (dest)
	{
	}

	SAMSingleSession::~SAMSingleSession ()
	{
		// Do not remove/stop a destination still referenced by another SAM
		// session or tunnel. CleanupDestinations() removes an orphan after
		// the last owner releases it.
		if (localDestination && localDestination->GetRefCounter () <= 0)
			i2p::client::context.DeleteLocalDestination (localDestination);
	}

	void SAMSingleSession::StopLocalDestination ()
	{
		if (!localDestination) return;
		// Destination is ref-counted and may be shared by sessions whose
		// SESSION CREATEs resolve to the same identity hash; only its last
		// user may stop it.
		if (localDestination->Release () > 0) return;
		// stop accepting new streams on the session's port and its default
		// destination
		localDestination->StopAcceptingStreams (ListenPort);
		localDestination->StopAcceptingStreams ();
		// terminate existing streams
		auto s = localDestination->GetStreamingDestination (); // TODO: take care about datagrams
		if (s) s->Stop ();
		if (ListenPort)
		{
			if (auto portDestination = localDestination->RemoveStreamingDestination (ListenPort))
				portDestination->Stop ();
		}
	}

	void SAMMasterSession::Close ()
	{
		SAMSingleSession::Close ();
		for (const auto & it : subsessions) m_Bridge.CloseSession (it, principal);
		subsessions.clear ();
	}

	SAMSubSession::SAMSubSession (std::shared_ptr<SAMMasterSession> master, std::string_view name, SAMSessionType type,
		uint16_t port, uint8_t listenProtocol)
		: SAMSession (master->m_Bridge, name, type)
		, masterSession (master)
		, inPort (port)
		, inProtocol (listenProtocol)
	{
		principal = master->principal;
		Direction = master ? master->Direction : SAMStreamDirection::eSAMStreamDirectionBoth;
		Delivery = master->Delivery;
		// Everything that selects receivers or the port-scoped streaming
		// destination reads the base ListenPort.
		ListenPort = port;
		if (Type == SAMSessionType::eSAMSessionTypeStream && port && masterSession)
		{
			// additional streaming destination, use default if port is 0
			if (auto masterDest = masterSession->GetLocalDestination ())
			{
				auto d = masterDest->CreateStreamingDestination (inPort);
				if (d) d->Start ();
			}
		}
	}

	SAMSubSession::~SAMSubSession ()
	{
		StopLocalDestination ();
	}

	std::shared_ptr<ClientDestination> SAMSubSession::GetLocalDestination ()
	{
		return masterSession ? masterSession->GetLocalDestination () : nullptr;
	}

	void SAMSubSession::StopLocalDestination ()
	{
		auto dest = GetLocalDestination ();
		if (dest && Type == SAMSessionType::eSAMSessionTypeStream)
		{
			auto d = dest->RemoveStreamingDestination (inPort);
			if (d) d->Stop ();
		}
		// Datagram receivers are protocol/port registrations tracked by the
		// owning SAMSocket; SESSION REMOVE and socket teardown reset them
		// before this subsession (and the callback's owner) is released.
	}

	// Producers share a bounded FIFO with one pending wake or send.
	// Only the SAM executor initiates socket operations. Stop revokes
	// access before socket close and the bridge outlives its executor.
	struct SAMBridge::DatagramSender : public std::enable_shared_from_this<DatagramSender>
	{
		using UDP = boost::asio::ip::udp;
		struct Item
		{
			std::vector<uint8_t> data;
			UDP::endpoint endpoint;
		};

		explicit DatagramSender (UDP::socket & socket)
			: wire (socket)
		{
		}

		bool Push (boost::asio::io_context & service, const std::vector<boost::asio::const_buffer> & buffers,
			const UDP::endpoint & endpoint)
		{
			size_t total = 0;
			for (const auto & part : buffers)
			{
				if (part.size () > SAM_SOCKET_BUFFER_SIZE - total || (part.size () && !part.data ())) return false;
				total += part.size ();
			}
			if (!total) return false;
			std::lock_guard lock (mutex);
			if (stopped || queue.size () >= SAM_MAX_UDP_SENDS || total > SAM_MAX_UDP_BYTES - bytes) return false;
			auto item = std::make_shared<Item> ();
			item->endpoint = endpoint;
			item->data.resize (total);
			boost::asio::buffer_copy (boost::asio::buffer (item->data), buffers);
			queue.push_back (std::move (item));
			bytes += total;
			if (queue.size () == 1)
			{
				auto rollback = i2p::modern::ScopeExit ([&] { Pop (); });
				boost::asio::post (service,
					[weak = weak_from_this ()]
					{
						if (auto self = weak.lock ()) self->Advance (nullptr);
					});
				rollback.dismiss ();
			}
			return true;
		}

		void Stop ()
		{
			std::lock_guard lock (mutex);
			stopped = true;
			queue.clear ();
			bytes = 0;
		}

	private:
		void Pop ()
		{
			bytes -= queue.front ()->data.size ();
			queue.pop_front ();
		}

		void Advance (const std::shared_ptr<Item> & completed)
		{
			std::lock_guard lock (mutex);
			if (stopped || queue.empty ()) return;
			if (completed)
			{
				if (queue.front () != completed) return;
				Pop ();
			}
			while (!queue.empty ())
			{
				auto item = queue.front ();
				try
				{
					wire.async_send_to (boost::asio::buffer (item->data), item->endpoint,
						[weak = weak_from_this (), item] (const boost::system::error_code & ec, size_t)
						{
							if (auto self = weak.lock ()) self->Advance (item);
							if (ec && ec != boost::asio::error::operation_aborted)
								LogPrint (eLogError, "SAM: Datagram send error: ", ec.message ());
						});
					return;
				}
				catch (const std::exception &)
				{
					// No completion will retire a failed initiation.
					Pop ();
				}
			}
		}

		UDP::socket & wire;
		std::mutex mutex;
		bool stopped = false;
		size_t bytes = 0;
		std::deque<std::shared_ptr<Item>> queue;
	};

	static boost::asio::ip::tcp::endpoint SAMListener (const std::string & address, uint16_t port,
		const std::shared_ptr<LocalClientAuth> & auth, const std::shared_ptr<LocalClientTLS> & tls)
	{
		const auto ip = boost::asio::ip::make_address (address);
		if ((!ip.is_loopback () && (!auth || !tls)) || (auth && auth->GetService () != LocalClientAuth::Service::SAM)
			|| (tls && tls->GetService () != LocalClientAuth::Service::SAM))
			throw std::invalid_argument ("External SAM requires SAM authentication and TLS");
		return { ip, port };
	}

	SAMBridge::SAMBridge (const std::string & address, uint16_t portTCP, uint16_t portUDP, bool singleThread,
		std::shared_ptr<LocalClientAuth> auth, std::shared_ptr<LocalClientTLS> tls, uint16_t pingInterval)
		: RunnableService ("SAM")
		, m_Auth (std::move (auth))
		, m_TLS (std::move (tls))
		, m_PingInterval (pingInterval)
		, m_IsSingleThread (singleThread)
		, m_Acceptor (GetIOService (), SAMListener (address, portTCP, m_Auth, m_TLS))
		, m_DatagramEndpoint (
			  boost::asio::ip::make_address (address), (!portUDP) ? (portTCP ? (uint16_t)(portTCP - 1) : 0) : portUDP)
		, m_DatagramSocket (GetIOService ())
		, m_SignatureTypes {
			{ "DSA_SHA1", i2p::data::SIGNING_KEY_TYPE_DSA_SHA1 },
			{ "ECDSA_SHA256_P256", i2p::data::SIGNING_KEY_TYPE_ECDSA_SHA256_P256 },
			{ "ECDSA_SHA384_P384", i2p::data::SIGNING_KEY_TYPE_ECDSA_SHA384_P384 },
			{ "ECDSA_SHA512_P521", i2p::data::SIGNING_KEY_TYPE_ECDSA_SHA512_P521 },
			{ "EdDSA_SHA512_Ed25519", i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519 },
			{ "EdDSA_SHA512_Ed25519ph", i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph },
			{ "GOST_GOSTR3411256_GOSTR3410CRYPTOPROA",
				i2p::data::SIGNING_KEY_TYPE_GOSTR3410_CRYPTO_PRO_A_GOSTR3411_256 },
			{ "GOST_GOSTR3411512_GOSTR3410TC26A512", i2p::data::SIGNING_KEY_TYPE_GOSTR3410_TC26_A_512_GOSTR3411_512 },
			{ "RedDSA_SHA512_Ed25519", i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519 },
		}
	{
		if (pingInterval && (pingInterval < 30 || pingInterval > 3600))
			throw std::invalid_argument ("SAM ping interval must be 0 or 30 to 3600 seconds");
		if (!m_Auth && !m_TLS)
		{
			m_DatagramSocket.open (m_DatagramEndpoint.protocol ());
			m_DatagramSocket.bind (m_DatagramEndpoint);
			m_DatagramSender = std::make_shared<DatagramSender> (m_DatagramSocket);
		}
	}

	SAMBridge::~SAMBridge ()
	{
		if (IsRunning ()) Stop ();
	}

	void SAMBridge::Start ()
	{
		if (m_Stopping.load ()) throw std::logic_error ("Stopped SAM bridge cannot restart");
		boost::asio::post (GetIOService (),
			[this] ()
			{
				std::lock_guard<std::mutex> l (m_ServiceThreadMutex);
				m_ServiceThreadID = std::this_thread::get_id ();
			});
		Accept ();
		if (!m_Auth && !m_TLS) ReceiveDatagram ();
		StartIOService ();
		std::lock_guard lock (m_Reload->mutex);
		if (!m_Stopping.load ()) m_Reload->owner = this;
	}

	bool SAMBridge::RequestAccountReload () const
	{
		std::unique_lock lock (m_Reload->mutex, std::try_to_lock);
		if (!lock || !m_Auth || !m_Reload->owner || m_Reload->pending || m_Stopping.load ()) return false;
		try
		{
			auto candidate = LocalClientAuth::Load (LocalClientAuth::Service::SAM);
			boost::asio::post (m_Reload->owner->GetService (),
				[gate = m_Reload, candidate = std::move (candidate)]
				{
					// Stop retires this borrowed owner under the same
					// gate. No callback invokes bridge lifecycle code.
					std::lock_guard admission (gate->mutex);
					gate->pending = false;
					if (!gate->owner || gate->owner->m_Stopping.load ()) return;
					if (!gate->owner->ApplyAccounts (*candidate))
						LogPrint (eLogWarning, "SAM: Account replacement refused");
				});
			m_Reload->pending = true;
			return true;
		}
		catch (...)
		{
			return false;
		}
	}

	bool SAMBridge::ApplyAccounts (LocalClientAuth & candidate)
	{
		if (!m_Auth || m_Stopping.load () || m_Revision.load () == UINT64_MAX) return false;
		decltype (m_OpenSockets) sockets;
		decltype (m_Sessions) sessions;
		{
			std::scoped_lock lock (m_SessionsMutex, m_OpenSocketsMutex);
			if (!m_Auth->ReplaceSAM (candidate)) return false;
			// Detach before invoking any callback. This prevents
			// teardown from rearming another revoked acceptor.
			for (auto it = m_OpenSockets.begin (); it != m_OpenSockets.end ();)
			{
				const auto principal = (*it)->m_Principal.load ();
				if (principal && !m_Auth->Active (principal))
					sockets.splice (sockets.end (), m_OpenSockets, it++);
				else
					++it;
			}
			for (auto it = m_Sessions.begin (); it != m_Sessions.end ();)
			{
				if (!m_Auth->Active (it->second->principal))
					sessions.insert (m_Sessions.extract (it++));
				else
					++it;
			}
		}
		for (const auto & socket : sockets) socket->Terminate (nullptr);
		for (const auto & [id, session] : sessions)
		{
			session->StopLocalDestination ();
			session->Close ();
		}
		++m_Revision;
		return true;
	}

	void SAMBridge::CloseSessions ()
	{
		boost::system::error_code ec;
		m_Acceptor.close (ec);
		if (m_DatagramSender) m_DatagramSender->Stop ();
		m_DatagramSocket.close (ec);
		decltype (m_OpenSockets) sockets;
		{
			std::lock_guard lock (m_OpenSocketsMutex);
			sockets.swap (m_OpenSockets);
		}
		decltype (m_Sessions) sessions;
		{
			std::unique_lock<std::mutex> l (m_SessionsMutex);
			m_Sessions.swap (sessions);
		}
		for (const auto & socket : sockets) socket->Terminate (nullptr);
		for (auto & it : sessions)
		{
			// Close() alone never releases the Acquire() taken by CreateSession;
			// the map was already cleared, so the normal Terminate path cannot
			// find the session and would leave the reference unbalanced.
			if (it.second) it.second->StopLocalDestination ();
			if (it.second) it.second->Close ();
		}
	}

	void SAMBridge::Stop ()
	{
		m_Stopping.store (true);
		{
			std::lock_guard lock (m_Reload->mutex);
			m_Reload->owner = nullptr;
		}

		// Sockets and sessions are owned by the SAM service. Close them
		// there, then join from this thread. A bridge that never started has
		// no owner thread to marshal to.
		if (IsRunning () && !IsInServiceThread ())
		{
			auto done = std::make_shared<std::promise<void>> ();
			auto future = done->get_future ();
			boost::asio::post (GetIOService (),
				[this, done] ()
				{
					CloseSessions ();
					done->set_value ();
				});
			if (future.wait_for (std::chrono::seconds (STOP_DESTINATIONS_TIMEOUT)) != std::future_status::ready)
			{
				LogPrint (eLogError, "SAM: Service didn't close sessions in time");
				StopIOService ();
				CloseSessions ();
			}
		}
		else
			CloseSessions ();

		StopIOService ();
	}

	void SAMBridge::Accept ()
	{
		if (m_Stopping.load ()) return;
		auto newSocket = std::make_shared<SAMSocket> (*this);
		m_Acceptor.async_accept (
			newSocket->GetSocket (), std::bind (&SAMBridge::HandleAccept, this, std::placeholders::_1, newSocket));
	}

	void SAMBridge::AddSocket (std::shared_ptr<SAMSocket> socket)
	{
		std::unique_lock<std::mutex> lock (m_OpenSocketsMutex);
		m_OpenSockets.push_back (socket);
	}

	void SAMBridge::RemoveSocket (const std::shared_ptr<SAMSocket> & socket)
	{
		std::unique_lock<std::mutex> lock (m_OpenSocketsMutex);
		m_OpenSockets.remove_if ([socket] (const std::shared_ptr<SAMSocket> & item) -> bool { return item == socket; });
	}

	bool SAMBridge::TryAddControlConnection ()
	{
		auto current = m_ControlConnections->load ();
		while (current < SAM_MAX_CONTROL_CONNECTIONS)
		{
			if (m_ControlConnections->compare_exchange_weak (current, current + 1)) return true;
		}
		return false;
	}

	void SAMBridge::HandleAccept (const boost::system::error_code & ecode, std::shared_ptr<SAMSocket> socket)
	{
		if (m_Stopping.load ()) return;
		if (!ecode)
		{
			boost::system::error_code ec;
			auto ep = socket->GetSocket ().remote_endpoint (ec);
			if (!ec)
			{
				// Bounded admission: a control connection that would exceed
				// SAM_MAX_CONTROL_CONNECTIONS is closed immediately and never
				// counted, so Terminate has nothing to release.
				if (!TryAddControlConnection ())
				{
					LogPrint (eLogWarning, "SAM: Too many control connections (", SAM_MAX_CONTROL_CONNECTIONS,
						"), rejecting ", ep);
					boost::system::error_code ignored;
					socket->GetSocket ().shutdown (boost::asio::ip::tcp::socket::shutdown_both, ignored);
					socket->GetSocket ().close (ignored);
				}
				else
				{
					socket->MarkControlConnectionCounted (m_ControlConnections);
					LogPrint (eLogDebug, "SAM: New connection from ", ep);
					try
					{
						socket->m_ConnectedPeer = ep;
						AddSocket (socket);
						socket->ReceiveHandshake ();
					}
					catch (const std::exception &)
					{
						socket->Terminate (nullptr);
						LogPrint (eLogError, "SAM: Connection initialization failed");
					}
				}
			}
			else
				LogPrint (eLogError, "SAM: Incoming connection error: ", ec.message ());
		}
		else
			LogPrint (eLogError, "SAM: Accept error: ", ecode.message ());

		if (ecode != boost::asio::error::operation_aborted) Accept ();
	}

	SAMSessionCreateResult SAMBridge::CreateSession (std::string_view id, SAMSessionType type,
		std::string_view destination, const i2p::util::Mapping & params, LocalClientAuth::Principal principal,
		SAMStreamDirection direction)
	{
		const bool isStream = type == SAMSessionType::eSAMSessionTypeStream;
		bool desiredPublic = true;
		i2p::util::Mapping destinationParams;
		const i2p::util::Mapping * destinationOptions = &params;
		if (isStream)
		{
			if (direction == SAMStreamDirection::eSAMStreamDirectionCreate)
			{
				// Match Java's canReceive=false/i2cp.dontPublishLeaseSet=true
				// before the destination is created or started.
				desiredPublic = false;
				for (const auto & [key, value] : params.GetOptions ())
				{
					if (key == I2CP_PARAM_DONT_PUBLISH_LEASESET) continue;
					destinationParams.Insert (key, value);
				}
				destinationParams.Insert (I2CP_PARAM_DONT_PUBLISH_LEASESET, SAM_VALUE_TRUE);
				destinationOptions = &destinationParams;
			}
			else
			{
				bool dontPublish = false;
				if (params.Get (I2CP_PARAM_DONT_PUBLISH_LEASESET, dontPublish)) desiredPublic = !dontPublish;
			}
		}
		const auto profile = params.Contains (I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE);
		SAMDeliveryOptions defaults;
		if (type != SAMSessionType::eSAMSessionTypeStream && !defaults.ApplyDefaults (params))
			return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
		const auto ceiling = i2p::stream::ParseStreamingMessageSize (params[I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE]);
		if ((profile && !ceiling) || RequiresAuthentication () != (principal != 0))
			return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
		if (m_Auth)
		{
			std::lock_guard lock (m_SessionsMutex);
			if (!m_Auth->Active (principal)) return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
			if (m_Sessions.contains (id)) return i2p::unexpected (SAMSessionCreateError::DuplicateId);
		}
		if (!i2p::tunnel::TunnelPool::ValidPeerLists (
				params[I2CP_PARAM_EXPLICIT_PEERS], params[I2CP_PARAM_TRUSTED_ROUTERS]))
			return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
		std::shared_ptr<ClientDestination> localDestination = nullptr;
		if (destination != "")
		{
			i2p::data::PrivateKeys keys;
			if (!ParseSAMPrivateDestination (destination, keys) || !keys.GetPublic ())
				return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
			localDestination = i2p::client::context.FindLocalDestination (keys.GetPublic ()->GetIdentHash ());
			// A second application cannot inherit a live destination's
			// handlers, even when presenting the same key material.
			if (localDestination && (m_Auth || !localDestination->MatchesPeerPolicy (params)
					|| (ceiling && localDestination->GetStreamingMessageSize () != *ceiling)))
				return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
			// Never mutate a shared destination's publish policy. CREATE
			// and RECEIVE require an exact publish match; BOTH keeps the
			// legacy pre-created destination behaviour unless another SAM
			// session already uses the destination.
			if (localDestination && isStream && localDestination->IsPublic () != desiredPublic)
			{
				bool conflict = direction != SAMStreamDirection::eSAMStreamDirectionBoth;
				if (!conflict)
				{
					std::lock_guard lock (m_SessionsMutex);
					for (const auto & entry : m_Sessions)
					{
						const auto & existingSession = entry.second;
						if (existingSession && existingSession->GetLocalDestination () == localDestination)
						{
							conflict = true;
							break;
						}
					}
				}
				if (conflict) return i2p::unexpected (SAMSessionCreateError::DirectionConflict);
			}
			if (localDestination && localDestination->GetRefCounter () <= 0)
			{
				LogPrint (eLogError, "SAM: Orphaned destination ", keys.GetPublic ()->GetIdentHash ().ToBase32 (),
					".  Try later");
				return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
			}
			if (localDestination)
			{
				// Offline key material must match or successfully renew the
				// destination's current authorization; never report a session
				// as active while silently ignoring a supplied delegation.
				const auto current = localDestination->GetPrivateKeysSnapshot ();
				if (!current) return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
				if (keys.IsOfflineSignature ())
				{
					if (!current->IsOfflineSignature ()
						|| keys.GetOfflineSignature () != current->GetOfflineSignature ())
					{
						if (!current->IsOfflineSignature () || !localDestination->UpdateOfflineSignature (keys))
							return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
					}
				}
				const auto suppliedB33 = keys.GetB33OfflineKeys ();
				if (suppliedB33.GetLen ())
				{
					const auto & currentB33 = current->GetB33OfflineKeys ();
					if (currentB33.GetLen () != suppliedB33.GetLen ()
						|| memcmp (currentB33.GetBuffer (), suppliedB33.GetBuffer (), suppliedB33.GetLen ()) != 0)
						return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
				}
			}
			if (!localDestination)
			{
				try
				{
					localDestination = m_IsSingleThread
						? i2p::client::context.CreateNewLocalDestination (
							  GetIOService (), keys, desiredPublic, destinationOptions)
						: i2p::client::context.CreateNewLocalDestination (keys, desiredPublic, destinationOptions);
				}
				catch (const std::exception &)
				{
					LogPrint (eLogError, "SAM: Destination creation failed");
					return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
				}
			}
		}
		else // transient
		{
			// extract signature type
			i2p::data::SigningKeyType signatureType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
			i2p::data::CryptoKeyType cryptoType = i2p::data::CRYPTO_KEY_TYPE_ELGAMAL;
			if (!params.IsEmpty ())
			{
				auto signatureTypeStr = params[SAM_PARAM_SIGNATURE_TYPE];
				if (!signatureTypeStr.empty () && !ResolveSignatureType (signatureTypeStr, signatureType))
				{
					LogPrint (eLogWarning, "SAM: Invalid SIGNATURE_TYPE");
					return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
				}
				if (!ResolveSAMCryptoType (params, cryptoType))
				{
					LogPrint (eLogWarning, "SAM: Invalid CRYPTO_TYPE");
					return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
				}
			}
			try
			{
				localDestination = m_IsSingleThread ? i2p::client::context.CreateNewLocalDestination (GetIOService (),
														  desiredPublic, signatureType, cryptoType, destinationOptions)
													: i2p::client::context.CreateNewLocalDestination (
														  desiredPublic, signatureType, cryptoType, destinationOptions);
			}
			catch (const std::exception &)
			{
				LogPrint (eLogError, "SAM: Destination creation failed");
				return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
			}
		}
		if (localDestination)
		{
			// A concurrent creator may have registered the same destination.
			if (!localDestination->MatchesPeerPolicy (params)) return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
			std::shared_ptr<SAMSession> session = (type == SAMSessionType::eSAMSessionTypeMaster)
				? std::make_shared<SAMMasterSession> (*this, id, localDestination)
				: std::make_shared<SAMSingleSession> (*this, id, type, localDestination);
			session->Direction = direction;
			session->principal = principal;
			session->Delivery = defaults;
			std::unique_lock<std::mutex> l (m_SessionsMutex);
			if (m_Auth && !m_Auth->Active (principal))
				return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
			auto ret = m_Sessions.emplace (id, session);
			if (!ret.second) return i2p::unexpected (SAMSessionCreateError::DuplicateId);
			// Transfer one destination reference only after winning insertion.
			// A losing control socket must never adopt the incumbent session.
			localDestination->Acquire ();
			return session;
		}
		return i2p::unexpected (SAMSessionCreateError::InvalidDestination);
	}

	bool SAMBridge::AddSession (std::shared_ptr<SAMSession> session)
	{
		if (!session || RequiresAuthentication () != (session->principal != 0)) return false;
		std::unique_lock<std::mutex> l (m_SessionsMutex);
		if (m_Auth && !m_Auth->Active (session->principal)) return false;
		auto ret = m_Sessions.emplace (session->Name, session);
		return ret.second;
	}

	void SAMBridge::CloseSession (std::string_view id, LocalClientAuth::Principal principal)
	{
		std::shared_ptr<SAMSession> session;
		{
			std::unique_lock<std::mutex> l (m_SessionsMutex);
			auto it = m_Sessions.find (id);
			if (it != m_Sessions.end () && it->second->principal == principal)
			{
				session = it->second;
				m_Sessions.erase (it);
			}
		}
		if (session)
		{
			session->StopLocalDestination ();
			session->Close ();
			if (m_IsSingleThread) ScheduleSessionCleanupTimer (session); // let all session's streams close
		}
	}

	void SAMBridge::ScheduleSessionCleanupTimer (std::shared_ptr<SAMSession> session)
	{
		auto timer = std::make_shared<boost::asio::steady_timer> (GetService ());
		timer->expires_after (
			std::chrono::seconds (SAM_SESSION_CLEANUP_CHECK_INTERVAL)); // postpone destination cleanup
		timer->async_wait (
			std::bind (&SAMBridge::HandleSessionCleanupTimer, this, std::placeholders::_1, session, timer));
	}

	void SAMBridge::HandleSessionCleanupTimer (const boost::system::error_code & ecode,
		std::shared_ptr<SAMSession> session, std::shared_ptr<boost::asio::steady_timer>)
	{
		if (ecode != boost::asio::error::operation_aborted && session)
		{
			auto dest = session->GetLocalDestination ();
			if (dest)
			{
				auto streamingDest = dest->GetStreamingDestination ();
				if (streamingDest)
				{
					auto numStreams = streamingDest->GetNumStreams ();
					if (numStreams > 0)
					{
						LogPrint (eLogInfo, "SAM: Session still has ", numStreams, " streams");
						ScheduleSessionCleanupTimer (session);
					}
					else
						ComponentEvent (DiagnosticComponent::SAM, eLogDebug, "SAM: Session terminated");
				}
			}
		}
		// session's destructor is called here unless rescheduled
	}

	std::shared_ptr<SAMSession> SAMBridge::FindSession (std::string_view id, LocalClientAuth::Principal principal) const
	{
		std::unique_lock<std::mutex> l (m_SessionsMutex);
		auto it = m_Sessions.find (id);
		if (it != m_Sessions.end () && it->second->principal == principal) return it->second;
		return nullptr;
	}

	std::list<std::shared_ptr<SAMSocket>> SAMBridge::ListSockets (
		std::string_view id, LocalClientAuth::Principal principal) const
	{
		std::list<std::shared_ptr<SAMSocket>> list;
		{
			std::unique_lock<std::mutex> l (m_OpenSocketsMutex);
			for (const auto & itr : m_OpenSockets)
				if (itr->IsSession (id, principal)) list.push_back (itr);
		}
		return list;
	}

	bool SAMBridge::SendTo (
		const std::vector<boost::asio::const_buffer> & bufs, const boost::asio::ip::udp::endpoint & ep)
	{
		return m_DatagramSender && !m_Stopping.load () && m_DatagramSender->Push (GetIOService (), bufs, ep);
	}

	void SAMBridge::ReceiveDatagram ()
	{
		if (m_Stopping.load ()) return;
		m_DatagramSocket.async_receive_from (boost::asio::buffer (m_DatagramReceiveBuffer), m_SenderEndpoint,
			std::bind (&SAMBridge::HandleReceivedDatagram, this, std::placeholders::_1, std::placeholders::_2));
	}

	void SAMBridge::HandleReceivedDatagram (const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		// Treat an OS truncation error and a successful read into
		// the sentinel byte alike. Never parse a partial UDP frame.
		if (!ecode && bytes_transferred <= SAM_UDP_PACKET_LIMIT)
		{
			SAMDatagramHeader header;
			std::string_view payload;
			const auto packet
				= std::string_view (reinterpret_cast<const char *> (m_DatagramReceiveBuffer), bytes_transferred);
			if (ParseSAMUDPFrame (packet, header, payload))
			{
				auto session = FindSession (header.sessionID);
				if (session)
				{
					uint16_t fromPort = session->FromPort, toPort = session->ToPort;
					uint8_t protocol = session->Protocol;
					const bool raw = session->Type == SAMSessionType::eSAMSessionTypeRaw;
					auto settings = session->Delivery;
					if (ResolveSAMDatagramOptions (header.options, raw, fromPort, toPort, protocol, settings))
						session->SendDatagram (header.destination, reinterpret_cast<const uint8_t *> (payload.data ()),
							payload.size (), fromPort, toPort, protocol, settings.ForSend ());
				}
				else
					LogPrint (eLogError, "SAM: Datagram session not found");
			}
			else
				LogPrint (eLogError, "SAM: Invalid datagram");
		}
		OPENSSL_cleanse (m_DatagramReceiveBuffer,
			ecode ? sizeof (m_DatagramReceiveBuffer) : std::min (bytes_transferred, sizeof (m_DatagramReceiveBuffer)));
		if (!ecode || ecode == boost::asio::error::message_size)
			ReceiveDatagram ();
		else
			LogPrint (eLogError, "SAM: Datagram receive error: ", ecode.message ());
	}
	bool SAMBridge::ResolveSignatureType (std::string_view name, i2p::data::SigningKeyType & type) const
	{
		auto res = std::from_chars (name.data (), name.data () + name.size (), type);
		if (res.ec == std::errc ())
		{
			if (res.ptr != name.data () + name.size ()) return false;
		}
		else if (res.ec == std::errc::invalid_argument)
		{
			// Java SigType names are case-insensitive.
			auto equalsIgnoreCase = [] (std::string_view a, std::string_view b)
			{
				if (a.size () != b.size ()) return false;
				for (size_t i = 0; i < a.size (); ++i)
					if (std::tolower (static_cast<unsigned char> (a[i]))
						!= std::tolower (static_cast<unsigned char> (b[i])))
						return false;
				return true;
			};
			bool found = false;
			for (const auto & it : m_SignatureTypes)
				if (equalsIgnoreCase (name, it.first))
				{
					type = it.second;
					found = true;
					break;
				}
			if (!found) return false;
		}
		else
			return false;
		// Do not silently let PrivateKeys::CreateRandomKeys fall back to DSA
		// for an unsupported numeric type.
		std::unique_ptr<i2p::crypto::Verifier> verifier (i2p::data::IdentityEx::CreateVerifier (type));
		return verifier != nullptr;
	}
}
}
