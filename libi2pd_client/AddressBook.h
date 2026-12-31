/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: AddressBook.
 *
 * Declares the hosts.txt/subscription address book, its pluggable
 * storage backend and the per-destination datagram resolver for .i2p
 * names.
 *
 * An automatic subscription merge never replaces a name that already
 * had a destination: only an explicit local add/replace may re-point
 * it. Declined offers are kept in a bounded merge-conflicts.txt sidecar
 * with their sanitized source host; explicit resolution adopts or
 * dismisses one stored row. Subscription sources are bounded,
 * credential-free I2P URLs that the administration thread may list, add
 * and remove; the destination's io_context reloads them. HTTPS sources
 * use verified TLS with bounded operator anchors under certificates/ssl
 * and at most five I2P-only redirects; an HTTPS downgrade is never
 * followed.
 *
 * A source may retract a name it created with the legacy feed
 * hosts.txt form "&lt;name&gt;=&lt;destination&gt;#!action=delete". To
 * honor that without letting a feed delete a locally curated name, the
 * book records the supplier when the origin fits the sidecar. The
 * "name,destination" index columns are kept byte-compatible, so the
 * origin is persisted in a separate "entry-sources.txt" sidecar.
 * A missing sidecar grants no authority. A malformed or unreadable
 * policy file prevents admission until the operator repairs it.
 *
 * Signed feed actions follow Java HostTxtParser canonicalization
 * (trimmed lower-case name, trimmed destination, Java String.compareTo
 * UTF-16 code-unit property order) but are staged for explicit local
 * review instead of being applied automatically. Ordinary property-
 * bearing host entries, including entries whose only metadata is
 * date/expires, must verify the same canonical signature as Java Daemon's
 * mustValidate path; unsigned or altered entries are rejected before
 * conflict counting. Their verified properties are kept on the Address
 * model for resolution and persisted by the filesystem storage in
 * bounded, backward-compatible comment rows of entry-sources.txt.
 * Java HostTxtEntry/HostTxtParser themselves impose no whole-property-
 * text length limit; native parsing keeps a documented 8 KiB whole-line
 * resource bound and adopts Java BlockfileNamingService's per-key
 * (255 UTF-8 bytes) and per-value (4096 UTF-8 bytes) serialization
 * bounds. Properties never influence origin, tombstone, action review,
 * conflict authority or export decisions. Custom storages that do not
 * implement the optional property callbacks keep them in memory only.
 * Subscription ETag/Last-Modified metadata is keyed by the resolved
 * destination identity, independent of the URL host's letter case.
 * Last-fetched timestamps use a bounded, private atomic sidecar in the
 * same etag directory and gate automatic fetches by the configured
 * addressbook.updateintervalhours interval; corrupt or future records
 * fail closed as due. Address labels accept canonical lower-case ASCII
 * xn-- Punycode forms while ordinary labels keep the doubled-hyphen
 * restriction.
 *
 */

#ifndef ADDRESS_BOOK_H__
#define ADDRESS_BOOK_H__

#include <string.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <map>
#include <utility>
#include <vector>
#include <iostream>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <openssl/ssl.h>
#include "Base.h"
#include "Identity.h"
#include "Log.h"
#include "Destination.h"
#include "LeaseSet.h"
#include "SecureBytes.h"

namespace i2p
{
namespace client
{
	const int INITIAL_SUBSCRIPTION_UPDATE_TIMEOUT = 3; // in minutes
	const int INITIAL_SUBSCRIPTION_RETRY_TIMEOUT = 1; // in minutes
	const int CONTINIOUS_SUBSCRIPTION_UPDATE_TIMEOUT = 720; // in minutes (12 hours)
	const int CONTINIOUS_SUBSCRIPTION_RETRY_TIMEOUT = 5; // in minutes
	const int CONTINIOUS_SUBSCRIPTION_MAX_NUM_RETRIES = 10; // then update timeout
	const int SUBSCRIPTION_REQUEST_TIMEOUT = 120; //in seconds
	const int ADDRESS_CACHE_EXPIRATION_TIMEOUT = 710; // in seconds
	const int ADDRESS_CACHE_UPDATE_INTERVAL = 76; // in seconds

	// Bounded subscription scheduling helpers. The update interval comes
	// from addressbook.updateintervalhours and is clamped to 1..168 hours.
	uint64_t SubscriptionUpdateIntervalSeconds (int hours);
	/// True when a source has no timestamp, a corrupt/future timestamp,
	/// or its configured last-fetched interval has elapsed.
	bool IsSubscriptionUpdateDue (uint64_t lastFetched, uint64_t now, uint64_t intervalSeconds);
	/// Seconds until a not-yet-due source may be fetched; zero when due.
	uint64_t SubscriptionUpdateDelaySeconds (uint64_t lastFetched, uint64_t now, uint64_t intervalSeconds);

	const uint16_t ADDRESS_RESOLVER_DATAGRAM_PORT = 53;
	const uint16_t ADDRESS_RESPONSE_DATAGRAM_PORT = 54;

	const size_t B33_ADDRESS_THRESHOLD = 52; // characters
	// A 32-byte destination hash is 52 base32 characters. A final ".i2p"
	// label of exactly that length is rejected so a name cannot imitate
	// the "&lt;hash&gt;.b32.i2p" form.
	const size_t B32_HASH_LABEL_LENGTH = 52;
	// A b33 label of a 32-byte key is 56 base32 characters. The parser
	// rejects any non-canonical encoding, so this bound only stops an
	// oversized label from reaching it; it is not an accepted alternative
	// spelling.
	const size_t B33_LABEL_MAX_LENGTH = 128; // characters

	// Java bounds the base64 destination string itself (516..616
	// characters) and refuses a value outside that range before decoding
	// it; the decoded identity is then 387..462 bytes. One predicate keeps
	// the administrative, merge and jump-link paths on the same bound.
	const size_t MIN_DESTINATION_BASE64_LENGTH = 516;
	const size_t MAX_DESTINATION_BASE64_LENGTH = 616;
	const size_t MIN_IDENTITY_LENGTH = 387;
	const size_t MAX_IDENTITY_LENGTH = 462;
	bool IsValidDestinationLength (std::string_view base64);

	// Bounded merge conflict records. Each row keeps the first differing
	// offer for a name and the sanitized source host label.
	const size_t MAX_MERGE_CONFLICTS = 200;
	const size_t MAX_MERGE_CONFLICTS_PER_NAME = 8;
	const size_t MAX_MERGE_CONFLICT_SOURCE_LENGTH = 255;

	/// Java String.compareTo ordering: compare UTF-16 code units after
	/// decoding UTF-8. This differs from UTF-8 byte order for some
	/// supplementary code points and BMP private-use characters.
	struct JavaStringLess
	{
		using is_transparent = void;
		bool operator() (std::string_view left, std::string_view right) const;
	};

	struct Address
	{
		enum
		{
			eAddressIndentHash,
			eAddressBlindedPublicKey,
			eAddressInvalid
		} addressType;
		i2p::data::IdentHash identHash;
		static constexpr size_t MaxAlternatives = 7;
		std::vector<i2p::data::IdentHash> alternatives;
		std::shared_ptr<i2p::data::BlindedPublicKey> blindedPublicKey;
		/// Verified subscription metadata received with the binding.
		/// This is passive data: no decision path trusts it, and it is
		/// bound to the name plus primary identity hash. It is independent
		/// of equality, which remains destination-only like Java's
		/// HostTxtEntry.equals.
		using Properties = std::map<std::string, std::string, JavaStringLess>;
		Properties properties;
		std::string GetProperty (std::string_view key) const
		{
			auto it = properties.find (key);
			return it == properties.end () ? std::string () : it->second;
		}

		/// Resolve the required secret synchronously. The key is a
		/// borrowed probe for its signing key and flags only.
		using SecretResolver = std::function<void (const i2p::data::BlindedPublicKey &, SecureBytes &)>;
		Address (std::string_view b32);
		Address (std::string_view b32, const SecretResolver & resolve);
		Address (const i2p::data::IdentHash & hash);
		/// Include inactive alternatives when retiring identity files.
		bool References (const i2p::data::IdentHash & hash) const;
		bool IsIdentHash () const { return addressType == eAddressIndentHash; };
		bool IsValid () const { return addressType != eAddressInvalid; };
		std::string ToBase32 () const;

		bool operator== (const Address & other) const;
	};

	inline std::string GetB32Address (const i2p::data::IdentHash & ident)
	{
		return ident.ToBase32 ().append (".b32.i2p");
	}

	/// Test a suffix using ASCII case folding.
	bool HasSuffixIgnoreCase (std::string_view value, std::string_view suffix);
	bool IsI2PHost (std::string_view host);
	/// Fold ASCII host characters for address-book lookup and storage.
	/// Preserve a candidate blinded destination label for the b33 parser.
	std::string NormalizeHostName (std::string_view name);

	// Bounded RFC 3492/IDNA label helpers. Storage and lookup use
	// canonical lower-case ASCII labels; display conversion is optional.
	namespace idn
	{
		constexpr size_t MAX_LABEL_ASCII_LENGTH = 63;
		constexpr size_t MAX_LABEL_UNICODE_LENGTH = 63;

		/// Encode one UTF-8 label to canonical lower-case ASCII, using an
		/// xn-- Punycode form when non-ASCII code points are present.
		/// Refuses malformed, overlong, control, bidi-dangerous and
		/// non-canonical labels.
		bool EncodeLabel (std::string_view utf8, std::string & ascii);

		/// Decode one canonical xn-- label to UTF-8. Ordinary ASCII
		/// labels pass through unchanged after validation.
		bool DecodeLabel (std::string_view ascii, std::string & utf8);

		/// Validate one normalized ASCII label (LDH or canonical xn--).
		bool IsValidLabel (std::string_view ascii);
	}
	/// Convert a complete host name to canonical lower-case ASCII,
	/// including Punycode conversion of valid UTF-8 labels.
	bool IDNToASCIIHostName (std::string_view name, std::string & ascii);
	/// Decode canonical xn-- labels for display; invalid labels are
	/// returned unchanged.
	std::string IDNToUnicodeHostName (std::string_view ascii);

	// Local, bounded address-book administration. Normalized names are
	// 5..67 characters ending in ".i2p"; destinations are full base64
	// identities, never paths, URLs or key filenames. Ordinary labels are
	// LDH-only, may not start or end with a hyphen and may not contain a
	// doubled hyphen; only a canonical, lower-case Punycode label in the
	// IDNA "xn--" prefix position may contain one. The final label may not
	// be exactly 52 base32 characters: that is the length of a base32
	// destination hash and would let a name imitate the
	// "&lt;hash&gt;.b32.i2p" form. The names "proxy", "router" and
	// "console" (and their subdomains) are reserved for local services.
	bool IsValidHostName (std::string_view name);

	// Subscription sources are fetched through the I2P HTTP client, so the
	// host must resolve to an .i2p destination: a subscription can never
	// become a cleartext fetch authority. The list is bounded. A source
	// must be an absolute http(s) URL without userinfo or fragment; a
	// query string is allowed as operator data but is omitted from
	// diagnostics along with the path. `error` receives a short,
	// non-secret diagnostic.
	const size_t MAX_SUBSCRIPTION_URLS = 16;
	const size_t MAX_SUBSCRIPTION_URL_LENGTH = 512; // bytes
	bool IsValidSubscriptionURL (std::string_view url, std::string & error);

	// Bounded subscription redirect and HTTPS policy. Redirect targets
	// keep the I2P-only host rule, reject HTTPS to HTTP downgrade and
	// share the same 512-byte URL ceiling. HTTP to HTTPS upgrades are
	// allowed. Metadata and origin labels stay bound to the original
	// subscription source rather than a redirect target.
	const size_t MAX_SUBSCRIPTION_REDIRECTS = 5;
	const uint16_t SUBSCRIPTION_HTTP_PORT = 80;
	const uint16_t SUBSCRIPTION_HTTPS_PORT = 443;
	const size_t MAX_SUBSCRIPTION_TLS_TRUST_FILES = 64;
	const size_t MAX_SUBSCRIPTION_TLS_TRUST_ENTRIES = 256;
	const size_t MAX_SUBSCRIPTION_TLS_TRUST_FILE_BYTES = 256 * 1024;
	const size_t MAX_SUBSCRIPTION_TLS_TRUST_TOTAL_BYTES = 1024 * 1024;

	enum class SubscriptionResponseAction : uint8_t
	{
		Success,
		NotModified,
		Redirect,
		Failure
	};

	struct SubscriptionURL
	{
		bool https = false;
		std::string host;
		std::string authority; // host[:port] as written
		uint16_t port = 0; // explicit port or zero
		std::string path = "/";
		bool hasQuery = false;
		std::string query;

		uint16_t EffectivePort () const noexcept;
		uint16_t DefaultPort () const noexcept;
		std::string ToString () const;
		std::string RequestTarget () const;
		std::string HostHeader () const;
	};

	/// Parse one already-validated subscription URL for the fetch job.
	bool ParseSubscriptionURL (std::string_view url, SubscriptionURL & result, std::string & error);
	/// Resolve a single Location value against the current source. The
	/// caller passes how many redirects were already followed; the sixth
	/// redirect is refused. Errors never echo the Location or URL path.
	bool ResolveSubscriptionRedirect (std::string_view currentUrl, std::string_view location, size_t redirectsFollowed,
		std::string & nextUrl, std::string & error);
	SubscriptionResponseAction ClassifySubscriptionResponse (unsigned status) noexcept;

	/// Build the subscription HTTPS client context: TLS 1.2 minimum,
	/// mandatory peer verification, required system verify paths and
	/// optional bounded operator anchors from &lt;certsdir&gt;/ssl. Returns
	/// false when the system store or operator directory is unsafe or
	/// malformed. The context is never a cleartext fallback.
	bool CreateSubscriptionTLSContext (std::shared_ptr<boost::asio::ssl::context> & context, std::string & error);
	/// Install SNI and hostname verification for one .i2p peer.
	bool ConfigureSubscriptionTLSHost (SSL * ssl, std::string_view host);

	enum class AddressBookMutationResult : uint8_t
	{
		Ok = 0,
		InvalidName,
		InvalidDestination,
		Exists,
		NotFound,
		Unavailable
	};

	// Result of an administrative destination add. It is the mutation
	// result without NotFound: an add either stores, declines an existing
	// name or fails. A caller that must distinguish "kept the existing
	// destination" from "re-pointed it" uses AddAddressChecked().
	enum class AddressAddResult : uint8_t
	{
		Ok = 0,
		InvalidName,
		InvalidDestination,
		Exists,
		Unavailable
	};

	// Internal outcome of one subscription fetch. 304 Not Modified is
	// neither a failure nor an update: the stored ETag and the normal
	// refresh cadence are kept. The public DownloadComplete(bool, ...)
	// callback contract is unchanged; this tri-state only exists between
	// the fetch and the book.
	enum class AddressBookDownloadResult : uint8_t
	{
		Failed = 0,
		NotModified,
		Updated
	};

	/// Typed review rows omit key material and raw signed lines.
	enum class HostActionType : uint8_t
	{
		Add,
		Update,
		AddDestination,
		AddName,
		AddSubdomain,
		ChangeDestination,
		ChangeName,
		Remove,
		RemoveAll
	};

	struct PendingHostAction
	{
		std::string id, name, previousName;
		HostActionType action = HostActionType::Add;
		size_t affected = 0;
		uint64_t expires = 0;
	};

	struct AddressBookEntry
	{
		std::string name;
		std::string destination; // b32 or b33 label; display-only
		bool blinded = false;
	};

	struct AddressBookConflict
	{
		std::string name;
		std::string offered; // canonical 52-char base32 identity hash
		std::string current; // primary 52-char base32 or empty
		std::string offeredSource; // sanitized host label or empty
		std::string currentSource; // sanitized host label or empty
	};

	struct AddressBookConflictPage
	{
		uint64_t revision = 0;
		bool truncated = false;
		std::vector<AddressBookConflict> entries;
	};

	namespace detail
	{
		// Correlate authenticated datagram replies with a bounded,
		// short-lived request. The nonce alone never grants authority to
		// change a name.
		class AddressLookupRequests
		{
		public:
			static constexpr size_t MAX_PENDING = 256;
			static constexpr uint64_t TIMEOUT_SECONDS = 120;
			/// A successful insertion can supply a weak send grant.
			/// Taking, expiring or clearing the request revokes it.
			bool Insert (uint32_t nonce, std::string_view name, const i2p::data::IdentHash & resolver, uint64_t now,
				std::weak_ptr<const std::atomic<bool>> * grant = nullptr);
			/// Roll back only the insertion that owned this send.
			void Cancel (uint32_t nonce, const std::weak_ptr<const std::atomic<bool>> & grant);
			std::optional<std::string> Take (uint32_t nonce, const i2p::data::IdentHash & resolver, uint64_t now);
			void Clear ();

		private:
			struct Request
			{
				std::string Name;
				i2p::data::IdentHash Resolver;
				uint64_t Created;
				std::shared_ptr<std::atomic<bool>> lifetime;
				// A concurrent delivery check may still hold a strong reference.
				void Revoke () const { lifetime->store (true, std::memory_order_release); }
			};
			void Prune (uint64_t now); // caller holds m_Mutex
			std::mutex m_Mutex;
			std::map<uint32_t, Request> m_Requests;
		};

		struct AddressResolverState;

		// Bounded negative cache for a name that neither the book nor the
		// resolver could satisfy recently. Without it every lookup of an
		// unknown name repeats FindAddress and sends another resolver query.
		// Entries expire after TIMEOUT_SECONDS, the table is capped at
		// MAX_ENTRIES, and a b33/blinded label is never cached: it is decoded
		// locally and is never resolved through the book.
		class NegativeAddressCache
		{
		public:
			static constexpr size_t MAX_ENTRIES = 32;
			static constexpr uint64_t TIMEOUT_SECONDS = 60;

			// Both take the monotonic seconds value of the caller so the tests
			// are deterministic.
			bool IsCached (std::string_view name, uint64_t now) const;
			void Insert (std::string_view name, uint64_t now);
			void Erase (std::string_view name);
			void Clear ();
			size_t Size (uint64_t now) const;
			// A normalised name is cacheable when it is a resolvable host, i.e.
			// not empty, not oversized and not a blinded (b33) label.
			static bool IsCacheable (std::string_view normalized);

		private:
			void Prune (uint64_t now) const; // caller holds m_Mutex
			mutable std::mutex m_Mutex;
			mutable std::map<std::string, uint64_t, std::less<>> m_Entries;
		};
	}

	class AddressBookStorage // interface for storage
	{
	public:
		typedef std::map<std::string, std::shared_ptr<Address>, std::less<>> Addresses;
		/// This layer owns full identities outside public storage.
		using Personal = std::map<std::string, std::shared_ptr<const i2p::data::IdentityEx>, std::less<>>;
		virtual std::optional<Personal> LoadPrivate () { return Personal { }; }
		virtual bool SavePrivate (const Personal &) { return false; }

		virtual ~AddressBookStorage () { };
		virtual std::shared_ptr<const i2p::data::IdentityEx> GetAddress (const i2p::data::IdentHash & ident) = 0;
		virtual void AddAddress (std::shared_ptr<const i2p::data::IdentityEx> address) = 0;
		/// Stage an identity before committing an approved index.
		/// Durable backends must acknowledge the private file write.
		virtual bool StoreIdentity (std::shared_ptr<const i2p::data::IdentityEx> identity)
		{
			if (!identity) return false;
			AddAddress (identity);
			const auto stored = GetAddress (identity->GetIdentHash ());
			return stored && stored->GetIdentHash () == identity->GetIdentHash ();
		}
		virtual void RemoveAddress (const i2p::data::IdentHash & ident) = 0;
		/**
		 * Runs under the owning book's cache admission barrier.
		 * Implementations must not synchronously invoke book lifecycle or
		 * timer-reset operations, including through external callbacks.
		 */
		virtual void CleanUpCache () = 0;

		/// Complete storage admission before loading the index or allowing
		/// lookups. A false result disables this book for the current run.
		virtual bool Init () = 0;
		virtual int Load (Addresses & addresses) = 0;
		virtual int LoadLocal (Addresses & addresses) = 0;
		virtual int Save (const Addresses & addresses) = 0;
		/// A negative save normally leaves the old index in place. If
		/// publication may have succeeded, retain staged identities and
		/// refuse further public writes until the next storage admission.
		/// The caller holds the book mutex across the save and this query.
		virtual bool PublicWriteUnconfirmed () const { return false; }
		/// Publish the entire reviewed index in one replacement.
		/// Secondary exports cannot precede this commit.
		virtual bool SaveImport (const Addresses & addresses) { return Save (addresses) >= 0; }

		virtual void SaveEtag (
			const i2p::data::IdentHash & subscription, const std::string & etag, const std::string & lastModified) = 0;
		virtual bool GetEtag (const i2p::data::IdentHash & subscription, std::string & etag, std::string & lastModified)
			= 0;
		virtual void ResetEtags () = 0;

		// Persisted last-fetched timestamp (Unix seconds) for one resolved
		// subscription identity. The default keeps custom storages usable:
		// an absent timestamp means the source is due for fetching.
		virtual bool LoadSubscriptionFetched (const i2p::data::IdentHash & subscription, uint64_t & fetchedAt)
		{
			(void)subscription;
			(void)fetchedAt;
			return false;
		}
		virtual bool SaveSubscriptionFetched (const i2p::data::IdentHash & subscription, uint64_t fetchedAt)
		{
			(void)subscription;
			(void)fetchedAt;
			return true;
		}

		/// Return an empty list for an absent policy. Reject incomplete
		/// reads so restart cannot silently drop a block.
		virtual bool LoadDeletedHosts (std::vector<std::string> & patterns)
		{
			patterns.clear ();
			return true;
		}
		virtual bool SaveDeletedHosts (const std::vector<std::string> & patterns)
		{
			(void)patterns;
			return true;
		}

		// Per-name origin of an entry learned from a subscription feed, used
		// to decide whether "action=delete" may retract it. The persisted
		// index keeps the legacy "name,destination" columns, so the origin
		// lives in a separate sidecar file. Absence grants no authority.
		// A read failure must stop publication before a stale grant can
		// attach to a new name.
		virtual bool LoadAddressSources (std::map<std::string, std::string, std::less<>> & sources)
		{
			sources.clear ();
			return true;
		}
		virtual bool SaveAddressSources (const std::map<std::string, std::string, std::less<>> & sources)
		{
			(void)sources;
			return true;
		}

		// Verified ordinary-entry properties, keyed by normalized name
		// and primary identity hash so a stale row cannot attach to a
		// re-pointed binding. The default keeps custom storages usable:
		// absent callbacks leave the properties in the running model.
		// The filesystem backend persists them in bounded comment rows of
		// entry-sources.txt without changing the index or hosts.txt formats.
		using AddressProperties = std::map<std::pair<std::string, i2p::data::IdentHash>, Address::Properties>;
		virtual bool LoadAddressProperties (AddressProperties & properties)
		{
			properties.clear ();
			return true;
		}
		virtual bool SaveAddressProperties (const AddressProperties & properties)
		{
			(void)properties;
			return true;
		}
		/// True when the last load saw malformed/duplicate metadata comments
		/// that must be rewritten even if the cleaned map equals memory.
		virtual bool AddressPropertiesRequireRewrite () const { return false; }

		// Bounded merge-conflict rows. The filesystem backend persists
		// them in the merge-conflicts.txt address-book sidecar; custom
		// storages may leave the no-op default.
		struct ConflictRecord
		{
			std::string name;
			std::string destination; // full canonical public base64
			std::string source; // sanitized source host label or empty
		};
		virtual bool LoadMergeConflicts (std::vector<ConflictRecord> & conflicts)
		{
			(void)conflicts;
			return false;
		}
		virtual bool SaveMergeConflicts (const std::vector<ConflictRecord> & conflicts)
		{
			(void)conflicts;
			return true;
		}

		/// Optional local metadata. Only called for live bindings
		/// under the book lock. No borrowed text may escape.
		using NoteKey = std::pair<std::string, i2p::data::IdentHash>;
		virtual std::optional<std::string> ReadNote (const NoteKey &) const { return std::nullopt; }
		virtual bool WriteNote (const NoteKey &, std::string_view) { return false; }
	};

	class AddressBookSubscription;
	class AddressBookSubscriptionJob;
	class AddressResolver;
	struct SubscriptionDownloadWorker;
	class AddressBook
	{
	public:
		explicit AddressBook (std::unique_ptr<AddressBookStorage> storage = nullptr);
		~AddressBook ();
		// The context serializes lifecycle calls. Callback admission does
		// not make concurrent Start/Stop calls safe for storage state.
		void Start ();
		void ResetTimers (); // after the shared local destination is replaced
		void StartResolvers ();
		void Stop ();
		/// Resolve a name or destination for a local caller (proxy, tunnel or
		/// destination). Three input forms are accepted: a base32
		/// `&lt;hash&gt;.b32.i2p` label, an `.i2p`/`.b33.i2p` host name, and
		/// a canonical full base64 destination within the destination and
		/// identity bounds. A `.i2p.alt` suffix is treated as a
		/// lookup-only alias for `.i2p`. A b32/b33 result is decoded locally
		/// and succeeds without any network activity; a host name that is not
		/// in the book triggers one bounded, non-blocking resolver query (see
		/// LookupAddress()) and returns `nullptr` for this call, so a caller
		/// must not treat a miss as terminal. A miss is negatively cached for
		/// a short, bounded time; a b33 label is never cached and never
		/// resolved through the local `www.` alias.
		std::shared_ptr<const Address> GetAddress (std::string_view address);
		/// A private resolver replaces the shared lookup for secret b33
		/// labels. Neither the resolver nor the result enters the book.
		std::shared_ptr<const Address> GetAddress (std::string_view address, const Address::SecretResolver & resolve);
		/// Only for operator-configured targets. The private layer
		/// takes precedence over ordinary host names. Proxies, SAM,
		/// I2CP, subscriptions and resolver replies use GetAddress.
		std::shared_ptr<const Address> GetTunnelAddress (std::string_view address);
		std::shared_ptr<const i2p::data::IdentityEx> GetFullAddress (const std::string & address);
		/// Local-only lookup under the normalised (lower-case) key. It never
		/// sends a query, so it is the right call for a caller that must not
		/// create network side effects.
		std::shared_ptr<const Address> FindAddress (std::string_view address);
		/// Send one resolver query for an unqualified host name. The name
		/// must have a `.i2p` target already present in the book, its length
		/// must fit the single byte of the wire format, and the reply is
		/// correlated by a CSPRNG nonce that is bound to the queried name and
		/// the authenticated resolver identity: a reply can only inform,
		/// never authorize, a name change.
		void LookupAddress (std::string_view address);
		/// Store a jump-link result. The destination value is an identity,
		/// not a path or URL; an invalid length or a blocked (tombstoned)
		/// name is refused, and the value is never logged.
		/// Jump links cannot replace names unless explicitly confirmed.
		/// Multi-destination entries require native administration.
		/// Return true only if this call published the binding.
		bool InsertAddress (const std::string & address, const std::string & jump, bool confirmed = false);
		void InsertFullAddress (std::shared_ptr<const i2p::data::IdentityEx> address);

		/// True when the stored destination for @a address equals the one in
		/// @a jump (accepted as a b32 label or a full base64 identity). Used
		/// to decide whether a jump link is new information before it is
		/// applied.
		bool RecordExists (const std::string & address, const std::string & jump);

		// Administrative list/mutation helpers. They copy only names and
		// public labels; identity files and storage paths never cross the
		// local administration boundary.
		struct Page
		{
			uint64_t revision = 0;
			std::string next;
			std::vector<std::pair<AddressBookEntry, bool>> entries;
			/// Only a superseded revision may restart a read.
			/// Invalid input and unavailable storage stay terminal.
			bool stale = false;
			static Page Stale () { return { 0, { }, { }, true }; }
		};
		/// Prefix search never starts a resolver. The flag records
		/// subscription provenance, not proof of authorship.
		/// Continue with the same prefix, source and revision.
		/// A 256-name scan may yield a cursor without a match.
		Page Search (std::string_view prefix, char source, uint64_t revision, std::string_view after);
		/// Administrative scope only. The flag means that deleting
		/// this name would reveal an existing public binding. Zero
		/// starts a search. A zero result revision rejects a page.
		Page SearchPrivate (std::string_view prefix, uint64_t revision, std::string_view after);
		/// Add only, requiring a fresh private page. A conflict with
		/// public scope needs explicit consent. No tombstone changes.
		bool PutPrivate (std::string_view name, std::string_view destination, uint64_t revision, bool allowShadow);
		/// Refuse unreviewed changes and implicit public fallback.
		bool RemovePrivate (std::string_view name, uint64_t revision, bool revealPublic);
		struct HostsReview
		{
			std::string ticket;
			size_t records = 0, duplicates = 0, conflicts = 0, blocked = 0, missing = 0, bytes = 0;
		};
		/// Bind each review to a trusted adapter's authenticated
		/// principal and non-reused session generation (1..64 bytes).
		/// Never take owner from a request or use a client-supplied
		/// correlation ID. Up to two plans per owner and eight total.
		/// Empty ticket rejects the entire file. Accept at most
		/// 256 KiB, 2048 lines and 512 ordinary public records.
		HostsReview PreviewHosts (std::string_view owner, std::string_view text);
		/// Reserve one bounded upload. Accept sequential 448-byte
		/// parts (short final part allowed). The final part returns
		/// a distinct ticket, required for explicit confirmation.
		HostsReview BeginHosts (std::string_view owner, size_t size);
		HostsReview AppendHosts (std::string_view owner, std::string_view ticket, size_t offset, std::string_view part);
		/// One attempt within 120 seconds. Stale revisions, storage
		/// failures or wrong owners cannot publish a partial index.
		bool CommitHosts (std::string_view owner, std::string_view ticket);
		/// Freeze public records only. Use Search's source codes.
		/// With alternatives, emit the primary last as in Java.
		/// Omitted identities count as missing. Over 2048 selected
		/// bindings or 1 MiB fails without a partial snapshot.
		HostsReview PreviewExport (std::string_view owner, std::string_view prefix, char source, bool alternatives);
		/// After confirmation read sequential bytes, offset zero
		/// first. Up to 4096 per call. The final chunk consumes the
		/// plan, including an empty export. Nullopt means refusal.
		std::optional<std::string> ReadExport (std::string_view owner, std::string_view ticket, size_t offset);
		/// Drop a live plan. Adapters cancel before retiring a session.
		bool CancelHosts (std::string_view owner, std::string_view ticket);
		/// Query a canonical bare hash in this book only. Include
		/// inactive bindings once. Use Search's source codes and
		/// pass the previous revision and next name to continue.
		/// Revision zero on return rejects the cursor or the input.
		Page ReverseLookup (std::string_view label, char source, uint64_t revision, std::string_view after);
		struct Note
		{
			uint64_t revision;
			std::string text;
		};
		/// Local detail only. A matching binding without a note
		/// returns empty text. Nullopt refuses stale or missing
		/// bindings and unavailable storage. Zero starts a read.
		std::optional<Note> GetNote (std::string_view name, std::string_view label, uint64_t revision);
		/// Require the current nonzero revision. Empty text erases
		/// the note. Text must be safe single-line UTF-8 up to
		/// 255 bytes. Successful edits invalidate all book cursors.
		AddressBookMutationResult SetNote (
			std::string_view name, std::string_view label, uint64_t revision, std::string_view text);
		static bool ValidNote (std::string_view text);
		std::vector<AddressBookEntry> GetEntries (size_t limit);
		/// Absolute position zero is the sole active destination.
		/// Entries are owned snapshots, up to eight per name.
		std::vector<AddressBookEntry> GetDestinations (std::string_view name, size_t offset, size_t limit);
		/// Swap an alternative into the primary slot under the book
		/// lock. Both operands must match current bare base32 labels.
		AddressBookMutationResult SelectPrimary (
			std::string_view name, std::string_view current, std::string_view choice);
		/// Forget one inactive destination with the same checks.
		AddressBookMutationResult RemoveAlternative (
			std::string_view name, std::string_view current, std::string_view choice);
		/// Return owned pending action summaries under book admission.
		std::vector<PendingHostAction> GetPendingHostActions (size_t limit);
		/// Consume a local approval or denial exactly once. Revalidate
		/// the original name bindings before committing any change.
		AddressBookMutationResult ResolveHostAction (std::string_view id, bool approve);
		/// Snapshot stored merge conflicts under the book lock. Rows are
		/// sorted by name then offered label; truncated records more rows
		/// than the requested limit. No operands are logged.
		AddressBookConflictPage GetConflicts (size_t limit);
		/// Resolve one exact stored conflict using a nonzero current
		/// revision. Adopt runs the locked replace path and then removes
		/// the row; dismiss only removes the row and never writes a
		/// tombstone, binding or origin. Stale revisions return
		/// Unavailable; missing rows return NotFound.
		AddressBookMutationResult ResolveConflict (
			std::string_view name, std::string_view offered, uint64_t revision, bool adopt);
		/// Add a public binding. A different destination requires replace.
		/// Neither the name nor destination is logged on refusal.
		AddressAddResult AddAddressChecked (
			std::string_view name, std::string_view destination, bool replace, uint64_t revision = 0);
		AddressBookMutationResult AddAddress (std::string_view name, std::string_view destination, bool replace);
		AddressBookMutationResult RemoveAddress (std::string_view name);
		// Diagnostics only: number of live negative-cache entries. It never
		// exposes names or destinations.
		size_t GetNegativeCacheSize () const;
		// Deleted-host tombstones: subscription merges must not resurrect a
		// name the user removed. Patterns are bounded, ASCII-only names with
		// optional '*' wildcards; an explicit Add wins and clears a match.
		std::vector<std::string> GetDeletedHosts (size_t limit);
		AddressBookMutationResult BlockAddress (std::string_view name);
		AddressBookMutationResult UnblockAddress (std::string_view name);

		// Subscription administration. These helpers only edit the source
		// list: they never fetch, never block on a download and never stop
		// the address book. They may be called from the daemon administration
		// thread; the shared destination's io_context performs the reload.
		// The list is populated by Start(), and the daemon only serves these
		// commands after startup, so add/remove rewrites the complete list.
		std::vector<std::string> GetSubscriptions (size_t max) const;
		bool AddSubscription (std::string_view url, std::string & error);
		bool RemoveSubscription (std::string_view url, std::string & error);
		// Cumulative, saturating count of subscription offers declined
		// because the name already had a different destination. Diagnostics
		// only; bounded rows live in the conflict sidecar.
		uint64_t GetMergeConflicts () const { return m_MergeConflictCount.load (std::memory_order_relaxed); }

		/// A completed merge can be empty. A damaged or oversized batch
		/// or a refused public commit returns false.
		bool LoadHostsFromStream (std::istream && f, bool is_update);
		// Source-aware merge used by subscription downloads. `source` is a
		// resolved subscription host. Keep it in the local origin and conflict
		// records, out of diagnostics. A retraction must match both the
		// recorded origin and the current destination.
		bool LoadHostsFromStream (std::istream && f, bool is_update, std::string_view source);
		void DownloadComplete (bool success, const i2p::data::IdentHash & subscription, const std::string & etag,
			const std::string & lastModified);
		// Tri-state variant used by AddressBookSubscription. A 304 Not
		// Modified keeps the stored ETag, is not a failure and does not
		// advance the retry ladder.
		void DownloadComplete (AddressBookDownloadResult result, const i2p::data::IdentHash & subscription,
			const std::string & etag, const std::string & lastModified);
		//This method returns the ".b32.i2p" address
		std::string ToAddress (const i2p::data::IdentHash & ident) { return GetB32Address (ident); }
		std::string ToAddress (std::shared_ptr<const i2p::data::IdentityEx> ident)
		{
			return ToAddress (ident->GetIdentHash ());
		}

		bool GetEtag (const i2p::data::IdentHash & subscription, std::string & etag, std::string & lastModified);
		uint64_t GetSubscriptionUpdateIntervalSeconds () const;
		/// True when the source is due because no valid timestamp exists,
		/// the timestamp is corrupt/future, or the configured interval has
		/// elapsed.
		bool IsSubscriptionFetchDue (const i2p::data::IdentHash & subscription, uint64_t nowSeconds);
		bool GetSubscriptionLastFetched (const i2p::data::IdentHash & subscription, uint64_t & fetchedAt);
		bool SaveSubscriptionLastFetched (const i2p::data::IdentHash & subscription, uint64_t fetchedAt);
		bool IsEnabled () const { return m_IsEnabled; }

	private:
		void StartSubscriptions ();
		void StopSubscriptions ();

		void LoadHosts ();
		bool LoadDeletedHosts ();
		bool LoadAddressSources ();
		bool LoadAddressProperties ();
		void LoadMergeConflicts ();
		void LoadSubscriptions ();
		void LoadLocal ();

		// Subscription-source state is guarded by m_SubscriptionsMutex. These
		// helpers must be called with that lock held, except for
		// ReadSubscriptionSources (pure) and the timer handoff below.
		static std::vector<std::string> ReadSubscriptionSources ();
		void RebuildSubscriptionsLocked ();
		bool SaveSubscriptionsLocked (std::string & error);

		// The subscription timer belongs to the shared local destination's
		// io_context. RearmSubscriptionsTimer() must only run there.
		void RearmSubscriptionsTimer (std::chrono::seconds delay);
		// Caller holds m_SubscriptionsMutex. Replaces any pending wait and
		// respects the per-Start reload token.
		bool ArmSubscriptionsUpdateTimerLocked (
			std::chrono::seconds delay, boost::asio::io_context * service = nullptr);
		// Any thread: hands a re-arm to the io_context. Admission retains no
		// owner; Stop() revokes it and waits for an admitted re-arm. The
		// token rejects callbacks from an earlier run or executor.
		void PostSubscriptionsRearm (std::chrono::seconds delay);
		std::shared_ptr<std::atomic<bool>> ReloadToken () const;

		// Both posted re-arms and timer dispatch take admission before
		// m_SubscriptionsMutex. Neither may reenter a lifecycle operation.
		struct RearmAdmission
		{
			struct Wait { };
			std::mutex mutex;
			AddressBook * owner = nullptr;
		};
		using UpdateWait = std::function<void (const boost::system::error_code &)>;
		UpdateWait NewSubscriptionWaitLocked ();

		// One gate per run. Worker completion can call storage and post
		// a re-arm. Drain it outside the timer and job locks.
		struct DownloadAdmission
		{
			std::mutex mutex;
			AddressBook * owner = nullptr;
			void Complete (AddressBookDownloadResult result, const i2p::data::IdentHash & identity,
				const std::string & etag, const std::string & lastModified);
		};

		// Independent leaf barrier: never acquire another book lifecycle
		// barrier while holding it. Stop revokes before releasing storage.
		struct CacheAdmission
		{
			struct Generation
			{
			};
			std::mutex mutex;
			AddressBook * owner = nullptr;
			std::shared_ptr<const Generation> generation;
		};

		void RecordMergeConflict ();
		struct MergeConflictRecord
		{
			std::string destination;
			i2p::data::IdentHash offered;
			std::string source;
		};
		bool AddMergeConflictLocked (const std::string & name,
			const std::shared_ptr<const i2p::data::IdentityEx> & identity, std::string_view source,
			bool & capacityWarned);
		bool PruneMergeConflictsLocked ();
		bool SaveMergeConflictsLocked ();
		void PruneAndPersistMergeConflictsLocked ();
		AddressAddResult AddAddressCheckedLocked (const std::string & key,
			const std::shared_ptr<const i2p::data::IdentityEx> & identity, bool replace, uint64_t revision);

		static bool IsValidDeletedPattern (std::string_view pattern);
		static bool MatchesDeletedPattern (std::string_view pattern, std::string_view name);
		bool IsDeletedHostLocked (std::string_view name) const;
		bool SaveDeletedHostsLocked ();

		using Origins = std::map<std::string, std::string, std::less<>>;
		// Under m_AddressBookMutex, revoke feed authority before a local
		// replacement. Publish the new bindings only after the index commit.
		bool CommitPublicLocked (AddressBookStorage::Addresses & next, Origins origins,
			std::vector<std::string> deleted);
		void RetireIdentityLocked (const i2p::data::IdentHash & hash);

		void HandleSubscriptionsUpdateTimer (const boost::system::error_code & ecode);
		// Fetched timestamps are cached in memory so timer and scheduling paths
		// never read storage on the event-loop thread. RefreshSubscriptionFetchCache
		// runs from Start() (off the io_context); successful downloads update
		// the cache on the worker thread before posting the next timer.
		void RefreshSubscriptionFetchCache ();
		void RememberSubscriptionFetch (const i2p::data::IdentHash & subscription, uint64_t fetchedAt, bool persisted);
		// Returns the next delay in seconds. Sets dueNow when a known source is
		// due or a forced refresh is pending; unresolved identities and missing
		// timestamps contribute the configured interval/backoff instead of a
		// prompt refetch, so persistence failures cannot create a 1 s loop.
		uint64_t ComputeNextSubscriptionUpdateDelaySeconds (uint64_t now, bool * dueNow = nullptr);
		// Applies one download result, updates metadata/cache and returns the
		// delay to arm. DownloadComplete() posts that delay to the io_context.
		std::chrono::seconds ApplyDownloadResult (AddressBookDownloadResult result,
			const i2p::data::IdentHash & subscription, const std::string & etag, const std::string & lastModified);
		// Pure selection helper used by HandleSubscriptionsUpdateTimer:
		// forced URLs take precedence over bootstrap/default and due sources.
		std::shared_ptr<AddressBookSubscription> SelectSubscriptionForUpdate (
			const std::vector<std::shared_ptr<AddressBookSubscription>> & subscriptions, const std::string & forcedURL,
			bool bootstrap, const std::string & defaultSubURL, std::chrono::seconds & nextDelay, bool & waitingForDue);

		void StartLookups ();
		void StopLookups ();
		// The datagram receiver captures only the shared admission gate and
		// revokes its owner before Stop() releases storage. A receiver
		// callback cannot keep a raw book pointer alive across teardown.
		struct LookupAdmission
		{
			std::mutex mutex;
			std::condition_variable drained;
			AddressBook * owner = nullptr;
			std::weak_ptr<i2p::datagram::DatagramDestination> datagrams;
			i2p::datagram::DatagramVersion version = i2p::datagram::eDatagramV1;
			size_t active = 0;
		};
		bool StartSubscriptionDownload (const std::shared_ptr<AddressBookSubscription> & subscription);
		void StopSubscriptionDownload ();
		bool HasActiveSubscriptionDownload () const;
		void HandleLookupResponse (
			const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len);

		// Caller holds m_CacheAdmission->mutex; rearming must not relock.
		void ScheduleCacheUpdateLocked ();

	private:
		struct VerifiedHostAction
		{
			PendingHostAction review;
			std::shared_ptr<const i2p::data::IdentityEx> identity, previous;
			std::vector<std::string> removals;
			uint64_t issued = 0;
			bool wasPresent = false;
		};

		AddressBookMutationResult ChangeAlternative (
			std::string_view name, std::string_view current, std::string_view choice, bool select);
		void StageHostActionLocked (std::string_view line);
		bool MatchHostActionLocked (const VerifiedHostAction & action, std::vector<std::string> & removals) const;
		void ExpireHostActionsLocked (uint64_t now);
		std::map<std::string, VerifiedHostAction, std::less<>> m_PendingActions;
		std::map<std::string, uint64_t, std::less<>> m_ReviewedActions;
		std::mutex m_AddressBookMutex;
		AddressBookStorage::Addresses m_Addresses;
		std::optional<AddressBookStorage::Personal> m_Private { std::in_place };
		uint64_t m_PrivateRevision = 0, m_PrivatePublicRevision = 0;
		bool PrivateRevisionLocked (uint64_t revision);
		bool PublicFallbackLocked (std::string_view name) const;
		uint64_t m_SearchRevision = 0; // invalidated by mutations under the book lock
		struct HostsUpload
		{
			std::vector<char> input;
			~HostsUpload ();
		};
		struct HostsPlan
		{
			std::string owner;
			uint64_t revision = 0;
			std::chrono::steady_clock::time_point deadline;
			std::map<std::string, std::shared_ptr<const i2p::data::IdentityEx>, std::less<>> additions;
			std::string snapshot; // zero revision selects export
			std::unique_ptr<HostsUpload> upload;
			size_t offset = 0;
		};
		std::mutex m_ExportMutex;
		friend struct HostsReviewTestAccess;
		friend struct AddressBookCadenceTestAccess;
		friend class AddressBookSubscriptionJob;
		std::map<std::string, HostsPlan, std::less<>> m_HostsPlans;
		void ExpirePlansLocked ();
		bool AdmitPlanLocked (std::string_view owner);
		HostsReview PublishPlanLocked (HostsPlan && plan, HostsReview review);
		HostsReview PreviewHostsLocked (std::string_view owner, std::string_view text);
		bool EnsureRevisionLocked (uint64_t revision);
		std::optional<AddressBookStorage::NoteKey> NoteBindingLocked (
			std::string_view name, std::string_view label) const;
		struct AliasIndex
		{
			std::vector<std::pair<std::string, bool>> names;
			std::vector<std::pair<i2p::data::IdentHash, size_t>> bindings;
		};
		std::unique_ptr<AliasIndex> m_Aliases;
		std::vector<std::string> m_DeletedHosts;
		// Origin of entries that a subscription supplied; see the file
		// comment.
		Origins m_AddressSources; // name to canonical subscription host
		std::map<std::pair<std::string, i2p::data::IdentHash>, MergeConflictRecord> m_MergeConflicts;
		detail::NegativeAddressCache m_NegativeCache;
		std::map<i2p::data::IdentHash, std::shared_ptr<AddressResolver>> m_Resolvers; // local destination->resolver
		const std::shared_ptr<LookupAdmission> m_LookupAdmission;
		i2p::datagram::DatagramDestination::ReceiverRegistration m_LookupReceiver;
		detail::AddressLookupRequests m_Lookups;
		std::shared_ptr<AddressBookStorage> m_Storage;
		// Subscription completion and administrative reads use different
		// threads. This flag does not grant access to the storage object.
		std::atomic<bool> m_IsLoaded;
		// Subscription worker ownership is confined to the timer executor
		// and Stop. The mutex protects only the handoff; callbacks use the
		// job's own barrier and never this book lock.
		mutable std::mutex m_DownloadMutex;
		std::unique_ptr<SubscriptionDownloadWorker> m_DownloadWorker;
		std::atomic<int> m_NumRetries;
		// Deterministic exception-injection seam for the worker's redacted
		// retry regression.
		std::atomic<bool> m_ThrowSubscriptionDownloadForTesting { false };
		struct SubscriptionFetchRecord
		{
			uint64_t fetchedAt = 0;
			bool persisted = false;
		};
		// Leaf mutex: never acquire another book lock while holding it.
		mutable std::mutex m_SubscriptionFetchMutex;
		std::map<i2p::data::IdentHash, SubscriptionFetchRecord> m_SubscriptionFetchTimes;
		// Subscription sources, guarded by m_SubscriptionsMutex. The URL list
		// is the persisted authority; the objects are rebuilt from it and are
		// shared so an in-flight download keeps its source alive.
		mutable std::mutex m_SubscriptionsMutex;
		std::vector<std::string> m_SubscriptionURLs;
		std::vector<std::shared_ptr<AddressBookSubscription>> m_Subscriptions;
		std::string m_ForcedRefreshURL; // explicitly added source, one prompt fetch
		std::shared_ptr<AddressBookSubscription> m_DefaultSubscription; // in case if we don't know any addresses yet
		// Immutable handle; queued posts can retain it beyond destruction.
		const std::shared_ptr<RearmAdmission> m_RearmAdmission;
		std::shared_ptr<DownloadAdmission> m_DownloadAdmission;
		// One token per wait. Guarded by m_SubscriptionsMutex.
		std::shared_ptr<const RearmAdmission::Wait> m_SubscriptionWait;
		const std::shared_ptr<CacheAdmission> m_CacheAdmission;
		std::shared_ptr<std::atomic<bool>> m_ReloadAlive; // see PostSubscriptionsRearm()
		std::atomic<uint64_t> m_MergeConflictCount;
		std::unique_ptr<boost::asio::steady_timer> m_SubscriptionsUpdateTimer, m_AddressCacheUpdateTimer;
		std::atomic<bool> m_IsEnabled;
	};

	class AddressBookSubscription
	{
	public:
		AddressBookSubscription (std::string_view link);
		std::string_view GetLink () const { return m_Link; }

	private:
		friend class AddressBookSubscriptionJob;
		std::string m_Link, m_Etag, m_LastModified;
		i2p::data::IdentHash m_Ident { };
		// m_Etag must be surrounded by ""
	};

	class AddressResolver
	{
	public:
		AddressResolver (std::shared_ptr<ClientDestination> destination);
		~AddressResolver ();
		/// False if this resolver failed to claim its request port.
		bool IsRegistered () const { return static_cast<bool> (m_RequestReceiver); }
		void AddAddress (const std::string & name, const i2p::data::IdentHash & ident);

	private:
		static void HandleRequest (const std::shared_ptr<detail::AddressResolverState> & state,
			const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len);

	private:
		// The receiver callback captures only this shared state, never the
		// resolver. Destruction can therefore reset the registration without
		// being a callback lifetime barrier.
		std::shared_ptr<detail::AddressResolverState> m_State;
		i2p::datagram::DatagramDestination::ReceiverRegistration m_RequestReceiver;
	};
}
}

#endif
