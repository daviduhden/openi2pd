/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: RouterInfo.
 *
 * RouterInfo parsing, serialization and capability model: identity,
 * NTCP2/SSU2 addresses for IPv4, IPv6 and mesh, caps, congestion,
 * introducers, transport bitmasks and family signatures, bounded by
 * Java-compatible size, address and introducer limits. LocalRouterInfo
 * rebuilds and signs the published descriptor; instances are
 * non-copyable, keep their signed buffer behind a mutex and publish
 * transport and profile state atomically for concurrent readers.
 *
 */

#ifndef ROUTER_INFO_H__
#define ROUTER_INFO_H__

#include <inttypes.h>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <map>
#include <vector>
#include <array>
#include <iostream>
#include <memory>
#include <atomic>
#include <mutex>
#include <utility>
#include <boost/asio.hpp>
#include "AtomicSharedPtr.h"
#include "Identity.h"
#include "SSU2Signature.h"
#include "Profiling.h"
#include "Family.h"

namespace i2p
{
class RouterContext;
namespace data
{
	const char ROUTER_INFO_PROPERTY_LEASESETS[] = "netdb.knownLeaseSets";
	const char ROUTER_INFO_PROPERTY_ROUTERS[] = "netdb.knownRouters";
	const char ROUTER_INFO_PROPERTY_NETID[] = "netId";
	const char ROUTER_INFO_PROPERTY_VERSION[] = "router.version";
	const char ROUTER_INFO_PROPERTY_FAMILY[] = "family";
	const char ROUTER_INFO_PROPERTY_FAMILY_SIG[] = "family.sig";

	const char CAPS_FLAG_FLOODFILL = 'f';
	const char CAPS_FLAG_HIDDEN = 'H';
	const char CAPS_FLAG_REACHABLE = 'R';
	const char CAPS_FLAG_UNREACHABLE = 'U';
	/* bandwidth flags */
	const char CAPS_FLAG_LOW_BANDWIDTH1 = 'K'; /*   < 12 KBps */
	const char CAPS_FLAG_LOW_BANDWIDTH2 = 'L'; /*  12-48 KBps */
	const char CAPS_FLAG_LOW_BANDWIDTH3 = 'M'; /*  48-64 KBps */
	const char CAPS_FLAG_LOW_BANDWIDTH4 = 'N'; /*  64-128 KBps */
	const char CAPS_FLAG_HIGH_BANDWIDTH = 'O'; /* 128-256 KBps */
	const char CAPS_FLAG_EXTRA_BANDWIDTH1 = 'P'; /* 256-2048 KBps */
	const char CAPS_FLAG_EXTRA_BANDWIDTH2 = 'X'; /*   > 2048 KBps */
	// bandwidth limits in kBps
	const uint32_t LOW_BANDWIDTH_LIMIT = 48;
	const uint32_t HIGH_BANDWIDTH_LIMIT = 256;
	const uint32_t EXTRA_BANDWIDTH_LIMIT = 2048;
	// congesion flags
	const char CAPS_FLAG_MEDIUM_CONGESTION = 'D';
	const char CAPS_FLAG_HIGH_CONGESTION = 'E';
	const char CAPS_FLAG_REJECT_ALL_CONGESTION = 'G';

	const char CAPS_FLAG_V4 = '4';
	const char CAPS_FLAG_V6 = '6';
	const char CAPS_FLAG_SSU2_TESTING = 'B';
	const char CAPS_FLAG_SSU2_INTRODUCER = 'C';

	const uint8_t COST_NTCP2_PUBLISHED = 3;
	const uint8_t COST_NTCP2_NON_PUBLISHED = 14;
	const uint8_t COST_SSU2_DIRECT = 8;
	const uint8_t COST_SSU2_NON_PUBLISHED = 15;

	// I2P Java RouterInfo.MAX_UNCOMPRESSED_SIZE is 4096 (RouterInfo.java,
	// 2.13.0). Keep the same upper bound so a valid Java RouterInfo with
	// many address properties is not rejected by the C++ parser. NTCP2's
	// on-wire handshake still limits its own RI payload independently.
	const size_t MAX_RI_BUFFER_SIZE = 4096;
	// Largest defined I2P signature (RSA-4096). LocalRouterInfo signs its
	// re-serialized body into a scratch buffer of this size before the
	// bytes are installed, so the reserved space does not depend on which
	// key actually signed.
	const size_t MAX_RI_SIGNATURE_SIZE = 512;
	// I2P Java RouterInfo.MAX_ADDRESSES is 16 (RouterInfo.java, 2.13.0).
	// Reject excess address entries before parsing rather than relying on
	// the RouterInfo byte cap to bound the loop.
	const uint8_t MAX_RI_ADDRESSES = 16;
	// SSU2 RouterAddress introducer options are ih[0-2], iexp[0-2] and
	// itag[0-2]. Java UDPAddress.MAX_INTRODUCERS is 3 (2.13.0).
	const uint8_t MAX_RI_INTRODUCERS = 3;
	// SSU2 spec, MTU section: 1280 is the minimum for both IPv4 and IPv6.
	// ML-KEM-768 handshakes need 1318 (IPv4) or 1338 (IPv6); Java rejects
	// a published SSU2 address below those values for pq=4.
	const int MIN_SSU2_MTU = 1280;
	const int MIN_SSU2_MLKEM768_MTU_IPV4 = 1318;
	const int MIN_SSU2_MLKEM768_MTU_IPV6 = 1338;
	const int HIGH_CONGESTION_INTERVAL = 15 * 60; // in seconds, 15 minutes
	const int INTRODUCER_UPDATE_INTERVAL = 20 * 60 * 1000; // in milliseconds, 20 minutes

	/// Router identity, signed descriptor bytes and advertised transport
	/// addresses. Address snapshots use shared ownership so selection can
	/// outlive a map lookup; the SSU introducer list has its own
	/// synchronization contract.
	/// @see https://i2p.net/en/docs/specs/common-structures/
	class RouterInfo : public RoutingDestination
	{
	public:
		enum SupportedTransportsIdx
		{
			eNTCP2V4Idx = 0,
			eNTCP2V6Idx,
			eSSU2V4Idx,
			eSSU2V6Idx,
			eNTCP2V6MeshIdx,
			eNumTransports
		};

#define TransportBit(tr) e##tr = (1 << e##tr##Idx)

		enum SupportedTransports
		{
			TransportBit (NTCP2V4), // 0x01
			TransportBit (NTCP2V6), // 0x02
			TransportBit (SSU2V4), // 0x04
			TransportBit (SSU2V6), // 0x08
			TransportBit (NTCP2V6Mesh), // 0x10
			eAllTransports = 0xFF
		};
		typedef uint8_t CompatibleTransports;

		enum Caps
		{
			eFloodfill = 0x01,
			eHighBandwidth = 0x02,
			eExtraBandwidth = 0x04,
			eReachable = 0x08,
			eHidden = 0x10,
			eUnreachable = 0x20
		};

		enum Congestion
		{
			eLowCongestion = 0,
			eMediumCongestion,
			eHighCongestion,
			eRejectAll
		};

		enum AddressCaps
		{
			eV4 = 0x01,
			eV6 = 0x02,
			eSSUTesting = 0x04,
			eSSUIntroducer = 0x08
		};

		enum TransportStyle
		{
			eTransportUnknown = 0,
			eTransportNTCP2,
			eTransportSSU2
		};

		struct Introducer
		{
			Introducer ()
				: iTag (0)
				, iExp (0)
			{
				iH.Fill (0);
			};
			IdentHash iH;
			uint32_t iTag;
			uint32_t iExp;
		};

		struct SSUExt
		{
			SSUExt () = default;
			SSUExt (const SSUExt & other)
			{
				std::lock_guard<std::mutex> l (other.mutex);
				mtu = other.mtu;
				introducers = other.introducers;
			}
			SSUExt & operator= (const SSUExt &) = delete;

			// The introducer list is replaced and pruned by the netDb
			// maintenance thread while transport threads select an introducer
			// for a new session. Every reader takes a snapshot; every writer
			// holds the mutex while it resizes, clears or erases.
			std::vector<Introducer> GetIntroducers () const
			{
				std::lock_guard<std::mutex> l (mutex);
				return introducers;
			}
			bool HasIntroducers () const
			{
				std::lock_guard<std::mutex> l (mutex);
				return !introducers.empty ();
			}
			size_t GetNumIntroducers () const
			{
				std::lock_guard<std::mutex> l (mutex);
				return introducers.size ();
			}

			int mtu = 0;
			std::vector<Introducer> introducers;
			mutable std::mutex mutex;
		};

		struct Address
		{
			// Address objects are pooled and created by NewAddress(), so
			// every scalar is initialized: a reader must never observe an
			// indeterminate transport style, port or capability mask from
			// an object the parser has not filled in yet.
			TransportStyle transportStyle = eTransportUnknown;
			boost::asio::ip::address host;
			Tag<32> s { }, i { }; // keys, i is first 16 bytes for NTCP2 and 32 bytes intro key for SSU
			int v = 2; // version
			// Bit N is set when SSU2 version N (3 or 4) was advertised in the
			// comma-separated "pq" address option. The base "v" option must
			// still contain 2; "pq" only selects the hybrid extension.
			uint8_t pqVersions = 0;
			int port = 0;
			uint64_t date = 0;
			uint8_t caps = 0;
			bool published = false;
			std::unique_ptr<SSUExt> ssu; // not null for SSU

			bool SupportsSSU2Version (int version) const
			{
				return version == 2 || (version >= 3 && version <= 4 && (pqVersions & (1u << version)));
			}

			bool IsCompatible (const boost::asio::ip::address & other) const
			{
				return (IsV4 () && other.is_v4 ()) || (IsV6 () && other.is_v6 ());
			}

			bool operator== (const Address & other) const
			{
				return transportStyle == other.transportStyle && host == other.host && port == other.port;
			}

			bool operator!= (const Address & other) const { return !(*this == other); }

			bool IsNTCP2 () const { return transportStyle == eTransportNTCP2; };
			bool IsSSU2 () const { return transportStyle == eTransportSSU2; };
			bool IsPublishedNTCP2 () const { return IsNTCP2 () && published; };
			// Reachability requires either a concrete published endpoint or at
			// least one valid introducer. A "published" flag alone (for example
			// SetReachable() before any address block was received) must not
			// make an address with no host/port look reachable: the serialized
			// RouterInfo contains neither host nor introducers, so remote peers
			// could not use it.
			bool IsReachableSSU () const
			{
				return (bool)ssu && ((published && port && !host.is_unspecified ()) || UsesIntroducer ());
			}
			bool UsesIntroducer () const { return (bool)ssu && ssu->HasIntroducers (); };

			bool IsIntroducer () const { return caps & eSSUIntroducer; };
			bool IsPeerTesting () const { return caps & eSSUTesting; };

			// IPv4-mapped/compatible/translated IPv6 literals (i2pd <= 0.9.64
			// ::ffff:x.x.x.x and other embedded-dotted forms rejected by Java
			// InboundEstablishState.gotRI()) must never be classified as either
			// endpoint family here.
			bool IsIPv4Mapped () const { return host.is_v6 () && host.to_v6 ().is_v4_mapped (); };
			bool IsEmbeddedIPv4 () const
			{
				if (!host.is_v6 ()) return false;
				const auto v6 = host.to_v6 ();
				if (v6.is_v4_mapped ()) return true;
				const auto bytes = v6.to_bytes ();
				bool zero12 = true;
				for (size_t index = 0; index < 12; ++index)
					if (bytes[index]) { zero12 = false; break; }
				if (zero12)
				{
					bool allZero = true, loopback = bytes[15] == 1;
					for (size_t index = 0; index < 16; ++index)
					{
						if (bytes[index]) allZero = false;
						if (index < 15 && bytes[index]) loopback = false;
					}
					if (!allZero && !loopback) return true; // ::w.x.y.z
				}
				// ::ffff:0:w.x.y.z (non-canonical IPv4-translated form).
				if (bytes[8] == 0xff && bytes[9] == 0xff && bytes[10] == 0 && bytes[11] == 0)
				{
					bool zero8 = true;
					for (size_t index = 0; index < 8; ++index)
						if (bytes[index]) { zero8 = false; break; }
					if (zero8) return true;
				}
				return false;
			};
			// A concrete host determines the family. Address caps only declare
			// families for non-published/unspecified addresses and must not let
			// an untrusted "caps=6" turn an IPv4 endpoint into an IPv6 one.
			bool IsV4 () const
			{
				return !IsEmbeddedIPv4 () && (!host.is_unspecified () ? host.is_v4 () : ((caps & AddressCaps::eV4) != 0));
			};
			bool IsV6 () const
			{
				return !IsEmbeddedIPv4 () && (!host.is_unspecified () ? host.is_v6 () : ((caps & AddressCaps::eV6) != 0));
			};

			bool IsSameSubnet (const Address & other)
			{
				if (host.is_unspecified () || other.host.is_unspecified ()) return false;
				if (host.is_v4 () && other.host.is_v4 ())
					return !std::memcmp (
						host.to_v4 ().to_bytes ().data (), other.host.to_v4 ().to_bytes ().data (), 3); // /24
				if (host.is_v6 () && other.host.is_v6 ())
					return !std::memcmp (
						host.to_v6 ().to_bytes ().data (), other.host.to_v6 ().to_bytes ().data (), 7); // /56
				return false;
			}
		};

		class Buffer : public std::array<uint8_t, MAX_RI_BUFFER_SIZE>
		{
		public:
			Buffer () = default;
			Buffer (const uint8_t * buf, size_t len);
			Buffer (const Buffer & other)
				: Buffer (other.data (), other.m_BufferLen) { };

			size_t GetBufferLen () const { return m_BufferLen; };
			/// Record the bytes actually initialized by a reader or signer.
			/// Oversize input is invalid. A truncated prefix must never
			/// become a complete descriptor for verification or persistence.
			void SetBufferLen (size_t len) { m_BufferLen = len <= size () ? len : 0; };

		private:
			size_t m_BufferLen = 0;
		};

		typedef std::array<std::shared_ptr<Address>, eNumTransports> Addresses;
		typedef std::shared_ptr<Addresses> AddressesPtr;
		// Bounded ordered list of every parsed/installed address object. The
		// legacy per-transport slots keep one address per family for existing
		// serialization and consumers; selection iterates this list so later
		// valid addresses of the same family (Java ad5c5e91) remain reachable.
		typedef std::vector<std::shared_ptr<Address>> AddressList;
		typedef std::shared_ptr<AddressList> AddressListPtr;
		RouterInfo (const std::string & fullPath);
		RouterInfo (const RouterInfo &) = delete;
		RouterInfo & operator= (const RouterInfo &) = delete;
		/// The producer must set the initialized length before handoff.
		/// The parser never edits an aliased buffer to match a new length.
		RouterInfo (std::shared_ptr<Buffer> && buf, size_t len);
		RouterInfo (const uint8_t * buf, size_t len);
		virtual ~RouterInfo ();

		std::shared_ptr<const IdentityEx> GetRouterIdentity () const { return m_RouterIdentity; };
		void SetRouterIdentity (std::shared_ptr<const IdentityEx> identity);
		std::string GetIdentHashBase64 () const { return GetIdentHash ().ToBase64 (); };
		uint64_t GetTimestamp () const { return m_Timestamp.load (); };
		/// Check one unsigned RouterInfo against its provisioned
		/// Ed25519 identity, netId and the worker's wall clock.
		/// Never install the parsed temporary in the router database.
		static bool ValidSigningBody (
			std::shared_ptr<const IdentityEx> identity, std::span<const uint8_t> body, uint64_t now);
		int GetVersion () const { return m_Version.load (); };
		virtual void SetProperty (std::string_view /* key */, std::string_view /* value */) { };
		virtual void ClearProperties () { };
		/// Shared immutable address snapshot. Mutators install a new
		/// copy-on-write snapshot so readers retaining this pointer never
		/// observe partial or in-place address changes.
		AddressesPtr GetAddresses () const;
		std::shared_ptr<const Address> GetNTCP2V4Address () const;
		std::shared_ptr<const Address> GetNTCP2V6Address () const;
		std::shared_ptr<const Address> GetPublishedNTCP2V4Address () const;
		std::shared_ptr<const Address> GetPublishedNTCP2V6Address () const;
		std::shared_ptr<const Address> GetYggdrasilAddress () const;
		std::shared_ptr<const Address> GetSSU2V4Address () const;
		/// Strict SSU2 selection: rejects Yggdrasil hosts and never returns a
		/// non-selectable legacy slot.
		std::shared_ptr<const Address> GetSSU2V6Address () const;
		/// Diagnostic-only legacy SSU2 IPv6 view for `routerinfo` listings.
		/// Never use this for transport selection; it may return an excluded
		/// Yggdrasil address retained in the legacy slot.
		std::shared_ptr<const Address> GetDiagnosticSSU2V6Address () const;
		std::shared_ptr<const Address> GetSSU2Address (bool v4) const;
		/// Deterministically select one eligible address for a single
		/// transport/family. Iterates the bounded candidate list, rejects
		/// IPv4-mapped IPv6 hosts and family/capability mismatches, prefers a
		/// matching static key (when supplied), a concrete host matching
		/// @a remote (same v4 address, /64 v6 prefix or Yggdrasil subnet) and
		/// published addresses, and falls back to the first eligible entry.
		/// An invalid/non-single transport mask returns null.
		std::shared_ptr<const Address> SelectAddress (SupportedTransports transport,
			const boost::asio::ip::address * remote = nullptr, const uint8_t * staticKey = nullptr,
			bool publishedOnly = false) const;

		void AddNTCP2Address (const uint8_t * staticKey, const uint8_t * iv, int port, uint8_t caps); // non published
		void AddNTCP2Address (const uint8_t * staticKey, const uint8_t * iv, const boost::asio::ip::address & host,
			int port); // published
		void RemoveNTCP2Address (bool v4);
		void AddSSU2Address (
			const uint8_t * staticKey, const uint8_t * introKey, int port, uint8_t caps); // non published
		void AddSSU2Address (const uint8_t * staticKey, const uint8_t * introKey, const boost::asio::ip::address & host,
			int port); // published
		void RemoveSSU2Address (bool v4);
		void SetUnreachableAddressesTransportCaps (uint8_t transports); // bitmask of AddressCaps
		void UpdateSupportedTransports ();
		void UpdateIntroducers (uint64_t ts); // ts in seconds
		bool IsFloodfill () const { return m_IsFloodfill.load (); };
		void SetFloodfill () { m_IsFloodfill.store (true); };
		void ResetFloodfill () { m_IsFloodfill.store (false); };
		bool IsECIES () const
		{
			auto identity = m_RouterIdentity;
			return identity && identity->GetCryptoKeyType () == i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
		};
		bool IsNTCP2 (bool v4only = true) const;
		bool IsNTCP2V6 () const { return m_SupportedTransports.load () & eNTCP2V6; };
		bool IsSSU2V4 () const { return m_SupportedTransports.load () & eSSU2V4; };
		bool IsSSU2V6 () const { return m_SupportedTransports.load () & eSSU2V6; };
		bool IsV6 () const { return m_SupportedTransports.load () & (eNTCP2V6 | eSSU2V6); };
		bool IsV4 () const { return m_SupportedTransports.load () & (eNTCP2V4 | eSSU2V4); };
		bool IsMesh () const { return m_SupportedTransports.load () & eNTCP2V6Mesh; };
		void EnableV6 ();
		void DisableV6 ();
		void EnableV4 ();
		void DisableV4 ();
		void EnableMesh ();
		void DisableMesh ();
		bool IsCompatible (const RouterInfo & other) const
		{
			return m_SupportedTransports.load () & other.m_SupportedTransports.load ();
		};
		bool IsSameSubnet (const RouterInfo & other) const;
		bool IsReachableFrom (const RouterInfo & other) const
		{
			return m_ReachableTransports.load () & other.m_SupportedTransports.load ();
		};
		bool IsReachableBy (CompatibleTransports transports) const
		{
			return m_ReachableTransports.load () & transports;
		};
		CompatibleTransports GetCompatibleTransports (bool incoming) const
		{
			return incoming ? m_ReachableTransports.load () : m_SupportedTransports.load ();
		};
		CompatibleTransports GetPublishedTransports () const { return m_PublishedTransports.load (); };
		bool HasValidAddresses () const { return m_SupportedTransports.load () != 0; };
		// Java validate(): the 54-minute "introducers may have rotated" and
		// the 75-minute "SSU only without introducers" predicates need a
		// cheap view of the parsed addresses and introducer tags.
		bool HasSSUIntroducers () const;
		bool HasNTCP2Address () const;
		// Java RouterInfo.isHidden() (2.13.0) checks both the "H" capability
		// and a hidden certificate in the router identity.
		bool IsHidden () const
		{
			if (m_Caps.load () & eHidden) return true;
			// A rejected/truncated identity may not have been fully copied into
			// m_StandardIdentity; don't inspect it before validation succeeded.
			if (m_IsUnreachable.load ()) return false;
			auto identity = m_RouterIdentity;
			return identity && identity->GetStandardIdentity ().certificate[0] == CERTIFICATE_TYPE_HIDDEN;
		};
		bool IsHighBandwidth () const { return m_Caps.load () & RouterInfo::eHighBandwidth; };
		bool IsExtraBandwidth () const { return m_Caps.load () & RouterInfo::eExtraBandwidth; };
		bool IsEligibleFloodfill () const;
		bool IsDeclaredFloodfill () const { return m_Caps.load () & RouterInfo::eFloodfill; };
		bool IsPublished (bool v4) const;
		bool IsPublishedOn (CompatibleTransports transports) const;
		bool IsNAT2NATOnly (const RouterInfo & other) const; // only NAT-to-NAT connection is possible
		bool IsSSU2PeerTesting (bool v4) const;
		bool IsSSU2Introducer (bool v4) const;
		bool IsHighCongestion (bool highBandwidth) const;

		uint8_t GetCaps () const { return m_Caps.load (); };
		char GetBandwidthCap () const { return m_BandwidthCap.load (); };
		void SetCaps (uint8_t caps) { m_Caps.store (caps); };

		Congestion GetCongestion () const { return m_Congestion.load (); };

		void SetUnreachable (bool unreachable) { m_IsUnreachable.store (unreachable); };
		bool IsUnreachable () const { return m_IsUnreachable.load (); };
		// A signed "netId" property that is non-zero and not ours. Such a
		// RouterInfo is still rejected (IsUnreachable stays set), but the
		// reason is distinguishable so NTCP2 can ban the peer with reason 17
		// instead of reporting a signature failure. netId=0 is never foreign.
		bool HasForeignNetId () const { return m_HasForeignNetId.load (); };
		bool IsForeignNetId () const { return HasForeignNetId (); };
		void ExcludeReachableTransports (CompatibleTransports transports)
		{
			m_ReachableTransports.fetch_and (static_cast<CompatibleTransports> (~transports));
		};

		const uint8_t * GetBuffer () const
		{
			std::lock_guard<std::mutex> l (m_BufferMutex);
			return m_Buffer ? m_Buffer->data () : nullptr;
		};
		/// Request one canonical entry from the active storage worker.
		/// Null means no usable read. A returned object may still lack an
		/// identity. Check it before binding the parsed hash to @a ident
		/// and applying reachability and admission policy.
		static std::shared_ptr<RouterInfo> ReadFromArtifact (const std::string & ident);
		/// Restore only a verified snapshot for the same peer and signed
		/// publication time. Direct reads use @a fullPath. Worker reads
		/// use the identity hash. Use GetSharedBuffer() to retain the
		/// bytes across a replacement or release of the borrowed pointer.
		const uint8_t * LoadBuffer (const std::string & fullPath);
		size_t GetBufferLen () const
		{
			std::lock_guard<std::mutex> l (m_BufferMutex);
			return m_Buffer ? m_Buffer->GetBufferLen () : 0;
		};
		void DeleteBuffer ()
		{
			std::lock_guard<std::mutex> l (m_BufferMutex);
			m_Buffer = nullptr;
			m_IsBufferScheduledToDelete.store (false);
		};
		std::shared_ptr<Buffer> GetSharedBuffer () const
		{
			std::lock_guard<std::mutex> l (m_BufferMutex);
			return m_Buffer;
		};
		std::shared_ptr<Buffer> CopyBuffer () const;
		// Atomically consume the updated flag and either return a persisted
		// snapshot or delete a buffer scheduled by the previous persistence
		// pass. A concurrent UpdateBuffer cannot be split between the checks.
		bool TakeUpdatedBuffer (std::shared_ptr<Buffer> & buffer, bool & deleted);
		void ScheduleBufferToDelete () { m_IsBufferScheduledToDelete.store (true); };
		void CancelBufferToDelete () { m_IsBufferScheduledToDelete.store (false); };
		bool IsBufferScheduledToDelete () const { return m_IsBufferScheduledToDelete.load (); };

		bool IsUpdated () const { return m_IsUpdated.load (); };
		void SetUpdated (bool updated) { m_IsUpdated.store (updated); };
		bool SaveToFile (const std::string & fullPath);
		static bool SaveToFile (const std::string & fullPath, std::shared_ptr<Buffer> buf);
		/*
		 * Persist a cached descriptor through the artifact writer. The
		 * artifact name is the canonical base64 identity hash, so the cache
		 * file stays netDb/r&lt;first&gt;/routerInfo-&lt;b64&gt;.dat with identical bytes. The
		 * name is bound to the descriptor: a buffer whose identity prefix
		 * does not hash to @a identBase64 is refused, because the loader
		 * would otherwise reject the file as foreign. False means publication
		 * was unconfirmed. A worker can lose its receipt after replacement.
		 * Only the current owner may schedule another write.
		 */
		static bool SaveToArtifact (const std::string & identBase64, std::shared_ptr<Buffer> buf);

		std::shared_ptr<RouterProfile> GetProfile () const;
		// Non-creating lookup for callers that must not perform disk IO, such
		// as the netDb selection filters running under a container lock.
		// Returns the cached profile, else one already known process-wide,
		// else null. An absent profile must be treated as reachable/real by
		// those callers.
		std::shared_ptr<RouterProfile> GetProfileIfExists () const;
		void DropProfile () { m_Profile.Store (std::shared_ptr<RouterProfile> { }); };
		bool HasProfile () const { return m_Profile.Load () != nullptr; };

		/// Replace this descriptor from an already received buffer. The
		/// identity prefix must match the stored identity bytes and every
		/// field is re-parsed from the new body, which must still verify
		/// under the stored identity's signing key. RSA router identities, a
		/// missing identity, a mismatched prefix, an oversized buffer or a
		/// failed signature/parse check leave the previous state, buffer
		/// snapshots and foreign-netId verdict untouched and return false.
		/// A successful update installs a fresh buffer snapshot so readers
		/// that retained GetSharedBuffer() keep the previous immutable bytes.
		/// The freshness comparison is the caller's decision: a netDb store
		/// path must apply IsNewer() first, because Update() itself does not
		/// compare timestamps.
		bool Update (const uint8_t * buf, size_t len);
		/// True when the supplied buffer carries a strictly newer published
		/// timestamp than the stored descriptor. The buffer must already
		/// describe this identity; the timestamp is read at the identity's
		/// fixed offset. This check is what prevents an old RouterInfo replay
		/// from replacing fresher addresses or keys; equal timestamps are not
		/// newer.
		bool IsNewer (const uint8_t * buf, size_t len) const;

		/*
		 * return true if we are in a router family and the signature is valid
		 */
		bool IsFamily (FamilyID famid) const
		{
			auto id = m_FamilyID.load ();
			return id && id == famid;
		};
		/// Local family identifier after signature verification, or zero.
		FamilyID VerifiedFamily () const { return m_FamilyID.load (); }
		bool IsSameFamily (const RouterInfo & other) const { return IsFamily (other.m_FamilyID.load ()); };

		/// Bounded parsed metadata for local diagnostics and Sybil
		/// analysis. It is an immutable snapshot replaced only after a
		/// complete RouterInfo validation, so readers never observe a
		/// partially updated family/version classification.
		struct RouterMetadata
		{
			std::string version;
			std::string familyName;
			FamilyVerificationStatus familyStatus = FamilyVerificationStatus::NoFamily;
		};
		std::shared_ptr<const RouterMetadata> GetMetadata () const { return m_Metadata.Load (); };
		std::string GetVersionString () const
		{
			auto metadata = GetMetadata ();
			return metadata ? metadata->version : std::string ();
		};
		FamilyVerificationStatus GetFamilyStatus () const
		{
			auto metadata = GetMetadata ();
			return metadata ? metadata->familyStatus : FamilyVerificationStatus::NoFamily;
		};
		std::string GetFamilyName () const
		{
			auto metadata = GetMetadata ();
			return metadata ? metadata->familyName : std::string ();
		};

		// implements RoutingDestination
		std::shared_ptr<const IdentityEx> GetIdentity () const { return m_RouterIdentity; };
		bool Encrypt (const uint8_t * data, uint8_t * encrypted) const;

		bool IsDestination () const { return false; };

	protected:
		// RouterContext is the sole local-descriptor mutator. It must
		// clone and install address snapshots under its descriptor lock
		// and must never mutate a published snapshot in place.
		friend class i2p::RouterContext;
		RouterInfo ();
		uint8_t * GetBufferPointer (size_t offset = 0)
		{
			std::lock_guard<std::mutex> l (m_BufferMutex);
			return m_Buffer && offset < m_Buffer->size () ? m_Buffer->data () + offset : nullptr;
		};
		void UpdateBuffer (const uint8_t * buf, size_t len);
		/// Publish an already signed snapshot in one swap. Readers
		/// retaining the old buffer never observe a partial update.
		/// Publish the dirty flag under the same lock as the buffer so
		/// TakeUpdatedBuffer cannot retire the new version between them.
		void InstallSignedBuffer (std::shared_ptr<Buffer> candidate, bool markUpdated = false)
		{
			std::lock_guard lock (m_BufferMutex);
			m_IsBufferScheduledToDelete.store (false);
			m_Buffer.swap (candidate);
			if (markUpdated) m_IsUpdated.store (true);
		}
		void SetLocalFamilyID (FamilyID id) { m_FamilyID.store (id); }
		void SetBufferLen (size_t len)
		{
			std::lock_guard<std::mutex> l (m_BufferMutex);
			if (m_Buffer) m_Buffer->SetBufferLen (len);
		};
		void RefreshTimestamp ();
		void SetTimestamp (uint64_t ts) { m_Timestamp.store (ts); };
		CompatibleTransports GetReachableTransports () const { return m_ReachableTransports.load (); };
		void SetReachableTransports (CompatibleTransports transports) { m_ReachableTransports.store (transports); };
		void SetCongestion (Congestion c) { m_Congestion.store (c); };
		// Copy-on-write helpers. The caller must serialize local
		// descriptor mutations and must not modify a published snapshot.
		AddressesPtr CloneAddresses () const;
		std::pair<AddressesPtr, AddressListPtr> CloneAddressState () const;
		bool InstallAddresses (AddressesPtr addresses);
		bool InstallAddresses (AddressesPtr addresses, AddressListPtr candidates);

	private:
		bool LoadFile (const std::string & fullPath);
		void ReadFromFile (const std::string & fullPath);
		bool ReadFromBuffer (const uint8_t * buf, size_t len,
			bool * foreignNetId = nullptr); // signed body only; signature already removed
		void ReadFromBuffer (bool verifySignature);
		std::string_view ExtractString (const uint8_t * buf, size_t len, bool & valid) const;
		std::tuple<std::string_view, std::string_view, size_t> ExtractParam (const uint8_t * buf, size_t len) const;
		void ExtractCaps (std::string_view value, uint8_t & caps, char & bandwidthCap, Congestion & congestion) const;
		uint8_t ExtractAddressCaps (std::string_view value) const;
		bool UpdateIntroducers (std::shared_ptr<Address> address, uint64_t ts);
		std::shared_ptr<Address> CloneAddress (const Address & source) const;
		template <typename Filter> std::shared_ptr<const Address> GetAddress (Filter filter) const;
		virtual bool StoresProperties () const { return false; };
		virtual std::shared_ptr<Buffer> NewBuffer () const;
		virtual std::shared_ptr<Address> NewAddress () const;
		virtual AddressesPtr NewAddresses () const;
		virtual std::shared_ptr<IdentityEx> NewIdentity (const uint8_t * buf, size_t len) const;

	private:
		std::atomic<FamilyID> m_FamilyID;
		mutable i2p::util::AtomicSharedPtr<const RouterMetadata> m_Metadata;
		std::shared_ptr<const IdentityEx> m_RouterIdentity;
		std::shared_ptr<Buffer> m_Buffer;
		std::atomic<uint64_t> m_Timestamp; // in milliseconds
		// AtomicSharedPtr uses std::atomic&lt;std::shared_ptr&gt; where
		// available and a mutex-backed fallback on libc++ targets that lack
		// the C++20 specialization. The mutable marker is required by const
		// readers.
		mutable i2p::util::AtomicSharedPtr<Addresses> m_Addresses;
		mutable i2p::util::AtomicSharedPtr<AddressList> m_AddressCandidates;
		std::atomic<bool> m_IsUpdated, m_IsUnreachable, m_IsFloodfill, m_IsBufferScheduledToDelete;
		// Distinct from m_IsUnreachable: set when the parser saw a non-zero
		// "netId" property that is not ours (see HasForeignNetId()).
		std::atomic<bool> m_HasForeignNetId;
		std::atomic<CompatibleTransports> m_SupportedTransports, m_ReachableTransports, m_PublishedTransports;
		std::atomic<uint8_t> m_Caps;
		std::atomic<char> m_BandwidthCap;
		std::atomic<int> m_Version;
		std::atomic<Congestion> m_Congestion;
		mutable i2p::util::AtomicSharedPtr<RouterProfile> m_Profile;
		mutable std::mutex m_BufferMutex;

	public:
		static std::string GetTransportName (SupportedTransports tr);
	};

	/// Purpose-limited router signing authority. It is installed
	/// before router startup and revoked once during shutdown.
	/// Implementations serialize requests. No private signing bytes
	/// are retained by a successful Load or returned by Sign.
	class RouterInfoSigner
	{
	public:
		virtual ~RouterInfoSigner () = default;
		virtual bool Load (PrivateKeys & encryptionOnly) = 0;
		virtual bool Sign (std::span<const uint8_t> body, std::span<uint8_t> signature) noexcept = 0;
		/// Immutable for the lifetime of the provisioning request.
		virtual bool AllowsSSU2 () const noexcept { return false; }
		/// Optional, explicitly provisioned SSU2 control capability.
		virtual bool SignSSU2 (const SSU2SignatureInput &, std::span<uint8_t>) noexcept { return false; }
		virtual void Stop () noexcept = 0;
	};

	class LocalRouterInfo : public RouterInfo
	{
	public:
		LocalRouterInfo () = default;
		/// Re-serialize and sign this router's own descriptor. The published
		/// timestamp is refreshed first; the previous timestamp is restored
		/// when serialization fails, so a failed rebuild never advances the
		/// timestamp without producing a signed body. Only a descriptor that
		/// fits MAX_RI_BUFFER_SIZE after the identity and signature is kept.
		/// @return True only after installing the signed descriptor.
		bool CreateBuffer (const PrivateKeys & privateKeys, RouterInfoSigner * signer = nullptr);
		void UpdateCaps (uint8_t caps);
		bool UpdateCongestion (Congestion c); // returns true if updated

		void SetProperty (std::string_view key, std::string_view value) override;
		void DeleteProperty (const std::string & key);
		std::string GetProperty (const std::string & key) const;
		void ClearProperties () override { m_Properties.clear (); };
		void UpdateFloodfillProperty (bool floodfill);

		bool AddSSU2Introducer (const Introducer & introducer, bool v4);
		bool RemoveSSU2Introducer (const IdentHash & h, bool v4);
		bool UpdateSSU2Introducer (const IdentHash & h, bool v4, uint32_t iTag, uint32_t iExp);
		/// Clear introducers for one SSU2 family and publish a fresh
		/// snapshot when one was present. The caller must serialize the
		/// local descriptor.
		bool ClearSSU2Introducers (bool v4);

	private:
		friend class i2p::RouterContext;
		/// The caller must hold the local descriptor lock and verify
		/// the pair against installed material before signing. An empty
		/// pair leaves the family. Failure retains the prior snapshot.
		bool CommitFamily (
			const PrivateKeys & keys, const std::string & family, const std::string & signature, FamilyID id);
		void WriteToStream (std::ostream & s) const;
		void UpdateCapsProperty ();
		void WriteString (const std::string & str, std::ostream & s) const;
		bool StoresProperties () const override { return true; };
		std::shared_ptr<Buffer> NewBuffer () const override;
		std::shared_ptr<Address> NewAddress () const override;
		RouterInfo::AddressesPtr NewAddresses () const override;
		std::shared_ptr<IdentityEx> NewIdentity (const uint8_t * buf, size_t len) const override;

	private:
		// Read by CreateBuffer()/WriteToStream() and mutated by SetProperty(),
		// DeleteProperty(), ClearProperties() and CommitFamily(). The COW
		// address snapshots do not cover this map: callers that rebuild the
		// signed buffer while another thread mutates properties must
		// serialize both (RouterContext holds m_RouterInfoMutex).
		std::map<std::string, std::string> m_Properties;
	};
}
}

#endif
