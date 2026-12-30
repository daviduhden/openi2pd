/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SOCKS.
 *
 * Implements SOCKS4/4a and SOCKS5 CONNECT, torsocks address resolution
 * and UDP ASSOCIATE, resolving .i2p names through the address book and
 * optionally forwarding non-I2P traffic to an upstream SOCKS proxy.
 * Handshakes are parsed incrementally with per-request validation.
 * Optional local RFC 1929 username/password authentication is
 * negotiated before any request byte is accepted and rejects SOCKS4,
 * which has no credential exchange.
 *
 */

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cassert>
#include <array>
#include <string>
#include <stdexcept>
#include <string_view>
#include <vector>
#include <atomic>
#include <boost/algorithm/string/predicate.hpp>
#include <openssl/crypto.h>
#include "Random.h"
#include "Modern.h"
#include "SOCKS.h"
#include "SOCKSAddress.h"
#include "Identity.h"
#include "Streaming.h"
#include "Destination.h"
#include "ClientContext.h"
#include "I2PEndian.h"
#include "I2PTunnel.h"
#include "I2PService.h"
#include "util.h"
#include "Config.h"
#include "Socks5.h"
#include "UDPTunnel.h"

namespace i2p
{
namespace proxy
{
	namespace
	{
		// A client that opens a SOCKS connection but never finishes the
		// version, method or request exchange must not keep the handler
		// allocated.
		constexpr int SOCKS_HANDSHAKE_TIMEOUT = 30; // seconds
	}
	static const size_t socks_buffer_size = 8192;

	// Choose the upstream transfer mode before binding a listener. An
	// I2P destination never reaches the TCP resolver, and a malformed
	// endpoint is rejected instead of falling back to a local exit.
	SocksExitMode SelectSocksExit (std::string_view address, std::string_view type)
	{
		const bool i2pHost = i2p::client::IsI2PHost (address);
		if (!i2pHost && type == "auto" && !address.empty ())
		{
			// A malformed I2P endpoint must not trigger DNS.
			if (address.front () != '/'
				&& (address.find ('@') != address.npos || address.find ('/') != address.npos
					|| address.find ('\0') != address.npos || address.find_first_of (" \r\n\t") != address.npos))
				throw std::invalid_argument ("Malformed SOCKS endpoint");
			if (address.front () != '/' && address.find (':') != address.npos)
			{
				boost::system::error_code ec;
				(void)boost::asio::ip::make_address_v6 (std::string (address), ec);
				if (ec) throw std::invalid_argument ("Malformed SOCKS endpoint");
			}
			return SocksExitMode::Local;
		}
		if (!i2pHost || address.size () > 255 || address.front () == '.' || address.find ("..") != address.npos
			|| address.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.")
				!= address.npos)
			throw std::invalid_argument ("Expected an I2P SOCKS endpoint");
		if (type == "connect") return SocksExitMode::Connect;
		if (type == "socks5" || type == "auto") return SocksExitMode::Socks5;
		throw std::invalid_argument ("Unknown SOCKS exit type");
	}

	namespace
	{
		bool IsValidSocksUDPHeaderBytes (std::span<const std::uint8_t> header)
		{
			if (header.size () < 8 || header.size () > SOCKS_UDP_HEADER_MAX_SIZE) return false;
			if (header[0] != 0 || header[1] != 0 || header[2] != 0) return false;
			switch (header[3])
			{
			case 1: return header.size () == 10;
			case 3:
			{
				const std::size_t nameLength = header[4];
				return nameLength != 0 && header.size () == 7 + nameLength;
			}
			case 4: return header.size () == 22;
			default: return false;
			}
		}

		bool IsValidSocksUDPHostChars (std::string_view host)
		{
			if (host.empty () || host.size () > SOCKS_MAX_HOSTNAME_SIZE) return false;
			for (unsigned char c : host)
				if (c <= 0x20 || c >= 0x7f) return false;
			return true;
		}
	} // namespace

	bool ParseSocksMappingIpv4 (std::string_view ip, std::uint32_t & address) noexcept
	{
		address = 0;
		if (ip.empty () || ip.size () > 15) return false;
		std::size_t position = 0;
		for (int part = 0; part < 4; ++part)
		{
			if (position >= ip.size ()) return false;
			const auto dot = ip.find ('.', position);
			const auto token
				= ip.substr (position, dot == std::string_view::npos ? std::string_view::npos : dot - position);
			if (token.empty () || token.size () > 3) return false;
			if (token.size () > 1 && token.front () == '0') return false;
			unsigned int value = 0;
			for (const char ch : token)
			{
				if (ch < '0' || ch > '9') return false;
				value = value * 10 + static_cast<unsigned int> (ch - '0');
			}
			if (value > 255) return false;
			address = (address << 8) | static_cast<std::uint32_t> (value);
			if (part < 3)
			{
				if (dot == std::string_view::npos) return false;
				position = dot + 1;
			}
			else if (dot != std::string_view::npos)
				return false;
		}
		return true;
	}

	bool IsValidSocksMappingDomain (std::string_view domain) noexcept
	{
		if (domain.empty () || domain.size () > SOCKS_MAX_HOSTNAME_SIZE) return false;
		bool hasNonDigit = false;
		std::size_t labelLength = 0;
		bool lastHyphen = false;
		for (const char ch : domain)
		{
			const auto byte = static_cast<unsigned char> (ch);
			if (byte <= 0x20 || byte >= 0x7f) return false;
			if (ch == '.')
			{
				if (!labelLength || lastHyphen) return false;
				labelLength = 0;
				lastHyphen = false;
				continue;
			}
			if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-'))
				return false;
			if (ch == '-')
			{
				if (!labelLength) return false;
				lastHyphen = true;
				hasNonDigit = true;
			}
			else
			{
				lastHyphen = false;
				if (!(ch >= '0' && ch <= '9')) hasNonDigit = true;
			}
			if (++labelLength > 63) return false;
		}
		if (!labelLength || lastHyphen) return false;
		// Reject all-numeric literals so a mapping names a host, not an
		// alternate spelling of an address.
		if (!hasNonDigit) return false;
		return true;
	}

	bool SocksIpMapping::Add (std::string_view ip, std::string_view domain)
	{
		std::uint32_t address = 0;
		if (!ParseSocksMappingIpv4 (ip, address) || !IsValidSocksMappingDomain (domain)) return false;
		auto existing = m_Entries.find (address);
		if (existing == m_Entries.end ())
		{
			if (m_Entries.size () >= SOCKS_IP_MAPPING_MAX_ENTRIES) return false;
			m_Entries.emplace (address, std::string (domain));
			return true;
		}
		existing->second.assign (domain);
		return true;
	}

	bool SocksIpMapping::AddOption (std::string_view key, std::string_view value, bool & matched)
	{
		matched = false;
		if (key.size () < SOCKS_IP_MAPPING_PREFIX.size ()) return true;
		for (std::size_t i = 0; i < SOCKS_IP_MAPPING_PREFIX.size (); ++i)
		{
			char ch = key[i];
			if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch + ('a' - 'A'));
			if (ch != SOCKS_IP_MAPPING_PREFIX[i]) return true;
		}
		matched = true;
		if (key.size () == SOCKS_IP_MAPPING_PREFIX.size ()) return false;
		return Add (key.substr (SOCKS_IP_MAPPING_PREFIX.size ()), value);
	}

	std::string SocksIpMapping::Lookup (std::string_view ip) const
	{
		std::uint32_t address = 0;
		if (!ParseSocksMappingIpv4 (ip, address)) return { };
		const auto found = m_Entries.find (address);
		if (found == m_Entries.end ()) return { };
		return found->second;
	}

	bool ParseSocksUDPRequest (std::span<const std::uint8_t> packet, SocksUDPRequest & request)
	{
		request = SocksUDPRequest ();
		if (packet.size () > SOCKS_UDP_MAX_PACKET_SIZE) return false;
		if (packet.size () < 4 || packet[0] != 0 || packet[1] != 0 || packet[2] != 0) return false;
		std::size_t headerLength = 0;
		std::string host;
		const auto addressType = packet[3];
		if (addressType == 1)
		{
			headerLength = 10;
			if (packet.size () < headerLength) return false;
			boost::asio::ip::address_v4::bytes_type bytes { };
			memcpy (bytes.data (), packet.data () + 4, bytes.size ());
			host = i2p::util::net::FormatAddress (boost::asio::ip::address_v4 (bytes));
		}
		else if (addressType == 4)
		{
			headerLength = 22;
			if (packet.size () < headerLength) return false;
			boost::asio::ip::address_v6::bytes_type bytes { };
			memcpy (bytes.data (), packet.data () + 4, bytes.size ());
			host = i2p::util::net::FormatAddress (boost::asio::ip::address_v6 (bytes));
		}
		else if (addressType == 3)
		{
			if (packet.size () < 5) return false;
			const std::size_t nameLength = packet[4];
			if (!nameLength) return false;
			headerLength = 7 + nameLength;
			if (packet.size () < headerLength) return false;
			host.assign (reinterpret_cast<const char *> (packet.data () + 5), nameLength);
			if (!IsValidSocksUDPHostChars (host)) return false;
		}
		else
			return false;
		const std::size_t portOffset = headerLength - 2;
		const std::uint16_t port = static_cast<std::uint16_t> (
			(static_cast<std::uint16_t> (packet[portOffset]) << 8) | packet[portOffset + 1]);
		request.headerLength = headerLength;
		memcpy (request.header.data (), packet.data (), headerLength);
		request.host = std::move (host);
		request.port = port;
		request.payload = packet.subspan (headerLength);
		return true;
	}

	bool IsSocksUDPRequestTargetAllowed (std::string_view host, std::uint16_t port)
	{
		if (!port || !IsValidSocksUDPHostChars (host)) return false;
		if (!i2p::client::IsI2PHost (host)) return false;
		return !IsBlockedClearnetTarget (host);
	}

	std::shared_ptr<const i2p::client::Address> SocksUDPRequest::Resolve (i2p::client::AddressBook & book) const
	{
		if (!IsSocksUDPRequestTargetAllowed (host, port)) return nullptr;
		auto address = book.GetAddress (host);
		return address && address->IsIdentHash () ? address : nullptr;
	}

	bool BuildSocksUDPReply (
		std::span<const std::uint8_t> header, std::span<const std::uint8_t> payload, std::vector<std::uint8_t> & output)
	{
		output.clear ();
		if (!IsValidSocksUDPHeaderBytes (header)) return false;
		if (header.size () > SOCKS_UDP_MAX_PACKET_SIZE || payload.size () > SOCKS_UDP_MAX_PACKET_SIZE - header.size ())
			return false;
		output.resize (header.size () + payload.size ());
		memcpy (output.data (), header.data (), header.size ());
		if (!payload.empty ()) memcpy (output.data () + header.size (), payload.data (), payload.size ());
		return true;
	}

	bool SocksUDPReplyMap::Bind (const i2p::data::IdentHash & identity, std::uint16_t port,
		std::span<const std::uint8_t> header, const boost::asio::ip::udp::endpoint & client, std::uint64_t nowMs)
	{
		if (!IsValidSocksUDPHeaderBytes (header)) return false;
		std::lock_guard lock (m_Mutex);
		PurgeExpiredLocked (nowMs);
		const Key key (identity, port);
		auto existing = m_Entries.find (key);
		if (existing != m_Entries.end ())
		{
			existing->second.header.assign (header.begin (), header.end ());
			existing->second.client = client;
			existing->second.updatedMs = nowMs;
			return true;
		}
		if (m_Entries.size () >= SOCKS_UDP_MAX_REPLY_MAPPINGS)
		{
			auto oldest = m_Entries.begin ();
			for (auto it = m_Entries.begin (); it != m_Entries.end (); ++it)
				if (it->second.updatedMs < oldest->second.updatedMs) oldest = it;
			m_Entries.erase (oldest);
		}
		Entry entry;
		entry.header.assign (header.begin (), header.end ());
		entry.client = client;
		entry.updatedMs = nowMs;
		m_Entries.emplace (key, std::move (entry));
		return true;
	}

	bool SocksUDPReplyMap::Lookup (
		const i2p::data::IdentHash & identity, std::uint16_t port, Entry & entry, std::uint64_t nowMs) const
	{
		std::lock_guard lock (m_Mutex);
		PurgeExpiredLocked (nowMs);
		auto it = m_Entries.find (Key (identity, port));
		if (it == m_Entries.end ()) return false;
		entry = it->second;
		return true;
	}

	bool SocksUDPReplyMap::Remove (const i2p::data::IdentHash & identity, std::uint16_t port)
	{
		std::lock_guard lock (m_Mutex);
		return m_Entries.erase (Key (identity, port)) != 0;
	}

	void SocksUDPReplyMap::Clear ()
	{
		std::lock_guard lock (m_Mutex);
		m_Entries.clear ();
	}

	std::size_t SocksUDPReplyMap::Size () const
	{
		std::lock_guard lock (m_Mutex);
		return m_Entries.size ();
	}

	void SocksUDPReplyMap::PurgeExpiredLocked (std::uint64_t nowMs) const
	{
		for (auto it = m_Entries.begin (); it != m_Entries.end ();)
		{
			if (it->second.updatedMs <= nowMs && nowMs - it->second.updatedMs >= SOCKS_UDP_REPLY_MAPPING_TTL_MS)
				it = m_Entries.erase (it);
			else
				++it;
		}
	}

	SocksExitHandshake::Step SocksExitHandshake::Start (SocksExitMode mode, std::string_view host, uint16_t port)
	{
		if (m_Phase != Phase::New || !port || host.empty () || host.size () > 255
			|| host.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.:") != host.npos
			|| host.front () == '.' || host.back () == '.' || host.find ("..") != host.npos
			|| i2p::client::IsI2PHost (host) || IsBlockedClearnetTarget (host))
			return Fail ();
		boost::system::error_code ec;
		const auto ip = boost::asio::ip::make_address (std::string (host), ec);
		if (ec)
		{
			// Avoid noncanonical numeric aliases at the exit.
			const auto dot = host.rfind ('.');
			const auto last = dot == host.npos ? host : host.substr (dot + 1);
			if (host.find (':') != host.npos || last.find_first_not_of ("0123456789") == last.npos
				|| boost::istarts_with (last, "0x"))
				return Fail ();
		}
		if (mode == SocksExitMode::Connect)
		{
			std::string authority = !ec && ip.is_v6 () ? "[" + std::string (host) + "]" : std::string (host);
			authority += ":" + std::to_string (port);
			m_Write = "CONNECT " + authority + " HTTP/1.1\r\nHost: " + authority + "\r\n\r\n";
			m_Phase = Phase::Http;
		}
		else if (mode == SocksExitMode::Socks5)
		{
			m_Write.assign ("\x05\x01\x00", 3);
			m_Request.assign ("\x05\x01\x00", 3);
			if (ec)
			{
				m_Request.push_back (3);
				m_Request.push_back (static_cast<char> (host.size ()));
				m_Request.append (host);
			}
			else
			{
				auto append = [&] (char type, const auto & bytes)
				{
					m_Request.push_back (type);
					m_Request.append (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
				};
				if (ip.is_v6 ())
					append (4, ip.to_v6 ().to_bytes ());
				else
					append (1, ip.to_v4 ().to_bytes ());
			}
			m_Request.push_back (static_cast<char> (port >> 8));
			m_Request.push_back (static_cast<char> (port & 255));
			m_Phase = Phase::Method;
		}
		else
			return Fail ();
		return Step::Write;
	}

	// Consume at most 4096 bytes per call and retain only the negotiated
	// payload after success. An incomplete HTTP header fails once 8192
	// bytes have accumulated, a completed header must fit in 8192 bytes
	// and parse exactly, and only a 200 response is accepted. Bytes
	// following a complete reply are returned in Payload() for the
	// tunnel pump.
	SocksExitHandshake::Step SocksExitHandshake::Feed (std::string_view data)
	{
		if (data.empty () || data.size () > 4096 || m_Phase == Phase::Done || m_Phase == Phase::New) return Fail ();
		const auto prior = m_Input.size ();
		m_Input.append (data);
		size_t length = 0;
		if (m_Phase == Phase::Http)
		{
			const auto end = m_Input.find ("\r\n\r\n", prior > 3 ? prior - 3 : 0);
			if (end == m_Input.npos) return m_Input.size () < 8192 ? Step::Read : Fail ();
			length = end + 4;
			i2p::http::HTTPRes response;
			if (length > 8192 || (!m_Input.starts_with ("HTTP/1.1 200 ") && !m_Input.starts_with ("HTTP/1.0 200 "))
				|| response.parse (m_Input.data (), length) != static_cast<int> (length))
				return Fail ();
		}
		else if (m_Phase == Phase::Method)
		{
			if (m_Input.size () < 2) return Step::Read;
			if (m_Input.size () != 2 || m_Input[0] != 5 || m_Input[1] != 0) return Fail ();
			m_Input.clear ();
			m_Write = std::move (m_Request);
			m_Phase = Phase::Reply;
			return Step::Write;
		}
		else
		{
			if (m_Input.size () < 5) return Step::Read;
			if (m_Input[0] != 5 || m_Input[1] != 0 || m_Input[2] != 0) return Fail ();
			switch (m_Input[3])
			{
			case 1: length = 10; break;
			case 4: length = 22; break;
			case 3:
				if (!m_Input[4]) return Fail ();
				length = 7u + static_cast<unsigned char> (m_Input[4]);
				break;
			default: return Fail ();
			}
			if (m_Input.size () < length) return Step::Read;
		}
		m_Payload = m_Input.substr (length);
		m_Phase = Phase::Done;
		return Step::Ready;
	}

	class SOCKSServer;
	/// One accepted local SOCKS connection and its handshake state
	/// machine.
	///
	/// The parser is a byte-at-a-time state machine over a fixed buffer;
	/// the handler is the only owner of m_state, so partial input can
	/// never be interpreted twice or by two paths. Bytes that arrive in
	/// the same read as the method list or the credentials are deferred
	/// (m_DeferredAuthInput) and replayed only after the corresponding
	/// reply has been written, because every reply reuses m_response and
	/// Asio does not allow overlapping writes on one socket.
	///
	/// Trust boundary: the local client is untrusted. The first version
	/// byte selects SOCKS4 or SOCKS5, a request is validated (command,
	/// address type, then a loopback/private/multicast target check)
	/// before any destination resolution, and local authentication is
	/// honoured for both versions: with a credential configured, a SOCKS4
	/// request (which has no credential exchange) and an unverifiable
	/// method list are refused instead of being let through. Only the
	/// non-secret authentication outcome is logged.
	class SOCKSHandler : public i2p::client::I2PServiceHandler, public std::enable_shared_from_this<SOCKSHandler>
	{
	private:
		enum state
		{
			GET_SOCKSV,
			GET_COMMAND,
			GET_PORT,
			GET_IPV4,
			GET4_IDENT,
			GET4A_HOST,
			GET5_AUTHNUM,
			GET5_AUTH,
			GET5_REQUESTV,
			GET5_GETRSV,
			GET5_GETADDRTYPE,
			GET5_IPV6,
			GET5_HOST_SIZE,
			GET5_HOST,
			GET5_USERPASSWD,
			GET5_USER_SIZE,
			GET5_USER,
			GET5_PASSWD_SIZE,
			GET5_PASSWD,
			READY,
			UPSTREAM_RESOLVE,
			UPSTREAM_CONNECT,
			UPSTREAM_HANDSHAKE
		};
		enum authMethods
		{
			AUTH_NONE = 0, //No authentication, skip to next step
			AUTH_GSSAPI = 1, //GSSAPI authentication
			AUTH_USERPASSWD = 2, //Username and password
			AUTH_UNACCEPTABLE = 0xff //No acceptable method found
		};
		enum addrTypes
		{
			ADDR_IPV4 = 1, //IPv4 address (4 octets)
			ADDR_DNS = 3, // DNS name (up to 255 octets)
			ADDR_IPV6 = 4 //IPV6 address (16 octets)
		};
		enum errTypes
		{
			SOCKS5_OK = 0, // No error for SOCKS5
			SOCKS5_GEN_FAIL = 1, // General server failure
			SOCKS5_RULE_DENIED = 2, // Connection disallowed by ruleset
			SOCKS5_NET_UNREACH = 3, // Network unreachable
			SOCKS5_HOST_UNREACH = 4, // Host unreachable
			SOCKS5_CONN_REFUSED = 5, // Connection refused by the peer
			SOCKS5_TTL_EXPIRED = 6, // TTL Expired
			SOCKS5_CMD_UNSUP = 7, // Command unsupported
			SOCKS5_ADDR_UNSUP = 8, // Address type unsupported
			SOCKS4_OK = 90, // No error for SOCKS4
			SOCKS4_FAIL = 91, // Failed establishing connecting or not allowed
			SOCKS4_IDENTD_MISSING = 92, // Couldn't connect to the identd server
			SOCKS4_IDENTD_DIFFER = 93 // The ID reported by the application and by identd differ
		};
		enum cmdTypes
		{
			CMD_CONNECT = 1, // TCP Connect
			CMD_BIND = 2, // TCP Bind
			CMD_UDP = 3, // UDP associate
			CMD_RESOLVE = 0xF0 // for torsocks
		};
		enum socksVersions
		{
			SOCKS4 = 4, // SOCKS4
			SOCKS5 = 5 // SOCKS5
		};
		// A stream/UDP target that the outproxy would resolve on the local
		// network is refused here. Port 0 is never a valid SOCKS5 target, and
		// the address classification is the shared HTTP/SOCKS predicate so a
		// second copy cannot drop the IPv4-embedded IPv6 spellings.
		bool IsDeniedSocksTarget (std::string_view host, uint16_t port)
		{
			if (!port) return true;
			return i2p::proxy::IsBlockedClearnetTarget (host);
		}

		union address
		{
			uint32_t ip;
			SOCKSDnsAddress dns;
			uint8_t ipv6[16];
		};

		void EnterState (state nstate, uint8_t parseleft = 1);
		bool HandleData (uint8_t * sock_buff, std::size_t len);
		bool ValidateSOCKSRequest ();
		void HandleSockRecv (const boost::system::error_code & ecode, std::size_t bytes_transfered);
		void Terminate () override;
		void AsyncSockRead ();
		std::shared_ptr<SOCKSServer> GetServer () { return std::static_pointer_cast<SOCKSServer> (GetOwner ()); };
		boost::asio::const_buffer GenerateSOCKS4Response (errTypes error, uint32_t ip, uint16_t port);
		boost::asio::const_buffer GenerateSOCKS5Response (
			errTypes error, addrTypes type, const address & addr, uint16_t port);
		bool Socks5ChooseAuth ();
		authMethods ChooseAuthMethod () const;
		void Socks5UserPasswdResponse (bool success);
		/*
		 * Zero the decoded RFC 1929 fields; called after verification and on
		 * stop.
		 */
		void WipeCredentialFields () noexcept;
		bool VerifyUserPass ();
		void SocksRequestFailed (errTypes error);
		void SocksRequestSuccess ();
		void SentSocksFailed (const boost::system::error_code & ecode);
		void SentSocksDone (const boost::system::error_code & ecode);
		void SentSocksResponse (const boost::system::error_code & ecode);
		void ArmHandshakeDeadline ();
		void HandleHandshakeDeadline (const boost::system::error_code & ecode);
		void CancelHandshakeTimer () noexcept;
		void HandleStreamRequestComplete (std::shared_ptr<i2p::stream::Stream> stream);
		void ForwardSOCKS ();
		void AdvanceExit (SocksExitHandshake::Step step);

		template <typename Socket> void SocksUpstreamSuccess (std::shared_ptr<Socket> upstreamSock);
		template <typename Socket>
		void HandleUpstreamSuccessWritten (const boost::system::error_code & ecode, std::size_t transferred,
			std::size_t expected, std::shared_ptr<Socket> upstreamSock);
		template <typename Socket>
		void HandleUpstreamRemainingWritten (const boost::system::error_code & ecode, std::size_t transferred,
			std::size_t expected, std::shared_ptr<Socket> upstreamSock);
		template <typename Socket>
		void CompleteUpstreamHandover (
			std::unique_lock<std::recursive_mutex> & lock, std::shared_ptr<Socket> upstreamSock);
		template <typename Socket> void SendUpstreamRequest (std::shared_ptr<Socket> & upstreamSock);
		void HandleUpstreamConnected (
			const boost::system::error_code & ecode, const boost::asio::ip::tcp::endpoint & ep);
		void HandleUpstreamResolved (
			const boost::system::error_code & ecode, boost::asio::ip::tcp::resolver::results_type endpoints);

		boost::asio::ip::tcp::resolver m_proxy_resolver;
		boost::asio::steady_timer m_HandshakeTimer;
		uint8_t m_sock_buff[socks_buffer_size];
		std::shared_ptr<boost::asio::ip::tcp::socket> m_sock, m_upstreamSock;
#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
		std::shared_ptr<boost::asio::local::stream_protocol::socket> m_upstreamLocalSock;
#endif
		std::shared_ptr<i2p::stream::Stream> m_stream;
		uint8_t * m_remaining_data; //Data left to be sent
		uint8_t m_response[7 + SOCKS_MAX_HOSTNAME_SIZE];
		address m_address { }; //Address
		std::size_t m_remaining_data_len; //Size of the data left to be sent
		uint32_t m_4aip; //Used in 4a requests
		uint16_t m_port;
		uint8_t m_parseleft; //Octets left to parse
		authMethods m_authchosen; //Authentication chosen
		addrTypes m_addrtype; //Address type chosen
		socksVersions m_socksv; //Socks version
		cmdTypes m_cmd; // Command requested
		state m_state;
		const SocksExitMode m_ExitMode;
		// Stop may run outside the executor. Stream acquisition
		// can synchronously reject and re-enter the handler.
		std::recursive_mutex m_HandshakeMutex;
		SocksExitHandshake m_Exit;
		bool m_ExitStarted = false;
		const std::string m_UpstreamProxyAddress;
		const uint16_t m_UpstreamProxyPort;
		// Local RFC 1929 credential, snapshotted from the acceptor at accept
		// time.
		SOCKSUserPassAuth m_Auth;
		// Section-configured IPv4-to-domain mappings, snapshotted at accept.
		SocksIpMapping m_IpMappings;
		bool m_UpstreamSuccessPending = false;
		const bool m_FilterIRC;
		std::array<char, SOCKS_AUTH_BUFFER_SIZE> m_authUser { };
		std::array<char, SOCKS_AUTH_BUFFER_SIZE> m_authPassword { };
		std::size_t m_authUserLen = 0;
		std::size_t m_authPasswordLen = 0;
		bool m_authOfferedNone = false;
		bool m_authOfferedUserPass = false;
		bool m_authVerified = false;
		// Bytes that arrived in the same read as the credentials or the
		// method list. They are parsed only after the corresponding reply
		// write has completed, because every SOCKS reply reuses m_response
		// and Asio does not allow two overlapping async_write operations on
		// one socket.
		std::vector<uint8_t> m_DeferredAuthInput;
		std::shared_ptr<boost::asio::ip::udp::socket> m_UDPSocket;
		std::shared_ptr<i2p::datagram::DatagramDestination> m_UDPDatagrams;
		i2p::datagram::DatagramDestination::ReceiverRegistration m_UDPDatagramReceiver;
		i2p::datagram::DatagramDestination::ReceiverRegistration m_UDPRawReceiver;
		SocksUDPReplyMap m_UDPReplies;
		// The outstanding read owns its storage through cancellation.
		// A replacement association never reuses a previous buffer or grant.
		struct UDPAssociation
		{
			UDPAssociation (const boost::asio::ip::address & peer, uint16_t port) : client (peer, port) {}
			SocksUDPClient client;
			boost::asio::ip::udp::endpoint relay, sender;
			std::array<uint8_t, SOCKS_UDP_MAX_PACKET_SIZE + 1> buffer { };
			std::atomic<bool> stopped { false };
			std::atomic<size_t> pendingReplies { 0 };
		};
		std::shared_ptr<UDPAssociation> m_Association;
		uint16_t m_UDPRelayPort = 0;
		bool m_UDPPortHeld = false;
		bool m_UDPActive = false;
		void StartUDPAssociation ();
		void StopUDPAssociation ();
		void RecvFromUDP ();
		void HandleUDPReceive (const boost::system::error_code & ecode, std::size_t len,
			const std::shared_ptr<UDPAssociation> & association);
		void HandleLocalUDPDatagram (
			const uint8_t * buf, std::size_t len, const boost::asio::ip::udp::endpoint & sender);
		void HandleI2PUDPReply (const std::shared_ptr<UDPAssociation> & association,
			const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort,
			const uint8_t * buf, std::size_t len);
		void DeliverI2PUDPReply (const std::shared_ptr<UDPAssociation> & association,
			const i2p::data::IdentHash & from, uint16_t fromPort, uint16_t toPort, std::vector<uint8_t> payload);

	public:
		SOCKSHandler (std::shared_ptr<i2p::client::I2PService> parent,
			std::shared_ptr<boost::asio::ip::tcp::socket> sock, const std::string & upstreamAddr,
			const uint16_t upstreamPort, SocksExitMode mode)
			: I2PServiceHandler (parent)
			, m_proxy_resolver (parent->GetService ())
			, m_HandshakeTimer (parent->GetService ())
			, m_sock (sock)
			, m_stream (nullptr)
			, m_remaining_data (nullptr)
			, m_remaining_data_len (0)
			, m_4aip (0)
			, m_port (0)
			, m_parseleft (0)
			, m_authchosen (AUTH_UNACCEPTABLE)
			, m_addrtype (ADDR_IPV4)
			, m_socksv (SOCKS5)
			, m_cmd (CMD_CONNECT)
			, m_state (GET_SOCKSV)
			, m_ExitMode (mode)
			, m_UpstreamProxyAddress (upstreamAddr)
			, m_UpstreamProxyPort (upstreamPort)
			, m_Auth (std::static_pointer_cast<SOCKSServer> (parent)->GetAuth ())
			, m_IpMappings (std::static_pointer_cast<SOCKSServer> (parent)->GetIpMappings ())
			, m_FilterIRC (std::static_pointer_cast<SOCKSServer> (parent)->FiltersIRC ())
		{
			m_address.ip = 0;
			EnterState (GET_SOCKSV);
		}

		~SOCKSHandler () { Terminate (); }
		void Handle () override
		{
			std::lock_guard lock (m_HandshakeMutex);
			if (!m_sock) return;
			ArmHandshakeDeadline ();
			AsyncSockRead ();
		}
	};

	void SOCKSHandler::ArmHandshakeDeadline ()
	{
		auto weak = weak_from_this ();
		m_HandshakeTimer.expires_after (std::chrono::seconds (SOCKS_HANDSHAKE_TIMEOUT));
		m_HandshakeTimer.async_wait (
			[weak] (const boost::system::error_code & ecode)
			{
				if (ecode) return;
				auto self = weak.lock ();
				if (self) self->HandleHandshakeDeadline (boost::system::error_code ());
			});
	}

	void SOCKSHandler::HandleHandshakeDeadline (const boost::system::error_code &)
	{
		// Terminate() is idempotent and owns the Kill() transition; clearing
		// the flag here first would make it return without closing the
		// socket.
		LogPrint (eLogWarning, "SOCKS: handshake was not completed in ", SOCKS_HANDSHAKE_TIMEOUT,
			" seconds, closing connection");
		Terminate ();
	}

	void SOCKSHandler::CancelHandshakeTimer () noexcept
	{
		try
		{
			m_HandshakeTimer.cancel ();
		}
		catch (const boost::system::system_error &)
		{
		}
	}

	void SOCKSHandler::AsyncSockRead ()
	{
		LogPrint (eLogDebug, "SOCKS: Async sock read");
		if (m_sock)
		{
			m_sock->async_receive (boost::asio::buffer (m_sock_buff, socks_buffer_size),
				std::bind (
					&SOCKSHandler::HandleSockRecv, shared_from_this (), std::placeholders::_1, std::placeholders::_2));
		}
		else
		{
			LogPrint (eLogError, "SOCKS: No socket for read");
		}
	}

	void SOCKSHandler::Terminate ()
	{
		std::lock_guard lock (m_HandshakeMutex);
		boost::system::error_code ignored;
		m_UpstreamSuccessPending = false;
		CancelHandshakeTimer ();
		// Any decoded credential is dropped before the socket state changes.
		WipeCredentialFields ();
		if (!m_DeferredAuthInput.empty ())
		{
			OPENSSL_cleanse (m_DeferredAuthInput.data (), m_DeferredAuthInput.size ());
			m_DeferredAuthInput.clear ();
		}
		if (Kill ()) return;
		if (m_sock)
		{
			LogPrint (eLogDebug, "SOCKS: Closing socket");
			m_sock->close (ignored);
			m_sock = nullptr;
		}
		if (m_upstreamSock)
		{
			LogPrint (eLogDebug, "SOCKS: Closing upstream socket");
			m_upstreamSock->close (ignored);
			m_upstreamSock = nullptr;
		}
#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
		if (m_upstreamLocalSock)
		{
			LogPrint (eLogDebug, "SOCKS: Closing upstream local socket");
			m_upstreamLocalSock->close (ignored);
			m_upstreamLocalSock = nullptr;
		}
#endif
		if (m_stream)
		{
			LogPrint (eLogDebug, "SOCKS: Closing stream");
			m_stream->AsyncClose ();
			m_stream = nullptr;
		}
		StopUDPAssociation ();
		// Destruction can reach this path after the final shared owner has
		// gone. Only active teardown can still notify the owner registry.
		if (auto self = weak_from_this ().lock ()) Done (std::move (self));
	}

	void SOCKSHandler::StopUDPAssociation ()
	{
		if (m_Association) m_Association->stopped.store (true, std::memory_order_release);
		m_Association.reset ();
		m_UDPActive = false;
		auto datagramReceiver = std::move (m_UDPDatagramReceiver);
		auto rawReceiver = std::move (m_UDPRawReceiver);
		m_UDPDatagramReceiver = { };
		m_UDPRawReceiver = { };
		if (datagramReceiver) datagramReceiver.Reset ();
		if (rawReceiver) rawReceiver.Reset ();
		if (m_UDPSocket)
		{
			boost::system::error_code ignored;
			m_UDPSocket->cancel (ignored);
			m_UDPSocket->close (ignored);
			m_UDPSocket.reset ();
		}
		m_UDPDatagrams.reset ();
		m_UDPReplies.Clear ();
		if (m_UDPPortHeld)
		{
			m_UDPPortHeld = false;
			if (auto server = GetServer ()) server->ReleaseLocalUDPPort (m_UDPRelayPort);
		}
		m_UDPRelayPort = 0;
	}

	void SOCKSHandler::StartUDPAssociation ()
	{
		auto owner = GetOwner ();
		auto server = GetServer ();
		if (!owner || !server || !m_sock)
		{
			Terminate ();
			return;
		}
		auto localDest = owner->GetLocalDestination ();
		if (!localDest)
		{
			SocksRequestFailed (SOCKS5_GEN_FAIL);
			return;
		}
		StopUDPAssociation ();
		boost::system::error_code addressError;
		const auto peer = m_sock->remote_endpoint (addressError);
		if (addressError || peer.address ().is_unspecified ()) return Terminate ();
		const auto local = m_sock->local_endpoint (addressError);
		if (addressError || local.address ().is_unspecified ()) return Terminate ();
		const auto association = std::make_shared<UDPAssociation> (peer.address (), m_port);
		// Keep failed candidates reserved during the bounded scan so
		// the next attempt cannot immediately select the same busy port.
		std::array<uint16_t, 16> candidates { };
		auto rollback = i2p::modern::ScopeExit ([&] {
			for (auto port : candidates)
				if (port) server->ReleaseLocalUDPPort (port);
		});
		for (auto & port : candidates)
		{
			auto endpoint = server->GetNextLocalUDPEndpoint ();
			if (!endpoint.port ()) break;
			port = endpoint.port ();
			endpoint.address (local.address ());
			auto socket = std::make_shared<boost::asio::ip::udp::socket> (owner->GetService ());
			boost::system::error_code ec;
			socket->open (endpoint.protocol (), ec);
			if (!ec) socket->bind (endpoint, ec);
			if (!ec)
			{
				std::shared_ptr<i2p::datagram::DatagramDestination> datagrams;
				try
				{
					datagrams = localDest->CreateDatagramDestination (false, i2p::datagram::eDatagramV1);
					if (!datagrams) break;
					auto weak = weak_from_this ();
					auto receiver = [weak, association] (const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort,
										const uint8_t * buf, size_t len, const i2p::util::Mapping *)
					{
						if (auto self = weak.lock ()) self->HandleI2PUDPReply (association, from, fromPort, toPort, buf, len);
					};
					auto rawReceiver = [] (uint8_t, uint16_t, uint16_t, const uint8_t *, size_t) { };
					auto claimed = datagrams->ClaimTunnelReceivers (receiver, rawReceiver, endpoint.port ());
					socket->non_blocking (true, ec);
					if (ec)
					{
						claimed.first.Reset ();
						claimed.second.Reset ();
						boost::system::error_code ignored;
						socket->close (ignored);
						continue;
					}
					m_UDPSocket = std::move (socket);
					m_UDPDatagrams = std::move (datagrams);
					m_UDPDatagramReceiver = claimed.first;
					m_UDPRawReceiver = claimed.second;
					m_UDPRelayPort = endpoint.port ();
					m_UDPPortHeld = true;
					m_UDPActive = true;
					association->relay = endpoint;
					m_Association = association;
					port = 0; // StopUDPAssociation owns this reservation.
					break;
				}
				catch (const std::exception &)
				{
					boost::system::error_code ignored;
					socket->close (ignored);
					continue;
				}
			}
			boost::system::error_code ignored;
			socket->close (ignored);
		}
		if (!m_UDPSocket)
		{
			LogPrint (eLogError, "SOCKS: Unable to allocate local UDP relay endpoint");
			SocksRequestFailed (SOCKS5_GEN_FAIL);
			return;
		}
		auto self = shared_from_this ();
		boost::asio::post (owner->GetService (),
			[self, association] ()
			{
				std::lock_guard lock (self->m_HandshakeMutex);
				if (self->m_sock && self->m_Association == association) self->SocksRequestSuccess ();
			});
	}

	void SOCKSHandler::RecvFromUDP ()
	{
		if (!m_UDPActive || !m_UDPSocket || !m_Association) return;
		auto self = shared_from_this ();
		const auto association = m_Association;
		m_UDPSocket->async_receive_from (boost::asio::buffer (association->buffer), association->sender,
			[self, association] (const boost::system::error_code & ecode, std::size_t len)
			{ self->HandleUDPReceive (ecode, len, association); });
	}

	void SOCKSHandler::HandleUDPReceive (const boost::system::error_code & ecode, std::size_t len,
		const std::shared_ptr<UDPAssociation> & association)
	{
		std::lock_guard lock (m_HandshakeMutex);
		if (!m_UDPActive || association != m_Association || !m_UDPSocket) return;
		if (ecode)
		{
			if (ecode == boost::asio::error::operation_aborted) return;
			if (ecode == boost::asio::error::message_size)
				LogPrint (eLogWarning, "SOCKS: UDP relay rejected oversized datagram");
			else
				LogPrint (eLogWarning, "SOCKS: UDP relay receive error: ", ecode.message ());
			RecvFromUDP ();
			return;
		}
		if (len > SOCKS_UDP_MAX_PACKET_SIZE)
		{
			LogPrint (eLogWarning, "SOCKS: UDP relay rejected oversized datagram");
			RecvFromUDP ();
			return;
		}
		if (len && association->client.Accepts (association->sender))
			HandleLocalUDPDatagram (association->buffer.data (), len, association->sender);
		RecvFromUDP ();
	}

	void SOCKSHandler::HandleLocalUDPDatagram (
		const uint8_t * buf, std::size_t len, const boost::asio::ip::udp::endpoint & sender)
	{
		SocksUDPRequest request;
		if (!ParseSocksUDPRequest (std::span<const uint8_t> (buf, len), request))
		{
			LogPrint (eLogWarning, "SOCKS: Invalid UDP request header");
			return;
		}
		if (request.payload.size () > i2p::datagram::MAX_DATAGRAM_SIZE || !m_UDPDatagrams)
		{
			LogPrint (eLogWarning, "SOCKS: UDP payload rejected");
			return;
		}
		const auto association = m_Association;
		if (!association || !association->client.Accepts (sender)) return;
		auto address = request.Resolve (i2p::client::context.GetAddressBook ());
		if (!address)
		{
			LogPrint (eLogWarning, "SOCKS: UDP destination unavailable");
			return;
		}
		i2p::datagram::DatagramDelivery delivery;
		delivery.cancellation = std::shared_ptr<std::atomic<bool>> (association, &association->stopped);
		delivery.deadline = i2p::datagram::DatagramDelivery::Clock::now ()
			+ std::chrono::milliseconds (SOCKS_UDP_REPLY_MAPPING_TTL_MS);
		// Delivery of replies is serialized by m_HandshakeMutex. Only
		// admitted sends can change the client's endpoint or reply map.
		if (!m_UDPDatagrams->SendDatagramTo (request.payload.data (), request.payload.size (), address->identHash,
				m_UDPRelayPort, request.port, i2p::datagram::eDatagramV1, delivery))
			return;
		if (m_Association != association || !association->client.Bind (sender)) return;
		m_UDPReplies.Bind (address->identHash, request.port,
			std::span<const uint8_t> (request.header.data (), request.headerLength), sender,
			i2p::util::GetMonotonicMilliseconds ());
	}

	void SOCKSHandler::HandleI2PUDPReply (const std::shared_ptr<UDPAssociation> & association,
		const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, std::size_t len)
	{
		if ((!buf && len) || len > i2p::datagram::MAX_DATAGRAM_SIZE || association->stopped.load ()) return;
		auto owner = GetOwner ();
		if (!owner) return;
		// No handler lock on the datagram thread. Stop drains the
		// registration while holding it. A discarded executor callback
		// still returns its reservation.
		const auto pending = association->pendingReplies.fetch_add (1, std::memory_order_relaxed);
		auto release = i2p::modern::ScopeExit (
			[association] { association->pendingReplies.fetch_sub (1, std::memory_order_relaxed); });
		if (pending >= i2p::datagram::DATAGRAM_SEND_QUEUE_MAX_SIZE) return;
		std::vector<uint8_t> payload;
		if (len) payload.assign (buf, buf + len);
		boost::asio::post (owner->GetService (),
			[weak = weak_from_this (), association, identity = from.GetIdentHash (), fromPort, toPort,
				payload = std::move (payload), release = std::move (release)] () mutable
			{
				(void)release;
				if (auto self = weak.lock ())
					self->DeliverI2PUDPReply (association, identity, fromPort, toPort, std::move (payload));
			});
	}

	void SOCKSHandler::DeliverI2PUDPReply (const std::shared_ptr<UDPAssociation> & association,
		const i2p::data::IdentHash & identity, uint16_t fromPort, uint16_t toPort, std::vector<uint8_t> payload)
	{
		std::lock_guard lock (m_HandshakeMutex);
		if (!m_UDPActive || !m_UDPSocket || m_Association != association || toPort != m_UDPRelayPort) return;
		SocksUDPReplyMap::Entry entry;
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		if (!m_UDPReplies.Lookup (identity, fromPort, entry, now)) return;
		std::vector<uint8_t> wrapped;
		if (!BuildSocksUDPReply (entry.header, payload, wrapped))
		{
			LogPrint (eLogWarning, "SOCKS: UDP reply rejected");
			return;
		}
		boost::system::error_code ec;
		m_UDPSocket->send_to (boost::asio::buffer (wrapped), entry.client, 0, ec);
		if (ec) LogPrint (eLogInfo, "SOCKS: UDP reply send failed: ", ec.message ());
	}

	boost::asio::const_buffer SOCKSHandler::GenerateSOCKS4Response (
		SOCKSHandler::errTypes error, uint32_t ip, uint16_t port)
	{
		assert (error >= SOCKS4_OK);
		m_response[0] = '\x00'; // version
		m_response[1] = static_cast<uint8_t> (error); // response code
		htobe16buf (m_response + 2, port); // port
		htobe32buf (m_response + 4, ip); // IP
		return boost::asio::const_buffer (m_response, 8);
	}

	boost::asio::const_buffer SOCKSHandler::GenerateSOCKS5Response (
		SOCKSHandler::errTypes error, SOCKSHandler::addrTypes type, const SOCKSHandler::address & addr, uint16_t port)
	{
		size_t size = 6; // header + port
		assert (error <= SOCKS5_ADDR_UNSUP);
		m_response[0] = '\x05'; // version
		m_response[1] = static_cast<uint8_t> (error); // response code
		m_response[2] = '\x00'; // reserved
		m_response[3] = static_cast<uint8_t> (type); // address type
		switch (type)
		{
		case ADDR_IPV4:
			size += 4;
			htobe32buf (m_response + 4, addr.ip);
			htobe16buf (m_response + size - 2, port);
			break;
		case ADDR_IPV6:
			size += 16;
			memcpy (m_response + 4, addr.ipv6, 16);
			htobe16buf (m_response + size - 2, port);
			break;
		case ADDR_DNS:
			std::string address (addr.dns.value, addr.dns.size);
			if (addr.dns.size >= 4
				&& address.substr (addr.dns.size - 4, 4) == ".i2p") // overwrite if requested address inside I2P
			{
				m_response[3] = ADDR_IPV4;
				size += 4;
				memset (m_response + 4, 0, 6); // six HEX zeros
			}
			else
			{
				size += (1 + addr.dns.size); /* name length + resolved address */
				m_response[4] = addr.dns.size;
				memcpy (m_response + 5, addr.dns.value, addr.dns.size);
				htobe16buf (m_response + size - 2, port);
			}
			break;
		}
		return boost::asio::const_buffer (m_response, size);
	}

	SOCKSHandler::authMethods SOCKSHandler::ChooseAuthMethod () const
	{
		switch (SOCKSChooseAuthMethod (m_Auth.IsEnabled (), m_authOfferedNone, m_authOfferedUserPass))
		{
		case SOCKSAuthMethodChoice::None: return AUTH_NONE;
		case SOCKSAuthMethodChoice::UserPass: return AUTH_USERPASSWD;
		case SOCKSAuthMethodChoice::Unacceptable: break;
		}
		return AUTH_UNACCEPTABLE;
	}

	void SOCKSHandler::WipeCredentialFields () noexcept
	{
		OPENSSL_cleanse (m_authUser.data (), m_authUser.size ());
		OPENSSL_cleanse (m_authPassword.data (), m_authPassword.size ());
		m_authUserLen = 0;
		m_authPasswordLen = 0;
	}

	bool SOCKSHandler::VerifyUserPass ()
	{
		// m_Auth.Verify() is constant-time and fail-closed when the local
		// credential is unusable. Only the non-secret outcome is logged.
		const bool accepted = m_Auth.Verify (std::string_view (m_authUser.data (), m_authUserLen),
			std::string_view (m_authPassword.data (), m_authPasswordLen));
		WipeCredentialFields ();
		if (accepted)
			LogPrint (eLogDebug, "SOCKS: v5 user/password authentication accepted");
		else
			LogPrint (eLogWarning, "SOCKS: v5 user/password authentication failed");
		return accepted;
	}

	bool SOCKSHandler::Socks5ChooseAuth ()
	{
		m_response[0] = '\x05'; // Version
		m_response[1] = static_cast<uint8_t> (m_authchosen); // Response code
		boost::asio::const_buffer response (m_response, 2);
		if (m_authchosen == AUTH_UNACCEPTABLE)
		{
			LogPrint (eLogWarning, "SOCKS: v5 authentication negotiation failed");
			boost::asio::async_write (*m_sock, response,
				std::bind (&SOCKSHandler::SentSocksFailed, shared_from_this (), std::placeholders::_1));
			return false;
		}
		else
		{
			LogPrint (eLogDebug, "SOCKS: v5 choosing authentication method: ", m_authchosen);
			boost::asio::async_write (*m_sock, response,
				std::bind (&SOCKSHandler::SentSocksResponse, shared_from_this (), std::placeholders::_1));
			return true;
		}
	}

	void SOCKSHandler::Socks5UserPasswdResponse (bool success)
	{
		m_response[0] = 1; // Version of the subnegotiation
		m_response[1] = success ? 0 : 1; // RFC 1929 STATUS
		LogPrint (eLogDebug, "SOCKS: v5 user/password response: ", success ? "accepted" : "rejected");
		auto response = boost::asio::const_buffer (m_response, 2);
		if (success)
			// Keep the connection: the request follows in the same stream.
			boost::asio::async_write (*m_sock, response,
				std::bind (&SOCKSHandler::SentSocksResponse, shared_from_this (), std::placeholders::_1));
		else
			// A rejected sub-negotiation always closes the connection, so a
			// pipelined request behind it can never be served.
			boost::asio::async_write (*m_sock, response,
				std::bind (&SOCKSHandler::SentSocksFailed, shared_from_this (), std::placeholders::_1));
	}

	// Send one version-specific refusal reply. Write completion
	// terminates the connection for both SOCKS4 and SOCKS5, so no
	// further request bytes are ever interpreted.
	void SOCKSHandler::SocksRequestFailed (SOCKSHandler::errTypes error)
	{
		if (!m_sock) return;
		boost::asio::const_buffer response (nullptr, 0);
		assert (error != SOCKS4_OK && error != SOCKS5_OK);
		switch (m_socksv)
		{
		case SOCKS4:
			LogPrint (eLogWarning, "SOCKS: v4 request failed: ", error);
			if (error < SOCKS4_OK) error = SOCKS4_FAIL; // Transparently map SOCKS5 errors
			response = GenerateSOCKS4Response (error, m_4aip, m_port);
			break;
		case SOCKS5:
			LogPrint (eLogWarning, "SOCKS: v5 request failed: ", error);
			response = GenerateSOCKS5Response (error, m_addrtype, m_address, m_port);
			break;
		}
		boost::asio::async_write (
			*m_sock, response, std::bind (&SOCKSHandler::SentSocksFailed, shared_from_this (), std::placeholders::_1));
	}

	void SOCKSHandler::SocksRequestSuccess ()
	{
		boost::asio::const_buffer response (nullptr, 0);
		// TODO: this should depend on things like the command type and
		// callbacks may change
		switch (m_socksv)
		{
		case SOCKS4:
			LogPrint (eLogInfo, "SOCKS: v4 connection success");
			response = GenerateSOCKS4Response (SOCKS4_OK, m_4aip, m_port);
			break;
		case SOCKS5:
			LogPrint (eLogInfo, "SOCKS: v5 connection success");
			if (m_cmd == CMD_UDP)
			{
				if (!m_Association || !m_UDPSocket || !m_UDPRelayPort) return Terminate ();
				const auto size = SOCKS5UdpAssociateReply (m_Association->relay, m_response);
				if (!size) return Terminate ();
				response = boost::asio::const_buffer (m_response, size);
			}
			else
			{
				// A successful CONNECT has no meaningful bound endpoint on an
				// I2P stream. 127.0.0.1:1 is the I2P Java confirmConnection()
				// reply; the previous own-b32/truncated-stream-ID trick could
				// emit a wildcard address and a meaningless port.
				const auto reply = SOCKS5ConnectSuccessReply ();
				std::copy (reply.begin (), reply.end (), m_response);
				response = boost::asio::const_buffer (m_response, reply.size ());
			}
			break;
		}
		// Deliver coalesced exit data after the success reply
		// and before exposing the stream to the tunnel pump.
		const std::array<boost::asio::const_buffer, 2> reply { response, boost::asio::buffer (m_Exit.Payload ()) };
		boost::asio::async_write (
			*m_sock, reply, std::bind (&SOCKSHandler::SentSocksDone, shared_from_this (), std::placeholders::_1));
	}

	void SOCKSHandler::EnterState (SOCKSHandler::state nstate, uint8_t parseleft)
	{
		switch (nstate)
		{
		case GET_PORT: parseleft = 2; break;
		case GET_IPV4:
			m_addrtype = ADDR_IPV4;
			m_address.ip = 0;
			parseleft = 4;
			break;
		case GET4_IDENT: m_4aip = m_address.ip; break;
		case GET4A_HOST:
		case GET5_HOST:
			m_addrtype = ADDR_DNS;
			m_address.dns.size = 0;
			break;
		case GET5_IPV6:
			m_addrtype = ADDR_IPV6;
			parseleft = 16;
			break;
		default:;
		}
		m_parseleft = parseleft;
		m_state = nstate;
	}

	// Final request checks before any destination work. IP literals are
	// converted to their textual form first, so the rest of the path only
	// deals with host names. A CONNECT/UDP request for a name that is not
	// an `.i2p` host must not reach a loopback, private, link-local or
	// multicast target: the proxy is an I2P forward proxy and must never
	// become a local-network pivot. A RESOLVE (torsocks) request is exempt
	// because it maps the name to a fake 255/8 address and opens nothing.
	bool SOCKSHandler::ValidateSOCKSRequest ()
	{
		if (m_cmd != CMD_CONNECT && m_cmd != CMD_UDP && m_cmd != CMD_RESOLVE)
		{
			LogPrint (eLogError, "SOCKS: Unsupported command: ", m_cmd);
			SocksRequestFailed (SOCKS5_CMD_UNSUP);
			return false;
		}
		// Convert IP literals to their textual form before classification.
		// Section-configured Java `ipmapping.<ip>=<domain>` entries replace a
		// canonical IPv4 destination before any filter or target check, and
		// never trigger a DNS lookup. This matches Java SOCKS4/4a/5.
		if (m_addrtype == ADDR_IPV4)
		{
			auto value = i2p::util::net::FormatAddress (boost::asio::ip::address_v4 (m_address.ip));
			std::string mapped = m_cmd == CMD_UDP ? std::string { } : m_IpMappings.Lookup (value);
			if (!mapped.empty ())
			{
				LogPrint (eLogDebug, "SOCKS: Applied configured IPv4-to-domain mapping");
				value = std::move (mapped);
			}
			if (!m_address.dns.SetString (value))
			{
				SocksRequestFailed (SOCKS5_ADDR_UNSUP);
				return false;
			}
			m_addrtype = ADDR_DNS;
		}
		else if (m_addrtype == ADDR_IPV6)
		{
			boost::asio::ip::address_v6::bytes_type bytes;
			memcpy (bytes.data (), m_address.ipv6, bytes.size ());
			auto value = i2p::util::net::FormatAddress (boost::asio::ip::address_v6 (bytes));
			if (!m_address.dns.SetString (value))
			{
				SocksRequestFailed (SOCKS5_ADDR_UNSUP);
				return false;
			}
			m_addrtype = ADDR_DNS;
		}
		if (m_addrtype != ADDR_DNS)
		{
			SocksRequestFailed (SOCKS5_ADDR_UNSUP);
			return false;
		}
		if (m_FilterIRC && (m_cmd != CMD_CONNECT || !m_port || !i2p::client::IsI2PHost (m_address.dns.GetString ())))
		{
			SocksRequestFailed (SOCKS5_CMD_UNSUP);
			return false;
		}
		const auto host = m_address.dns.GetString ();
		if (m_cmd == CMD_UDP)
		{
			// RFC 1928: the UDP ASSOCIATE DST.ADDR/DST.PORT is the client's
			// expected bind endpoint (0.0.0.0/:: when unknown), never a
			// remote target. The relay allocates its own local endpoint and
			// validates every per-datagram destination separately.
			if (!IsSocksUDPAssociateTargetAllowed (host))
			{
				SocksRequestFailed (SOCKS5_ADDR_UNSUP);
				return false;
			}
			return true;
		}
		if (m_cmd != CMD_RESOLVE && !i2p::client::IsI2PHost (host) && IsDeniedSocksTarget (host, m_port))
		{
			LogPrint (eLogWarning, "SOCKS: Denied loopback/private target");
			SocksRequestFailed (SOCKS5_RULE_DENIED);
			return false;
		}
		return true;
	}

	// Run the handshake state machine over one read. Returns true when the
	// request reached the READY state and the caller must continue
	// (resolve-cache substitution, destination stream request or upstream
	// forwarding); false when a reply was queued, in which case the
	// remaining bytes are replayed by the write completion and the caller
	// must not start another read. The buffer is consumed incrementally,
	// so a fragment boundary can fall anywhere in the version, method
	// list, address or port. A refusal ends the exchange: one status reply
	// is written and the connection is closed, so no further request bytes
	// are parsed for it.
	bool SOCKSHandler::HandleData (uint8_t * sock_buff, std::size_t len)
	{
		assert (len); // This should always be called with a least a byte left to parse
		while (len > 0)
		{
			switch (m_state)
			{
			case GET_SOCKSV:
				m_socksv = (SOCKSHandler::socksVersions)*sock_buff;
				switch (*sock_buff)
				{
				case SOCKS4:
					// SOCKS4 has no credential exchange. With local
					// authentication enabled it fails closed instead of
					// passing an unauthenticated client to the request parser.
					if (m_Auth.IsEnabled ())
					{
						LogPrint (eLogWarning, "SOCKS: Rejecting SOCKS4 because local authentication is enabled");
						SocksRequestFailed (SOCKS4_FAIL);
						return false;
					}
					EnterState (GET_COMMAND); //Initialize the parser at the right position
					break;
				case SOCKS5:
					EnterState (GET5_AUTHNUM); //Initialize the parser at the right position
					break;
				default:
					LogPrint (eLogError, "SOCKS: Rejected invalid version: ", ((int)*sock_buff));
					Terminate ();
					return false;
				}
				break;
			case GET5_AUTHNUM:
				// `05 00` (an empty method list) is invalid: without this check
				// m_parseleft would underflow and treat following bytes as
				// offered methods.
				if (!*sock_buff)
				{
					LogPrint (eLogWarning, "SOCKS: v5 empty authentication method list");
					m_authchosen = AUTH_UNACCEPTABLE;
					Socks5ChooseAuth ();
					return false;
				}
				EnterState (GET5_AUTH, *sock_buff);
				break;
			case GET5_AUTH:
				m_parseleft--;
				// Remember every offered method and decide once the list ends,
				// so an early 0x00 cannot override a later 0x02.
				if (*sock_buff == AUTH_NONE)
					m_authOfferedNone = true;
				else if (*sock_buff == AUTH_USERPASSWD)
					m_authOfferedUserPass = true;
				if (m_parseleft == 0)
				{
					m_authchosen = ChooseAuthMethod ();
					if (!Socks5ChooseAuth ()) return false;
					if (m_authchosen == AUTH_USERPASSWD)
						EnterState (GET5_USERPASSWD);
					else
						EnterState (GET5_REQUESTV);
					m_DeferredAuthInput.assign (sock_buff + 1, sock_buff + len);
					return false; // resume in SentSocksResponse
				}
				break;
			case GET_COMMAND:
				switch (*sock_buff)
				{
				case CMD_CONNECT:
				case CMD_BIND:
				case CMD_RESOLVE: break;
				case CMD_UDP:
					if (m_socksv == SOCKS5) break;
					[[fallthrough]];
				default:
					LogPrint (eLogError, "SOCKS: Invalid command: ", ((int)*sock_buff));
					SocksRequestFailed (SOCKS5_GEN_FAIL);
					return false;
				}
				m_cmd = (SOCKSHandler::cmdTypes)*sock_buff;
				switch (m_socksv)
				{
				case SOCKS5: EnterState (GET5_GETRSV); break;
				case SOCKS4: EnterState (GET_PORT); break;
				}
				break;
			case GET_PORT:
				m_port = (m_port << 8) | ((uint16_t)*sock_buff);
				m_parseleft--;
				if (m_parseleft == 0)
				{
					switch (m_socksv)
					{
					case SOCKS5: EnterState (READY); break;
					case SOCKS4: EnterState (GET_IPV4); break;
					}
				}
				break;
			case GET_IPV4:
				m_address.ip = (m_address.ip << 8) | ((uint32_t)*sock_buff);
				m_parseleft--;
				if (m_parseleft == 0)
				{
					switch (m_socksv)
					{
					case SOCKS5: EnterState (GET_PORT); break;
					case SOCKS4:
						EnterState (GET4_IDENT);
						m_4aip = m_address.ip;
						break;
					}
				}
				break;
			case GET4_IDENT:
				if (!*sock_buff)
				{
					if (m_4aip == 0 || m_4aip > 255)
						EnterState (READY);
					else
						EnterState (GET4A_HOST);
				}
				break;
			case GET4A_HOST:
				if (!*sock_buff)
				{
					EnterState (READY);
					break;
				}
				if (m_address.dns.size >= SOCKS_MAX_HOSTNAME_SIZE)
				{
					LogPrint (eLogError, "SOCKS: v4a req failed: destination is too large");
					SocksRequestFailed (SOCKS4_FAIL);
					return false;
				}
				if (!m_address.dns.push_back (*sock_buff))
				{
					LogPrint (eLogError, "SOCKS: v4a req failed: destination is too large");
					SocksRequestFailed (SOCKS4_FAIL);
					return false;
				}
				break;
			case GET5_REQUESTV:
				// Defence in depth: an enabled local credential must have been
				// verified before the request parser is reachable, whatever the
				// method negotiation did.
				if (m_Auth.IsEnabled () && !m_authVerified)
				{
					LogPrint (eLogError, "SOCKS: Rejecting request that skipped local authentication");
					SocksRequestFailed (SOCKS5_RULE_DENIED);
					return false;
				}
				if (*sock_buff != SOCKS5)
				{
					LogPrint (eLogError, "SOCKS: v5 rejected unknown request version: ", ((int)*sock_buff));
					SocksRequestFailed (SOCKS5_GEN_FAIL);
					return false;
				}
				EnterState (GET_COMMAND);
				break;
			case GET5_GETRSV:
				if (*sock_buff != 0)
				{
					LogPrint (eLogError, "SOCKS: v5 unknown reserved field: ", ((int)*sock_buff));
					SocksRequestFailed (SOCKS5_GEN_FAIL);
					return false;
				}
				EnterState (GET5_GETADDRTYPE);
				break;
			case GET5_GETADDRTYPE:
				switch (*sock_buff)
				{
				case ADDR_IPV4: EnterState (GET_IPV4); break;
				case ADDR_IPV6: EnterState (GET5_IPV6); break;
				case ADDR_DNS: EnterState (GET5_HOST_SIZE); break;
				default:
					LogPrint (eLogError, "SOCKS: v5 unknown address type: ", ((int)*sock_buff));
					SocksRequestFailed (SOCKS5_GEN_FAIL);
					return false;
				}
				break;
			case GET5_IPV6:
				m_address.ipv6[16 - m_parseleft] = *sock_buff;
				m_parseleft--;
				if (m_parseleft == 0) EnterState (GET_PORT);
				break;
			case GET5_HOST_SIZE:
				if (*sock_buff == 0)
				{
					LogPrint (eLogError, "SOCKS: v5 empty destination name");
					SocksRequestFailed (SOCKS5_ADDR_UNSUP);
					return false;
				}
				EnterState (GET5_HOST, *sock_buff);
				break;
			case GET5_HOST:
				if (!m_address.dns.push_back (*sock_buff))
				{
					LogPrint (eLogError, "SOCKS: v5 destination name is too large");
					SocksRequestFailed (SOCKS5_ADDR_UNSUP);
					return false;
				}
				m_parseleft--;
				if (m_parseleft == 0) EnterState (GET_PORT);
				break;
			case GET5_USERPASSWD:
				if (*sock_buff != 1)
				{
					LogPrint (eLogError, "SOCKS: v5 rejected invalid username/password subnegotiation");
					Socks5UserPasswdResponse (false);
					return false;
				}
				EnterState (GET5_USER_SIZE);
				break;
			case GET5_USER_SIZE:
				// RFC 1929: ULEN is 1..255, so an empty username is invalid.
				if (!SOCKSUserPassFieldValid (*sock_buff))
				{
					LogPrint (eLogWarning, "SOCKS: v5 rejected empty or oversized username field");
					Socks5UserPasswdResponse (false);
					return false;
				}
				m_authUserLen = 0;
				EnterState (GET5_USER, *sock_buff);
				break;
			case GET5_USER:
				if (m_authUserLen >= SOCKS_AUTH_MAX_FIELD_SIZE)
				{
					LogPrint (eLogWarning, "SOCKS: v5 rejected oversized username");
					Socks5UserPasswdResponse (false);
					return false;
				}
				m_authUser[m_authUserLen++] = static_cast<char> (*sock_buff);
				m_parseleft--;
				if (m_parseleft == 0) EnterState (GET5_PASSWD_SIZE);
				break;
			case GET5_PASSWD_SIZE:
				// RFC 1929: PLEN is 1..255, so an empty password is invalid.
				if (!SOCKSUserPassFieldValid (*sock_buff))
				{
					LogPrint (eLogWarning, "SOCKS: v5 rejected empty or oversized password field");
					Socks5UserPasswdResponse (false);
					return false;
				}
				m_authPasswordLen = 0;
				EnterState (GET5_PASSWD, *sock_buff);
				break;
			case GET5_PASSWD:
				if (m_authPasswordLen >= SOCKS_AUTH_MAX_FIELD_SIZE)
				{
					LogPrint (eLogWarning, "SOCKS: v5 rejected oversized password");
					Socks5UserPasswdResponse (false);
					return false;
				}
				m_authPassword[m_authPasswordLen++] = static_cast<char> (*sock_buff);
				m_parseleft--;
				if (m_parseleft == 0)
				{
					const bool accepted = VerifyUserPass ();
					m_authVerified = accepted;
					Socks5UserPasswdResponse (accepted);
					// Never fall through to the request parser: the write
					// callback closes the connection after reporting failure.
					if (!accepted) return false;
					EnterState (GET5_REQUESTV);
					m_DeferredAuthInput.assign (sock_buff + 1, sock_buff + len);
					return false; // resume in SentSocksResponse
				}
				break;
			default:
				LogPrint (eLogError, "SOCKS: Parse state?? ", m_state);
				Terminate ();
				return false;
			}
			sock_buff++;
			len--;
			if (m_state == READY)
			{
				m_remaining_data_len = len;
				m_remaining_data = sock_buff;
				return ValidateSOCKSRequest ();
			}
		}
		return true;
	}

	void SOCKSHandler::HandleSockRecv (const boost::system::error_code & ecode, std::size_t len)
	{
		std::lock_guard lock (m_HandshakeMutex);
		if (!m_sock) return;
		LogPrint (eLogDebug, "SOCKS: Received ", len, " bytes");
		// After UDP ASSOCIATE the TCP socket only owns the lifetime.
		// Extra bytes must never reenter the request state machine.
		if (m_UDPActive) return Terminate ();
		if (ecode)
		{
			LogPrint (eLogWarning, "SOCKS: Recv got error: ", ecode);
			Terminate ();
			return;
		}

		if (HandleData (m_sock_buff, len))
		{
			if (m_state == READY)
			{
				// Keep the handshake deadline armed until the selected path
				// either starts an owned stream/UDP/resolve operation or
				// completes the local-upstream handshake and reply. Those
				// paths cancel explicitly once their own lifecycle owns the
				// operation; the local upstream path has no other deadline.
				const auto listener = GetServer ();
				if (!listener) return Terminate ();
				if (m_cmd != CMD_UDP && !m_FilterIRC && listener->HasResolvedAddresses ())
				{
					std::string resolved;
					if (m_addrtype == ADDR_IPV4)
					{
						if ((m_address.ip & 0xFF000000) == 0xFF000000) // 255.x.x.x
							resolved = listener->GetResolvedAddress (boost::asio::ip::address_v4 (m_address.ip));
					}
					else if (m_addrtype == ADDR_DNS)
					{
						if (m_address.dns.GetString ().substr (0, 4) == "255.")
						{
							// the name only starts like an address: make_address throws on
							// anything else, to_v4 throws on v6, and nothing catches here
							boost::system::error_code addrEcode;
							auto addr = boost::asio::ip::make_address (m_address.dns.GetString (), addrEcode);
							if (!addrEcode && addr.is_v4 ()) resolved = listener->GetResolvedAddress (addr.to_v4 ());
						}
					}
					if (!resolved.empty ())
					{
						LogPrint (eLogDebug, "SOCKS: Applied a cached address mapping");
						if (!m_address.dns.SetString (resolved))
						{
							LogPrint (eLogError, "SOCKS: resolved destination is too large");
							SocksRequestFailed (SOCKS5_ADDR_UNSUP);
							return;
						}
						m_addrtype = ADDR_DNS;
					}
				}
				if (m_addrtype != ADDR_DNS)
				{
					LogPrint (eLogInfo, "SOCKS: Unexpected address type ", (int)m_addrtype);
					SocksRequestFailed (SOCKS5_ADDR_UNSUP);
					return;
				}

				std::string_view addr = m_address.dns.GetString ();
				if (m_cmd == CMD_UDP)
				{
					LogPrint (eLogInfo, "SOCKS: New UDP associate connection");
					CancelHandshakeTimer ();
					StartUDPAssociation ();
					return;
				}
				if (m_cmd == CMD_RESOLVE)
				{
					// resolve to 255.x.x.x address
					CancelHandshakeTimer ();
					LogPrint (eLogDebug, "SOCKS: Local name resolution requested");
					auto owner = GetOwner ();
					if (!owner)
					{
						Terminate ();
						return;
					}
					// A raw `this` would dangle if the handler is destroyed
					// before the posted task runs, and a string_view into
					// m_address would dangle with it: capture both explicitly.
					boost::asio::post (owner->GetService (),
						[self = shared_from_this (), host = std::string (addr)] (void)
						{
							std::lock_guard lock (self->m_HandshakeMutex);
							auto server = self->GetServer ();
							if (!server || !self->m_sock) return;
							address ad;
							ad.ip = server->ResolveAddress (host).to_uint ();
							boost::asio::async_write (*self->m_sock,
								self->GenerateSOCKS5Response (SOCKS5_OK, ADDR_IPV4, ad, SOCKS5_RESOLVE_REPLY_PORT),
								std::bind (&SOCKSHandler::SentSocksDone, self, std::placeholders::_1));
						});
					return;
				}

				LogPrint (eLogInfo, "SOCKS: Request received");
				// Case-insensitive suffix check; an address shorter than the
				// suffix must not underflow into npos and be treated as I2P.
				if (i2p::client::IsI2PHost (addr))
				{
					CancelHandshakeTimer ();
					// yes it does
					switch (m_cmd)
					{
					case CMD_CONNECT:
					{
						//make an i2p session
						auto owner = GetOwner ();
						if (!owner)
						{
							Terminate ();
							return;
						}
						owner->UpdateLastActivityTime ();
						owner->CreateStream (std::bind (&SOCKSHandler::HandleStreamRequestComplete, shared_from_this (),
												 std::placeholders::_1),
							addr, m_port);
					}
					break;
					default:;
					}
				}
				else if (!m_FilterIRC && m_ExitMode != SocksExitMode::Disabled)
					// forward it to upstream proxy
					ForwardSOCKS ();
				else
					// no upstream proxy
					SocksRequestFailed (SOCKS5_ADDR_UNSUP);
			}
			else
				AsyncSockRead ();
		}
	}

	void SOCKSHandler::SentSocksFailed (const boost::system::error_code & ecode)
	{
		if (ecode) LogPrint (eLogError, "SOCKS: Closing socket after sending failure because: ", ecode.message ());
		Terminate ();
	}

	// The success reply has been written. For CONNECT the client socket
	// and stream move into an I2PTunnelConnection, then any remaining
	// request bytes are forwarded through it. For UDP ASSOCIATE the
	// client socket stays as the tunnel's control channel.
	void SOCKSHandler::SentSocksDone (const boost::system::error_code & ecode)
	{
		std::lock_guard lock (m_HandshakeMutex);
		if (!m_sock) return;
		if (m_ExitStarted && std::chrono::steady_clock::now () >= m_HandshakeTimer.expiry ()) return Terminate ();
		CancelHandshakeTimer ();
		if (!ecode)
		{
			if (m_cmd == CMD_CONNECT)
			{
				auto owner = GetOwner ();
				if (owner && m_sock && m_sock->is_open () && m_stream)
				{
					if (Kill ()) return;
					auto connection
						= std::make_shared<i2p::client::I2PTunnelConnection> (owner, m_sock, m_stream, m_FilterIRC);
					if (!owner->ReplaceHandler (shared_from_this (), connection))
					{
						connection->Terminate ();
						Done (shared_from_this ());
						return;
					}
					connection->I2PConnect (m_remaining_data, m_remaining_data_len);
					Done (shared_from_this ());
				}
				else
					Terminate ();
			}
			else if (m_cmd == CMD_UDP)
			{
				if (!m_UDPActive || !m_UDPSocket)
				{
					Terminate ();
					return;
				}
				LogPrint (eLogInfo, "SOCKS: Start UDP relay association");
				RecvFromUDP ();
				AsyncSockRead (); // associate socket
			}
		}
		else
		{
			LogPrint (eLogError, "SOCKS: Closing socket after completion reply because: ", ecode.message ());
			Terminate ();
		}
	}

	void SOCKSHandler::SentSocksResponse (const boost::system::error_code & ecode)
	{
		std::lock_guard lock (m_HandshakeMutex);
		if (!m_sock) return;
		if (ecode)
		{
			LogPrint (eLogError, "SOCKS: Closing socket after sending reply because: ", ecode.message ());
			Terminate ();
			return;
		}
		if (!m_DeferredAuthInput.empty ())
		{
			// The reply write is complete, so the parser may now consume the
			// pipelined bytes and reuse m_response for its own reply.
			const auto size = m_DeferredAuthInput.size ();
			if (size > sizeof (m_sock_buff))
			{
				LogPrint (eLogError, "SOCKS: Pipelined input after authentication is too large");
				Terminate ();
				return;
			}
			std::copy (m_DeferredAuthInput.begin (), m_DeferredAuthInput.end (), m_sock_buff);
			OPENSSL_cleanse (m_DeferredAuthInput.data (), size);
			m_DeferredAuthInput.clear ();
			HandleSockRecv (boost::system::error_code (), size);
			return;
		}
		AsyncSockRead ();
	}

	void SOCKSHandler::HandleStreamRequestComplete (std::shared_ptr<i2p::stream::Stream> stream)
	{
		std::lock_guard lock (m_HandshakeMutex);
		if (stream)
		{
			if (m_sock && m_sock->is_open ())
			{
				m_stream = stream;
				if (m_ExitStarted) return AdvanceExit (SocksExitHandshake::Step::Write);
				SocksRequestSuccess ();
			}
			else
				stream->AsyncClose ();
		}
		else
		{
			LogPrint (eLogError, "SOCKS: Error when creating the stream, check the previous warnings for more info");
			SocksRequestFailed (SOCKS5_HOST_UNREACH);
		}
	}

	void SOCKSHandler::AdvanceExit (SocksExitHandshake::Step step)
	{
		// Called with m_HandshakeMutex held. A late read owns
		// its own storage even after this handler is retired.
		using Step = SocksExitHandshake::Step;
		if (!m_sock || !m_stream) return;
		if (std::chrono::steady_clock::now () >= m_HandshakeTimer.expiry ()) return Terminate ();
		if (step == Step::Failed) return SocksRequestFailed (SOCKS5_NET_UNREACH);
		if (step == Step::Ready) return SocksRequestSuccess ();
		if (step == Step::Write)
		{
			const auto bytes = m_Exit.PendingWrite ();
			m_stream->Send (reinterpret_cast<const uint8_t *> (bytes.data ()), bytes.size ());
		}
		auto buffer = std::make_shared<std::array<char, 4096>> ();
		m_stream->AsyncReceive (
			boost::asio::buffer (*buffer),
			[weak = weak_from_this (), buffer] (const boost::system::error_code & ec, size_t count)
			{
				auto self = weak.lock ();
				if (!self) return;
				std::lock_guard lock (self->m_HandshakeMutex);
				if (!self->m_sock || !self->m_stream) return;
				if (ec || !count || count > buffer->size ()) return self->AdvanceExit (Step::Failed);
				self->AdvanceExit (self->m_Exit.Feed ({ buffer->data (), count }));
			},
			SOCKS_HANDSHAKE_TIMEOUT);
	}

	void SOCKSHandler::ForwardSOCKS ()
	{
		LogPrint (eLogInfo, "SOCKS: Forwarding to upstream");
		if (m_ExitMode != SocksExitMode::Local)
		{
			auto owner = GetOwner ();
			if (!owner || m_cmd != CMD_CONNECT
				|| m_Exit.Start (m_ExitMode, m_address.dns.GetString (), m_port) != SocksExitHandshake::Step::Write)
				return SocksRequestFailed (SOCKS5_RULE_DENIED);
			if (std::chrono::steady_clock::now () >= m_HandshakeTimer.expiry ()) return Terminate ();
			m_ExitStarted = true;
			owner->UpdateLastActivityTime ();
			owner->CreateStream (
				[weak = weak_from_this ()] (std::shared_ptr<i2p::stream::Stream> stream)
				{
					if (auto self = weak.lock ())
						self->HandleStreamRequestComplete (std::move (stream));
					else if (stream)
						stream->AsyncClose ();
				},
				m_UpstreamProxyAddress, m_UpstreamProxyPort);
			return;
		}
		if (m_UpstreamProxyPort) // TCP
		{
			EnterState (UPSTREAM_RESOLVE);
			m_proxy_resolver.async_resolve (m_UpstreamProxyAddress, std::to_string (m_UpstreamProxyPort),
				std::bind (&SOCKSHandler::HandleUpstreamResolved, shared_from_this (), std::placeholders::_1,
					std::placeholders::_2));
		}
		else if (!m_UpstreamProxyAddress.empty ()) // local
		{
#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
			EnterState (UPSTREAM_CONNECT);
			auto owner = GetOwner ();
			if (!owner)
			{
				Terminate ();
				return;
			}
			m_upstreamLocalSock = std::make_shared<boost::asio::local::stream_protocol::socket> (owner->GetService ());
			auto s = shared_from_this ();
			m_upstreamLocalSock->async_connect (m_UpstreamProxyAddress,
				[s] (const boost::system::error_code & ecode)
				{
					std::lock_guard lock (s->m_HandshakeMutex);
					if (!s->m_sock || !s->m_upstreamLocalSock) return;
					if (ecode)
					{
						LogPrint (eLogWarning, "SOCKS: Could not connect to local upstream proxy: ", ecode.message ());
						s->SocksRequestFailed (SOCKS5_NET_UNREACH);
						return;
					}
					LogPrint (eLogInfo, "SOCKS: Connected to local upstream proxy");
					s->SendUpstreamRequest (s->m_upstreamLocalSock);
				});
#else
			LogPrint (eLogError, "SOCKS: Local sockets for upstream proxy not supported");
			SocksRequestFailed (SOCKS5_ADDR_UNSUP);
#endif
		}
		else
		{
			LogPrint (eLogError, "SOCKS: Incorrect upstream proxy address");
			SocksRequestFailed (SOCKS5_ADDR_UNSUP);
		}
	}

	template <typename Socket> void SOCKSHandler::SocksUpstreamSuccess (std::shared_ptr<Socket> upstreamSock)
	{
		std::unique_lock<std::recursive_mutex> lock (m_HandshakeMutex);
		if (m_UpstreamSuccessPending)
		{
			LogPrint (eLogWarning, "SOCKS: Duplicate upstream success callback ignored");
			return;
		}
		if (!m_sock || !upstreamSock || !m_sock->is_open () || !upstreamSock->is_open ())
		{
			// A late upstream handshake callback may race terminal cleanup,
			// which clears both members and closes the sockets.
			LogPrint (eLogWarning, "SOCKS: Can't link to upstream because a socket is closed");
			Terminate ();
			return;
		}
		// The timer may have expired while this completion was queued.
		// Both writes share the deadline set at client admission.
		if (std::chrono::steady_clock::now () >= m_HandshakeTimer.expiry ()) return Terminate ();
		LogPrint (eLogInfo, "SOCKS: Upstream success");
		boost::asio::const_buffer response (nullptr, 0);
		switch (m_socksv)
		{
		case SOCKS4:
			LogPrint (eLogInfo, "SOCKS: v4 connection success");
			response = GenerateSOCKS4Response (SOCKS4_OK, m_4aip, m_port);
			break;
		case SOCKS5:
			LogPrint (eLogInfo, "SOCKS: v5 connection success");
			//HACK only 16 bits passed in port as SOCKS5 doesn't allow for more
			response = GenerateSOCKS5Response (SOCKS5_OK, ADDR_DNS, m_address, m_port);
			break;
		}
		if (!response.size ())
		{
			Terminate ();
			return;
		}
		// Copy the reply out of m_response so no later parser state can
		// overwrite the buffer while the async write is in flight.
		auto payload
			= std::make_shared<std::vector<std::uint8_t>> (static_cast<const std::uint8_t *> (response.data ()),
				static_cast<const std::uint8_t *> (response.data ()) + response.size ());
		m_UpstreamSuccessPending = true;
		auto self = shared_from_this ();
		try
		{
			boost::asio::async_write (*m_sock, boost::asio::buffer (*payload), boost::asio::transfer_all (),
				[self, upstreamSock, payload] (const boost::system::error_code & ecode, std::size_t transferred)
				{ self->HandleUpstreamSuccessWritten (ecode, transferred, payload->size (), upstreamSock); });
		}
		catch (...)
		{
			m_UpstreamSuccessPending = false;
			Terminate ();
		}
	}

	template <typename Socket>
	void SOCKSHandler::HandleUpstreamSuccessWritten (const boost::system::error_code & ecode, std::size_t transferred,
		std::size_t expected, std::shared_ptr<Socket> upstreamSock)
	{
		std::unique_lock<std::recursive_mutex> lock (m_HandshakeMutex);
		if (!m_UpstreamSuccessPending) return;
		if (std::chrono::steady_clock::now () >= m_HandshakeTimer.expiry ())
		{
			LogPrint (eLogWarning, "SOCKS: Upstream success reply timed out");
			m_UpstreamSuccessPending = false;
			Terminate ();
			return;
		}
		if (ecode || transferred != expected || !m_sock || !upstreamSock || !m_sock->is_open ()
			|| !upstreamSock->is_open ())
		{
			if (ecode)
				LogPrint (eLogWarning, "SOCKS: Failed to send upstream success reply: ", ecode.message ());
			else if (transferred != expected)
				LogPrint (eLogWarning, "SOCKS: Incomplete upstream success reply");
			else
				LogPrint (eLogWarning, "SOCKS: Upstream socket closed before reply handover");
			m_UpstreamSuccessPending = false;
			Terminate ();
			return;
		}
		if (m_remaining_data_len)
		{
			if (!m_remaining_data)
			{
				m_UpstreamSuccessPending = false;
				Terminate ();
				return;
			}
			// Preserve bytes that arrived in the same read as the request.
			// They are written to the upstream before the pipe begins
			// reading, so the payload order matches the client stream.
			auto remaining = std::make_shared<std::vector<std::uint8_t>> (
				m_remaining_data, m_remaining_data + m_remaining_data_len);
			auto self = shared_from_this ();
			try
			{
				boost::asio::async_write (*upstreamSock, boost::asio::buffer (*remaining), boost::asio::transfer_all (),
					[self, upstreamSock, remaining] (const boost::system::error_code & writeError, std::size_t written)
					{ self->HandleUpstreamRemainingWritten (writeError, written, remaining->size (), upstreamSock); });
			}
			catch (...)
			{
				m_UpstreamSuccessPending = false;
				Terminate ();
			}
			return;
		}
		CancelHandshakeTimer ();
		m_UpstreamSuccessPending = false;
		CompleteUpstreamHandover (lock, upstreamSock);
	}

	template <typename Socket>
	void SOCKSHandler::HandleUpstreamRemainingWritten (const boost::system::error_code & ecode, std::size_t transferred,
		std::size_t expected, std::shared_ptr<Socket> upstreamSock)
	{
		std::unique_lock<std::recursive_mutex> lock (m_HandshakeMutex);
		if (!m_UpstreamSuccessPending) return;
		if (std::chrono::steady_clock::now () >= m_HandshakeTimer.expiry ())
		{
			LogPrint (eLogWarning, "SOCKS: Upstream payload forwarding timed out");
			m_UpstreamSuccessPending = false;
			Terminate ();
			return;
		}
		CancelHandshakeTimer ();
		m_UpstreamSuccessPending = false;
		if (ecode || transferred != expected || !m_sock || !upstreamSock || !m_sock->is_open ()
			|| !upstreamSock->is_open ())
		{
			if (ecode)
				LogPrint (eLogWarning, "SOCKS: Failed to forward coalesced upstream payload: ", ecode.message ());
			else if (transferred != expected)
				LogPrint (eLogWarning, "SOCKS: Incomplete coalesced upstream payload");
			else
				LogPrint (eLogWarning, "SOCKS: Socket closed before upstream payload handover");
			Terminate ();
			return;
		}
		CompleteUpstreamHandover (lock, upstreamSock);
	}

	template <typename Socket>
	void SOCKSHandler::CompleteUpstreamHandover (
		std::unique_lock<std::recursive_mutex> & lock, std::shared_ptr<Socket> upstreamSock)
	{
		auto owner = GetOwner ();
		if (!owner)
		{
			Terminate ();
			return;
		}
		auto forwarder = CreateSocketsPipe (owner, m_sock, upstreamSock);
		const void * upstreamRaw = static_cast<const void *> (upstreamSock.get ());
		if (m_upstreamSock && static_cast<const void *> (m_upstreamSock.get ()) == upstreamRaw)
			m_upstreamSock = nullptr;
#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
		if (m_upstreamLocalSock && static_cast<const void *> (m_upstreamLocalSock.get ()) == upstreamRaw)
			m_upstreamLocalSock = nullptr;
#endif
		m_sock = nullptr;
		const bool admitted = owner->AddHandler (forwarder, GetAdmissionGeneration ());
		lock.unlock ();
		if (!admitted)
		{
			// Admission closed before this handover; close the detached
			// sockets and retire this handler.
			forwarder->Terminate ();
			Terminate ();
			return;
		}
		try
		{
			forwarder->Start ();
		}
		catch (...)
		{
			forwarder->Terminate ();
			Terminate ();
			return;
		}
		Terminate ();
	}

	template <typename Socket> void SOCKSHandler::SendUpstreamRequest (std::shared_ptr<Socket> & upstreamSock)
	{
		std::lock_guard lock (m_HandshakeMutex);
		LogPrint (eLogInfo, "SOCKS: Negotiating with upstream proxy");
		EnterState (UPSTREAM_HANDSHAKE);
		if (upstreamSock)
		{
			auto s = shared_from_this ();
			auto upstream = upstreamSock;
			auto onHandshake = [s, upstream] (const boost::system::error_code & ec)
			{
				std::lock_guard lock (s->m_HandshakeMutex);
				if (!ec)
					s->SocksUpstreamSuccess (upstream);
				else
				{
					s->SocksRequestFailed (SOCKS5_NET_UNREACH);
					LogPrint (eLogError, "SOCKS: Upstream proxy failure: ", ec.message ());
				}
			};
			switch (m_addrtype)
			{
			case ADDR_DNS:
				i2p::transport::Socks5Handshake (
					*upstreamSock, std::make_pair (std::string (m_address.dns.GetString ()), m_port), onHandshake);
				break;
			case ADDR_IPV4:
				i2p::transport::Socks5Handshake (*upstreamSock,
					boost::asio::ip::tcp::endpoint (boost::asio::ip::address_v4 (m_address.ip), m_port), onHandshake);
				break;
			case ADDR_IPV6:
			{
				boost::asio::ip::address_v6::bytes_type bytes;
				memcpy (bytes.data (), m_address.ipv6, 16);
				i2p::transport::Socks5Handshake (*upstreamSock,
					boost::asio::ip::tcp::endpoint (boost::asio::ip::address_v6 (bytes), m_port), onHandshake);
				break;
			}
			default: LogPrint (eLogError, "SOCKS: Upstream proxy unknown address type: ", m_addrtype);
			}
		}
		else
			LogPrint (eLogError, "SOCKS: No upstream socket to send handshake to");
	}

	void SOCKSHandler::HandleUpstreamConnected (
		const boost::system::error_code & ecode, const boost::asio::ip::tcp::endpoint &)
	{
		std::lock_guard lock (m_HandshakeMutex);
		if (!m_sock) return;
		if (ecode)
		{
			LogPrint (eLogWarning, "SOCKS: Could not connect to upstream proxy: ", ecode.message ());
			SocksRequestFailed (SOCKS5_NET_UNREACH);
			return;
		}
		LogPrint (eLogInfo, "SOCKS: Connected to upstream proxy");
		SendUpstreamRequest (m_upstreamSock);
	}

	void SOCKSHandler::HandleUpstreamResolved (
		const boost::system::error_code & ecode, boost::asio::ip::tcp::resolver::results_type endpoints)
	{
		std::lock_guard lock (m_HandshakeMutex);
		// Resolver completion can arrive after Terminate() cleared the
		// client socket; never create a replacement upstream socket for a
		// retired handler.
		if (!m_sock) return;
		if (ecode)
		{
			// error resolving
			LogPrint (
				eLogWarning, "SOCKS: Upstream proxy", m_UpstreamProxyAddress, " not resolved: ", ecode.message ());
			SocksRequestFailed (SOCKS5_NET_UNREACH);
			return;
		}
		LogPrint (eLogInfo, "SOCKS: Upstream proxy resolved");
		EnterState (UPSTREAM_CONNECT);
		auto owner = GetOwner ();
		if (!owner)
		{
			Terminate ();
			return;
		}
		auto & service = owner->GetService ();
		m_upstreamSock = std::make_shared<boost::asio::ip::tcp::socket> (service);
		boost::asio::async_connect (*m_upstreamSock, endpoints,
			std::bind (&SOCKSHandler::HandleUpstreamConnected, shared_from_this (), std::placeholders::_1,
				std::placeholders::_2));
	}

	SOCKSServer::SOCKSServer (const std::string & name, const std::string & address, uint16_t port, bool outEnable,
		const std::string & outAddress, uint16_t outPort,
		std::shared_ptr<i2p::client::ClientDestination> localDestination, std::string_view outType,
		ProxyAuthScope authScope)
		: TCPIPAcceptor (
			  address, port, localDestination ? localDestination : i2p::client::context.GetSharedLocalDestination ())
		, m_Name (name)
	{
		if (outEnable && !outAddress.empty ())
			SetUpstreamProxy (outAddress, outPort, outType);
		else if (outEnable)
			throw std::invalid_argument ("Missing SOCKS exit");

		// Abort listener creation if the routing key cannot be drawn.
		std::array<uint8_t, 16> resolveKey { };
		i2p::crypto::FillRandomBytes (resolveKey);
		m_ResolveCache.SetKey (resolveKey);

		// Local SOCKS5 authentication in Global scope. Keys (see
		// libi2pd/Config.cpp):
		//   socksproxy.auth.enabled  - require RFC 1929 credentials
		//   socksproxy.auth.username - accepted username, 1..255 bytes
		//   socksproxy.auth.password - accepted password, 1..255 bytes
		// An enabled listener with an empty or oversized field denies every
		// client (fail closed), and SOCKS4 is rejected while it is enabled.
		// Explicit tunnel sections use Section scope and never inherit
		// these process-wide values.
		if (authScope == ProxyAuthScope::Global)
		{
			bool authEnabled = false;
			i2p::config::GetOption ("socksproxy.auth.enabled", authEnabled);
			std::string authUsername;
			std::string authPassword;
			i2p::config::GetOption ("socksproxy.auth.username", authUsername);
			i2p::config::GetOption ("socksproxy.auth.password", authPassword);
			m_Auth.enabled = authEnabled;
			m_Auth.username = std::move (authUsername);
			m_Auth.password = std::move (authPassword);
			if (m_Auth.enabled)
			{
				if (m_Auth.HasUsableCredentials ())
					LogPrint (eLogInfo, "SOCKS: Local username/password authentication enabled for ", m_Name);
				else
					LogPrint (eLogCritical,
						"SOCKS: socksproxy.auth.enabled is set but socksproxy.auth.username/password are "
						"empty or longer than ",
						SOCKS_AUTH_MAX_FIELD_SIZE, " bytes; every request will be rejected");
			}
		}
	}

	void SOCKSServer::SetIpMappings (const SocksIpMapping & mappings)
	{
		if (IsRunning ()) throw std::invalid_argument ("Cannot change SOCKS IP mappings while running");
		m_IpMappings = mappings;
	}

	void SOCKSServer::SetAuth (std::string username, std::string password)
	{
		m_Auth.enabled = true;
		m_Auth.username = std::move (username);
		m_Auth.password = std::move (password);
		if (!m_Auth.HasUsableCredentials ())
			LogPrint (eLogCritical,
				"SOCKS: Local authentication configured without usable credentials; every request will be rejected");
	}

	std::shared_ptr<i2p::client::I2PServiceHandler> SOCKSServer::CreateHandler (
		std::shared_ptr<boost::asio::ip::tcp::socket> socket)
	{
		return std::make_shared<SOCKSHandler> (
			shared_from_this (), socket, m_UpstreamProxyAddress, m_UpstreamProxyPort, m_ExitMode);
	}

	void SOCKSServer::SetUpstreamProxy (const std::string & addr, uint16_t port, std::string_view type)
	{
		// Preserve legacy relative Unix socket paths at port zero.
		const auto mode = !port && type == "auto" && !i2p::client::IsI2PHost (addr) ? SocksExitMode::Local
																					: SelectSocksExit (addr, type);
		m_UpstreamProxyAddress = addr;
		m_UpstreamProxyPort = port;
		m_ExitMode = mode;
	}

	boost::asio::ip::udp::endpoint SOCKSServer::GetNextLocalUDPEndpoint ()
	{
		const auto localEndpoint = GetLocalEndpoint ();
		std::lock_guard lock (m_UDPPortsMutex);
		const auto port = NextSocksUDPPort (localEndpoint.port (), m_UDPPorts);
		if (port) m_UDPPorts.insert (port);
		return boost::asio::ip::udp::endpoint (localEndpoint.address (), port);
	}

	void SOCKSServer::ReleaseLocalUDPPort (uint16_t port)
	{
		std::lock_guard lock (m_UDPPortsMutex);
		m_UDPPorts.erase (port);
	}

	std::string SOCKSServer::GetResolvedAddress (const boost::asio::ip::address_v4 & addr) const
	{
		return m_ResolveCache.Lookup (addr, i2p::util::GetMillisecondsSinceEpoch ());
	}

	boost::asio::ip::address_v4 SOCKSServer::ResolveAddress (std::string_view resolved)
	{
		return m_ResolveCache.Insert (resolved, i2p::util::GetMillisecondsSinceEpoch ());
	}
}
}
