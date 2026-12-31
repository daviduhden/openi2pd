/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Streaming.
 *
 * Implements Streaming packet parsing and generation, window and
 * congestion control, ACK/NACK handling, resend and pacing timers, gzip
 * and data-message plumbing, stream lifecycle, and destination-level
 * admission of incoming streams with per-key rate limiting.
 *
 */

#include <algorithm>
#include <chrono>
#include <future>
#include <limits>
#include <utility>
#include <cstring>
#include "Crypto.h"
#include "Random.h"
#include "Log.h"
#include "RouterInfo.h"
#include "RouterContext.h"
#include "Tunnel.h"
#include "Timestamp.h"
#include "Destination.h"
#include "LeaseSetRefresh.h"
#include "NetDb.hpp"
#include "Streaming.h"
#include "Modern.h"

namespace i2p
{
namespace stream
{
	namespace
	{
		constexpr uint64_t PacketInterval (int bytesPerSecond)
		{
			if (bytesPerSecond <= 0) return 0;
			return std::max<uint64_t> (1, 1000000ULL * STREAMING_MTU / static_cast<uint64_t> (bytesPerSecond));
		}

		// Cap wall-clock samples before narrowing. A long suspend
		// must not overflow the timeout or its wire representation.
		constexpr int RttSample (uint64_t now, uint64_t sent)
		{
			return now > sent ? static_cast<int> (std::min<uint64_t> (now - sent, INITIAL_RTO)) : 1;
		}

		constexpr int ResendTimeout (double milliseconds)
		{
			return static_cast<int> (std::clamp<double> (milliseconds, MIN_RTO, INITIAL_RTO));
		}

		bool HasPeerRoute (const std::shared_ptr<const i2p::data::LeaseSet> & remote)
		{
			// A MetaLeaseSet or unopened outer record has no route.
			// In LS1 the incompatibility flag describes inbound support.
			return remote && remote->IsValid () && remote->GetIdentity () && !remote->IsExpired ()
				&& (remote->GetStoreType () == i2p::data::NETDB_STORE_TYPE_LEASESET || !remote->IsIncompatibleCrypto ())
				&& !remote->GetNonExpiredLeases ().empty ();
		}

		bool IsRoutableLeaseSet (const i2p::client::LeaseSetDestination & owner,
			const std::shared_ptr<const i2p::data::LeaseSet> & remote)
		{
			return HasPeerRoute (remote) && owner.IsLeaseSetAuthorized (*remote);
		}

		bool EqualsIgnoreCase (std::string_view left, std::string_view right)
		{
			if (left.size () != right.size ()) return false;
			for (size_t i = 0; i < left.size (); ++i)
			{
				char a = left[i], b = right[i];
				if (a >= 'A' && a <= 'Z') a = static_cast<char> (a + ('a' - 'A'));
				if (b >= 'A' && b <= 'Z') b = static_cast<char> (b + ('a' - 'A'));
				if (a != b) return false;
			}
			return true;
		}

		bool EndsWithIgnoreCase (std::string_view value, std::string_view suffix)
		{
			return value.size () >= suffix.size ()
				&& EqualsIgnoreCase (value.substr (value.size () - suffix.size ()), suffix);
		}

		bool StartsWithIgnoreCase (std::string_view value, std::string_view prefix)
		{
			return value.size () >= prefix.size () && EqualsIgnoreCase (value.substr (0, prefix.size ()), prefix);
		}

		std::string ToLowerAscii (std::string_view value)
		{
			std::string lower;
			lower.reserve (value.size ());
			for (char ch : value) lower.push_back (ch >= 'A' && ch <= 'Z' ? static_cast<char> (ch + ('a' - 'A')) : ch);
			return lower;
		}

		bool IsPeerListSeparator (char ch)
		{
			return ch == ',' || ch == ';' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f'
				|| ch == '\v';
		}

		std::optional<i2p::data::IdentHash> DecodePeerBase64Hash (std::string_view encoded)
		{
			if (encoded.size () != 44) return std::nullopt;
			i2p::data::IdentHash hash;
			if (hash.FromBase64 (encoded) != hash.len || hash.ToBase64 () != encoded) return std::nullopt;
			return hash;
		}

		std::optional<i2p::data::IdentHash> DecodePeerDestination (std::string_view encoded)
		{
			// Java Destination base64 bounds and the canonical identity shape.
			constexpr size_t MIN_BASE64 = 516;
			constexpr size_t MAX_BASE64 = 616;
			constexpr size_t MIN_IDENTITY = 387;
			constexpr size_t MAX_IDENTITY = 462;
			if (encoded.size () < MIN_BASE64 || encoded.size () > MAX_BASE64) return std::nullopt;
			i2p::data::IdentityEx identity;
			const size_t length = identity.FromBase64 (encoded);
			if (!length || !identity.IsValid () || length < MIN_IDENTITY || length > MAX_IDENTITY
				|| identity.ToBase64 () != encoded)
				return std::nullopt;
			return identity.GetIdentHash ();
		}

		std::optional<i2p::data::IdentHash> DecodePeerBase32Hash (std::string_view encoded)
		{
			if (encoded.size () != 52) return std::nullopt;
			std::string lower = ToLowerAscii (encoded);
			i2p::data::IdentHash hash;
			if (hash.FromBase32 (lower) != hash.len || hash.ToBase32 () != lower) return std::nullopt;
			return hash;
		}

		bool IsValidPeerHostLookupToken (std::string_view token)
		{
			if (token.empty () || token.size () > 255) return false;
			if (!EndsWithIgnoreCase (token, ".i2p")) return false;
			for (char ch : token)
			{
				const auto byte = static_cast<unsigned char> (ch);
				if (byte <= 0x20 || byte >= 0x7f) return false;
				if (ch == '/' || ch == ':' || ch == '@' || ch == '?' || ch == '#' || ch == '\\' || ch == '['
					|| ch == ']')
					return false;
			}
			return true;
		}

		i2p::util::AtomicSharedPtr<const StreamingGlobalBlacklist> g_StreamingBlacklist;
	} // namespace

	bool DecodeHTTPRejectionResponse (std::string_view input, std::string & decoded, std::string & error)
	{
		decoded.clear ();
		error.clear ();
		if (input.empty () || input.size () > 2 * MAX_HTTP_REJECTION_RESPONSE_SIZE)
		{
			error = "response is empty or too long";
			return false;
		}
		decoded.reserve (input.size ());
		for (size_t i = 0; i < input.size (); ++i)
		{
			const unsigned char ch = static_cast<unsigned char> (input[i]);
			if (ch == '\\')
			{
				if (++i >= input.size ())
				{
					decoded.clear ();
					error = "trailing escape";
					return false;
				}
				const char escape = input[i];
				if (escape == 'r')
					decoded.push_back ('\r');
				else if (escape == 'n')
					decoded.push_back ('\n');
				else
				{
					decoded.clear ();
					error = "unsupported escape";
					return false;
				}
			}
			else
			{
				if (ch < 0x20 || ch == 0x7f)
				{
					decoded.clear ();
					error = "raw control character";
					return false;
				}
				decoded.push_back (static_cast<char> (ch));
			}
			if (decoded.size () > MAX_HTTP_REJECTION_RESPONSE_SIZE)
			{
				decoded.clear ();
				error = "response exceeds size limit";
				return false;
			}
		}
		if (!decoded.starts_with ("HTTP/1.1 ") && !decoded.starts_with ("HTTP/1.0 "))
		{
			decoded.clear ();
			error = "response must start with an HTTP/1.x status line";
			return false;
		}
		if (decoded.find ("\r\n\r\n") == std::string::npos)
		{
			decoded.clear ();
			error = "response is missing the header terminator";
			return false;
		}
		return true;
	}

	std::optional<i2p::data::IdentHash> ParseStreamingPeerToken (
		std::string_view raw, const StreamingPeerResolver & resolveHost)
	{
		if (raw.empty () || raw.size () > MAX_STREAMING_PEER_TOKEN_LENGTH) return std::nullopt;
		std::string_view token = raw;
		if (StartsWithIgnoreCase (token, "http://"))
			token.remove_prefix (7);
		else if (StartsWithIgnoreCase (token, "https://"))
			token.remove_prefix (8);
		if (token.ends_with ('/')) token.remove_suffix (1);
		if (token.empty () || token.size () > MAX_STREAMING_PEER_TOKEN_LENGTH) return std::nullopt;
		if (EndsWithIgnoreCase (token, ".i2p.alt")) token.remove_suffix (4);
		const bool endsI2p = EndsWithIgnoreCase (token, ".i2p");
		if (token.size () == 44 && !endsI2p) return DecodePeerBase64Hash (token);
		if (token.size () == 48 && endsI2p) return DecodePeerBase64Hash (token.substr (0, 44));
		if (token.size () >= 520 && endsI2p) return DecodePeerDestination (token.substr (0, token.size () - 4));
		if (token.size () >= 516 && !endsI2p) return DecodePeerDestination (token);
		if (token.size () == 60 && EndsWithIgnoreCase (token, ".b32.i2p"))
			return DecodePeerBase32Hash (token.substr (0, 52));
		if (token.size () == 52 && !endsI2p) return DecodePeerBase32Hash (token);
		if (endsI2p && resolveHost && IsValidPeerHostLookupToken (token))
		{
			try
			{
				const std::string host = ToLowerAscii (token);
				if (auto resolved = resolveHost (host)) return resolved;
			}
			catch (...)
			{
			}
		}
		return std::nullopt;
	}

	StreamingPeerList ParseStreamingPeerList (std::string_view value, const StreamingPeerResolver & resolveHost)
	{
		StreamingPeerList result;
		if (value.size () > MAX_STREAMING_PEER_LIST_BYTES)
		{
			result.oversized = true;
			return result;
		}
		size_t tokens = 0;
		size_t pos = 0;
		while (pos < value.size ())
		{
			while (pos < value.size () && IsPeerListSeparator (value[pos])) ++pos;
			if (pos >= value.size ()) break;
			const size_t start = pos;
			while (pos < value.size () && !IsPeerListSeparator (value[pos])) ++pos;
			const auto token = value.substr (start, pos - start);
			++tokens;
			if (tokens > MAX_STREAMING_PEER_LIST_ENTRIES)
			{
				result.oversized = true;
				result.peers.clear ();
				return result;
			}
			if (auto hash = ParseStreamingPeerToken (token, resolveHost))
				result.peers.insert (*hash);
			else
				++result.invalidEntries;
		}
		return result;
	}

	std::string CanonicalizeStreamingPeerList (std::string_view value, const StreamingPeerResolver & resolveHost)
	{
		if (value.size () > MAX_STREAMING_PEER_LIST_BYTES) return std::string (value);
		std::string output;
		output.reserve (value.size ());
		size_t tokens = 0;
		size_t pos = 0;
		while (pos < value.size ())
		{
			while (pos < value.size () && IsPeerListSeparator (value[pos])) ++pos;
			if (pos >= value.size ()) break;
			const size_t start = pos;
			while (pos < value.size () && !IsPeerListSeparator (value[pos])) ++pos;
			const auto token = value.substr (start, pos - start);
			if (++tokens > MAX_STREAMING_PEER_LIST_ENTRIES) return std::string (value);
			if (!output.empty ()) output.push_back (' ');
			if (auto hash = ParseStreamingPeerToken (token, resolveHost))
				output.append (hash->ToBase32 ());
			else
				output.append (token);
		}
		return output;
	}

	StreamingAccessPolicy ParseStreamingAccessPolicy (bool accessListEnabled, bool blacklistEnabled,
		std::string_view value, const StreamingPeerResolver & resolveHost)
	{
		StreamingAccessPolicy policy;
		policy.accessListEnabled = accessListEnabled;
		policy.blacklistEnabled = blacklistEnabled;
		// Java parses the list only when one of the flags is enabled.
		if (!accessListEnabled && !blacklistEnabled) return policy;
		auto parsed = ParseStreamingPeerList (value, resolveHost);
		policy.invalidEntries = parsed.invalidEntries;
		policy.oversized = parsed.oversized;
		if (parsed.oversized)
		{
			// An over-limit value must not silently widen access or disable
			// a blacklist; deny every peer.
			policy.denyAll = true;
			return policy;
		}
		if (accessListEnabled)
		{
			if (blacklistEnabled)
				// Java puts every token in the blacklist and leaves the
				// access list empty, which denies every peer.
				policy.blacklist = std::move (parsed.peers);
			else
				policy.accessList = std::move (parsed.peers);
		}
		else
			policy.blacklist = std::move (parsed.peers);
		return policy;
	}

	StreamRejectionReason StreamingAccessPolicy::Check (const i2p::data::IdentHash & peer) const noexcept
	{
		if (denyAll)
		{
			if (accessListEnabled) return StreamRejectionReason::eAccessListDenied;
			if (blacklistEnabled) return StreamRejectionReason::eBlackListDenied;
			return StreamRejectionReason::eNone;
		}
		if (accessListEnabled && !accessList.contains (peer)) return StreamRejectionReason::eAccessListDenied;
		if (blacklistEnabled && blacklist.contains (peer)) return StreamRejectionReason::eBlackListDenied;
		return StreamRejectionReason::eNone;
	}

	StreamingGlobalBlacklistStats ConfigureStreamingGlobalBlacklist (
		std::string_view value, const StreamingPeerResolver & resolveHost)
	{
		StreamingGlobalBlacklistStats stats;
		auto parsed = ParseStreamingPeerList (value, resolveHost);
		auto snapshot = std::make_shared<StreamingGlobalBlacklist> ();
		stats.invalidEntries = parsed.invalidEntries;
		stats.oversized = parsed.oversized;
		if (parsed.oversized)
			snapshot->blockAll = true;
		else
			snapshot->peers = std::move (parsed.peers);
		stats.entries = snapshot->peers.size ();
		SetStreamingGlobalBlacklist (std::move (snapshot));
		return stats;
	}

	void SetStreamingGlobalBlacklist (std::shared_ptr<const StreamingGlobalBlacklist> snapshot)
	{
		g_StreamingBlacklist.Store (std::move (snapshot));
	}

	std::shared_ptr<const StreamingGlobalBlacklist> GetStreamingGlobalBlacklist ()
	{
		return g_StreamingBlacklist.Load ();
	}

	bool IsStreamingGlobalBlacklisted (const i2p::data::IdentHash & peer)
	{
		auto snapshot = GetStreamingGlobalBlacklist ();
		return snapshot && snapshot->Contains (peer);
	}

	void ResetStreamingGlobalBlacklistForTesting ()
	{
		g_StreamingBlacklist.Store (nullptr);
	}

	bool ParseStreamingLimitAction (std::string_view value, StreamingRejectionPolicy & policy)
	{
		policy = StreamingRejectionPolicy { };
		policy.action = StreamAdmission::eReset;
		policy.actionConfigured = true;
		if (value.empty () || value == "reset") return true;
		if (value == "drop")
		{
			policy.action = StreamAdmission::eDrop;
			return true;
		}
		if (value == "http")
		{
			policy.http = true;
			policy.httpConfig.kind = HTTPRejectionConfig::Kind::e429;
			return true;
		}
		if (value == "http503")
		{
			policy.http = true;
			policy.httpConfig.kind = HTTPRejectionConfig::Kind::e503;
			return true;
		}
		std::string decoded, error;
		if (DecodeHTTPRejectionResponse (value, decoded, error))
		{
			policy.http = true;
			policy.httpConfig.kind = HTTPRejectionConfig::Kind::eCustom;
			policy.httpConfig.custom = std::move (decoded);
			return true;
		}
		return false;
	}

	namespace
	{
		// Validate the fixed part of a packet before any option accessor is
		// used. Packet buffers are fixed-size, but a short/malformed packet
		// must not make GetFlags()/GetOptionSize() read stale pool memory.
		bool ValidatePacket (const Packet * packet)
		{
			if (!packet || packet->offset || packet->len < 22 || packet->len > MAX_PACKET_SIZE) return false;
			size_t numNacks = packet->buf[16];
			if (packet->len < 22 + numNacks * 4) return false;
			size_t optionsOffset = 17 + numNacks * 4 + 3; // option size field
			if (packet->len < optionsOffset + 2) return false;
			size_t optionsSize = bufbe16toh (packet->buf + optionsOffset);
			return optionsSize <= packet->len - optionsOffset - 2;
		}

		// Shared state of one blocking Stream::Receive() call. The posted
		// receive handler owns it, so a completion that arrives after the
		// caller's deadline has expired writes into live heap storage
		// instead of a dead stack frame, and Complete() reports that the
		// caller is no longer interested.
		class SyncReceiveState
		{
		public:
			explicit SyncReceiveState (size_t size)
				: m_Buffer (size)
			{
			}

			uint8_t * Data () { return m_Buffer.data (); }
			size_t Size () const { return m_Buffer.size (); }

			// Publishes one completion. Returns true when the waiting caller
			// still owns the result; false when it already abandoned the
			// wait, in which case nothing may be reported to it.
			bool Complete (size_t received)
			{
				std::lock_guard<std::mutex> lock (m_Mutex);
				if (m_Abandoned) return false;
				m_Received = received;
				m_Completed = true;
				m_Changed.notify_all ();
				return true;
			}

			// Bounded wait for the completion. A non-positive timeout returns
			// immediately, matching the previous deadline semantics.
			bool Wait (int timeout)
			{
				std::unique_lock<std::mutex> lock (m_Mutex);
				auto ready = [this] () { return m_Completed; };
				if (timeout > 0) return m_Changed.wait_for (lock, std::chrono::seconds (timeout), ready);
				return m_Completed;
			}

			// Gives up the wait. Returns false when the completion already
			// arrived, so the caller must consume the result under its own
			// ownership.
			bool Abandon ()
			{
				std::lock_guard<std::mutex> lock (m_Mutex);
				if (m_Completed) return false;
				m_Abandoned = true;
				return true;
			}

			size_t Received () const
			{
				std::lock_guard<std::mutex> lock (m_Mutex);
				return m_Completed ? m_Received : 0;
			}

		private:
			std::vector<uint8_t> m_Buffer;
			mutable std::mutex m_Mutex;
			std::condition_variable m_Changed;
			size_t m_Received = 0;
			bool m_Completed = false;
			bool m_Abandoned = false;
		};
	} // namespace

	std::optional<i2p::data::IdentHash> ExtractSynPeerIdentity (const Packet * packet)
	{
		if (!ValidatePacket (packet)) return std::nullopt;
		if (!(packet->GetFlags () & PACKET_FLAG_FROM_INCLUDED))
		{
			// A ratchet-authenticated SYN without a FROM option is identified
			// by the session's destination hash.
			if (packet->from) return packet->from->GetDestinationIdentity ();
			return std::nullopt;
		}
		const uint8_t * optionData = packet->GetOptionData ();
		const size_t optionOffset = optionData - packet->buf;
		const size_t optionSize = packet->GetOptionSize ();
		if (optionOffset > packet->len || optionSize > packet->len - optionOffset || !optionSize) return std::nullopt;
		// DELAY precedes FROM, including on an initial SYN.
		const size_t skip = packet->GetFlags () & PACKET_FLAG_DELAY_REQUESTED ? 2 : 0;
		if (optionSize <= skip) return std::nullopt;
		// The signature is verified later by the normal path; a forged
		// identity only makes its sender choose its own admission outcome.
		i2p::data::IdentityEx identity;
		if (!identity.FromBuffer (optionData + skip, optionSize - skip)) return std::nullopt;
		return identity.GetIdentHash ();
	}

	SendBuffer::SendBuffer (
		const std::vector<std::pair<const uint8_t *, size_t>> & bufs, size_t totalLen, SendHandler && h)
		: m_Buffer (std::make_unique_for_overwrite<uint8_t[]> (totalLen))
		, buf (m_Buffer.get ())
		, len (totalLen)
		, offset (0)
		, handler (std::move (h))
	{
		size_t offset1 = 0;
		for (const auto & [b, l] : bufs)
		{
			if ((l && !b) || l > totalLen - offset1)
				throw std::invalid_argument ("Streaming: invalid send segment");
			if (l) memcpy (buf + offset1, b, l);
			offset1 += l;
		}
		if (offset1 != totalLen) throw std::invalid_argument ("Streaming: incomplete send segments");
	}

	void SendBuffer::Complete (const boost::system::error_code & ec) noexcept
	{
		// Reentrant cancellation and aliases must observe a retired handler.
		auto complete = std::exchange (handler, nullptr);
		if (!complete) return;
		try
		{
			complete (ec, offset);
		}
		catch (...)
		{
			// A client exception cannot strand the rest of the batch or
			// escape a destructor that is releasing outstanding writes.
			LogPrint (eLogError, "Streaming: send completion failed");
		}
	}

	void SendBufferQueue::Add (std::shared_ptr<SendBuffer> && buf)
	{
		if (!buf || buf->m_Submitted.test_and_set ()) return;
		const size_t size = m_Size.load (std::memory_order_relaxed);
		if (m_Destroying || buf->offset > buf->len
			|| buf->GetRemainingSize () > std::numeric_limits<size_t>::max () - size)
			return buf->Cancel ();
		const size_t bytes = buf->GetRemainingSize ();
		if (!bytes) return buf->Complete ({ });
		auto & slot = m_Tail ? m_Tail->m_Next : m_Head;
		slot = std::move (buf);
		m_Tail = slot.get ();
		m_Size.store (size + bytes, std::memory_order_release);
	}

	void SendBufferQueue::Finish (std::shared_ptr<SendBuffer> batch, const boost::system::error_code & ec) noexcept
	{
		// Unlink before each callback so a retained alias cannot keep the
		// remaining payloads alive. Iteration also bounds destructor depth.
		while (batch)
		{
			auto current = std::move (batch);
			batch = std::move (current->m_Next);
			current->Complete (ec);
		}
	}

	size_t SendBufferQueue::Get (uint8_t * buf, size_t len)
	{
		if (!buf || !len || !m_Head) return 0;
		auto * pending = &m_Head;
		size_t offset = 0;
		while (*pending && offset < len)
		{
			auto & next = **pending;
			const size_t bytes = std::min (next.GetRemainingSize (), len - offset);
			memcpy (buf + offset, next.GetRemaningBuffer (), bytes);
			next.offset += bytes;
			offset += bytes;
			if (!next.GetRemainingSize ()) pending = &next.m_Next;
		}
		// Handlers can inspect or reenter the queue. Publish the entire
		// change first, including any partially consumed trailing buffer.
		m_Size.fetch_sub (offset, std::memory_order_release);
		if (pending != &m_Head)
		{
			auto completed = std::move (m_Head);
			m_Head = std::move (*pending);
			if (!m_Head) m_Tail = nullptr;
			Finish (std::move (completed), { });
		}
		return offset;
	}

	void SendBufferQueue::CleanUp () noexcept
	{
		m_Tail = nullptr;
		m_Size.store (0, std::memory_order_release);
		Finish (std::move (m_Head), boost::asio::error::make_error_code (boost::asio::error::operation_aborted));
	}

	Stream::Stream (boost::asio::io_context & service, std::shared_ptr<StreamingDestination> local,
		std::shared_ptr<const i2p::data::LeaseSet> remote, int port)
		: m_Service (service)
		, m_SendStreamID (0)
		, m_SequenceNumber (0)
		, m_DropWindowDelaySequenceNumber (INITIAL_WINDOW_SIZE)
		, m_TunnelsChangeSequenceNumber (0)
		, m_LastReceivedSequenceNumber (-1)
		, m_PreviousReceivedSequenceNumber (-1)
		, m_LastConfirmedReceivedSequenceNumber (0)
		, // for limit inbound speed
		m_Status (eStreamStatusNew)
		, m_IsIncoming (false)
		, m_IsAckSendScheduled (false)
		, m_IsNAcked (false)
		, m_IsFirstACK (false)
		, m_IsResendNeeded (false)
		, m_IsFirstRttSample (false)
		, m_IsSendTime (true)
		, m_IsWinDropped (true)
		, m_IsChoking2 (false)
		, m_IsChoking3 (false)
		, m_IsClientChoked (false)
		, m_IsClientChoked2 (false)
		, m_IsTimeOutResend (false)
		, m_IsImmediateAckRequested (false)
		, m_IsRemoteLeaseChangeInProgress (false)
		, m_IsBufferEmpty (false)
		, m_IsJavaClient (false)
		, m_DontSign (local->GetOwner ()->IsStreamingDontSign ())
		, m_LocalDestinationOwner (local) // copy: later initializers still use local
		, m_LocalDestination (*m_LocalDestinationOwner)
		, m_RemoteLeaseSet (remote)
		, m_RequireBlinded (i2p::client::NeedsBlindedRefresh (remote.get (), remote->GetIdentHash ()))
		, m_SizeToReceive (0)
		, m_ReceiveTimer (m_Service)
		, m_SendTimer (m_Service)
		, m_ResendTimer (m_Service)
		, m_AckSendTimer (m_Service)
		, m_NumSentBytes (0)
		, m_NumReceivedBytes (0)
		, m_Port (static_cast<uint16_t> (port))
		, m_LocalPort (local->GetLocalPort ())
		, m_RTT (INITIAL_RTT)
		, m_MinRTT (INITIAL_RTT)
		, m_SlowRTT (INITIAL_RTT)
		, m_FastRTT (INITIAL_RTT)
		, m_WindowSize (
			static_cast<float> (std::min (INITIAL_WINDOW_SIZE, local->GetOwner ()->GetStreamingMaxWindowSize ())))
		, m_MaxWindowSize (static_cast<float> (local->GetOwner ()->GetStreamingMaxWindowSize ()))
		, m_LastWindowDropSize (0)
		, m_WindowDropTargetSize (0)
		, m_WindowIncCounter (0)
		, m_RTO (INITIAL_RTO)
		, m_AckDelay (local->GetOwner ()->GetStreamingAckDelay ())
		, m_PrevRTTSample (INITIAL_RTT)
		, m_Jitter (0)
		, m_MinPacingTime (PacketInterval (local->GetOwner ()->GetStreamingOutboundSpeed ()))
		, m_PacingTime (INITIAL_PACING_TIME)
		, m_PacingTimeRem (0)
		, m_LastSendTime (0)
		, m_LastACKRecieveTime (0)
		, m_ACKRecieveInterval (local->GetOwner ()->GetStreamingAckDelay ())
		, m_RemoteLeaseChangeTime (0)
		, m_LastWindowIncTime (0)
		, m_LastACKRequestTime (0)
		, m_LastACKSendTime (0)
		, m_PacketACKInterval (PacketInterval (local->GetOwner ()->GetStreamingInboundSpeed ()))
		, m_PacketACKIntervalRem (0)
		, // for limit inbound speed
		m_MaxNumResendAttempts (local->GetOwner ()->GetStreamingMaxResends ())
		, m_NumResendAttempts (0)
		, m_NumPacketsToSend (0)
		, m_JitterAccum (0)
		, m_JitterDiv (1)
		, m_MTU (std::min (STREAMING_MTU, local->GetOwner ()->GetStreamingMessageSize ()))
	{
		i2p::crypto::FillRandomBytes (
			std::span { reinterpret_cast<uint8_t *> (&m_RecvStreamID), sizeof (m_RecvStreamID) });
		m_RemoteIdentity.Store (remote->GetIdentity ());
	}

	Stream::Stream (boost::asio::io_context & service, std::shared_ptr<StreamingDestination> local)
		: m_Service (service)
		, m_SendStreamID (0)
		, m_SequenceNumber (0)
		, m_DropWindowDelaySequenceNumber (INITIAL_WINDOW_SIZE)
		, m_TunnelsChangeSequenceNumber (0)
		, m_LastReceivedSequenceNumber (-1)
		, m_PreviousReceivedSequenceNumber (-1)
		, m_LastConfirmedReceivedSequenceNumber (0)
		, // for limit inbound speed
		m_Status (eStreamStatusNew)
		, m_IsIncoming (true)
		, m_IsAckSendScheduled (false)
		, m_IsNAcked (false)
		, m_IsFirstACK (false)
		, m_IsResendNeeded (false)
		, m_IsFirstRttSample (false)
		, m_IsSendTime (true)
		, m_IsWinDropped (true)
		, m_IsChoking2 (false)
		, m_IsChoking3 (false)
		, m_IsClientChoked (false)
		, m_IsClientChoked2 (false)
		, m_IsTimeOutResend (false)
		, m_IsImmediateAckRequested (false)
		, m_IsRemoteLeaseChangeInProgress (false)
		, m_IsBufferEmpty (false)
		, m_IsJavaClient (false)
		, m_DontSign (local->GetOwner ()->IsStreamingDontSign ())
		, m_LocalDestinationOwner (local) // copy: later initializers still use local
		, m_LocalDestination (*m_LocalDestinationOwner)
		, m_SizeToReceive (0)
		, m_ReceiveTimer (m_Service)
		, m_SendTimer (m_Service)
		, m_ResendTimer (m_Service)
		, m_AckSendTimer (m_Service)
		, m_NumSentBytes (0)
		, m_NumReceivedBytes (0)
		, m_Port (0)
		, m_LocalPort (0)
		, m_RTT (INITIAL_RTT)
		, m_MinRTT (INITIAL_RTT)
		, m_SlowRTT (INITIAL_RTT)
		, m_FastRTT (INITIAL_RTT)
		, m_WindowSize (
			static_cast<float> (std::min (INITIAL_WINDOW_SIZE, local->GetOwner ()->GetStreamingMaxWindowSize ())))
		, m_MaxWindowSize (static_cast<float> (local->GetOwner ()->GetStreamingMaxWindowSize ()))
		, m_LastWindowDropSize (0)
		, m_WindowDropTargetSize (0)
		, m_WindowIncCounter (0)
		, m_RTO (INITIAL_RTO)
		, m_AckDelay (local->GetOwner ()->GetStreamingAckDelay ())
		, m_PrevRTTSample (INITIAL_RTT)
		, m_Jitter (0)
		, m_MinPacingTime (PacketInterval (local->GetOwner ()->GetStreamingOutboundSpeed ()))
		, m_PacingTime (INITIAL_PACING_TIME)
		, m_PacingTimeRem (0)
		, m_LastSendTime (0)
		, m_LastACKRecieveTime (0)
		, m_ACKRecieveInterval (local->GetOwner ()->GetStreamingAckDelay ())
		, m_RemoteLeaseChangeTime (0)
		, m_LastWindowIncTime (0)
		, m_LastACKRequestTime (0)
		, m_LastACKSendTime (0)
		, m_PacketACKInterval (PacketInterval (local->GetOwner ()->GetStreamingInboundSpeed ()))
		, m_PacketACKIntervalRem (0)
		, // for limit inbound speed
		m_MaxNumResendAttempts (local->GetOwner ()->GetStreamingMaxResends ())
		, m_NumResendAttempts (0)
		, m_NumPacketsToSend (0)
		, m_JitterAccum (0)
		, m_JitterDiv (1)
		, m_MTU (std::min (STREAMING_MTU, local->GetOwner ()->GetStreamingMessageSize ()))
	{
		i2p::crypto::FillRandomBytes (
			std::span { reinterpret_cast<uint8_t *> (&m_RecvStreamID), sizeof (m_RecvStreamID) });
	}

	Stream::~Stream ()
	{
		CleanUp ();
		LogPrint (eLogDebug, "Streaming: Stream deleted");
	}

	void Stream::Terminate (bool deleteFromDestination)
	{
		// Once Terminated replaces Reset, a SAM poll must still see
		// the refusal. A graceful close can have unread final data.
		if (m_Status.load () == eStreamStatusReset || m_IsResetReceived)
			m_Established.store (false, std::memory_order_release);
		const auto previous = m_Status.exchange (eStreamStatusTerminated);
		if (previous == eStreamStatusTerminated) return;
		m_ReceiveWasReset = previous == eStreamStatusReset || m_IsResetReceived;
		m_IsRequestingLeaseSet = false;
		// Deleting the registration may allocate a recently-closed entry.
		// Drain all sends even on failure, while the stream is still alive.
		auto self = shared_from_this ();
		auto drain = i2p::modern::ScopeExit ([this] () noexcept { m_SendBuffer.CleanUp (); });
		CancelAck ();
		m_ReceiveTimer.cancel ();
		++m_ResendGeneration;
		m_ResendTimer.cancel ();
		m_SendTimer.cancel ();
		// A send handler can retain its stream. Break that cycle while
		// preserving unread payload for the final receive completions.
		if (deleteFromDestination) m_LocalDestination.DeleteStream (self);
	}

	void Stream::CleanUp ()
	{
		SetRoutingSession (nullptr);

		m_SendBuffer.CleanUp ();

		for (auto it : m_ReceiveQueue) delete it;
		m_ReceiveQueue.clear ();

		m_NACKedPackets.clear ();

		for (auto it : m_SentPackets) delete it;
		m_SentPackets.clear ();

		for (auto it : m_SavedPackets) delete it;
		m_SavedPackets.clear ();
	}

	static constexpr bool AckRequiresVerification (uint16_t flags)
	{
		return flags & (PACKET_FLAG_SYNCHRONIZE | PACKET_FLAG_CLOSE | PACKET_FLAG_FROM_INCLUDED
			| PACKET_FLAG_SIGNATURE_INCLUDED | PACKET_FLAG_OFFLINE_SIGNATURE);
	}

	bool Stream::ApplyPacketAck (Packet * packet, bool delivering)
	{
		// A packet sent before the peer learned our stream ID cannot
		// acknowledge our data. This includes pre-SYN follow-on data.
		if (m_SendStreamID && m_RecvStreamID && packet->GetSendStreamID () == m_RecvStreamID && !packet->IsNoAck ())
		{
			ProcessAck (packet);
			// A final ACK may carry the last bytes from the peer.
			// Finish the local close after publishing those bytes.
			if (!delivering && m_Status.load () == eStreamStatusClosing) Close ();
		}
		if (m_Status.load () != eStreamStatusTerminated) return true;
		// The last data ACK may have triggered our own FIN.
		if (packet->GetFlags () & PACKET_FLAG_CLOSE)
			m_LocalDestination.HandleFinal (*packet, GetRemotePort (), GetLocalPort ());
		return false;
	}

	void Stream::HandleNextPacket (Packet * packet)
	{
		std::unique_ptr<Packet> pending (packet);
		// RejectWithReset authenticates its initial SYN in Reset state
		// so it can issue a single signed refusal without a SYN ACK.
		if (m_Status.load () == eStreamStatusTerminated || m_IsResetReceived)
		{
			m_LocalDestination.DeletePacket (pending.release ());
			return;
		}
		if (!ValidatePacket (packet))
		{
			LogPrint (eLogWarning, "Streaming: Malformed packet of ", packet ? packet->len : 0, " bytes, dropped");
			m_LocalDestination.DeletePacket (pending.release ());
			return;
		}
		// The streaming specification requires sequence zero on SYN. Drop
		// a nonzero SYN before it can advance sequence or option state.
		if (packet->IsSYN () && packet->GetSeqn ())
		{
			m_LocalDestination.LogSynRejection ("nonzero SYN sequence", packet->GetReceiveStreamID ());
			m_LocalDestination.DeletePacket (pending.release ());
			return;
		}
		// Inbound data must fit the ceiling we actually advertised.
		// Do not consume its ACK or publish its options on failure.
		if (m_AnnouncedMTU && static_cast<size_t> (packet->buf + packet->len - packet->GetPayload ()) > m_AnnouncedMTU)
		{
			m_LocalDestination.DeletePacket (pending.release ());
			return;
		}
		// A RESET is a control packet, including when its sequence is
		// zero. Verify it before touching the ACK or receive queues.
		const auto flags = packet->GetFlags ();
		if (flags & PACKET_FLAG_RESET)
		{
			if (packet->GetSendStreamID () == m_RecvStreamID && ProcessOptions (flags, packet))
			{
				m_IsResetReceived = true;
				m_Status.store (eStreamStatusReset);
				Close ();
			}
			m_LocalDestination.DeletePacket (pending.release ());
			return;
		}
		if ((m_SendStreamID && packet->GetReceiveStreamID () != m_SendStreamID)
			|| (packet->IsSYN () && !packet->GetReceiveStreamID ()))
		{
			m_LocalDestination.DeletePacket (pending.release ());
			return;
		}
		if (!m_SendStreamID && !m_IsIncoming && !packet->IsSYN () && !packet->GetSeqn ())
		{
			// A plain ACK before the SYN reply cannot consume sequence zero.
			m_LocalDestination.DeletePacket (pending.release ());
			return;
		}
		// The initial SYN's eight NACK words bind the intended
		// destination, including when a ratchet delivered the packet.
		if (!m_SendStreamID && m_IsIncoming && packet->IsSYN () && packet->GetNACKCount () == 8
			&& memcmp (packet->GetNACKs (), m_LocalDestination.GetOwner ()->GetIdentHash (), 32))
		{
			LogPrint (eLogWarning, "Streaming: SYN destination mismatch");
			m_LocalDestination.DeletePacket (pending.release ());
			return;
		}
		m_NumReceivedBytes.fetch_add (packet->GetLength (), std::memory_order_relaxed);

		// A plain out-of-order ACK can advance independently. In-order
		// data and all authenticated ACKs wait for option validation.
		const int64_t receivedSeqn = packet->GetSeqn ();
		if (!receivedSeqn && m_LastReceivedSequenceNumber >= 0)
		{
			// A malformed ACK option or an invalid SYNACK
			// retransmission must neither retire a send nor elicit a reply.
			if ((flags && !ProcessOptions (flags, packet)) || !ApplyPacketAck (packet))
			{
				m_LocalDestination.DeletePacket (pending.release ());
				return;
			}
			if (flags)
			{
				if (packet->IsSYN ()) SendQuickAck ();
			}
			else
			{
				// plain ack
				LogPrint (eLogDebug, "Streaming: Plain ACK received");
				if (m_IsImmediateAckRequested)
				{
					const auto sample = RttSample (i2p::util::GetMillisecondsSinceEpoch (), m_LastSendTime);
					if (m_IsFirstRttSample)
					{
						m_RTT = sample;
						m_IsFirstRttSample = false;
					}
					else
						m_RTT = (m_RTT + sample) / 2;
					m_IsImmediateAckRequested = false;
				}
			}
			m_LocalDestination.DeletePacket (pending.release ());
			return;
		}

		const bool deferredAck = AckRequiresVerification (flags);
		const bool inOrder = receivedSeqn == m_LastReceivedSequenceNumber + 1;
		if (!deferredAck && !inOrder && !ApplyPacketAck (packet)) return;
		LogPrint (eLogDebug, "Streaming: Received seqn=", receivedSeqn, " on sSID=", m_SendStreamID);
		// Receive-side reordering and backpressure. Three independent limits
		// apply below. Bound the delivery queue, the distance from the
		// contiguous prefix and the number of missing sequence numbers
		// representable by one NACK count. Leave excess packets unacknowledged
		// for retransmission.
		if (m_ReceiveQueue.size () > m_MaxWindowSize * 3)
		{
			ComponentEvent (
				DiagnosticComponent::Streaming, eLogDebug, "Streaming: ReceiveQueue is full, delete packet");
			m_LocalDestination.DeletePacket (pending.release ());
			m_IsChoking3 = true;
			if (!m_IsAckSendScheduled)
			{
				SendQuickAck ();
				ScheduleDelayedAck ();
			}
			return;
		}

		if (inOrder)
		{
			const bool isSYN = packet->IsSYN ();
			// Retire the pre-SYN deadline before processing any
			// delay request carried by the handshake itself.
			if (isSYN) CancelAck ();
			ProcessPacket (pending.release (), true);
			if (m_Status.load () == eStreamStatusTerminated) return;

			if (isSYN)
			{
				// A hole can keep a foreign packet in the set
				// long enough for an ACK to name it. Check the
				// whole batch against the verified peer now.
				int64_t retained = 0;
				for (auto it = m_SavedPackets.begin (); it != m_SavedPackets.end ();)
				{
					auto * saved = *it;
					// Discarding a foreign packet can expose a
					// gap too large to represent in a later ACK.
					const auto missing = saved->GetSeqn () - retained - 1;
					if (saved->GetReceiveStreamID () == m_SendStreamID && missing >= 0 && missing < 256)
					{
						++retained;
						++it;
					}
					else
					{
						it = m_SavedPackets.erase (it);
						m_LocalDestination.DeletePacket (saved);
					}
				}
			}
			ProcessSavedPackets ();
			if (m_Status.load () == eStreamStatusTerminated) return;

			// schedule ack for last message
			if (m_Status.load () == eStreamStatusOpen)
				ScheduleDelayedAck ();
			else if (isSYN)
				// we have to send SYN back to incoming connection
				SendBuffer (); // also sets m_IsOpen
		}
		else
		{
			if (receivedSeqn <= m_LastReceivedSequenceNumber)
			{
				if (deferredAck && (!ProcessOptions (flags, packet, true) || !ApplyPacketAck (packet))) return;
				// we have received duplicate
				LogPrint (eLogInfo, "Streaming: Duplicate message ", receivedSeqn, " on sSID=", m_SendStreamID);
				if (receivedSeqn <= m_PreviousReceivedSequenceNumber || receivedSeqn == m_LastReceivedSequenceNumber)
				{
					const auto pool = m_LocalDestination.GetOwner ()->GetTunnelPool ();
					m_CurrentOutboundTunnel = pool ? pool->GetNextOutboundTunnel (m_CurrentOutboundTunnel) : nullptr;
					CancelRemoteLeaseChange ();
					UpdateCurrentRemoteLease ();
				}
				m_PreviousReceivedSequenceNumber = receivedSeqn;
				m_LocalDestination.DeletePacket (pending.release ()); // packet dropped
				if (!m_IsAckSendScheduled)
				{
					SendQuickAck (); // resend ack for previous message again
					ScheduleDelayedAck ();
				}
			}
			else
			{
				LogPrint (eLogInfo, "Streaming: Missing messages on sSID=", m_SendStreamID, ": from ",
					m_LastReceivedSequenceNumber + 1, " to ", receivedSeqn - 1);
				if (static_cast<double> (receivedSeqn - m_LastReceivedSequenceNumber) >= m_MaxWindowSize * 3)
				{
					m_LocalDestination.DeletePacket (pending.release ());
					m_IsChoking2 = true;
				}
				else if (m_SavedPackets.contains (packet))
				{
					m_LocalDestination.DeletePacket (pending.release ());
				}
				else
				{
					// The set is unique and ordered. Filling an earlier gap
					// decreases this count, even when the new sequence is
					// below the highest saved one.
					const auto highest = m_SavedPackets.empty () ? receivedSeqn
						: std::max<int64_t> (receivedSeqn, (*m_SavedPackets.rbegin ())->GetSeqn ());
					// A pre-SYN batch can be ACKed only after
					// sequence zero has arrived.
					const auto missing = highest - std::max<int64_t> (0, m_LastReceivedSequenceNumber)
						- static_cast<int64_t> (m_SavedPackets.size ()) - 1;
					if (missing < 0 || missing >= 256)
					{
						m_LocalDestination.DeletePacket (pending.release ());
						m_IsChoking2 = true;
					}
					else
						SavePacket (pending.release ());
				}
				if (m_LastReceivedSequenceNumber >= 0)
				{
					if (!m_IsAckSendScheduled)
					{
						// send NACKs for missing messages
						SendQuickAck ();
						ScheduleDelayedAck ();
					}
				}
				else if (!m_IsAckSendScheduled && !m_SavedPackets.empty ())
					// Later arrivals cannot extend the first deadline.
					ScheduleAck (SYN_TIMEOUT);
			}
		}
	}

	void Stream::ProcessSavedPackets ()
	{
		while (!m_SavedPackets.empty ())
		{
			auto it = m_SavedPackets.begin ();
			if ((*it)->GetSeqn () != m_LastReceivedSequenceNumber + 1) break;
			auto * packet = *it;
			// Consumption may publish into the receive queue and then throw.
			// Revoke the old ownership before crossing that boundary.
			m_SavedPackets.erase (it);
			// A packet saved before the SYN reply could not yet be
			// checked against the peer's authenticated stream ID.
			if (m_SendStreamID && packet->GetReceiveStreamID () != m_SendStreamID)
			{
				m_LocalDestination.DeletePacket (packet);
				continue;
			}
			ProcessPacket (packet);
			if (m_Status.load () == eStreamStatusTerminated) return;
		}
	}

	void Stream::SavePacket (Packet * packet)
	{
		std::unique_ptr<Packet> pending (packet);
		// Reordered packets may outlive the ratchet session that delivered them.
		packet->from = nullptr;
		if (m_PacketCheckpointForTesting) m_PacketCheckpointForTesting (PacketCheckpoint::SaveNode);
		if (m_SavedPackets.insert (packet).second)
			pending.release ();
		else
			m_LocalDestination.DeletePacket (pending.release ());
	}

	void Stream::ProcessPacket (Packet * packet, bool acknowledgePlain)
	{
		std::unique_ptr<Packet> pending (packet);
		uint32_t receivedSeqn = packet->GetSeqn ();
		uint16_t flags = packet->GetFlags ();
		LogPrint (eLogDebug, "Streaming: Process seqn=", receivedSeqn, ", flags=", flags);

		// Defense in depth for queued or directly injected packets: a SYN
		// with a nonzero sequence never reaches option or payload state.
		if ((flags & PACKET_FLAG_SYNCHRONIZE) && receivedSeqn)
		{
			m_LocalDestination.LogSynRejection ("nonzero SYN sequence", packet->GetReceiveStreamID ());
			m_LocalDestination.DeletePacket (pending.release ());
			return;
		}

		if (!ProcessOptions (flags, packet))
		{
			m_LocalDestination.DeletePacket (pending.release ());
			Terminate ();
			return;
		}
		// Only a verified SYN can publish establishment to SAM. Early
		// data, a RESET or an invalid reply must not release queued writes.
		if (!m_SendStreamID && packet->IsSYN ())
			SetSendStreamID (packet->GetReceiveStreamID ());
		if ((acknowledgePlain || AckRequiresVerification (flags)) && !ApplyPacketAck (packet, true)) return;

		packet->offset = packet->GetPayload () - packet->buf;
		size_t packetLength = packet->GetLength ();
		if (packetLength > 0)
		{
			if (m_PacketCheckpointForTesting) m_PacketCheckpointForTesting (PacketCheckpoint::ReceiveNode);
			m_ReceiveQueue.push_back (packet);
			pending.release ();
			if (m_PacketCheckpointForTesting) m_PacketCheckpointForTesting (PacketCheckpoint::ReceivePublished);
			if (m_SizeToReceive)
			{
				if (packetLength < m_SizeToReceive)
					m_SizeToReceive -= packetLength;
				else
					m_SizeToReceive = 0;
			}
			if (!m_SizeToReceive) m_ReceiveTimer.cancel ();
		}
		else
			m_LocalDestination.DeletePacket (pending.release ());

		m_LastReceivedSequenceNumber = receivedSeqn;

		if (flags & PACKET_FLAG_CLOSE)
		{
			SendClose (true);
		}
		else if (m_Status.load () == eStreamStatusClosing)
			Close ();
	}

	bool Stream::ProcessOptions (uint16_t flags, Packet * packet, bool rejecting)
	{
		const uint8_t * optionData = packet->GetOptionData ();
		size_t optionOffset = optionData - packet->buf;
		size_t optionSize = packet->GetOptionSize ();
		if (optionOffset > packet->len || optionSize > packet->len - optionOffset)
		{
			LogPrint (eLogInfo, "Streaming: Invalid option size ", optionSize, " Discarded");
			return false;
		}
		if (!flags) return true;
		const uint8_t * optionEnd = optionData + optionSize;
		auto hasOption = [&] (size_t n) { return (size_t)(optionEnd - optionData) >= n; };
		uint16_t requestedDelay = 0;
		if (flags & PACKET_FLAG_DELAY_REQUESTED)
		{
			if (!hasOption (2))
			{
				ComponentEvent (DiagnosticComponent::Streaming, eLogInfo, "Streaming: Truncated delay option, dropped");
				return false;
			}
			requestedDelay = bufbe16toh (optionData);
			optionData += 2;
		}

		// FROM, a cached LeaseSet and a delegated signing key are candidates
		// until the entire option block passes authentication. A rejected
		// RESET or retransmission can leave an existing stream alive.
		bool verified = true;
		auto remoteIdentity = m_RemoteIdentity.Load ();
		auto remoteLeaseSet = m_RemoteLeaseSet;
		const auto owner = m_LocalDestination.GetOwner ();
		if (remoteLeaseSet && (remoteLeaseSet->IsExpired () || !owner->IsLeaseSetAuthorized (*remoteLeaseSet)))
			remoteLeaseSet.reset ();
		const auto selectSender = [&]
		{
			if (!remoteIdentity || !packet->from) return true;
			const auto & peer = remoteIdentity->GetIdentHash ();
			if (auto bound = packet->from->GetDestinationIdentity (); bound && *bound != peer) return false;
			auto cached = owner->FindLeaseSet (peer, m_RequireBlinded, false);
			// A stale alias cannot authorize an unsigned control packet.
			// Publish a replacement only after every option verifies.
			if (cached != remoteLeaseSet && i2p::client::CanUsePeerLeaseSet (*owner, m_RemoteLeaseSet.get (), cached.get ())
				&& cached->GetIdentHash () == peer && HasPeerRoute (cached))
				remoteLeaseSet = std::move (cached);
			return true;
		};
		// Packet.verifySignature uses the explicit FROM key when supplied.
		// A delegation in this packet supersedes it only after verification.
		auto transientVerifier = (flags & PACKET_FLAG_FROM_INCLUDED) ? nullptr : m_TransientVerifier;
		bool omitReplySignature = false;
		std::optional<size_t> peerMtu;
		if (flags & PACKET_FLAG_FROM_INCLUDED)
		{
			verified = false;
			// Parse the identity that is actually in this option block instead
			// of assuming the length of a previously learned identity.
			i2p::data::IdentityEx optionIdentity;
			size_t identityLen = optionIdentity.FromBuffer (optionData, optionEnd - optionData);
			if (!identityLen)
			{
				LogPrint (eLogInfo, "Streaming: Truncated FROM option, dropped");
				return false;
			}
			if (!remoteIdentity && remoteLeaseSet) remoteIdentity = remoteLeaseSet->GetIdentity ();
			if (!remoteIdentity)
				remoteIdentity = std::make_shared<i2p::data::IdentityEx> (optionIdentity);
			else if (remoteIdentity->GetIdentHash () != optionIdentity.GetIdentHash ())
			{
				LogPrint (eLogError, "Streaming: FROM identity changed for sSID=", m_SendStreamID);
				return false;
			}
			if (remoteIdentity->IsRSA ())
			{
				LogPrint (eLogInfo, "Streaming: RSA stream destination rejected");
				return false;
			}
			optionData += identityLen;
			if (!selectSender ()) return false;
			if (packet->from && remoteLeaseSet)
			{
				// stream came from ratchets session and static key must match one
				// from LeaseSet; snapshot type and key atomically from one lock
				const auto remoteKey = packet->from->GetRemoteStaticKeyIdentity ();
				if (!remoteLeaseSet->IsEncryptionKey (remoteKey.keyType, remoteKey.publicKey.data ()))
				{
					LogPrint (eLogError, "Streaming: Remote LeaseSet static key mismatch");
					return false;
				}
				verified = true;
				omitReplySignature = !(flags & PACKET_FLAG_SIGNATURE_INCLUDED);
			}
		}

		// Java ConnectionPacketHandler rejects a SYN that has no FROM
		// identity unless the stream was already authenticated by a ratchet
		// session.
		if ((flags & PACKET_FLAG_SYNCHRONIZE) && !(flags & PACKET_FLAG_FROM_INCLUDED))
		{
			// A locally configured destination alone cannot authenticate
			// the peer. Keep the existing authenticated ratchet exception.
			const auto peer = packet->from ? packet->from->GetDestinationIdentity () : std::nullopt;
			if (!remoteIdentity || !peer || *peer != remoteIdentity->GetIdentHash ())
			{
				LogPrint (eLogInfo, "Streaming: SYN without authenticated FROM identity, dropped");
				return false;
			}
		}

		if (flags & PACKET_FLAG_MAX_PACKET_SIZE_INCLUDED)
		{
			if (!hasOption (2))
			{
				LogPrint (eLogInfo, "Streaming: Truncated max packet size option, dropped");
				return false;
			}
			const uint16_t maxPacketSize = bufbe16toh (optionData);
			optionData += 2;
			// Java clamps the peer's advertised MTU to MIN_MESSAGE_SIZE and
			// never raises it above the local/ratchet value. Apply it to the
			// incoming initial SYN too: the SYNACK and any initial payload must
			// respect the peer's advertised receive size.
			peerMtu = std::max<size_t> (maxPacketSize, STREAMING_MIN_MTU);
		}
		else if (flags & PACKET_FLAG_SYNCHRONIZE)
		{
			// Java ConnectionManager/ConnectionPacketHandler default a SYN
			// without MAX_PACKET_SIZE to DEFAULT_MAX_MESSAGE_SIZE (1730),
			// rather than retaining the ratchet maximum.
			peerMtu = STREAMING_MTU;
		}

		if (flags & (PACKET_FLAG_CLOSE | PACKET_FLAG_RESET))
		{
			verified = false;
			if (packet->from)
			{
				if (!(flags & PACKET_FLAG_FROM_INCLUDED) && !selectSender ()) return false;
				if (remoteLeaseSet)
				{
					const auto remoteKey = packet->from->GetRemoteStaticKeyIdentity ();
					if (!remoteLeaseSet->IsEncryptionKey (remoteKey.keyType, remoteKey.publicKey.data ()))
					{
						LogPrint (eLogError, "Streaming: Remote LeaseSet static key mismatch");
						return false;
					}
					verified = true;
				}
				else
				{
					// No cached LeaseSet does not make an unsigned CLOSE/RESET
					// authentic. Require a real packet signature below; the
					// signature path verifies it against the destination
					// identity/transient key.
					if (!(flags & PACKET_FLAG_SIGNATURE_INCLUDED) || !remoteIdentity)
					{
						LogPrint (eLogWarning, "Streaming: Unsigned CLOSE/RESET without LeaseSet, dropped");
						return false;
					}
					verified = false;
				}
			}
		}

		if (flags & PACKET_FLAG_OFFLINE_SIGNATURE)
		{
			if (!remoteIdentity)
			{
				LogPrint (eLogInfo, "Streaming: offline signature without identity");
				return false;
			}
			// Always authenticate the offline section when the flag is present.
			// A cached LeaseSet delegation must not let an expired or
			// differently-signed section bypass the expiry/delegation checks.
			if (!hasOption (6))
			{
				LogPrint (eLogInfo, "Streaming: Truncated offline signature option, dropped");
				return false;
			}
			size_t offset = 0;
			transientVerifier = i2p::data::ProcessOfflineSignature (
				remoteIdentity, optionData, optionSize - (optionData - packet->GetOptionData ()), offset, true);
			optionData += offset;
			if (!transientVerifier)
			{
				LogPrint (eLogError, "Streaming: offline signature failed");
				return false;
			}
			if (optionData > optionEnd)
			{
				LogPrint (eLogInfo, "Streaming: Offline signature exceeds options, dropped");
				return false;
			}
		}

		if (flags & PACKET_FLAG_SIGNATURE_INCLUDED)
		{
			if (!transientVerifier && !remoteIdentity)
			{
				LogPrint (eLogError, "Streaming: Signature included without remote identity");
				return false;
			}
			auto signatureLen
				= transientVerifier ? transientVerifier->GetSignatureLen () : remoteIdentity->GetSignatureLen ();
			// SIGNATURE_INCLUDED is the last option (streaming spec, option 5).
			if (!signatureLen || !hasOption (signatureLen))
			{
				LogPrint (eLogError, "Streaming: Signature too big, ", signatureLen, " bytes");
				return false;
			}
			// A matching ratchet permits an unsigned packet. An explicit
			// signature still has to verify, including on an ordinary ACK.
			uint8_t shortSignature[256];
			std::unique_ptr<uint8_t[]> longSignature;
			if (signatureLen > sizeof (shortSignature))
				longSignature = std::make_unique_for_overwrite<uint8_t[]> (signatureLen);
			auto * signature = longSignature ? longSignature.get () : shortSignature;
			auto * field = packet->buf + (optionData - packet->buf);
			memcpy (signature, field, signatureLen);
			auto restore = i2p::modern::ScopeExit (
				[field, signature, signatureLen] { memcpy (field, signature, signatureLen); });
			memset (field, 0, signatureLen);
			verified = transientVerifier
				? transientVerifier->Verify (packet->GetBuffer (), packet->GetLength (), signature)
				: remoteIdentity->Verify (packet->GetBuffer (), packet->GetLength (), signature);
			if (!verified)
			{
				LogPrint (eLogError, "Streaming: Signature verification failed, sSID=", m_SendStreamID,
					", rSID=", m_RecvStreamID);
				return false;
			}
		}
		if (!verified)
		{
			LogPrint (eLogError, "Streaming: Missing signature, sSID=", m_SendStreamID, ", rSID=", m_RecvStreamID);
			return false;
		}
		if (remoteLeaseSet && remoteLeaseSet != m_RemoteLeaseSet && !InstallRemoteLeaseSet (remoteLeaseSet))
			return false;
		// ConnectionPacketHandler pins the first SYN's delegation.
		// A later explicit FROM selects a key for that packet only.
		if (!m_SendStreamID && (flags & PACKET_FLAG_SYNCHRONIZE) && (flags & PACKET_FLAG_OFFLINE_SIGNATURE)
			&& (flags & PACKET_FLAG_SIGNATURE_INCLUDED))
			m_TransientVerifier = std::move (transientVerifier);
		if (omitReplySignature) m_DontSign = true;
		if (peerMtu)
		{
			m_PeerMTU = std::min (m_PeerMTU, *peerMtu);
			m_MTU = std::min (m_MTU, m_PeerMTU);
		}
		if (flags & PACKET_FLAG_FROM_INCLUDED) m_RemoteIdentity.Store (remoteIdentity);
		if (!rejecting && (flags & PACKET_FLAG_DELAY_REQUESTED)) ApplyDelayRequest (requestedDelay);
		return true;
	}

	void Stream::ApplyDelayRequest (uint16_t delayRequested)
	{
		if (!delayRequested) // 0 requests an immediate ACK
		{
			const auto now = i2p::util::GetMonotonicMicroseconds ();
			if (!m_LastACKSendTime || m_LastACKSendTime / 1000 != now / 1000)
			{
				// Coalesce a receive burst. A piggybacked ACK or
				// shutdown can retire these requests before dispatch.
				const auto generation = ++m_ImmediateAckGeneration;
				boost::asio::post (m_Service,
					[weak = weak_from_this (), generation]
					{
						if (auto s = weak.lock (); s && generation == s->m_ImmediateAckGeneration)
							s->SendQuickAck ();
					});
			}
			return;
		}
		if (m_IsAckSendScheduled) return;
		if (delayRequested < m_RTT) ArmAck (std::chrono::milliseconds (delayRequested));
		if (delayRequested < DELAY_CHOKING) return;
		if (delayRequested == DELAY_CHOKING_3)
		{
			m_NumResendAttempts = 0;
			m_WindowDropTargetSize = MIN_WINDOW_SIZE;
			m_IsClientChoked = true;
			ResetWindowSize ();
		}
		else if (delayRequested == DELAY_CHOKING_2)
		{
			m_IsClientChoked2 = true;
			m_DropWindowDelaySequenceNumber = m_SequenceNumber ? m_SequenceNumber - 1 : 0;
		}
		else if (!m_IsClientChoked)
		{
			ComponentEvent (DiagnosticComponent::Streaming, eLogDebug, "Streaming: Client choked, set min. window size");
			if (delayRequested == DELAY_CHOKING_JAVA)
			{
				LogPrint (eLogDebug, "Streaming: limit window size for java client");
				LimitJavaWindow ();
				m_IsJavaClient = true;
				if (m_RoutingSession) m_RoutingSession->SetIsWithJava (true);
			}
			m_WindowDropTargetSize = MIN_WINDOW_SIZE;
			m_LastWindowDropSize = 0;
			m_WindowIncCounter = 0;
			m_IsClientChoked = true;
			m_IsWinDropped = false;
			m_DropWindowDelaySequenceNumber = m_SequenceNumber ? m_SequenceNumber - 1 : 0;
			m_IsFirstRttSample = true;
			UpdatePacingTime ();
		}
	}

	void Stream::HandlePing (Packet * packet)
	{
		std::unique_ptr<Packet> pending (packet);
		uint16_t flags = packet->GetFlags ();
		if (ProcessOptions (flags, packet) && m_RemoteIdentity.Load ())
		{
			// send pong
			Packet p;
			memset (p.buf, 0, 22); // minimal header all zeroes
			memcpy (p.buf + 4, packet->buf, 4); // but receiveStreamID is the sendStreamID from the ping
			htobe16buf (p.buf + 18, PACKET_FLAG_ECHO | PACKET_FLAG_NO_ACK); // echo and no-ack flags
			auto payloadLen = int (packet->len) - (packet->GetPayload () - packet->buf);
			constexpr int MAX_PONG_PAYLOAD = 32; // Java ConnectionManager
			if (payloadLen > MAX_PONG_PAYLOAD) payloadLen = MAX_PONG_PAYLOAD;
			if (payloadLen > 0)
				memcpy (p.buf + 22, packet->GetPayload (), payloadLen);
			else
				payloadLen = 0;
			p.len = payloadLen + 22;
			SendPackets ({ &p });
			LogPrint (eLogDebug, "Streaming: Pong of ", p.len, " bytes sent");
		}
		m_LocalDestination.DeletePacket (pending.release ());
	}

	void Stream::ProcessAck (Packet * packet)
	{
		// An ACK covers every sent packet with sequence <= ackThrough
		// except those listed in its NACK array; NACKed packets remain
		// in m_SentPackets and are tracked in m_NACKedPackets for
		// retransmission. Allocate the complete replacement before
		// retiring any sends. A failed allocation must not leave
		// the old NACK list pointing to recycled packets.
		bool acknowledged = false;
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		uint32_t ackThrough = packet->GetAckThrough ();
		if (ackThrough >= m_SequenceNumber)
		{
			LogPrint (eLogError, "Streaming: Unexpected ackThrough=", ackThrough, " >= next seqn=", m_SequenceNumber);
			return;
		}
		int rttSample = INT_MAX;
		int incCounter = 0;
		int ackPacketsCounter = 0;
		const int nackCount = packet->GetNACKCount ();
		std::list<Packet *> newNACKedPackets;
		if (nackCount)
		{
			for (auto * sent : m_SentPackets)
			{
				const auto seqn = sent->GetSeqn ();
				if (seqn > ackThrough) break;
				for (int i = 0; i < nackCount; ++i)
				{
					if (seqn != packet->GetNACK (i)) continue;
					if (m_PacketCheckpointForTesting) m_PacketCheckpointForTesting (PacketCheckpoint::NackNode);
					newNACKedPackets.push_back (sent);
					break;
				}
			}
		}
		m_NACKedPackets.swap (newNACKedPackets);
		m_IsNAcked = !m_NACKedPackets.empty ();
		m_IsResendNeeded = false;
		auto nack = m_NACKedPackets.begin ();
		for (auto it = m_SentPackets.begin (); it != m_SentPackets.end ();)
		{
			auto seqn = (*it)->GetSeqn ();
			if (seqn <= ackThrough)
			{
				if (nack != m_NACKedPackets.end () && *nack == *it)
				{
					LogPrint (eLogDebug, "Streaming: Packet ", seqn, " NACK");
					++nack;
					++it;
					continue;
				}
				auto sentPacket = *it;
				const auto rtt = RttSample (ts, sentPacket->sendTime);
				if (ts < sentPacket->sendTime)
					LogPrint (
						eLogError, "Streaming: Packet ", seqn, "sent from the future, sendTime=", sentPacket->sendTime);
				if (!seqn)
				{
					m_IsFirstRttSample = true;
					rttSample = rtt;
				}
				else if (!sentPacket->resent && seqn > m_TunnelsChangeSequenceNumber && ts >= sentPacket->sendTime)
					rttSample = std::min (rttSample, rtt);
				LogPrint (eLogDebug, "Streaming: Packet ", seqn, " acknowledged rtt=", rtt,
					" sentTime=", sentPacket->sendTime);
				it = m_SentPackets.erase (it);
				m_LocalDestination.DeletePacket (sentPacket);
				acknowledged = true;
				ackPacketsCounter++;
				if (m_WindowIncCounter < m_MaxWindowSize && !m_IsFirstACK && !m_IsWinDropped) incCounter++;
			}
			else
				break;
		}
		const auto received = i2p::util::GetMonotonicMilliseconds ();
		if (m_LastACKRecieveTime && received >= m_LastACKRecieveTime)
		{
			const auto interval = std::min<uint64_t> (received - m_LastACKRecieveTime, INITIAL_RTO);
			if (m_ACKRecieveInterval)
				m_ACKRecieveInterval = (m_ACKRecieveInterval + interval) / 2;
			else
				m_ACKRecieveInterval = interval;
		}
		m_LastACKRecieveTime = received;
		if (rttSample != INT_MAX)
		{
			if (m_IsFirstRttSample && !m_IsFirstACK)
			{
				m_RTT = rttSample;
				m_MinRTT = m_RTT;
				m_SlowRTT = rttSample;
				m_FastRTT = rttSample;
				m_PrevRTTSample = rttSample;
				m_Jitter = rttSample / 5; // 20%
				m_Jitter += 5; // for low-latency connections
				m_JitterAccum = static_cast<uint64_t> (m_Jitter);
				m_JitterDiv = 1;
				m_IsFirstRttSample = false;
			}
			else
			{
				m_RTT = (m_PrevRTTSample + rttSample) / 2;
			}
			if (!m_IsWinDropped)
			{
				m_SlowRTT = SLOWRTT_EWMA_ALPHA * m_RTT + (1.0 - SLOWRTT_EWMA_ALPHA) * m_SlowRTT;
				m_FastRTT = RTT_EWMA_ALPHA * m_RTT + (1.0 - RTT_EWMA_ALPHA) * m_FastRTT;
				// calculate jitter
				double jitter = 0;
				if (rttSample > m_PrevRTTSample)
					jitter = rttSample - m_PrevRTTSample;
				else if (rttSample < m_PrevRTTSample)
					jitter = m_PrevRTTSample - rttSample;
				if (jitter)
				{
					jitter += 5; // for low-latency connections
					m_JitterAccum += static_cast<uint64_t> (jitter);
					m_Jitter = static_cast<double> (m_JitterAccum / m_JitterDiv);
					m_JitterDiv++;
				}
				if (m_MinRTT > m_RTT)
				{
					m_MinRTT = m_RTT;
					m_FastRTT = m_MinRTT + m_Jitter;
					m_SlowRTT = m_MinRTT + m_Jitter;
				}
			}
			if (m_IsBufferEmpty || m_FastRTT >= m_MinRTT + m_Jitter * 4 || m_RTT >= m_MinRTT + m_Jitter * 4
				|| m_SlowRTT >= m_MinRTT + m_Jitter * 4 || m_RTT > m_FastRTT)
			{
				incCounter = 0;
				m_WindowIncCounter = 0;
			}
			m_WindowIncCounter = m_WindowIncCounter + incCounter;
			//
			// delay-based CC
			if ((m_RTT > m_SlowRTT) && (m_SlowRTT >= m_FastRTT) && (m_FastRTT > m_MinRTT + m_Jitter * 8)
				&& (m_SlowRTT > m_MinRTT + m_Jitter * 8) && !m_IsWinDropped
				&& !m_IsClientChoked) // Drop window if RTT grows too fast
			{
				LogPrint (eLogDebug, "Streaming: Congestion detected, reduce window size");
				ProcessWindowDrop ();
			}
			UpdatePacingTime ();
			m_PrevRTTSample = rttSample;

			m_RTO = ResendTimeout (m_RTT + m_Jitter * 2 + m_ACKRecieveInterval);
		}
		if (m_IsClientChoked && (ackThrough >= m_DropWindowDelaySequenceNumber || m_SentPackets.empty ()))
			m_IsClientChoked = false;
		if (m_IsClientChoked2 && (ackThrough >= m_DropWindowDelaySequenceNumber || m_SentPackets.empty ()))
			m_IsClientChoked2 = false;
		if (m_IsWinDropped && ackThrough > m_DropWindowDelaySequenceNumber)
		{
			m_IsFirstRttSample = true;
			m_IsWinDropped = false;
		}
		if (m_WindowDropTargetSize && int (m_SentPackets.size ()) <= m_WindowDropTargetSize)
		{
			m_WindowSize = m_WindowDropTargetSize;
			m_WindowDropTargetSize = 0;
		}
		if (m_SendBuffer.IsEmpty () && m_SentPackets.size () > 0) // tail loss
		{
			m_IsResendNeeded = true;
			m_RTO = ResendTimeout (m_RTT * 1.5 + m_Jitter + m_ACKRecieveInterval);
		}
		if (m_SentPackets.empty ())
		{
			++m_ResendGeneration;
			m_ResendTimer.cancel ();
			if (m_SendBuffer.IsEmpty ())
			{
				m_SendTimer.cancel ();
				m_LastACKRecieveTime = 0;
				m_ACKRecieveInterval = m_AckDelay;
			}
		}
		else if (acknowledged || m_IsNAcked)
			ScheduleResend ();
		if (acknowledged && m_RoutingSession) m_RoutingSession->AdjustNumSentPackets (-ackPacketsCounter);
		const bool currentPath = acknowledged && HasCurrentRemoteLeaseSet () && m_CurrentRemoteLease
			&& m_RemoteLeaseSet->ContainsLease (*m_CurrentRemoteLease);
		if (currentPath && !m_IsFirstACK && !m_PathLoss && rttSample != INT_MAX && !m_IsNAcked && !m_NumResendAttempts
			&& !m_IsWinDropped && m_LocalDestination.GetOwner ()->ShareEstimates ())
			m_LocalDestination.RecordPath (*this);
		if (acknowledged && m_IsFirstACK)
		{
			if (currentPath && m_RoutingSession)
				m_ObservedPath = m_RoutingSession->SetSharedRoutingPath (std::make_shared<i2p::garlic::GarlicRoutingPath> (
					i2p::garlic::GarlicRoutingPath { m_CurrentOutboundTunnel, m_CurrentRemoteLease, (int)m_RTT, 0,
						m_RemoteLeaseSet->GetExpirationTime () }));
			m_IsFirstACK = false;
		}
		if (acknowledged)
		{
			m_NumResendAttempts = 0;
			m_IsTimeOutResend = false;
			SendBuffer ();
		}
		if (m_Status.load () == eStreamStatusClosed)
			Terminate ();
	}

	size_t Stream::Receive (uint8_t * buf, size_t len, int timeout)
	{
		if (!len || !buf || m_Service.get_executor ().running_in_this_thread ()) return 0;
		// The posted read owns the destination buffer and its completion
		// state: when the destination service is busy or stopped, the
		// handler runs after this frame is gone, and it must not write into
		// a dead buffer, condition variable or flag.
		auto state = std::make_shared<SyncReceiveState> (len);
		auto s = shared_from_this ();
		AsyncReceive (
			boost::asio::mutable_buffer (state->Data (), state->Size ()),
			[s, state] (const boost::system::error_code & ecode, std::size_t bytes_transferred)
			{
				const size_t received = (ecode == boost::asio::error::timed_out) ? 0 : bytes_transferred;
				if (state->Complete (received)) return;
				// The caller already gave up after its own deadline. The
				// bytes are out of the receive queue now, so hand them back
				// instead of dropping stream data.
				if (received) s->PushBackReceived (state->Data (), received);
			},
			timeout);
		const bool completed = state->Wait (timeout);
		if (!completed && state->Abandon ())
		{
			// The wait lost the race with its handler; the handler publishes
			// its result later and this read reports the deadline.
			return 0;
		}
		const size_t received = std::min<size_t> (state->Received (), len);
		if (received) memcpy (buf, state->Data (), received);
		return received;
	}

	void Stream::PushBackReceived (const uint8_t * data, size_t len)
	{
		if (!data || !len) return;
		// The abandoned read may complete after the stream was terminated or
		// reset. Re-adding bytes to a dead stream would keep pooled packets
		// alive until destruction and could make a later recycled stream
		// object serve data from a previous connection.
		if (m_Status.load () == eStreamStatusTerminated || m_Status.load () == eStreamStatusReset) return;
		// One pooled packet holds at most MAX_PACKET_SIZE payload bytes, so a
		// read that spanned several packets is split again. The pieces are
		// spliced in front of whatever arrived meanwhile, in their original
		// order, so a later read observes the stream byte-for-byte.
		std::list<Packet *> pieces;
		// Every packet still in this local batch is uncommitted. Delete
		// directly during unwind, without a borrowing pool deleter.
		auto deletePending = [] (std::list<Packet *> * batch)
		{
			for (auto * packet : *batch) delete packet;
		};
		std::unique_ptr<std::list<Packet *>, decltype (deletePending)> pending (&pieces, deletePending);
		while (len)
		{
			const size_t chunk = std::min (len, MAX_PACKET_SIZE);
			if (m_PushBackCheckpointForTesting) m_PushBackCheckpointForTesting (PushBackCheckpoint::PacketAcquire);
			std::unique_ptr<Packet> packet (m_LocalDestination.NewPacket ());
			packet->offset = 0;
			memcpy (packet->buf, data, chunk);
			packet->len = chunk;
			if (m_PushBackCheckpointForTesting) m_PushBackCheckpointForTesting (PushBackCheckpoint::BatchNode);
			pieces.emplace_back (packet.get ());
			packet.release (); // The batch now owns this allocation.
			data += chunk;
			len -= chunk;
		}
		m_ReceiveQueue.splice (m_ReceiveQueue.begin (), pieces);
	}

	size_t Stream::Send (const uint8_t * buf, size_t len)
	{
		if (len && !buf) return 0;
		AsyncSend (buf, len, nullptr);
		return len;
	}

	size_t Stream::Send (std::span<const uint8_t> buf)
	{
		return Send (buf.data (), buf.size ());
	}

	void Stream::AsyncSend (const uint8_t * buf, size_t len, SendHandler && handler)
	{
		std::shared_ptr<i2p::stream::SendBuffer> buffer;
		if (len && !buf)
		{
			// A missing payload must never initiate an empty SYN.
			if (handler)
				boost::asio::post (GetService (), [handler = std::move (handler)] () mutable
					{ handler (boost::asio::error::make_error_code (boost::asio::error::invalid_argument), 0); });
			return;
		}
		if (len)
			buffer = std::make_shared<i2p::stream::SendBuffer> (buf, len, std::move (handler));
		else if (handler)
		{
			boost::asio::post (GetService (),
				[handler = std::move (handler)] () mutable { handler (boost::system::error_code (), 0); });
		}
		Send (std::move (buffer));
	}

	void Stream::AsyncSend (std::span<const uint8_t> buf, SendHandler && handler)
	{
		AsyncSend (buf.data (), buf.size (), std::move (handler));
	}

	void Stream::AsyncReadSome (uint8_t * buf, size_t len, ReadSomeHandler && handler)
	{
		std::weak_ptr<Stream> weak = weak_from_this ();
		auto completion = std::make_shared<ReadSomeHandler> (std::move (handler));
		boost::asio::post (m_Service,
			[weak, buf, len, completion] ()
			{
				if (len && !buf)
				{
					if (*completion)
						(*completion) (boost::asio::error::make_error_code (boost::asio::error::invalid_argument), 0);
					return;
				}
				if (auto stream = weak.lock ())
				{
					const size_t received = stream->ReadSome (buf, len);
					if (*completion) (*completion) (boost::system::error_code (), received);
				}
				else if (*completion)
					(*completion) (boost::asio::error::make_error_code (boost::asio::error::operation_aborted), 0);
			});
	}

	void Stream::Send (std::shared_ptr<i2p::stream::SendBuffer> && buf)
	{
		boost::asio::post (m_Service,
			[s = shared_from_this (), buf = std::move (buf)] () mutable
			{
				if (buf) s->m_SendBuffer.Add (std::move (buf));
				s->SendBuffer ();
			});
	}

	void Stream::SendBuffer ()
	{
		if (m_Status.load () == eStreamStatusTerminated)
		{
			// A queued send or asynchronous LeaseSet callback can arrive after
			// the destination was stopped and m_LocalDestination released.
			m_SendBuffer.CleanUp ();
			return;
		}
		if (m_Status.load () == eStreamStatusClosed || m_Status.load () == eStreamStatusReset)
		{
			// No data may follow a CLOSE or RESET. CleanUp completes the queued
			// write handlers with operation_aborted, so a caller that writes
			// after the connection ended sees the failure instead of silent
			// success. Orderly half-close is unaffected: eStreamStatusClosing
			// still flushes the send buffer before the FIN.
			m_SendBuffer.CleanUp ();
			return;
		}
		auto remoteIdentity = m_RemoteIdentity.Load ();
		if (m_RemoteLeaseSet) // don't schedule send for first SYN for incoming stream
			ScheduleSend ();
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		int numMsgs = static_cast<int> (m_WindowSize - m_SentPackets.size ());
		if (numMsgs <= 0 || !m_IsSendTime) // window is full
		{
			m_LastSendTime = ts;
			return;
		}
		else if (numMsgs > m_NumPacketsToSend)
			numMsgs = m_NumPacketsToSend;

		if (!HasCurrentRemoteLeaseSet () && remoteIdentity)
			InstallRemoteLeaseSet (m_LocalDestination.GetOwner ()->FindLeaseSet (remoteIdentity->GetIdentHash (), m_RequireBlinded));
		if (HasCurrentRemoteLeaseSet () && !m_RoutingSession)
			SetRoutingSession (m_LocalDestination.GetOwner ()->GetRoutingSession (m_RemoteLeaseSet, true, false));

		if (m_RoutingSession)
		{
			m_IsJavaClient = m_RoutingSession->IsWithJava ();
			if (m_IsJavaClient) LimitJavaWindow ();
			int numSentPackets = m_RoutingSession->NumSentPackets ();
			int numPacketsToSend = static_cast<int> (m_MaxWindowSize - numSentPackets);
			if (numPacketsToSend <= 0) // shared window is full
			{
				if (m_LastReceivedSequenceNumber <= 0 && m_SequenceNumber == 0)
				{
					LogPrint (eLogWarning,
						"Streaming: limit of unacknowledged packets has been reached, terminate, rSID=", m_RecvStreamID,
						", sSID=", m_SendStreamID);
					m_Status.store (eStreamStatusReset);
					Close ();
					return;
				}
				m_LastSendTime = ts;
				return;
			}
			else if (numMsgs > numPacketsToSend)
				numMsgs = numPacketsToSend;
		}
		bool isNoAck = m_LastReceivedSequenceNumber < 0; // first packet
		std::list<Packet *> packets;
		auto deletePending = [] (std::list<Packet *> * batch)
		{
			for (auto * packet : *batch) delete packet;
		};
		std::unique_ptr<std::list<Packet *>, decltype (deletePending)> pending (&packets, deletePending);
		while ((m_Status.load () == eStreamStatusNew) || (IsEstablished () && !m_SendBuffer.IsEmpty () && numMsgs > 0))
		{
			// A wrapped data packet would be parsed as a plain ACK.
			// Allow the last batch to drain before failing any write
			// that still needs a sequence number.
			if (m_SequenceNumber > UINT32_MAX)
			{
				if (packets.empty () && m_SentPackets.empty ())
				{
					m_Status.store (eStreamStatusReset);
					Terminate ();
					return;
				}
				break;
			}
			std::unique_ptr<Packet> current (m_LocalDestination.NewPacket ());
			auto * p = current.get ();
			uint8_t * packet = p->GetBuffer ();
			size_t size = 0;
			htobe32buf (packet + size, m_SendStreamID);
			size += 4; // sendStreamID
			htobe32buf (packet + size, m_RecvStreamID);
			size += 4; // receiveStreamID
			htobe32buf (packet + size, static_cast<uint32_t> (m_SequenceNumber++));
			size += 4; // sequenceNum
			if (isNoAck)
				htobuf32 (packet + size, 0);
			else
				htobe32buf (packet + size, static_cast<uint32_t> (m_LastReceivedSequenceNumber));
			size += 4; // ack Through
			if (m_Status.load () == eStreamStatusNew && !m_SendStreamID && remoteIdentity)
			{
				// first SYN packet
				if (m_DontSign)
				{
					// remote ident is useless without signature, don't include it
					packet[size] = 0;
					size++; // NACK count
				}
				else
				{
					packet[size] = 8;
					size++; // NACK count
					memcpy (packet + size, remoteIdentity->GetIdentHash (), 32);
					size += 32;
				}
			}
			else
			{
				packet[size] = 0;
				size++; // NACK count
			}
			packet[size] = static_cast<uint8_t> (m_RTO / 1000);
			size++; // resend delay
			if (m_Status.load () == eStreamStatusNew)
			{
				// initial packet
				m_Status.store (eStreamStatusOpen);
				if (HasCurrentRemoteLeaseSet ())
				{
					SetRoutingSession (
						m_LocalDestination.GetOwner ()->GetRoutingSession (m_RemoteLeaseSet, true, !m_IsIncoming));
				}
				m_MTU = StreamingPayloadLimit (m_RoutingSession && m_RoutingSession->IsRatchets (),
					m_LocalDestination.GetOwner ()->GetStreamingMessageSize (), m_PeerMTU);
				uint16_t flags
					= PACKET_FLAG_SYNCHRONIZE | PACKET_FLAG_FROM_INCLUDED | PACKET_FLAG_MAX_PACKET_SIZE_INCLUDED;
				if (isNoAck) flags |= PACKET_FLAG_NO_ACK;
				const auto signing = m_LocalDestination.GetOwner ()->GetPrivateKeysSnapshot ();
				const auto & keys = *signing;
				bool isOfflineSignature = false;
				if (!m_DontSign)
				{
					flags |= PACKET_FLAG_SIGNATURE_INCLUDED;
					isOfflineSignature = keys.IsOfflineSignature ();
					if (isOfflineSignature) flags |= PACKET_FLAG_OFFLINE_SIGNATURE;
				}
				htobe16buf (packet + size, flags);
				size += 2; // flags
				size_t identityLen = keys.GetPublic ()->GetFullLen ();
				size_t signatureLen = keys.GetSignatureLen ();
				uint8_t * optionsSize = packet + size; // set options size later
				size += 2; // options size
				const auto room = PayloadRoom (size + 2, identityLen,
					isOfflineSignature ? keys.GetOfflineSignature ().size () : 0, m_DontSign ? 0 : signatureLen);
				if (!room || *room < STREAMING_MIN_MTU
					|| keys.GetPublic ()->ToBuffer (packet + size, identityLen) != identityLen)
					return Terminate ();
				m_MTU = std::min (m_MTU, *room);
				m_AnnouncedMTU = m_MTU;
				size += identityLen; // from
				htobe16buf (packet + size, static_cast<uint16_t> (m_MTU));
				size += 2; // max packet size
				if (m_DontSign)
				{
					htobe16buf (
						optionsSize, static_cast<uint16_t> (packet + size - 2 - optionsSize)); // actual options size
					size += m_SendBuffer.Get (packet + size, m_MTU); // payload
				}
				else
				{
					if (isOfflineSignature)
					{
						const auto & offlineSignature = keys.GetOfflineSignature ();
						memcpy (packet + size, offlineSignature.data (), offlineSignature.size ());
						size += offlineSignature.size (); // offline signature
					}
					uint8_t * signature = packet + size; // set it later
					memset (signature, 0, signatureLen); // zeroes for now
					size += signatureLen; // signature
					htobe16buf (
						optionsSize, static_cast<uint16_t> (packet + size - 2 - optionsSize)); // actual options size
					size += m_SendBuffer.Get (packet + size, m_MTU); // payload
					if (!keys.SignVerified ({ packet, size }, { signature, signatureLen }))
					{
						Terminate (true);
						return;
					}
				}
			}
			else
			{
				// follow on packet
				if (!m_LastACKRequestTime || ts - m_LastACKRequestTime > m_MinRTT / 10)
				{
					m_LastACKRequestTime = ts;
					htobe16buf (packet + size, PACKET_FLAG_DELAY_REQUESTED);
					size += 2; // flags
					htobe16buf (packet + size, 2); // 2 bytes delay interval
					htobe16buf (packet + size + 2, 0); // set immediate ack interval
					size += 2;
				}
				else
				{
					htobuf16 (packet + size, 0);
					size += 2; // flags
					htobuf16 (packet + size, 0); // no options
				}
				size += 2; // options size
				size += m_SendBuffer.Get (packet + size, std::min (m_MTU, MAX_PACKET_SIZE - size)); // payload
			}
			p->len = size;
			p->sendTime = ts;
			packets.emplace_back (p);
			current.release ();
			numMsgs--;
		}
		if (m_SendBuffer.GetSize () == 0)
			m_IsBufferEmpty = true;
		else
			m_IsBufferEmpty = false;
		int numPackets = static_cast<int> (packets.size ());
		if (packets.size () > 0)
		{
			if (m_SavedPackets.empty ()) CancelAck ();
			SendPackets (packets);
			m_LastSendTime = ts;
			m_IsSendTime = false;
			bool isEmpty = m_SentPackets.empty ();
			m_SentPackets.splice (m_SentPackets.end (), packets);
			if (m_RoutingSession)
			{
				m_RoutingSession->AdjustNumSentPackets (numPackets);
				m_RoutingSession->SetLastSendTime (ts);
			}
			// Wait for ProcessAck to retire the final data batch.
			if (isEmpty) ScheduleResend ();
		}
	}

	bool Stream::WriteAckThrough (Packet & packet, int64_t credit, bool & choking) const
	{
		// Charge packets once as the ACK advances. Holes and
		// previously reported packets cannot consume credit
		// needed for the next out-of-order arrival.
		const auto previous = m_LastConfirmedReceivedSequenceNumber;
		auto through = std::min (m_LastReceivedSequenceNumber, previous + credit);
		credit -= std::max<int64_t> (0, through - previous);
		bool deferred = through < m_LastReceivedSequenceNumber;
		auto nextSeqn = m_LastReceivedSequenceNumber + 1;
		size_t numNacks = 0;
		auto * nacks = packet.buf + 17;
		for (const auto * saved : m_SavedPackets)
		{
			const int64_t seqn = saved->GetSeqn ();
			if (seqn > previous)
			{
				if (!credit)
				{
					deferred = true;
					break;
				}
				--credit;
			}
			if (seqn < nextSeqn || seqn - nextSeqn >= 256 - static_cast<int64_t> (numNacks))
			{
				LogPrint (eLogError, "Streaming: Invalid or unrepresentable NACK range");
				choking = true;
				break;
			}
			for (auto i = nextSeqn; i < seqn; ++i)
			{
				htobe32buf (nacks, static_cast<uint32_t> (i));
				nacks += 4;
				++numNacks;
			}
			through = seqn;
			nextSeqn = seqn + 1;
		}
		htobe32buf (packet.buf + 12, static_cast<uint32_t> (through));
		packet.buf[16] = static_cast<uint8_t> (numNacks);
		return deferred;
	}

	void Stream::SendQuickAck ()
	{
		// A direct lease refresh can run before the SYN reply.
		// Never acknowledge data under an unknown stream ID.
		if (!CanRunSendTimers () || m_LastReceivedSequenceNumber < 0 || !m_SendStreamID) return;
		const auto now = i2p::util::GetMonotonicMicroseconds ();
		const auto credit = m_PacketACKInterval
			? AckCredit::At (now, m_LastACKSendTime, m_PacketACKInterval, m_PacketACKIntervalRem)
			: AckCredit { UINT32_MAX, 0 };
		if (!credit.packets)
		{
			// Preserve the original timestamp and fractional credit
			// until the next complete interval is available.
			if (!m_IsAckSendScheduled)
				ScheduleAck (static_cast<int> ((m_PacketACKInterval - credit.remainder + 999) / 1000));
			return;
		}

		Packet p;
		uint8_t * packet = p.GetBuffer ();
		htobe32buf (packet, m_SendStreamID);
		htobe32buf (packet + 4, m_RecvStreamID);
		htobuf32 (packet + 8, 0); // plain ACK
		bool choking = (m_IsChoking2 || m_IsChoking3);
		if (WriteAckThrough (p, credit.packets, choking)) ScheduleDelayedAck ();
		const size_t numNacks = p.GetNACKCount ();
		size_t size = 17 + 4 * numNacks;
		packet[size] = 0;
		size++; // resend delay
		bool requestImmediateAck = false;
		const auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		if (!choking)
			requestImmediateAck = m_LastSendTime && ts > m_LastSendTime + REQUEST_IMMEDIATE_ACK_INTERVAL
				&& ts > m_LastSendTime + REQUEST_IMMEDIATE_ACK_INTERVAL
						+ m_LocalDestination.GetRandom () % REQUEST_IMMEDIATE_ACK_INTERVAL_VARIANCE;
		htobe16buf (packet + size,
			(choking || requestImmediateAck) ? PACKET_FLAG_DELAY_REQUESTED : 0); // no flags set or delay requested
		size += 2; // flags
		if (choking || requestImmediateAck)
		{
			htobe16buf (packet + size, 2); // 2 bytes delay interval
			if (m_IsChoking3)
				htobe16buf (packet + size + 2, DELAY_CHOKING_3); // set choking3
			else if (m_IsChoking2)
				htobe16buf (packet + size + 2, DELAY_CHOKING_2); // set choking2
			else
				htobe16buf (packet + size + 2, choking ? DELAY_CHOKING : 0); // set choking or immediate ack interval
			size += 2;
			if (requestImmediateAck) // ack request sent
			{
				m_LastSendTime = ts;
				m_IsImmediateAckRequested = true;
			}
		}
		else
			htobuf16 (packet + size, 0); // no options
		size += 2; // options size
		p.len = size;

		SendPackets ({ &p });
		m_LastACKSendTime = now;
		m_PacketACKIntervalRem = credit.remainder;
		m_LastConfirmedReceivedSequenceNumber = p.GetAckThrough ();
		m_IsChoking2 = false;
		m_IsChoking3 = false;
		LogPrint (eLogDebug, "Streaming: Quick Ack sent. ", (int)numNacks, " NACKs");
	}

	bool Stream::SendPing (std::span<const uint8_t> echo)
	{
		Packet p;
		uint8_t * packet = p.GetBuffer ();
		size_t size = 0;
		htobe32buf (packet, m_RecvStreamID);
		size += 4; // sendStreamID
		memset (packet + size, 0, 14);
		size += 14; // all zeroes
		uint16_t flags = PACKET_FLAG_ECHO | PACKET_FLAG_NO_ACK | PACKET_FLAG_FROM_INCLUDED;
		if (!m_DontSign) flags |= PACKET_FLAG_SIGNATURE_INCLUDED;
		const auto signing = m_LocalDestination.GetOwner ()->GetPrivateKeysSnapshot ();
		const auto & keys = *signing;
		bool isOfflineSignature = !m_DontSign && keys.IsOfflineSignature ();
		if (isOfflineSignature) flags |= PACKET_FLAG_OFFLINE_SIGNATURE;
		htobe16buf (packet + size, flags);
		size += 2; // flags
		size_t identityLen = keys.GetPublic ()->GetFullLen ();
		uint8_t * optionsSize = packet + size; // set options size later
		size += 2; // options size
		const auto room = PayloadRoom (size, identityLen, isOfflineSignature ? keys.GetOfflineSignature ().size () : 0,
			m_DontSign ? 0 : keys.GetSignatureLen ());
		if (!room || echo.size () > *room || echo.size () > 32
			|| keys.GetPublic ()->ToBuffer (packet + size, identityLen) != identityLen)
			return false;
		size += identityLen; // from
		uint8_t * signature = nullptr;
		size_t signatureLen = 0;
		if (m_DontSign)
			htobe16buf (optionsSize, static_cast<uint16_t> (packet + size - 2 - optionsSize)); // actual options size
		else
		{
			if (isOfflineSignature)
			{
				const auto & offlineSignature = keys.GetOfflineSignature ();
				memcpy (packet + size, offlineSignature.data (), offlineSignature.size ());
				size += offlineSignature.size (); // offline signature
			}
			signatureLen = keys.GetSignatureLen ();
			signature = packet + size; // set it later
			memset (signature, 0, signatureLen); // zeroes for now
			size += signatureLen; // signature
			htobe16buf (optionsSize, static_cast<uint16_t> (packet + size - 2 - optionsSize)); // actual options size
		}
		if (!echo.empty ()) memcpy (packet + size, echo.data (), echo.size ());
		size += echo.size ();
		if (signature && !keys.SignVerified ({ packet, size }, { signature, signatureLen })) return false;
		p.len = size;
		SendPackets ({ &p });
		LogPrint (eLogDebug, "Streaming: Ping of ", p.len, " bytes sent");
		return true;
	}

	void Stream::Close ()
	{
		LogPrint (eLogDebug, "Streaming: closing stream with sSID=", m_SendStreamID, ", rSID=", m_RecvStreamID,
			", status=", static_cast<int> (m_Status.load ()));
		// Close is a two-step state machine and is re-entered on purpose:
		// Open moves to Closing and recurses so pending data can drain;
		// Closing sends the FIN only once the send queue and the buffer are
		// empty; Reset sends one RESET (unless the peer reset first) and
		// terminates. The Closed and New states have nothing to send and only
		// release the stream. A caller that closes an Open stream while data
		// is still queued therefore gets a deferred FIN, not data after FIN.
		switch (m_Status.load ())
		{
		case eStreamStatusTerminated:
			// A posted close may follow destination shutdown.
			return;
		case eStreamStatusOpen:
			m_Status.store (eStreamStatusClosing);
			Close (); // recursion
			if (m_Status.load () == eStreamStatusClosing) //still closing
				LogPrint (eLogDebug, "Streaming: Trying to send stream data before closing, sSID=", m_SendStreamID);
			break;
		case eStreamStatusReset:
			if (!m_IsResetReceived && m_SendStreamID) SendReset ();
			boost::asio::post (GetService (), std::bind (&Stream::Terminate, shared_from_this (), true));
			break;
		case eStreamStatusClosing:
			if (m_SentPackets.empty () && m_SendBuffer.IsEmpty ()) // nothing to send
			{
				SendClose ();
			}
			break;
		case eStreamStatusClosed:
		case eStreamStatusNew:
			// already closed
			boost::asio::post (GetService (), std::bind (&Stream::Terminate, shared_from_this (), true));
			break;
		default:
			LogPrint (eLogWarning, "Streaming: Unexpected stream status=", static_cast<int> (m_Status.load ()),
				" for sSID=", m_SendStreamID);
		};
	}

	void Stream::SendClose (bool peerClosed)
	{
		if (m_Status.load () == eStreamStatusTerminated) return;
		m_Status.store (eStreamStatusClosed);
		auto fin = CreateClosePacket ();
		if (!fin) return Terminate ();
		SendPackets ({ fin.get () }, m_LocalPort.load (std::memory_order_relaxed));
		if (m_Status.load () != eStreamStatusTerminated)
		{
			m_LocalDestination.RetainFinal (*this, std::move (fin), peerClosed);
			Terminate ();
		}
	}

	std::unique_ptr<Packet> Stream::CreateClosePacket ()
	{
		// Streaming specification, flags 1 and 3. Retries reuse
		// the original signed sequence and carry no application
		// data. Do not copy a received packet's borrowed session.
		auto owner = m_LocalDestination.GetOwner ();
		const auto signing = owner->GetPrivateKeysSnapshot ();
		const auto & keys = *signing;
		const auto & delegation = keys.GetOfflineSignature ();
		const auto offline = keys.IsOfflineSignature ();
		const auto identitySize = offline ? keys.GetPublic ()->GetFullLen () : 0;
		const auto signatureSize = keys.GetSignatureLen ();
		const auto delegationSize = offline ? delegation.size () : 0;
		constexpr size_t header = 22;
		if (!m_SendStreamID || !m_RemoteIdentity.Load () || !m_SequenceNumber || m_SequenceNumber > UINT32_MAX
			|| !signatureSize || !PayloadRoom (header, identitySize, delegationSize, signatureSize))
			return { };

		auto fin = std::make_unique<Packet> ();
		fin->len = header + identitySize + delegationSize + signatureSize;
		auto * bytes = fin->buf;
		memset (bytes, 0, fin->len);
		htobe32buf (bytes, m_SendStreamID);
		htobe32buf (bytes + 4, m_RecvStreamID);
		htobe32buf (bytes + 8, static_cast<uint32_t> (m_SequenceNumber++));
		htobe32buf (bytes + 12, m_LastReceivedSequenceNumber >= 0 ? static_cast<uint32_t> (m_LastReceivedSequenceNumber) : 0);
		uint16_t flags = PACKET_FLAG_CLOSE | PACKET_FLAG_SIGNATURE_INCLUDED;
		if (offline)
		{
			flags |= PACKET_FLAG_OFFLINE_SIGNATURE | PACKET_FLAG_FROM_INCLUDED;
			if (keys.GetPublic ()->ToBuffer (bytes + header, identitySize) != identitySize) return { };
			memcpy (bytes + header + identitySize, delegation.data (), delegationSize);
		}
		htobe16buf (bytes + 18, flags);
		htobe16buf (bytes + 20, static_cast<uint16_t> (fin->len - header));
		if (!keys.SignVerified ({ bytes, fin->len }, { bytes + fin->len - signatureSize, signatureSize })) return { };
		return fin;
	}

	Packet * Stream::CreateResetPacket ()
	{
		if (m_SequenceNumber > UINT32_MAX) return nullptr;
		std::unique_ptr<Packet> pending (m_LocalDestination.NewPacket ());
		auto * p = pending.get ();
		uint8_t * packet = p->GetBuffer ();
		size_t size = 0;
		htobe32buf (packet + size, m_SendStreamID);
		size += 4; // sendStreamID
		htobe32buf (packet + size, m_RecvStreamID);
		size += 4; // receiveStreamID
		htobe32buf (packet + size, static_cast<uint32_t> (m_SequenceNumber++));
		size += 4; // sequenceNum
		htobe32buf (packet + size, m_LastReceivedSequenceNumber >= 0 ? static_cast<uint32_t> (m_LastReceivedSequenceNumber) : 0);
		size += 4; // ack Through
		packet[size] = 0;
		size++; // NACK count
		packet[size] = 0;
		size++; // resend delay
		const auto signing = m_LocalDestination.GetOwner ()->GetPrivateKeysSnapshot ();
		const auto & keys = *signing;
		bool isOfflineSignature = false;
		uint16_t flags = PACKET_FLAG_RESET;
		if (!m_DontSign)
		{
			flags |= PACKET_FLAG_SIGNATURE_INCLUDED;
			isOfflineSignature = keys.IsOfflineSignature ();
			if (isOfflineSignature) flags |= PACKET_FLAG_OFFLINE_SIGNATURE | PACKET_FLAG_FROM_INCLUDED;
		}
		htobe16buf (packet + size, flags);
		size += 2; // flags
		if (m_DontSign)
		{
			memset (packet + size, 0, 2); // no options
			size += 2; // options size
		}
		else
		{
			uint8_t * optionsSize = packet + size; // set options size later
			size += 2; // options size
			if (!PayloadRoom (size, isOfflineSignature ? keys.GetPublic ()->GetFullLen () : 0,
					isOfflineSignature ? keys.GetOfflineSignature ().size () : 0, keys.GetSignatureLen ()))
				return nullptr;
			if (isOfflineSignature)
			{
				size_t identityLen = keys.GetPublic ()->GetFullLen ();
				if (keys.GetPublic ()->ToBuffer (packet + size, identityLen) != identityLen) return nullptr;
				size += identityLen; // from
				const auto & offlineSignature = keys.GetOfflineSignature ();
				memcpy (packet + size, offlineSignature.data (), offlineSignature.size ());
				size += offlineSignature.size (); // offline signature
			}
			size_t signatureLen = keys.GetSignatureLen ();
			uint8_t * signature = packet + size;
			memset (signature, 0, signatureLen);
			size += signatureLen;
			htobe16buf (optionsSize, static_cast<uint16_t> (packet + size - 2 - optionsSize));
			if (!keys.SignVerified ({ packet, size }, { signature, signatureLen })) return nullptr;
		}
		p->len = size;
		return pending.release ();
	}

	void Stream::SendReset ()
	{
		std::unique_ptr<Packet> pending (CreateResetPacket ());
		if (!pending) return;
		boost::asio::post (m_Service,
			[self = weak_from_this (), packet = std::move (pending)] () mutable
			{
				if (auto stream = self.lock ()) stream->SendPacket (std::move (packet));
			});
		LogPrint (eLogDebug, "Streaming: RST sent, sSID=", m_SendStreamID);
	}

	bool Stream::SendResetOnce ()
	{
		if (!m_SendStreamID) return false;
		std::unique_ptr<Packet> pending (CreateResetPacket ());
		if (!pending) return false;
		// Send synchronously and do not retain the packet: a RESET for a
		// connection we never accepted must not enter the resend queue, which
		// would retransmit it and arm timers for a stream nobody owns.
		SendPackets ({ pending.get () });
		m_LocalDestination.DeletePacket (pending.release ());
		LogPrint (eLogDebug, "Streaming: RST sent once, sSID=", m_SendStreamID);
		return true;
	}

	bool Stream::RejectWithReset (Packet * packet)
	{
		if (!packet) return false;
		// Suppress the SYNACK that HandleNextPacket sends for a first SYN:
		// this connection is being refused, not accepted.
		m_Status.store (eStreamStatusReset);
		HandleNextPacket (packet); // consumes the packet
		if (m_Status.load () == eStreamStatusTerminated || !m_SendStreamID) return false;
		return SendResetOnce ();
	}

	void Stream::AbortWithReset ()
	{
		if (m_Status.load () == eStreamStatusTerminated) return;
		m_Status.store (eStreamStatusReset);
		m_IsResetReceived = false;
		SendResetOnce ();
		Terminate (true);
	}

	size_t Stream::ConcatenatePackets (uint8_t * buf, size_t len)
	{
		if (!buf || !len || m_ReceiveQueue.empty ()) return 0;
		size_t pos = 0;
		auto it = m_ReceiveQueue.begin ();
		while (pos < len && it != m_ReceiveQueue.end ())
		{
			Packet * packet = *it;
			size_t l = std::min (packet->GetLength (), len - pos);
			memcpy (buf + pos, packet->GetBuffer (), l);
			pos += l;
			packet->offset += l;
			if (!packet->GetLength ())
			{
				m_LocalDestination.DeletePacket (packet);
				it++;
			}
		}
		m_ReceiveQueue.erase (m_ReceiveQueue.begin (), it);
		return pos;
	}

	bool Stream::SendPacket (std::unique_ptr<Packet> packet)
	{
		if (m_Status.load () == eStreamStatusTerminated) return false;
		if (packet)
		{
			CancelAck ();
			if (!packet->sendTime) packet->sendTime = i2p::util::GetMillisecondsSinceEpoch ();
			// Allocate the ownership node before sending. Publication after
			// transport work must not allocate and strand the packet.
			std::list<Packet *> prepared { packet.get () };
			SendPackets (prepared);
			bool isEmpty = m_SentPackets.empty ();
			m_SentPackets.splice (m_SentPackets.end (), prepared);
			packet.release ();
			if (m_RoutingSession) m_RoutingSession->AdjustNumSentPackets (1);
			if (isEmpty) ScheduleResend ();
			return true;
		}
		else
			return false;
	}

	void Stream::SendPackets (const std::list<Packet *> & packets, std::optional<uint16_t> replyPort)
	{
		// Queued sends can arrive after destination shutdown.
		if (m_Status.load () == eStreamStatusTerminated) return;
		// A fresh signed publication can retire a live route before
		// its end date. Check once per batch, before selecting a path.
		if (CanRunSendTimers () && m_RemoteLeaseSet && m_RemoteLeaseSet->GetIdentity () && !m_RemoteLeaseSet->IsExpired ())
		{
			auto cached = m_LocalDestination.GetOwner ()->FindLeaseSet (
				m_RemoteLeaseSet->GetIdentHash (), m_RequireBlinded, false);
			if (cached && cached != m_RemoteLeaseSet) InstallRemoteLeaseSet (std::move (cached));
		}
		if (!HasCurrentRemoteLeaseSet ())
		{
			CancelRemoteLeaseChange ();
			UpdateCurrentRemoteLease ();
			// A pending blinded lookup still owns the expired record.
			if (!HasCurrentRemoteLeaseSet ()) return;
		}
		if (!m_RoutingSession || m_RoutingSession->IsTerminated ()
			|| !m_RoutingSession->IsReadyToSend ()) // expired and detached or new session sent
		{
			SetRoutingSession (m_LocalDestination.GetOwner ()->GetRoutingSession (
				m_RemoteLeaseSet, true, !m_IsIncoming || m_SequenceNumber > 1));
			if (!m_RoutingSession)
			{
				LogPrint (eLogError, "Streaming: Can't obtain routing session, sSID=", m_SendStreamID);
				Terminate ();
				return;
			}
		}
		if (!m_CurrentOutboundTunnel && m_RoutingSession) // first message to send
		{
			// A shared path can belong to a prior publication. Require
			// the same gateway, tunnel ID and signed lease end date.
			auto routingPath = m_RoutingSession->GetSharedRoutingPath ();
			if (routingPath && routingPath->MatchesLeaseSet (*m_RemoteLeaseSet))
			{
				m_ObservedPath = routingPath;
				m_CurrentOutboundTunnel = routingPath->outboundTunnel;
				m_CurrentRemoteLease = routingPath->remoteLease;
				m_RTT = std::clamp (routingPath->rtt, 1, INITIAL_RTO);
				if (!m_PathLoss && !m_IsIncoming && m_SequenceNumber <= 1
					&& m_LocalDestination.GetOwner ()->ShareEstimates ())
					m_LocalDestination.SeedPath (*this);
			}
		}

		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		if (!m_CurrentRemoteLease || !m_RemoteLeaseSet->ContainsLease (*m_CurrentRemoteLease))
		{
			CancelRemoteLeaseChange ();
			UpdateCurrentRemoteLease (true);
			if (!HasCurrentRemoteLeaseSet () || !m_CurrentRemoteLease) return;
		}
		if (m_IsRemoteLeaseChangeInProgress
			&& (!m_NextRemoteLease || !m_RemoteLeaseSet->ContainsLease (*m_NextRemoteLease)))
			CancelRemoteLeaseChange ();
		if (m_RemoteLeaseChangeTime && m_IsRemoteLeaseChangeInProgress && ts > m_RemoteLeaseChangeTime + INITIAL_RTO)
		{
			LogPrint (eLogDebug, "Streaming: RemoteLease changed, set initial window size");
			m_CurrentRemoteLease = std::move (m_NextRemoteLease);
			CancelRemoteLeaseChange ();
			ResetWindowSize ();
		}
		auto currentRemoteLease = m_CurrentRemoteLease;
		if (!m_IsRemoteLeaseChangeInProgress && m_RemoteLeaseSet && m_CurrentRemoteLease
			&& ts + i2p::data::LEASE_ENDDATE_THRESHOLD >= m_CurrentRemoteLease->endDate)
		{
			auto leases = m_RemoteLeaseSet->GetNonExpiredLeases (false);
			if (leases.size ())
			{
				m_IsRemoteLeaseChangeInProgress = true;
				UpdateCurrentRemoteLease (true);
				if (m_IsRemoteLeaseChangeInProgress) m_NextRemoteLease = m_CurrentRemoteLease;
			}
			else
				UpdateCurrentRemoteLease (true);
		}
		if (!HasCurrentRemoteLeaseSet () || !m_RoutingSession) return;
		if (m_CurrentRemoteLease && m_RemoteLeaseSet->ContainsLease (*m_CurrentRemoteLease))
		{
			bool freshTunnel = false;
			if (!m_CurrentOutboundTunnel)
			{
				const auto pool = m_LocalDestination.GetOwner ()->GetTunnelPool ();
				if (!pool) return ResetRoutingPath ();
				auto leaseRouter = i2p::data::netdb.FindRouter (m_CurrentRemoteLease->tunnelGateway);
				m_CurrentOutboundTunnel = pool->GetNextOutboundTunnel (
					nullptr,
					leaseRouter ? leaseRouter->GetCompatibleTransports (false)
								: (i2p::data::RouterInfo::CompatibleTransports)i2p::data::RouterInfo::eAllTransports);
				freshTunnel = true;
			}
			else if (!m_CurrentOutboundTunnel->IsEstablished ())
			{
				const auto pool = m_LocalDestination.GetOwner ()->GetTunnelPool ();
				if (!pool) return ResetRoutingPath ();
				std::tie (m_CurrentOutboundTunnel, freshTunnel) = pool->GetNewOutboundTunnel (m_CurrentOutboundTunnel);
			}
			if (!m_CurrentOutboundTunnel)
			{
				LogPrint (eLogError, "Streaming: No outbound tunnels in the pool, sSID=", m_SendStreamID);
				ResetRoutingPath ();
				return;
			}
			if (freshTunnel)
			{
				LogPrint (eLogDebug, "Streaming: OutboundTunnel changed, set initial window size");
				ResetWindowSize ();
				// m_TunnelsChangeSequenceNumber = m_SequenceNumber; // should be
				// determined more precisely
			}

			std::vector<i2p::tunnel::TunnelMessageBlock> msgs;
			size_t bytes = 0;
			const auto firstLease = m_CurrentRemoteLease;
			for (const auto & it : packets)
			{
				if (!HasCurrentRemoteLeaseSet ()) return;
				auto msg = m_LocalDestination.CreateDataMessage (it->GetBuffer (), it->GetLength (),
					m_Port.load (std::memory_order_relaxed), !m_RoutingSession->IsRatchets (), it->IsSYN (),
					replyPort.value_or (GetLocalPort ()));
				if (msg) msg = m_RoutingSession->WrapSingleMessage (msg);
				if (!msg)
				{
					LogPrint (eLogWarning, "Streaming: Failed to wrap outbound packet");
					continue;
				}
				msgs.push_back (i2p::tunnel::TunnelMessageBlock { i2p::tunnel::eDeliveryTypeTunnel,
					m_CurrentRemoteLease->tunnelGateway, m_CurrentRemoteLease->tunnelID, msg });
				bytes += it->GetLength ();
				if (m_IsRemoteLeaseChangeInProgress && !m_RemoteLeaseChangeTime)
				{
					// Probe the successor once. Never revert to an
					// expired route for the rest of the batch.
					if (currentRemoteLease && m_RemoteLeaseSet->ContainsLease (*currentRemoteLease))
					{
						m_RemoteLeaseChangeTime = ts;
						m_CurrentRemoteLease = currentRemoteLease;
					}
					else
						CancelRemoteLeaseChange ();
				}
			}
			// Wrapping can cross either the signed deadline or the
			// deadline of a lease used earlier in the batch.
			if (!HasCurrentRemoteLeaseSet () || msgs.empty ()) return;
			if (!m_CurrentOutboundTunnel || !m_CurrentOutboundTunnel->IsEstablished ()
				|| !m_RemoteLeaseSet->ContainsLease (*firstLease) || !m_CurrentRemoteLease
				|| (firstLease != m_CurrentRemoteLease && !m_RemoteLeaseSet->ContainsLease (*m_CurrentRemoteLease)))
				return ResetRoutingPath ();
			m_CurrentOutboundTunnel->SendTunnelDataMsgs (msgs);
			m_NumSentBytes.fetch_add (bytes, std::memory_order_relaxed);
		}
		else
		{
			LogPrint (eLogWarning, "Streaming: Remote lease is not available, sSID=", m_SendStreamID);
			ResetRoutingPath ();
		}
	}

	void Stream::SendUpdatedLeaseSet ()
	{
		if (m_RoutingSession && !m_RoutingSession->IsTerminated ())
		{
			if (m_RoutingSession->IsLeaseSetNonConfirmed ())
			{
				auto ts = i2p::util::GetMillisecondsSinceEpoch ();
				if (ts > m_RoutingSession->GetLeaseSetSubmissionTime () + i2p::garlic::LEASESET_CONFIRMATION_TIMEOUT)
				{
					// LeaseSet was not confirmed, should try other tunnels
					LogPrint (eLogWarning, "Streaming: LeaseSet was not confirmed in ",
						i2p::garlic::LEASESET_CONFIRMATION_TIMEOUT, " milliseconds. Trying to resubmit");
					ResetRoutingPath ();
					SendQuickAck ();
				}
			}
			else if (m_RoutingSession->IsLeaseSetUpdated ())
			{
				LogPrint (eLogDebug, "Streaming: sending updated LeaseSet");
				SendQuickAck ();
			}
		}
		else
			SendQuickAck ();
	}

	void Stream::ScheduleSend ()
	{
		if (CanRunSendTimers ())
		{
			m_SendTimer.cancel ();
			uint64_t interval = SEND_INTERVAL + m_LocalDestination.GetRandom () % SEND_INTERVAL_VARIANCE;
			if (interval < m_PacingTime) interval = m_PacingTime;
			m_SendTimer.expires_after (std::chrono::microseconds (interval));
			m_SendTimer.async_wait (std::bind (&Stream::HandleSendTimer, shared_from_this (), std::placeholders::_1));
		}
	}

	void Stream::HandleSendTimer (const boost::system::error_code & ecode)
	{
		if (!ecode && CanRunSendTimers ())
		{
			auto ts = i2p::util::GetMillisecondsSinceEpoch ();
			if (m_LastSendTime && ts * 1000 > m_LastSendTime * 1000 + m_PacingTime)
			{
				if (m_PacingTime)
				{
					if (m_RoutingSession)
					{
						uint64_t lastSendTime = m_RoutingSession->LastSendTime ();
						if (lastSendTime)
						{
							auto numPackets
								= std::lldiv (m_PacingTimeRem + ts * 1000 - lastSendTime * 1000, m_PacingTime);
							m_NumPacketsToSend = static_cast<int> (numPackets.quot);
							m_PacingTimeRem = numPackets.rem;
						}
						else
						{
							auto numPackets
								= std::lldiv (m_PacingTimeRem + ts * 1000 - m_LastSendTime * 1000, m_PacingTime);
							m_NumPacketsToSend = static_cast<int> (numPackets.quot);
							m_PacingTimeRem = numPackets.rem;
						}
					}
				}
				else
				{
					LogPrint (eLogError, "Streaming: pacing time is zero");
					m_NumPacketsToSend = 1;
					m_PacingTimeRem = 0;
				}
				m_IsSendTime = true;
				if (m_NumPacketsToSend && m_WindowIncCounter
					&& (m_WindowSize < m_MaxWindowSize || m_WindowDropTargetSize) && !m_SendBuffer.IsEmpty ()
					&& m_PacingTime > m_MinPacingTime)
				{
					float winSize = m_WindowSize;
					if (m_WindowDropTargetSize) winSize = m_WindowDropTargetSize;
					float maxWinSize = m_MaxWindowSize;
					if (m_LastWindowIncTime)
						maxWinSize = static_cast<float> (
							(ts - m_LastWindowIncTime) / (m_RTT / MAX_WINDOW_SIZE_INC_PER_RTT) + winSize);

					int windowIncCounter = std::min (m_NumPacketsToSend, m_WindowIncCounter);
					if (m_WindowDropTargetSize)
					{
						if (m_LastWindowDropSize && (m_LastWindowDropSize >= m_WindowDropTargetSize))
							m_WindowDropTargetSize += static_cast<float> (windowIncCounter
								* (1
									- (1
										/ ((m_LastWindowDropSize + PREV_SPEED_KEEP_TIME_COEFF)
											/ m_WindowDropTargetSize)))); // some magic here
						else if (m_LastWindowDropSize && (m_LastWindowDropSize < m_WindowDropTargetSize))
							m_WindowDropTargetSize += static_cast<float> (windowIncCounter
								* ((m_WindowDropTargetSize - (m_LastWindowDropSize - PREV_SPEED_KEEP_TIME_COEFF)))
								/ m_WindowDropTargetSize); // some magic here
						else
							m_WindowDropTargetSize += static_cast<float> (windowIncCounter
								* ((m_WindowDropTargetSize - (1 - PREV_SPEED_KEEP_TIME_COEFF))
									/ m_WindowDropTargetSize));
						if (m_WindowDropTargetSize > m_MaxWindowSize) m_WindowDropTargetSize = m_MaxWindowSize;
						m_WindowIncCounter -= windowIncCounter;
						if (m_WindowDropTargetSize >= maxWinSize)
						{
							m_WindowDropTargetSize = maxWinSize;
						}
					}
					else
					{
						if (m_LastWindowDropSize && (m_LastWindowDropSize >= m_WindowSize))
							m_WindowSize += static_cast<float> (windowIncCounter
								* (1
									- (1
										/ ((m_LastWindowDropSize + PREV_SPEED_KEEP_TIME_COEFF)
											/ m_WindowSize)))); // some magic here
						else if (m_LastWindowDropSize && (m_LastWindowDropSize < m_WindowSize))
							m_WindowSize += static_cast<float> (windowIncCounter
								* ((m_WindowSize - (m_LastWindowDropSize - PREV_SPEED_KEEP_TIME_COEFF))
									/ m_WindowSize)); // some magic here
						else
							m_WindowSize += static_cast<float> (
								windowIncCounter * ((m_WindowSize - (1 - PREV_SPEED_KEEP_TIME_COEFF)) / m_WindowSize));
						if (m_WindowSize > m_MaxWindowSize) m_WindowSize = m_MaxWindowSize;
						m_WindowIncCounter -= windowIncCounter;
						if (m_WindowSize >= maxWinSize)
						{
							m_WindowSize = maxWinSize;
						}
					}
					UpdatePacingTime ();
				}
				m_LastWindowIncTime = ts;
				if (m_IsNAcked || m_IsResendNeeded || m_IsClientChoked || m_IsClientChoked2) // resend packets
					ResendPacket ();
				else if (m_WindowSize > int (m_SentPackets.size ())) // send packets
					SendBuffer ();
			}
			else // pass
				ScheduleSend ();
		}
	}

	void Stream::ScheduleResend ()
	{
		if (!CanRunSendTimers () || m_SentPackets.empty ()) return;
		const auto generation = ++m_ResendGeneration;
		m_RTO = std::clamp (m_RTO, MIN_RTO, INITIAL_RTO);
		m_ResendTimer.expires_after (std::chrono::milliseconds (m_RTO));
		m_ResendTimer.async_wait ([weak = weak_from_this (), generation] (const boost::system::error_code & ec)
			{
				if (auto self = weak.lock ()) self->HandleResendTimer (ec, generation);
			});
	}

	void Stream::HandleResendTimer (const boost::system::error_code & ecode, uint64_t generation)
	{
		if (ecode || generation != m_ResendGeneration || !CanRunSendTimers () || m_SentPackets.empty ()) return;
		m_IsSendTime = true;
		m_SendTimer.cancel (); // if no ack's in RTO, disable fast retransmit
		m_IsTimeOutResend = true;
		m_IsNAcked = false;
		m_IsResendNeeded = false;
		m_NumPacketsToSend = 1;
		ResendPacket (); // send one packet per RTO, waiting for ack
	}

	bool Stream::IsInitialSynPending () const
	{
		// Once the peer ACKs our SYN it may stay idle. A later
		// packet also proves progress across a gap at sequence 1.
		return m_LastReceivedSequenceNumber == 0 && m_SequenceNumber == 1 && m_SavedPackets.empty ()
			&& m_SentPackets.size () == 1 && !m_SentPackets.front ()->GetSeqn () && m_SentPackets.front ()->IsSYN ();
	}

	void Stream::ResendPacket ()
	{
		if (!CanRunSendTimers () || m_SentPackets.empty ()) return;
		// Retransmission timer. Only packets older than the current RTO are
		// collected, and one iteration sends at most m_NumPacketsToSend so a
		// single tick cannot flush the whole send queue. A packet resent
		// within 3xRTO is marked resent so ProcessAck() excludes it from the
		// RTT sample (the retransmission has an ambiguous round trip). The
		// attempt counter is bounded by m_MaxNumResendAttempts, and an
		// unacknowledged SYNACK is abandoned earlier because the peer never
		// confirmed the reverse path. check for resend attempts
		if (m_IsIncoming && IsInitialSynPending () && m_NumResendAttempts > 0
			&& (!m_RoutingSession || !m_RoutingSession->HasSharedRoutingPath ())) // ack not received
		{
			LogPrint (eLogWarning, "Streaming: SYNACK packet was not ACKed after ", m_NumResendAttempts,
				" attempts, terminate, rSID=", m_RecvStreamID, ", sSID=", m_SendStreamID);
			m_Status.store (eStreamStatusReset);
			Close ();
			return;
		}
		if (m_NumResendAttempts >= m_MaxNumResendAttempts)
		{
			LogPrint (eLogWarning, "Streaming: packet was not ACKed after ", m_MaxNumResendAttempts,
				" attempts, terminate, rSID=", m_RecvStreamID, ", sSID=", m_SendStreamID);
			m_Status.store (eStreamStatusReset);
			Close ();
			return;
		}

		const auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		const auto timeout = static_cast<uint64_t> (m_RTO);
		std::list<Packet *> packets;
		const auto & candidates = m_IsNAcked && !m_IsClientChoked && !m_IsClientChoked2
			? m_NACKedPackets : m_SentPackets;
		for (auto * candidate : candidates)
		{
			if (static_cast<int> (packets.size ()) >= m_NumPacketsToSend) break;
			if (ts < candidate->sendTime || ts - candidate->sendTime < timeout) continue;
			packets.emplace_back (candidate);
		}

		// select tunnels if necessary and send
		if (packets.size () > 0 && m_IsSendTime)
		{
			for (auto * sent : packets)
			{
				sent->resent = ts - sent->sendTime < 3 * timeout;
				sent->sendTime = ts;
				if (m_IsClientChoked2 && sent->GetSeqn () == m_DropWindowDelaySequenceNumber)
					m_IsClientChoked2 = false;
			}
			m_PathLoss = true;
			m_LocalDestination.ForgetPath (*this);
			if (m_IsNAcked || m_IsTimeOutResend) ++m_NumResendAttempts;
			if (m_NumResendAttempts == 1 && m_RTO != INITIAL_RTO)
			{
				// loss-based CC
				if (!m_IsWinDropped && LOSS_BASED_CONTROL_ENABLED && !m_IsClientChoked)
				{
					LogPrint (eLogDebug, "Streaming: Packet loss, reduce window size");
					if (m_WindowDropTargetSize)
						m_LastWindowDropSize = m_WindowDropTargetSize;
					else
						m_LastWindowDropSize = m_WindowSize;
					m_WindowDropTargetSize = static_cast<float> (m_LastWindowDropSize * 0.5); // -50% to drain queue
					if (m_WindowDropTargetSize < MIN_WINDOW_SIZE) m_WindowDropTargetSize = MIN_WINDOW_SIZE;
					m_WindowIncCounter = 0; // disable window growth
					m_DropWindowDelaySequenceNumber = m_SequenceNumber + static_cast<uint64_t> (m_WindowDropTargetSize);
					m_IsFirstACK = true; // ignore first RTT sample
					m_IsWinDropped = true; // don't drop window twice
					UpdatePacingTime ();
				}
			}
			else if (m_IsTimeOutResend && m_NumResendAttempts > 1)
			{
				// Repeated timeouts mean the selected path is probably dead, not
				// merely lossy. Reset the RTO and window bookkeeping, drop the
				// shared routing path, and on successive attempts alternate
				// between choosing another outbound tunnel and choosing another
				// remote lease, so both halves of the path get a chance to change
				// instead of retrying one dead hop forever.
				m_RTO = INITIAL_RTO; // drop RTO to initial upon tunnels pair change
				m_WindowDropTargetSize = std::min<float> (INITIAL_WINDOW_SIZE, m_MaxWindowSize);
				m_LastWindowDropSize = 0;
				m_WindowIncCounter = 0;
				m_IsWinDropped = true;
				m_IsFirstRttSample = true;
				m_DropWindowDelaySequenceNumber = 0;
				m_IsFirstACK = true;
				m_LastACKRecieveTime = 0;
				m_ACKRecieveInterval = m_AckDelay;
				UpdatePacingTime ();
				RetireSharedPath ();
				if (m_NumResendAttempts & 1)
				{
					// pick another outbound tunnel
					const auto pool = m_LocalDestination.GetOwner ()->GetTunnelPool ();
					m_CurrentOutboundTunnel = pool ? pool->GetNextOutboundTunnel (m_CurrentOutboundTunnel) : nullptr;
					LogPrint (eLogWarning, "Streaming: Resend #", m_NumResendAttempts,
						", another outbound tunnel has been selected for stream with sSID=", m_SendStreamID);
				}
				else
				{
					CancelRemoteLeaseChange ();
					UpdateCurrentRemoteLease (); // pick another lease
					LogPrint (eLogWarning, "Streaming: Resend #", m_NumResendAttempts,
						", another remote lease has been selected for stream with rSID=", m_RecvStreamID,
						", sSID=", m_SendStreamID);
				}
			}
			SendPackets (packets);
			m_LastSendTime = ts;
			if (m_RoutingSession) m_RoutingSession->SetLastSendTime (ts);
			m_IsSendTime = false;
		}
		else if (!m_IsClientChoked && !m_IsClientChoked2)
			SendBuffer ();
		m_IsSendTime = false;
		if (m_IsTimeOutResend)
			ScheduleResend ();
		else if (m_IsNAcked || m_IsResendNeeded || m_IsClientChoked || m_IsClientChoked2)
			ScheduleSend ();
	}

	void Stream::CancelAck ()
	{
		++m_ImmediateAckGeneration;
		++m_AckGeneration;
		m_IsAckSendScheduled = false;
		m_AckSendTimer.cancel ();
	}

	void Stream::ScheduleDelayedAck ()
	{
		// Preserve a pacing deadline set by SendQuickAck.
		if (!m_IsAckSendScheduled)
			ScheduleAck (static_cast<int> (std::min<double> (m_RTT / 10, m_AckDelay)));
	}

	void Stream::ScheduleAck (int timeout)
	{
		ArmAck (std::chrono::milliseconds (std::max (timeout, MIN_SEND_ACK_TIMEOUT)));
	}

	void Stream::ArmAck (std::chrono::milliseconds timeout)
	{
		if (!CanRunSendTimers ()) return;
		// Changing the expiry cancels a pending wait. A success that was
		// already queued must not consume the replacement's retry budget.
		const auto generation = ++m_AckGeneration;
		m_IsAckSendScheduled = false;
		m_AckSendTimer.expires_after (timeout);
		m_AckSendTimer.async_wait ([weak = weak_from_this (), generation] (const boost::system::error_code & ec)
			{
				if (auto self = weak.lock ()) self->HandleAckSendTimer (ec, generation);
			});
		m_IsAckSendScheduled = true;
	}

	void Stream::HandleAckSendTimer (const boost::system::error_code & ecode, uint64_t generation)
	{
		if (generation != m_AckGeneration || !CanRunSendTimers () || !m_IsAckSendScheduled) return;
		m_IsAckSendScheduled = false;
		if (ecode) return;
		if (m_LastReceivedSequenceNumber < 0)
		{
			LogPrint (eLogWarning, "Streaming: SYN timeout after a follow-on packet");
			m_Status.store (eStreamStatusReset);
			Close ();
			return;
		}
		if (m_Status.load () != eStreamStatusOpen) return;
		if (m_RoutingSession && m_RoutingSession->IsLeaseSetNonConfirmed ())
		{
			const auto ts = i2p::util::GetMillisecondsSinceEpoch ();
			if (ts > m_RoutingSession->GetLeaseSetSubmissionTime () + i2p::garlic::LEASESET_CONFIRMATION_TIMEOUT)
				ResetRoutingPath ();
		}
		// A later packet proves progress even if sequence 1 was lost.
		// Report the hole through NACKs and preserve the receive queue.
		if (IsInitialSynPending ())
		{
			if (m_NumResendAttempts >= std::min (2, m_MaxNumResendAttempts))
			{
				m_Status.store (eStreamStatusReset);
				Close ();
				return;
			}
			++m_NumResendAttempts;
			ScheduleAck (INITIAL_RTO);
		}
		SendQuickAck ();
	}

	void Stream::SetRoutingSession (std::shared_ptr<i2p::garlic::GarlicRoutingSession> session)
	{
		if (session == m_RoutingSession) return;
		// Transfer this stream's outstanding window exactly once when
		// the peer changes keys or a detached session is replaced.
		const int pending = static_cast<int> (m_SentPackets.size ());
		if (pending && m_RoutingSession) m_RoutingSession->AdjustNumSentPackets (-pending);
		m_ObservedPath.reset ();
		m_RoutingSession = std::move (session);
		if (pending && m_RoutingSession) m_RoutingSession->AdjustNumSentPackets (pending);
	}

	bool Stream::HasCurrentRemoteLeaseSet ()
	{
		if (!m_RemoteLeaseSet) return false;
		if (m_RemoteLeaseSet->IsValid () && !m_RemoteLeaseSet->IsExpired ()
			&& m_LocalDestination.GetOwner ()->IsLeaseSetAuthorized (*m_RemoteLeaseSet)) return true;
		// Expiry or revocation also retires a shared route and any
		// outstanding lease handover. Keep the signed publication as
		// a constraint on refresh, never as delivery authority.
		ResetRoutingPath ();
		SetRoutingSession (nullptr);
		return false;
	}

	bool Stream::InstallRemoteLeaseSet (std::shared_ptr<const i2p::data::LeaseSet> leaseSet,
		const i2p::data::BlindedRenewal * renewal)
	{
		const auto owner = m_LocalDestination.GetOwner ();
		if (!i2p::client::CanUsePeerLeaseSet (*owner, m_RemoteLeaseSet.get (), leaseSet.get (), renewal)
			|| !HasPeerRoute (leaseSet)) return false;
		const auto peer = m_RemoteIdentity.Load ();
		if (peer && leaseSet->GetIdentHash () != peer->GetIdentHash ()) return false;
		const bool blinded = i2p::client::NeedsBlindedRefresh (leaseSet.get (), leaseSet->GetIdentHash ());
		if (m_RequireBlinded && !blinded) return false;
		if (m_RemoteLeaseSet && m_RemoteLeaseSet != leaseSet)
		{
			ResetRoutingPath ();
			SetRoutingSession (nullptr);
		}
		// Keep the signed stream delegation across route changes.
		// A cache hit also supersedes any pending lookup.
		m_RemoteLeaseSet = std::move (leaseSet);
		m_RequireBlinded = blinded;
		m_IsRequestingLeaseSet = false;
		return true;
	}

	void Stream::RequestRemoteLeaseSet ()
	{
		const auto peer = m_RemoteIdentity.Load ();
		if (!peer || m_IsRequestingLeaseSet || !CanRunSendTimers ()) return;
		auto owner = m_LocalDestination.GetOwner ();
		const auto generation = ++m_LeaseSetRequestGeneration;
		const auto complete = [weak = weak_from_this (), generation] (std::shared_ptr<i2p::data::LeaseSet> ls,
			const i2p::data::BlindedRenewal * renewal)
		{
			if (auto stream = weak.lock ()) stream->HandleRemoteLeaseSet (generation, std::move (ls), renewal);
		};
		m_IsRequestingLeaseSet = true;
		auto rollback = i2p::modern::ScopeExit ([this, generation]
			{
				if (generation == m_LeaseSetRequestGeneration) m_IsRequestingLeaseSet = false;
			});
		if ((m_RequireBlinded && !m_RemoteLeaseSet)
			|| !i2p::client::RefreshPeerLeaseSet (*owner, peer->GetIdentHash (), m_RemoteLeaseSet, complete))
			complete (nullptr, nullptr);
		rollback.dismiss ();
	}

	void Stream::HandleRemoteLeaseSet (uint64_t generation, std::shared_ptr<i2p::data::LeaseSet> leaseSet,
		const i2p::data::BlindedRenewal * renewal)
	{
		// A refused request can also post a null completion. Ignore
		// that second notification and any result after replacement.
		if (generation != m_LeaseSetRequestGeneration || !std::exchange (m_IsRequestingLeaseSet, false)
			|| !CanRunSendTimers ())
			return;
		// A handover can start while the old lease is still within its
		// clock margin. Accept a newer reply immediately, but resume
		// the send queue only if it was waiting for a usable route.
		const auto owner = m_LocalDestination.GetOwner ();
		const bool routed = IsRoutableLeaseSet (*owner, m_RemoteLeaseSet);
		const auto peer = m_RemoteIdentity.Load ();
		if (peer)
		{
			if (leaseSet && leaseSet != m_RemoteLeaseSet) InstallRemoteLeaseSet (std::move (leaseSet), renewal);
			auto cached = owner->FindLeaseSet (peer->GetIdentHash (), m_RequireBlinded, false);
			if (cached && cached != m_RemoteLeaseSet) InstallRemoteLeaseSet (std::move (cached));
		}
		if (IsRoutableLeaseSet (*owner, m_RemoteLeaseSet))
		{
			if (!routed) ResumeSend ();
			return;
		}
		m_Status.store (eStreamStatusClosed);
		AsyncClose ();
	}

	void Stream::ResumeSend ()
	{
		if (!CanRunSendTimers ()) return;
		// The initial SYN or SYNACK is already signed and retained
		// when its first route arrives. SendBuffer alone would wait
		// for a retransmission timeout or send later data first.
		if (!GetNumSentBytes () && m_SentPackets.size () == 1 && m_SentPackets.front ()->IsSYN ())
		{
			UpdateCurrentRemoteLease ();
			if (!HasCurrentRemoteLeaseSet () || !m_RoutingSession) return;
			auto * syn = m_SentPackets.front ();
			SendPackets ({ syn });
			if (!GetNumSentBytes ()) return;
			syn->sendTime = m_LastSendTime = i2p::util::GetMillisecondsSinceEpoch ();
			if (m_RoutingSession) m_RoutingSession->SetLastSendTime (m_LastSendTime);
			m_NumResendAttempts = 0;
			m_IsTimeOutResend = false;
			m_IsSendTime = false;
			ScheduleResend ();
		}
		SendBuffer ();
	}

	void Stream::UpdateCurrentRemoteLease (bool expired)
	{
		bool isLeaseChanged = true;
		auto remoteIdentity = m_RemoteIdentity.Load ();
		if (!HasCurrentRemoteLeaseSet ())
		{
			if (!remoteIdentity)
			{
				m_Status.store (eStreamStatusClosed);
				AsyncClose ();
				return;
			}
			if (!InstallRemoteLeaseSet (m_LocalDestination.GetOwner ()->FindLeaseSet (
					remoteIdentity->GetIdentHash (), m_RequireBlinded, CanRunSendTimers ())))
				return RequestRemoteLeaseSet ();
		}
		if (HasCurrentRemoteLeaseSet ())
		{
			if (!m_RoutingSession)
				SetRoutingSession (m_LocalDestination.GetOwner ()->GetRoutingSession (m_RemoteLeaseSet, true));
			auto leases = m_RemoteLeaseSet->GetNonExpiredLeases (false); // try without threshold first
			if (leases.empty ())
			{
				expired = false;
				leases = m_RemoteLeaseSet->GetNonExpiredLeases (true); // then with threshold
				RequestRemoteLeaseSet ();
			}
			if (!leases.empty ())
			{
				bool updated = false;
				if (expired && m_CurrentRemoteLease)
				{
					for (const auto & it : leases)
						if ((it->tunnelGateway == m_CurrentRemoteLease->tunnelGateway)
							&& (it->tunnelID != m_CurrentRemoteLease->tunnelID))
						{
							m_CurrentRemoteLease = it;
							updated = true;
							break;
						}
				}
				if (!updated)
				{
					uint32_t i = m_LocalDestination.GetRandom () % leases.size ();
					if (m_CurrentRemoteLease && leases[i]->tunnelID == m_CurrentRemoteLease->tunnelID)
					{
						// make sure we don't select previous
						if (leases.size () > 1)
							i = (i + 1) % leases.size (); // if so, pick next
						else
							isLeaseChanged = false;
					}
					m_CurrentRemoteLease = leases[i];
				}
			}
			else
			{
				LogPrint (eLogWarning, "Streaming: All remote leases are expired");
				ResetRoutingPath ();
				return;
			}
		}
		else
			return;
		if (isLeaseChanged && !m_IsRemoteLeaseChangeInProgress)
		{
			LogPrint (eLogDebug, "Streaming: RemoteLease changed, set initial window size");
			ResetWindowSize ();
		}
	}

	void StreamingDestination::RecordPath (const Stream & stream)
	{
		auto remoteIdentity = stream.m_RemoteIdentity.Load ();
		if (!remoteIdentity || !stream.m_CurrentOutboundTunnel || !stream.m_CurrentRemoteLease) return;
		const auto & key = remoteIdentity->GetIdentHash ();
		const auto now = PathEstimate::Clock::now ();
		if (m_PathEstimates.size () >= 128 && !m_PathEstimates.contains (key))
		{
			std::erase_if (m_PathEstimates, [now] (const auto & item) { return !item.second.Fresh (now); });
			if (m_PathEstimates.size () >= 128) return;
		}
		auto & hint = m_PathEstimates[key];
		if (hint.tunnel.lock () != stream.m_CurrentOutboundTunnel || hint.lease.lock () != stream.m_CurrentRemoteLease)
			hint = { };
		hint.tunnel = stream.m_CurrentOutboundTunnel;
		hint.lease = stream.m_CurrentRemoteLease;
		hint.Observe (stream.GetRTT (), static_cast<int> (std::min<double> (stream.m_Jitter, INITIAL_RTT)),
			stream.GetWindowSize (), now);
	}

	void StreamingDestination::SeedPath (Stream & stream)
	{
		auto remoteIdentity = stream.m_RemoteIdentity.Load ();
		if (!remoteIdentity || !stream.m_CurrentOutboundTunnel || !stream.m_CurrentRemoteLease) return;
		auto it = m_PathEstimates.find (remoteIdentity->GetIdentHash ());
		if (it == m_PathEstimates.end ()) return;
		const auto & hint = it->second;
		if (!hint.Fresh (PathEstimate::Clock::now ()) || hint.tunnel.lock () != stream.m_CurrentOutboundTunnel
			|| hint.lease.lock () != stream.m_CurrentRemoteLease)
		{
			m_PathEstimates.erase (it);
			return;
		}
		stream.m_RTT = hint.rtt;
		stream.m_Jitter = hint.deviation;
		stream.m_WindowSize = std::min (stream.m_MaxWindowSize, static_cast<float> (hint.window));
		stream.m_RTO = std::clamp (hint.rtt + 4 * hint.deviation, INITIAL_RTT, INITIAL_RTO);
	}

	void StreamingDestination::ForgetPath (const Stream & stream)
	{
		auto remoteIdentity = stream.m_RemoteIdentity.Load ();
		if (!remoteIdentity) return;
		auto it = m_PathEstimates.find (remoteIdentity->GetIdentHash ());
		if (it != m_PathEstimates.end () && it->second.tunnel.lock () == stream.m_CurrentOutboundTunnel
			&& it->second.lease.lock () == stream.m_CurrentRemoteLease)
			m_PathEstimates.erase (it);
	}

	void Stream::ResetRoutingPath ()
	{
		CancelRemoteLeaseChange ();
		m_LocalDestination.ForgetPath (*this);
		m_PathLoss = true;
		m_CurrentOutboundTunnel = nullptr;
		m_CurrentRemoteLease = nullptr;
		m_RTT = INITIAL_RTT;
		m_RTO = INITIAL_RTO;
		RetireSharedPath ();
	}

	void Stream::RetireSharedPath ()
	{
		if (m_RoutingSession) m_RoutingSession->ClearSharedRoutingPath (m_ObservedPath.lock ());
		m_ObservedPath.reset ();
	}

	void Stream::LimitJavaWindow ()
	{
		m_MaxWindowSize = std::min (64.0f, m_MaxWindowSize);
		m_WindowSize = std::min (m_WindowSize, m_MaxWindowSize);
		m_WindowDropTargetSize = std::min (m_WindowDropTargetSize, m_MaxWindowSize);
	}

	void Stream::UpdatePacingTime ()
	{
		double rtt = m_MinRTT;
		if (m_IsWinDropped) rtt = m_SlowRTT;
		if (m_WindowDropTargetSize)
			m_PacingTime = static_cast<uint64_t> (std::round (rtt * 1000 / m_WindowDropTargetSize));
		else
			m_PacingTime = static_cast<uint64_t> (std::round (rtt * 1000 / m_WindowSize));
		m_PacingTime = std::max ({ uint64_t { 1 }, m_MinPacingTime, m_PacingTime });
	}

	void Stream::ProcessWindowDrop ()
	{
		if (m_WindowDropTargetSize)
		{
			m_LastWindowDropSize
				= static_cast<float> (m_WindowDropTargetSize * ((m_MinRTT + m_Jitter * 6) / m_SlowRTT));
			m_WindowDropTargetSize = static_cast<float> (
				m_LastWindowDropSize * m_MinRTT / m_SlowRTT); // we start send faster when rtt will decrease
		}
		else
		{
			m_LastWindowDropSize = static_cast<float> (m_WindowSize * ((m_MinRTT + m_Jitter * 6) / m_SlowRTT));
			m_WindowDropTargetSize = static_cast<float> (
				m_WindowSize * m_MinRTT / m_SlowRTT); // we start send faster when rtt will decrease
		}
		m_WindowDropTargetSize = std::clamp<float> (m_WindowDropTargetSize, MIN_WINDOW_SIZE, m_MaxWindowSize);
		m_WindowIncCounter = 0; // disable window growth
		m_DropWindowDelaySequenceNumber = m_SequenceNumber + static_cast<uint64_t> (m_WindowDropTargetSize);
		m_IsFirstACK = true; // ignore first RTT sample
		m_IsWinDropped = true; // don't drop window twice
		UpdatePacingTime ();
	}

	void Stream::ResetWindowSize ()
	{
		m_RTO = INITIAL_RTO;
		const auto initial = std::min<float> (INITIAL_WINDOW_SIZE, m_MaxWindowSize);
		if (!m_IsClientChoked)
		{
			if (m_WindowSize > initial)
			{
				m_WindowDropTargetSize = initial;
				m_IsWinDropped = true;
			}
			else
				m_WindowSize = initial;
		}
		m_LastWindowDropSize = 0;
		m_IsFirstRttSample = true;
		m_IsFirstACK = true;
		m_WindowIncCounter = 0; // disable window growth
		m_DropWindowDelaySequenceNumber = m_SequenceNumber + static_cast<uint64_t> (initial) - m_SentPackets.size ();
		m_IsWinDropped = true; // don't drop window twice
		UpdatePacingTime ();
	}

	void Stream::CancelRemoteLeaseChange ()
	{
		m_NextRemoteLease.reset ();
		m_RemoteLeaseChangeTime = 0;
		m_IsRemoteLeaseChangeInProgress = false;
	}

	bool SyncAcceptState::Deliver (std::shared_ptr<Stream> stream)
	{
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			if (m_Cancelled) return false;
			m_Stream = std::move (stream);
			m_Completed = true;
		}
		m_Changed.notify_all ();
		return true;
	}

	bool SyncAcceptState::Cancel ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (m_Completed) return false;
		m_Cancelled = true;
		return true;
	}

	bool SyncAcceptState::Wait (int timeout)
	{
		std::unique_lock<std::mutex> lock (m_Mutex);
		auto ready = [this] () { return m_Completed; };
		// A zero timeout waits indefinitely, a positive one bounds the wait
		// and a negative one returns immediately, matching the previous
		// helper.
		if (timeout != 0) return m_Changed.wait_for (lock, std::chrono::seconds (timeout), ready);
		m_Changed.wait (lock, ready);
		return true;
	}

	std::shared_ptr<Stream> SyncAcceptState::GetStream () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_Stream;
	}

	size_t StreamingDestination::CountActiveStreamsLocked () const
	{
		auto active = [] (const Stream & stream)
		{
			const auto status = stream.GetStatus ();
			return status == eStreamStatusNew || status == eStreamStatusOpen;
		};
		size_t count = 0;
		for (const auto & item : m_IncomingStreams)
			if (item.second && active (*item.second)) ++count;
		for (const auto & item : m_Streams)
			if (item.second && !item.second->IsIncoming () && active (*item.second)) ++count;
		return count;
	}

	bool StreamingDestination::WithinConcurrentStreamLimitLocked () const
	{
		if (!m_Owner) return true;
		const int max = m_Owner->GetStreamingMaxConcurrentStreams ();
		if (max <= 0) return true;
		return CountActiveStreamsLocked () < static_cast<size_t> (max);
	}

	bool StreamingDestination::NoteThrottleRejection (
		const i2p::data::Tag<32> & peer, uint32_t retryAfter, uint64_t now)
	{
		if (!m_Owner || !retryAfter) return false;
		// Java's DROP_OVER_LIMIT consults each ConnThrottler's per-peer
		// count. Total-only limits never trigger the per-peer drop.
		if (m_Owner->GetStreamingMaxConnsPerMinute () <= 0 && m_Owner->GetStreamingMaxConnsPerHour () <= 0
			&& m_Owner->GetStreamingMaxConnsPerDay () <= 0)
			return false;
		auto it = m_OverLimitPeers.find (peer);
		if (it != m_OverLimitPeers.end ()
			&& (now < it->second.start || now >= it->second.start + it->second.windowSeconds
				|| it->second.windowSeconds != retryAfter))
			it = m_OverLimitPeers.erase (it);
		if (it == m_OverLimitPeers.end ())
		{
			if (m_OverLimitPeers.size () >= MAX_OVER_LIMIT_PEERS) return false;
			ThrottleRejectionWindow window;
			window.count = 1;
			window.start = now;
			window.windowSeconds = retryAfter;
			m_OverLimitPeers.emplace (peer, window);
			return false;
		}
		++it->second.count;
		return it->second.count > MAX_OVER_LIMIT_REJECTION_RESPONSES;
	}

	StreamingDestination::EffectiveRejectionPolicy StreamingDestination::GetEffectiveRejectionPolicy () const
	{
		std::lock_guard lock (m_AcceptorMutex);
		EffectiveRejectionPolicy policy;
		if (m_HTTPRejection)
		{
			policy.httpEnabled = true;
			policy.httpConfig = m_HTTPConfig;
			policy.allow = m_HTTPRejection;
		}
		else if (!m_RejectionActionOverride && m_DestinationRejectionPolicy.http)
		{
			policy.httpEnabled = true;
			policy.httpConfig = m_DestinationRejectionPolicy.httpConfig;
		}
		policy.destinationAction = m_DestinationRejectionPolicy.action;
		policy.destinationActionConfigured = m_DestinationRejectionPolicy.actionConfigured;
		if (m_RejectionActionOverride)
		{
			policy.action = m_RejectionAction;
			policy.actionOverride = true;
		}
		else
			policy.action = policy.destinationAction;
		return policy;
	}

	void StreamingDestination::SetRejectionAction (StreamAdmission action)
	{
		std::lock_guard lock (m_AcceptorMutex);
		m_RejectionAction = action;
		m_RejectionActionOverride = true;
	}

	void StreamingDestination::ResetRejectionAction ()
	{
		std::lock_guard lock (m_AcceptorMutex);
		m_RejectionActionOverride = false;
		m_RejectionAction = m_DestinationRejectionPolicy.action;
	}

	StreamAdmission StreamingDestination::GetRejectionAction () const
	{
		std::lock_guard lock (m_AcceptorMutex);
		return m_RejectionActionOverride ? m_RejectionAction : m_DestinationRejectionPolicy.action;
	}

	void StreamingDestination::SetAccessPolicy (std::shared_ptr<const StreamingAccessPolicy> policy)
	{
		std::lock_guard lock (m_AcceptorMutex);
		m_AccessPolicy = std::move (policy);
	}

	void StreamingDestination::ResetAccessPolicy ()
	{
		std::lock_guard lock (m_AcceptorMutex);
		m_AccessPolicy.reset ();
	}

	std::shared_ptr<const StreamingAccessPolicy> StreamingDestination::GetAccessPolicy () const
	{
		std::lock_guard lock (m_AcceptorMutex);
		return m_AccessPolicy;
	}

	void StreamingDestination::SetDestinationRejectionPolicy (const StreamingRejectionPolicy & policy)
	{
		std::lock_guard lock (m_AcceptorMutex);
		m_DestinationRejectionPolicy = policy;
	}

	void StreamingDestination::ResetDestinationRejectionPolicy ()
	{
		std::lock_guard lock (m_AcceptorMutex);
		m_DestinationRejectionPolicy = StreamingRejectionPolicy { };
		m_DestinationRejectionPolicy.action = StreamAdmission::eReset;
	}

	StreamingRejectionPolicy StreamingDestination::GetDestinationRejectionPolicy () const
	{
		std::lock_guard lock (m_AcceptorMutex);
		return m_DestinationRejectionPolicy;
	}

	void StreamingDestination::ApplyOwnerPolicy ()
	{
		if (!m_Owner) return;
		auto policy = m_Owner->GetStreamingAdmissionPolicy ();
		SetAccessPolicy (std::move (policy.first));
		SetDestinationRejectionPolicy (policy.second);
	}

	StreamRejectionReason StreamingDestination::EvaluatePeerAccess (const i2p::data::IdentHash & peer) const
	{
		if (IsStreamingGlobalBlacklisted (peer)) return StreamRejectionReason::eBlackListDenied;
		std::shared_ptr<const StreamingAccessPolicy> policy;
		{
			std::lock_guard lock (m_AcceptorMutex);
			policy = m_AccessPolicy;
		}
		if (!policy || !policy->IsActive ()) return StreamRejectionReason::eNone;
		return policy->Check (peer);
	}

	bool StreamingDestination::HasActivePeerPolicy () const
	{
		auto snapshot = GetStreamingGlobalBlacklist ();
		if (snapshot && snapshot->IsActive ()) return true;
		std::lock_guard lock (m_AcceptorMutex);
		return m_AccessPolicy && m_AccessPolicy->IsActive ();
	}

	bool StreamingDestination::IsEchoAllowed (const Packet & packet) const
	{
		auto peer = ExtractSynPeerIdentity (&packet);
		bool predicateActive = false;
		{
			std::lock_guard lock (m_AcceptorMutex);
			predicateActive = m_AdmissionPredicate && *m_AdmissionPredicate;
		}
		const bool policyActive = HasActivePeerPolicy ();
		if (!peer) return !policyActive && !predicateActive;
		if (EvaluatePeerAccess (*peer) != StreamRejectionReason::eNone) return false;
		if (predicateActive) return EvaluateAdmission (*peer) == StreamAdmission::eAllow;
		return true;
	}

	StreamingDestination::SynAdmissionDecision StreamingDestination::DecideSynAdmissionDetail (uint32_t receiveStreamID,
		i2p::garlic::ECIESX25519AEADRatchetSession * from, const std::optional<i2p::data::IdentHash> & peerIdentity,
		const i2p::data::Tag<32> * throttleKey)
	{
		SynAdmissionDecision decision;
		// Order matters: the cheap local checks run before the connection
		// throttle is charged, so a duplicate, an over-limit SYN or a full
		// backlog cannot consume the per-peer admission budget that a fresh
		// legitimate connection needs. Access/blacklist denials run before
		// all counters and are always silent. Every rejection is answered
		// by the caller after this decision, which keeps the throttle and
		// the response consistent.
		if (IsRecentlyClosed (receiveStreamID))
		{
			decision.admission = SynAdmission::eRecentlyClosed;
			return decision;
		}
		{
			std::lock_guard<std::mutex> lock (m_StreamsMutex);
			if (m_IncomingStreams.find (receiveStreamID) != m_IncomingStreams.end ())
			{
				decision.admission = SynAdmission::eDuplicate;
				return decision;
			}
		}
		// Java ConnectionManager checks the global blacklist and the
		// destination access/black lists before every throttle counter.
		std::optional<i2p::data::IdentHash> peer = peerIdentity;
		if (!peer && from) peer = from->GetDestinationIdentity ();
		if (HasActivePeerPolicy ())
		{
			StreamRejectionReason denied = StreamRejectionReason::eNone;
			if (peer)
				denied = EvaluatePeerAccess (*peer);
			else
			{
				bool accessListActive = false, blacklistActive = false;
				if (auto snapshot = GetStreamingGlobalBlacklist (); snapshot && snapshot->IsActive ())
					blacklistActive = true;
				{
					std::lock_guard<std::mutex> lock (m_AcceptorMutex);
					if (m_AccessPolicy)
					{
						accessListActive = m_AccessPolicy->accessListEnabled;
						blacklistActive
							= blacklistActive || m_AccessPolicy->blacklistEnabled || m_AccessPolicy->denyAll;
					}
				}
				denied = accessListActive
					? StreamRejectionReason::eAccessListDenied
					: (blacklistActive ? StreamRejectionReason::eBlackListDenied : StreamRejectionReason::eNone);
			}
			if (denied != StreamRejectionReason::eNone)
			{
				decision.reason = denied;
				decision.admission = denied == StreamRejectionReason::eAccessListDenied
					? SynAdmission::eAccessListDenied
					: SynAdmission::eBlackListDenied;
				return decision;
			}
		}
		{
			std::lock_guard<std::mutex> lock (m_StreamsMutex);
			if (!WithinConcurrentStreamLimitLocked ())
			{
				decision.admission = SynAdmission::eOverLimit;
				decision.reason = StreamRejectionReason::eConcurrentLimit;
				decision.retryAfter = STREAMING_OVERLIMIT_RETRY_AFTER;
				return decision;
			}
		}
		{
			// Only the owning service thread appends to the backlog, so this
			// check is exact when the caller is that thread.
			std::lock_guard<std::mutex> lock (m_AcceptorMutex);
			if (!m_Acceptor && m_ArmedAcceptors.empty ()
				&& m_PendingIncomingStreams.size () >= MAX_PENDING_INCOMING_BACKLOG)
			{
				decision.admission = SynAdmission::eBacklogFull;
				decision.reason = StreamRejectionReason::eBacklogFull;
				decision.retryAfter = STREAMING_BACKLOG_RETRY_AFTER;
				return decision;
			}
		}
		bool haveThrottleKey = false;
		i2p::data::Tag<32> key;
		if (from)
		{
			key = i2p::data::Tag<32> (from->GetRemoteStaticKey ());
			haveThrottleKey = true;
		}
		else if (throttleKey)
		{
			key = *throttleKey;
			haveThrottleKey = true;
		}
		if (haveThrottleKey && m_ConnectionThrottle)
		{
			auto ts = i2p::util::GetSecondsSinceEpoch ();
			const int retry = m_ConnectionThrottle->Check (key, ts);
			if (retry > 0)
			{
				decision.admission = SynAdmission::eThrottled;
				decision.reason = StreamRejectionReason::eThrottled;
				decision.retryAfter = static_cast<uint32_t> (retry);
				decision.dropOverLimit = NoteThrottleRejection (key, decision.retryAfter, ts);
				return decision;
			}
		}
		decision.admission = SynAdmission::eAccept;
		return decision;
	}

	bool StreamingDestination::RejectSynWithReset (Packet * packet, uint32_t receiveStreamID)
	{
		std::unique_ptr<Packet> pending (packet);
		if (!packet) return false;
		// A detached stream consumes the SYN so only an authenticated packet
		// is answered, and it is never registered: follow-on packets for this
		// receiveStreamID still find no stream and are treated as unknown.
		auto stream = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this ());
		stream->SetPorts (m_LastFromPort, m_LastToPort);
		bool sent = stream->RejectWithReset (pending.release ());
		if (sent)
		{
			m_NumRejectionResets.fetch_add (1);
			LogPrint (eLogDebug, "Streaming: RESET sent for rejected SYN rSID=", receiveStreamID);
		}
		stream->Terminate (false);
		return sent;
	}

	bool StreamingDestination::BuildRejectionResetForTesting (uint32_t receiveStreamID)
	{
		auto stream = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this ());
		stream->SetStreamIDsForTesting (receiveStreamID, GetRandom ());
		bool sent = stream->SendResetOnce ();
		if (sent) m_NumRejectionResets.fetch_add (1);
		stream->Terminate (false);
		return sent;
	}

	StreamAdmissionDecision StreamingDestination::EvaluateIncomingDecision (Packet & syn)
	{
		StreamAdmissionDecision decision;
		std::shared_ptr<const AdmissionPredicate> predicate;
		bool authenticate = false;
		{
			std::lock_guard lock (m_AcceptorMutex);
			predicate = m_AdmissionPredicate;
			authenticate = m_AuthenticateAdmission;
		}
		if (!predicate || !*predicate) return decision;
		auto peer = ExtractSynPeerIdentity (&syn);
		if (!peer)
		{
			decision.admission = StreamAdmission::eDrop;
			decision.reason = StreamRejectionReason::eFilterDenied;
			return decision;
		}
		if (authenticate)
		{
			// A forged FROM must never consume somebody else's quota.
			// Verify a scratch copy before charging the history. The
			// stream path independently authenticates its own packet.
			if (!(syn.GetFlags () & PACKET_FLAG_FROM_INCLUDED) || !syn.GetReceiveStreamID ()
				|| (syn.GetFlags () & (PACKET_FLAG_RESET | PACKET_FLAG_CLOSE)))
			{
				decision.admission = StreamAdmission::eDrop;
				decision.reason = StreamRejectionReason::eFilterDenied;
				return decision;
			}
			if (syn.GetNACKCount () == 8 && memcmp (syn.GetNACKs (), m_Owner->GetIdentHash (), 32))
			{
				decision.admission = StreamAdmission::eDrop;
				decision.reason = StreamRejectionReason::eFilterDenied;
				return decision;
			}
			auto stream = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this ());
			Packet scratch;
			scratch.len = syn.len;
			scratch.from = syn.from;
			std::memcpy (scratch.buf, syn.buf, syn.len);
			if (!stream->ProcessOptions (scratch.GetFlags (), &scratch, true))
			{
				decision.admission = StreamAdmission::eDrop;
				decision.reason = StreamRejectionReason::eFilterDenied;
				return decision;
			}
			auto remoteIdentity = stream->m_RemoteIdentity.Load ();
			if (!remoteIdentity || remoteIdentity->GetIdentHash () != *peer)
			{
				decision.admission = StreamAdmission::eDrop;
				decision.reason = StreamRejectionReason::eFilterDenied;
				return decision;
			}
		}
		decision.admission = (*predicate) (*peer, m_LocalPort);
		if (decision.admission != StreamAdmission::eAllow) decision.reason = StreamRejectionReason::eFilterDenied;
		return decision;
	}

	StreamAdmission StreamingDestination::EvaluateIncoming (Packet & syn)
	{
		return EvaluateIncomingDecision (syn).admission;
	}

	StreamAdmission StreamingDestination::EvaluateAdmission (const i2p::data::IdentHash & peer) const
	{
		std::shared_ptr<const AdmissionPredicate> predicate;
		{
			std::lock_guard<std::mutex> lock (m_AcceptorMutex);
			predicate = m_AdmissionPredicate;
		}
		// Invoke outside the lock: the filter takes its own lock and may read
		// a cached file list, so no streaming lock may be held here.
		if (!predicate || !*predicate) return StreamAdmission::eAllow;
		return (*predicate) (peer, m_LocalPort);
	}

	StreamAdmission StreamingDestination::ApplyAdmissionForTesting (
		uint32_t receiveStreamID, const i2p::data::IdentHash & peer)
	{
		if (EvaluatePeerAccess (peer) != StreamRejectionReason::eNone)
		{
			LogSynRejection ("access policy drop", receiveStreamID);
			return StreamAdmission::eDrop;
		}
		auto action = EvaluateAdmission (peer);
		if (action != StreamAdmission::eAllow)
		{
			auto effective = GetEffectiveRejectionPolicy ();
			const bool predicateAction = action == StreamAdmission::eDrop || action == StreamAdmission::eReset;
			if (effective.httpEnabled)
				action = effective.action;
			else if (effective.actionOverride && predicateAction && action == effective.action)
				action = effective.action;
			else if (effective.destinationActionConfigured)
				action = effective.destinationAction;
		}
		switch (action)
		{
		case StreamAdmission::eDrop: LogSynRejection ("access filter drop", receiveStreamID); break;
		case StreamAdmission::eReset:
			LogSynRejection ("access filter deny", receiveStreamID);
			RememberRecentlyClosed (receiveStreamID);
			BuildRejectionResetForTesting (receiveStreamID);
			break;
		case StreamAdmission::eAllow: break;
		}
		return action;
	}

	StreamAdmission StreamingDestination::ApplyRejectionActionForTesting (uint32_t receiveStreamID)
	{
		auto action = GetRejectionAction ();
		if (action == StreamAdmission::eDrop)
			LogSynRejection ("limit drop", receiveStreamID);
		else
		{
			LogSynRejection ("limit reset", receiveStreamID);
			RememberRecentlyClosed (receiveStreamID);
			BuildRejectionResetForTesting (receiveStreamID);
		}
		return action;
	}

	void StreamingDestination::SetHTTPRejectionPredicate (HTTPRejectionPredicate allow, bool unavailable)
	{
		HTTPRejectionConfig config;
		config.kind = unavailable ? HTTPRejectionConfig::Kind::e503 : HTTPRejectionConfig::Kind::e429;
		SetHTTPRejectionPredicate (std::move (allow), config);
	}

	void StreamingDestination::SetHTTPRejectionPredicate (
		HTTPRejectionPredicate allow, const HTTPRejectionConfig & config)
	{
		auto policy = allow ? std::make_shared<const HTTPRejectionPredicate> (std::move (allow)) : nullptr;
		std::lock_guard lock (m_AcceptorMutex);
		m_HTTPRejection.swap (policy);
		m_HTTPConfig = config;
	}

	bool StreamingDestination::IsHTTPRejectionPredicateSet () const
	{
		std::lock_guard lock (m_AcceptorMutex);
		return m_HTTPRejection != nullptr;
	}

	namespace
	{
		std::string BuildJava429Response (uint32_t retryAfter)
		{
			std::string response = "HTTP/1.1 429 Denied\r\n"
								   "Content-Type: text/html; charset=iso-8859-1\r\n"
								   "Cache-Control: no-cache\r\n"
								   "Connection: close\r\n";
			if (retryAfter > 0) response += "Retry-After: " + std::to_string (retryAfter) + "\r\n";
			response += "\r\n"
						"<html><head><title>429 Denied</title></head>"
						"<body><h3>429 Denied</h3>"
						"<p>Denied due to excessive requests. Please try again later."
						"</body></html>";
			return response;
		}

		std::string BuildLocal503Response (uint32_t retryAfter)
		{
			std::string response = "HTTP/1.1 503 Service Unavailable\r\n"
								   "Content-Type: text/html; charset=iso-8859-1\r\n"
								   "Cache-Control: no-cache\r\n"
								   "Connection: close\r\n";
			if (retryAfter > 0) response += "Retry-After: " + std::to_string (retryAfter) + "\r\n";
			response += "\r\n"
						"<html><head><title>503 Service Unavailable</title></head>"
						"<body><h3>503 Service Unavailable</h3>"
						"<p>This I2P service is unavailable. It may be down or undergoing maintenance. "
						"Please try again later.</p></body></html>";
			return response;
		}
	} // namespace

	std::unique_ptr<Packet> StreamingDestination::BuildHTTPRejection (Stream & stream, Packet & syn, uint16_t port,
		const HTTPRejectionPredicate & allow, const HTTPRejectionConfig & config, uint32_t retryAfter)
	{
		if (!allow || port == 443 || port == 22 || !ValidatePacket (&syn) || syn.offset || !syn.IsSYN ()
			|| syn.GetSeqn () || syn.GetSendStreamID () || !syn.GetReceiveStreamID ())
			return nullptr;
		const auto flags = syn.GetFlags ();
		if ((flags & (PACKET_FLAG_CLOSE | PACKET_FLAG_RESET | PACKET_FLAG_ECHO)) || !(flags & PACKET_FLAG_FROM_INCLUDED)
			|| !(flags & PACKET_FLAG_SIGNATURE_INCLUDED))
			return nullptr;
		if (syn.GetNACKCount () == 8 && memcmp (syn.GetNACKs (), m_Owner->GetIdentHash (), 32)) return nullptr;
		// No ACK timer, SYNACK, stream registry or upstream accept.
		stream.m_Status.store (eStreamStatusReset);
		if (!stream.ProcessOptions (flags, &syn, true)) return nullptr;
		stream.SetSendStreamID (syn.GetReceiveStreamID ());
		auto remoteIdentity = stream.m_RemoteIdentity.Load ();
		if (!remoteIdentity || !allow (remoteIdentity->GetIdentHash (), port)) return nullptr;

		if (!m_HTTPBudget.AdmitReply (remoteIdentity->GetIdentHash ())) return nullptr;
		std::string generated;
		const std::string * response = &generated;
		switch (config.kind)
		{
		case HTTPRejectionConfig::Kind::e429: generated = BuildJava429Response (retryAfter); break;
		case HTTPRejectionConfig::Kind::e503: generated = BuildLocal503Response (retryAfter); break;
		case HTTPRejectionConfig::Kind::eCustom:
			if (config.custom.empty () || config.custom.size () > MAX_HTTP_REJECTION_RESPONSE_SIZE
				|| (!config.custom.starts_with ("HTTP/1.1 ") && !config.custom.starts_with ("HTTP/1.0 "))
				|| config.custom.find ("\r\n\r\n") == std::string::npos)
				return nullptr;
			response = &config.custom;
			break;
		default: return nullptr;
		}
		const auto signing = m_Owner->GetPrivateKeysSnapshot ();
		const auto & keys = *signing;
		const auto identity = keys.GetPublic ();
		const auto identityLen = identity->GetFullLen ();
		const auto signatureLen = keys.GetSignatureLen ();
		const auto & offline = keys.GetOfflineSignature ();
		const size_t available = MAX_PACKET_SIZE - 22 - response->size ();
		if (!stream.m_RecvStreamID || !signatureLen || identityLen > available
			|| offline.size () > available - identityLen || signatureLen > available - identityLen - offline.size ())
			return nullptr;
		auto reply = std::make_unique<Packet> ();
		auto * buf = reply->buf;
		std::memset (buf, 0, 22);
		htobe32buf (buf, stream.m_SendStreamID);
		htobe32buf (buf + 4, stream.m_RecvStreamID);
		uint16_t replyFlags
			= PACKET_FLAG_SYNCHRONIZE | PACKET_FLAG_CLOSE | PACKET_FLAG_FROM_INCLUDED | PACKET_FLAG_SIGNATURE_INCLUDED;
		if (keys.IsOfflineSignature ()) replyFlags |= PACKET_FLAG_OFFLINE_SIGNATURE;
		htobe16buf (buf + 18, replyFlags);
		const auto options = identityLen + offline.size () + signatureLen;
		htobe16buf (buf + 20, static_cast<uint16_t> (options));
		if (identity->ToBuffer (buf + 22, identityLen) != identityLen) return nullptr;
		if (!offline.empty ()) std::memcpy (buf + 22 + identityLen, offline.data (), offline.size ());
		auto * signature = buf + 22 + options - signatureLen;
		std::memset (signature, 0, signatureLen);
		std::memcpy (buf + 22 + options, response->data (), response->size ());
		reply->len = 22 + options + response->size ();
		if (!keys.SignVerified ({ buf, reply->len }, { signature, signatureLen })) return nullptr;
		return reply;
	}

	std::unique_ptr<Packet> StreamingDestination::BuildHTTPRejectionForTesting (
		Packet & syn, uint16_t port, const HTTPRejectionPredicate & allow, bool unavailable, uint32_t retryAfter)
	{
		HTTPRejectionConfig config;
		config.kind = unavailable ? HTTPRejectionConfig::Kind::e503 : HTTPRejectionConfig::Kind::e429;
		return BuildHTTPRejectionForTesting (syn, port, allow, config, retryAfter);
	}

	std::unique_ptr<Packet> StreamingDestination::BuildHTTPRejectionForTesting (Packet & syn, uint16_t port,
		const HTTPRejectionPredicate & allow, const HTTPRejectionConfig & config, uint32_t retryAfter)
	{
		auto stream = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this ());
		return BuildHTTPRejection (*stream, syn, port, allow, config, retryAfter);
	}

	void StreamingDestination::RejectSyn (Packet * packet, uint32_t receiveStreamID, const char * reason,
		StreamRejectionReason rejectionReason, uint32_t retryAfter, bool dropOverLimit, StreamAdmission filterAction,
		RejectionOutcome * outcome)
	{
		std::unique_ptr<Packet> pending (packet);
		LogSynRejection (reason, receiveStreamID);
		if (outcome)
		{
			outcome->action = StreamAdmission::eDrop;
			outcome->http = false;
			outcome->payload.clear ();
		}
		if (!pending) return;
		if (rejectionReason == StreamRejectionReason::eAccessListDenied
			|| rejectionReason == StreamRejectionReason::eBlackListDenied
			|| rejectionReason == StreamRejectionReason::eNone)
		{
			// Access/black list denials and silent refusals never spend a
			// response regardless of limitAction.
			DeletePacket (pending.release ());
			return;
		}
		if (dropOverLimit)
		{
			// Java DROP_OVER_LIMIT: once a peer is over a per-peer
			// throttler by three attempts, stop spending signed replies.
			DeletePacket (pending.release ());
			return;
		}
		auto effective = GetEffectiveRejectionPolicy ();
		bool useHttp = effective.httpEnabled;
		StreamAdmission action = effective.action;
		if (rejectionReason == StreamRejectionReason::eFilterDenied)
		{
			// Filter denials carry no retry interval in Java. An explicit
			// destination option wins over the legacy predicate action;
			// an explicit per-port limitAction is matched by the predicate
			// action installed by I2PServerTunnel.
			retryAfter = 0;
			if (!useHttp)
			{
				const bool predicateAction
					= filterAction == StreamAdmission::eDrop || filterAction == StreamAdmission::eReset;
				if (effective.actionOverride && predicateAction && filterAction == effective.action)
					action = filterAction;
				else if (effective.destinationActionConfigured)
					action = effective.destinationAction;
				else if (predicateAction)
					action = filterAction;
				else
					action = effective.action;
			}
		}
		if (!useHttp && action == StreamAdmission::eDrop)
		{
			// `limitAction=drop`: the peer gets no answer at all, so the SYN is
			// consumed without a stream and without polluting the
			// recently-closed table (a retransmission is dropped again).
			DeletePacket (pending.release ());
			return;
		}
		if (m_LastToPort == 443)
		{
			// Java forces the reset shape for port 443 regardless of a
			// configured HTTP/custom limit response.
			if (outcome) outcome->action = StreamAdmission::eReset;
			RememberRecentlyClosed (receiveStreamID);
			RejectSynWithReset (pending.release (), receiveStreamID);
			return;
		}
		if (useHttp)
		{
			if (!m_HTTPBudget.Charge (HTTPRejectionBudget::Clock::now ()))
			{
				DeletePacket (pending.release ());
				return;
			}
			auto stream = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this ());
			stream->SetPorts (m_LastFromPort, m_LastToPort);
			HTTPRejectionPredicate allow;
			if (effective.allow)
				allow = *effective.allow;
			else
				allow = [] (const i2p::data::IdentHash &, uint16_t) { return true; };
			if (auto reply
				= BuildHTTPRejection (*stream, *pending, m_LastToPort, allow, effective.httpConfig, retryAfter))
			{
				RememberRecentlyClosed (receiveStreamID);
				if (outcome)
				{
					outcome->action = StreamAdmission::eReset;
					outcome->http = true;
					const auto * payload = reply->GetPayload ();
					outcome->payload.assign (reinterpret_cast<const char *> (payload),
						reply->len - static_cast<size_t> (payload - reply->buf));
				}
				stream->SendPackets ({ reply.get () }, m_LastToPort);
			}
			DeletePacket (pending.release ());
			stream->Terminate (false);
			return;
		}
		if (outcome) outcome->action = StreamAdmission::eReset;
		RememberRecentlyClosed (receiveStreamID);
		RejectSynWithReset (pending.release (), receiveStreamID);
	}

	void StreamingDestination::RejectSynForTesting (
		Packet & syn, uint32_t receiveStreamID, uint32_t retryAfter, bool dropOverLimit)
	{
		auto * packet = NewPacket ();
		*packet = syn;
		packet->from = nullptr;
		RejectSyn (
			packet, receiveStreamID, "test rejection", StreamRejectionReason::eThrottled, retryAfter, dropOverLimit);
	}

	RejectionOutcome StreamingDestination::RejectSynWithReasonForTesting (Packet & syn, uint32_t receiveStreamID,
		StreamRejectionReason reason, uint32_t retryAfter, bool dropOverLimit, StreamAdmission filterAction)
	{
		auto * packet = NewPacket ();
		*packet = syn;
		packet->from = nullptr;
		RejectionOutcome outcome;
		RejectSyn (
			packet, receiveStreamID, "test rejection", reason, retryAfter, dropOverLimit, filterAction, &outcome);
		return outcome;
	}

	// Bounded memory of streams that ended, or whose SYN was refused,
	// recently. A retransmitted SYN for such a receive stream ID must not
	// create a second stream or a second RESET, so it is answered once and
	// then dropped. Entries decay after RECENTLY_CLOSED_TIMEOUT and are
	// trimmed to MAX_RECENTLY_CLOSED_STREAMS (oldest evicted) on
	// insertion, so the bound applies to the live window. The key is the
	// peer-chosen receive stream ID: this is per-destination state, never
	// a peer identity or a ban.
	bool StreamingDestination::IsRecentlyClosed (uint32_t receiveStreamID) const
	{
		if (!receiveStreamID) return false;
		auto ts = i2p::util::GetSecondsSinceEpoch ();
		std::lock_guard<std::mutex> lock (m_RecentlyClosedMutex);
		auto it = m_RecentlyClosed.find (receiveStreamID);
		if (it == m_RecentlyClosed.end ()) return false;
		if (ts > it->second + RECENTLY_CLOSED_TIMEOUT)
		{
			m_RecentlyClosed.erase (it);
			return false;
		}
		return true;
	}

	void StreamingDestination::RememberRecentlyClosed (uint32_t receiveStreamID)
	{
		if (!receiveStreamID) return;
		auto ts = i2p::util::GetSecondsSinceEpoch ();
		std::lock_guard<std::mutex> lock (m_RecentlyClosedMutex);
		// Decay first so the bound applies to the live window only.
		for (auto it = m_RecentlyClosed.begin (); it != m_RecentlyClosed.end ();)
		{
			if (ts > it->second + RECENTLY_CLOSED_TIMEOUT)
				it = m_RecentlyClosed.erase (it);
			else
				++it;
		}
		while (m_RecentlyClosed.size () >= MAX_RECENTLY_CLOSED_STREAMS)
		{
			auto oldest = m_RecentlyClosed.begin ();
			for (auto it = m_RecentlyClosed.begin (); it != m_RecentlyClosed.end (); ++it)
				if (it->second < oldest->second) oldest = it;
			if (oldest == m_RecentlyClosed.end ()) break;
			m_RecentlyClosed.erase (oldest);
		}
		m_RecentlyClosed[receiveStreamID] = ts;
	}

	void StreamingDestination::ClearRecentlyClosed ()
	{
		std::lock_guard<std::mutex> lock (m_RecentlyClosedMutex);
		m_RecentlyClosed.clear ();
	}

	void StreamingDestination::LogSynRejection (const char * reason, uint32_t receiveStreamID)
	{
		// Throttle: a rejected peer retransmits, and each retransmission must
		// not produce an unbounded log line.
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		if (ts < m_LastSynRejectLogTime + SYN_REJECT_LOG_INTERVAL)
		{
			m_NumSuppressedSynRejects++;
			return;
		}
		if (m_NumSuppressedSynRejects)
			LogPrint (eLogInfo, "Streaming: Incoming SYN rSID=", receiveStreamID, " rejected: ", reason, " (",
				m_NumSuppressedSynRejects, " similar lines suppressed)");
		else
			LogPrint (eLogInfo, "Streaming: Incoming SYN rSID=", receiveStreamID, " rejected: ", reason);
		m_NumSuppressedSynRejects = 0;
		m_LastSynRejectLogTime = ts;
	}

	StreamingDestination::StreamingDestination (
		std::shared_ptr<i2p::client::ClientDestination> owner, uint16_t localPort, bool gzip)
		: m_Owner (owner)
		, m_LocalPort (localPort)
		, m_Gzip (gzip)
		, m_PendingIncomingTimer (m_Owner->GetService ())
		, m_ConnectionCleanupTimer (m_Owner->GetService ())
		, m_LastCleanupTime (i2p::util::GetSecondsSinceEpoch ())
		, m_ConnectionThrottle (owner->GetStreamingConnectionThrottle ())
	{
		UpdateConnectionLimits ();
		ApplyOwnerPolicy ();
	}

	void StreamingDestination::SetOwner (std::shared_ptr<i2p::client::ClientDestination> owner)
	{
		m_Owner = std::move (owner);
		m_ConnectionThrottle = m_Owner ? m_Owner->GetStreamingConnectionThrottle () : nullptr;
		UpdateConnectionLimits ();
		ApplyOwnerPolicy ();
	}

	void StreamingDestination::UpdateConnectionLimits ()
	{
		StreamingConnectionLimits limits;
		if (m_Owner)
		{
			limits.perPeerMinute = m_Owner->GetStreamingMaxConnsPerMinute ();
			limits.perPeerHour = m_Owner->GetStreamingMaxConnsPerHour ();
			limits.perPeerDay = m_Owner->GetStreamingMaxConnsPerDay ();
			limits.totalMinute = m_Owner->GetStreamingMaxTotalConnsPerMinute ();
			limits.totalHour = m_Owner->GetStreamingMaxTotalConnsPerHour ();
			limits.totalDay = m_Owner->GetStreamingMaxTotalConnsPerDay ();
		}
		if (m_ConnectionThrottle) m_ConnectionThrottle->SetLimits (limits);
	}

	void StreamingDestination::ScheduleConnectionCleanup ()
	{
		m_ConnectionCleanupTimer.expires_after (std::chrono::seconds (STREAMING_CONNECTION_CLEANUP_INTERVAL));
		m_ConnectionCleanupTimer.async_wait (
			[weak = weak_from_this (), run = m_RunGeneration.load ()] (const boost::system::error_code & ecode)
			{
				if (auto self = weak.lock (); self && self->m_RunGeneration.load () == run && self->IsStarted ())
					self->HandleConnectionCleanup (ecode);
			});
	}

	void StreamingDestination::HandleConnectionCleanup (const boost::system::error_code & ecode)
	{
		if (ecode) return;
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		if (m_ConnectionThrottle) m_ConnectionThrottle->Cleanup (now);
		for (auto it = m_OverLimitPeers.begin (); it != m_OverLimitPeers.end ();)
		{
			const auto & window = it->second;
			if (!window.windowSeconds || now < window.start || now >= window.start + window.windowSeconds)
				it = m_OverLimitPeers.erase (it);
			else
				++it;
		}
		ScheduleConnectionCleanup ();
	}

	StreamingDestination::~StreamingDestination ()
	{
		m_SavedPackets.clear ();
	}

	void StreamingDestination::Start ()
	{
		// Like Stop(), timer arming belongs to the owning io_context. SAM
		// creates and starts an additional per-port destination from its own
		// control thread while the destination service may already be
		// running.
		if (m_Owner)
		{
			auto & service = m_Owner->GetService ();
			if (!service.stopped () && !service.get_executor ().running_in_this_thread ())
			{
				boost::asio::post (service, [weak = weak_from_this (), run = m_RunGeneration.load ()] ()
					{
						if (auto self = weak.lock (); self && self->m_RunGeneration.load () == run)
							self->StartInternal ();
					});
				return;
			}
		}
		StartInternal ();
	}

	void StreamingDestination::StartInternal ()
	{
		// Start must stay idempotent even when SAM posts it and the owning
		// destination also starts the same object from its service thread.
		auto state = m_Lifecycle.load ();
		if (m_InStop || state == Lifecycle::Running || state == Lifecycle::Retired) return;
		if (!m_Lifecycle.compare_exchange_strong (state, Lifecycle::Running)) return;
		try
		{
			ScheduleConnectionCleanup ();
		}
		catch (...)
		{
			auto running = Lifecycle::Running;
			m_Lifecycle.compare_exchange_strong (running, state);
			throw;
		}
	}

	void StreamingDestination::Stop ()
	{
		// Timers, stream maps and acceptor callbacks belong to the owning
		// destination's io_context. SAM removes a streaming destination from
		// its own control thread, so marshal the teardown like
		// ClientDestination::Stop does instead of cancelling timers and
		// terminating streams concurrently.
		if (m_Owner)
		{
			auto & service = m_Owner->GetService ();
			if (!service.stopped () && !service.get_executor ().running_in_this_thread ())
			{
				auto done = std::make_shared<std::promise<void>> ();
				auto future = done->get_future ();
				auto self = shared_from_this ();
				boost::asio::post (service,
					[this, self, done] ()
					{
						StopInternal ();
						done->set_value ();
					});
				if (future.wait_for (std::chrono::seconds (i2p::client::STOP_ON_SERVICE_TIMEOUT))
					== std::future_status::ready)
					return;
				LogPrint (eLogError, "Streaming: Service didn't stop the destination in ",
					i2p::client::STOP_ON_SERVICE_TIMEOUT, " seconds");
				return;
			}
		}
		StopInternal ();
	}

	void StreamingDestination::StopInternal ()
	{
		if (m_InStop) return;
		m_InStop = true;
		auto reset = i2p::modern::ScopeExit ([this] () noexcept { m_InStop = false; });
		// Close admission before detached callbacks run. They may try to
		// rearm a blocking accept or start the destination recursively.
		auto state = m_Lifecycle.load ();
		while (state != Lifecycle::Retired && !m_Lifecycle.compare_exchange_weak (state, Lifecycle::Stopped))
		{
		}
		++m_RunGeneration;
		++m_PendingGeneration;
		m_PathEstimates.clear ();
		ResetAcceptor ();
		ResetPongHandler ();
		while (!m_Probes.empty ())
		{
			const auto & item = *m_Probes.begin ();
			FinishProbe (item.first, item.second->token, false);
		}
		m_PendingIncomingTimer.cancel ();
		m_ConnectionCleanupTimer.cancel ();
		m_OverLimitPeers.clear ();
		ClearRecentlyClosed ();
		decltype (m_PendingIncomingStreams) pending;
		{
			std::lock_guard<std::mutex> l (m_AcceptorMutex);
			pending.swap (m_PendingIncomingStreams);
		}
		// Packets buffered before their SYN belong to the generation that is
		// being stopped. Keeping them would hand data from before the stop
		// to a stream created after a restart. Clearing each owning batch
		// retires its timer; queued callbacks retain only weak authority.
		m_SavedPackets.clear ();
		decltype (m_Streams) retired;
		{
			std::lock_guard<std::mutex> l (m_StreamsMutex);
			retired.swap (m_Streams);
			m_FinalExchanges.clear ();
			m_IncomingStreams.clear ();
			m_LastStream = nullptr;
		}
		// Cancellation runs client completions. A callback can query the
		// registry and must see the detached state without taking our lock.
		for (auto & entry : retired) entry.second->Terminate (false);
	}

	void StreamingDestination::SaveIncomingPacket (uint32_t receiveStreamID, std::unique_ptr<Packet> packet)
	{
		packet->from = nullptr; // A saved packet cannot borrow a ratchet session.
		auto it = m_SavedPackets.find (receiveStreamID);
		if (it != m_SavedPackets.end ())
		{
			// A default listener can serve multiple I2CP ports. Never
			// combine pre-SYN data across distinct endpoint pairs.
			if (it->second->remotePort != m_LastFromPort || it->second->localPort != m_LastToPort)
			{
				DeletePacket (packet.release ());
				return;
			}
			if (it->second->packets.size () >= MAX_SAVED_PACKETS_PER_STREAM)
			{
				LogPrint (eLogWarning, "Streaming: Saved packet list is full for ", receiveStreamID);
				DeletePacket (packet.release ());
				return;
			}
			if (m_SavedPacketCheckpointForTesting)
				m_SavedPacketCheckpointForTesting (SavedPacketCheckpoint::PacketNode);
			it->second->packets.emplace_back (std::move (packet));
			return;
		}
		if (m_SavedPackets.size () >= MAX_SAVED_STREAM_IDS)
		{
			LogPrint (eLogWarning, "Streaming: Saved stream table is full");
			DeletePacket (packet.release ());
			return;
		}
		if (m_SavedPacketCheckpointForTesting) m_SavedPacketCheckpointForTesting (SavedPacketCheckpoint::Batch);
		auto batch = std::make_shared<SavedPacketBatch> (m_Owner->GetService (), m_LastFromPort, m_LastToPort);
		if (m_SavedPacketCheckpointForTesting) m_SavedPacketCheckpointForTesting (SavedPacketCheckpoint::PacketNode);
		batch->packets.emplace_back (std::move (packet));
		batch->expiry.expires_after (std::chrono::seconds (PENDING_INCOMING_TIMEOUT));
		if (m_SavedPacketCheckpointForTesting) m_SavedPacketCheckpointForTesting (SavedPacketCheckpoint::TimerWait);
		batch->expiry.async_wait (
			[weak = weak_from_this (), expected = std::weak_ptr<SavedPacketBatch> (batch), receiveStreamID] (
				const boost::system::error_code & ecode)
			{
				if (auto self = weak.lock ()) self->ExpireSavedPackets (receiveStreamID, expected, ecode);
			});
		if (m_SavedPacketCheckpointForTesting) m_SavedPacketCheckpointForTesting (SavedPacketCheckpoint::TableNode);
		m_SavedPackets.emplace (receiveStreamID, std::move (batch));
	}

	void StreamingDestination::DrainSavedPackets (uint32_t receiveStreamID, Stream & stream)
	{
		auto it = m_SavedPackets.find (receiveStreamID);
		if (it == m_SavedPackets.end ()) return;
		auto batch = std::move (it->second);
		// Consumption may throw after transferring or deleting a packet.
		// Retire the entire old map entry before entering the consumer.
		m_SavedPackets.erase (it);
		batch->expiry.cancel ();
		if (batch->remotePort != stream.GetRemotePort () || batch->localPort != stream.GetLocalPort ()
			|| batch->expiry.expiry () <= std::chrono::steady_clock::now ())
			return;
		LogPrint (
			eLogDebug, "Streaming: Processing ", batch->packets.size (), " saved packets for rSID=", receiveStreamID);
		while (!batch->packets.empty ())
		{
			auto packet = std::move (batch->packets.front ());
			batch->packets.pop_front ();
			stream.HandleNextPacket (packet.release ());
		}
	}

	void StreamingDestination::ExpireSavedPackets (uint32_t receiveStreamID,
		const std::weak_ptr<SavedPacketBatch> & expected, const boost::system::error_code & ecode)
	{
		if (ecode) return;
		auto batch = expected.lock ();
		if (!batch) return;
		auto it = m_SavedPackets.find (receiveStreamID);
		if (it == m_SavedPackets.end () || it->second != batch) return;
		// Identity also rejects an old successful completion after key reuse.
		m_SavedPackets.erase (it);
	}

	void StreamingDestination::HandleNextPacket (Packet * packet)
	{
		std::unique_ptr<Packet> pending (packet);
		if (!CanAdmit ()) return;
		if (!ValidatePacket (packet))
		{
			LogPrint (eLogWarning, "Streaming: Malformed packet of ", packet ? packet->len : 0, " bytes, dropped");
			DeletePacket (pending.release ());
			return;
		}
		// Drop a nonzero SYN on both the new-stream and existing-stream
		// paths before any map lookup, buffering or stream state mutation.
		if (packet->IsSYN () && packet->GetSeqn ())
		{
			LogSynRejection ("nonzero SYN sequence", packet->GetReceiveStreamID ());
			DeletePacket (pending.release ());
			return;
		}
		uint32_t sendStreamID = packet->GetSendStreamID ();
		if (sendStreamID)
		{
			std::shared_ptr<Stream> stream;
			uint16_t lastFromPort = 0, lastToPort = 0;
			{
				std::lock_guard<std::mutex> l (m_StreamsMutex);
				if (!m_LastStream || sendStreamID != m_LastStream->GetRecvStreamID ())
				{
					auto it = m_Streams.find (sendStreamID);
					m_LastStream = (it != m_Streams.end ()) ? it->second : nullptr;
				}
				stream = m_LastStream;
				lastFromPort = m_LastFromPort;
				lastToPort = m_LastToPort;
			}
			if (stream)
			{
				if (stream->GetRemotePort () != lastFromPort || stream->GetLocalPort () != lastToPort)
					DeletePacket (pending.release ());
				else
					stream->HandleNextPacket (pending.release ());
			}
			else if (packet->IsEcho ())
			{
				if (m_Owner->IsStreamingAnswerPings () && IsEchoAllowed (*packet))
				{
					// ping
					LogPrint (eLogInfo, "Streaming: Ping received sSID=", sendStreamID);
					auto s = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this ());
					s->SetPorts (lastFromPort, lastToPort);
					s->HandlePing (pending.release ());
				}
				else
				{
					LogSynRejection ("echo policy", sendStreamID);
					DeletePacket (pending.release ());
				}
			}
			else
			{
				HandleFinal (*packet, lastFromPort, lastToPort);
				DeletePacket (pending.release ());
			}
		}
		else
		{
			if (packet->IsEcho ())
			{
				const auto id = packet->GetReceiveStreamID ();
				if (m_Probes.contains (id))
				{
					if (m_LastFromPort != 0 || m_LastToPort != m_LocalPort)
					{
						DeletePacket (pending.release ());
						return;
					}
					const auto * data = packet->GetPayload ();
					MatchProbe (id, packet->from ? packet->from->GetDestinationPtr () : nullptr,
						{ data, static_cast<size_t> (packet->buf + packet->len - data) });
					DeletePacket (pending.release ());
					return;
				}
				if (!IsEchoAllowed (*packet))
				{
					LogSynRejection ("echo policy", packet->GetReceiveStreamID ());
					DeletePacket (pending.release ());
					return;
				}
				std::shared_ptr<const PongHandler> pongHandler;
				{
					std::lock_guard<std::mutex> l (m_AcceptorMutex);
					pongHandler = m_PongHandler;
				}
				// Invoke the snapshot outside the lock: the handler is replaced
				// from other threads while this one runs.
				if (pongHandler && *pongHandler)
					(*pongHandler) (packet->from ? packet->from->GetDestinationPtr () : nullptr);
				DeletePacket (pending.release ());
				return;
			}
			if (packet->IsSYN () && !packet->GetSeqn ()) // new incoming stream
			{
				uint32_t receiveStreamID = packet->GetReceiveStreamID ();
				const auto peerIdentity = ExtractSynPeerIdentity (packet);
				const auto decision = DecideSynAdmissionDetail (receiveStreamID, packet->from, peerIdentity);
				switch (decision.admission)
				{
				case SynAdmission::eDuplicate:
					// Already pending: the SYNACK or its ACK is still in flight.
					// Drop the retransmission and let the normal SYNACK resend
					// re-acknowledge it, but never reset the routing path of a
					// live stream (that would throw away a working path and the
					// connection's RTT/RTO history).
					LogPrint (eLogInfo, "Streaming: Incoming streaming with rSID=", receiveStreamID, " already exists");
					DeletePacket (pending.release ());
					return;
				case SynAdmission::eRecentlyClosed:
					// A retransmitted SYN must not resurrect a connection that is
					// already gone (Java ConnectionManager._recentlyClosed).
					RejectSyn (pending.release (), receiveStreamID, "recently closed", StreamRejectionReason::eNone);
					return;
				case SynAdmission::eAccessListDenied:
					RejectSyn (pending.release (), receiveStreamID, "access list denied", decision.reason);
					return;
				case SynAdmission::eBlackListDenied:
					RejectSyn (pending.release (), receiveStreamID, "blacklist denied", decision.reason);
					return;
				case SynAdmission::eOverLimit:
					RejectSyn (pending.release (), receiveStreamID, "concurrent stream limit", decision.reason,
						decision.retryAfter);
					return;
				case SynAdmission::eBacklogFull:
					RejectSyn (pending.release (), receiveStreamID, "pending incoming backlog full", decision.reason,
						decision.retryAfter);
					return;
				case SynAdmission::eThrottled:
					RejectSyn (pending.release (), receiveStreamID, "connection throttle", decision.reason,
						decision.retryAfter, decision.dropOverLimit);
					return;
				case SynAdmission::eAccept: break;
				}
				// Server-tunnel access filter (Java access/*). The decision is
				// taken on the identity the SYN announces, before the stream is
				// created, so a refused peer gets no SYNACK and never reaches
				// an acceptor. A denial follows the effective limitAction and
				// carries retryAfter=0 (HTTP 429 without Retry-After).
				const auto filterDecision = EvaluateIncomingDecision (*packet);
				if (filterDecision.admission != StreamAdmission::eAllow)
				{
					RejectSyn (pending.release (), receiveStreamID, "access filter denied",
						StreamRejectionReason::eFilterDenied, 0, false, filterDecision.admission);
					return;
				}
				auto incomingStream = CreateNewIncomingStream (receiveStreamID);
				bool admitted = false;
				auto rollback = i2p::modern::ScopeExit (
					[&]
					{
						if (admitted) return;
						UnregisterStream (incomingStream);
						// Preserve the original consumer/allocation exception even if
						// timer cancellation fails. No external delivery is undone.
						try
						{
							incomingStream->Terminate (false);
						}
						catch (...)
						{
						}
					});
				incomingStream->HandleNextPacket (pending.release ()); // SYN
				if (incomingStream->GetStatus () != eStreamStatusOpen)
				{
					LogPrint (eLogInfo, "Streaming: SYN did not create an open stream, rSID=", receiveStreamID);
					// Do not leave a half-open registration behind: follow-on
					// packets for this receiveStreamID must never be routed to a
					// stream that never opened.
					return;
				}
				if (!incomingStream->GetRemoteLeaseSet ())
				{
					// The stream will request the peer LeaseSet asynchronously
					// and send its SYNACK when it arrives. Do not reject a valid
					// first contact merely because this router has not cached it.
					LogPrint (
						eLogDebug, "Streaming: Incoming stream has no cached LeaseSet yet, rSID=", receiveStreamID);
				}

				DrainSavedPackets (receiveStreamID, *incomingStream);
				// Hand the stream to an acceptor or queue it. Admission and the
				// acceptor decision happen under one lock, so a concurrent
				// ResetAcceptor cannot orphan the stream between the check and
				// the invocation.
				if (!AddPendingIncomingStream (incomingStream, &admitted))
				{
					// The backlog can only fill on this thread, so this is a
					// defensive branch: refuse the stream instead of leaving the
					// peer to retransmit against silence.
					LogSynRejection ("pending incoming backlog full", receiveStreamID);
					RememberRecentlyClosed (receiveStreamID);
					incomingStream->AbortWithReset ();
				}
			}
			else // follow on packet without SYN
			{
				uint32_t receiveStreamID = packet->GetReceiveStreamID ();
				if (IsRecentlyClosed (receiveStreamID))
				{
					// Late data for a connection that is already gone: do not
					// buffer it for a stream that will never be created.
					DeletePacket (pending.release ());
					return;
				}
				// m_IncomingStreams is guarded by m_StreamsMutex; take the
				// reference and release the lock before dispatching, because
				// the stream can re-enter DeleteStream while handling the
				// packet.
				std::shared_ptr<Stream> incomingStream;
				{
					std::lock_guard<std::mutex> l (m_StreamsMutex);
					auto it1 = m_IncomingStreams.find (receiveStreamID);
					if (it1 != m_IncomingStreams.end ()) incomingStream = it1->second;
				}
				if (incomingStream)
				{
					if (incomingStream->GetRemotePort () != m_LastFromPort
						|| incomingStream->GetLocalPort () != m_LastToPort)
						DeletePacket (pending.release ());
					else
						incomingStream->HandleNextPacket (pending.release ());
					return;
				}

				// The admission helper owns the packet through every allocation.
				SaveIncomingPacket (receiveStreamID, std::move (pending));
			}
		}
	}

	bool StreamingDestination::RegisterOutgoingStream (const std::shared_ptr<Stream> & stream)
	{
		std::lock_guard<std::mutex> lock (m_StreamsMutex);
		if (!CanAdmit () || !WithinConcurrentStreamLimitLocked ()) return false;
		if (!stream->GetRecvStreamID () || m_FinalExchanges.contains (stream->GetRecvStreamID ())
			|| m_Streams.contains (stream->GetRecvStreamID ()))
			throw RegistrationError { };
		m_Streams.emplace (stream->GetRecvStreamID (), stream);
		return true;
	}

	std::shared_ptr<Stream> StreamingDestination::CreateNewOutgoingStream (
		std::shared_ptr<const i2p::data::LeaseSet> remote, int port)
	{
		if (!IsRoutableLeaseSet (*m_Owner, remote)) return nullptr;
		auto s = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this (), remote, port);
		if (!RegisterOutgoingStream (s)) return nullptr;
		return s;
	}

	std::shared_ptr<Stream> StreamingDestination::CreateOutgoingStreamForTesting ()
	{
		auto s = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this ());
		s->m_IsIncoming = false;
		if (!RegisterOutgoingStream (s)) return nullptr;
		return s;
	}

	StreamingDestination::ProbeHandle StreamingDestination::Probe (std::shared_ptr<const i2p::data::LeaseSet> remote,
		std::span<const uint8_t> echo, std::chrono::milliseconds timeout, ProbeHandler handler)
	{
		if (!IsStarted () || !IsRoutableLeaseSet (*m_Owner, remote) || !handler || echo.size () > 32
			|| timeout.count () <= 0 || timeout > std::chrono::minutes (1) || m_Probes.size () >= 64)
			return { };
		auto stream = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this (), remote, 0);
		const auto id = stream->GetRecvStreamID ();
		if (!id || m_Probes.contains (id)) return { };
		auto state = std::make_shared<PendingProbe> (m_Owner->GetService ());
		state->handler = std::move (handler);
		state->peer = remote->GetIdentHash ();
		state->reply.size = echo.size ();
		std::copy (echo.begin (), echo.end (), state->reply.echo.begin ());
		state->start = std::chrono::steady_clock::now ();
		state->timer.expires_at (state->start + timeout);
		m_Probes.emplace (id, state);
		try
		{
			state->timer.async_wait (
				[weak = weak_from_this (), id, token = state->token] (const boost::system::error_code & ec)
				{
					if (!ec)
						if (auto owner = weak.lock ()) owner->FinishProbe (id, token, false);
				});
			if (stream->SendPing (echo)) return state->token;
		}
		catch (...)
		{
			m_Probes.erase (id);
			throw;
		}
		m_Probes.erase (id);
		return { };
	}

	void StreamingDestination::CancelProbe (const ProbeHandle & handle)
	{
		for (const auto & [id, state] : m_Probes)
			if (state->token == handle)
			{
				FinishProbe (id, handle, false);
				return;
			}
	}

	void StreamingDestination::MatchProbe (
		uint32_t id, const i2p::data::IdentHash * peer, std::span<const uint8_t> echo)
	{
		auto it = m_Probes.find (id);
		if (it == m_Probes.end ()) return;
		auto state = it->second;
		if ((peer && *peer != state->peer) || echo.size () != state->reply.size
			|| !std::equal (echo.begin (), echo.end (), state->reply.echo.begin ()))
			return;
		FinishProbe (id, state->token, true);
	}

	void StreamingDestination::FinishProbe (uint32_t id, const ProbeHandle & token, bool matched)
	{
		auto it = m_Probes.find (id);
		if (it == m_Probes.end () || it->second->token != token) return;
		auto state = std::move (it->second);
		m_Probes.erase (it);
		const auto now = std::chrono::steady_clock::now ();
		state->reply.elapsed = std::chrono::duration_cast<std::chrono::milliseconds> (now - state->start);
		try
		{
			if (matched && IsStarted () && now < state->timer.expiry ())
				state->handler (state->reply);
			else
				state->handler (std::nullopt);
		}
		catch (...)
		{
			LogPrint (eLogError, "Streaming: Probe callback failed");
		}
	}

	void StreamingDestination::SendPing (
		std::shared_ptr<const i2p::data::LeaseSet> remote, uint16_t fromPort, uint16_t toPort)
	{
		if (!IsRoutableLeaseSet (*m_Owner, remote)) return;
		auto s = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this (), remote, toPort);
		s->SetPorts (toPort, fromPort); // remote port, local port
		s->SendPing ();
	}

	std::shared_ptr<Stream> StreamingDestination::CreateNewIncomingStream (uint32_t receiveStreamID)
	{
		auto s = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this ());
		// An incoming stream replies to the peer's source port, and reports
		// the destination port it arrived on (SAM 3.2 FROM_PORT/TO_PORT).
		s->SetPorts (m_LastFromPort, m_LastToPort);
		RegisterStream (s, receiveStreamID);
		return s;
	}

	void StreamingDestination::RetainFinal (Stream & stream, std::unique_ptr<Packet> fin, bool peerClosed)
	{
		// Keep only the final packet and minimal peer/path authority
		// needed to ACK or retry it after the Stream leaves the map.
		// Retention is bounded to three retries and a five-minute hard
		// deadline, and is refused for a stream that is no longer the
		// live owner of its receive stream ID.
		auto remoteIdentity = stream.m_RemoteIdentity.Load ();
		if (!IsStarted () || !fin || !remoteIdentity) return;
		try
		{
			auto state = std::make_shared<FinalExchange> (m_Owner->GetService ());
			state->deadline = FinalExchange::Clock::now () + std::chrono::minutes (5);
			state->peer = remoteIdentity;
			state->lease = stream.m_RemoteLeaseSet;
			state->requireBlinded = stream.m_RequireBlinded;
			if (state->requireBlinded) state->blinded = stream.m_RemoteLeaseSet;
			state->verifier = stream.m_TransientVerifier;
			state->remotePort = stream.m_Port.load (std::memory_order_relaxed);
			state->localPort = stream.m_LocalPort.load (std::memory_order_relaxed);
			state->retries = std::clamp (stream.m_MaxNumResendAttempts, 0, 3);
			state->peerFinal = static_cast<uint64_t> (fin->GetAckThrough ()) + (peerClosed ? 0u : 1u);
			state->fin = std::move (fin);

			std::lock_guard lock (m_StreamsMutex);
			const auto id = stream.GetRecvStreamID ();
			const auto live = m_Streams.find (id);
			if (live == m_Streams.end () || live->second.get () != &stream
				|| m_FinalExchanges.size () >= MAX_RECENTLY_CLOSED_STREAMS)
				return;
			ArmFinal (state);
			m_FinalExchanges.emplace (id, std::move (state));
		}
		catch (...)
		{
			// A retention failure cannot strand the live stream.
			LogPrint (eLogWarning, "Streaming: Unable to track final acknowledgment");
		}
	}

	void StreamingDestination::ArmFinal (const std::shared_ptr<FinalExchange> & state)
	{
		auto next = state->deadline;
		if (state->retries && !state->confirmed)
			next = std::min (next, FinalExchange::Clock::now () + std::chrono::milliseconds (INITIAL_RTO));
		state->timer.expires_at (next);
		state->timer.async_wait (
			[weak = weak_from_this (), ticket = std::weak_ptr<FinalExchange> (state)] (
				const boost::system::error_code & ec)
			{
				auto owner = weak.lock ();
				auto current = ticket.lock ();
				if (!ec && owner && current) owner->TickFinal (current, FinalExchange::Clock::now ());
			});
	}

	std::shared_ptr<Stream> StreamingDestination::FinalSender (FinalExchange & state)
	{
		// A late packet does not authorize a new lookup. Keep the last
		// binding through cache replacement and authenticate only with
		// a current lease. The destination executor owns this update.
		auto sender = std::make_shared<Stream> (m_Owner->GetService (), shared_from_this ());
		// Select a cached route for this FIN or ACK only. Even a lease
		// entering its handover window cannot restart send timers or
		// authorize a lookup through UpdateCurrentRemoteLease.
		sender->m_Status.store (eStreamStatusClosed);
		sender->m_RemoteIdentity.Store (state.peer);
		sender->m_TransientVerifier = state.verifier;
		sender->m_RequireBlinded = state.requireBlinded;
		sender->m_RemoteLeaseSet = state.requireBlinded ? state.blinded : state.lease.lock ();
		if ((!state.requireBlinded || state.blinded)
			&& sender->InstallRemoteLeaseSet (m_Owner->FindLeaseSet (state.peer->GetIdentHash (), state.requireBlinded, false)))
		{
			state.lease = sender->m_RemoteLeaseSet;
			state.requireBlinded = sender->m_RequireBlinded;
			if (state.requireBlinded) state.blinded = sender->m_RemoteLeaseSet;
		}
		sender->SetSendStreamID (state.fin->GetSendStreamID ());
		sender->m_RecvStreamID = state.fin->GetReceiveStreamID ();
		sender->m_SequenceNumber = static_cast<uint64_t> (state.fin->GetSeqn ()) + 1;
		sender->SetPorts (state.remotePort, state.localPort);
		return sender;
	}

	void StreamingDestination::TickFinal (
		const std::shared_ptr<FinalExchange> & state, FinalExchange::Clock::time_point now)
	{
		{
			std::lock_guard lock (m_StreamsMutex);
			auto found = m_FinalExchanges.find (state->fin->GetReceiveStreamID ());
			if (found == m_FinalExchanges.end () || found->second != state) return;
			if (now >= state->deadline || !IsStarted ())
			{
				if (!state->confirmed && now >= state->deadline) ++m_ExpiredCloses;
				m_FinalExchanges.erase (found);
				return;
			}
			const bool retry = !state->confirmed && state->retries > 0;
			if (retry) --state->retries;
			try
			{
				ArmFinal (state);
			}
			catch (...)
			{
				m_FinalExchanges.erase (found);
				return;
			}
			if (!retry) return;
		}
		auto sender = FinalSender (*state);
		if (IsRoutableLeaseSet (*m_Owner, sender->m_RemoteLeaseSet))
			sender->SendPackets ({ state->fin.get () }, state->localPort);
	}

	void StreamingDestination::HandleFinal (Packet & packet, uint16_t from, uint16_t to)
	{
		// Late packets for a retained FIN/CLOSE are accepted only from
		// the remembered ports and lease encryption key. A valid peer
		// FIN is answered with a plain ACK without creating a stream;
		// a RESET releases the retention entry.
		std::shared_ptr<FinalExchange> state;
		{
			std::lock_guard lock (m_StreamsMutex);
			auto found = m_FinalExchanges.find (packet.GetSendStreamID ());
			if (found == m_FinalExchanges.end ()) return;
			state = found->second;
		}
		auto now = FinalExchange::Clock::now ();
		if (!IsStarted () || now >= state->deadline || from != state->remotePort || to != state->localPort
			|| packet.GetReceiveStreamID () != state->fin->GetSendStreamID () || packet.IsSYN () || packet.IsEcho ())
			return;
		const auto flags = packet.GetFlags ();
		const bool reset = flags & PACKET_FLAG_RESET;
		const bool close = flags & PACKET_FLAG_CLOSE;
		if (reset && close) return;
		if (close && (packet.GetSeqn () != state->peerFinal || now < state->nextAck)) return;
		if (!close && !reset && state->confirmed) return;
		if (!reset && !close && (packet.GetSeqn () || packet.GetPayload () != packet.buf + packet.len)) return;
		auto sender = FinalSender (*state);
		auto lease = sender->m_RemoteLeaseSet;
		if (!IsRoutableLeaseSet (*m_Owner, lease)) lease.reset ();
		if (packet.from)
		{
			if (auto bound = packet.from->GetDestinationIdentity (); bound && *bound != state->peer->GetIdentHash ())
				return;
			const auto remoteKey = packet.from->GetRemoteStaticKeyIdentity ();
			if (!lease || !lease->IsEncryptionKey (remoteKey.keyType, remoteKey.publicKey.data ())) return;
		}
		if (flags && !sender->ProcessOptions (flags, &packet, true)) return;
		if (reset)
		{
			std::lock_guard lock (m_StreamsMutex);
			auto found = m_FinalExchanges.find (packet.GetSendStreamID ());
			if (found != m_FinalExchanges.end () && found->second == state) m_FinalExchanges.erase (found);
			return;
		}
		if (!packet.IsNoAck () && packet.GetAckThrough () == state->fin->GetSeqn () && !packet.GetNACKCount ())
			state->confirmed = true;
		// Sequence zero is a plain ACK. Never acknowledge it.
		// A simultaneous or repeated authenticated FIN gets an ACK
		// for its exact sequence without opening a new stream.
		if (!close || !lease || lease->IsExpired ()) return;
		state->nextAck = now + std::chrono::seconds (1);
		Packet ack;
		ack.len = 22;
		memset (ack.buf, 0, ack.len);
		memcpy (ack.buf, state->fin->buf, 8);
		htobe32buf (ack.buf + 12, packet.GetSeqn ());
		sender->SendPackets ({ &ack }, state->localPort);
	}

	void StreamingDestination::RegisterStream (
		const std::shared_ptr<Stream> & stream, std::optional<uint32_t> incomingID)
	{
		std::lock_guard<std::mutex> lock (m_StreamsMutex);
		if (!CanAdmit () || !stream->GetRecvStreamID () || (incomingID && !*incomingID)
			|| m_FinalExchanges.contains (stream->GetRecvStreamID ()))
			throw RegistrationError { };
		auto [position, inserted] = m_Streams.emplace (stream->GetRecvStreamID (), stream);
		if (!inserted) throw RegistrationError { };
		try
		{
			if (incomingID)
			{
				if (m_RegistrationCheckpointForTesting) m_RegistrationCheckpointForTesting ();
				if (!m_IncomingStreams.emplace (*incomingID, stream).second) throw RegistrationError { };
			}
		}
		catch (...)
		{
			m_Streams.erase (position);
			throw;
		}
	}

	bool StreamingDestination::UnregisterStream (const std::shared_ptr<Stream> & stream)
	{
		std::lock_guard<std::mutex> lock (m_StreamsMutex);
		auto it = m_Streams.find (stream->GetRecvStreamID ());
		bool registered = it != m_Streams.end () && it->second == stream;
		if (registered) m_Streams.erase (it);
		// Before SYN processing the peer ID is not installed in Stream yet.
		// Match authority, not the still-zero or reusable numeric wire key.
		for (auto incoming = m_IncomingStreams.begin (); incoming != m_IncomingStreams.end ();)
			if (incoming->second == stream)
				incoming = m_IncomingStreams.erase (incoming);
			else
				++incoming;
		if (m_LastStream == stream) m_LastStream.reset ();
		return registered;
	}

	void StreamingDestination::DeleteStream (std::shared_ptr<Stream> stream)
	{
		if (stream)
		{
			uint32_t recentlyClosedID = 0;
			if (UnregisterStream (stream) && stream->IsIncoming ()) recentlyClosedID = stream->GetSendStreamID ();
			// Java ConnectionManager._recentlyClosed: a retransmitted SYN for
			// this connection must not open it again.
			if (recentlyClosedID) RememberRecentlyClosed (recentlyClosedID);
		}
		auto ts = i2p::util::GetSecondsSinceEpoch ();
		if (GetNumStreams () == 0 || ts > m_LastCleanupTime + STREAMING_DESTINATION_POOLS_CLEANUP_INTERVAL)
		{
			m_PacketsPool.CleanUp ();
			m_I2NPMsgsPool.CleanUp ();
			m_LastCleanupTime = ts;
		}
	}

	std::vector<std::shared_ptr<const Stream>> StreamingDestination::GetStreamsList ()
	{
		std::vector<std::shared_ptr<const Stream>> streams;
		std::lock_guard<std::mutex> l (m_StreamsMutex);
		for (const auto & it : m_Streams) streams.push_back (it.second);
		return streams;
	}

	bool StreamingDestination::DeleteStream (uint32_t recvStreamID)
	{
		std::lock_guard<std::mutex> lock (m_StreamsMutex);
		auto it = m_Streams.find (recvStreamID);
		if (it == m_Streams.end ()) return false;
		auto s = it->second;
		auto weak = weak_from_this ();
		boost::asio::post (m_Owner->GetService (),
			[weak, s] ()
			{
				auto self = weak.lock ();
				if (!self) return;
				s->Close (); // try to send FIN
				s->Terminate (false);
				self->DeleteStream (s);
			});
		return true;
	}

	StreamingDestination::AcceptorToken StreamingDestination::AllocateAcceptorToken ()
	{
		AcceptorToken token = m_NextAcceptorToken.fetch_add (1);
		if (!token) token = m_NextAcceptorToken.fetch_add (1);
		return token;
	}

	StreamingDestination::Acceptor StreamingDestination::SetAcceptor (const Acceptor & acceptor)
	{
		Acceptor replaced;
		SetAcceptorWithToken (acceptor, &replaced);
		// Hand the previous registration back: the caller owns exactly
		// what it displaced and can tell whether it took over another
		// tunnel's acceptor.
		return replaced;
	}

	StreamingDestination::AcceptorToken StreamingDestination::SetAcceptorWithToken (
		const Acceptor & acceptor, Acceptor * replacedOut)
	{
		// Copy and allocate before touching the live registration.
		// Posting can fail after publication. Keep the same admission
		// lock until the wake is queued or the previous owner and token
		// are restored. post never invokes the handler inline.
		Acceptor prepared (acceptor);
		const AcceptorToken token = prepared ? AllocateAcceptorToken () : 0;
		Acceptor replaced;
		{
			std::lock_guard<std::mutex> lock (m_AcceptorMutex);
			if (token && !CanAdmit ()) return 0;
			const AcceptorToken previousToken = m_AcceptorToken;
			replaced.swap (m_Acceptor);
			m_Acceptor.swap (prepared);
			m_AcceptorToken = token;
			if (m_Acceptor)
			{
				try
				{
					PostPendingDispatch ();
				}
				catch (...)
				{
					m_Acceptor.swap (replaced);
					m_AcceptorToken = previousToken;
					throw;
				}
			}
			// A successor without its own policy must not inherit an
			// earlier owner's admission or rejection rules, including one
			// whose token was removed earlier without clearing it.
			if (m_AcceptorPolicyOwned)
			{
				ClearAcceptorPolicyLocked ();
				m_AcceptorPolicyOwned = false;
			}
		}
		if (replacedOut) *replacedOut = std::move (replaced);
		return token;
	}

	StreamingDestination::Acceptor StreamingDestination::GetAcceptor () const
	{
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		return m_Acceptor;
	}

	StreamingDestination::AcceptorToken StreamingDestination::GetAcceptorToken () const
	{
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		return m_AcceptorToken;
	}

	void StreamingDestination::ApplyAcceptorPolicyLocked (std::shared_ptr<const AdmissionPredicate> admission,
		bool authenticateAdmission, std::shared_ptr<const HTTPRejectionPredicate> http, HTTPRejectionConfig config,
		std::optional<StreamAdmission> rejectionAction)
	{
		m_AdmissionPredicate = std::move (admission);
		m_AuthenticateAdmission = authenticateAdmission;
		m_HTTPRejection = std::move (http);
		m_HTTPConfig = std::move (config);
		if (rejectionAction)
		{
			m_RejectionAction = *rejectionAction;
			m_RejectionActionOverride = true;
		}
		else
		{
			m_RejectionActionOverride = false;
			m_RejectionAction = m_DestinationRejectionPolicy.action;
		}
	}

	bool StreamingDestination::SetAcceptorPolicy (AcceptorToken token, const AcceptorPolicy & policy)
	{
		if (!token) return false;
		// Prepare copies before locking: allocation or copy failure
		// leaves the installed owner and policy untouched.
		std::shared_ptr<const AdmissionPredicate> admission;
		if (policy.admission) admission = std::make_shared<const AdmissionPredicate> (policy.admission);
		std::shared_ptr<const HTTPRejectionPredicate> http;
		if (policy.httpAllow) http = std::make_shared<const HTTPRejectionPredicate> (policy.httpAllow);
		HTTPRejectionConfig config (policy.httpConfig);
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		if (!m_Acceptor || m_AcceptorToken != token) return false;
		ApplyAcceptorPolicyLocked (std::move (admission), policy.authenticateAdmission, std::move (http),
			std::move (config), policy.rejectionAction);
		m_AcceptorPolicyOwned = true;
		return true;
	}

	StreamingDestination::AcceptorToken StreamingDestination::SetAcceptorWithPolicy (
		const Acceptor & acceptor, const AcceptorPolicy & policy, Acceptor * replacedOut)
	{
		// Prepare every fallible copy/allocation before touching the live
		// registration. The callback and its policy become visible under
		// the same admission lock, so a SYN cannot observe one without the
		// other.
		Acceptor prepared (acceptor);
		const AcceptorToken token = prepared ? AllocateAcceptorToken () : 0;
		std::shared_ptr<const AdmissionPredicate> admission;
		if (policy.admission) admission = std::make_shared<const AdmissionPredicate> (policy.admission);
		std::shared_ptr<const HTTPRejectionPredicate> http;
		if (policy.httpAllow) http = std::make_shared<const HTTPRejectionPredicate> (policy.httpAllow);
		HTTPRejectionConfig config (policy.httpConfig);
		Acceptor replaced;
		{
			std::lock_guard<std::mutex> lock (m_AcceptorMutex);
			if (token && !CanAdmit ()) return 0;
			const AcceptorToken previousToken = m_AcceptorToken;
			replaced.swap (m_Acceptor);
			m_Acceptor.swap (prepared);
			m_AcceptorToken = token;
			if (m_Acceptor)
			{
				try
				{
					PostPendingDispatch ();
				}
				catch (...)
				{
					m_Acceptor.swap (replaced);
					m_AcceptorToken = previousToken;
					throw;
				}
			}
			if (token)
			{
				ApplyAcceptorPolicyLocked (std::move (admission), policy.authenticateAdmission, std::move (http),
					std::move (config), policy.rejectionAction);
				m_AcceptorPolicyOwned = true;
			}
			else
			{
				if (m_AcceptorPolicyOwned) ClearAcceptorPolicyLocked ();
				m_AcceptorPolicyOwned = false;
			}
		}
		if (replacedOut) *replacedOut = std::move (replaced);
		return token;
	}

	void StreamingDestination::ClearAcceptorPolicyLocked ()
	{
		m_AdmissionPredicate = nullptr;
		m_AuthenticateAdmission = false;
		m_HTTPRejection = nullptr;
		m_HTTPConfig = HTTPRejectionConfig { };
		m_RejectionActionOverride = false;
		m_RejectionAction = m_DestinationRejectionPolicy.action;
		m_AcceptorPolicyOwned = false;
	}

	void StreamingDestination::SetAdmissionPredicate (const AdmissionPredicate & predicate, bool authenticate)
	{
		auto holder = predicate ? std::make_shared<const AdmissionPredicate> (predicate) : nullptr;
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		m_AdmissionPredicate = std::move (holder);
		m_AuthenticateAdmission = authenticate;
	}

	void StreamingDestination::ResetAdmissionPredicate ()
	{
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		m_AdmissionPredicate = nullptr;
		m_AuthenticateAdmission = false;
	}

	bool StreamingDestination::IsAdmissionPredicateSet () const
	{
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		return m_AdmissionPredicate != nullptr;
	}

	void StreamingDestination::ResetAcceptor ()
	{
		decltype (m_ArmedAcceptors) registrations;
		Acceptor persistent;
		{
			std::lock_guard<std::mutex> lock (m_AcceptorMutex);
			const bool ownedPolicy = m_AcceptorPolicyOwned;
			persistent = std::move (m_Acceptor);
			m_Acceptor = nullptr;
			m_AcceptorToken = 0;
			if (ownedPolicy) ClearAcceptorPolicyLocked ();
			registrations.swap (m_ArmedAcceptors);
		}
		// Every armed registration is completed with nullptr, outside the
		// lock: a single reset must not strand the other waiters (a SAM
		// socket would otherwise stay in its accepting state forever).
		auto notify = [] (Acceptor & acceptor)
		{
			try
			{
				if (acceptor) acceptor (nullptr);
			}
			catch (...)
			{
				LogPrint (eLogError, "Streaming: acceptor reset callback failed");
			}
		};
		// Newest first, in the same order used for incoming streams.
		for (auto it = registrations.rbegin (); it != registrations.rend (); ++it) notify (it->acceptor);
		notify (persistent);
	}

	bool StreamingDestination::IsAcceptorSet () const
	{
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		return m_Acceptor != nullptr || !m_ArmedAcceptors.empty ();
	}

	bool StreamingDestination::RemoveAcceptor (AcceptorToken token)
	{
		return RemoveAcceptor (token, false);
	}

	bool StreamingDestination::RemoveAcceptor (AcceptorToken token, bool clearOwnerPolicy)
	{
		if (!token) return false;
		Acceptor retired;
		Acceptor persistent;
		bool removed = false;
		{
			std::lock_guard<std::mutex> lock (m_AcceptorMutex);
			auto it = std::find_if (m_ArmedAcceptors.begin (), m_ArmedAcceptors.end (),
				[token] (const AcceptorRegistration & registration) { return registration.id == token; });
			if (it != m_ArmedAcceptors.end ())
			{
				retired.swap (it->acceptor);
				m_ArmedAcceptors.erase (it);
				return true;
			}
			if (m_Acceptor && m_AcceptorToken == token)
			{
				persistent = std::move (m_Acceptor);
				m_Acceptor = nullptr;
				m_AcceptorToken = 0;
				if (clearOwnerPolicy) ClearAcceptorPolicyLocked ();
				removed = true;
			}
		}
		// Complete the removed persistent callback outside the lock. A
		// stale token never touches a successor or its policy.
		if (removed && persistent) persistent (nullptr);
		return removed;
	}

	StreamingDestination::Acceptor StreamingDestination::TakeArmedAcceptorForTesting (AcceptorToken token)
	{
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		auto it = std::find_if (m_ArmedAcceptors.begin (), m_ArmedAcceptors.end (),
			[token] (const AcceptorRegistration & registration) { return registration.id == token; });
		if (it == m_ArmedAcceptors.end ()) return nullptr;
		auto acceptor = std::move (it->acceptor);
		m_ArmedAcceptors.erase (it);
		return acceptor;
	}

	size_t StreamingDestination::GetNumArmedAcceptorsForTesting () const
	{
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		return m_ArmedAcceptors.size ();
	}

	size_t StreamingDestination::GetNumPendingIncomingForTesting () const
	{
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		return m_PendingIncomingStreams.size ();
	}

	size_t StreamingDestination::GetNumRecentlyClosedForTesting () const
	{
		std::lock_guard<std::mutex> lock (m_RecentlyClosedMutex);
		return m_RecentlyClosed.size ();
	}

	bool StreamingDestination::AddPendingIncomingStream (std::shared_ptr<Stream> stream, bool * admitted)
	{
		if (!stream) return false;
		{
			std::lock_guard<std::mutex> lock (m_AcceptorMutex);
			if (!CanAdmit () || m_PendingIncomingStreams.size () >= MAX_PENDING_INCOMING_BACKLOG) return false;
			m_PendingIncomingStreams.push_back ({ std::move (stream),
				std::chrono::steady_clock::now () + std::chrono::seconds (PENDING_INCOMING_TIMEOUT) });
			// Admission is committed before an external acceptor can run.
			// A throwing callback may already have published its own effects.
			if (admitted) *admitted = true;
		}
		DispatchPendingIncoming ();
		return true;
	}

	void StreamingDestination::PostPendingDispatch ()
	{
		// The registry already owns this destination. An undrained wake
		// must not keep the owning executor alive after detachment.
		std::weak_ptr<StreamingDestination> weak = shared_from_this ();
		boost::asio::post (m_Owner->GetService (),
			[weak, run = m_RunGeneration.load ()]
			{
				if (auto self = weak.lock (); self && self->m_RunGeneration.load () == run)
					self->DispatchPendingIncoming ();
			});
	}

	void StreamingDestination::DispatchPendingIncoming ()
	{
		std::optional<std::chrono::steady_clock::time_point> deadline;
		for (;;)
		{
			std::shared_ptr<Stream> stream;
			Acceptor acceptor;
			bool expired;
			{
				// Decide and dequeue under one lock: a concurrent ResetAcceptor
				// either sees the stream in the queue or the acceptor already
				// took it, never neither.
				std::lock_guard<std::mutex> lock (m_AcceptorMutex);
				if (!CanAdmit ()) return;
				if (m_PendingIncomingStreams.empty ()) break;
				auto & next = m_PendingIncomingStreams.front ();
				expired = next.deadline <= std::chrono::steady_clock::now ();
				if (!expired)
				{
					if (!m_ArmedAcceptors.empty ())
					{
						acceptor = std::move (m_ArmedAcceptors.back ().acceptor);
						m_ArmedAcceptors.pop_back ();
					}
					else if (m_Acceptor)
						acceptor = m_Acceptor;
					else
					{
						deadline = next.deadline;
						break;
					}
				}
				stream = std::move (next.stream);
				m_PendingIncomingStreams.pop_front ();
			}
			// Expired entries never consume an acceptor, including when
			// a delayed wake runs before the ready timeout callback.
			if (expired)
				stream->Close ();
			else
				acceptor (std::move (stream));
		}
		// Only the owning service thread touches the timer.
		const auto generation = ++m_PendingGeneration;
		m_PendingIncomingTimer.cancel ();
		if (deadline)
		{
			m_PendingIncomingTimer.expires_at (*deadline);
			m_PendingIncomingTimer.async_wait (
				[weak = weak_from_this (), generation] (const boost::system::error_code & ec)
				{
					if (ec) return;
					if (auto self = weak.lock (); self && self->m_PendingGeneration == generation && self->CanAdmit ())
						self->DispatchPendingIncoming ();
				});
		}
	}

	void StreamingDestination::SetPongHandler (const PongHandler & handler)
	{
		// Publish an immutable copy: the service thread invokes the handler
		// while BOB/other clients may replace or clear it.
		auto holder = handler ? std::make_shared<const PongHandler> (handler) : nullptr;
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		m_PongHandler = std::move (holder);
	}

	void StreamingDestination::ResetPongHandler ()
	{
		std::lock_guard<std::mutex> lock (m_AcceptorMutex);
		m_PongHandler = nullptr;
	}

	StreamingDestination::AcceptorToken StreamingDestination::AcceptOnce (const Acceptor & acceptor)
	{
		if (!acceptor || !m_Owner) return 0;
		const auto token = AllocateAcceptorToken ();
		try
		{
			// Copy the callable before locking. Its destructor may reenter
			// the destination if publication or wake scheduling fails.
			AcceptorRegistration prepared { token, acceptor };
			std::lock_guard<std::mutex> lock (m_AcceptorMutex);
			if (!CanAdmit ()) return 0;
			m_ArmedAcceptors.push_back (std::move (prepared));
			try
			{
				if (m_AcceptorPostCheckpointForTesting) m_AcceptorPostCheckpointForTesting ();
				PostPendingDispatch ();
			}
			catch (...)
			{
				prepared.acceptor.swap (m_ArmedAcceptors.back ().acceptor);
				m_ArmedAcceptors.pop_back ();
				return 0;
			}
		}
		catch (...)
		{
			return 0;
		}
		return token;
	}

	StreamingDestination::AcceptorToken StreamingDestination::ArmSyncAccept (
		const std::shared_ptr<SyncAcceptState> & state)
	{
		auto weak = weak_from_this ();
		return AcceptOnce (
			[weak, state] (std::shared_ptr<Stream> stream)
			{
				// Pass a copy: the parameter must stay valid for the re-offer below
				// when the waiter already cancelled.
				if (state && state->Deliver (stream)) return;
				// ResetAcceptor can detach the waiter concurrently with
				// cancellation. Its null notification has nothing to re-offer.
				if (!stream) return;
				// The blocking caller already gave up (its timeout raced with the
				// delivery). Re-offer the stream on the service thread instead of
				// dropping it: it goes back to the next acceptor or the backlog.
				auto self = weak.lock ();
				if (!self) return;
				boost::asio::post (self->GetOwner ()->GetService (),
					[self, stream] ()
					{
						// A full backlog is the only way this can fail; answer the
						// peer with a RESET instead of dropping an established
						// connection silently.
						if (stream->GetStatus () != eStreamStatusTerminated
							&& !self->AddPendingIncomingStream (stream))
							stream->AbortWithReset ();
					});
			});
	}

	std::shared_ptr<Stream> StreamingDestination::AcceptStream (int timeout)
	{
		if (m_Owner && m_Owner->GetService ().get_executor ().running_in_this_thread ())
		{
			// Blocking here deadlocks: the acceptor is invoked on this very
			// thread, so the wait could never be completed.
			LogPrint (eLogError, "Streaming: AcceptStream called from the destination service thread");
			return nullptr;
		}
		auto state = std::make_shared<SyncAcceptState> ();
		auto token = ArmSyncAccept (state);
		if (!token) return nullptr;
		if (state->Wait (timeout)) return state->GetStream ();
		// Timed out. Cancel first and unlink afterwards: when the
		// cancellation wins, no invocation can reach this wait any more and
		// the armSyncAccept callback re-offers any stream it may still
		// receive. When a delivery won the race the stream exists and is
		// returned, never dropped.
		if (state->Cancel ())
		{
			RemoveAcceptor (token);
			return nullptr;
		}
		return state->GetStream ();
	}

	void StreamingDestination::HandleDataMessagePayload (uint16_t fromPort, uint16_t toPort, const uint8_t * buf,
		size_t len, i2p::garlic::ECIESX25519AEADRatchetSession * from)
	{
		if (!buf || len < 20 || len > MAX_COMPRESSED_PACKET_SIZE)
		{
			LogPrint (eLogWarning, "Streaming: Data message payload size ", len, " is out of bounds");
			return;
		}
		// The port fields belong to the Data message and to the stream
		// created from a SYN in this call. Everything here runs on the
		// destination service thread.
		m_LastFromPort = fromPort;
		m_LastToPort = toPort;
		HandleDataMessagePayload (buf, len, from);
	}

	void StreamingDestination::HandleDataMessagePayload (
		const uint8_t * buf, size_t len, i2p::garlic::ECIESX25519AEADRatchetSession * from)
	{
		// A maximum-size uncompressed packet is at most 23 bytes shorter
		// than its gzip representation. Reject larger input before
		// allocating a pooled packet or starting inflate.
		if (!buf || len < 20 || len > MAX_COMPRESSED_PACKET_SIZE)
		{
			LogPrint (eLogWarning, "Streaming: Data message payload size ", len, " is out of bounds");
			return;
		}
		// unzip it
		std::unique_ptr<Packet> pending (NewPacket ());
		auto * uncompressed = pending.get ();
		uncompressed->offset = 0;
		if (m_Inflator.InflateChecked (buf, len, uncompressed->buf, MAX_PACKET_SIZE, uncompressed->len)
			&& uncompressed->len)
		{
			uncompressed->from = from;
			HandleNextPacket (pending.release ());
		}
		else
			DeletePacket (pending.release ());
	}

	std::shared_ptr<I2NPMessage> StreamingDestination::CreateDataMessage (const uint8_t * payload, size_t len,
		uint16_t toPort, bool checksum, bool gzip, std::optional<uint16_t> replyPort)
	{
		// Apply the receive ceiling before compression or narrowing.
		if (!payload || !len || len > MAX_PACKET_SIZE) return nullptr;
		size_t size;
		auto msg = (len <= STREAMING_MTU_RATCHETS) ? m_I2NPMsgsPool.AcquireShared () : NewI2NPMessage ();
		uint8_t * buf = msg->GetPayload ();
		buf += 4; // reserve for length
		msg->len += 4;

		if (m_Gzip || gzip)
			size = m_Deflator.Deflate (payload, len, buf, msg->maxLen - msg->len);
		else
			size = i2p::data::GzipNoCompression (payload, static_cast<uint16_t> (len), buf, msg->maxLen - msg->len);

		if (size)
		{
			htobe32buf (msg->GetPayload (), static_cast<uint32_t> (size)); // length
			htobe16buf (buf + 4, replyPort.value_or (m_LocalPort)); // source port
			htobe16buf (buf + 6, toPort); // destination port
			buf[9] = i2p::client::PROTOCOL_TYPE_STREAMING; // streaming protocol
			msg->len += size;
			msg->FillI2NPMessageHeader (eI2NPData, m_Owner->GetRng () (), checksum);
		}
		else
			msg = nullptr;
		return msg;
	}

	uint32_t StreamingDestination::GetRandom ()
	{
		return m_Owner ? m_Owner->GetRng () () : i2p::crypto::RandomUInt32 ();
	}
}
}
