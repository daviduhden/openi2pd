/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Torrents.
 *
 * Declares the torrent metadata, piece/file and peer-connection model
 * plus the BEP-encoded parser, path-containment checks and bounded file
 * I/O helpers used by the torrent engine.
 *
 */

#ifndef TORRENTS_H__
#define TORRENTS_H__

#ifndef NO_TORRENTS

#include <inttypes.h>
#include <string.h>
#include <openssl/sha.h>
#include <boost/asio.hpp>
#include <boost/dynamic_bitset.hpp>
#include <boost/logic/tribool.hpp>
#include <memory>
#include <functional>
#include <vector>
#include <algorithm>
#include <array>
#include <atomic>
#include <list>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <random>
#include <tuple>
#include <utility>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <filesystem>
#include <fstream>
#include <mutex>
#include "util.h"
#include "Timestamp.h"
#include "TorrentsComments.h"
#include "TorrentsControl.h"
#include "TorrentsState.h"
#include "TorrentPayloadStorage.h"
#include "Streaming.h"
#include "I2PService.h"
#include "TorrentsBudget.h"
#include "TorrentsPeerPipeline.h"

namespace i2p
{
namespace torrents
{
	/// Validate bounded UTF-8 metainfo display/edit text. Tab and LF are
	/// allowed; other C0 controls, DEL, C1 controls (U+0080..U+009F) and
	/// malformed encodings are refused. Imported byte strings remain
	/// unchanged; presentation code can omit invalid values.
	bool IsValidTorrentMetaText (std::string_view text, size_t maxBytes);

	/// Validate optional BEP 19 creation web seeds before traversal or
	/// hashing. Each entry must be 1..2048 bytes accepted by the I2P HTTP
	/// resource authority, at most 32 distinct URLs are allowed, and the
	/// encoded `url-list` list must fit the 16 KiB raw top-level extra
	/// cap. Private creation requires an empty list. Diagnostics must stay
	/// generic and never echo a rejected URL.
	bool IsValidTorrentCreationWebSeeds (const std::vector<std::string> & webSeeds, bool privateTorrent);

	/// Bencode readers parse one value from the front of @a buf and return
	/// the consumed byte count, or 0 for a malformed value. A successful
	/// prefix can leave trailing bytes; callers requiring a complete frame
	/// must compare the count with buf.size(). Views in results borrow buf
	/// and cannot outlive it. See BEP 3:
	/// https://www.bittorrent.org/beps/bep_0003.html.
	std::pair<std::string_view, size_t> ExtractByteString (std::string_view buf);
	std::pair<int64_t, size_t> ExtractInteger (std::string_view buf);
	/// The handler sees a decoded key and the encoded value suffix. A
	/// nonzero return consumes that many value bytes; 0 falls back to
	/// generic parsing, so 0 cannot be used by the handler alone to reject
	/// a value.
	size_t ParseDictionary (std::string_view buf,
		std::function<size_t (std::string_view key, std::string_view buf)> handler = nullptr, size_t depth = 0);
	/// Return borrowed decoded keys and encoded value slices, plus bytes
	/// consumed.
	std::pair<std::map<std::string_view, std::string_view>, size_t> ExtractDictionary (
		std::string_view buf); // decoded keys, encoded values
	/// Parse a list with the same handler fallback and prefix semantics as
	/// the dictionary reader; nesting and item counts have fixed parser
	/// limits.
	size_t ParseList (
		std::string_view buf, std::function<size_t (std::string_view buf)> handler = nullptr, size_t depth = 0);
	/// Collect byte-string elements as borrowed views. A malformed list or
	/// a non-string element returns an empty vector and a zero consumed
	/// count.
	std::pair<std::vector<std::string_view>, size_t> ParseStringList (std::string_view buf);
	std::string CreateByteString (std::string_view str);
	std::string CreateInteger (int64_t v);
	std::string CreateDictionary (const std::vector<std::pair<std::string_view, std::string_view>> & items);
	std::string CreateList (const std::vector<std::string> & items);
	template <size_t sz> std::pair<size_t, bool> ParseByteArray (std::string_view buf, std::array<uint8_t, sz> & arr)
	{
		auto [str, len] = ExtractByteString (buf);
		if (len && str.size () == sz)
		{
			memcpy (arr.data (), str.data (), sz);
			return { len, true };
		}
		return { len, false };
	}

	constexpr size_t REQUEST_BLOCK_SIZE = 16384;
	static_assert (REQUEST_BLOCK_SIZE == TORRENT_BUDGET_BLOCK_SIZE, "layered budget block size must match");
	/// Remove a service-thread registry entry only for its current owner.
	/// Retire before posting teardown: a delayed close of an older peer
	/// must not erase a replacement registered under the same identity.
	template <typename Registry, typename Key, typename Peer>
	bool RetirePeerConnection (Registry & registry, const Key & key, const std::shared_ptr<Peer> & owner)
	{
		if (!owner) return false;
		const auto it = registry.find (key);
		if (it == registry.end () || it->second.lock () != owner) return false;
		registry.erase (it);
		return true;
	}

	constexpr size_t MIN_PIECE_LENGTH = 16 * 1024; // 16K
	// Match Java I2PSnark Storage.MAX_PIECE_SIZE and MAX_PIECES so
	// metadata accepted there is not rejected for a wider native bound,
	// and metadata beyond the Java limits fails closed here too.
	constexpr size_t MAX_PIECE_LENGTH = 64 * 1024 * 1024; // 64M
	constexpr size_t MAX_NUM_TORRENT_PIECES = 64 * 1024; // 64K
	// Bound the eager per-piece std::vector&lt;BlockStatus&gt; allocation.
	// This is independent of the nominal piece count: 65536 pieces of
	// 64 MiB would otherwise request 256 MiB of status entries before
	// any data arrives. The 16 KiB block granularity also limits parsed
	// payloads to roughly 64 GiB regardless of piece length.
	constexpr size_t MAX_TORRENT_BLOCKS = 4 * 1024 * 1024;
	// Match Java I2PSnark Storage.MAX_TOTAL_SIZE = MAX_PIECE_SIZE *
	// MAX_PIECES. Keep the arithmetic in 64 bits. On ILP32 the product
	// below is 2^42 and previously wrapped to zero because both
	// operands are size_t.
	constexpr uint64_t MAX_TORRENT_LENGTH
		= static_cast<uint64_t> (MAX_PIECE_LENGTH) * static_cast<uint64_t> (MAX_NUM_TORRENT_PIECES); // 4T
	static_assert (MAX_PIECE_LENGTH == 64ULL * 1024 * 1024, "MAX_PIECE_LENGTH must match Java I2PSnark");
	static_assert (MAX_NUM_TORRENT_PIECES == 64ULL * 1024, "MAX_NUM_TORRENT_PIECES must match Java I2PSnark");
	static_assert (MAX_TORRENT_LENGTH == (uint64_t { 4 } << 40), "MAX_TORRENT_LENGTH must stay at 4 TiB");
	static_assert (MAX_TORRENT_LENGTH > 0, "MAX_TORRENT_LENGTH must not overflow");
	static_assert (sizeof (MAX_TORRENT_LENGTH) == sizeof (uint64_t), "limit must be a 64-bit constant");
	// Java I2PSnark's SnarkManager defaults maxFilesPerTorrent to 2000
	// (i2psnark.maxFilesPerTorrent). Keep the previous native ceiling as
	// the bounded absolute maximum so explicit configuration and persisted
	// local-state records up to 10000 files remain representable, while
	// imports, creation, admission and existing-torrent loading default to
	// the Java limit; persisted torrents above 2000 require raising
	// maxfilespertorrent just as Java requires raising its property.
	constexpr size_t DEFAULT_MAX_NUM_TORRENT_FILES = 2000;
	constexpr size_t MAX_NUM_TORRENT_FILES = 10000;
	static_assert (DEFAULT_MAX_NUM_TORRENT_FILES == 2000, "default file limit must match Java I2PSnark");
	constexpr bool IsValidNumTorrentFiles (size_t value)
	{
		return value >= 1 && value <= MAX_NUM_TORRENT_FILES;
	}
	constexpr size_t TorrentFileLimitOrDefault (size_t configured)
	{
		return IsValidNumTorrentFiles (configured) ? configured : DEFAULT_MAX_NUM_TORRENT_FILES;
	}
	/// Per-job creation limit override read by Torrent::CreateV1 when its
	/// explicit limit argument is zero. The tunnel scopes this on the disk
	/// worker around CreateTorrentFromPath without changing creator APIs.
	size_t CurrentTorrentFileLimit ();
	class TorrentFileLimitScope
	{
	public:
		explicit TorrentFileLimitScope (size_t limit);
		~TorrentFileLimitScope ();
		TorrentFileLimitScope (const TorrentFileLimitScope &) = delete;
		TorrentFileLimitScope & operator= (const TorrentFileLimitScope &) = delete;

	private:
		size_t m_Previous = 0;
	};
	constexpr size_t MAX_NUM_TRACKERS = 512;
	constexpr size_t MAX_TRACKER_ANNOUNCE_LENGTH = 2048;
	constexpr size_t MAX_TORRENT_WEB_SEEDS = 32;
	constexpr size_t MAX_TORRENT_WEB_SEED_LENGTH = 2048;
	// Raw top-level extras (including a BEP 19 url-list) share this cap.
	constexpr size_t MAX_TORRENT_TOP_LEVEL_EXTRA_BYTES = 16 * 1024;
	constexpr uint16_t TORRENT_PORT = 6881; //  not used by required by protocol
	constexpr int MIN_TRACKER_REQUESTS_INTERVAL = 15 * 1000; // in milliseconds
	constexpr int MAX_TRACKER_REQUESTS_INTERVAL = 24 * 3600 * 1000; // in milliseconds
	// BEP 3 "interval"/"min interval" arrive in seconds. Java 2.14.0's
	// TrackerClient floors a tracker-advertised interval at
	// MIN_TRACKER_ANNOUNCE_INTERVAL (15 min) and keeps a larger "min
	// interval", so a tracker answering "interval=30" is announced to
	// every 15 minutes and not 30 times more often than Java. This floor
	// applies to values a tracker advertised only.
	// MIN_TRACKER_REQUESTS_INTERVAL above stays the internal retry/status
	// granularity: a retry after a failure must never wait 15 min.
	constexpr int MIN_TRACKER_ANNOUNCE_INTERVAL = 15 * 60; // in seconds
	// Java's consecutive-failure sleep cap (TrackerClient LONG_SLEEP). The
	// retry interval doubles per failure and stops here instead of growing
	// to MAX_TRACKER_REQUESTS_INTERVAL (24 h).
	constexpr int MAX_TRACKER_FAILURE_BACKOFF = 30 * 60; // in seconds
	constexpr int DHT_TORRENT_UPDATE_INTERVAL = 880; // in seconds
	constexpr int DHT_TORRENT_UPDATE_INTERVAL_VARIANCE = 130; // in seconds
	constexpr int DHT_TORRENT_INITIAL_UPDATE_INTERVAL = 100; // in seconds
	constexpr int DHT_TORRENT_INITIAL_UPDATE_INTERVAL_VARIANCE = 40; // in seconds
	// Peer/connection limits. They bound outbound dialing and inbound
	// accepts per torrent and for the whole tunnel, so neither tracker
	// responses, PEX, DHT answers nor incoming streams can create an
	// unbounded set of connections. Rotation evicts only idle established
	// peers.
	// Java I2PSnarkUtil.MAX_CONNECTIONS is 24. Keep 40 as the native
	// explicit-configuration/persisted hard ceiling so existing saved
	// limits remain valid, but use the Java default for new/default state.
	constexpr size_t MAX_PEERS_PER_TORRENT = 40;
	constexpr size_t DEFAULT_MAX_PEERS_PER_TORRENT = 24;
	static_assert (DEFAULT_MAX_PEERS_PER_TORRENT <= MAX_PEERS_PER_TORRENT, "peer default exceeds hard cap");
	constexpr size_t MAX_TOTAL_PEERS = 200;
	// Concurrent outbound dials whose stream is still being established.
	constexpr size_t MAX_DIALS_PER_TORRENT = 5;
	constexpr size_t MAX_TOTAL_DIALS = 32;
	constexpr uint64_t PEER_DIAL_TIMEOUT = 60; // in seconds
	// One tracker response may only contribute this many candidates.
	constexpr size_t MAX_PEERS_PER_TRACKER_RESPONSE = 200;
	// Reject oversized tracker bodies before bencode parsing; a response
	// cannot need megabytes to describe a bounded peer set.
	constexpr size_t MAX_TRACKER_RESPONSE_BODY = 512 * 1024;
	constexpr size_t MAX_TRACKER_ID_LENGTH = 64;
	// I2P PEX keeps its 32-byte destination format: bound the number of
	// destinations per message and the per-connection announcement memory.
	constexpr size_t MAX_PEX_PEERS_PER_MESSAGE = 50;
	constexpr size_t MAX_PEX_TRACKED_PEERS = 200;
	constexpr int PEER_PEX_SEND_INTERVAL = 120; // in seconds
	constexpr int PEER_PEX_RECEIVE_WINDOW = 60; // in seconds
	constexpr size_t MAX_PEX_RECEIVE_MESSAGES = 2;
	constexpr size_t MAX_PEX_RECEIVE_PEERS = 100;
	constexpr int PEER_DHT_HINT_INTERVAL = 60; // in seconds (received hints)
	// Outgoing i2p_dht advertisement interval. BEP10 handshakes can be
	// repeated by a peer, so the advertisement needs its own
	// per-connection gate instead of relying on "it only happens once at
	// negotiation".
	constexpr uint64_t PEER_DHT_ADVERTISE_INTERVAL = 60; // in seconds
	constexpr size_t PEER_CONNECTION_RECEIVE_BUFFER_SIZE = 65535;
	// A peer-wire message is prefixed by a 4-byte big-endian length. The
	// whole frame (prefix included) must fit in the receive buffer,
	// otherwise a message of exactly 65535 bytes would set m_NextMsgLength
	// to 65539 and leave the connection permanently unable to make
	// progress.
	constexpr size_t MAX_PEER_MSG_LEN = PEER_CONNECTION_RECEIVE_BUFFER_SIZE - 4;
	static_assert (MAX_PEER_MSG_LEN + 4 == PEER_CONNECTION_RECEIVE_BUFFER_SIZE, "peer frame must fit the buffer");
	constexpr bool IsPeerMessageLengthAllowed (uint64_t msgLen)
	{
		return msgLen <= MAX_PEER_MSG_LEN;
	}
	constexpr int PEER_CONNECTION_MAX_IDLE = 3600; // in seconds
	// Java PeerCoordinator.MAX_INACTIVE/MAX_SEED_INACTIVE. Both directions
	// must stay active; a remote seed we are not interested in expires
	// after four minutes, every other established peer after eight.
	constexpr uint64_t PEER_MAX_INACTIVE = 8 * 60; // in seconds
	constexpr uint64_t PEER_MAX_SEED_INACTIVE = 4 * 60; // in seconds
	constexpr uint64_t PeerInactiveTimeout (bool remoteSeed, bool localInterested)
	{
		return remoteSeed && !localInterested ? PEER_MAX_SEED_INACTIVE : PEER_MAX_INACTIVE;
	}
	constexpr bool IsPeerInactive (uint64_t now, uint64_t lastSent, uint64_t lastReceived, uint64_t timeout)
	{
		if (!timeout) return false;
		const uint64_t sinceSent = now > lastSent ? now - lastSent : 0;
		const uint64_t sinceReceived = now > lastReceived ? now - lastReceived : 0;
		return sinceSent > timeout || sinceReceived > timeout;
	}
	constexpr int PEER_KEEP_SEND_INTERVAL = 95; // in seconds
	// Native negotiation bounds remain 8..24 with MIN default.
	// Divergence: Java 2.14.1 PeerState uses 5..12 and defaults to 12.
	// The AIMD pipeline target is clamped to this negotiated ceiling.
	constexpr size_t MIN_NUM_REQUESTS = 8;
	constexpr size_t MAX_NUM_REQUESTS = 24;
	static_assert (PeerRequestPipeline::AbsoluteMaximum == MAX_NUM_REQUESTS, "pipeline ceiling must match request cap");
	constexpr size_t MAX_NUM_PIECES = 6;
	constexpr size_t MAX_INCOMING_REQUESTS_QUEUE_SIZE = 32;
	// Per-request stall recovery. An outbound block request that the peer
	// has not delivered within this many seconds is released so the block
	// becomes requestable again (here or on another connection).
	// Deliberately below PEER_KEEP_SEND_INTERVAL (95 s) so the per-request
	// deadline fires first; the blanket release on a send-idle connection
	// stays a safety net for connections that keep sending keep-alives or
	// other blocks.
	// Divergence: Java PeerConnectionOut retransmits after 7 min
	// (2 * SEND_TIMEOUT + 60 s); native retires the lease at 60 s and
	// leaves reselection to the torrent instead of duplicating wire
	// requests.
	constexpr uint64_t PEER_REQUEST_TIMEOUT = 60; // in seconds
	// Peer transfer rates use a linearly decaying average. Every block
	// adds its actual byte count to the already-decayed rate, and reads
	// decay the last sample without mutating it. Compared with a fixed
	// sampling window this reports short bursts immediately and decays
	// idle connections smoothly. The monotonic timestamp is milliseconds
	// and a non-monotonic reading never raises the rate.
	constexpr uint64_t PEER_RATE_DECAY_TIME = 10000; // milliseconds
	constexpr int PIECE_INACTIVITY_TIMEOUT = 22; // in seconds
	constexpr int HANDSHAKE_RECEIVE_TIMEOUT = 20; // in seconds
	constexpr int TORRENT_FILE_FLUSH_INTERVAL = 30; // in seconds
	constexpr int TORRENT_FILE_INACTIVITY_TIMEOUT = 90; // in seconds
	// Routine per-piece resume persistence is throttled. A fast swarm can
	// verify many pieces per second, and each update is one atomic replace
	// plus fsync (or one isolated-storage request) on the disk service.
	// Explicit transitions (stop, removal, completion, final shutdown) do
	// not go through this interval.
	constexpr uint64_t TORRENT_RESUME_UPDATE_INTERVAL = 120 * 1000; // in milliseconds

	constexpr size_t HANDSHAKE_MSG_LENGTH = 68;
	constexpr size_t INTERESTED_MSG_LENGTH = 5;
	constexpr size_t NOTINTERESTED_MSG_LENGTH = 5;
	constexpr size_t CHOKE_MSG_LENGTH = 5;
	constexpr size_t UNCHOKE_MSG_LENGTH = 5;
	constexpr size_t HAVE_ALL_MSG_LENGTH = 5;
	constexpr size_t HAVE_NONE_MSG_LENGTH = 5;
	constexpr size_t REQUEST_MSG_PAYLOAD_LENGTH = 12;
	constexpr size_t REQUEST_MSG_LENGTH = REQUEST_MSG_PAYLOAD_LENGTH + 5;
	constexpr size_t REJECT_REQUEST_MSG_PAYLOAD_LENGTH = 12;
	constexpr size_t REJECT_REQUEST_MSG_LENGTH = REJECT_REQUEST_MSG_PAYLOAD_LENGTH + 5;
	constexpr size_t HAVE_MSG_PAYLOAD_LENGTH = 4;
	constexpr size_t PIECE_MSG_LENGTH = 13; // length + id + index + offset
	constexpr size_t CANCEL_MSG_PAYLOAD_LENGTH = 12;
	constexpr size_t CANCEL_MSG_LENGTH = CANCEL_MSG_PAYLOAD_LENGTH + 5;

	// Pure transfer-scheduling rules. They are constexpr and socket-free
	// so the regression test can pin them without a connection, a timer or
	// a thread.

	// True when an outbound block request sent at `requestedAt` (monotonic
	// seconds) has exceeded `timeout`. A zero `requestedAt` (unknown, e.g.
	// a request queued before this bookkeeping existed) or a zero timeout
	// never expires, and clock non-monotonicity is treated as "not yet".
	constexpr bool ShouldExpireOutgoingRequest (uint64_t requestedAt, uint64_t now, uint64_t timeout)
	{
		if (!requestedAt || !timeout || now < requestedAt) return false;
		return now - requestedAt >= timeout;
	}

	// Decayed peer rate after `elapsed` milliseconds. The result is exact
	// integer floor(rate * (window - elapsed) / window) without overflowing
	// when the rate is large: split the multiplication by the window.
	constexpr uint64_t DecayPeerRateByElapsed (uint64_t rate, uint64_t elapsed)
	{
		if (!rate) return 0;
		if (elapsed >= PEER_RATE_DECAY_TIME) return 0;
		const uint64_t remaining = PEER_RATE_DECAY_TIME - elapsed;
		return (rate / PEER_RATE_DECAY_TIME) * remaining
			+ (rate % PEER_RATE_DECAY_TIME) * remaining / PEER_RATE_DECAY_TIME;
	}

	// Decay a stored rate using its last block timestamp (monotonic
	// milliseconds). Unknown timestamps mean no sample; a clock regression
	// preserves the last reported rate instead of wrapping.
	constexpr uint64_t DecayPeerRateAt (uint64_t rate, uint64_t lastTimestamp, uint64_t now)
	{
		if (!rate || !lastTimestamp) return 0;
		if (now <= lastTimestamp) return rate;
		return DecayPeerRateByElapsed (rate, now - lastTimestamp);
	}

	// Commit one received or sent block to a decaying rate. `bytes` must be
	// the actual wire payload length, not the nominal block size.
	constexpr uint64_t AddPeerRateSample (uint64_t rate, uint64_t lastTimestamp, uint64_t now, size_t bytes)
	{
		const uint64_t current = DecayPeerRateAt (rate, lastTimestamp, now);
		if (!bytes) return current;
		const auto amount = static_cast<uint64_t> (bytes);
		// Split by the window to avoid overflowing bytes * 1000.
		const uint64_t contribution
			= (amount / PEER_RATE_DECAY_TIME) * 1000 + (amount % PEER_RATE_DECAY_TIME) * 1000 / PEER_RATE_DECAY_TIME;
		return current + contribution;
	}

	// Bytes one transferred block charges to the peer and torrent
	// counters. BEP 3 requests carry their own length and the final block
	// of a piece is shorter than REQUEST_BLOCK_SIZE, so the nominal block
	// size must never be used to account a variable-length block.
	constexpr size_t BlockTransferBytes (size_t payloadLength)
	{
		return payloadLength;
	}

	// A piece counts as transferred progress only when its bytes are
	// present, hashed against the metainfo and flushed to storage. The
	// same rule guards IsFileComplete so a saving piece cannot report a
	// finished file.
	constexpr bool IsPieceProgressComplete (bool complete, bool verified, bool saving)
	{
		return complete && verified && !saving;
	}

	// extensions
	constexpr std::string_view EXTENSION_NAME_UT_METADATA { "ut_metadata" };
	constexpr uint8_t EXTENSION_MSGID_UT_METADATA = 1;
	/// BEP 9 peer metadata ceiling matching Java
	/// ExtensionHandler.MAX_METADATA_SIZE:
	/// MAX_NUM_TORRENT_PIECES * 20 * 5 / 4 == 1,638,400 bytes.
	/// Local metainfo parsing, import, creation and persistence keep
	/// MAX_TORRENT_METADATA_SIZE (8 MiB).
	constexpr size_t MAX_PEER_METADATA_SIZE = MAX_NUM_TORRENT_PIECES * 20 * 5 / 4;
	static_assert (MAX_PEER_METADATA_SIZE == 1638400, "BEP 9 peer metadata ceiling must match Java I2PSnark");
	static_assert (
		MAX_PEER_METADATA_SIZE < MAX_TORRENT_METADATA_SIZE, "peer metadata ceiling is distinct from local metainfo");

	/// Service-thread BEP 9 assembly shared by all peers of one magnet.
	/// Numeric owners identify connection lifetimes without borrowing peers.
	/// Each owner may reserve one block for 30 seconds. Only that live lease
	/// may fill the block, with exactly the advertised total and block length.
	/// Full info-hash verification precedes TakeVerified; failures clear all
	/// leases and back off for 30..300 seconds. No paths or files are touched.
	class MetadataDownload
	{
	public:
		using Owner = uint64_t;
		enum class Result
		{
			Rejected,
			Accepted,
			Complete,
			HashMismatch
		};
		static constexpr uint64_t REQUEST_TIMEOUT = 30;
		std::optional<size_t> Request (Owner owner, size_t totalSize, uint64_t now);
		Result Receive (Owner owner, size_t piece, size_t totalSize, std::span<const uint8_t> data,
			const std::array<uint8_t, SHA_DIGEST_LENGTH> & infoHash, uint64_t now);
		bool Reject (Owner owner, size_t piece, uint64_t now);
		void Release (Owner owner);
		/// Explicit owner stop/removal starts a fresh download, including retry.
		void Reset ();
		/// Move out verified bytes; empty until the complete hash matches.
		std::vector<uint8_t> TakeVerified ();
		size_t Size () const { return m_Data.size (); }
		size_t Received () const { return m_Received; }

	private:
		struct Block
		{
			Owner owner = 0;
			uint64_t deadline = 0;
			bool received = false;
		};
		void Expire (uint64_t now);
		void ClearAssembly ();
		std::vector<uint8_t> m_Data;
		std::vector<Block> m_Blocks;
		size_t m_Received = 0;
		uint64_t m_LastProgress = 0, m_RetryAt = 0, m_FailureDelay = 30;
		size_t m_AlternateSize = 0, m_PreferredSize = 0;
		uint64_t m_PreferredUntil = 0;
		bool m_Verified = false;
	};
	constexpr std::string_view EXTENSION_NAME_I2P_PEX { "i2p_pex" };
	constexpr uint8_t EXTENSION_MSGID_I2P_PEX = 2;
	constexpr std::string_view EXTENSION_NAME_I2P_DHT { "i2p_dht" };
	constexpr uint8_t EXTENSION_MSGID_I2P_DHT = 3;
	// BEP10 "v" client string. Kept only for diagnostics and bounded, so
	// one handshake cannot grow per-connection state arbitrarily.
	constexpr size_t MAX_EXTENDED_CLIENT_VERSION_LENGTH = 64;
	// Bound the extension map a single handshake may install.
	constexpr size_t MAX_EXTENDED_HANDSHAKE_EXTENSIONS = 64;

	// Pure BEP11 / i2p_dht decoders. They are side-effect free: no
	// logging, no network and no torrent/connection state, so the
	// peer-wire handlers and the fuzz/regression tests share exactly one
	// parser. `malformed` means the whole message must be ignored;
	// otherwise `peers`/`port` is the bounded subset that may be used.

	// BEP11 for I2P: "added" is a plain concatenation of 32-byte
	// destination hashes. There is no "added.f"/"dropped" in this profile.
	// Zero hashes and duplicates are dropped, the result is capped at
	// MAX_PEX_RECEIVE_PEERS and the dictionary must be consumed exactly.
	struct PEXDecodeResult
	{
		std::vector<i2p::data::IdentHash> peers;
		bool malformed = false;
	};
	PEXDecodeResult DecodePEXAdded (std::string_view dictionary);

	// i2p_dht port hint. "port" must be 1..65534; "rport" is optional and
	// only informative (Java uses "port"), so a present but unrelated
	// "rport" is tolerated and reported through rportMismatch for a debug
	// log. The dictionary must be consumed exactly.
	struct DHTHintResult
	{
		std::optional<uint16_t> port;
		bool malformed = false;
		bool rportMismatch = false;
	};
	DHTHintResult DecodeDHTHint (std::string_view dictionary);

	// Legacy BEP 5 PORT (message type 9) carries exactly one big-endian
	// uint16. Zero and 65535 cannot name a usable port+1 pair and are ignored
	// like Java's gotPort check.
	std::optional<uint16_t> DecodeLegacyDHTPort (const uint8_t * buf, size_t len);

	enum MessageType
	{
		eMessageTypeChoke = 0,
		eMessageTypeUnchoke = 1,
		eMessageTypeInterested = 2,
		eMessageTypeNotInterested = 3,
		eMessageTypeHave = 4,
		eMessageTypeBitfield = 5,
		eMessageTypeRequest = 6,
		eMessageTypePiece = 7,
		eMessageTypeCancel = 8,
		// Legacy BEP 5 DHT port advertisement.
		eMessageTypePort = 9,
		// BEP6
		eMessageTypeSuggestPiece = 13,
		eMessageTypeHaveAll = 14,
		eMessageTypeHaveNone = 15,
		eMessageTypeRejectRequest = 16,
		eMessageTypeAllowedFast = 17,
		// BEP10
		eMessageTypeExtended = 20
	};

	// Path helpers shared by the torrent metadata parser, the download
	// session and the tests. They are purely lexical unless stated
	// otherwise.
	//
	// IsSafeRelativePath accepts only a non-empty relative path whose
	// components are neither "." nor ".." and which has no root name or
	// root directory. A caller must still anchor the result at a trusted
	// root.
	bool IsSafeRelativePath (const std::filesystem::path & path);

	/// Convert one validated UTF-8 metainfo component to a native path.
	/// Reject empty, dot, separator, overlong and NUL input. Windows uses an
	/// explicit UTF-8 to UTF-16 conversion with invalid-sequence rejection so
	/// a torrent name never depends on the host ANSI code page; POSIX keeps
	/// the validated bytes unchanged.
	std::filesystem::path TorrentPathFromUtf8 (std::string_view utf8);

	/// Convert a bounded UTF-8 filesystem path (for example a control-file
	/// argument) without treating it as a single component. Windows performs
	/// an explicit UTF-8 to UTF-16 conversion; empty, NUL, oversized or
	/// invalid UTF-8 input returns an empty path.
	std::filesystem::path TorrentPathFromUtf8Path (std::string_view utf8);

	/// Render one native metainfo path component as UTF-8 bytes.
	std::string TorrentPathComponentToUtf8 (const std::filesystem::path & component);

	/// True when one path component, taken on its own, names a Win32 DOS
	/// device instead of a file.
	///
	/// Win32 resolves CON, PRN, AUX, NUL, COM1..COM9 and LPT1..LPT9
	/// whatever extension follows, and it strips the trailing spaces and
	/// dots of the part before the first '.' before doing so: "CON .txt",
	/// "AUX..txt" and "NUL ." all address the device. A peer-supplied
	/// metainfo path component may not, because writing to it would leave
	/// the download root. The predicate is platform independent so its
	/// regression runs everywhere; only the Windows metainfo name check
	/// (AdjustName) rejects on it, since a POSIX filesystem has no device
	/// names of this shape. A future Windows storage backend must apply
	/// the same predicate to every relative payload component.
	bool IsWindowsReservedDeviceName (std::string_view component);

	// Purely lexical containment check for callers on the network/control
	// thread. It performs no filesystem access (no symlink or existence
	// checks); the storage service must still call IsPathWithinRoot and
	// the no-follow helpers before opening, creating, renaming or
	// deleting.
	bool IsPathLexicallyWithinRoot (const std::filesystem::path & root, const std::filesystem::path & target);

	// True when target is lexically inside root and no existing component
	// (including root itself) is a symlink/reparse point. Missing trailing
	// components are accepted so files can be created, but the caller must
	// recheck before use (and the safe file helpers below do not follow
	// symlinks at the leaf or below root).
	bool IsPathWithinRoot (
		const std::filesystem::path & root, const std::filesystem::path & target, bool allowDirectoryLeaf);

	// Bounded file helpers. Reads stop at maxBytes instead of trusting an
	// on-disk size, reject symlink leaves/reparse points and non-regular
	// files (FIFOs and devices cannot stall the disk service), and report
	// truncated files as failure. Require a single name before
	// truncating a regular leaf. POSIX uses O_NOFOLLOW below the
	// trusted root. Windows opens the leaf as a reparse point for
	// inspection but still depends on stable parent paths. Keep the
	// root inaccessible to external writers on both platforms.
	bool ReadFileBoundedNoFollow (
		const std::filesystem::path & path, size_t maxBytes, std::vector<uint8_t> & content, std::string & error);
	bool WriteFileNoFollow (const std::filesystem::path & path, const void * data, size_t len);
	// Atomic replace beneath the authorized root. POSIX anchors traversal
	// and fsyncs data and parent; Windows retains check/open reparse-point
	// races. Failure after rename may mean the replacement exists but
	// durability is uncertain; callers must report the error and must not
	// truncate/retry.
	bool WriteFileAtomicNoFollow (const std::filesystem::path & root, const std::filesystem::path & relativePath,
		const void * data, size_t len, std::string & error);
	/// Missing files are success. Payload deletion requires the
	/// expected length and a single regular name. Metadata cleanup
	/// can unlink a POSIX symlink itself. Windows checks the leaf
	/// through its handle but still trusts stable parent directories.
	bool RemoveFileNoFollow (const std::filesystem::path & root, const std::filesystem::path & relativePath,
		std::string & error, std::optional<uint64_t> expectedLength = { });
	/// Promote only the matching .part sibling without replacing
	/// another destination. Accept a lone completed file on retry.
	/// POSIX recovery requires both names on one owned inode.
	/// It never creates a link. Windows cannot enter this state.
	bool PromoteFileNoFollow (const std::filesystem::path & root, const std::filesystem::path & relative,
		uint64_t length, bool recoverOnly = false);
	// Creates path exclusively (O_EXCL) and reserves exactly `size` bytes.
	bool CreateFileWithSizeNoFollow (const std::filesystem::path & path, size_t size);
	// Anchored variants: `relativePath` is traversed from `root` one
	// component at a time with O_NOFOLLOW, so an intermediate symlink
	// cannot redirect the operation.
	bool ReadFileBoundedNoFollow (const std::filesystem::path & root, const std::filesystem::path & relativePath,
		size_t maxBytes, std::vector<uint8_t> & content, std::string & error);
	bool WriteFileNoFollow (
		const std::filesystem::path & root, const std::filesystem::path & relativePath, const void * data, size_t len);
	bool CreateFileWithSizeNoFollow (
		const std::filesystem::path & root, const std::filesystem::path & relativePath, size_t size);
	// Creates the missing directories of `relativeDirectory` below `root`
	// without traversing symlinks. The root itself is created when missing
	// but must not be a symlink. `relativeDirectory` must be a safe
	// relative path (or empty).
	bool CreateDirectoriesWithinRootNoFollow (
		const std::filesystem::path & root, const std::filesystem::path & relativeDirectory);

	/// Owns a lazily opened payload descriptor or backend capability for
	/// one metainfo file. Its mutex serializes disk IO, close and
	/// authority changes; destruction closes the held handle. Backend
	/// failure does not fall back to direct filesystem access.
	class TorrentFile
	{
	public:
		TorrentFile (const std::filesystem::path & fullFilePath, size_t fileLength, bool padding = false)
			: m_FullFilePath (fullFilePath)
			, m_MetainfoPath (fullFilePath)
			, m_Padding (padding)
			, m_FileLength (fileLength)
			, m_IsPart (!padding)
			, m_File (-1)
			, m_LastAccessTime (0) { };
		~TorrentFile ()
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			CloseLocked ();
		}
		TorrentFile (const TorrentFile &) = delete;
		TorrentFile & operator= (const TorrentFile &) = delete;

		/// Write the requested range within the declared file length.
		/// @return true only for a complete write; earlier chunks may have
		///         been written when a later chunk fails.
		bool Save (size_t offset, const uint8_t * buf, size_t len);
		/// Read the complete requested range; discard the buffer when false
		/// is returned because an earlier chunk may already have filled part
		/// of it.
		bool Load (size_t offset, uint8_t * buf, size_t len);
		void Complete ();
		void Open (bool create = false);
		void Close ();
		// True when a payload handle (POSIX fd or backend capability) is
		// currently held. Used by the startup scan to detect a missing or
		// unreadable document without opening the file twice.
		bool IsOpen () const;
		// One-shot capability probe for document backends: opens the exact
		// final name, closes it and reports whether it exists with the
		// declared length. It never logs (a new torrent's documents
		// legitimately do not exist yet) and never falls back to a POSIX
		// path.
		bool ProbePayload ();
		/// Probe an explicit candidate path through @a storage without
		/// mutating this file. Padding succeeds without provider IO;
		/// null storage/root or an unsafe relative path fails closed.
		bool ProbePayload (const std::filesystem::path & fullPath,
			const std::shared_ptr<TorrentPayloadStorage> & storage, const std::filesystem::path & storageRoot) const;

		std::filesystem::path GetFullFilePath () const
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			return m_FullFilePath;
		}
		void SetFullPath (const std::filesystem::path & p)
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			m_FullFilePath = p;
		}
		// Trusted anchor used to open every component below it with
		// O_NOFOLLOW. Must contain m_FullFilePath.
		void SetRootDir (const std::filesystem::path & root)
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			m_RootDir = root;
		}
		void SetStorageWorker (const std::shared_ptr<TorrentStorageWorker> & worker, const std::filesystem::path & root)
		{
			SetPayloadStorage (worker ? std::make_shared<WorkerPayloadStorage> (worker) : nullptr, root);
		}
		// Administrative capability injection; never derives authority from
		// peer paths.
		void SetPayloadStorage (std::shared_ptr<TorrentPayloadStorage> storage, const std::filesystem::path & root)
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			CloseLocked ();
			m_PayloadStorage = std::move (storage);
			m_StorageRootDir = root;
		}
		bool HasPayloadStorage () const
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			return static_cast<bool> (m_PayloadStorage);
		}
		bool HasFinalNameStorage () const
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			return m_PayloadStorage && m_PayloadStorage->UsesFinalNames ();
		}
		bool RemovePayload (std::string & error)
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			// BEP 47 padding is synthetic; it owns no payload artifact.
			if (m_Padding) return true;
			if (!m_PayloadStorage || !m_PayloadStorage->UsesFinalNames ())
			{
				error = "document storage unavailable";
				return false;
			}
			CloseLocked ();
			auto relative = m_FullFilePath.lexically_relative (m_StorageRootDir);
			if (!IsSafeRelativePath (relative))
			{
				error = "unsafe document path";
				return false;
			}
			return m_PayloadStorage->Remove (relative, m_FileLength, error);
		}
		size_t GetFileLength () const { return m_FileLength; }
		const std::filesystem::path & GetMetainfoPath () const { return m_MetainfoPath; }
		/// BEP 47 attr=p covers synthetic zero payload only. Padding files
		/// never open, create, read or write a path, document or worker
		/// capability; this flag alone never proves that a piece is valid.
		bool IsPadding () const { return m_Padding; }
		/// True while payload still uses the .part staging name. Padding
		/// files are always final/non-part and Complete() is a no-op.
		bool IsPart () const
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			return m_IsPart;
		}
		uint64_t GetLastAccessTime () const { return m_LastAccessTime.load (std::memory_order_relaxed); }
		void SetIsPart (bool isPart)
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			if (!m_Padding) m_IsPart = isPart;
		}
		// Returns false and clears the path when it is not a safe relative
		// path; callers must not use the file afterwards.
		bool UpdateFullPath (const std::filesystem::path & rootDir);

	private:
		// The disk worker reads/writes through Load()/Save() while the
		// torrent service thread completes files or replaces their authority.
		// The handle and storage capability must never be closed or reopened
		// concurrently.
		void OpenLocked (bool create);
		bool ReleasePayloadLocked (uint64_t handle) noexcept;
		void CloseLocked () noexcept;

		mutable std::mutex m_Mutex;
		std::filesystem::path m_FullFilePath;
		const std::filesystem::path m_MetainfoPath;
		const bool m_Padding;
		std::filesystem::path m_RootDir;
		size_t m_FileLength;
		bool m_IsPart;
		int m_File;
		bool m_FileWritable = false;
		std::shared_ptr<TorrentPayloadStorage> m_PayloadStorage;
		std::filesystem::path m_StorageRootDir;
		uint64_t m_StorageHandle = 0;
		bool m_StorageWritable = false;
		std::atomic<uint64_t> m_LastAccessTime; // monotonic seconds, read by the inactivity sweeper
	};

	struct PieceFileFragment // fragment to save to/load from file
	{
		std::shared_ptr<TorrentFile> file;
		size_t fileOffset;
		size_t fragmentOffset; // from start of piece
		size_t fragmentSize;

		PieceFileFragment (
			std::shared_ptr<TorrentFile> file1, size_t fileOffset1, size_t fragmentOffset1, size_t fragmentSize1)
			: file (file1)
			, fileOffset (fileOffset1)
			, fragmentOffset (fragmentOffset1)
			, fragmentSize (fragmentSize1) { };
		PieceFileFragment (PieceFileFragment &&) = default;
		PieceFileFragment (const PieceFileFragment &) = default;
	};

	enum class BitfieldUse
	{
		Resume,
		Advertise
	};

	/// Process-wide piece credit. A download reserves its entire
	/// geometry before its first request, so later blocks cannot
	/// deadlock against other partial pieces. Verified cache has a
	/// separate, smaller allowance and cannot starve downloads.
	template <size_t Limit> class PieceCredit final
	{
	public:
		PieceCredit () = default;
		PieceCredit (const PieceCredit &) = delete;
		PieceCredit & operator= (const PieceCredit &) = delete;
		~PieceCredit () { Release (); }
		PieceCredit (PieceCredit && other) noexcept
			: m_Size (std::exchange (other.m_Size, 0))
		{
		}
		PieceCredit & operator= (PieceCredit && other) noexcept
		{
			if (this != &other)
			{
				Release ();
				m_Size = std::exchange (other.m_Size, 0);
			}
			return *this;
		}

		/// The caller serializes access to this token. Independent
		/// tokens use one atomic tally across all sessions.
		[[nodiscard]] bool Reserve (size_t size) noexcept
		{
			if (!size || size > Limit) return false;
			if (m_Size) return m_Size == size;
			auto used = Used ();
			while (used <= Limit - size)
				if (s_Used.compare_exchange_weak (used, used + size, std::memory_order_relaxed))
				{
					m_Size = size;
					return true;
				}
			return false;
		}

		/// Release after the backing bytes have retired.
		void Release () noexcept
		{
			if (m_Size) s_Used.fetch_sub (std::exchange (m_Size, 0), std::memory_order_relaxed);
		}
		static size_t Used () noexcept { return s_Used.load (std::memory_order_relaxed); }

	private:
		static inline constinit std::atomic<size_t> s_Used { 0 };
		size_t m_Size = 0;
	};

	using DownloadPieceCredit = PieceCredit<MAX_PIECE_LENGTH>;
	using CachePieceCredit = PieceCredit<MAX_PIECE_LENGTH / 4>;

	/// One anonymous, non-publishable disk slot per tunnel. The
	/// dispatcher must enqueue on the same serialized disk queue
	/// as final verification or report failure. Each block keeps
	/// its queue credit until the callback is destroyed.
	class PieceScratch final : public std::enable_shared_from_this<PieceScratch>
	{
	public:
		using Dispatch = std::function<bool (std::function<void ()>)>;
		static constexpr size_t Threshold = 8 * 1024 * 1024;
		/// Open on the disk queue. A delegated worker is the
		/// sole authority when present. Null means no disk slot.
		static std::shared_ptr<PieceScratch> Open (
			const std::filesystem::path & root, std::shared_ptr<TorrentStorageWorker> worker, Dispatch dispatch);
		PieceScratch (const PieceScratch &) = delete;
		PieceScratch & operator= (const PieceScratch &) = delete;
		~PieceScratch ();
		/// Release a delegated worker handle on the disk queue. The
		/// destructor performs no IPC because worker shutdown owns the
		/// final retirement of a tunnel-scoped handle.
		bool ReleaseWorkerHandle ();

	private:
		friend class Piece;
		struct Claim
		{
			// Only the disk queue reads or writes these counters.
			size_t written = 0;
			bool failed = false;
		};
		PieceScratch () = default;
		std::shared_ptr<Claim> Acquire ();
		bool Queue (const std::shared_ptr<Claim> & claim, size_t offset, std::span<const uint8_t> block);
		bool Transfer (size_t offset, std::span<uint8_t> bytes, bool write);
		std::mutex m_Mutex;
		std::weak_ptr<Claim> m_Active;
		std::shared_ptr<TorrentStorageWorker> m_Worker;
		Dispatch m_Dispatch;
#if defined(__linux__) || defined(__OpenBSD__)
		int m_Fd = -1;
#endif
		uint32_t m_Handle = 0;
	};

	class PeerConnection;
	/// One piece's block map, buffer and SHA-1 verification state. The
	/// mutex serializes access by the service and disk threads; the buffer
	/// is owned here and callers obtain block copies rather than borrowed
	/// pointers.
	class Piece final
	{
		// Each connection owns at most one live wire tuple. Store the
		// number of those leases inline, without a second owner map.
		enum class BlockStatus : uint8_t
		{
			Missing,
			Available,
			Requested,
			RequestedTwice,
			RequestedThrice,
			RequestedFourTimes
		};

	public:
		Piece (size_t size, const uint8_t * hash);
		// A per-piece mutex makes the object non-copyable. The vector of
		// pieces only needs the explicit move constructor; it is reserved up
		// front and never rearranged concurrently.
		Piece (Piece && other) noexcept;
		Piece (const Piece &) = delete;
		Piece & operator= (const Piece &) = delete;
		Piece & operator= (Piece &&) = delete;
		~Piece ();

		/// True when the block map is complete; this alone does not
		/// authenticate the data or establish that a pending storage write
		/// has finished.
		bool IsComplete () const;
		/// Replace the completion claim under the piece lock and
		/// retire earlier request and storage epochs. The new claim
		/// remains unverified until its own digest check succeeds.
		void Complete (bool pendingVerification = false);
		/// Complete and verify a piece whose whole range is BEP 47
		/// padding when the metainfo hash matches SHA-1 of zeros. Never
		/// opens files or grants payload authority on a mismatch.
		bool CompletePadding ();
		/// Hash the buffer against the metainfo digest under the piece lock.
		/// @return true only when the bytes match. A piece whose buffer was
		/// evicted has nothing to hash, so it reports false and clears the
		/// verified flag; reloading the data re-arms verification.
		bool VerifyHash (); // marks the piece verified when the digest matches
		/// True only after a matching digest and while neither a write nor
		/// local re-verification is pending. Use this distinction for
		/// availability.
		bool IsVerified () const;
		/// Snapshot completion and storage state under one lock. A resume
		/// claim may precede hashing, while peer availability requires it.
		bool IncludeInBitfield (BitfieldUse use) const;
		// Local data re-verification. A resume bitfield or a pre-existing
		// final file only claims which bytes should be on disk; this state
		// marks a complete piece whose bytes have not been hashed in this
		// session. It is owned by the tunnel's bounded verification pass and
		// is not the same as a pending write (m_IsSaving).
		void MarkPendingVerification ();
		bool IsVerificationPending () const;
		/// Hash a complete disk layout in bounded chunks without the
		/// piece lock during provider calls. Borrow all arguments
		/// until return. Reject stale epochs, shutdown, short reads
		/// and digest failures. Success remains hidden until the
		/// service thread finishes the same pending verification.
		/// A mismatch requires a completed digest of current data.
		bool VerifyPendingPayload (std::span<const PieceFileFragment> fragments, uint64_t epoch,
			const std::atomic<bool> & stopping, bool * mismatch = nullptr);
		/// Ignore a completion that belongs to a retired piece.
		bool FinishLocalVerification (std::optional<uint64_t> epoch = std::nullopt, bool requireDigest = false);
		void SetIsSaving (bool saving);
		bool IsSaving () const;
		void SetIsSending (bool isSending);
		bool IsSending () const;
		uint64_t GetLastActivityTimestamp () const;
		/// True while at least one block still has a request holder.
		bool IsRequested () const;
		size_t GetNumPeers () const;
		void SetNumPeers (size_t numPeers);

		/// Apply one peer block under the piece lock. Only an exact aligned
		/// 16 KiB range (or the final partial range) for a block that is
		/// still Requested is accepted; a duplicate, late or unsolicited
		/// block is ignored.
		/// @return true only when this call newly applied the block. Only an
		/// applied block may trigger completion, hashing, persistence, HAVE
		/// publication or download accounting.
		bool BlockReceived (const uint8_t * block, size_t len, size_t offset);
		/// Peer-wire application checks the selected epoch under
		/// the same mutex as the copy. A successful shared block
		/// requires cancellation of sibling wire tuples.
		bool BlockReceived (
			const uint8_t * block, size_t len, size_t offset, std::optional<uint64_t> expectedEpoch, bool & shared);
		/// Consume a verified buffer or hash a disk claim on the
		/// serialized disk queue. A digest mismatch before payload
		/// mutation sets the optional borrowed hashMismatch flag.
		/// Borrow fragments for the call. A matching successful write
		/// clears saving. On failure the owner must invalidate only
		/// this epoch. Earlier file fragments may have reached disk.
		bool WriteVerifiedPayload (
			std::span<const PieceFileFragment> fragments, uint64_t epoch, bool * hashMismatch = nullptr);
		/// Install only on idle, large pieces before download. A null
		/// argument revokes the capability once no claim depends on it.
		void SetScratch (const std::shared_ptr<PieceScratch> & scratch);
		/// True when this piece currently holds a scratch capability.
		bool HasScratch () const;
		/// Staged pieces require hashing on the disk queue.
		bool NeedsDiskHash () const;
		bool HasData () const;
		/// Copy verified cache bytes under the piece lock. Uploads
		/// supply their admission epoch. A stale epoch or unavailable
		/// range returns false and leaves the caller's output intact.
		bool CopyBlock (
			size_t offset, size_t len, std::vector<uint8_t> & out, std::optional<uint64_t> epoch = std::nullopt) const;
		/// Read and hash one complete piece into private scratch, returning
		/// only the requested block. The caller reserves GetSize() bytes
		/// before dispatching IO. Exact fragment coverage and the captured
		/// epoch are required. Only complete hash-verified scratch replaces
		/// the cache under its mutex; failure preserves the existing cache.
		bool ReadVerifiedBlock (std::span<const PieceFileFragment> fragments, size_t offset, size_t len, uint64_t epoch,
			const std::atomic<bool> & cancelled, std::vector<uint8_t> & out);
		size_t GetSize () const { return m_Size; }
		bool HasBlock (size_t offset) const;
		/// Capture a complete piece generation for a bounded upload. Cold
		/// pieces still need a full hash check before sending any bytes.
		std::optional<uint64_t> GetUploadEpoch (size_t offset, size_t length) const;
		struct BlockRequestLease
		{
			size_t offset;
			size_t length;
			uint64_t epoch;
		};
		/// Reserve a missing block and capture its epoch under one lock.
		/// Deferred release must use this epoch, never a later snapshot.
		std::optional<BlockRequestLease> AcquireBlockRequest ();
		/// Reserve only if the ranked piece still owns this epoch.
		/// A reset or recheck invalidates the earlier ranking.
		std::optional<BlockRequestLease> AcquireBlockRequest (uint64_t epoch);
		/// True if ordinary work remains in this piece.
		bool HasMissingBlock () const;
		struct RequestRank
		{
			size_t peers;
			uint64_t epoch;
			bool partial;
		};
		/// Snapshot a candidate with a missing block under the piece
		/// lock. Exclude live requests on the first pass. Only applied
		/// blocks count as progress, including those staged on disk.
		/// Selection still requires a successful AcquireBlockRequest.
		std::optional<RequestRank> GetRequestRank (bool skipRequested) const;
		/// Add a holder to a live block in the same epoch. The
		/// service thread must exclude repeated peer tuples first.
		bool ShareBlockRequest (size_t offset, size_t length, uint64_t epoch);
		/// Compatibility view for immediate block-state consumers.
		std::pair<size_t, size_t> GetNextBlockToRequest ();
		/// Discard partial bytes and revoke outstanding requests.
		/// Complete pieces and their pending disk jobs survive.
		void ClearAllRequests ();
		// Release exactly one wire ledger entry. A shared block
		// becomes missing only when its final live holder leaves.
		void ReleaseBlock (size_t offset, uint64_t epoch);
		uint64_t GetBlockEpoch () const;
		// Rebuilds the block map as Missing, drops the data buffer and clears
		// the verified flag, so a complete-but-corrupt piece becomes
		// downloadable again.
		/// Match and retire under the same lock. Stale work returns false.
		bool MarkCorrupt (std::optional<uint64_t> epoch = std::nullopt);
		void InvalidateAllBlocks () { MarkCorrupt (); }
		// Drops the data buffer while preserving the complete/verified state.
		// Used to evict idle pieces without forgetting that they are
		// complete.
		void ReleaseData ();
		void Reset ();

	private:
		bool CoversPayload (std::span<const PieceFileFragment> fragments) const;
		bool IsAvailableLocked (int block) const;
		size_t GetNumBlocks (size_t len) const;
		std::optional<BlockRequestLease> AcquireBlockRequestLocked ();
		void NewDataBufferLocked ();
		void DeleteDataBufferLocked ();
		void MarkCorruptLocked ();
		void ReleaseDataLocked ();

	private:
		mutable std::mutex m_Mutex;
		size_t m_Size;
		uint64_t m_BlockEpoch = 0;
		std::shared_ptr<PieceScratch> m_Scratch;
		std::shared_ptr<PieceScratch::Claim> m_Claim;
		DownloadPieceCredit m_DownloadCredit;
		CachePieceCredit m_CacheCredit;
		std::unique_ptr<uint8_t[]> m_Data;
		uint8_t m_Hash[SHA_DIGEST_LENGTH];
		std::unique_ptr<std::vector<BlockStatus>> m_Blocks;
		// Count distinct requested blocks. Endgame holders share a
		// single entry until receipt or release by the last holder.
		// Download credit limits each piece before the first request.
		static_assert (std::in_range<uint16_t> ((MAX_PIECE_LENGTH + REQUEST_BLOCK_SIZE - 1) / REQUEST_BLOCK_SIZE));
		uint16_t m_RequestedBlocks = 0;
		bool m_IsSending, m_IsVerified;
		bool m_IsSaving = false;
		bool m_IsVerificationPending = false;
		uint64_t m_LastActivityTimestamp; // monotonic seconds
		size_t m_NumPeers; // where this piece is available
	};

	/// Status vocabulary presented to the TUI, RPC and Android clients.
	/// Torrent::GetStatus() derives the value from the stopped flag,
	/// completion and an active local verification pass; nothing here is
	/// persisted. The engine currently produces only Stopped,
	/// VerifyingLocalData, Downloading or Seeding, so the queued entries
	/// remain console/wire vocabulary: adding a queued transition requires
	/// teaching every status renderer about it.
	enum TorrentStatus
	{
		eTorrentStatusStopped = 0,
		eTorrentStatusQueuedToVerifyLocalData = 1,
		eTorrentStatusVerifyingLocalData = 2,
		eTorrentStatusQueuedToDownload = 3,
		eTorrentStatusDownloading = 4,
		eTorrentStatusQueuedToSeed = 5,
		eTorrentStatusSeeding = 6
	};

	/// Convert an engine status to its exact English wire token.
	///
	/// This table is the single authority for the status strings that the
	/// native TUI, the Android client and the torrent RPC expose. The
	/// token is a protocol value: never translate it, never match it by
	/// substring in a presentation layer, and never reuse a token for a
	/// different state. An out-of-range value reports "unknown".
	constexpr std::string_view TorrentStatusToken (TorrentStatus status)
	{
		switch (status)
		{
		case eTorrentStatusStopped: return "stopped";
		case eTorrentStatusQueuedToVerifyLocalData: return "queued-verify";
		case eTorrentStatusVerifyingLocalData: return "verifying";
		case eTorrentStatusQueuedToDownload: return "queued";
		case eTorrentStatusDownloading: return "downloading";
		case eTorrentStatusQueuedToSeed: return "queued-seed";
		case eTorrentStatusSeeding: return "seeding";
		default: return "unknown";
		}
	}

	enum TorrentError
	{
		eTorrentErrorNoError = 0,
		eTorrentErrorMalformedMetaInfo = 1,
		eTorrentErrorNonSupportedVersion = 2,
		eTorrentErrorFilesystem = 3,
		eTorrentErrorRandomSource = 4,
		eTorrentErrorLocation = 5,
		eNumTorrentErrors
	};

	constexpr std::array<std::string_view, eNumTorrentErrors> TorrentErrorStr { "", "Malformed metaInfo",
		"Non-supported version", "Filesystem error", "Random source failure", "Torrent storage location unavailable" };

	using RequestedBlock = std::tuple<uint32_t, uint32_t, uint32_t>; // (index, offset, len)

	/// A download reservation and the piece epoch captured at admission.
	struct RequestedBlockLease
	{
		uint32_t index;
		uint32_t offset;
		uint32_t length;
		uint64_t epoch;
	};

	/// Service-owned reservations for queued/in-flight upload disk reads.
	/// Cancellation revokes publication but retains quota until the disk
	/// completion retires the exact lease. Otherwise CANCEL/re-request
	/// bursts could enqueue unlimited canceled jobs. A leaf mutex permits
	/// disk-post failure to retire quota without touching peer wire state.
	class UploadLoadLedger final
	{
		struct BudgetState;
		static std::shared_ptr<BudgetState> GetBudget ();

	public:
		static constexpr size_t MaxGlobalLoads = MAX_TOTAL_PEERS * MAX_NUM_PIECES;
		// At least one maximum legal piece can always fit when idle.
		static constexpr size_t MaxGlobalBytes = MAX_PIECE_LENGTH;
		UploadLoadLedger () = default;
		~UploadLoadLedger () { CancelAll (); }
		UploadLoadLedger (const UploadLoadLedger &) = delete;
		UploadLoadLedger & operator= (const UploadLoadLedger &) = delete;
		struct Lease final
		{
			Lease (RequestedBlock block, uint64_t epoch, size_t bytes)
				: block (block)
				, epoch (epoch)
				, bytes (bytes)
			{
			}
			~Lease ();
			const RequestedBlock block;
			const uint64_t epoch;
			const size_t bytes;
			std::atomic<bool> cancelled { false };

		private:
			friend class UploadLoadLedger;
			std::shared_ptr<BudgetState> m_Budget;
		};
		using Ticket = std::shared_ptr<Lease>;

		/// Admit one unique request, or return empty at the existing cap.
		Ticket Acquire (const RequestedBlock & block, uint64_t epoch, size_t pieceBytes);
		/// Exact identity retirement; foreign/stale tickets have no effect.
		bool Release (const Ticket & ticket);
		/// Revoke one exact request once. Repeated CANCEL is a no-op.
		bool Cancel (const RequestedBlock & block);
		/// Revoke every outstanding job without releasing its quota.
		void CancelAll ();
		/// Return only newly revoked requests for BEP 6 choke rejections.
		/// Reservations remain charged until their callbacks retire.
		std::vector<RequestedBlock> CancelForChoke ();
		/// Permanently close admission and revoke outstanding work under
		/// the same mutex as Acquire. A peer ledger is never restarted.
		void Close ();
		bool Contains (const RequestedBlock & block) const;
		bool IsCancelled (const RequestedBlock & block) const;
		size_t Size () const
		{
			std::lock_guard lock (m_Mutex);
			return m_Leases.size ();
		}

	private:
		mutable std::mutex m_Mutex;
		std::list<Ticket> m_Leases;
		bool m_Closed = false;
	};

	/// Pure native upload fairness policy, owned by one service thread.
	/// Nominate up to eight interested peers, rotated every 30 s.
	/// Eligibility changes fill vacancies immediately without rerolling
	/// incumbents. Keys are authenticated peer identities, never pointers.
	/// The session may grant fewer slots across competing torrents.
	class UploadSlotPolicy final
	{
	public:
		using Peer = i2p::data::IdentHash;
		static constexpr size_t MaxSlots = 8;
		static constexpr uint64_t RotationSeconds = 30;
		/// Replace the eligible snapshot (at most MAX_PEERS_PER_TORRENT).
		/// Oversized snapshots fail closed; duplicates consume one slot.
		/// The returned view lasts until the next Update or Reset call.
		std::span<const Peer> Update (std::span<const Peer> eligible, uint64_t now);
		bool Selected (const Peer & peer) const;
		/// Stop/restart discards rotation and all peer lifetime authority.
		void Reset ();

	private:
		std::vector<Peer> m_Selected;
		std::optional<Peer> m_Cursor;
		std::optional<uint64_t> m_LastRotation;
	};

	// Pure tracker announce scheduling arithmetic, shared by the HTTP and
	// the datagram tracker responses. Wire values are seconds (BEP 3);
	// results are milliseconds to match Torrent::TrackerStats.
	struct TrackerSchedule
	{
		// Tracker-advertised "interval" in seconds, floored at
		// MIN_TRACKER_ANNOUNCE_INTERVAL and capped at
		// MAX_TRACKER_REQUESTS_INTERVAL.
		static int AdvertisedInterval (int64_t intervalSeconds);
		// Tracker-advertised "min interval" in seconds. A value below the
		// announce floor is stored as sent: it can only raise, never lower,
		// the effective interval.
		static int AdvertisedMinInterval (int64_t minIntervalSeconds);
		// Effective interval: the advertised value raised to a larger
		// advertised minimum and to MIN_TRACKER_ANNOUNCE_INTERVAL.
		static int EffectiveInterval (int interval, int minInterval);
		// Response without "interval": re-base at the announce floor.
		static int DefaultInterval (int minInterval);
		// Interval after a consecutive failure. The first failure starts at
		// MIN_TRACKER_REQUESTS_INTERVAL so a retry stays short, each later
		// one doubles, and the ladder stops at MAX_TRACKER_FAILURE_BACKOFF
		// (30 min). A larger advertised minimum still governs. A
		// previousFailureInterval of 0 means no failure is pending.
		static int FailureInterval (int previousFailureInterval, int minInterval);
	};

	// Tracker "left"/"completed" announce parameters. Deliberately
	// separate from UI/RPC progress and from Torrent::IsComplete(): BEP 3
	// describes the whole torrent to the swarm, while a skip-selected
	// torrent is reported as complete locally and keeps seeding. See
	// Torrent::GetAnnounceProgress().
	struct AnnounceProgress
	{
		int64_t left; // bytes still missing in the whole torrent ("left")
		bool completed; // every piece verified, so event=completed is truthful
	};

	enum PeerConnectionOrigin
	{
		ePeerConnectionOriginTracker = 0,
		ePeerConnectionOriginIncoming,
		ePeerConnectionOriginPEX,
		ePeerConnectionOriginDHT
	};

	// Per-torrent peer-candidate table. PEX and DHT offer destinations
	// that are then dialed once and forgotten; without a table the same
	// candidate is re-dialed at every message, and 40 connections times
	// 100 candidates per minute can starve the dial budget. The table is
	// bounded, dedupes, expires per origin, remembers failed attempts and
	// is only ever touched on the torrent service thread (like the
	// connection and piece state).
	constexpr size_t MAX_PEER_CANDIDATES = 256;
	// Per-origin fixed (non-sliding) admission window.
	constexpr size_t MAX_PEER_CANDIDATES_PER_WINDOW = 100;
	constexpr uint64_t PEER_CANDIDATE_WINDOW = 60; // in seconds
	// A PEX candidate is short-lived gossip; a DHT peer is worth keeping
	// longer.
	constexpr uint64_t PEER_CANDIDATE_PEX_TTL = 1800; // in seconds
	constexpr uint64_t PEER_CANDIDATE_DHT_TTL = 10800; // in seconds
	constexpr uint64_t PEER_CANDIDATE_RETRY_DELAY = 30; // in seconds
	constexpr uint64_t PEER_CANDIDATE_MAX_RETRY_DELAY = 900; // in seconds
	constexpr uint32_t PEER_CANDIDATE_MAX_FAILURES = 4;

	struct PeerCandidate
	{
		i2p::data::IdentHash ident { };
		PeerConnectionOrigin origin = ePeerConnectionOriginTracker;
		uint64_t added = 0; // monotonic seconds
		uint64_t lastAttempt = 0; // monotonic seconds, 0 = never dialed
		uint32_t failures = 0;
	};

	struct PeerCandidateWindow
	{
		uint64_t start = 0; // monotonic seconds
		size_t admitted = 0;
	};

	// Pure candidate lifetime/backoff rules, socket-free and
	// clock-parameterised so the regression test can pin them without a
	// Torrent or a timer.
	struct PeerCandidatePolicy
	{
		static constexpr uint64_t Ttl (PeerConnectionOrigin origin)
		{
			return origin == ePeerConnectionOriginDHT ? PEER_CANDIDATE_DHT_TTL : PEER_CANDIDATE_PEX_TTL;
		}

		// Retry delay after `failures` failed dials: 30 s doubling to 900 s.
		// The loop returns as soon as the cap is reached, so an arbitrary
		// failure count cannot spin.
		static constexpr uint64_t RetryDelay (uint32_t failures)
		{
			uint64_t delay = PEER_CANDIDATE_RETRY_DELAY;
			for (uint32_t failure = 1; failure < failures; ++failure)
			{
				if (delay >= PEER_CANDIDATE_MAX_RETRY_DELAY) return PEER_CANDIDATE_MAX_RETRY_DELAY;
				delay *= 2;
			}
			return delay < PEER_CANDIDATE_MAX_RETRY_DELAY ? delay : PEER_CANDIDATE_MAX_RETRY_DELAY;
		}

		// True when a remembered candidate may be dialed at `now`. Not
		// dialable: without a clock, outside its per-origin TTL, while the
		// backoff after a previous attempt is still running, after the
		// failure budget is spent, or when the monotonic clock went backwards
		// (a regression must never wrap `now - added` into a fresh lifetime).
		static constexpr bool IsUsable (
			uint64_t added, uint64_t lastAttempt, uint32_t failures, uint64_t now, PeerConnectionOrigin origin)
		{
			if (!now || !added || now < added) return false;
			if (now - added >= Ttl (origin)) return false;
			if (failures >= PEER_CANDIDATE_MAX_FAILURES) return false;
			if (!lastAttempt) return true;
			if (now < lastAttempt) return false;
			return now - lastAttempt >= RetryDelay (failures);
		}
	};

	class PeerConnection;

	/// Merge one peer's advertised bitfield into a wire-form availability
	/// bitmap.
	///
	/// `available` is a placeholder bitmap of `(numPieces + 7) / 8` bytes and
	/// is only ever ORed, never resized; bits at or above `numPieces` and
	/// spare bits of the last byte stay clear, so the result is directly
	/// encodable as the BEP 3 bitfield. Bits are copied individually because
	/// boost::dynamic_bitset only combines equal-sized sets, and a peer may
	/// advertise a different piece count than this torrent.
	/// @param available Destination bitmap; must already have the local
	///        wire length.
	/// @param numPieces Local piece count.
	/// @param remote Peer bitfield of any size.
	inline void MergeAvailableBitfield (
		std::vector<uint8_t> & available, size_t numPieces, const boost::dynamic_bitset<> & remote)
	{
		if (!numPieces || available.size () != (numPieces + 7) / 8) return;
		size_t index = remote.find_first ();
		while (index != boost::dynamic_bitset<>::npos && index < numPieces)
		{
			available[index >> 3] |= static_cast<uint8_t> (0x80u >> (index & 7));
			index = remote.find_next (index);
		}
	}

	/// One torrent's metadata, piece map, peer candidates and tracker
	/// state.
	///
	/// Thread affinity: mutators and the connection/piece/tracker
	/// bookkeeping run on the owning TorrentsTunnel service thread. The
	/// exceptions are explicit: the atomics (completion, error, removal,
	/// verification flags) exist because the disk service publishes staged
	/// filesystem errors and timers poll progress, while Piece and
	/// TorrentFile serialize their own heap and disk access per object.
	/// Any new cross-thread reader needs an atomic or a documented lock.
	///
	/// Load-bearing invariants: - The retained v1 `info` bytes and their
	/// SHA-1 infohash are the identity; a .torrent rewrite must copy those
	/// bytes verbatim. - Completion is selection-based, while verification
	/// and storage flushing are per piece. Only a complete, hash-verified
	/// and not-still-saving piece may be advertised, served or counted
	/// (IsPieceProgressComplete). - A private swarm suppresses DHT, PEX
	/// and comment exchange once metadata arrives; peers learned from
	/// public gossip before that are purged. - MarkRemoved() is a terminal
	/// tombstone: queued work may finish, but no new job may start and the
	/// infohash stays reserved until cleanup ends.
	class Torrent final
	{
		friend class TorrentsTunnel;
		friend class PeerConnection;
		friend struct PeerRequestLedgerTestAccess;
		friend struct TorrentShapingTestAccess;
		std::optional<RequestedBlockLease> SelectEndGameBlock (const PeerConnection & peer);
		void CancelSiblingRequests (const PeerConnection * winner, const RequestedBlockLease & lease);
		void CancelSiblingRequests (const PeerConnection & winner, const RequestedBlockLease & lease)
		{
			CancelSiblingRequests (&winner, lease);
		}
		uint64_t m_FileRevision = NextPageRevision ();
		uint64_t m_PolicyRevision = NextPageRevision ();
		bool m_InOrder = false;
		bool m_WebEnabled = false;
		std::atomic<bool> m_WebActive { false };
		struct WebSeed
		{
			std::string url;
			// A staged hash may fail after switching sources.
			std::shared_ptr<std::atomic<uint64_t>> retry = std::make_shared<std::atomic<uint64_t>> (0);
		};
		std::vector<WebSeed> m_WebSources;
		size_t m_WebSelection = 0;
		uint64_t m_WebLastTurn = 0;
		TorrentHistory m_History;
		bool m_HistoryDownloaded = false;
		std::atomic<bool> m_HistoryInvalidated { false };
		// Service only. Observe actual loss even across a rapid repair.
		void RefreshHistory ();
		// Service-thread retirement precedes registry slot reuse.
		void ForgetTracker (size_t trackerID) noexcept;
		uint64_t m_TrackerRevision = NextPageRevision ();
		bool m_TrackerEditFailed = false;
		uint64_t m_LastTrackerEdit = 0;
		uint64_t m_PeerRevision = NextPageRevision ();
		std::vector<uint64_t> m_PeerOrder;
		size_t m_PageFileCount = 0;
		// Service-thread allocation gate and a single coalesced
		// recheck. Disk jobs only consume snapshots.
		bool m_CapacityManaged = false, m_CapacityPending = false, m_CapacityAgain = false;
		bool m_AnnounceAfterCapacity = false;
		// A paused storage change blocks resume, promotion and deletion
		// until the disk worker resolves the backend and verifies its data.
		std::atomic<uint64_t> m_PayloadChange { 0 };
		std::atomic<bool> m_PayloadRefreshPending { false }, m_PayloadAdmitted { false };
		bool m_PayloadChecking = false; // service only
		// Held items are stopped for networking while retaining
		// their saved running intent until an explicit pause.
		bool m_RecoveryHeld = false;
		std::atomic<bool> m_SpaceDeficit { false };
		std::atomic<size_t> m_PeerLimit { 6 };
		using TrackerStats = std::tuple<std::unordered_set<i2p::data::IdentHash>, int, uint64_t, int, int, uint64_t,
			std::string, int, int>;
		// (peers, interval, next tracker request time in monotonic
		// milliseconds, seeders, leechers, last update time in seconds since
		// epoch, error, minimum interval announced by the tracker in
		// milliseconds, consecutive-failure retry interval in milliseconds, 0
		// on success)
	public:
		using InfoHash = std::array<uint8_t, SHA_DIGEST_LENGTH>;
		// Per-torrent random peer id. Never derived from the tunnel identity.
		using PeerID = std::array<uint8_t, 20>;
		using TrackerTiers = std::vector<std::vector<std::string>>;
		/// Service-thread metadata authority; IDs never repeat in this torrent.
		MetadataDownload::Owner AllocateMetadataOwner ();
		MetadataDownload & GetMetadataDownload () { return m_MetadataDownload; }
		/// Optional creation metadata for CreateV1. The creation date is
		/// Unix seconds; an absent value records the current time. Comment
		/// and created-by are omitted from metainfo when empty. Web seeds
		/// are distinct I2P HTTP resource URLs encoded once as a BEP 19
		/// `url-list` list, omitted when empty and rejected for private
		/// torrents. See IsValidTorrentCreationWebSeeds.
		struct CreationMetadata
		{
			std::optional<int64_t> creationDate;
			std::string comment;
			std::string createdBy;
			std::vector<std::string> webSeeds;
		};
		// Pure metadata builder for the storage/hash worker. Piece hashes
		// cover concatenated files in the supplied order, including file
		// boundaries. Empty relative paths denote a single file; otherwise
		// all paths are relative to name. No filesystem or network operation
		// is performed. Every created torrent records an automatic
		// `creation date`; metadata is validated before hashing or building.
		/// @param name Torrent name and metainfo root directory.
		/// @param files Ordered relative file paths and sizes.
		/// @param pieceLength Torrent piece size in bytes.
		/// @param pieceHashes Ordered piece hashes covering the file list.
		/// @param trackers Optional ordered tracker tiers.
		/// @param privateTorrent Whether to mark the torrent private.
		/// @param metadata Optional creation metadata.
		/// @param maxFilesPerTorrent Explicit file limit, or zero to use the
		///        active TorrentFileLimitScope/default (2000). Values above
		///        MAX_NUM_TORRENT_FILES are rejected.
		static std::shared_ptr<Torrent> CreateV1 (std::string_view name,
			const std::vector<std::pair<std::filesystem::path, size_t>> & files, size_t pieceLength,
			const std::vector<InfoHash> & pieceHashes, const TrackerTiers & trackers = { }, bool privateTorrent = false,
			const CreationMetadata & metadata = { }, size_t maxFilesPerTorrent = 0);

		struct Preview
		{
			size_t length;
			bool isPrivate;
		};
		/// Validate borrowed metainfo without allocating peer
		/// identity, pieces, or hash state. No handles escape.
		static std::optional<Preview> PreviewMetainfo (
			std::string_view buf, size_t maxFilesPerTorrent = DEFAULT_MAX_NUM_TORRENT_FILES);

		Torrent (std::string_view buf, size_t maxFilesPerTorrent = DEFAULT_MAX_NUM_TORRENT_FILES);
		Torrent (const InfoHash & infoHash, size_t maxFilesPerTorrent = DEFAULT_MAX_NUM_TORRENT_FILES);
		size_t MaxFilesPerTorrent () const { return m_MaxFilesPerTorrent; }
		/// Resolve a magnet on its service thread. Verify the complete
		/// BEP 9 dictionary against the original hash before parsing
		/// names, files or privacy. A resolved owner cannot be rebound.
		/// @return Bytes consumed, or zero for a rejected dictionary.
		///         Check GetError() for a policy failure after decoding.
		size_t ParseInfo (std::string_view buf);
		/// Rebuild the .torrent bencode from the retained info bytes plus the
		/// current trackers, comment, created-by, creation date and bounded
		/// unknown top-level keys.
		/// @return The file content, or an empty string when no complete info
		/// dictionary is held (a metadata-less magnet has nothing to write).
		std::string CreateTorrentFileContent () const;
		/// Serialize candidate outer fields without mutating the
		/// published tiers. Borrow all inputs for this call only.
		std::string CreateTorrentFileContent (
			const TrackerTiers & candidate, std::string_view primary, bool explicitTrackers) const;
		/// Parse one bounded HTTP tracker response: interval/min interval,
		/// peer list, seeder/leecher counts and the opaque tracker id.
		/// @warning A malformed or oversized response is never applied as a
		///          partial update. Every field is staged and committed only
		///          after the whole document validated, so a truncated
		///          answer leaves the interval, the minimum, the tracker id,
		///          the swarm counts and the peer list at their last good
		///          values and only records the failure. A response that
		///          validates but carries a `failure reason` records the
		///          failure and keeps the bounded retry ladder for the next
		///          attempt instead of scheduling from the advertised
		///          interval.
		void ParseTrackerResponse (size_t trackerID, std::string_view buf);
		/// Apply a BEP 15 announce result: advertised interval, bounded peer
		/// hashes and swarm counts. Datagram announces stay outside the HTTP
		/// single-flight registry, so the caller owns transaction
		/// correlation.
		/// A nonempty range must be readable and contain whole 32-byte
		/// hashes. Null/nonempty or partial-hash ranges record a failure
		/// without replacing prior peers, interval or swarm counts.
		/// Counts retain the full unsigned wire range until clamping into
		/// the signed statistics fields; negative caller values clamp to 0.
		void HandleDatagramTrackerResponse (size_t trackerID, uint32_t interval, const uint8_t * hashes,
			size_t hashesLen, int64_t numSeeders, int64_t numLeechers);

		bool IsComplete () const { return m_IsComplete.load (std::memory_order_acquire); }
		void SetComplete ();
		bool IsStopped () const { return m_IsStopped; }
		/// Service-thread pause/resume. Stopping clears candidates, metadata
		/// assembly and upload rotation, and revokes every upload slot.
		void SetStopped (bool stopped);
		bool IsActive () const { return !m_Connections.empty (); }
		TorrentStatus GetStatus () const;
		bool IsSingleFile () const { return m_IsSingleFile; };
		bool IsWebSeedActive () const { return m_WebActive.load (); }
		/// Service-thread view of the selected candidate, valid
		/// during this torrent's lifetime. Selection alone does
		/// not authorize a request. Never publish its path.
		std::string_view GetWebSeed () const
		{
			if (m_IsPrivate || m_WebSelection >= m_WebSources.size ()) return { };
			return m_WebSources[m_WebSelection].url;
		}

		std::string_view GetAnnounce () const { return m_Announce; }
		void SetAnnounce (std::string_view announce) { m_Announce = announce; }
		const TrackerTiers & GetTrackerTiers () const { return m_TrackerTiers; }
		bool HasExplicitTrackers () const { return m_HasExplicitTrackers; }
		void SetHasExplicitTrackers (bool explicitTrackers) { m_HasExplicitTrackers = explicitTrackers; }
		bool SetTrackerTiers (const TrackerTiers & tiers);
		bool IsPrivate () const { return m_IsPrivate; }
		// Service-thread only; storage workers receive encoded snapshots.
		// Keep the store aware of the privacy transition so direct store
		// callers cannot enable or mutate comments on a private swarm.
		TorrentCommentStore & GetCommentStore ()
		{
			m_Comments.SetPrivate (IsPrivate ());
			return m_Comments;
		}
		const TorrentCommentStore & GetCommentStore () const { return m_Comments; }
		void SetCommentsEnabled (bool enabled);
		// Re-announce support and request the current view from established
		// peers. The revision-aware request throttle still applies; no
		// unsolicited comment push is invented.
		void PublishComments ();
		// Service-thread only. Per-torrent admission for new comment entries:
		// a fixed 60 s window (MAX_COMMENT_ENTRIES_PER_TORRENT_WINDOW,
		// monotonic seconds) that is independent of peers, so reconnecting
		// cannot refill the store faster than one torrent-wide budget.
		// Charges `count` and returns false when the window cannot take all
		// of it (nothing is charged then). count == 0 always succeeds without
		// consuming the window. Callers must already have checked
		// enabled/private/valid.
		bool AdmitCommentEntries (size_t count, uint64_t nowSeconds);
		int GetAnnounceTrackerID () const { return m_AnnounceTrackerID; }
		void SetAnnounceTrackerID (int trackerID) { m_AnnounceTrackerID = trackerID; }
		// Per-torrent random 20-byte peer id used in handshakes and
		// announces.
		/// The bytes are publishable only when HasPeerID() is true.
		const PeerID & GetPeerID () const { return m_PeerID; }
		/// True only after provider-backed generation succeeded. A failed
		/// torrent remains stopped and must not publish tracker/DHT announces
		/// or peer handshakes. Recreate it after provider recovery.
		bool HasPeerID () const { return m_HasPeerID; }
		// Opaque tracker id (BEP 3 "tracker id") echoed on later announces.
		std::string GetTrackerID (size_t trackerID) const;
		void SetTrackerID (size_t trackerID, std::string_view id);
		int GetMinInterval (size_t trackerID) const
		{
			return (trackerID < m_TrackerStats.size ()) ? std::get<7> (m_TrackerStats[trackerID])
														: MIN_TRACKER_REQUESTS_INTERVAL;
		}
		// Clamped to the supported range. A tracker minimum below
		// MIN_TRACKER_ANNOUNCE_INTERVAL is stored as sent and can never lower
		// the effective announce interval.
		void SetMinInterval (size_t trackerID, int interval);
		std::string_view GetName () const { return m_Name; }
		std::string_view GetMetaComment () const { return m_MetaComment; }
		std::string_view GetCreatedBy () const { return m_CreatedBy; }
		/// Imported or created `creation date` in Unix seconds, if present.
		const std::optional<int64_t> & GetCreationDate () const { return m_CreationDate; }
		bool SetMetaComment (std::string_view comment);
		bool SetCreatedBy (std::string_view createdBy);
		void SetName (std::string_view name) { m_Name = AdjustName (name); }
		bool IsValid () const
		{
			return HasPeerID () && !m_Name.empty () && m_PieceLength && (m_Length || !m_Files.empty ());
		}
		TorrentError GetError () const
		{
			if (!HasPeerID ()) return eTorrentErrorRandomSource;
			const auto error = m_Error.load (std::memory_order_acquire);
			return error == eTorrentErrorNoError && m_SpaceDeficit ? eTorrentErrorFilesystem : error;
		}
		std::string_view GetErrorStr () const { return TorrentErrorStr[GetError ()]; }
		void SetError (TorrentError error)
		{
			m_Error.store (HasPeerID () ? error : eTorrentErrorRandomSource, std::memory_order_release);
		}
		const std::filesystem::path & GetFullPath () const { return m_FullPath; }
		void SetFullPath (const std::filesystem::path & fullPath) { m_FullPath = fullPath; }
		/// Borrow the immutable file order after metadata admission.
		/// Includes BEP 47 padding entries; user-facing file arrays omit
		/// them while core priority vectors keep metainfo indexing.
		/// File handles retain their own synchronization and ownership.
		const std::vector<std::shared_ptr<TorrentFile>> & GetFiles () const { return m_Files; }
		size_t GetLength () const { return m_Length; }
		size_t GetPieceLength () const { return m_PieceLength; }
		// Service-thread policy only; metadata, payload and resume bitfields
		// retain all files including padding entries. Shared boundary pieces
		// use the maximum priority.
		int GetFilePriority (size_t index) const;
		/// Set one file priority: 0 = skipped, 1 = normal, 2 = high. The
		/// change rebuilds piece priorities, clears completion if a newly
		/// selected file is incomplete, and refreshes every connection's
		/// interest.
		/// @return false for an out-of-range index or a value above 2.
		bool SetFilePriority (size_t index, uint8_t priority);
		std::vector<uint8_t> GetFilePriorities () const { return m_FilePriorities; }
		/// Replace the whole priority vector at once (used when restoring
		/// local state). Rejected while the torrent has a metadata error, is
		/// invalid or receives a vector whose size or values do not match the
		/// file set.
		bool SetFilePriorities (const std::vector<uint8_t> & priorities);
		/// Service thread only. Borrow up to 128 distinct index
		/// and priority pairs or one parent folder anchor. Reject
		/// invalid selections before publishing any change.
		bool SetSelectedPriorities (std::span<const std::pair<uint32_t, uint32_t>> selection, bool folder);
		uint8_t GetPiecePriority (size_t index) const;
		size_t GetSelectedWantedBytes () const;
		/// Service-thread snapshot of bytes touched per file,
		/// including boundary pieces shared with skipped files.
		std::vector<size_t> SelectedStorageBytes () const;
		/// Unknown quota cannot establish a deficit.
		static bool InsufficientSpace (uint64_t needed, std::optional<uint64_t> available)
		{
			return available && needed > *available;
		}
		size_t GetSelectedVerifiedBytes () const;
		// Empty selection is complete; this does not mark the torrent or any
		// skipped piece complete, verified, or available for upload.
		bool IsSelectedComplete () const;
		// Effective announce interval in milliseconds: the tracker-advertised
		// value, raised to a larger advertised minimum and floored at
		// MIN_TRACKER_ANNOUNCE_INTERVAL. Never used for failure retries.
		int GetInterval (size_t trackerID) const
		{
			return (trackerID < m_TrackerStats.size ()) ? std::get<1> (m_TrackerStats[trackerID])
														: MIN_TRACKER_REQUESTS_INTERVAL;
		}
		void SetInterval (size_t trackerID, int interval);
		const std::vector<uint8_t> & GetInfo () const { return m_Info; }
		const InfoHash & GetInfoHash () const { return m_InfoHash; }
		// Selected-file left bytes. Skips priority-0 files, whose pieces are
		// never requested. GetFullLeft() retains the whole-torrent truth used
		// by tracker accounting and diagnostics, reporting the whole payload
		// as remaining while local verification is pending and withholding
		// pieces whose write is still in flight so announce left cannot reach
		// 0 while completion is still false.
		size_t GetLeft () const;
		size_t GetFullLeft () const;
		// Tracker announce parameters. "left" is the whole-torrent remaining
		// bytes (GetFullLeft()), or the phony 1 while no piece exists yet
		// (magnet/BEP 9 pending); "completed" requires every piece to be
		// verified, matching Java 2.14.0's TrackerClient. A skip-selected
		// torrent can be IsComplete() and still advertise left > 0 without
		// event=completed; only the tracker view changes, never the local
		// progress semantics.
		AnnounceProgress GetAnnounceProgress () const;
		/// Service-thread snapshot of whole-swarm payload availability.
		/// Requires valid metadata, all pieces verified and stored, and no
		/// pending local verification pass. Callers enforce privacy and
		/// lifecycle before publication.
		bool IsSwarmSeed () const;
		/// Revoke a cached positive DHT seed claim when a
		/// formerly verified payload can no longer be trusted.
		/// A matching epoch alone never establishes completion.
		uint64_t SwarmEpoch () const { return m_SwarmEpoch.load (std::memory_order_acquire); }
		std::string GetHexStringInfoHash () const; // in url format
		size_t GetNumPieces () const { return m_Pieces.size (); }
		Piece & GetPiece (int index) { return m_Pieces[index]; }
		/// Retire the selected generation before revoking completion.
		bool InvalidatePiece (size_t index, std::optional<uint64_t> epoch = std::nullopt)
		{
			if (index >= m_Pieces.size () || !m_Pieces[index].MarkCorrupt (epoch)) return false;
			++m_SwarmEpoch;
			m_HistoryInvalidated.store (true, std::memory_order_release);
			m_IsComplete.store (false, std::memory_order_release);
			return true;
		}
		// A peer-supplied block is acceptable only while the torrent is
		// running and only when it is a non-empty, in-range slice of the
		// actual piece (the final piece may be shorter than m_PieceLength).
		// The subtraction form keeps offset + len from wrapping on ILP32.
		bool CanAcceptPieceBlock (uint32_t index, size_t offset, size_t len) const;
		// True only when every piece is complete and its SHA-1 has actually
		// been checked against the metainfo. A resume bitfield alone does not
		// satisfy this, so .part files are not promoted to final names until
		// the local data has been verified.
		bool AreAllPiecesVerified () const;
		// True when valid metadata exists and every piece that belongs to at
		// least one selected file has been completed and hash-verified in this
		// session. A tracked empty selection is complete; a metadata-less
		// magnet is never considered verified.
		bool AreAllSelectedPiecesVerified () const;
		bool IsFileComplete (size_t index) const;
		/// Fail closed on a file whose payload cannot be found.
		///
		/// Marks every piece that overlaps the file's byte range as missing
		/// again and clears completion, so neither HAVE nor an announce can
		/// claim data that is not on disk. Covering pieces are shared with
		/// neighbouring files, which therefore become incomplete too; that
		/// is intended, because the same bytes are missing for both. A piece
		/// whose write is still in flight is left to its writer, which
		/// verifies and publishes it.
		/// Service thread only: callers on the disk service must post this.
		/// @return True when at least one piece was invalidated.
		bool InvalidateFilePieces (size_t index);
		// Best-effort corrupt-peer accounting. A rejected piece may have been
		// assembled from several peers' blocks, so a hash mismatch can only
		// charge the connection that delivered the block completing it; a
		// peer that contributed an earlier, fine-looking block is not
		// identifiable after the fact. The table is in-memory, per-torrent
		// and bounded: no ban is persisted, no wire format changes, and the
		// only effect is that the charged connection is closed at
		// PEER_PENALTY_THRESHOLD.
		static constexpr size_t MAX_PENALIZED_PEERS = 64;
		static constexpr uint32_t PEER_PENALTY_THRESHOLD = 3;
		// Service-thread only. Returns the peer's failure count after the
		// charge, or 0 when the bounded table is full: a new peer is then not
		// tracked (existing counts are never evicted to make room).
		uint32_t ChargePieceFailure (const i2p::data::IdentHash & peer);
		uint32_t GetPeerPieceFailures (const i2p::data::IdentHash & peer) const;
		bool IsPeerPenalized (const i2p::data::IdentHash & peer) const
		{
			return GetPeerPieceFailures (peer) >= PEER_PENALTY_THRESHOLD;
		}
		size_t GetNumPieceFailurePeers () const { return m_PeerPieceFailures.size (); }
		void SetSelectedComplete ();
		/// Build the resume bitmap or the verified peer availability bitmap.
		/// @return (bitfield, true = all set, false = none set,
		///         indeterminate = mixed). A metadata-less torrent returns an
		///         empty bitfield and false.
		std::pair<std::vector<uint8_t>, boost::logic::tribool> CreateBitfield (
			BitfieldUse use = BitfieldUse::Resume) const; // (bitfield, true - all false - none)
		/// Build the swarm-availability bitmap: the union of every
		/// established peer's advertised bitfield, clamped to the local
		/// piece count and padded to the exact wire length.
		///
		/// Boost's dynamic_bitset only ORs equal-sized sets, and a peer that
		/// advertises a different piece count must not resize the local
		/// view, so the merge copies set bits individually through
		/// MergeAvailableBitfield(). The result describes what the swarm
		/// claims, not what this torrent holds: it never marks a local piece
		/// complete or verified and is not persisted.
		std::vector<uint8_t> CreateAvailableBitfield () const;
		// Exact wire length and zero spare bits. Separate from ApplyBitfield
		// because a valid partial resume is not "complete".
		bool IsBitfieldValid (const std::vector<uint8_t> & bitfield) const;
		/// Mark the pieces named by a previously validated bitfield as
		/// complete. Completion only claims that bytes should be on disk: the
		/// pieces stay unverified and must be hashed before serving.
		/// @return true when the bitfield marked every piece.
		bool ApplyBitfield (const std::vector<uint8_t> & bitfield); // return true if complete
		std::unordered_set<i2p::data::IdentHash> GetNonConnectedPeers ();
		std::unordered_set<i2p::data::IdentHash> GetNonConnectedPeers (size_t trackerID);
		/// Pick the next outbound block for one connection. The highest
		/// eligible piece priority wins. In rarest-first mode continue
		/// the active piece within that priority, then prefer fewer
		/// peers, applied partial data and finally a random tie break.
		/// If every reservation fails, a lower-priority partial piece
		/// can use its existing credit to finish.
		/// BEP 6 suggestions never override that policy.
		/// @param conn Connection whose remote bitfield constrains
		///             eligibility; null produces no selection.
		/// @param skipRequested Exclude pieces already requested elsewhere.
		/// @return (index, offset, len), or (0, 0, 0) when nothing is
		///         eligible.
		RequestedBlock GetNextBlockToRequest (std::shared_ptr<PeerConnection> conn, bool skipRequested = true);
		/// Service-thread selection retaining the exact piece reservation.
		/// The caller must release the returned epoch if publication fails.
		std::optional<RequestedBlockLease> SelectNextBlockToRequest (
			std::shared_ptr<PeerConnection> conn, bool skipRequested = true);
		/// Return an owning, gap-free mapping for this piece or an
		/// empty result for an invalid index or incomplete layout.
		std::vector<PieceFileFragment> GetPieceFileFragments (int index) const;
		// Verified-and-flushed bytes per file. A complete-but-unverified or
		// currently-saving piece contributes nothing, so a file never reports
		// 100% while HAVE and serving still withhold its pieces.
		std::vector<size_t> GetFilesCompleted () const;
		/// Periodic per-torrent maintenance driven by the status timer: prune
		/// expired connections and candidates, then release idle piece
		/// memory. Evicting a complete piece drops only its buffer (it stays
		/// complete and verified); an incomplete piece loses its outstanding
		/// requests. Only corruption calls Reset()/MarkCorrupt(), which makes
		/// a complete piece downloadable again.
		/// @return True when every selected piece is complete.
		bool UpdateStatus (uint64_t ts); // return true if complete
		uint64_t GetNextUpdateStatusTime () { return m_NextUpdateStatusTime; }
		void SetNextUpdateStatusTime (uint64_t nextUpdateStatusTime) { m_NextUpdateStatusTime = nextUpdateStatusTime; }
		uint64_t GetNextReconnectTime () { return m_NextReconnectTime; }
		void SetNextReconnectTime (uint64_t nextReconnectTime) { m_NextReconnectTime = nextReconnectTime; }
		uint64_t GetNextDHTUpdateTime () { return m_NextDHTUpdateTime; }
		void SetNextDHTUpdateTime (uint64_t nextDHTUpdateTime) { m_NextDHTUpdateTime = nextDHTUpdateTime; }
		uint64_t GetLastDHTAnnounceTime () const { return m_LastDHTAnnounceTime; }
		void SetLastDHTAnnounceTime (uint64_t lastDHTAnnounceTime) { m_LastDHTAnnounceTime = lastDHTAnnounceTime; }
		/// Service thread. Include pending outbound reservations
		/// when admitting either direction after authentication.
		bool AddConnection (std::shared_ptr<PeerConnection> conn, size_t pending);
		void RemoveConnection (std::shared_ptr<PeerConnection> conn);
		std::list<std::shared_ptr<PeerConnection>> GetConnections ();
		/// Service thread: apply the native fair upload policy, choking
		/// departed slots before granting replacements. Zero reads the
		/// monotonic clock; periodic status maintenance passes its sample.
		void RefreshUploadSlots (uint64_t now = 0);
		bool IsConnectedToPeer (const i2p::data::IdentHash & peer);

		// Peer-candidate table. Service-thread only, never persisted and
		// never logged with wire operands. PEX and DHT candidates are
		// remembered until they are dialed, expire, or exhaust their failure
		// budget instead of being dialed once and forgotten.
		//
		// AddPeerCandidate rejects a zero identity, an already connected peer
		// and a duplicate (an existing entry keeps its origin, age and
		// failure history). At MAX_PEER_CANDIDATES it expires dead/old
		// entries and then evicts one; it fails only if nothing can be
		// evicted. A private, stopped or removed torrent never accepts
		// candidates.
		bool AddPeerCandidate (const i2p::data::IdentHash & peer, PeerConnectionOrigin origin, uint64_t nowSeconds);
		// Charges the per-origin fixed window (100 PEX and 100 DHT candidates
		// per 60 s, tracked independently) and returns false when `count`
		// does not fit. Tracker and incoming origins are not peer-supplied
		// gossip and are unbudgeted. count == 0 always succeeds.
		bool AdmitPeerCandidates (PeerConnectionOrigin origin, size_t count, uint64_t nowSeconds);
		// Candidates that are due now (see PeerCandidatePolicy::IsUsable),
		// excluding peers that are already connected. Order is insertion
		// order, which the caller may shuffle; at most `max` entries are
		// returned.
		std::vector<i2p::data::IdentHash> GetPeerCandidatesToConnect (uint64_t nowSeconds, size_t max) const;
		void MarkPeerCandidateAttempt (const i2p::data::IdentHash & peer, uint64_t nowSeconds);
		// Removes the entry: the connection table owns the peer from then on.
		void MarkPeerCandidateConnected (const i2p::data::IdentHash & peer);
		// Records a failed dial (backoff 30 s doubling to 900 s). The entry
		// is kept after PEER_CANDIDATE_MAX_FAILURES so a re-advertisement
		// cannot reset the history; it is then never dialable and is dropped
		// by expiration or eviction.
		void MarkPeerCandidateFailed (const i2p::data::IdentHash & peer, uint64_t nowSeconds);
		// Drops candidates past their per-origin TTL and permanently failed
		// ones. Driven by the periodic status tick.
		void ExpirePeerCandidates (uint64_t nowSeconds);
		void ClearPeerCandidates ();
		size_t GetNumPeerCandidates () const { return m_PeerCandidates.size (); }
		// Origin recorded when the candidate was admitted (PEX or DHT).
		// Returns PEX for an unknown hash so a dialer cannot invent tracker
		// authority.
		PeerConnectionOrigin GetPeerCandidateOrigin (const i2p::data::IdentHash & peer) const;

		// Service-thread connection accounting. Outbound dials in progress
		// are accounted for by the tunnel, which also enforces the global
		// limit.
		/// Java PeerCoordinator geometry. The default ceiling is 24 and
		/// the hard explicit-configuration cap remains 40; the >80-piece
		/// branch leaves the effective configured ceiling intact. The low
		/// bandwidth slope uses Java's 24 connection reference constant.
		static constexpr size_t PeerLimitFor (size_t pieces, uint32_t downloadKiB, size_t ceiling)
		{
			auto limit = std::clamp<size_t> (ceiling, 1, MAX_PEERS_PER_TORRENT);
			if (!pieces) return std::min<size_t> (limit, 6);
			const size_t geometry = pieces <= 10 ? 4 : pieces <= 25 ? 10 : pieces <= 80 ? 16 : MAX_PEERS_PER_TORRENT;
			limit = std::min (limit, geometry);
			if (downloadKiB && downloadKiB < 32) limit = std::min (limit, std::max<size_t> (6, 24 * downloadKiB / 32));
			return limit;
		}
		size_t PeerLimit () const { return m_PeerLimit.load (); }
		bool HasConnectionRoom (size_t pending = 0) const
		{
			const auto limit = PeerLimit ();
			return pending < limit && m_Connections.size () < limit - pending;
		}
		// Closes one established, idle peer to make room for a new one. Peers
		// that transfer data or are interested in either direction are never
		// rotated; eviction uses the posted Close() path so handler lifetime
		// stays owned by the service thread.
		bool EvictIdleConnection ();

		// Bounded local data verification. markAllPieces claims every piece
		// (used when final-named data already exists); otherwise only pieces
		// that are already complete and unverified become pending. The pass
		// is driven one piece at a time by the tunnel's storage service.
		void RequestLocalVerification (bool markAllPieces, bool includeIncomplete = false);
		// Mark every piece whose fragments are all backed by an existing file
		// (final or .part). Used on restart when only part of a multi-file
		// torrent is present, so intact data is not downloaded again.
		size_t RequestLocalVerificationForExistingFiles (const std::vector<bool> & presentFiles);
		bool IsLocalVerificationRequested () const
		{
			return m_LocalVerificationRequested.load (std::memory_order_acquire);
		}
		/// A request or active pass still withholds availability. Announcing
		/// or serving as verified before it ends would claim unproven data.
		bool IsLocalVerificationPending () const;
		/// Common announce gate: only explicit event=stopped cleanup may
		/// bypass a pending local verification pass.
		bool CanAnnounceAvailability (bool stoppedAnnounce) const;
		// True only for the caller that starts the single verification chain.
		bool BeginLocalVerification ();
		/// Copy one coherent sample for service and RPC consumers.
		TorrentVerification Verification () const;
		/// Retire only the matching chain. Zero selects current.
		void EndLocalVerification (uint64_t generation = 0);
		/// On the service thread, consume the pending piece once.
		/// Reject stale passes and changed piece epochs.
		bool ApplyVerification (uint64_t generation, int index, uint64_t epoch, bool valid, bool mismatch);
		// Service thread: next complete piece that still needs hashing, or
		// -1. Clears the request flag when the whole set has been walked.
		int GetNextPieceToVerify ();
		// Service thread: clears the pending flag; a mismatch has already
		// been invalidated by the caller.
		void FinishPieceVerification (size_t index, std::optional<uint64_t> epoch = std::nullopt);

		uint64_t GetNextTrackerRequestTime (size_t trackerID) const;
		void SetNextTrackerRequestTime (size_t trackerID, uint64_t ts);
		size_t GetUploaded () const { return m_Uploaded; }
		void AddUploaded (size_t add);
		size_t GetDownloaded () const { return m_Downloaded; }
		void AddDownloaded (size_t add);

		/// Persist the current advertisement bitmap as the .resume state.
		/// Skipped entirely while removed, path-less or a verification pass
		/// is still running, because a mid-pass bitmap would claim fewer
		/// pieces than the data on disk. With a delegated persistence
		/// callback there is no direct-write fallback: a failed worker write
		/// is logged and retried on the next call. Routine per-piece callers
		/// use UpdateTorrentResumeFile() so a fast swarm cannot turn every
		/// verified piece into an fsync.
		void SaveTorrentResumeFile ();
		/// Routine per-piece resume update with a monotonic throttle.
		///
		/// A verified piece normally wants its bitmap persisted, but doing
		/// that once per piece means one atomic replace plus fsync (or one
		/// isolated-storage request) per piece on the disk service. Calls
		/// inside TORRENT_RESUME_UPDATE_INTERVAL return without touching the
		/// storage backend; the first call and every call after the interval
		/// write through SaveTorrentResumeFile().
		///
		/// This is only the routine path. Stop, removal, completion and the
		/// final shutdown snapshot call SaveTorrentResumeFile() directly, so
		/// the throttle can never lose the last durable state.
		/// @param nowMilliseconds Monotonic milliseconds; 0 reads the
		///        monotonic clock. Tests inject the clock through it.
		/// @note Disk service only in production.
		void UpdateTorrentResumeFile (uint64_t nowMilliseconds = 0);
		// Irreversible instance tombstone. IO already running may finish, but
		// the single disk queue drains it before removal; later jobs must
		// stop. Also purges the peer-candidate table.
		void MarkRemoved ();
		bool IsRemoved () const { return m_Removed.load (std::memory_order_acquire); }
		using ResumePersistence = std::function<bool (std::span<const uint8_t>, bool remove)>;
		void SetResumePersistence (ResumePersistence persistence) { m_ResumePersistence = std::move (persistence); }

		void StartCountingPeers ();
		void ApplyPeerRemoteBitfield (const boost::dynamic_bitset<> & peerRemoteBitfield);
		bool HasIncompletePieces (
			const boost::dynamic_bitset<> & peerRemoteBitfield) const; // if remote bitfie;d has incomplete pieces

		uint64_t GetDownloadRate ();
		uint64_t GetUploadRate ();
		int GetNumDownloadingFromPeers ();
		int GetNumUploadingToPeers ();

		int GetNumSeeders (size_t trackerID) const
		{
			return (trackerID < m_TrackerStats.size ()) ? std::get<3> (m_TrackerStats[trackerID]) : 0;
		}
		int GetNumLeechers (size_t trackerID) const
		{
			return (trackerID < m_TrackerStats.size ()) ? std::get<4> (m_TrackerStats[trackerID]) : 0;
		}
		int GetNumPeers (size_t trackerID) const
		{
			return (trackerID < m_TrackerStats.size ())
				? static_cast<int> (std::get<0> (m_TrackerStats[trackerID]).size ())
				: 0;
		}
		uint64_t GetLastTrackerUpdateTime (size_t trackerID) const
		{
			return (trackerID < m_TrackerStats.size ()) ? std::get<5> (m_TrackerStats[trackerID]) : 0;
		}
		std::string GetTrackerError (size_t trackerID) const
		{
			return (trackerID < m_TrackerStats.size ()) ? std::get<6> (m_TrackerStats[trackerID]) : "";
		}
		void SetTrackerError (size_t trackerID, std::string_view error);
		// Records a transport/parse/tracker-level failure and schedules the
		// next attempt on the internal retry ladder:
		// MIN_TRACKER_REQUESTS_INTERVAL for the first failure, doubling up to
		// MAX_TRACKER_FAILURE_BACKOFF (30 min). The tracker-advertised
		// interval is left untouched, so a retry is never delayed to the
		// 15-minute announce floor. A response that carries both a
		// `failure reason` and an `interval` field keeps this ladder: the
		// next request is only rescheduled from the advertised interval
		// after a successful response.
		void ReportTrackerFailure (size_t trackerID, std::string_view reason);
		// Drops tracker peers after the tracker has not produced a successful
		// response for max(2*interval, 30 min), capped at two hours.
		void ExpireTrackerPeers (uint64_t nowEpoch);

	private:
		friend struct TorrentPeerIDTestAccess;
		// Service-thread layered shaping state. Configured at insertion
		// from the tunnel's config-only rates; stop resets retained
		// credit while preserving the configured rates.
		void ConfigureLayeredBudgets (const LayeredTransferLimits & limits);
		void ResetLayeredBudgets ();
		void RefillLayeredBudgets (uint64_t now);
		enum class Purpose
		{
			Transfer,
			PreviewOnly
		};
		explicit Torrent (Purpose purpose = Purpose::Transfer);
		Torrent (std::string_view buf, Purpose purpose, size_t maxFilesPerTorrent);
		bool m_PreviewOnly = false;
		// The optional source is private for isolated provider-failure tests.
		// Production initialization always selects RAND_bytes.
		void InitPeerID (int (*source) (unsigned char *, int) = nullptr);
		// The outer metainfo parser passes a value prefix. Magnets
		// supply exactly one dictionary after checking their identity.
		size_t ParseInfoDictionary (std::string_view buf);
		size_t ParsePieces (std::string_view buf);
		/// Parse one tracker "peers" value into @a peers.
		///
		/// The peers are not committed to the tracker slot here:
		/// ParseTrackerResponse() installs the result only after the whole
		/// response validated and carried no failure, so a truncated or
		/// otherwise malformed document cannot erase the last known good list
		/// or replace it with the entries read before the truncation. A
		/// malformed list leaves @a peers empty and returns 0.
		/// @return Bytes consumed, or 0 when the value is not usable.
		size_t ParsePeers (std::string_view buf, std::unordered_set<i2p::data::IdentHash> & peers);
		size_t ParseFiles (std::string_view buf);
		static std::string AdjustName (
			std::string_view name); // name field from torrent file before to become file path
		void CheckTrackerStatsSize (size_t trackerID);
		void RebuildPiecePriorities ();
		// Candidate-table helpers (service thread only).
		PeerCandidate * FindPeerCandidate (const i2p::data::IdentHash & peer);
		void RemovePeerCandidate (const i2p::data::IdentHash & peer);
		bool EvictPeerCandidate ();
		bool IsPeerConnected (const i2p::data::IdentHash & peer) const;

	private:
		ResumePersistence m_ResumePersistence;
		// Monotonic milliseconds of the next routine resume update; disk
		// service only, never part of any persisted format.
		uint64_t m_NextResumeUpdateTime = 0;
		std::atomic<bool> m_Removed { false };
		std::atomic<uint64_t> m_SwarmEpoch { 0 };
		std::string m_Name, m_Announce;
		std::string m_MetaComment, m_CreatedBy;
		// Parsed top-level `creation date`; absent for imported metainfo
		// without one. Serialized canonically as a nonnegative integer.
		std::optional<int64_t> m_CreationDate;
		// Raw top-level bencode values other than
		// announce/announce-list/info/comment/created by/creation date.
		// Bounded so a hostile metainfo cannot make a rewrite allocate
		// freely.
		std::vector<std::pair<std::string, std::string>> m_TopLevelExtras;
		bool m_MetaInfoComplete = true;
		PeerID m_PeerID { };
		// Immutable after construction in production.
		bool m_HasPeerID = false;
		TrackerTiers m_TrackerTiers;
		bool m_HasExplicitTrackers = false;
		bool m_IsPrivate = false;
		TorrentCommentStore m_Comments;
		// Comment-entry admission window (service thread only): bounds how
		// many new peer-supplied entries this torrent stores per minute.
		CommentAdmissionWindow m_CommentAdmission;
		int m_AnnounceTrackerID; // -1 not set
		std::filesystem::path m_FullPath;
		size_t m_Length, m_PieceLength;
		size_t m_MaxFilesPerTorrent = DEFAULT_MAX_NUM_TORRENT_FILES;
		std::vector<uint8_t> m_Info; // for BEP9
		InfoHash m_InfoHash { }; // SHA-1 of the original info bytes, immutable after construction
		MetadataDownload m_MetadataDownload;
		// Service-thread BEP 9 totals exclude headers and never
		// enter the tracker payload counters or share history.
		uint64_t m_MetadataUploaded = 0, m_MetadataRejected = 0;
		MetadataDownload::Owner m_NextMetadataOwner = 0;
		std::vector<Piece> m_Pieces;
		std::vector<uint8_t> m_FilePriorities, m_PiecePriorities;
		std::vector<TrackerStats> m_TrackerStats;
		std::unordered_map<i2p::data::IdentHash, std::weak_ptr<PeerConnection>>
			m_Connections; // remote ident hash -> connection
		UploadSlotPolicy m_UploadSlots;
		bool m_RefreshingUploadSlots = false;
		// Bounded best-effort corrupt-peer counters (service thread only).
		std::unordered_map<i2p::data::IdentHash, uint32_t> m_PeerPieceFailures;
		// Bounded PEX/DHT candidate table and its per-origin admission
		// windows (service thread only; see PeerCandidatePolicy).
		std::vector<PeerCandidate> m_PeerCandidates;
		PeerCandidateWindow m_PexCandidateWindow;
		PeerCandidateWindow m_DhtCandidateWindow;
		std::map<size_t, std::string> m_TrackerIDs; // bounded opaque tracker ids
		std::atomic<bool> m_IsComplete;
		bool m_IsStopped, m_IsSingleFile;
		std::vector<std::shared_ptr<TorrentFile>> m_Files;
		// Exclusive payload offsets in metadata order. Equal ends
		// preserve empty files without inventing payload fragments.
		std::vector<size_t> m_FileEnds;
		size_t m_Uploaded, m_Downloaded;
		// Layered session -> torrent -> peer shaping state (service only).
		LayeredTransferBudget m_LayeredDownloadBudget, m_LayeredUploadBudget;
		// Config-only torrent download limit in bytes/second; zero is
		// unlimited. Fed to the peer request pipeline controller.
		uint64_t m_ConfiguredDownloadRate = 0;
		uint64_t m_NextUpdateStatusTime, m_NextReconnectTime, m_NextDHTUpdateTime,
			m_LastDHTAnnounceTime; // in monotonic seconds
		std::atomic<TorrentError> m_Error;
		// Local verification state is only mutated on the tunnel service
		// thread. The atomics make the status-timer safety net cheap.
		size_t m_VerifyCursor = 0;
		mutable std::mutex m_VerificationMutex;
		TorrentVerification m_Verification;
		std::atomic<bool> m_LocalVerificationRequested { false };
		std::atomic<bool> m_LocalVerificationActive { false };
	};

	/// Per-tunnel payload limits. Zero KiB/s means unlimited.
	struct TransferLimits
	{
		static constexpr uint32_t MaxKiB = 1024 * 1024;
		uint32_t downloadKiB = 0, uploadKiB = 0, uploadSlots = 20;
		uint32_t peerCeiling = DEFAULT_MAX_PEERS_PER_TORRENT;
		bool explicitSlots = false; // Configuration only.
		// Java-compatible per-torrent file limit, config-only (not in
		// limits-v1). Default 2000; explicit configuration may raise it to
		// MAX_NUM_TORRENT_FILES.
		uint32_t maxFilesPerTorrent = DEFAULT_MAX_NUM_TORRENT_FILES;
		static constexpr size_t RecordSize = 11;
		/// Bound rates and explicit slots. Report any reduction.
		bool Constrain (const TransferLimits & configured);
		/// Encode a validated local record, or return empty.
		std::string Encode () const;
		/// Reject unknown versions, lengths and invalid limits.
		static std::optional<TransferLimits> Decode (std::string_view bytes);
		/// Reject malformed or out-of-range decimal configuration.
		/// @param download Decimal download limit in KiB/s.
		/// @param upload Decimal upload limit in KiB/s.
		/// @param slots Decimal upload slot count.
		/// @param maxFiles Decimal maxFilesPerTorrent; omitted keeps 2000.
		static std::optional<TransferLimits> Parse (std::string_view download, std::string_view upload,
			std::string_view slots, std::string_view maxFiles = "2000");
	};
	static_assert (TransferLimits::MaxKiB == TORRENT_BUDGET_MAX_KIB, "layered limit range must match");

	/// Service-thread token bucket. Charge payload before issuing a
	/// request or starting upload work, even if canceled afterwards.
	/// Monotonic milliseconds retain fractional bytes across ticks.
	class TransferBudget
	{
	public:
		explicit TransferBudget (uint32_t kib = 0);
		bool Limited () const { return m_Rate != 0; }
		/// Configured rate in bytes/second; zero is unlimited.
		uint64_t Rate () const { return m_Rate; }
		/// Apply the old rate up to now and cap retained credit.
		/// Toggling a limit never creates extra burst credit.
		void SetLimit (uint32_t kib, uint64_t now);
		void Refill (uint64_t now);
		bool Ready () const { return !Limited () || m_Credit >= REQUEST_BLOCK_SIZE * 1000; }
		/// Pure check used by the layered staged-debit helper.
		bool CanCharge (size_t length) const;
		bool Charge (size_t length);

	private:
		uint64_t m_Rate, m_Capacity, m_Credit;
		std::optional<uint64_t> m_Last;
	};

	/// One service-thread round. Pick torrents cyclically, then the
	/// least recently served peer. An optional reciprocal turn favors
	/// recent contributors. The returned index borrows the caller's
	/// snapshot order. Ineligible peers never advance the cursor.
	class TransferOrder
	{
	public:
		struct Candidate
		{
			Torrent::InfoHash hash;
			uint64_t lastTurn, rate;
			bool eligible;
			bool granted = false;
			uint64_t since = 0;
		};
		/// An optional web source competes for download turns only.
		/// Its borrowed row has index peers.size() and consumes no
		/// peer slot. A null pointer preserves peer-only selection.
		std::optional<size_t> Next (
			std::span<const Candidate> peers, bool reciprocal = false, const Candidate * web = nullptr);
		/// Consume nominations in place and count selected grants.
		/// Preserve unexpired incumbents under the current limit.
		/// Use monotonic milliseconds and a session-owned turn counter.
		uint32_t SelectSlots (std::span<Candidate> peers, uint32_t limit, uint64_t now, uint64_t & turn);

	private:
		std::optional<Torrent::InfoHash> m_Last;
		bool m_ReciprocalRound = false;
	};

	class TorrentsTunnel;
	/// One peer-wire connection, owned by the I2PService handler list and
	/// referenced weakly by the torrent's connection map.
	///
	/// All I/O is asynchronous on the tunnel service thread; handlers
	/// retain the object through shared_from_this(), so Close() may be
	/// posted while a read or write is still pending. Terminate() must
	/// stay the single teardown path: it releases outgoing requests, drops
	/// the handler and closes the stream exactly once.
	///
	/// Peer-supplied input is untrusted: message lengths are bounded by
	/// the receive buffer, piece blocks must be exact aligned ranges, and
	/// an extension payload is only parsed after a gateway that knows its
	/// ID.
	class PeerConnection : public i2p::client::I2PServiceHandler, public std::enable_shared_from_this<PeerConnection>
	{
		friend struct PeerExtendedHandshakeTestAccess;
		friend struct PeerRequestLedgerTestAccess;
		friend struct TorrentShapingTestAccess;
		using ExtendedMessageHandler = void (PeerConnection::*) (const uint8_t * buf, size_t len);

	public:
		using PeerID = std::array<uint8_t, 20>;

		PeerConnection (
			std::shared_ptr<i2p::client::I2PService> owner, std::shared_ptr<i2p::stream::Stream> stream); // incoming
		PeerConnection (std::shared_ptr<i2p::client::I2PService> owner, std::shared_ptr<i2p::stream::Stream> stream,
			std::shared_ptr<Torrent> torrent, PeerConnectionOrigin origin = ePeerConnectionOriginTracker); // outgoing
		~PeerConnection ();

		void Connect ();
		void Close ();
		void ReceiveHandshake ();
		void CheckKeepAlive (uint64_t ts);
		void RefreshComments ();
		void RefreshFileSelection ();
		/// Service-thread upload slot eligibility excludes closing peers.
		bool IsUploadSlotCandidate () const;

		bool IsEstablished () const { return m_IsEstablished; };
		bool IsPieceAvailable (size_t ind) const;
		std::shared_ptr<i2p::stream::Stream> GetStream () const { return m_Stream; }
		std::shared_ptr<Torrent> GetTorrent () const { return m_Torrent; }
		int GetLastRequestedPieceIndex () const { return m_LastRequestedPiece.index; }
		bool IsEstablishedAndIdle () const
		{
			return m_IsEstablished && !IsDownloading () && !IsUploading () && !m_IsInterested && !m_IsRemoteInterested;
		}
		int ResetSuggestedPieceIndex ()
		{
			auto index = m_SuggestedPieceIndex;
			m_SuggestedPieceIndex = -1;
			return index;
		}
		const boost::dynamic_bitset<> & GetRemoteBitfield () const { return m_RemoteBitfield; }
		// An empty bitfield is `.all()` too, so `.all()` alone cannot mean
		// "the remote is a seed". The flag is set by
		// bitfield/have_all/have_none handling and identifies "the remote
		// advertised a set"; the size check keeps a zero-piece bitset from
		// counting as complete.
		bool IsRemoteBitfieldReceived () const { return m_RemoteBitfieldReceived; }
		bool IsRemoteSeed () const
		{
			return m_RemoteBitfieldReceived && m_RemoteBitfield.size () != 0 && m_RemoteBitfield.all ();
		}
		const PeerID & GetRemotePeerID () const { return m_RemotePeerID; }
		std::string_view GetRemoteName () const { return m_RemoteName; }
		std::optional<i2p::data::IdentHash> GetRemoteIdentHash () const;
		PeerConnectionOrigin GetOrigin () const { return m_Origin; }

		// stats
		void ResetStats ();
		/// End-of-torrent peer state: close seeds, reset the transfer
		/// counters, release every outgoing request and send *not
		/// interested*. Called once when the local torrent completes, so no
		/// further block is requested.
		void TorrentComplete ();
		uint64_t GetDownloadRate () const
		{
			return DecayPeerRateAt (
				m_DownloadRate, m_LastBlockDownloadTimestamp, i2p::util::GetMonotonicMilliseconds ());
		}
		uint64_t GetUploadRate () const
		{
			return DecayPeerRateAt (m_UploadRate, m_LastBlockUploadTimestamp, i2p::util::GetMonotonicMilliseconds ());
		}
		bool IsDownloading () const { return m_IsInterested && !m_IsChoked; }
		bool IsUploading () const { return m_IsRemoteInterested && !m_IsRemoteChoked; }
		bool IsInterested () const { return m_IsInterested; }
		bool IsRemoteInterested () const { return m_IsRemoteInterested; }
		bool IsChoked () const { return m_IsChoked; }
		bool IsRemoteChoked () const { return m_IsRemoteChoked; }
		size_t GetDownloaded () const { return m_Downloaded; }
		size_t GetUploaded () const { return m_Uploaded; }

	private:
		friend class Torrent;
		friend class TorrentsTunnel;
		const uint64_t m_ControlInstance = NextPageRevision ();
		/// Owner-only slot grant/revocation. Choke precedes queued/Fast
		/// rejections; submitted wire frames may finish.
		void SetUploadAllowed (bool allowed);
		void Terminate ();
		void ScheduleHandshakeReceiveTimer ();
		std::shared_ptr<TorrentsTunnel> GetTorrentsTunnel () const;

		bool CanWriteToStream () const;
		bool CanSendMessage () const;
		void WriteToStream (const uint8_t * buf, size_t len);
		void StreamReceive ();
		void HandleStreamReceive (const boost::system::error_code & ecode, size_t bytes_transferred);
		void HandleReceived ();
		size_t HandleNextMsg (size_t offset);

		friend struct TorrentInboundAcceptTestAccess;
		void RejectMalformedPeer ();
		size_t HandleHandshakeMsg ();
		void SendHandshakeMsg ();

		void HandleHaveMsg (const uint8_t * buf, size_t len);
		void SendHaveMsg (uint32_t index);
		static void SaveVerifiedPiece (std::shared_ptr<TorrentsTunnel> tunnel, const std::shared_ptr<Torrent> & torrent,
			uint32_t index, std::shared_ptr<std::atomic<uint64_t>> sourceRetry = { });
		void HandleBitfieldMsg (const uint8_t * buf, size_t len);
		void SendBitfieldMsg (const uint8_t * bitfield, size_t bitfieldLen);
		void HandleHaveAllMsg ();
		void SendHaveAllMsg ();
		void HandleHaveNoneMsg ();
		void SendHaveNoneMsg ();
		void HandlePieceMsg (const uint8_t * buf, size_t len);
		void SendPieceMsg (uint32_t index, uint32_t offset, const uint8_t * data, size_t len);
		void HandleRejectRequestMsg (const uint8_t * buf, size_t len);
		void SendRejectRequestMsg (uint32_t index, uint32_t offset, uint32_t len);
		void HandleRequestMsg (const uint8_t * buf, size_t len);
		void HandleCancelMsg (const uint8_t * buf, size_t len);
		void SendRequestMsg (uint32_t index, uint32_t offset, uint32_t len);
		void SendCancelMsg (uint32_t index, uint32_t offset, uint32_t len);
		size_t FillRequestMsg (uint8_t * buf, uint32_t index, uint32_t offset, uint32_t len);
		void SendInterestedMsg ();
		void SendNotinterestedMsg ();
		// Service thread: active requests retain interest until retirement.
		// Reconcile availability without starting another scheduling pass.
		void RefreshInterest ();
		void SendUnchokeMsg ();
		void SendChokeMsg ();
		void HandleChokeMsg ();
		void HandleSuggestPieceMsg (const uint8_t * buf, size_t len);
		void HandleAllowedFastMsg (const uint8_t * buf, size_t len);
		void HandlePortMsg (const uint8_t * buf, size_t len);
		void HandleExtendedMsg (const uint8_t * buf, size_t len);
		void SendExtendedMsg (uint8_t extendedMsgID = 0, std::string_view payload = "", std::string_view data = "");
		void AddExtendedMsgHandler (std::string_view extensionName, int64_t msgID);
		void HandleUtMetadataExtension (const uint8_t * buf, size_t len); // BEP9
		void ReplyMetadata (size_t index, TransferBudget & upload);
		// Production upload path: session -> torrent -> peer layers.
		void ReplyMetadataLayered (size_t index, TorrentsTunnel & tunnel);
		template <typename Charge> void ReplyMetadataWithCharge (size_t index, Charge && charge);
		// Service-thread layered shaping state; reset on disconnect.
		void ConfigureLayeredBudgets (const LayeredTransferLimits & limits);
		void ResetLayeredBudgets ();
		void RefillLayeredBudgets (uint64_t now);
		void RequestUtMetadata (); // BEP9
		void HandleCommentExtension (const uint8_t * buf, size_t len);
		void RequestComments ();
		void HandleI2PPEXExtension (const uint8_t * buf, size_t len); // BEP11
		void NotifyPEXPeers (); // BEP11
		void HandleI2PDHTExtension (const uint8_t * buf, size_t len); // BEP5
		void SendDHTPortAdvertisement ();

		std::optional<RequestedBlockLease> GetNextBlockToRequest ();
		bool RequestNextBlocks ();
		// Service-thread fill helper. Bootstrap performs one AIMD
		// opportunity only when the target is zero; Refill fills to the
		// current target without advancing it. Targets stay within
		// MAX_NUM_REQUESTS; the native 60 s expiry, BEP 3 CANCEL leases
		// and Fast tombstones stay in the ledger, and stale epochs
		// never authorize refill or advance.
		bool RequestNextBlocksInternal (bool allowBootstrap, uint64_t nowMilliseconds);
		void AdvanceRequestPipeline (uint64_t nowMilliseconds);
		uint64_t GetRequestPipelineLimitRate () const;
		bool IsDownloadBudgetLimited () const;
		bool SendRequestedBlock (const RequestedBlock & requestedBlock, uint64_t epoch);
		// Service thread: cached sends and disk loads share the same six
		// active slots and the existing total 32-request admission bound.
		void ProcessUploadRequests ();
		void ReleaseOutgoingRequest (uint32_t index, uint32_t offset, size_t length);
		/// Retire local leases; notify a live peer only when explicitly asked.
		/// Fast cancellation retains bounded response authority until reply.
		void ReleaseOutgoingRequests (bool notify = false);
		// Releases every outbound request older than PEER_REQUEST_TIMEOUT and
		// re-arms the scheduler. Fast cancellations keep their response slot
		// until a terminal reply or another request deadline closes the peer.
		// Never touches the incoming/upload queue.
		bool ReleaseExpiredOutgoingRequests (uint64_t now);

	private:
		std::shared_ptr<i2p::stream::Stream> m_Stream;
		PeerConnectionOrigin m_Origin;
		uint8_t m_ReceiveBuffer[PEER_CONNECTION_RECEIVE_BUFFER_SIZE];
		size_t m_ReceiveBufferOffset, m_NextMsgLength;
		std::shared_ptr<Torrent> m_Torrent;
		PeerID m_RemotePeerID;
		std::string m_RemoteName; // from BEP10
		size_t m_MaxNumRequests; // min or from BEP10
		// Service-thread AIMD request pipeline target. Never exceeds the
		// negotiated request ceiling; stale completions never refill.
		PeerRequestPipeline m_RequestPipeline;
		// Config-only peer download limit in bytes/second; zero is
		// unlimited. Fed to the request pipeline controller.
		uint64_t m_ConfiguredDownloadRate = 0;
		boost::dynamic_bitset<> m_RemoteBitfield;
		// Distinguishes a received (even empty) bitfield from "nothing yet",
		// so an empty bitset is not mistaken for a seed.
		bool m_RemoteBitfieldReceived = false;
		bool m_IsHandshakeSent, m_IsEstablished, m_IsChoked, m_IsRemoteChoked, m_IsInterested, m_IsRemoteInterested;
		// Local nomination and session-wide grant are separate.
		bool m_UploadNominated = false, m_SessionGrant = false;
		uint64_t m_SlotSince = 0, m_LastSlotTurn = 0;
		struct TransferDemand
		{
			bool waiting = false, admitted = false;
			uint64_t lastTurn = 0;
		};
		TransferDemand m_DownloadDemand, m_UploadDemand;
		uint64_t m_LastReceiveTime, m_LastSendTime; // monotonic seconds
		// Outgoing count includes pending Fast cancellation replies.
		size_t m_NumRequests, m_NumPieces;
		struct OutgoingRequest
		{
			uint32_t index;
			uint32_t offset;
			uint32_t length;
			uint64_t epoch;
			uint64_t requestedAt; // monotonic seconds, for PEER_REQUEST_TIMEOUT
			uint64_t cancelledAt = 0;
			bool cancelled = false;
		};
		std::list<OutgoingRequest> m_OutgoingRequests;
		bool m_RequestRetirementTimedOut = false;
		// Private fixture interception at the actual write boundary. Empty
		// in production; the friend owns its captured output lifetime.
		std::function<void (std::span<const uint8_t>)> m_WriteObserverForTesting;
		void (*m_BeforeRequestAdmissionForTesting) () = nullptr;
		std::list<RequestedBlock> m_IncomingRequestsQueue;
		UploadLoadLedger m_UploadLoads;
		// A disk completion that cannot reach the service retires quota
		// immediately; the service closes this connection on its next turn.
		std::atomic<bool> m_UploadDispatchFailed { false };
		// Close revokes both upload authority and the rest of the current
		// receive batch before it posts teardown to the destination.
		std::atomic<bool> m_UploadClosing { false };
		// After the pipeline drains, continue this piece only if
		// this connection supplied a block in the same epoch.
		struct ActivePiece
		{
			uint64_t epoch = 0;
			int index = -1;
			bool contributed = false;
		} m_LastRequestedPiece;
		std::unique_ptr<boost::asio::steady_timer> m_HandshakeReceiveTimer;
		// BEP10
		std::unordered_map<uint8_t, PeerConnection::ExtendedMessageHandler> m_ExtendedMessageHandlers;
		// Only the first well-formed BEP10 handshake negotiates and triggers
		// extensions; a repeated ID-0 frame must not re-run the trigger
		// block.
		bool m_ExtensionsNegotiated = false, m_ExtendedHandshakeReceived = false;
		uint8_t m_RemoteMsgIDUtMetadata, m_RemoteMsgIDI2PPEX, m_RemoteMsgIDI2PDHT;
		// ut_comment: peer capability does not imply local consent.
		uint8_t m_RemoteMsgIDComment = 0;
		uint64_t m_CommentWindow = 0, m_LastCommentRequest = 0, m_LastCommentReply = 0;
		// Store revision observed at the last request: a local mutation may
		// ask for an immediate refresh, an unchanged revision keeps the 600 s
		// cadence.
		uint64_t m_LastCommentRequestRevision = 0;
		size_t m_CommentBytes = 0, m_CommentMessages = 0;
		// New entries this connection admitted in the current
		// m_CommentWindow. It is rolled with that window and capped per
		// connection so a peer cannot refill the store by reconnecting while
		// the torrent-wide budget keeps its own limit.
		CommentAdmissionWindow m_CommentEntryWindow;
		// BEP9
		size_t m_RemoteMetadataSize;
		MetadataDownload::Owner m_MetadataOwner = 0;
		size_t m_MetadataRequests = 0, m_MetadataRejects = 0;
		// BEP 6 requires both advertised bits. Freeze our offer when the
		// handshake leaves, even if another peer supplies metadata meanwhile.
		bool m_FastAdvertised = false;
		bool m_IsFast;
		int m_SuggestedPieceIndex;
		// BEP11: bounded incremental announcement bookkeeping.
		std::unordered_set<i2p::data::IdentHash> m_SentPEXPeers;
		uint64_t m_LastPEXTime = 0; // monotonic seconds
		uint64_t m_PexReceiveWindow = 0;
		size_t m_PexReceiveMessages = 0;
		size_t m_PexReceivePeers = 0;
		uint64_t m_LastDHTHintTime = 0;
		uint64_t m_LastDHTAdvertisementTime = 0;
		// stats
		uint64_t m_DownloadRate, m_UploadRate; // B/sec at the last block
		uint64_t m_LastBlockDownloadTimestamp, m_LastBlockUploadTimestamp; // monotonic milliseconds
		size_t m_Downloaded, m_Uploaded; // bytes
		// Per-peer shaping state; reset on exact connection teardown.
		LayeredTransferBudget m_LayeredDownloadBudget, m_LayeredUploadBudget;
	};
}
}

#endif // NO_TORRENTS

#endif
