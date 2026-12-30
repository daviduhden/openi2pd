/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SOCKS.
 *
 * Declares the SOCKS acceptor, upstream-proxy configuration, UDP port
 * pool, the local RFC 1929 username/password authenticator, the fixed
 * success replies and the bounded virtual IPv4 mapping used for
 * torsocks-style resolution.
 *
 */

#ifndef SOCKS_H__
#define SOCKS_H__

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <set>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <cstddef>
#include <boost/asio.hpp>
#include <mutex>
#include "I2PService.h"
#include "SOCKSAddress.h"
// ProxySecretEquals() and the shared 255-byte field bound are declared
// by the HTTP proxy header so both local proxy authenticators use one
// comparison and one limit instead of two copies of a security
// primitive.
#include "HTTPProxy.h"

namespace i2p
{
namespace proxy
{
	enum class SocksExitMode
	{
		Disabled,
		Local,
		Socks5,
		Connect
	};

	/// Select the upstream transport before opening the listener.
	/// An I2P name may never reach the TCP resolver.
	SocksExitMode SelectSocksExit (std::string_view address, std::string_view type);

	/// Single-use, serialized Streaming exit negotiation. The caller
	/// sends PendingWrite after Write and feeds at most 4096 bytes
	/// per reply. Bytes after success belong to the browser.
	class SocksExitHandshake
	{
	public:
		enum class Step
		{
			Write,
			Read,
			Ready,
			Failed
		};
		Step Start (SocksExitMode mode, std::string_view host, uint16_t port);
		Step Feed (std::string_view data);
		std::string_view PendingWrite () const { return m_Write; }
		const std::string & Payload () const { return m_Payload; }

	private:
		enum class Phase
		{
			New,
			Method,
			Reply,
			Http,
			Done
		};
		Phase m_Phase = Phase::New;
		std::string m_Write, m_Request, m_Input, m_Payload;
		Step Fail ()
		{
			m_Phase = Phase::Done;
			return Step::Failed;
		}
	};

	/* RFC 1929 ULEN/PLEN ceiling. */
	inline constexpr std::size_t SOCKS_AUTH_MAX_FIELD_SIZE = PROXY_AUTH_MAX_FIELD_SIZE;

	/* Fixed receive buffer for one decoded username or password. */
	inline constexpr std::size_t SOCKS_AUTH_BUFFER_SIZE = SOCKS_AUTH_MAX_FIELD_SIZE + 1;

	/*
	 * Success replies.
	 *
	 * I2P streams have no bound IP endpoint. Use the same CONNECT
	 * sentinel as I2P Java. A UDP association reports its concrete
	 * relay address, including on a wildcard TCP listener.
	 */
	inline constexpr std::uint32_t SOCKS5_REPLY_LOOPBACK_ADDRESS = 0x7F000001; // 127.0.0.1
	inline constexpr std::uint16_t SOCKS5_CONNECT_REPLY_PORT = 1;
	// Tor RESOLVE mirrors Java SOCKS5Server's fixed BND.PORT=1, not the
	// requested service port.
	inline constexpr std::uint16_t SOCKS5_RESOLVE_REPLY_PORT = 1;

	/* `05 00 00 01 7F 00 00 01 00 01` (CONNECT succeeded). */
	inline std::array<std::uint8_t, 10> SOCKS5ConnectSuccessReply () noexcept
	{
		return { 0x05, 0x00, 0x00, 0x01, 0x7f, 0x00, 0x00, 0x01, 0x00, SOCKS5_CONNECT_REPLY_PORT };
	}

	/*
	 * `05 00 00 01 7F 00 00 01 &lt;port&gt;` (UDP ASSOCIATE succeeded).
	 */
	inline std::array<std::uint8_t, 10> SOCKS5UdpAssociateReply (std::uint16_t port) noexcept
	{
		return { 0x05, 0x00, 0x00, 0x01, 0x7f, 0x00, 0x00, 0x01, static_cast<std::uint8_t> (port >> 8),
			static_cast<std::uint8_t> (port & 0xff) };
	}

	/// Return the exact serialized length. No truncated or wildcard
	/// success reply can be published to the control channel.
	inline std::size_t SOCKS5UdpAssociateReply (
		const boost::asio::ip::udp::endpoint & relay, std::span<std::uint8_t> output)
	{
		const auto ip = relay.address ();
		const auto port = relay.port ();
		const std::size_t size = ip.is_v4 () ? 10 : 22;
		if (!port || ip.is_unspecified () || output.size () < size) return 0;
		const auto header = SOCKS5UdpAssociateReply (port);
		std::copy_n (header.begin (), 4, output.begin ());
		if (ip.is_v4 ())
		{
			const auto bytes = ip.to_v4 ().to_bytes ();
			std::copy (bytes.begin (), bytes.end (), output.begin () + 4);
		}
		else
		{
			output[3] = 4;
			const auto bytes = ip.to_v6 ().to_bytes ();
			std::copy (bytes.begin (), bytes.end (), output.begin () + 4);
		}
		output[size - 2] = header[8];
		output[size - 1] = header[9];
		return size;
	}

	/// RFC 1928 section 7 requires the source address of the TCP
	/// peer. A zero bind hint leaves only the UDP port to learn.
	class SocksUDPClient
	{
	public:
		SocksUDPClient (const boost::asio::ip::address & peer, uint16_t port) : m_Expected (peer, port) {}

		bool Accepts (const boost::asio::ip::udp::endpoint & sender) const
		{
			return sender.port () && !m_Expected.address ().is_unspecified ()
				&& sender.address () == m_Expected.address ()
				&& (!m_Expected.port () || m_Expected.port () == sender.port ());
		}

		/// Commit only after validating the datagram and admitting its send.
		bool Bind (const boost::asio::ip::udp::endpoint & sender)
		{
			if (!Accepts (sender)) return false;
			m_Expected = sender;
			return true;
		}

	private:
		boost::asio::ip::udp::endpoint m_Expected;
	};

	/// Choose a nonprivileged port. Return zero on exhaustion, even
	/// when scanning from the last representable port.
	inline std::uint16_t NextSocksUDPPort (std::uint16_t start, const std::set<std::uint16_t> & held)
	{
		constexpr unsigned first = 1024, last = 65535;
		unsigned port = std::max<unsigned> (first, start);
		for (unsigned left = last - first + 1; left; --left)
		{
			const auto candidate = static_cast<std::uint16_t> (port);
			if (!held.contains (candidate)) return candidate;
			port = port == last ? first : port + 1;
		}
		return 0;
	}

	/*
	 * RFC 1928 UDP relay limits. A SOCKS UDP datagram carries a 2-byte
	 * RSV, a 1-byte FRAG, a 1-byte ATYP, a bounded address and a 2-byte
	 * port before the I2P payload. The ceiling keeps one request plus its
	 * header within the local 32 KiB I2P datagram payload bound.
	 */
	inline constexpr std::size_t SOCKS_UDP_HEADER_MAX_SIZE = 7 + SOCKS_MAX_HOSTNAME_SIZE;
	inline constexpr std::size_t SOCKS_UDP_MAX_PACKET_SIZE = 32768 + SOCKS_UDP_HEADER_MAX_SIZE;
	inline constexpr std::size_t SOCKS_UDP_MAX_REPLY_MAPPINGS = 128;
	inline constexpr std::uint64_t SOCKS_UDP_REPLY_MAPPING_TTL_MS = 5 * 60 * 1000;

	/*
	 * One decoded RFC 1928 UDP request. `header` retains the exact
	 * request header bytes for the reply mapping, `host` is the decoded
	 * textual destination (IPv4/IPv6 literal or domain name), and
	 * `payload` borrows the bytes following the header.
	 */
	struct SocksUDPRequest
	{
		std::array<std::uint8_t, SOCKS_UDP_HEADER_MAX_SIZE> header { };
		std::size_t headerLength = 0;
		std::string host;
		std::uint16_t port = 0;
		std::span<const std::uint8_t> payload;
		/// Client-supplied names use the public address book.
		/// Only configured tunnels may resolve private bindings.
		std::shared_ptr<const i2p::client::Address> Resolve (i2p::client::AddressBook & book) const;
	};

	/*
	 * Parse one UDP request datagram. RSV must be zero, fragmentation is
	 * rejected (FRAG != 0), and ATYP must be IPv4, domain or IPv6 with
	 * the exact header length present. Oversized packets, empty domain
	 * names, embedded NUL/control bytes and trailing-less/truncated
	 * headers are refused. No network lookup is performed here.
	 */
	bool ParseSocksUDPRequest (std::span<const std::uint8_t> packet, SocksUDPRequest & request);

	/*
	 * Per-datagram destinations are I2P-only: the relay requires a
	 * `.i2p` host name with a nonzero port and applies the shared
	 * clearnet/private denial predicate. IP literals and clearnet names
	 * are never resolved or forwarded.
	 */
	bool IsSocksUDPRequestTargetAllowed (std::string_view host, std::uint16_t port);

	/*
	 * The UDP ASSOCIATE request target is the client's expected bind
	 * endpoint, not a destination. The relay allocates its own local
	 * endpoint, so 0.0.0.0/:: and other valid bind hints are accepted
	 * without applying the per-datagram I2P destination rule.
	 */
	inline bool IsSocksUDPAssociateTargetAllowed (std::string_view host) noexcept
	{
		if (host.empty () || host.size () > SOCKS_MAX_HOSTNAME_SIZE) return false;
		for (unsigned char c : host)
			if (c <= 0x20 || c >= 0x7f) return false;
		return true;
	}

	/*
	 * Wrap a reply with a validated SOCKS UDP header. The output must
	 * fit in SOCKS_UDP_MAX_PACKET_SIZE; an invalid header or oversized
	 * result returns false without writing output.
	 */
	bool BuildSocksUDPReply (std::span<const std::uint8_t> header, std::span<const std::uint8_t> payload,
		std::vector<std::uint8_t> & output);

	/*
	 * Bounded reply mapping for one UDP association. Entries are keyed
	 * by destination identity and port and retain the request header
	 * and the client UDP return endpoint. Expired entries are purged on
	 * access, the size is capped at SOCKS_UDP_MAX_REPLY_MAPPINGS, and
	 * the oldest entry is evicted when full. The mutex makes the map
	 * safe from the local UDP receive and I2P receive callbacks.
	 */
	class SocksUDPReplyMap
	{
	public:
		struct Entry
		{
			std::vector<std::uint8_t> header;
			boost::asio::ip::udp::endpoint client;
			std::uint64_t updatedMs = 0;
		};

		bool Bind (const i2p::data::IdentHash & identity, std::uint16_t port, std::span<const std::uint8_t> header,
			const boost::asio::ip::udp::endpoint & client, std::uint64_t nowMs);
		bool Lookup (
			const i2p::data::IdentHash & identity, std::uint16_t port, Entry & entry, std::uint64_t nowMs) const;
		bool Remove (const i2p::data::IdentHash & identity, std::uint16_t port);
		void Clear ();
		std::size_t Size () const;

	private:
		using Key = std::pair<i2p::data::IdentHash, std::uint16_t>;
		void PurgeExpiredLocked (std::uint64_t nowMs) const;
		mutable std::mutex m_Mutex;
		mutable std::map<Key, Entry> m_Entries;
	};

	/*
	 * Bounds for the torsocks RESOLVE cache, matching I2P Java
	 * LHMCache(256).
	 */
	inline constexpr std::size_t SOCKS_RESOLVE_CACHE_MAX_ENTRIES = 256;
	inline constexpr std::uint64_t SOCKS_RESOLVE_CACHE_TTL_MS = 10 * 60 * 1000;
	/* 255.0.0.0/8 is reserved and can never name a real host. */
	inline constexpr std::uint32_t SOCKS_RESOLVE_FAKE_PREFIX = 0xFF000000;

	namespace socks_detail
	{
		inline std::uint64_t LoadLe64 (const std::uint8_t * data) noexcept
		{
			std::uint64_t value = 0;
			for (unsigned int i = 0; i < 8; ++i) value |= static_cast<std::uint64_t> (data[i]) << (i * 8);
			return value;
		}

		inline void StoreLe64 (std::uint64_t value, std::uint8_t * out) noexcept
		{
			for (unsigned int i = 0; i < 8; ++i) out[i] = static_cast<std::uint8_t> (value >> (i * 8));
		}

		inline std::uint64_t RotateLeft (std::uint64_t value, int bits) noexcept
		{
			return (value << bits) | (value >> (64 - bits));
		}

		inline void SipRound (std::uint64_t & v0, std::uint64_t & v1, std::uint64_t & v2, std::uint64_t & v3) noexcept
		{
			v0 += v1;
			v1 = RotateLeft (v1, 13);
			v1 ^= v0;
			v0 = RotateLeft (v0, 32);
			v2 += v3;
			v3 = RotateLeft (v3, 16);
			v3 ^= v2;
			v0 += v3;
			v3 = RotateLeft (v3, 21);
			v3 ^= v0;
			v2 += v1;
			v1 = RotateLeft (v1, 17);
			v1 ^= v2;
			v2 = RotateLeft (v2, 32);
		}

		/*
		 * SipHash-2-4 over a 128-bit key. The project-owned implementation is
		 * used here rather than the provider-backed one because the fake-IP
		 * derivation must stay identical across OpenSSL and LibreSSL builds;
		 * the output is a routing hint, not a secret.
		 */
		inline std::uint64_t SipHash24 (const std::uint8_t * key, const std::uint8_t * data, std::size_t size) noexcept
		{
			std::uint64_t v0 = 0x736f6d6570736575ULL;
			std::uint64_t v1 = 0x646f72616e646f6dULL;
			std::uint64_t v2 = 0x6c7967656e657261ULL;
			std::uint64_t v3 = 0x7465646279746573ULL;
			const std::uint64_t k0 = LoadLe64 (key);
			const std::uint64_t k1 = LoadLe64 (key + 8);
			v3 ^= k1;
			v2 ^= k0;
			v1 ^= k1;
			v0 ^= k0;

			const std::size_t blocks = size / 8;
			for (std::size_t i = 0; i < blocks; ++i)
			{
				const std::uint64_t message = LoadLe64 (data + i * 8);
				v3 ^= message;
				for (int round = 0; round < 2; ++round) SipRound (v0, v1, v2, v3);
				v0 ^= message;
			}

			std::uint64_t tail = static_cast<std::uint64_t> (size) << 56;
			const std::size_t remaining = size & 7u;
			for (std::size_t i = 0; i < remaining; ++i)
				tail |= static_cast<std::uint64_t> (data[blocks * 8 + i]) << (i * 8);
			v3 ^= tail;
			for (int round = 0; round < 2; ++round) SipRound (v0, v1, v2, v3);
			v0 ^= tail;
			v2 ^= 0xff;
			for (int round = 0; round < 4; ++round) SipRound (v0, v1, v2, v3);
			return v0 ^ v1 ^ v2 ^ v3;
		}
	} // namespace socks_detail

	/*
	 * Deterministic fake IPv4 for a destination: 255.a.b.c derived from a
	 * keyed SipHash of the name. The mapping is stable for the process
	 * lifetime and never overlaps a routable address.
	 */
	inline boost::asio::ip::address_v4 SocksFakeIPv4Address (
		std::string_view destination, const std::array<std::uint8_t, 16> & key) noexcept
	{
		const auto hash = socks_detail::SipHash24 (
			key.data (), reinterpret_cast<const std::uint8_t *> (destination.data ()), destination.size ());
		const auto low = static_cast<std::uint32_t> (hash & 0x00ffffffu);
		return boost::asio::ip::address_v4 (SOCKS_RESOLVE_FAKE_PREFIX | low);
	}

	/*
	 * Bounded, mutex-guarded cache for torsocks RESOLVE.
	 *
	 * A lookup maps a fake IPv4 back to the destination name, and an
	 * insert maps the name to its fake IPv4. Entries expire after
	 * SOCKS_RESOLVE_CACHE_TTL_MS and the cache never holds more than
	 * SOCKS_RESOLVE_CACHE_MAX_ENTRIES entries; the entry that expires
	 * first is evicted when every entry is still live.
	 */
	class SocksResolveCache
	{
	public:
		explicit SocksResolveCache (std::array<std::uint8_t, 16> key = { }) noexcept
			: m_Key (key)
		{
		}

		void SetKey (const std::array<std::uint8_t, 16> & key) noexcept
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			m_Key = key;
		}

		/* Insert or refresh @a destination and return its fake address. */
		boost::asio::ip::address_v4 Insert (std::string_view destination, std::uint64_t nowMs)
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			const auto address = SocksFakeIPv4Address (destination, m_Key);
			PurgeExpiredLocked (nowMs);

			const auto key = address.to_uint ();
			auto existing = m_Entries.find (key);
			if (existing != m_Entries.end ())
			{
				// A collision between two different names is possible; the
				// newest RESOLVE wins and the stale mapping is dropped.
				if (std::string_view (existing->second.host) != destination)
					LogPrint (eLogWarning, "SOCKS: resolve cache collision, replacing an entry");
				existing->second.host.assign (destination);
				existing->second.expiresMs = nowMs + SOCKS_RESOLVE_CACHE_TTL_MS;
				return address;
			}
			if (m_Entries.size () >= SOCKS_RESOLVE_CACHE_MAX_ENTRIES)
			{
				auto oldest = m_Entries.begin ();
				for (auto it = m_Entries.begin (); it != m_Entries.end (); ++it)
					if (it->second.expiresMs < oldest->second.expiresMs) oldest = it;
				m_Entries.erase (oldest);
			}
			Entry entry;
			entry.host.assign (destination);
			entry.expiresMs = nowMs + SOCKS_RESOLVE_CACHE_TTL_MS;
			m_Entries.emplace (key, std::move (entry));
			return address;
		}

		/* @return the live destination for @a address, or empty. */
		std::string Lookup (const boost::asio::ip::address_v4 & address, std::uint64_t nowMs) const
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			auto it = m_Entries.find (address.to_uint ());
			if (it == m_Entries.end ()) return { };
			if (it->second.expiresMs <= nowMs)
			{
				m_Entries.erase (it);
				return { };
			}
			return it->second.host;
		}

		std::size_t Size () const
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			return m_Entries.size ();
		}

		void Clear ()
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			m_Entries.clear ();
		}

	private:
		struct Entry
		{
			std::string host;
			std::uint64_t expiresMs = 0;
		};

		void PurgeExpiredLocked (std::uint64_t nowMs)
		{
			for (auto it = m_Entries.begin (); it != m_Entries.end ();)
			{
				if (it->second.expiresMs <= nowMs)
					it = m_Entries.erase (it);
				else
					++it;
			}
		}

		mutable std::mutex m_Mutex;
		mutable std::map<std::uint32_t, Entry> m_Entries;
		std::array<std::uint8_t, 16> m_Key { };
	};

	/*
	 * Java-compatible `ipmapping.<ip>=<domain>` mappings.
	 *
	 * An entry maps one canonical dotted-decimal IPv4 address to a
	 * validated ASCII host name. The mapping is an operator routing hint
	 * like I2P Java `SOCKSServer.getMappedDomainNameForIP()`; it performs
	 * no lookup, DNS query or name-resolution side effect. Entries are
	 * bounded, duplicate keys replace the previous value and invalid
	 * input is rejected without changing the table.
	 */
	inline constexpr std::size_t SOCKS_IP_MAPPING_MAX_ENTRIES = 256;
	inline constexpr std::string_view SOCKS_IP_MAPPING_PREFIX = "ipmapping.";

	/// Parse a strict canonical dotted-decimal IPv4 address.
	bool ParseSocksMappingIpv4 (std::string_view ip, std::uint32_t & address) noexcept;
	/// Validate a mapped host name without resolving it.
	bool IsValidSocksMappingDomain (std::string_view domain) noexcept;

	class SocksIpMapping
	{
	public:
		/// Add or replace one mapping. Returns false on invalid input or
		/// when the entry table is already full.
		bool Add (std::string_view ip, std::string_view domain);
		/*
		 * Consume one section option. `matched` reports whether @a key
		 * carries the `ipmapping.` prefix; when false the option is left
		 * to another consumer. A matched invalid entry returns false.
		 */
		bool AddOption (std::string_view key, std::string_view value, bool & matched);
		/// Return the mapped domain for a canonical IPv4 string, or empty.
		std::string Lookup (std::string_view ip) const;
		std::size_t Size () const noexcept { return m_Entries.size (); }
		bool Empty () const noexcept { return m_Entries.empty (); }
		void Clear () noexcept { m_Entries.clear (); }

	private:
		std::map<std::uint32_t, std::string> m_Entries;
	};

	/*
	 * @return true when an RFC 1929 field length (taken from ULEN/PLEN or
	 *         from the configured credential) is acceptable: 1..255 bytes.
	 */
	constexpr bool SOCKSUserPassFieldValid (std::size_t length) noexcept
	{
		return length >= 1 && length <= SOCKS_AUTH_MAX_FIELD_SIZE;
	}

	enum class SOCKSAuthMethodChoice
	{
		/* Method 0x00: proceed without a credential exchange. */
		None,
		/* Method 0x02: the RFC 1929 username/password sub-negotiation. */
		UserPass,
		/*
		 * Method 0xFF: reply and close; no offered method can be satisfied.
		 */
		Unacceptable
	};

	/*
	 * RFC 1929 method selection.
	 *
	 * With local authentication enabled only a verifiable credential
	 * exchange is acceptable (0x02). Without it, only 0x00 is acceptable:
	 * a client that offers nothing but 0x02 must not be let through,
	 * because the proxy has no credential to compare against and would
	 * otherwise accept arbitrary input.
	 */
	constexpr SOCKSAuthMethodChoice SOCKSChooseAuthMethod (
		bool auth_enabled, bool offered_none, bool offered_userpass) noexcept
	{
		if (auth_enabled)
			return offered_userpass ? SOCKSAuthMethodChoice::UserPass : SOCKSAuthMethodChoice::Unacceptable;
		return offered_none ? SOCKSAuthMethodChoice::None : SOCKSAuthMethodChoice::Unacceptable;
	}

	/*
	 * Local SOCKS5 username/password credential. Same fail-closed contract
	 * as ProxyBasicAuth: `enabled` with an empty or oversized field denies
	 * every client instead of accepting arbitrary credentials.
	 */
	struct SOCKSUserPassAuth
	{
		bool enabled = false;
		std::string username;
		std::string password;

		bool IsEnabled () const noexcept { return enabled; }

		bool HasUsableCredentials () const noexcept
		{
			return enabled && SOCKSUserPassFieldValid (username.size ()) && SOCKSUserPassFieldValid (password.size ());
		}

		bool Verify (std::string_view user, std::string_view password_provided) const noexcept
		{
			if (!HasUsableCredentials ()) return false;
			// Both fields are always compared; a mismatch counter keeps the
			// evaluation free of a short-circuit.
			unsigned int mismatches = 0;
			if (!ProxySecretEquals (username, user)) ++mismatches;
			if (!ProxySecretEquals (password, password_provided)) ++mismatches;
			return mismatches == 0;
		}
	};

	/// SOCKS listener with optional local authentication and upstream
	/// proxy. The resolve cache maps fake IPv4 hints back to destination
	/// names; those hints do not authorize or identify a remote peer.
	class SOCKSServer : public i2p::client::TCPIPAcceptor
	{
	public:
		SOCKSServer (const std::string & name, const std::string & address, uint16_t port, bool outEnable,
			const std::string & outAddress, uint16_t outPort,
			std::shared_ptr<i2p::client::ClientDestination> localDestination = nullptr,
			std::string_view outType = "auto", ProxyAuthScope authScope = ProxyAuthScope::Global);
		~SOCKSServer () { };

		/// Set only before publishing the listener. Restricts the
		/// command set to I2P CONNECT with plaintext IRC filtering.
		void EnableIRCFilter () { m_FilterIRC = true; }
		bool FiltersIRC () const { return m_FilterIRC; }
		/// Configure only before Start. Throws on an invalid mode.
		void SetUpstreamProxy (const std::string & addr, uint16_t port, std::string_view type = "auto");
		/// Install Java-compatible IPv4-to-domain mappings before Start.
		/// Changing mappings on a running listener throws.
		void SetIpMappings (const SocksIpMapping & mappings);
		const SocksIpMapping & GetIpMappings () const noexcept { return m_IpMappings; }
		SocksExitMode ExitMode () const noexcept { return m_ExitMode; }
		/// Reserve a candidate until teardown or a failed bind. Zero
		/// indicates exhaustion. Bind on the accepted TCP local address.
		boost::asio::ip::udp::endpoint GetNextLocalUDPEndpoint ();
		/// Return a relay port allocated by GetNextLocalUDPEndpoint() so a
		/// later client can reuse it. Must not be called twice for one
		/// association.
		void ReleaseLocalUDPPort (uint16_t port);

		/*
		 * Torsocks RESOLVE mapping. A fake address is 255/8 and expires after
		 * SOCKS_RESOLVE_CACHE_TTL_MS; the cache holds at most 256 entries.
		 * GetResolvedAddress() returns a copy because the cache is guarded
		 * and may evict the entry at any time.
		 */
		std::string GetResolvedAddress (const boost::asio::ip::address_v4 & addr) const;
		boost::asio::ip::address_v4 ResolveAddress (std::string_view resolved);
		bool HasResolvedAddresses () const { return m_ResolveCache.Size () != 0; }
		std::size_t GetResolvedAddressCount () const { return m_ResolveCache.Size (); }

		/*
		 * Local SOCKS5 authentication state. In the default Global scope
		 * the constructor reads `socksproxy.auth.enabled`,
		 * `socksproxy.auth.username` and `socksproxy.auth.password`;
		 * explicit tunnel sections use Section scope and configure only
		 * their own `auth.*` values through SetAuth(). Handlers snapshot
		 * the state when accepted.
		 */
		const SOCKSUserPassAuth & GetAuth () const { return m_Auth; }
		void SetAuth (std::string username, std::string password);

	protected:
		// Implements TCPIPAcceptor
		std::shared_ptr<i2p::client::I2PServiceHandler> CreateHandler (
			std::shared_ptr<boost::asio::ip::tcp::socket> socket) override;
		const char * GetName () const override { return m_Name.c_str (); }

	private:
		std::string m_Name;
		std::string m_UpstreamProxyAddress;
		uint16_t m_UpstreamProxyPort = 0;
		SocksExitMode m_ExitMode = SocksExitMode::Disabled;
		bool m_FilterIRC = false;
		SOCKSUserPassAuth m_Auth;
		SocksIpMapping m_IpMappings;
		std::mutex m_UDPPortsMutex;
		std::set<uint16_t> m_UDPPorts;
		SocksResolveCache m_ResolveCache;
	};

	typedef SOCKSServer SOCKSProxy;
}
}
#endif
