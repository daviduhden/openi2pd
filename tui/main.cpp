/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: main.
 *
 * Implements the i2pd-tui application: a tabbed terminal interface that
 * polls the router over local IPC and renders status, peers, tunnels,
 * torrents, netDb, logs, services, destinations, configuration and
 * connections. It handles resize and key events, editable prompts,
 * UTF-8-aware truncation and periodic background refreshes while
 * retaining the last complete snapshot.
 */

#include "TuiClient.h"
#include "ConsoleReport.h"
#include "ProgressWatch.h"
#include "SnapshotChannel.h"
#include "Preferences.h"
#include "Presentation.h"
#include "Navigation.h"
#include "LineEditor.h"
#include "Branding.h"
#include <atomic>
#include <functional>
#include <thread>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <climits>
#include <clocale>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <wchar.h>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <signal.h>
#else
#include <windows.h>
#include <shellapi.h>
#include <sddl.h>
#endif

#include "I18N.h"
#include "Log.h"
#include "Terminal.h"
#include "TerminalText.h"
#include "Theme.h"
#include "TorrentTopic.h"
#include "TuiProtocol.h"
#include "version.h"

namespace
{
using namespace std::chrono_literals;
using i2p::tui::Theme;
using i2p::tui::ThemeRole;
namespace terminal = i2p::tui::terminal;
namespace ui = i2p::tui::ui;
using Tab = ui::View;
using Editor = i2p::tui::LineEditor;
using Clock = std::chrono::steady_clock;
using Channel = i2p::tui::SnapshotChannel<i2p::tui::Client>;
using i2p::tui::CommandDisposition;

#ifdef _WIN32
// Read the authoritative UTF-16 command line so non-ASCII endpoints and
// data directories never pass through the ANSI code page.
std::vector<std::string> Utf8Arguments ()
{
	int count = 0;
	LPWSTR * wide = CommandLineToArgvW (GetCommandLineW (), &count);
	struct Release
	{
		LPWSTR * value;
		~Release () { if (value) LocalFree (value); }
	} release { wide };
	std::vector<std::string> result;
	if (!wide || count <= 0 || count > 4096) return result;
	try
	{
		result.reserve (static_cast<std::size_t> (count));
		for (int i = 0; i < count; ++i)
		{
			const auto length = std::wcslen (wide[i]);
			if (length > static_cast<std::size_t> (INT_MAX)) return { };
			const int size = WideCharToMultiByte (CP_UTF8, WC_ERR_INVALID_CHARS, wide[i],
				static_cast<int> (length), nullptr, 0, nullptr, nullptr);
			if (size < 0 || (length > 0 && size == 0)) return { };
			std::string argument (static_cast<std::size_t> (size), '\0');
			if (size > 0
				&& WideCharToMultiByte (CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], static_cast<int> (length),
					   argument.data (), size, nullptr, nullptr)
					!= size)
				return { };
			result.push_back (std::move (argument));
		}
	}
	catch (...)
	{
		return { };
	}
	return result;
}
#endif

// POSIX can deliver a stop signal to the snapshot thread. The handler
// must not take a lock or touch any of the render thread's state.
static_assert (std::atomic<bool>::is_always_lock_free);
std::atomic<bool> g_Stop { false };
#ifdef _WIN32
// Console close, logoff, shutdown, Ctrl-C and Ctrl-Break arrive on a
// helper thread. Only the stop flag is touched; the main loop restores
// the console through the normal shutdown path.
BOOL WINAPI HandleConsoleEvent (DWORD)
{
	g_Stop.store (true, std::memory_order_relaxed);
	return TRUE;
}
#else
void HandleStop (int)
{
	g_Stop.store (true, std::memory_order_relaxed);
}
#endif

enum class Overlay
{
	None, Commands, Palette, Search, Filter, Preferences, Bindings, DescribeKey, Reference,
	Messages, Welcome, About, Exit, Reload, Reset, RouterInfo
};

// The original 1..9 bindings are preserved; Connections is appended as
// 0 and Services uses v so existing muscle memory/help text keeps
// working. Tab/arrow navigation visits all eleven views in this order.
constexpr std::array<std::string_view, 11> TAB_NAMES = { "Status", "Peers", "Tunnels", "Torrents", "NetDb", "Logs",
	"Services", "Help", "Destinations", "Config", "Connections" };
constexpr std::array<std::string_view, 11> TAB_SHORT_NAMES
	= { "Status", "Peers", "Tunnels", "Torrents", "NetDb", "Logs", "Svcs", "Help", "Dest", "Config", "Conn" };
constexpr std::array<std::string_view, 11> TAB_KEYS = { "1", "2", "3", "4", "5", "6", "v", "7", "8", "9", "0" };

enum class NetDbView
{
	Routers = 0,
	LeaseSets
};

enum class TorrentSort
{
	Name = 0,
	Status,
	Progress,
	Down,
	Up,
	Peers,
	Size,
	Ratio,
	ID
};

enum class TorrentDetailTab
{
	General = 0,
	Files,
	Peers,
	Trackers,
	Comments
};

enum class PromptKind
{
	None = 0,
	ConfirmBatch,
	ConfirmServiceBatch,
	Dashboard,
	Filter,
	LogFilter,
	LogWindow,
	AddMagnet,
	ConfirmMagnet,
	AddFile,
	CreateTorrent,
	CreateTorrentAdvanced,
	TorrentLimits,
	TorrentPolicy,
	WebPage,
	TorrentInbox,
	ConfirmInbox,
	TorrentCatalog,
	ConfirmCatalog,
	TorrentIdle,
	TorrentFetch,
	TorrentFetchConfirm,
	AddTracker,
	RemoveTracker,
	EditTracker,
	MagnetSources,
	MagnetPreview,
	FilePriority,
	ConfirmFiles,
	CommentsToggle,
	CommentAdd,
	CommentRating,
	CommentHide,
	CommentUnhide,
	ConfirmCommentHide,
	ConfirmCommentUnhide,
	TorrentMetaComment,
	TorrentMetaCreatedBy,
	ConfirmRemove,
	ConfirmRemoveFiles,
	ConfirmRemoveAll,
	ConfirmRemoveAllFiles,
	ConfirmTransit,
	ConfirmOnline,
	ConfirmReseed,
	FamilyName,
	ConfirmFamily,
	ConfirmLocalReseed,
	ConfirmCancelReseed,
	ConfirmExportReseed,
	ConfirmHttpReload,
	ConfirmSamReload,
	ConfirmBlocklistReload,
	ConfirmAccessImport,
	ConfirmAccessRevoke,
	ManagedName,
	RetireName,
	ConfirmRetire,
	ManagedField,
	ConfirmManaged,
	ConfirmReloadTunnels,
	ConfirmShutdownGraceful,
	ConfirmShutdownImmediate,
	ConfirmRestart,
	ConfirmRestartNow,
	ConfigValue,
	ConfirmConfig,
	Bandwidth,
	PlanField,
	ConfirmPlan,
	Share,
	HostsInput,
	HostsFilter,
	HostsAlternatives,
	HostsConfirm,
	HostsOutput,
	AddressReview,
	ConflictReview,
	ConfirmConflict,
	AddressNote,
	AddressChoices,
	AddressAdd,
	BookPrefix,
	BookNext,
	PrivateConfirm,
	AddressReplace,
	AddressRemove,
	ConfirmAddressRemove,
	ConfirmUnsubscribe,
	ConfirmTrackerRemoval,
	AddressBlock,
	AddressUnblock,
	AddressSubAdd,
	AddressSubRemove,
	NetDbBan,
	NetDbUnban,
	ConfirmTunnelStart,
	PoolValues,
	ChooseAgent,
	ConfirmAgent,
	ConfirmHTTPGzip,
	ConfirmListenerTLS,
	ConfirmPool,
	ConfirmTunnelStop,
	ConfirmSybilRun,
	ServiceSet
};

struct PeerRow
{
	std::string hash;
	long attempts = 0;
	long sessions = 0;
	long transports = 0;
	std::string transportNames;
	bool highBandwidth = false;
};

struct NetDbRouterRow
{
	std::string types;
	std::string profile;
	std::string hash;
	long version = 0;
	long caps = 0;
	bool floodfill = false;
	bool v4 = false;
	bool v6 = false;
	bool reachable = false;
	uint64_t timestamp = 0;
};

struct ServiceRow
{
	std::string kind;
	std::string name;
	std::string endpoint;
	std::string address;
	bool enabled = false;
};

struct DestinationRow
{
	std::string b32;
	std::string publicBase64;
};

// Only the ticket identifies a specific reviewed generation.
std::string AgentLabel (std::string_view profile)
{
	if (profile == "anonymous") return std::string (i2p::i18n::tr ("Anonymous"));
	if (profile == "browser") return std::string (i2p::i18n::tr ("Generic browser"));
	if (profile == "omit") return std::string (i2p::i18n::tr ("Omit header"));
	return std::string (i2p::i18n::tr ("Original exposed"));
}

std::string OfflineWarning (std::string_view status)
{
	if (status == "soon") return std::string (i2p::i18n::tr ("Offline signature expires within 30 days"));
	if (status == "urgent") return std::string (i2p::i18n::tr ("Offline signature expires within 11 minutes"));
	if (status == "expired") return std::string (i2p::i18n::tr ("Offline signature expired"));
	return { };
}

struct TunnelServiceRow
{
	std::optional<uint32_t> postDenied;
	std::string demand { };
	std::string warning;
	std::string ticket;
	bool controllable = false;
	std::string name;
	std::string kind;
	std::string endpoint;
	std::string destination;
	bool running = false;
};

static std::string_view ServiceGroupKey (const TunnelServiceRow & row)
{
	return row.kind == "udpserver" ? std::string_view (row.destination) : std::string_view { };
}

struct NetDbLeaseSetRow
{
	std::string hash;
	long storeType = 0;
	long encryptionType = 0;
	uint64_t expiration = 0;
	uint64_t earliestLease = 0;
	bool valid = false;
	bool expired = false;
};

struct TunnelRow
{
	std::string id;
	std::string direction;
	std::string state;
	std::string hops;
	std::string created;
};

struct LogRow
{
	uint64_t sequence = 0;
	long timestamp = 0;
	int level = 0;
	std::string text;
};

struct TorrentRow
{
	int id = -1;
	std::string name;
	std::string status;
	std::string error;
	std::string hash;
	std::string magnet;
	std::string metaComment;
	std::string createdBy;
	uint64_t total = 0;
	uint64_t wanted = 0;
	uint64_t have = 0;
	uint64_t downloaded = 0;
	uint64_t uploaded = 0;
	uint64_t downRate = 0;
	uint64_t upRate = 0;
	int peers = 0;
	int seeders = 0;
	int leechers = 0;
	double percent = -1.0;
	bool privateTorrent = false;
	std::optional<bool> swarmSeed;
	uint64_t checkJob = 0, checkTotal = 0, checkDone = 0, checkInvalid = 0, checkErrors = 0;
	bool checkActive = false;
	uint64_t trackerRevision = 0;
	bool trackerPending = false, trackerError = false, trackerEdited = false;
	uint64_t policyRevision = 0, uploadedHistory = 0, activityHour = 0, addedHour = 0, completedHour = 0;
	uint64_t metadataUploaded = 0, metadataRejected = 0;
	int effectivePeers = 0;
	bool inOrder = false, historyEnabled = false, settingsPending = false, settingsError = false;
	bool webActive = false, webEnabled = false;
	std::string webHost;
	std::optional<uint64_t> eta;
};

struct TorrentFileRow
{
	long index = 0;
	int priority = 1;
	std::string name;
	uint64_t length = 0;
	uint64_t completed = 0;
};

struct TorrentPeerRow
{
	std::string ident;
	std::string client;
	std::string flags;
	double progress = 0.0;
	uint64_t downRate = 0;
	uint64_t upRate = 0;
};

struct TorrentTrackerRow
{
	std::string announce;
	int slot = 0;
	bool primary = false, shareable = false;
	int tier = -1;
	int peers = 0;
	int seeders = 0;
	int leechers = 0;
	std::string lastResult;
	uint64_t lastAnnounce = 0;
	uint64_t nextAnnounce = 0;
};

struct TorrentDetail
{
	bool loaded = false;
	TorrentRow info;
	std::vector<TorrentFileRow> files;
	std::vector<TorrentPeerRow> peers;
	std::vector<TorrentTrackerRow> trackers;
	std::map<std::string, std::string> comments;
};

struct TorrentTunnelRow
{
	int index = -1;
	std::string name;
	int torrents = 0;
};

struct TorrentSessionInfo
{
	int downloadKiB = 0, uploadKiB = 0, uploadSlots = 0, activeUploadSlots = 0;
	uint64_t inboxRevision = 0;
	std::vector<std::string> inbox;
	bool inboxEnabled = false, inboxError = false, inboxFull = false;
	uint64_t catalogRevision = 0;
	std::vector<std::string> catalog;
	bool catalogError = false;
	uint64_t idleRevision = 0;
	uint64_t startupRevision = 0, limitsRevision = 0;
	bool historyDefault = false;
	uint64_t protocolRejected = 0, protocolWindowSeconds = 0;
	uint64_t metadataUploaded = 0, metadataRejected = 0;
	int peerCeiling = 0, minEffective = 0, maxEffective = 0;
	std::string startup, persistence;
	uint64_t fetchJob = 0, fetchBytes = 0, fetchPayload = 0;
	std::string fetchHost, fetchPhase, fetchHash;
	bool idleEnabled = false, idleAvailable = false;
	std::string demand;
	uint64_t downloaded = 0;
	uint64_t uploaded = 0;
	int active = 0;
	int paused = 0;
	uint64_t creationJob = 0;
	uint64_t creationBytesDone = 0;
	uint64_t creationTotalBytes = 0;
	uint64_t creationFilesDone = 0;
	uint64_t creationTotalFiles = 0;
	bool creationPending = false;
	bool creationSuccess = false;
	int creationTorrentId = 0;
	std::string creationMessage;
};

struct TorrentDhtInfo
{
	bool supported = false;
	int numNodes = 0;
	int numBuckets = 0;
	int numTorrents = 0;
	int numHeardFrom = 0;
	int numFailedPeers = 0;
};

struct ConfigOptionRow
{
	std::string name;
	std::string type;
	std::string action;
	std::string value;

	bool Live () const noexcept { return action == "live"; }
};

struct TorrentLayout
{
	bool showSize = false;
	bool showDown = false;
	bool showUp = false;
	bool showPeers = false;
	bool showRatio = false;
	bool showError = false;
	int name = 0;
};

constexpr int TORRENT_STATUS_COLS = 9;
constexpr int TORRENT_SIZE_COLS = 9;
constexpr int TORRENT_PROGRESS_COLS = 7;
constexpr int TORRENT_DOWN_COLS = 9;
constexpr int TORRENT_UP_COLS = 9;
constexpr int TORRENT_PEERS_COLS = 11;
constexpr int TORRENT_RATIO_COLS = 11;
constexpr int TORRENT_ERROR_COLS = 14;

std::vector<std::string_view> Split (std::string_view value, char separator)
{
	std::vector<std::string_view> parts;
	size_t start = 0;
	while (true)
	{
		auto pos = value.find (separator, start);
		if (pos == std::string_view::npos)
		{
			parts.push_back (value.substr (start));
			break;
		}
		parts.push_back (value.substr (start, pos - start));
		start = pos + 1;
	}
	return parts;
}

std::string Trim (std::string_view value)
{
	while (!value.empty () && (value.front () == ' ' || value.front () == '\t')) value.remove_prefix (1);
	while (!value.empty () && (value.back () == ' ' || value.back () == '\t' || value.back () == '\r'))
		value.remove_suffix (1);
	return std::string (value);
}

long ToLong (std::string_view value)
{
	long result = 0;
	for (char ch : value)
	{
		if (ch < '0' || ch > '9') return 0;
		if (result > (LONG_MAX - (ch - '0')) / 10) return 0;
		result = result * 10 + (ch - '0');
	}
	return result;
}

uint64_t ToU64 (std::string_view value, uint64_t fallback = 0)
{
	if (value.empty ()) return fallback;
	uint64_t result = 0;
	auto parsed = std::from_chars (value.data (), value.data () + value.size (), result);
	if (parsed.ec != std::errc () || parsed.ptr != value.data () + value.size ()) return fallback;
	return result;
}

int ToInt (std::string_view value, int fallback = 0)
{
	if (value.empty ()) return fallback;
	int64_t result = 0;
	auto parsed = std::from_chars (value.data (), value.data () + value.size (), result);
	if (parsed.ec != std::errc () || parsed.ptr != value.data () + value.size ()) return fallback;
	if (result < 0) return fallback;
	if (result > INT_MAX) return INT_MAX;
	return static_cast<int> (result);
}

double ToDouble (std::string_view value, double fallback = 0.0)
{
	if (value.empty ()) return fallback;
#ifdef _WIN32
	// Some MSVC/MinGW standard libraries still lack floating-point
	// from_chars.  The TUI runs with the C locale explicitly selected, so
	// strtod has the same decimal-point behavior here.
	std::string copy (value);
	char * end = nullptr;
	const double result = std::strtod (copy.c_str (), &end);
	if (end != copy.c_str () + copy.size ()) return fallback;
	return result;
#else
	double result = 0.0;
	auto parsed = std::from_chars (value.data (), value.data () + value.size (), result);
	if (parsed.ec != std::errc () || parsed.ptr != value.data () + value.size ()) return fallback;
	return result;
#endif
}

std::string ToLowerAscii (std::string_view value)
{
	std::string result (value);
	for (char & ch : result)
		if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch - 'A' + 'a');
	return result;
}

// A confirmation prompt is rendered from a translated catalog, so the
// advertised affirmative letter must be accepted too. Spanish uses s/sí
// and Russian uses д/да; Chinese keeps y. Byte comparison is safe
// because these tokens are short and the input is already trimmed.
bool IsAffirmative (std::string_view input)
{
	const std::string answer = ToLowerAscii (Trim (input));
	// ToLowerAscii only folds ASCII, so the uppercase Cyrillic forms are
	// listed explicitly instead of relying on a locale-dependent tolower.
	return answer == "y" || answer == "yes" || answer == "s" || answer == "si" || answer == "sí" || answer == "д"
		|| answer == "да" || answer == "Д" || answer == "ДА" || answer == "是" || answer == "好";
}

std::string TransportNamesFromMask (long mask)
{
	// These bits mirror RouterInfo::SupportedTransports in the router. The
	// TUI deliberately does not link libi2pd, so the numeric contract is
	// decoded locally and rendered as stable ASCII labels.
	std::string names;
	auto append = [&names] (const char * name)
	{
		if (!names.empty ()) names.push_back (',');
		names.append (name);
	};
	if (mask & 0x01) append ("NTCP2v4");
	if (mask & 0x02) append ("NTCP2v6");
	if (mask & 0x04) append ("SSU2v4");
	if (mask & 0x08) append ("SSU2v6");
	if (mask & 0x10) append ("Mesh");
	return names.empty () ? std::string ("-") : names;
}

// Truncate to at most `limit` bytes without cutting a UTF-8 sequence in
// half. It backs off to the start of a partial continuation tail and
// does not validate or sanitize the retained prefix; callers that need
// well-formed display text must sanitize separately.
std::string BoundUtf8 (std::string_view value, size_t limit)
{
	if (value.size () <= limit) return std::string (value);
	size_t cut = limit;
	while (cut > 0 && cut < value.size () && (static_cast<unsigned char> (value[cut]) & 0xC0) == 0x80) --cut;
	return std::string (value.substr (0, cut));
}

/// @brief Byte length and terminal columns occupied by one UTF-8 step.
///
/// Separating the two is the core of the console's text handling: a
/// client label or a Chinese translation may occupy two cells per three
/// bytes, so truncation, padding and wrapping must advance by columns
/// while slicing by bytes. `width == 0` is used for combining marks and
/// zero-width controls.
struct Utf8Character
{
	size_t length = 1;
	int width = 1;
};

/// The frame and both terminal backends use the same sanitized grapheme
/// cluster and column count. Slice the original text at the consumed byte
/// offset.
Utf8Character NextCharacter (std::string_view text, size_t offset)
{
	if (offset >= text.size ()) return { 1, 0 };
	const auto cluster = terminal::text::NextGrapheme (text, offset);
	return { cluster.length ? cluster.length : 1, cluster.width };
}

/// @brief Total terminal columns occupied by `text`.
///
/// Never use `text.size()` for layout: it measures bytes, so a single
/// Chinese title or a combining accent would shift every following
/// column. A character with no definable width counts as one column,
/// matching the terminal's own fallback for an unknown glyph.
/// @return Column count, never less than zero.
int DisplayWidth (std::string_view text)
{
	int width = 0;
	size_t offset = 0;
	while (offset < text.size ())
	{
		auto character = NextCharacter (text, offset);
		width += character.width;
		offset += character.length;
	}
	return width;
}

bool DecodeUtf8 (std::string_view text, size_t offset, std::uint32_t & codePoint, size_t & length)
{
	const auto first = static_cast<unsigned char> (text[offset]);
	if (first < 0x80)
	{
		codePoint = first;
		length = 1;
		return true;
	}
	if (first >= 0xC2 && first <= 0xDF)
	{
		length = 2;
		codePoint = first & 0x1F;
	}
	else if (first >= 0xE0 && first <= 0xEF)
	{
		length = 3;
		codePoint = first & 0x0F;
	}
	else if (first >= 0xF0 && first <= 0xF4)
	{
		length = 4;
		codePoint = first & 0x07;
	}
	else
		return false;
	if (offset + length > text.size ()) return false;
	for (size_t i = 1; i < length; ++i)
	{
		const auto next = static_cast<unsigned char> (text[offset + i]);
		if ((next & 0xC0) != 0x80) return false;
		codePoint = (codePoint << 6) | (next & 0x3F);
	}
	// Reject overlong encodings, UTF-16 surrogates and values above
	// U+10FFFF.
	if ((length == 3 && codePoint < 0x800) || (length == 4 && codePoint < 0x10000) || codePoint > 0x10FFFF
		|| (codePoint >= 0xD800 && codePoint <= 0xDFFF))
		return false;
	return true;
}

/// @brief Make untrusted text safe for a terminal cell grid.
///
/// Every string that originates in router data, peers or the daemon
/// (peer labels, torrent names, comments, log lines, addresses) passes
/// through here before layout: tabs/newlines become a plain space,
/// other C0 and DEL become `?`, C1 bytes become `?`, invalid or
/// truncated UTF-8 becomes `?` one byte at a time, line/paragraph
/// separators become spaces, and directional or format controls
/// (bidi embeddings/overrides/isolates, directional marks, zero-width
/// joiners, BOM and similar invisible controls) are removed entirely.
/// That removal is not cosmetic: such controls occupy no cells but
/// reorder or hide the rendered row, so a peer-supplied label could
/// otherwise make a rating or a "yours" marker appear on someone else's
/// line.
/// @param text Raw untrusted text.
/// @return A string that is valid UTF-8 and free of cursor/mode
/// escapes.
/// @warning This is not an escaping function for program output. It
/// sanitizes what is written into cells; it is not used for IPC or file
/// data.
std::string SanitizeText (std::string_view text)
{
	std::string result;
	result.reserve (text.size ());
	size_t offset = 0;
	while (offset < text.size ())
	{
		const auto byte = static_cast<unsigned char> (text[offset]);
		if (byte < 0x20 || byte == 0x7F)
		{
			// Newlines/tabs are layout, not data; other C0/DEL controls are
			// replaced so a peer cannot inject terminal state.
			result.push_back ((byte == '\n' || byte == '\r' || byte == '\t') ? ' ' : '?');
			++offset;
			continue;
		}
		std::uint32_t codePoint = 0;
		size_t length = 0;
		if (!DecodeUtf8 (text, offset, codePoint, length))
		{
			// Invalid or C1 byte: never forward a raw byte to ncursesw, which
			// can swallow the rest of the row in a UTF-8 locale.
			result.push_back ('?');
			++offset;
			continue;
		}
		if (terminal::text::IsLineSeparator (codePoint))
		{
			result.push_back (' ');
			offset += length;
			continue;
		}
		if (terminal::text::IsDirectionalOrFormatControl (codePoint))
		{
			offset += length;
			continue;
		}
		if (codePoint >= 0x80 && codePoint <= 0x9F)
		{
			result.push_back ('?');
			offset += length;
			continue;
		}
		result.append (text.substr (offset, length));
		offset += length;
	}
	return result;
}

// Comment paths predate SanitizeText's shared filtering. The shared
// helper already strips directional/format controls (including the
// bidi embedding, override and isolate ranges) and replaces line
// separators, C0/DEL/C1 plus invalid UTF-8 for every untrusted field,
// so this wrapper keeps the comment call sites on that single policy
// and adds no rule itself.
std::string SanitizeCommentText (std::string_view text)
{
	return SanitizeText (text);
}

/// @brief Fit a string to a column budget with an optional ellipsis.
///
/// Characters are added only while they still fit, so a wide glyph is
/// dropped whole; a partial UTF-8 sequence can never be produced. The
/// ellipsis is counted in columns before the body, so the returned
/// width never exceeds `maxWidth`.
///
/// @param text Input text.
/// @param maxWidth Column budget (not bytes).
/// @param ellipsis Append "..." when three columns are available.
/// @return Possibly empty string; unchanged input when it already fits.
std::string TruncateUtf8 (std::string_view text, int maxWidth, bool ellipsis = true)
{
	if (maxWidth <= 0 || text.empty ()) return { };
	if (DisplayWidth (text) <= maxWidth) return std::string (text);

	std::string suffix;
	if (ellipsis && maxWidth >= 3) suffix = "...";
	int budget = maxWidth - DisplayWidth (suffix);
	if (budget < 0)
	{
		suffix.clear ();
		budget = maxWidth;
	}

	std::string result;
	int used = 0;
	size_t offset = 0;
	while (offset < text.size ())
	{
		auto character = NextCharacter (text, offset);
		if (used + character.width > budget) break;
		result.append (text.substr (offset, character.length));
		used += character.width;
		offset += character.length;
	}
	result += suffix;
	return result;
}

std::string FitUtf8 (std::string_view text, int columns, bool rightAlign = false)
{
	if (columns <= 0) return { };
	auto clean = SanitizeText (text);
	auto cut = TruncateUtf8 (clean, columns, true);
	int padding = columns - DisplayWidth (cut);
	if (padding < 0) padding = 0;
	if (rightAlign) return std::string (static_cast<size_t> (padding), ' ') + cut;
	return cut + std::string (static_cast<size_t> (padding), ' ');
}

std::string TailUtf8 (std::string_view text, int maxWidth)
{
	if (maxWidth <= 0 || text.empty ()) return { };
	struct Piece
	{
		size_t offset;
		int width;
	};
	std::vector<Piece> pieces;
	int total = 0;
	size_t offset = 0;
	while (offset < text.size ())
	{
		auto character = NextCharacter (text, offset);
		pieces.push_back ({ offset, character.width });
		total += character.width;
		offset += character.length;
	}
	size_t first = 0;
	while (first < pieces.size () && total > maxWidth)
	{
		total -= pieces[first].width;
		++first;
	}
	if (first >= pieces.size ()) return { };
	return std::string (text.substr (pieces[first].offset));
}

// Keep an overflow row for any review. Paged prompts pass the
// remaining line budget plus a sentinel, so every clipped review
// fails the same fit check at submission.
std::vector<std::string> WrapUtf8 (std::string_view text, int maxWidth, size_t limit = terminal::MaxRows + 1)
{
	std::vector<std::string> lines;
	if (maxWidth <= 0) return lines;
	std::string line;
	int used = 0;
	size_t offset = 0;
	while (offset < text.size ())
	{
		auto character = NextCharacter (text, offset);
		if (used > 0 && used + character.width > maxWidth)
		{
			lines.push_back (line);
			line.clear ();
			used = 0;
			if (lines.size () >= limit) break;
		}
		line.append (text.substr (offset, character.length));
		used += character.width;
		offset += character.length;
	}
	if (!line.empty ()) lines.push_back (line);
	if (lines.empty ()) lines.emplace_back ();
	return lines;
}

std::string HumanBytes (uint64_t value)
{
	static constexpr std::array<const char *, 6> units = { "B", "KiB", "MiB", "GiB", "TiB", "PiB" };
	double amount = static_cast<double> (value);
	size_t unit = 0;
	while (amount >= 1024.0 && unit + 1 < units.size ())
	{
		amount /= 1024.0;
		++unit;
	}
	char buffer[64];
	snprintf (buffer, sizeof (buffer), "%.2f %s", amount, units[unit]);
	return buffer;
}

std::string HumanRate (uint64_t bytesPerSecond)
{
	return HumanBytes (bytesPerSecond) + "/s";
}

std::string HumanRateShort (uint64_t bytesPerSecond)
{
	static constexpr std::array<const char *, 6> units = { "B/s", "K/s", "M/s", "G/s", "T/s", "P/s" };
	double amount = static_cast<double> (bytesPerSecond);
	size_t unit = 0;
	while (amount >= 1024.0 && unit + 1 < units.size ())
	{
		amount /= 1024.0;
		++unit;
	}
	char buffer[32];
	if (amount >= 100.0)
		snprintf (buffer, sizeof (buffer), "%.0f%s", amount, units[unit]);
	else if (amount >= 10.0)
		snprintf (buffer, sizeof (buffer), "%.1f%s", amount, units[unit]);
	else
		snprintf (buffer, sizeof (buffer), "%.2f%s", amount, units[unit]);
	return buffer;
}

std::string HumanDuration (uint64_t seconds)
{
	uint64_t days = seconds / 86400;
	uint64_t hours = (seconds % 86400) / 3600;
	uint64_t minutes = (seconds % 3600) / 60;
	uint64_t secs = seconds % 60;
	if (days)
		return i2p::i18n::tr (
			"%llud %02lluh", static_cast<unsigned long long> (days), static_cast<unsigned long long> (hours));
	else if (hours)
		return i2p::i18n::tr (
			"%lluh %02llum", static_cast<unsigned long long> (hours), static_cast<unsigned long long> (minutes));
	else if (minutes)
		return i2p::i18n::tr (
			"%llum %02llus", static_cast<unsigned long long> (minutes), static_cast<unsigned long long> (secs));
	else
		return i2p::i18n::tr ("%llus", static_cast<unsigned long long> (secs));
}

std::string HumanUptime (long seconds)
{
	if (seconds < 0) seconds = 0;
	const long days = seconds / 86400;
	const long hours = (seconds % 86400) / 3600;
	const long minutes = (seconds % 3600) / 60;
	const long secs = seconds % 60;
	char buffer[64];
	if (days)
		return i2p::i18n::tr ("%ldd %02ld:%02ld:%02ld", days, hours, minutes, secs);
	else
		snprintf (buffer, sizeof (buffer), "%02ld:%02ld:%02ld", hours, minutes, secs);
	return buffer;
}

std::string Timestamp (long epoch)
{
	std::time_t time = static_cast<std::time_t> (epoch);
	std::tm tm { };
#ifdef _WIN32
	if (localtime_s (&tm, &time) != 0) return "--:--:--";
#else
	if (!localtime_r (&time, &tm)) return "--:--:--";
#endif
	char buffer[16];
	if (!strftime (buffer, sizeof (buffer), "%H:%M:%S", &tm)) return "--:--:--";
	return buffer;
}

std::string Timestamp64 (uint64_t epoch)
{
	if (!epoch || epoch > static_cast<uint64_t> (LONG_MAX)) return "--:--:--";
	return Timestamp (static_cast<long> (epoch));
}

std::string TimestampAged (uint64_t epoch)
{
	if (!epoch || epoch > static_cast<uint64_t> (LONG_MAX)) return "--";
	const std::time_t value = static_cast<std::time_t> (epoch);
	std::tm when { }, now { };
#ifdef _WIN32
	if (localtime_s (&when, &value) != 0) return "--";
	const std::time_t current = std::time (nullptr);
	if (localtime_s (&now, &current) != 0) return "--";
#else
	if (!localtime_r (&value, &when)) return "--";
	const std::time_t current = std::time (nullptr);
	if (!localtime_r (&current, &now)) return "--";
#endif
	char buffer[24];
	const char * format = when.tm_year == now.tm_year && when.tm_yday == now.tm_yday ? "%H:%M:%S" : "%m-%d %H:%M";
	if (!strftime (buffer, sizeof (buffer), format, &when)) return "--";
	return buffer;
}

std::string_view LevelName (int level)
{
	switch (level)
	{
	case eLogCritical: return i2p::i18n::tr ("Critical");
	case eLogError: return i2p::i18n::tr ("Error");
	case eLogWarning: return i2p::i18n::tr ("Warning");
	case eLogInfo: return i2p::i18n::tr ("Info");
	case eLogDebug: return i2p::i18n::tr ("Debug");
	default: return i2p::i18n::tr ("None");
	}
}

std::string_view DaemonLogLevelName (int level)
{
	switch (level)
	{
	case eLogNone: return "none";
	case eLogCritical: return "critical";
	case eLogError: return "error";
	case eLogWarning: return "warn";
	case eLogInfo: return "info";
	case eLogDebug: return "debug";
	default: return "unknown";
	}
}

int LevelAttribute (const Theme & theme, int level)
{
	switch (level)
	{
	case eLogCritical: return theme.Attributes (ThemeRole::LogCritical);
	case eLogError: return theme.Attributes (ThemeRole::LogError);
	case eLogWarning: return theme.Attributes (ThemeRole::LogWarning);
	case eLogDebug: return theme.Attributes (ThemeRole::LogDebug);
	case eLogInfo: return theme.Attributes (ThemeRole::LogInfo);
	default: return terminal::ATTR_NORMAL;
	}
}

// Parse `name=value` lines from one bounded daemon response. At most
// 8192 lines are inspected; lines without a non-empty key and names
// longer than MAX_FIELD_NAME are ignored, values are unescaped and
// truncated at a UTF-8 boundary to 8192 bytes, and a repeated key
// keeps its last value.
std::map<std::string, std::string> ParseFieldMap (const std::string & payload)
{
	std::map<std::string, std::string> fields;
	size_t count = 0;
	for (auto line : Split (payload, '\n'))
	{
		if (line.empty ()) continue;
		if (++count > 8192) break;
		auto equals = line.find ('=');
		if (equals == std::string_view::npos || equals == 0) continue;
		auto name = line.substr (0, equals);
		if (name.size () > i2p::tui::MAX_FIELD_NAME) continue;
		fields[std::string (name)] = BoundUtf8 (i2p::tui::UnescapeValue (line.substr (equals + 1)), 8192);
	}
	return fields;
}

const std::string & MapValue (const std::map<std::string, std::string> & fields, std::string_view name)
{
	static const std::string empty;
	auto it = fields.find (std::string (name));
	return it == fields.end () ? empty : it->second;
}

/// One service-owned page. Rendered sorting and filtering are local
/// to it. Only the daemon can advance the absolute index.
struct TorrentPageCursor
{
	uint64_t offset = 0, count = 0, total = 0, revision = 0, next = 0;

	void Read (const std::map<std::string, std::string> & fields)
	{
		offset = ToU64 (MapValue (fields, "page.offset"));
		count = ToU64 (MapValue (fields, "page.count"));
		total = ToU64 (MapValue (fields, "page.total"));
		revision = ToU64 (MapValue (fields, "page.revision"));
		next = ToU64 (MapValue (fields, "page.next"));
	}

	bool Move (bool forward)
	{
		const auto target = i2p::tui::NextTorrentPage (forward, revision, offset, count, total, next);
		if (!target) return false;
		offset = *target;
		next = 0;
		count = 0;
		return true;
	}

	std::string Request (int tunnel, int id, std::string_view section) const
	{
		return "TORRENT-PAGE " + std::to_string (tunnel) + " " + std::to_string (id) + " " + std::string (section) + " "
			+ std::to_string (offset) + " 16 " + std::to_string (revision);
	}

	std::string Range () const
	{
		return std::to_string (offset + (count ? 1 : 0)) + "-" + std::to_string (offset + count) + "/"
			+ std::to_string (total);
	}
};

bool SplitIndexedKey (std::string_view key, std::string_view prefix, long & index, std::string_view & field)
{
	if (!key.starts_with (prefix)) return false;
	auto rest = key.substr (prefix.size ());
	auto dot = rest.find ('.');
	if (dot == std::string_view::npos || dot == 0) return false;
	auto digits = rest.substr (0, dot);
	if (digits.size () > 9) return false;
	long value = 0;
	for (char ch : digits)
	{
		if (ch < '0' || ch > '9') return false;
		value = value * 10 + (ch - '0');
		if (value > INT_MAX) return false;
	}
	index = value;
	field = rest.substr (dot + 1);
	return !field.empty ();
}

void AssignTorrentField (TorrentRow & row, std::string_view field, const std::string & value)
{
	if (field == "id")
		row.id = ToInt (value, -1);
	else if (field == "name")
		row.name = BoundUtf8 (value, 4096);
	else if (field == "status")
		row.status = BoundUtf8 (value, 128);
	else if (field == "error")
		row.error = BoundUtf8 (value, 2048);
	else if (field == "hash")
		row.hash = BoundUtf8 (value, 256);
	else if (field == "magnet")
		row.magnet = BoundUtf8 (value, 2048);
	else if (field == "comment")
		row.metaComment = BoundUtf8 (value, 4096);
	else if (field == "createdBy")
		row.createdBy = BoundUtf8 (value, 1024);
	else if (field == "total")
		row.total = ToU64 (value);
	else if (field == "wanted")
		row.wanted = ToU64 (value);
	else if (field == "have")
		row.have = ToU64 (value);
	else if (field == "private")
		row.privateTorrent = value == "1";
	else if (field == "swarmSeed")
		row.swarmSeed = i2p::tui::ParseBooleanField (value);
	else if (field == "trackerRevision")
		row.trackerRevision = ToU64 (value);
	else if (field == "lastTrackerEdit")
		row.trackerEdited = ToU64 (value) != 0;
	else if (field == "trackerPending")
		row.trackerPending = value == "1";
	else if (field == "trackerError")
		row.trackerError = value == "1";
	else if (field == "checkJob")
		row.checkJob = ToU64 (value);
	else if (field == "checkTotal")
		row.checkTotal = ToU64 (value);
	else if (field == "checkDone")
		row.checkDone = ToU64 (value);
	else if (field == "checkInvalid")
		row.checkInvalid = ToU64 (value);
	else if (field == "checkErrors")
		row.checkErrors = ToU64 (value);
	else if (field == "checkActive")
		row.checkActive = value == "1";
	else if (field == "metadataUploaded")
		row.metadataUploaded = ToU64 (value);
	else if (field == "metadataRejected")
		row.metadataRejected = ToU64 (value);
	else if (field == "effectivePeers")
		row.effectivePeers = ToInt (value);
	else if (field == "policyRevision")
		row.policyRevision = ToU64 (value);
	else if (field == "uploadedHistory")
		row.uploadedHistory = ToU64 (value);
	else if (field == "activityHour")
		row.activityHour = ToU64 (value);
	else if (field == "addedHour")
		row.addedHour = ToU64 (value);
	else if (field == "completedHour")
		row.completedHour = ToU64 (value);
	else if (field == "webHost")
		row.webHost = SanitizeText (value);
	else if (field == "webEnabled")
		row.webEnabled = value == "1";
	else if (field == "webActive")
		row.webActive = value == "1";
	else if (field == "inOrder")
		row.inOrder = value == "1";
	else if (field == "historyEnabled")
		row.historyEnabled = value == "1";
	else if (field == "settingsPending")
		row.settingsPending = value == "1";
	else if (field == "settingsError")
		row.settingsError = value == "1";
	else if (field == "downloaded")
		row.downloaded = ToU64 (value);
	else if (field == "uploaded")
		row.uploaded = ToU64 (value);
	else if (field == "downRate")
		row.downRate = ToU64 (value);
	else if (field == "upRate")
		row.upRate = ToU64 (value);
	else if (field == "peers")
		row.peers = ToInt (value);
	else if (field == "seeders")
		row.seeders = ToInt (value);
	else if (field == "leechers")
		row.leechers = ToInt (value);
	else if (field == "percent")
		row.percent = ToDouble (value, row.percent);
	else if (field == "eta")
	{
		auto eta = ToU64 (value);
		if (eta)
			row.eta = eta;
		else
			row.eta.reset ();
	}
}

void FinalizeTorrent (TorrentRow & row)
{
	if (row.id < 0) row.id = -1;
	if (row.status.empty ()) row.status = "unknown";
	if (row.percent < 0.0)
	{
		const auto basis = row.wanted ? row.wanted : row.total;
		if (basis)
			row.percent = 100.0 * static_cast<double> (row.have) / static_cast<double> (basis);
		else
			row.percent = 0.0;
	}
	if (row.percent < 0.0) row.percent = 0.0;
	if (row.percent > 100.0) row.percent = 100.0;
	if (row.eta && !*row.eta) row.eta.reset ();
}

/// @brief Rebuild torrent rows from a flat
/// `torrent.&lt;index&gt;.&lt;field&gt;` snapshot.
/// The daemon replies with one key per field, not with records, so
/// decoding is a fold over an ordered map: unknown prefixes and unknown
/// fields are ignored (forward compatibility with a newer daemon), rows
/// without an id are dropped and a duplicated id keeps its first
/// appearance. The 1000-row cap and the per-field length bounds are the
/// client-side counterpart of the request limit, so a hostile or buggy
/// sender cannot grow the model without bound.
/// @return At most 1000 rows, each finalized with derived percent/eta.
std::vector<TorrentRow> BuildTorrentRows (const std::map<std::string, std::string> & fields)
{
	std::map<long, TorrentRow> rows;
	for (const auto & [key, value] : fields)
	{
		long index = 0;
		std::string_view field;
		if (!SplitIndexedKey (key, "torrent.", index, field)) continue;
		auto it = rows.find (index);
		if (it == rows.end ())
		{
			if (rows.size () >= 1000) continue;
			it = rows.emplace (index, TorrentRow { }).first;
		}
		AssignTorrentField (it->second, field, value);
	}

	std::vector<TorrentRow> result;
	std::set<int> seen;
	for (auto & [index, row] : rows)
	{
		(void)index;
		if (row.id < 0) continue;
		if (!seen.insert (row.id).second) continue;
		FinalizeTorrent (row);
		result.push_back (std::move (row));
		if (result.size () >= 1000) break;
	}
	return result;
}

// Build one torrent detail snapshot from `detail.*`, `file.*`,
// `peer.*`, `tracker.*` and `comments.*`/`comment.*` fields. Lists are
// capped at 500 files, peers and trackers and 2048 comment entries;
// unknown keys and malformed fields fall back to defaults, `fallbackId`
// is used only when the response has no valid id, and `loaded` tracks
// whether any field arrived.
TorrentDetail BuildTorrentDetail (const std::map<std::string, std::string> & fields, int fallbackId)
{
	TorrentDetail detail;
	detail.info.id = -1;
	detail.info.percent = -1.0;
	std::map<long, TorrentFileRow> files;
	std::map<long, TorrentPeerRow> peers;
	std::map<long, TorrentTrackerRow> trackers;

	for (const auto & [key, value] : fields)
	{
		if (key.starts_with ("comments.") || key.starts_with ("comment."))
		{
			if (detail.comments.size () < 2048) detail.comments.emplace (key, BoundUtf8 (value, 4096));
			continue;
		}
		if (key.starts_with ("detail."))
		{
			AssignTorrentField (detail.info, std::string_view (key).substr (7), value);
			continue;
		}

		long index = 0;
		std::string_view field;
		if (SplitIndexedKey (key, "file.", index, field))
		{
			auto it = files.find (index);
			if (it == files.end ())
			{
				if (files.size () >= 500) continue;
				it = files.emplace (index, TorrentFileRow { }).first;
				it->second.index = index;
			}
			auto & file = it->second;
			if (field == "index")
				file.index = ToInt (value);
			else if (field == "name")
				file.name = BoundUtf8 (value, 2048);
			else if (field == "length")
				file.length = ToU64 (value);
			else if (field == "completed")
				file.completed = ToU64 (value);
			else if (field == "priority")
				file.priority = std::clamp (ToInt (value), 0, 2);
		}
		else if (SplitIndexedKey (key, "peer.", index, field))
		{
			auto it = peers.find (index);
			if (it == peers.end ())
			{
				if (peers.size () >= 500) continue;
				it = peers.emplace (index, TorrentPeerRow { }).first;
			}
			auto & peer = it->second;
			if (field == "ident")
				peer.ident = BoundUtf8 (value, 512);
			else if (field == "client")
				peer.client = BoundUtf8 (value, 128);
			else if (field == "flags")
				peer.flags = BoundUtf8 (value, 64);
			else if (field == "progress")
				peer.progress = ToDouble (value);
			else if (field == "downRate")
				peer.downRate = ToU64 (value);
			else if (field == "upRate")
				peer.upRate = ToU64 (value);
		}
		else if (SplitIndexedKey (key, "tracker.", index, field))
		{
			auto it = trackers.find (index);
			if (it == trackers.end ())
			{
				if (trackers.size () >= 500) continue;
				it = trackers.emplace (index, TorrentTrackerRow { }).first;
			}
			auto & tracker = it->second;
			if (field == "announce")
				tracker.announce = BoundUtf8 (value, 2048);
			else if (field == "tier")
				tracker.tier = ToInt (value);
			else if (field == "slot")
				tracker.slot = ToInt (value);
			else if (field == "primary")
				tracker.primary = value == "1";
			else if (field == "shareable")
				tracker.shareable = value == "1";
			else if (field == "peers")
				tracker.peers = ToInt (value);
			else if (field == "seeders")
				tracker.seeders = ToInt (value);
			else if (field == "leechers")
				tracker.leechers = ToInt (value);
			else if (field == "lastResult")
				tracker.lastResult = BoundUtf8 (value, 512);
			else if (field == "lastAnnounce")
				tracker.lastAnnounce = ToU64 (value);
			else if (field == "nextAnnounce")
				tracker.nextAnnounce = ToU64 (value);
		}
	}

	if (detail.info.id < 0) detail.info.id = fallbackId;
	if (detail.info.id < 0) detail.info.id = 0;
	FinalizeTorrent (detail.info);
	detail.loaded = !fields.empty ();
	for (auto & [index, file] : files)
	{
		(void)index;
		detail.files.push_back (std::move (file));
		if (detail.files.size () >= 500) break;
	}
	for (auto & [index, peer] : peers)
	{
		(void)index;
		detail.peers.push_back (std::move (peer));
		if (detail.peers.size () >= 500) break;
	}
	for (auto & [index, tracker] : trackers)
	{
		(void)index;
		detail.trackers.push_back (std::move (tracker));
		if (detail.trackers.size () >= 500) break;
	}
	return detail;
}

/// @brief Choose torrent table columns that fit the available width.
///
/// Columns are shed from the least important to the most important
/// (error text, ratio, upload, size, download, peers) until the name
/// column has at least 12 cells, with a hard floor of 4. The order is
/// fixed so resizing never reorders the table. Columns that remain
/// visible keep their positions.
///
/// @param width Total row width available to the table.
/// @return Name-column width and flags selecting visible columns.
TorrentLayout ComputeTorrentLayout (int width)
{
	TorrentLayout layout;
	layout.showSize = width >= 60;
	layout.showDown = width >= 52;
	layout.showUp = width >= 70;
	layout.showPeers = width >= 64;
	layout.showRatio = width >= 84;
	layout.showError = width >= 96;

	auto calculate = [&] ()
	{
		int fixed = TORRENT_STATUS_COLS + TORRENT_PROGRESS_COLS;
		if (layout.showSize) fixed += TORRENT_SIZE_COLS;
		if (layout.showDown) fixed += TORRENT_DOWN_COLS;
		if (layout.showUp) fixed += TORRENT_UP_COLS;
		if (layout.showPeers) fixed += TORRENT_PEERS_COLS;
		if (layout.showRatio) fixed += TORRENT_RATIO_COLS;
		if (layout.showError) fixed += TORRENT_ERROR_COLS;
		layout.name = width - 2 - fixed;
	};
	calculate ();

	while (layout.name < 12)
	{
		if (layout.showError)
			layout.showError = false;
		else if (layout.showRatio)
			layout.showRatio = false;
		else if (layout.showUp)
			layout.showUp = false;
		else if (layout.showSize)
			layout.showSize = false;
		else if (layout.showDown)
			layout.showDown = false;
		else if (layout.showPeers)
			layout.showPeers = false;
		else
			break;
		calculate ();
	}
	if (layout.name < 4) layout.name = 4;
	return layout;
}

std::string SortName (TorrentSort sort)
{
	switch (sort)
	{
	case TorrentSort::Name: return "name";
	case TorrentSort::Status: return "status";
	case TorrentSort::Progress: return "progress";
	case TorrentSort::Down: return "down";
	case TorrentSort::Up: return "up";
	case TorrentSort::Peers: return "peers";
	case TorrentSort::Size: return "size";
	case TorrentSort::Ratio: return "ratio";
	case TorrentSort::ID: return "id";
	}
	return "name";
}

// Classified run state of one torrent snapshot row.
//
// The status is an English wire token, never a translated string, so it
// is matched exactly instead of by substring: "verifying" contains no
// "start"/"download"/"seed" previously fell through to RESUME, while
// "queued-seed" matched "seed" and was treated as already running.
enum class TorrentRunState
{
	Running, // downloading, seeding, verifying
	Queued, // queued, queued-verify, queued-seed
	Stopped, // stopped
	Unknown // documented token "unknown", or a token this build does not know
};

TorrentRunState ClassifyTorrentStatus (std::string_view status)
{
	// Closed table over the tokens owned by TorrentStatusToken()
	// (libi2pd_client/Torrents.h). Keep the two in step: a new token added
	// there must be classified here, and an unknown token must never be
	// guessed from a prefix or substring.
	struct Entry
	{
		std::string_view token;
		TorrentRunState state;
	};
	static constexpr Entry entries[] = {
		{ "downloading", TorrentRunState::Running },
		{ "seeding", TorrentRunState::Running },
		{ "verifying", TorrentRunState::Running },
		{ "queued", TorrentRunState::Queued },
		{ "queued-verify", TorrentRunState::Queued },
		{ "queued-seed", TorrentRunState::Queued },
		{ "stopped", TorrentRunState::Stopped },
		{ "unknown", TorrentRunState::Unknown },
	};
	for (const auto & entry : entries)
		if (entry.token == status) return entry.state;
	return TorrentRunState::Unknown;
}

// Torrent status is an English wire token shared with Android. The
// protocol value itself never changes; only the table/detail rendering
// is localized.
std::string_view TorrentStatusText (std::string_view status)
{
	if (status == "downloading") return i2p::i18n::tr ("downloading");
	if (status == "seeding") return i2p::i18n::tr ("seeding");
	if (status == "verifying") return i2p::i18n::tr ("verifying");
	if (status == "queued") return i2p::i18n::tr ("queued");
	if (status == "queued-verify") return i2p::i18n::tr ("queued for verification");
	if (status == "queued-seed") return i2p::i18n::tr ("queued to seed");
	if (status == "stopped") return i2p::i18n::tr ("stopped");
	if (status == "unknown") return i2p::i18n::tr ("unknown");
	return status;
}

// Wire tokens are stable identifiers. Translate this closed display
// vocabulary only, never arbitrary peer labels, config values or names.
std::string_view TorrentErrorText (std::string_view error)
{
	if (error == "Malformed metaInfo") return i2p::i18n::tr ("Malformed metaInfo");
	if (error == "Torrent storage location unavailable") return i2p::i18n::tr ("Torrent storage location unavailable");
	if (error == "Non-supported version") return i2p::i18n::tr ("Non-supported version");
	if (error == "Filesystem error") return i2p::i18n::tr ("Filesystem error");
	if (error == "Random source failure") return i2p::i18n::tr ("Random source failure");
	return error;
}

// The option parser has already discarded unrecognized values. Keep
// configuration errors useful without copying a private directory.
std::string LocalClientErrorText (std::string_view error)
{
	auto leaf = [] (std::string_view path)
	{
		const auto end = path.find_last_of ("/\\");
		if (end != path.npos) path.remove_prefix (end + 1);
		return terminal::text::DiagnosticLine (path);
	};
	if (error == "Invalid dashboard order") return std::string (i2p::i18n::tr ("Invalid dashboard order"));
	if (error == "Choose one console operation") return std::string (i2p::i18n::tr ("Choose one console operation"));
	if (error == "Invalid console operation. See --help.")
		return std::string (i2p::i18n::tr ("Invalid console operation. See --help."));
	if (error == "Choose default, vi or emacs") return std::string (i2p::i18n::tr ("Choose default, vi or emacs"));
	if (error == "Unknown theme. See --help for choices.")
		return std::string (i2p::i18n::tr ("Unknown theme. See --help for choices."));
	if (error == "--lang requires a language") return std::string (i2p::i18n::tr ("--lang requires a language"));
	if (error == "--socket requires a path" || error == "--socket requires an endpoint")
		return std::string (i2p::i18n::tr ("--socket requires a path"));
	if (error == "--datadir requires a path") return std::string (i2p::i18n::tr ("--datadir requires a path"));
	if (error == "--conf requires a path") return std::string (i2p::i18n::tr ("--conf requires a path"));
	if (error.starts_with ("unknown option: "))
		return i2p::i18n::tr ("Unknown option: %s", std::string (error.substr (16)).c_str ());
	if (error.starts_with ("can't open "))
		return i2p::i18n::tr ("Cannot open configuration file: %s", leaf (error.substr (11)).c_str ());
	if (error.starts_with ("can't read "))
		return i2p::i18n::tr ("Cannot read configuration file: %s", leaf (error.substr (11)).c_str ());
	return std::string (error);
}

std::string_view TunnelStateText (std::string_view state)
{
	if (state == "established") return i2p::i18n::tr ("established");
	if (state == "pending") return i2p::i18n::tr ("pending");
	if (state == "build-reply") return i2p::i18n::tr ("build reply received");
	if (state == "build-failed") return i2p::i18n::tr ("build failed");
	if (state == "test-failed") return i2p::i18n::tr ("test failed");
	if (state == "failed") return i2p::i18n::tr ("failed");
	if (state == "expiring") return i2p::i18n::tr ("expiring");
	if (state == "unknown") return i2p::i18n::tr ("unknown");
	return state;
}

std::string_view TunnelDirectionText (std::string_view direction)
{
	if (direction == "in") return i2p::i18n::tr ("in");
	if (direction == "out") return i2p::i18n::tr ("out");
	if (direction == "transit") return i2p::i18n::tr ("transit");
	return direction;
}

std::string_view RouterStatusText (std::string_view status)
{
	if (status == "OK") return i2p::i18n::tr ("OK");
	if (status == "Firewalled") return i2p::i18n::tr ("Firewalled");
	if (status == "Unknown") return i2p::i18n::tr ("Unknown");
	if (status == "Proxy") return i2p::i18n::tr ("Proxy");
	// Mesh and Stan are router mode identifiers, not free-form labels.
	return status;
}

std::string_view RouterErrorText (std::string_view error)
{
	if (error == "none") return i2p::i18n::tr ("none");
	if (error == "clock-skew") return i2p::i18n::tr ("Clock skew");
	if (error == "offline") return i2p::i18n::tr ("Offline");
	if (error == "symmetric-nat") return i2p::i18n::tr ("Symmetric NAT");
	if (error == "full-cone-nat") return i2p::i18n::tr ("Full cone NAT");
	if (error == "no-descriptors") return i2p::i18n::tr ("File descriptor limit reached");
	if (error == "unknown") return i2p::i18n::tr ("unknown");
	return error;
}

std::string_view LogLevelText (std::string_view level)
{
	if (level == "none") return LevelName (eLogNone);
	if (level == "critical") return LevelName (eLogCritical);
	if (level == "error") return LevelName (eLogError);
	if (level == "warn") return LevelName (eLogWarning);
	if (level == "info") return LevelName (eLogInfo);
	if (level == "debug") return LevelName (eLogDebug);
	return level;
}

std::string RatioText (const TorrentRow & torrent)
{
	double ratio
		= torrent.downloaded ? static_cast<double> (torrent.uploaded) / static_cast<double> (torrent.downloaded) : 0.0;
	char buffer[32];
	snprintf (buffer, sizeof (buffer), "%.2f", ratio);
	return buffer;
}

std::string RatioEtaText (const TorrentRow & torrent)
{
	std::string text = RatioText (torrent);
	if (torrent.percent >= 99.95)
		text += " done";
	else if (torrent.eta)
		text += " " + HumanDuration (*torrent.eta);
	return text;
}

/// @brief Interactive console: snapshots, rendering and input dispatch.
///
/// App owns every piece of console state for the process lifetime. The
/// data model is a set of immutable snapshots fetched from the daemon
/// over the local TUI IPC channel (see TuiClient.h): each `Parse*`
/// method only replaces the rows of one panel, and no drawing code ever
/// talks to the daemon. Draw only reads the model; the event loop is
/// the single writer, so the presentation layer needs no locks.
///
/// Pacing: one iteration of Run draws the dirty screen, issues the
/// snapshot requests that are due for the current tab, then blocks in
/// ReadKey for at most 200 ms. Per-snapshot deadlines keep the IPC load
/// bounded, and a slow or absent daemon is represented as an error
/// string plus `[stale]` panels rather than a blocked UI.
///
/// Presentation is platform-neutral: all output goes through the
/// `terminal::` boundary (ncursesw on POSIX, VT sequences over the
/// Win32 console on Windows) and all measurement goes through the UTF-8
/// helpers below, never through byte counts.
class App
{
public:
	/// @brief Bind the console to parsed options and a prepared theme.
	/// @param options Resolved client options; the socket path must
	/// already be absolute.
	/// @param theme Colour-discovery owner; must outlive this object.
	explicit App (i2p::tui::ClientOptions options, Theme & theme)
		: m_Options (std::move (options))
		, m_Client (m_Options.socketPath)
		, m_Channel (m_Client)
		, m_Theme (theme)
	{
		m_NextConnect = std::chrono::steady_clock::now ();
		m_NextRefresh = m_NextConnect;
		m_NextTabRefresh = m_NextConnect;
		m_NextLogs = m_NextConnect;
		m_NextNetDbList = m_NextConnect;
		m_NextBanStatus = m_NextConnect;
		m_NextBlocklist = m_NextConnect;
		m_NextSybil = m_NextConnect;
		m_NextDestinationsAux = m_NextConnect;
		m_NextRuntimeServices = m_NextConnect;
		m_NextTorrentTunnels = m_NextConnect;
		m_NextTorrentList = m_NextConnect;
		m_NextTorrentSession = m_NextConnect;
		m_NextTorrentDht = m_NextConnect;
		m_NextTorrentDetail = m_NextConnect;
	}

	int Run ();

private:
	void ConnectIfNeeded ();
	void Connected ();
	using Consumer = std::function<void (const std::string &)>;
	void Snapshot (std::string command, Consumer consumer, bool report = true);
	bool Collect (bool discard = false);
	bool Receive (Channel::Reply response, std::string & payload, bool reportRemoteError);
	void ResetForReconnect ();
	void SelectTab (Tab tab);
	void RefreshSoon ();
	void Refresh ();
	enum class RequestMode { Report, Quiet, Write };
	bool Request (std::string_view command, std::string & payload, RequestMode mode = RequestMode::Report);
	void ParseState (const std::string & payload);
	void ParseNetDb (const std::string & payload);
	void ParseNetDbRouters (const std::string & payload);
	void ParseNetDbLeaseSets (const std::string & payload);
	void ParseConfig (const std::string & payload);
	void ParsePeers (const std::string & payload);
	void ParseConnections (const std::string & payload);
	void ParseTunnels (const std::string & payload);
	void ParseDestinations (const std::string & payload);
	void ParseServices (const std::string & payload);
	void ReadPools (size_t offset);
	void ParseAddressBook (const std::string & payload);
	void ParseBlockedAddresses (const std::string & payload);
	void ParseSubscriptions (const std::string & payload);
	void ParseBlocklist (const std::string & payload);
	void ParseSybil (const std::string & payload);
	void ParseLogs (const std::string & payload);
	const std::string & Field (std::string_view name) const;

	void RefreshTorrents (std::chrono::steady_clock::time_point now, i2p::tui::SnapshotSource due);
	void ParseTorrentTunnels (const std::string & payload);
	void ParseTorrents (const std::string & payload);
	void ParseTorrentSession (const std::string & payload);
	void ParseTorrentDht (const std::string & payload);
	void ParseTorrentDetail (const std::string & payload, bool commentResponse);
	CommandDisposition ParseCommandResult (
		const std::string & payload, std::string_view expectedTunnel, std::string_view adminRequest);
	std::string AdminOutcomeText (std::string_view outcome);
	CommandDisposition SendAdminCommand (std::string_view command);
	void BeginTransitPrompt ();
	void BeginOnlinePrompt ();
	void CycleDaemonLogLevel ();
	void BeginReseedPrompt ();
	void BeginReloadTunnelsPrompt ();
	void ReadTunnelReport ();
	void EditProfile (PromptKind kind, const std::string & input);
	void BeginShutdownPrompt (bool immediate);
	void BeginBandwidthPrompt ();
	void EditPlan ();
	void BeginSharePrompt ();
	void BeginTunnelServicePrompt (bool start);
	struct AddressReviewItem
	{
		std::string description, accept, decline, name, label;
	};
	struct AddressConflictRow
	{
		std::string name, offered, current, offeredSource, currentSource;
	};
	std::string m_NoteCommand, m_PrivateRevision, m_PrivateChange;
	std::vector<AddressReviewItem> m_Reviews;
	std::vector<AddressConflictRow> m_Conflicts;
	size_t m_ReviewIndex = 0;
	size_t m_ConflictIndex = 0;
	uint64_t m_ConflictRevision = 0;
	bool m_ConflictTruncated = false;
	bool m_ConflictPendingAdopt = false;
	uint64_t m_ConflictPendingRevision = 0;
	std::string m_ConflictPendingName, m_ConflictPendingOffered;
	std::string m_ReviewPreview;
	std::string m_HostsTicket, m_HostsFilter;
	int m_HostsBytes = 0;
	bool m_HostsExport = false;
	bool PreviewHosts (const std::string & input, bool exporting);
	bool SaveHosts (const std::string & name);
	void DropHosts ();
	void ReviewAddresses (std::string name);
	void PromptReview ();
	void ClearConflictState ();
	bool LoadConflicts ();
	void OpenConflicts ();
	void PromptConflictReview ();
	void PrepareConflictResolution (bool adopt);
	void AskAddressReplace (std::string name, std::string destination);
	const TunnelServiceRow * SelectedTunnelService () const;
	void EnsureServiceSelectionVisible (int visible);
	void SendTorrentCommand (std::string_view command);
	void ScheduleTorrentRefresh (bool includeTunnels);
	void ResetTorrentAuxState ();
	void RestartTorrentList ();
	void RebuildTorrentView (int preferredId);
	int CurrentSelectedId () const;
	const TorrentRow * SelectedTorrent () const;
	const TorrentTunnelRow * ActiveTunnel () const;
	bool RequireTorrentTunnel ();
	void SetStatus (std::string message, bool error);
	// Only source literals are looked up. Composed daemon/user text is
	// already localized at its owner and must never become a catalog key.
	template <size_t N> void SetStatus (const char (&message)[N], bool error)
	{
		auto localized = std::string (i2p::i18n::tr (std::string_view (message, N - 1)));
		// Record only closed, source-owned labels. Never retain a
		// composed string containing an identity, path or remote error.
		auto notice = (error ? "! " : "> ") + localized;
		if (m_Notices.empty () || m_Notices.front () != notice) m_Notices.push_front (std::move (notice));
		if (m_Notices.size () > 24) m_Notices.pop_back ();
		SetStatus (std::move (localized), error);
	}
	void EnterTorrentDetails ();
	void ChooseDetail (TorrentDetailTab tab);
	void LeaveTorrentDetails ();
	void PageTorrentComments (int direction);
	bool TerminalTooSmall () const;
	void BeginPrompt (PromptKind kind, std::string_view label, std::string initial = { });
	template <size_t N> void BeginPrompt (PromptKind kind, const char (&label)[N], std::string initial = { })
	{
		BeginPrompt (kind, std::string (i2p::i18n::tr (std::string_view (label, N - 1))), std::move (initial));
	}
	bool HandlePromptKey (int key);
	void CapturePromptContext ();
	std::string ServiceBatchCommand () const;
	void ApplyServiceBatch ();
	void CommitPrompt ();
	void CancelPrompt ();
	void ToggleSelected ();
	void ReannounceSelected ();
	void RemoveSelected (bool files);
	void RemoveAllTorrents (bool files);
	void CycleTorrentSort ();
	void ToggleTorrentSortDirection ();
	void CycleTorrentTunnel (int delta);
	void EnsureTorrentSelectionVisible (int visible);
	int TorrentPageRows () const;

	void Draw ();
	void DrawHeader (int width);
	void DrawFooter (int height, int width);
	void DrawStatus (int top, int height, int width);
	void DrawRateHistory (int & row, int top, int height, int width);
	void DrawPeers (int top, int height, int width);
	void DrawPeerRows (int first, int height, int width, const std::vector<PeerRow> & peers);
	void DrawConnections (int top, int height, int width);
	void DrawTunnels (int top, int height, int width);
	bool NetDbOverviewVisible () const;
	void DrawNetDb (int top, int height, int width);
	void DrawConfig (int top, int height, int width);
	void DrawDestinations (int top, int height, int width);
	void DrawServices (int top, int height, int width);
	void DrawIdentityArt (int top, int height, int width);
	bool LoadIdentityArt (
		i2p::tui::IdentityArtSubject subject, std::string_view ticket, const std::string & expectedIdentity);
	void DrawLogs (int top, int height, int width);
	void DrawHelp (int top, int height, int width);
	void DrawTorrentContext (int width);
	void DrawTorrents (int top, int height, int width);
	void DrawTorrentDetails (int top, int height, int width);
	void DrawTorrentStatusLine (int height, int width);
	void BuildDetailGeneral (std::vector<std::string> & lines, const TorrentRow & info, int width) const;
	void BuildDetailFiles (std::vector<std::string> & lines, const TorrentDetail & detail, int width) const;
	void BuildDetailPeers (std::vector<std::string> & lines, const TorrentDetail & detail, int width) const;
	void BuildDetailTrackers (std::vector<std::string> & lines, const TorrentDetail & detail, int width) const;
	void BuildDetailComments (std::vector<std::string> & lines, const TorrentDetail & detail, int width) const;
	void PutLine (int row, std::string_view text, int width, int attributes = 0);

	void HandleKey (int key);
	void Dispatch (int key);
	void Perform (ui::Intent intent);
	void ExpireInput (Clock::time_point now);
	void TogglePrivacy ();
	void ApplyPreferences (bool startup);
	void LoadPreferences (bool startup);
	void MaybeShowWelcome ();
	void MarkWelcomeSeen ();
	bool SavePreferences (bool exportOnly);
	void EditPreference (int direction);
	void OpenOverlay (Overlay overlay, std::string_view value = { });
	void CloseOverlay (bool restore = false);
	void OverlayKey (int key);
	void SubmitCommand ();
	void ShowHelp (ui::Profile profile);
	void DrawBrandPanel (int top, int side, int budget, bool full, bool statement);
	void DrawAboutOverlay (int side, int budget, int width, int height);
	void DrawOverlay ();
	void DrawEditor (const Editor & editor, std::string_view label);
	void DrawWorkspace ();
	void DrawDetails ();
	void DrawPrefix ();
	void DrawTable (int first, int height, int width, std::vector<ui::Row> rows, bool follow = false);
	int Gutter (size_t count) const
	{
		return (m_Prefs.numbers || m_Prefs.relative) ? static_cast<int> (std::to_string (count).size ()) + 3 : 2;
	}
	void SyncSelection ();
	void ToggleRows ();
	void TransferAction (ui::Action action);
	void Pointer (terminal::PointerEvent event);
	ui::Location Capture () const;
	void Navigate (const ui::Location & location, bool record);
	void RequestExit ();
	bool Modal () const;
	bool CanUse (const ui::Command & command) const;
	bool Searching () const { return m_Overlay == Overlay::Search || m_Overlay == Overlay::Filter; }
	bool CommandEntry () const { return m_Overlay == Overlay::Commands || m_Overlay == Overlay::Palette; }
	bool CursorInDetail () const { return m_Tab == Tab::Torrents && m_TorrentDetails; }
	size_t Window () const
	{
		if (CursorInDetail ()) return TAB_NAMES.size () + static_cast<size_t> (m_TorrentDetailTab);
		if (m_Tab == Tab::Logs && m_ShowEvents) return TAB_NAMES.size () + 5;
		if (m_Tab == Tab::Status && m_ShowQueues) return TAB_NAMES.size () + 6;
		if (m_Tab == Tab::NetDb && m_ShowTrust) return TAB_NAMES.size () + (m_ShowAccess ? 8 : 7);
		if (m_Tab == Tab::NetDb && m_NetDbView == NetDbView::LeaseSets) return TAB_NAMES.size () + 9;
		return static_cast<size_t> (m_Tab);
	}
	ui::Table & Current () { return m_Tables[Window ()]; }
	const ui::Table & Current () const { return m_Tables[Window ()]; }
	bool & TargetLost () { return m_Lost[Window ()]; }
	bool TargetLost () const { return m_Lost[Window ()]; }
	void ApplyFilter (std::string_view text)
	{
		if (m_Tab == Tab::Torrents || m_Tab == Tab::Services || m_Tab == Tab::Config)
			Current ().FilterWithTarget (text, TargetLost ());
		else Current ().SetFilter (text);
	}
	ui::KeyContext Context () const;
	Editor::Profile EditorProfile () const;
	std::vector<const ui::Command *> Suggestions () const;
	std::string Shortcut (ui::Action action) const;
	std::string ActionHint (ui::Action action) const;
	std::string ModeLabel () const;
	int Style (ThemeRole role) const { return m_Theme.Attributes (role); }
	void Paint (int row, int x, int width, std::string_view text, ThemeRole role);

private:
	i2p::tui::ClientOptions m_Options;
	i2p::tui::Client m_Client;
	Channel m_Channel;
	Consumer m_Consume;
	bool m_Connecting = false, m_ReportSnapshot = true, m_GlobalSnapshot = false;
	Theme & m_Theme;
	ui::Preferences m_Prefs;
	ui::PreferenceStore m_Store;
	ui::Layout m_Layout;
	ui::Frame m_Frame;
	ui::TerminalOutput m_Output;
	ui::Navigation m_Navigation;
	std::array<ui::Table, TAB_NAMES.size () + 10> m_Tables;
	std::array<int, TAB_NAMES.size ()> m_Scrolls { };
	std::optional<ui::Location> m_Restore;
	int m_TableRow = -1, m_Origin = 0, m_DetailTop = 0, m_DetailMax = 0;
	int m_ChoiceRow = 0, m_ChoiceEnd = 0;
	std::string m_DetailId;
	ui::Split m_Split = ui::Split::None;
	bool m_Zoom = false, m_SideFocus = false, m_Recording = true;
	bool m_Unsaved = false, m_Armed = false, m_MouseActive = false;
	bool m_PrefixShown = false, m_Follow = true, m_ReverseSearch = false;
	Clock::time_point m_HintDeadline { }, m_EditorDeadline { };
	Overlay m_Overlay = Overlay::None;
	Editor m_Command;
	ui::CommandHistory m_History;
	std::deque<std::string> m_SearchHistory, m_Notices;
	ui::Table::Preview m_PreSearch;
	ui::KeyContext m_HelpContext;
	int m_Choice = 0, m_ChoiceTop = 0, m_ChoiceCount = 0, m_Recall = -1;
	std::string m_Register, m_CommandDiagnostic;
	bool m_Chosen = false;
	bool m_SearchFollow = false;
	std::array<bool, TAB_NAMES.size () + 10> m_Lost { };
	bool m_Curtain = false;
	std::string m_AppliedTheme;
	std::string m_InitialLanguage;
	std::string m_SavedPreferences;
	std::vector<std::string> m_Completions;
	size_t m_Completion = 0;
	bool m_TerminalPaste = false;
	bool m_Connected = false;
	std::string m_RestartPrompt, m_AwaitingRestart;
	std::chrono::steady_clock::time_point m_RestartDeadline { };
	// True once a successful snapshot arrived. A disconnected client keeps
	// the last snapshot for reference, but every panel marks it stale
	// instead of presenting cached rows as live.
	bool m_StateLoaded = false, m_PeersLoaded = false, m_TunnelsLoaded = false;
	bool m_DestinationsLoaded = false, m_ServicesLoaded = false, m_LogsLoaded = false;
	std::string m_Error;
	std::chrono::steady_clock::time_point m_NextConnect;
	std::chrono::steady_clock::time_point m_NextRefresh;
	std::chrono::steady_clock::time_point m_NextTabRefresh;
	std::chrono::steady_clock::time_point m_NextLogs;
	std::chrono::steady_clock::time_point m_NextNetDbList;
	std::chrono::steady_clock::time_point m_NextBanStatus;
	std::chrono::steady_clock::time_point m_NextBlocklist;
	std::chrono::steady_clock::time_point m_NextSybil;
	std::chrono::steady_clock::time_point m_NextDestinationsAux;
	std::chrono::steady_clock::time_point m_NextRuntimeServices;
	int m_DestinationsAux = 0;

	Tab m_Tab = Tab::Status;
	std::map<std::string, std::string> m_State;
	std::map<std::string, std::string> m_NetDb;
	std::vector<std::string> m_Blocklist;
	bool m_BlocklistLoaded = false;
	std::string m_SybilState;
	std::vector<std::string> m_SybilRows;
	bool m_SybilLoaded = false;
	bool m_SybilIncludeAll = false;
	int m_NetDbScroll = 0;
	std::string m_WatchedBan, m_BanProgress;
	std::string m_PreviousFamily, m_PendingFamily;
	bool m_SaveFamily = false;
	std::string m_PendingReseed;
	bool m_ShowTrust = false;
	bool m_ShowAccess = false;
	size_t m_AccessIndex = 0;
	std::string m_AccessTicket;
	size_t m_TrustOffset = 0;
	std::map<std::string, std::string> m_Trust;
	NetDbView m_NetDbView = NetDbView::Routers;
	std::string m_DirectoryFilter = "all";
	size_t m_DirectorySignature = 0, m_DirectoryCrypto = 0;
	uint64_t m_DirectoryOffset = 0, m_DirectoryRevision = 0, m_DirectoryTotal = 0;
	bool m_DirectoryPartial = false;
	std::vector<NetDbRouterRow> m_NetDbRouters;
	std::vector<NetDbLeaseSetRow> m_NetDbLeaseSets;
	bool m_NetDbRoutersLoaded = false;
	bool m_NetDbLeaseSetsLoaded = false;
	std::vector<ConfigOptionRow> m_Config;
	int m_ConfigSchema = 0;
	bool m_ConfigReadOnly = true;
	bool m_ConfigLoaded = false;
	size_t m_ConfigSelection = 0;
	std::string m_ConfigKey, m_ConfigProposal, m_ConfigTicket, m_ConfigPreview;
	std::vector<PeerRow> m_Peers;
	std::vector<PeerRow> m_Connections;
	std::vector<TunnelRow> m_Tunnels;
	bool m_PeersTruncated = false, m_ConnectionsTruncated = false, m_TunnelsTruncated = false;
	uint64_t m_PeersTotal = 0, m_ConnectionsTotal = 0, m_TunnelsTotal = 0;
	// Local destinations and each address-book auxiliary keep separate
	// snapshots; DrawDestinations merges them so a fast DESTINATIONS
	// refresh cannot erase a slower subscription or blocked-name page.
	std::vector<DestinationRow> m_LocalDestinations;
	std::vector<std::string> m_AddressBookRows;
	std::vector<std::string> m_BlockedAddresses;
	std::vector<std::string> m_Subscriptions;
	std::vector<ServiceRow> m_Services;
	std::vector<i2p::tui::RuntimeServiceRow> m_RuntimeServices;
	std::vector<TunnelServiceRow> m_TunnelServices;
	struct PoolRow
	{
		std::string ticket, shape;
		bool active, editable;
	};
	std::vector<PoolRow> m_Pools;
	bool m_PoolsOpen = false, m_PoolsMore = false;
	size_t m_PoolOffset = 0, m_PoolSelection = 0;
	std::string m_PoolDraft, m_PoolApply;
	int m_ServiceSelection = 0, m_ServiceOffset = 0, m_ServiceTotal = 0;
	std::vector<TunnelServiceRow> m_ServiceGroup;
	std::string m_GroupAction;
	i2p::tui::ServiceReview m_Review;
	std::string m_ServiceDetail, m_ServiceHeading;
	i2p::tui::IdentityArtView m_IdentityArt;
	std::string m_AgentApply, m_GzipApply;
	std::string m_TLSService, m_TLSName, m_TLSApply;
	size_t m_GroupPosition = 0;
	ui::TunnelReport m_TunnelReport;
	size_t m_TunnelPosition = 0;
	int m_ServiceVisible = 10;
	// Names present in the bounded address-book snapshot, used to decide
	// between the add and replace prompts.
	std::set<std::string> m_AddressBookNames;
	std::deque<LogRow> m_Logs;
	bool m_ShowEvents = false;
	uint64_t m_EventFloor = 0;
	uint64_t m_EventGeneration = 0;
	std::string m_LogFilter;
	std::string m_WindowPreview;
	uint64_t m_LastLogSequence = 0;
	uint64_t m_LastUptime = 0;
	int m_LogLevel = eLogDebug;
	std::string m_DaemonLogLevel = "info";
	std::deque<uint32_t> m_InHistory;
	Clock::time_point m_NextHistorySample { };
	unsigned int m_RatePeriod = 0;
	bool m_ShowQueues = false;
	std::deque<uint32_t> m_OutHistory;
	int m_Scroll = 0;
	bool m_Dirty = true;

	std::vector<TorrentTunnelRow> m_TorrentTunnels;
	int m_TorrentTunnel = -1;
	std::string m_TorrentTunnelName;
	std::string m_RequestedService;
	std::vector<TorrentRow> m_Torrents;
	std::vector<size_t> m_TorrentView;
	int m_TorrentSelection = 0;
	int m_TorrentScroll = 0;
	TorrentSort m_TorrentSort = TorrentSort::Name;
	bool m_TorrentSortDescending = false;
	std::string m_TorrentFilter;
	ui::TransferMarks m_Marked;
	std::string m_PendingBatch;
	std::vector<std::pair<int, std::string>> m_BatchReport;
	size_t m_ReportOffset = 0;
	uint64_t m_ListCursor = 0;
	i2p::util::NetworkPlan m_ActivePlan, m_StoredPlan, m_DraftPlan;
	std::optional<i2p::util::NetworkPlan> m_PreviousPlan;
	size_t m_PlanIndex = 0;
	bool m_Guide = false;
	std::string m_ObservedRates;
	std::string m_PlanPreview;
	bool m_TorrentsLoaded = false;
	TorrentSessionInfo m_TorrentSession;
	bool m_TorrentSessionLoaded = false;
	TorrentDhtInfo m_TorrentDht;
	bool m_TorrentDhtLoaded = false;
	bool m_TorrentDetails = false;
	TorrentDetail m_TorrentDetail;
	TorrentDetailTab m_TorrentDetailTab = TorrentDetailTab::General;
	int m_TorrentDetailScroll = 0;
	TorrentPageCursor m_ListPage, m_DetailPage;
	std::array<TorrentPageCursor, 5> m_SectionPages { };
	uint64_t m_PendingFileRevision = 0, m_MarkedFileRevision = 0;
	std::set<long> m_MarkedFiles;
	std::string m_FileBatch;
	std::string m_PendingPolicy, m_FetchPreview, m_PendingInfoHash;
	int m_WebOffset = 0, m_WebTotal = 0;
	std::map<int, std::string> m_WebChoices;
	void ShowWebPage (int offset);
	uint64_t m_PromptStartup = 0, m_PromptLimits = 0;
	size_t m_CatalogIndex = 0, m_InboxIndex = 0;
	// TORRENT-DETAIL comment page: the daemon retains up to 256 records
	// but emits at most 16 per response, so the comments tab pages
	// explicitly.
	int m_TorrentCommentOffset = 0;

	std::chrono::steady_clock::time_point m_NextTorrentTunnels;
	std::chrono::steady_clock::time_point m_NextTorrentList;
	std::chrono::steady_clock::time_point m_NextTorrentSession;
	std::chrono::steady_clock::time_point m_NextTorrentDht;
	std::chrono::steady_clock::time_point m_NextTorrentDetail;

	PromptKind m_Prompt = PromptKind::None;
	std::string m_PromptLabel;
	std::string m_ReviewedValue;
	std::vector<std::string> m_PromptContext;
	ui::ReviewPages m_PromptPages;
	std::string m_ReviewedServiceBatch;
	Editor m_InputBuffer;
	int m_PendingTorrentId = -1;
	int m_PendingTorrentTunnel = -1;
	std::string m_PendingTorrentName;
	uint64_t m_RemovalRevision = 0;
	std::string m_PendingTrackerHash;
	uint64_t m_PendingTrackerRevision = 0;
	// Local comment id captured by the hide/unhide prompt and consumed by
	// the [y/N] confirmation, so the operator never retypes it.
	std::string m_PendingCommentId;
	std::string m_PendingTunnelName;
	bool m_PendingTransit = false;
	bool m_PendingOnline = false;
	// Pending address add/replace target: set by the add prompt and reused
	// by the confirmation prompt so the destination never has to be
	// retyped.
	std::string m_PendingAddressName;
	std::string m_BookSearch, m_BookNext;
	char m_BookOrigin = 'a';
	uint64_t m_ReplaceRevision = 0;
	std::string m_PendingAddressDestination;
	std::string m_PendingServiceTicket;
	std::array<std::string, 23> m_Profile { };
	size_t m_ProfileColumn = 0;
	// Last typed ADMIN outcome token
	// (started/stopped/already-running/...); empty when the verb reports
	// no discrete outcome.
	std::string m_LastAdminOutcome;

	std::string m_StatusMessage;
	bool m_StatusError = false;
	std::chrono::steady_clock::time_point m_StatusExpiry;
};

// Console preferences belong to the operator. They have no bearing on the
// endpoint, daemon policy, worker privileges or server-side configuration.
void App::MaybeShowWelcome ()
{
	if (!m_Options.noPreferences && !m_Prefs.welcomeSeen && !m_Curtain && m_Overlay == Overlay::None)
		OpenOverlay (Overlay::Welcome);
}

void App::MarkWelcomeSeen ()
{
	if (m_Prefs.welcomeSeen) return;
	m_Prefs.welcomeSeen = true;
	// Never rewrite the private file merely because the Welcome overlay
	// closed: that would persist temporary command-line overrides, replace
	// a malformed file with defaults or discard handwritten comments. The
	// marker follows the normal explicit :write policy.
	m_Unsaved = m_SavedPreferences != m_Prefs.Serialize ();
	m_Dirty = true;
}

void App::LoadPreferences (bool startup)
{
	using Status = ui::PreferenceStore::Status;
	if (startup) m_InitialLanguage = i2p::i18n::GetLanguageTag ();
	if (m_Options.noPreferences && !startup)
		return SetStatus ("Private preferences are disabled for this session", true);
	ui::Preferences next;
	std::string contents;
	const auto result = m_Options.noPreferences ? Status::Missing : m_Store.Read (contents);
	if (result == Status::Ok)
	{
		if (const auto line = next.Load (contents))
		{
			SetStatus (i2p::i18n::tr ("Check console preferences at line %s", std::to_string (line).c_str ()), true);
			if (!startup) return;
		}
	}
	else if (result != Status::Missing)
	{
		SetStatus ("Cannot read private preferences. Check ownership and permissions.", true);
		if (!startup) return;
	}
	else if (!startup) return SetStatus ("No saved preferences found", true);

	if (startup)
	{
		if (auto profile = ui::ParseProfile (m_Options.keymap)) next.profile = *profile;
		if (!m_Options.theme.empty ()) next.theme = m_Options.theme;
		if (m_Options.explicitLanguage) next.language = m_InitialLanguage;
		if (m_Options.explicitDashboard) next.dashboard = m_Options.dashboard;
		if (m_Options.mouse) next.mouse = *m_Options.mouse;
		if (m_Options.compact) next.compact = true;
		if (m_Options.ascii) next.ascii = true;
	}
	m_Prefs = std::move (next);
	m_SavedPreferences = m_Prefs.Serialize ();
	if (!m_Curtain && (m_Prefs.privacy || (startup && m_Options.privacy))) TogglePrivacy ();
	ApplyPreferences (true);
	if (!startup) SetStatus ("Console preferences reloaded", false);
}

void App::ApplyPreferences (bool startup)
{
	m_Prefs.keymap.CancelSequence ();
	m_PrefixShown = false;
	if (m_AppliedTheme != m_Prefs.theme)
	{
		m_AppliedTheme = m_Prefs.theme;
		m_Theme.Init (m_AppliedTheme);
		m_Frame.Invalidate ();
	}
	const std::string language = m_Prefs.ascii ? "en" : m_Prefs.language.empty () ? m_InitialLanguage : m_Prefs.language;
	if (i2p::i18n::GetLanguageTag () != language)
	{
		i2p::i18n::SetLanguage (language);
		m_Notices.clear ();
		RefreshSoon ();
	}
	if (m_MouseActive != m_Prefs.mouse)
	{
		if (terminal::EnableMouse (m_Prefs.mouse)) m_MouseActive = m_Prefs.mouse;
		else SetStatus ("This terminal cannot change mouse mode", true);
	}
	if (startup || Current ().SelectionMode () != ui::Mode::Navigation) Current ().CancelRegion ();
	m_Unsaved = !startup && m_SavedPreferences != m_Prefs.Serialize ();
	m_Dirty = true;
}

bool App::SavePreferences (bool exportOnly)
{
	using Status = ui::PreferenceStore::Status;
	if (m_Options.noPreferences)
	{
		SetStatus ("Private preferences are disabled for this session", true);
		return false;
	}
	const auto contents = m_Prefs.Serialize (exportOnly);
	switch (m_Store.Save (contents, exportOnly))
	{
	case Status::Ok:
		if (exportOnly) SetStatus ("Keyboard profile exported", false);
		else
		{
			m_SavedPreferences = contents;
			m_Unsaved = false;
			SetStatus ("Console preferences saved", false);
		}
		return true;
	case Status::Changed:
		if (exportOnly) SetStatus ("Export file already exists or the profile changed", true);
		else SetStatus ("Preferences changed on disk. Reload before saving.", true);
		break;
	case Status::TooLarge: SetStatus ("Preferences exceed 32 KiB", true); break;
	case Status::Unsafe: SetStatus ("Check the private file and its permissions before saving", true); break;
	default: SetStatus ("Could not save preferences. Check disk space and the staging file.", true); break;
	}
	return false;
}

void App::TogglePrivacy ()
{
	m_Curtain = !m_Curtain;
	m_Frame.Invalidate ();
	m_Prefs.keymap.CancelSequence ();
	m_PrefixShown = false;
	if (m_Curtain)
	{
		// Detach any in-flight snapshot before clearing cached data. The
		// worker may still finish its bounded read, but its reply has no
		// consumer and cannot repopulate the cleared model after reveal.
		m_Consume = { };
		m_ReportSnapshot = false;
		m_GlobalSnapshot = false;
		if (m_Overlay != Overlay::None) CloseOverlay (true);
		if (m_Prompt != PromptKind::None) CancelPrompt ();
		m_IdentityArt.Close ();
		m_PendingTransit = m_PendingOnline = false;
		m_PendingTunnelName.clear ();
		m_ReviewedValue.clear ();
		m_InputBuffer.Reset ();
		m_Command.Reset ();
		m_PreSearch = { };
		m_LogFilter.clear ();
		// Drop every daemon-derived snapshot, detail, review and notice.
		// Refresh is forced again before the console shows live rows.
		ResetForReconnect ();
		m_StatusMessage.clear ();
		m_StatusError = false;
		m_NextConnect = std::chrono::steady_clock::now ();
	}
	else
	{
		// The curtain never keeps stale state. Reconnect or refresh
		// immediately and clear any status/notice collected while hidden.
		m_Consume = { };
		m_ReportSnapshot = true;
		m_GlobalSnapshot = false;
		m_Error.clear ();
		m_Notices.clear ();
		m_StatusMessage.clear ();
		m_StatusError = false;
		m_NextConnect = std::chrono::steady_clock::now ();
		RefreshSoon ();
		if (m_Tab == Tab::Torrents) ScheduleTorrentRefresh (true);
		MaybeShowWelcome ();
	}
	m_Dirty = true;
}

void App::EditPreference (int direction)
{
	auto cycle = [direction] (auto & value, const auto & choices)
	{
		const auto item = std::ranges::find (choices, value);
		const auto index = item == choices.end () ? 0 : static_cast<int> (item - choices.begin ());
		const int size = static_cast<int> (choices.size ());
		value = choices[static_cast<size_t> ((index + size + direction) % size)];
	};
	if (m_Choice == 0)
	{
		auto id = ui::ProfileIds[static_cast<size_t> (m_Prefs.profile)];
		cycle (id, ui::ProfileIds);
		m_Prefs.profile = *ui::ParseProfile (id);
	}
	else if (m_Choice == 1) cycle (m_Prefs.theme, ui::Themes);
	else if (m_Choice == 2)
	{
		if (m_Prefs.language.empty ()) m_Prefs.language = m_InitialLanguage;
		cycle (m_Prefs.language, ui::Languages);
		m_Prefs.ascii = false;
	}
	else if (m_Choice == 3)
		m_Prefs.timeout = std::clamp (m_Prefs.timeout + direction * 50ms, 150ms, 5000ms);
	else if (m_Choice >= 4 && static_cast<size_t> (m_Choice - 4) < ui::Preferences::Flags.size ())
	{
		auto field = ui::Preferences::Flags[static_cast<size_t> (m_Choice - 4)].value;
		m_Prefs.*field = !(m_Prefs.*field);
	}
	else
	{
		const int index = m_Choice - 4 - static_cast<int> (ui::Preferences::Flags.size ());
		if (index == 0) SavePreferences (false);
		if (index == 1) OpenOverlay (Overlay::Reset);
		if (index == 2) { CloseOverlay (); SelectTab (Tab::Config); }
		return;
	}
	ApplyPreferences (false);
}

ui::KeyContext App::Context () const
{
	return { m_Prefs.profile, m_Tab, Current ().SelectionMode (), CursorInDetail () };
}

Editor::Profile App::EditorProfile () const
{
	if (m_Prefs.profile == ui::Profile::Vi) return Editor::Profile::Vi;
	if (m_Prefs.profile == ui::Profile::Emacs) return Editor::Profile::Emacs;
	return Editor::Profile::Default;
}

bool App::Modal () const
{
	return m_Prompt != PromptKind::None || m_IdentityArt.Open ()
		|| (m_Tab == Tab::Services && (m_PoolsOpen || !m_GroupAction.empty () || m_TunnelReport.Ticket ()
			|| !m_ServiceDetail.empty ()))
		|| (m_Tab == Tab::Torrents && !m_BatchReport.empty ());
}

void App::RequestExit ()
{
	if (m_Unsaved && !m_Options.noPreferences) OpenOverlay (Overlay::Exit);
	else g_Stop = 1;
}

ui::Location App::Capture () const
{
	auto location = Current ().Save (m_Tab);
	auto & projection = location.projection;
	projection.lost = TargetLost ();
	using enum ui::Section;
	if (m_Tab == Tab::Status && m_ShowQueues) projection.section = Queues;
	if (m_Tab == Tab::Logs && m_ShowEvents) projection.section = Events;
	if (m_Tab == Tab::NetDb)
	{
		if (m_ShowTrust) projection.section = m_ShowAccess ? Access : Trust;
		else if (m_NetDbView == NetDbView::LeaseSets) projection.section = Leases;
	}
	if (m_Tab == Tab::Torrents)
	{
		projection.tunnel = m_TorrentTunnelName;
		if (m_TorrentDetails)
		{
			projection.section = Transfer;
			projection.transfer = m_TorrentDetail.info.id;
			projection.hash = m_TorrentDetail.info.hash;
			projection.tab = static_cast<unsigned int> (m_TorrentDetailTab);
		}
	}
	return location;
}

void App::Navigate (const ui::Location & location, bool record)
{
	using enum ui::Section;
	const auto & projection = location.projection;
	const auto section = projection.section;
	if (location.view == Tab::Torrents)
	{
		// Never reinterpret an old row or switch service implicitly after
		// the daemon has replaced a torrent or reassigned an index.
		const auto * selected = SelectedTorrent ();
		if (projection.tunnel != m_TorrentTunnelName || (section == Transfer
			&& (!m_Connected || !ActiveTunnel () || !selected || projection.hash.empty ()
				|| selected->id != projection.transfer || selected->hash != projection.hash
				|| projection.tab >= m_SectionPages.size () || m_Lost[static_cast<size_t> (Tab::Torrents)])))
			return SetStatus ("The transfer has changed. Select it again.", true);
	}
	if (record && location.view == m_Tab) m_Navigation.Visit (Capture ());
	m_Recording = record;
	SelectTab (location.view);
	m_Recording = true;
	if (!m_GlobalSnapshot) m_Consume = { };
	Current ().CancelRegion ();
	m_TableRow = -1;
	if (m_Tab == Tab::Status) m_ShowQueues = section == Queues;
	if (m_Tab == Tab::Logs)
	{
		m_ShowEvents = section == Events;
		m_Follow = false;
	}
	if (m_Tab == Tab::NetDb)
	{
		const bool trust = section == Trust || section == Access;
		if (m_ShowTrust != trust) HandleKey ('t');
		if (trust && m_ShowAccess != (section == Access)) HandleKey ('K');
		if (!trust && (m_NetDbView == NetDbView::LeaseSets) != (section == Leases)) HandleKey ('n');
	}
	if (m_Tab == Tab::Torrents)
	{
		if (section == Transfer)
		{
			if (!m_TorrentDetails) EnterTorrentDetails ();
			if (!m_TorrentDetails) return;
			ChooseDetail (static_cast<TorrentDetailTab> (projection.tab));
		}
		else if (m_TorrentDetails) LeaveTorrentDetails ();
	}
	m_Restore = location;
	m_Dirty = true;
}

void App::ExpireInput (Clock::time_point now)
{
	auto & keys = m_Prefs.keymap;
	if (keys.Pending ())
	{
		const auto outcome = keys.Expire (now);
		if (!keys.Pending ())
		{
			m_PrefixShown = false;
			m_Dirty = true;
			if (m_Overlay == Overlay::DescribeKey)
			{
				// Remain in the read-only inspector. Closing it clears
				// the stale-suffix guard and can turn a late key into a
				// live administrative command on a slow terminal.
				SetStatus ("Incomplete key sequence", true);
			}
			else if (outcome.action != ui::Action::Ignore) Perform (outcome);
		}
		else if (!m_PrefixShown && now >= m_HintDeadline)
		{
			m_PrefixShown = true;
			m_Dirty = true;
		}
	}
	if (now >= m_EditorDeadline)
	{
		if (m_InputBuffer.Pending ())
		{
			if (m_InputBuffer.ExpirePrefix () == Editor::Result::Cancel) CancelPrompt ();
			m_Dirty = true;
		}
		if (m_Command.Pending ())
		{
			if (m_Command.ExpirePrefix () == Editor::Result::Cancel) CloseOverlay (true);
			m_Dirty = true;
		}
	}
	if (!m_StatusMessage.empty () && now >= m_StatusExpiry)
	{
		m_StatusMessage.clear ();
		m_StatusError = false;
		m_Dirty = true;
	}
}

void App::OpenOverlay (Overlay overlay, std::string_view value)
{
	if (m_Overlay == Overlay::Welcome && overlay != Overlay::Welcome) MarkWelcomeSeen ();
	m_Prefs.keymap.CancelSequence ();
	m_PrefixShown = false;
	m_Overlay = overlay;
	// A menu selection describes the rows visible when the menu opened.
	// Keep polling STATE for connectivity, never replace targets behind it.
	if ((CommandEntry () || Searching ()) && !m_GlobalSnapshot) m_Consume = { };
	m_Choice = m_ChoiceTop = m_ChoiceCount = 0;
	m_Recall = -1;
	m_Chosen = false;
	m_CommandDiagnostic.clear ();
	m_Completions.clear ();
	m_TerminalPaste = false;
	if (Searching ())
	{
		m_PreSearch = Current ().SavePreview (m_Tab, TargetLost ());
		m_SearchFollow = m_Follow;
		if (m_Tab == Tab::Logs) m_Follow = false;
	}
	// The command field starts in insertion mode. Escape in a Vi
	// minibuffer cancels it rather than editing the command as a file.
	const auto editor = m_Prefs.profile == ui::Profile::Emacs ? Editor::Profile::Emacs : Editor::Profile::Default;
	m_Command.Reset (editor, value, false, Searching () ? 160 : 256);
	m_Dirty = true;
}

void App::CloseOverlay (bool restore)
{
	if (m_Overlay == Overlay::Welcome) MarkWelcomeSeen ();
	if (restore && Searching ())
	{
		m_Follow = m_SearchFollow;
		const bool found = Current ().RestorePreview (m_PreSearch, true);
		TargetLost () = m_PreSearch.location.projection.lost || (!found && !m_PreSearch.location.id.empty ());
		SyncSelection ();
	}
	m_Overlay = Overlay::None;
	m_Command.Reset ();
	m_Prefs.keymap.CancelSequence ();
	m_PrefixShown = false;
	m_PreSearch = { };
	m_CommandDiagnostic.clear ();
	m_Completions.clear ();
	m_Choice = m_ChoiceTop = m_ChoiceCount = 0;
	m_Chosen = false;
	m_Dirty = true;
}

void App::ShowHelp (ui::Profile profile)
{
	m_HelpContext = Context ();
	if (m_HelpContext.profile != profile) m_HelpContext.mode = ui::Mode::Navigation;
	m_HelpContext.profile = profile;
	OpenOverlay (Overlay::Bindings);
}

bool App::CanUse (const ui::Command & command) const
{
	if (CursorInDetail () && !m_TorrentDetail.loaded
		&& command.action != ui::Action::CloseTransferDetails
		&& (command.scope == ui::Scope::Detail || command.action == ui::Action::Priority
			|| command.action == ui::Action::Activate || command.action == ui::Action::Edit)) return false;
	if (command.action == ui::Action::Sort)
		return m_Tab == Tab::Torrents ? !m_TorrentDetails && ActiveTunnel () && m_Connected
			: m_TableRow >= 0 && m_Tab != Tab::Status && m_Tab != Tab::Help;
	if (command.action == ui::Action::Edit && m_Tab == Tab::Services
		&& (!Current ().Selected () || Current ().Selected ()->id.starts_with ("proxy/"))) return false;
	if (command.action == ui::Action::Edit && (m_Tab == Tab::Config || m_Tab == Tab::Services
			|| m_Tab == Tab::Destinations || m_Tab == Tab::Torrents || m_Tab == Tab::Status) && !m_Connected)
		return false;
	if (TargetLost () && command.action != ui::Action::CloseTransferDetails
		&& (command.scope == ui::Scope::Transfer || command.scope == ui::Scope::Detail
			|| command.scope == ui::Scope::List || command.scope == ui::Scope::Torrent
			|| command.action == ui::Action::AddTracker || command.action == ui::Action::DropTracker
			|| command.action == ui::Action::EditTracker || command.action == ui::Action::EnableService
			|| command.action == ui::Action::DisableService || command.action == ui::Action::ShowServiceIdentity
			|| command.action == ui::Action::CheckServiceOffline || command.action == ui::Action::MarkService
			|| command.action == ui::Action::Edit || command.action == ui::Action::Activate)) return false;
	if (command.scope == ui::Scope::Directory
		&& !ui::AllowedInNetDbPanel (command.action, m_ShowTrust)) return false;
	if (command.action == ui::Action::Reseed && m_Tab == Tab::NetDb
		&& !ui::AllowedInNetDbPanel (command.action, m_ShowTrust)) return false;
	if ((command.action == ui::Action::CycleSignatureFilter || command.action == ui::Action::CycleEncryptionFilter)
		&& (m_Tab != Tab::NetDb || m_ShowTrust || m_NetDbView != NetDbView::Routers)) return false;
	if (command.action == ui::Action::ToggleAccessList && !m_ShowTrust) return false;
	if ((command.action == ui::Action::ImportAccess || command.action == ui::Action::RevokeAccess)
		&& (!m_ShowTrust || !m_ShowAccess)) return false;
	if ((command.action == ui::Action::SetFamily || command.action == ui::Action::SaveFamily)
		&& (!m_ShowTrust || m_ShowAccess)) return false;
	if (command.action == ui::Action::Priority)
		return m_Connected && CursorInDetail () && m_TorrentDetailTab == TorrentDetailTab::Files && m_DetailPage.count
			&& Current ().Selected () && Current ().Selected ()->source < m_TorrentDetail.files.size ();
	if (command.action == ui::Action::AddTracker || command.action == ui::Action::DropTracker)
		return m_Connected && m_Tab == Tab::Torrents && !m_TorrentDetails && SelectedTorrent ()
			&& !SelectedTorrent ()->privateTorrent;
	if (command.action == ui::Action::EnableService || command.action == ui::Action::DisableService
		|| command.action == ui::Action::MarkService)
		return m_Connected && m_Tab == Tab::Services && SelectedTunnelService () && SelectedTunnelService ()->controllable;
	if (command.action == ui::Action::ClearServiceGroup && m_ServiceGroup.empty ()) return false;
	if (command.action == ui::Action::PreviousServicePage && !m_ServiceOffset) return false;
	if (command.action == ui::Action::NextServicePage && m_ServiceOffset + 16 >= m_ServiceTotal) return false;
	if (command.action == ui::Action::HttpAgent || command.action == ui::Action::HttpGzip
		|| command.action == ui::Action::ServiceCertificate || command.action == ui::Action::ShowServiceIdentity
		|| command.action == ui::Action::CheckServiceOffline)
	{
		const auto * item = SelectedTunnelService ();
		if (!item || TargetLost ()) return false;
		if (command.action == ui::Action::HttpAgent && item->kind != "httpproxy") return false;
		if (command.action == ui::Action::ShowServiceIdentity
			&& (!i2p::tui::IsPublicIdentityArtServiceKind (item->kind)
				|| !i2p::tui::AddressLabel (item->destination) || !i2p::tui::TunnelTicket (item->ticket)))
			return false;
		if (command.action == ui::Action::ServiceCertificate && item->kind != "server" && item->kind != "http"
			&& item->kind != "irc" && item->kind != "httpbidirserver" && item->kind != "tlsclient"
			&& item->kind != "tlsircclient")
			return false;
	}
	if (command.action == ui::Action::Rate || command.action == ui::Action::CommentsToggle
		|| command.action == ui::Action::CommentText || command.action == ui::Action::CommentRatings)
		return m_Connected && CursorInDetail () && m_TorrentDetailTab == TorrentDetailTab::Comments
			&& m_TorrentDetail.loaded && !m_TorrentDetail.info.privateTorrent;
	if (command.action == ui::Action::ExportMagnet || command.action == ui::Action::EditTracker)
		return m_Connected && CursorInDetail () && m_TorrentDetailTab == TorrentDetailTab::Trackers
			&& m_TorrentDetail.loaded && !m_TorrentDetail.info.privateTorrent;
	if (command.action == ui::Action::HistoryClear
		&& (!m_TorrentDetail.loaded || !m_TorrentDetail.info.historyEnabled)) return false;
	if (command.action == ui::Action::WebSeeds && m_TorrentDetail.loaded
		&& (m_TorrentDetail.info.privateTorrent || m_TorrentDetail.info.webHost.empty ())) return false;
	if (command.action == ui::Action::ClearEvents && !m_ShowEvents) return false;
	if ((command.action == ui::Action::StartMarked || command.action == ui::Action::StopMarked)
		&& m_Marked.empty ()) return false;
	if ((command.action == ui::Action::StartGroup || command.action == ui::Action::StopGroup
			|| command.action == ui::Action::RestartGroup) && m_ServiceGroup.empty ()) return false;
	if (command.action == ui::Action::Palette && !m_Prefs.palette) return false;
	if (m_Options.noPreferences && (command.action == ui::Action::Save || command.action == ui::Action::SaveQuit
			|| command.action == ui::Action::Reload || command.action == ui::Action::Export)) return false;
	if ((command.scope == ui::Scope::List || command.scope == ui::Scope::Torrent
			|| command.scope == ui::Scope::Transfer) && !ActiveTunnel ()) return false;
	if (command.scope == ui::Scope::Transfer && !CursorInDetail () && !Current ().Selected ()) return false;
	return command.Available (m_Tab, m_Connected, SelectedTorrent () != nullptr, CursorInDetail ());
}

std::vector<const ui::Command *> App::Suggestions () const
{
	return m_History.Matches (m_Command.Text (), [] (std::string_view text) { return i2p::i18n::tr (text); });
}

void App::SubmitCommand ()
{
	const auto matches = Suggestions ();
	const auto text = m_Command.Text ();
	auto operation = ui::ParseCommand (text);
	const auto * selected = m_Choice >= 0 && static_cast<size_t> (m_Choice) < matches.size ()
		? matches[static_cast<size_t> (m_Choice)] : nullptr;
	if (m_Overlay == Overlay::Reference)
	{
		if (!selected) return;
		m_Command.SetText (selected->id);
		m_Choice = m_ChoiceTop = 0;
		return;
	}
	// Never dispatch a fuzzy suggestion for a mistyped command. The
	// palette requires an explicit selection or an exact spelling.
	if (selected && m_Chosen)
	{
		if (!ui::ValidArgument (selected->argument, { }))
		{
			m_Command.SetText (std::string (selected->id) + " ");
			m_Chosen = false;
			return;
		}
		operation = ui::Intent { selected->action };
	}
	if (!operation)
	{
		m_CommandDiagnostic = i2p::i18n::tr ("Check the command and its arguments. Tab completes a name.");
		return;
	}
	const auto * command = ui::Lookup (operation->action);
	if (!command || !CanUse (*command))
	{
		m_CommandDiagnostic = i2p::i18n::tr ("Unavailable in this view or with the current connection");
		return;
	}
	if (!m_TerminalPaste) m_History.Add (operation->action);
	CloseOverlay ();
	Perform (std::move (*operation));
}

void App::OverlayKey (int key)
{
	m_Dirty = true;
	if (key == terminal::KEY_CTRL_C || key == 7 || (key == 27 && (m_Prefs.profile != ui::Profile::Emacs
			|| (!CommandEntry () && !Searching () && m_Overlay != Overlay::Reference))))
		return CloseOverlay (true);
	if (TerminalTooSmall ())
	{
		if ((CommandEntry () || Searching () || m_Overlay == Overlay::Reference) && ui::DiscardedEdit (key))
			(void)m_Command.Handle (terminal::KEY_PASTE_REJECTED);
		return;
	}
	const bool enter = key == '\r' || key == '\n' || key == terminal::KEY_ENTER;
	if (m_Overlay == Overlay::Exit || m_Overlay == Overlay::Reload || m_Overlay == Overlay::Reset)
	{
		// Choosing is separate from applying. No default confirmation,
		// paste or pending prefix can discard a local edit.
		const int choices = m_Overlay == Overlay::Exit ? 3 : 2;
		if (key == terminal::KEY_LEFT || key == terminal::KEY_BTAB || key == terminal::KEY_UP)
			m_Choice = (m_Choice + choices - 1) % choices;
		else if (key == terminal::KEY_RIGHT || key == '\t' || key == terminal::KEY_DOWN)
			m_Choice = (m_Choice + 1) % choices;
		else if (enter)
		{
			const int choice = m_Choice;
			const auto dialog = m_Overlay;
			CloseOverlay ();
			if (!choice) return;
			if (dialog == Overlay::Exit)
			{
				if (choice == 2 || SavePreferences (false)) g_Stop = 1;
			}
			else if (dialog == Overlay::Reload) LoadPreferences (false);
			else
			{
				m_Prefs.keymap.ResetBindings ();
				ApplyPreferences (false);
				SetStatus ("Default shortcuts restored", false);
			}
		}
		return;
	}

	const bool edit = CommandEntry () || Searching () || m_Overlay == Overlay::Reference;
	if (!edit && (key == 'q' || key == terminal::KEY_F1)) return CloseOverlay ();
	if (!edit && (key == ':' || key == terminal::KEY_F12 || key == terminal::KEY_F2))
	{
		if (key == terminal::KEY_F2 && m_Overlay == Overlay::Preferences) return CloseOverlay ();
		return OpenOverlay (key == terminal::KEY_F2 ? Overlay::Preferences :
			key == terminal::KEY_F12 && m_Prefs.palette ? Overlay::Palette : Overlay::Commands);
	}
	const bool emacs = m_Prefs.profile == ui::Profile::Emacs;
	const bool vi = m_Prefs.profile == ui::Profile::Vi;
	const bool up = key == terminal::KEY_UP || (emacs && key == 16) || (!edit && vi && key == 'k');
	const bool down = key == terminal::KEY_DOWN || (emacs && key == 14) || (!edit && vi && key == 'j');
	const bool recall = Searching () || (m_Overlay == Overlay::Commands && !m_Chosen
		&& (m_Command.Text ().empty () || m_Recall >= 0));
	if ((up || down) && recall && !m_Command.Pending ())
	{
		const auto size = Searching () ? m_SearchHistory.size () : m_History.Items ().size ();
		if (!size) return;
		m_Recall = std::clamp (m_Recall + (up ? 1 : -1), -1, static_cast<int> (size) - 1);
		std::string_view value;
		if (m_Recall >= 0)
		{
			const auto i = static_cast<size_t> (m_Recall);
			if (Searching ()) value = m_SearchHistory[i];
			else value = m_History.Items ()[i]->id;
		}
		if (!m_Command.SetText (value)) return;
		m_Completions.clear ();
		if (!Searching ()) return;
	}
	else if (!Searching () && !m_Command.Pending () && (up || down || key == terminal::KEY_PPAGE
		|| key == terminal::KEY_NPAGE || (!edit && (key == terminal::KEY_HOME || key == terminal::KEY_END
			|| key == '\t' || key == terminal::KEY_BTAB || (vi && key == 'G')))))
	{
		int step = std::max (1, m_Layout.screen.height - 6);
		int last = std::max (0, m_ChoiceCount - 1);
		if (key == terminal::KEY_END || key == 'G') m_Choice = last;
		else if (key == terminal::KEY_HOME) m_Choice = 0;
		else if (key == terminal::KEY_PPAGE) m_Choice = std::max (0, m_Choice - step);
		else if (key == terminal::KEY_NPAGE) m_Choice = std::min (last, m_Choice + step);
		else m_Choice = std::clamp (m_Choice + (up || key == terminal::KEY_BTAB ? -1 : 1), 0, last);
		m_Chosen = true;
		m_CommandDiagnostic.clear ();
		return;
	}
	else if (m_Overlay == Overlay::Preferences)
	{
		if (key == 's') SavePreferences (false);
		else if (enter || key == ' ' || key == terminal::KEY_RIGHT || (vi && key == 'l')) EditPreference (1);
		else if (key == terminal::KEY_LEFT || (vi && key == 'h')) EditPreference (-1);
		return;
	}
	else if (!edit)
	{
		if (enter)
		{
			const bool welcome = m_Overlay == Overlay::Welcome;
			const auto choice = m_Choice;
			CloseOverlay ();
			if (welcome)
			{
				constexpr std::array steps { ui::Action::Language, ui::Action::Preferences, ui::Action::EditNetwork,
					ui::Action::Services, ui::Action::Torrents, ui::Action::Config, ui::Action::Bindings,
					ui::Action::About };
				if (choice >= 0 && static_cast<size_t> (choice) < steps.size ()) Perform ({ steps[static_cast<size_t> (choice)] });
			}
		}
		return;
	}
	else if (Searching () && emacs && (key == 19 || key == 18) && !m_Command.Pending ())
	{
		const bool backwards = key == 18;
		if (m_Command.Text ().empty () && !m_SearchHistory.empty ())
		{
			m_Command.SetText (m_SearchHistory.front ());
			m_ReverseSearch = backwards;
			Current ().Find (m_Command.Text (), backwards);
		}
		else Current ().RepeatSearch (backwards != Current ().Reverse (), 1);
		SyncSelection ();
		return;
	}
	else if (!Searching () && (key == 9 || key == terminal::KEY_BTAB) && !m_Command.Pending ())
	{
		if (m_Completions.empty ())
		{
			const auto current = m_Command.Text ();
			const auto space = current.find (' ');
			const auto * cmd = ui::Lookup (current.substr (0, space));
			if (space != current.npos && cmd)
			{
				auto append = [&] (const auto & values)
				{
					for (auto value : values)
						if (value.starts_with (current.substr (space + 1)))
							m_Completions.push_back (std::string (current.substr (0, space + 1)) + std::string (value));
				};
				switch (cmd->argument)
				{
				case ui::Argument::OptionalProfile: append (ui::ProfileIds); break;
				case ui::Argument::OptionalTheme: append (ui::Themes); break;
				case ui::Argument::Locale: append (ui::Languages); break;
				case ui::Argument::Option: append (ui::Options); break;
				default: break;
				}
			}
			if (m_Completions.empty ())
				for (const auto * match : Suggestions ())
					m_Completions.emplace_back (!match->alias.empty () && match->alias.starts_with (current)
							&& m_Prefs.profile != ui::Profile::Emacs ? match->alias : match->id);
			m_Completion = std::min (static_cast<size_t> (m_Choice), m_Completions.size ());
		}
		if (m_Completions.empty ()) return;
		if (key == terminal::KEY_BTAB) m_Completion = (m_Completion + m_Completions.size () - 1) % m_Completions.size ();
		m_Command.SetText (m_Completions[m_Completion % m_Completions.size ()]);
		if (key == 9) m_Completion = (m_Completion + 1) % m_Completions.size ();
		m_Choice = m_ChoiceTop = 0;
		m_Chosen = false;
		m_CommandDiagnostic.clear ();
		return;
	}
	else
	{
		Editor::Result result;
		if (key == terminal::KEY_PASTE)
		{
			// A bracketed paste is data for a search, never a command.
			const auto paste = terminal::TakePaste ();
			m_TerminalPaste = true;
			result = Searching () ? m_Command.Paste (paste) : m_Command.Handle (terminal::KEY_PASTE_REJECTED);
		}
		else if (Searching () && key == terminal::KEY_IC && !m_Register.empty ())
		{
			m_TerminalPaste = true;
			result = m_Command.Paste (m_Register);
		}
		else result = m_Command.Handle (key);
		if (m_Command.Pending ()) m_EditorDeadline = Clock::now () + m_Prefs.timeout;
		if (result == Editor::Result::Cancel) return CloseOverlay (true);
		if (result == Editor::Result::Rejected) return;
		if (result == Editor::Result::Submit)
		{
			if (!Searching ()) return SubmitCommand ();
			auto text = m_Command.Text ();
			// Store short search terms in memory only. Leave paths,
			// URLs, destinations, pasted data and log fragments out.
			if (!m_TerminalPaste && m_Tab != Tab::Logs && m_Tab != Tab::Config && !text.empty ()
				&& text.size () <= 32 && text.find_first_of ("@:/\\=?") == text.npos)
			{
				std::erase (m_SearchHistory, std::string (text));
				m_SearchHistory.emplace_front (text);
				if (m_SearchHistory.size () > 12) m_SearchHistory.pop_back ();
			}
			return CloseOverlay ();
		}
		if (result == Editor::Result::Unchanged) return;
		m_Choice = m_ChoiceTop = 0;
		m_Chosen = false;
		m_Recall = -1;
		m_Completions.clear ();
		m_CommandDiagnostic.clear ();
	}
	if (Searching ())
	{
		const bool found = Current ().RestorePreview (m_PreSearch, false);
		TargetLost () = m_PreSearch.location.projection.lost || (!found && !m_PreSearch.location.id.empty ());
		if (m_Overlay == Overlay::Filter) ApplyFilter (m_Command.Text ());
		else Current ().Find (m_Command.Text (), m_ReverseSearch);
		SyncSelection ();
	}
}

void App::Dispatch (int key)
{
	m_Dirty = true;
	const auto now = Clock::now ();
	if ((key == terminal::KEY_PASTE || key == terminal::KEY_PASTE_REJECTED) && (TerminalTooSmall () || m_Curtain))
	{
		// A resize can interrupt a paste after some keystrokes have
		// arrived. Never submit the incomplete value after restoration.
		if (key == terminal::KEY_PASTE) (void)terminal::TakePaste ();
		if (m_Prompt != PromptKind::None) (void)m_InputBuffer.Handle (terminal::KEY_PASTE_REJECTED);
		else if (CommandEntry () || Searching () || m_Overlay == Overlay::Reference)
		{
			m_TerminalPaste = true;
			(void)m_Command.Handle (terminal::KEY_PASTE_REJECTED);
		}
		return;
	}
	if (terminal::IsMetaContinuation () && !(m_Prefs.profile == ui::Profile::Emacs
			&& (m_Command.Pending () || m_InputBuffer.Pending () || m_Prefs.keymap.Pending ()))) return;
	if (m_Curtain)
	{
		// Exiting with local edits must keep the privacy screen up, even
		// if the user cancels or saving fails. Never reveal a router row
		// as a side effect of choosing an exit option.
		if (m_Overlay == Overlay::Exit) return OverlayKey (key);
		if (key == terminal::KEY_F11 || key == 7) TogglePrivacy ();
		else if (key == terminal::KEY_F10 || key == terminal::KEY_CTRL_C || key == 'q') RequestExit ();
		return;
	}
	if (key == terminal::KEY_F11) return TogglePrivacy ();
	if (m_Prompt != PromptKind::None)
	{
		HandlePromptKey (key);
		return;
	}
	if (key == terminal::KEY_POINTER)
	{
		if (m_MouseActive && !TerminalTooSmall ()) Pointer (terminal::LastPointer ());
		return;
	}
	if (m_Overlay != Overlay::None && m_Overlay != Overlay::DescribeKey)
		return OverlayKey (key);
	if (key == terminal::KEY_PASTE || key == terminal::KEY_PASTE_REJECTED)
	{
		if (key == terminal::KEY_PASTE) (void)terminal::TakePaste ();
		m_Prefs.keymap.CancelSequence ();
		return SetStatus ("Paste is only available in a text field", true);
	}
	if (TerminalTooSmall ())
	{
		if (key == 27 || key == 7)
		{
			if (Modal ()) HandleKey (27);
			else if (m_Overlay != Overlay::None) CloseOverlay (true);
			m_Prefs.keymap.CancelSequence ();
		}
		else if (key == terminal::KEY_F10 || key == terminal::KEY_CTRL_C || key == 'q') RequestExit ();
		return;
	}
	if (Modal ())
	{
		// Reports, pool selection, and group reviews retain their own
		// confirmation gates. Never turn a binding into an approval.
		if (key == 7 || key == terminal::KEY_CTRL_C) key = 27;
		if (m_Prefs.profile == ui::Profile::Vi)
		{
			if (key == 'k') key = terminal::KEY_UP;
			if (key == 'j') key = terminal::KEY_DOWN;
		}
		if (m_Prefs.profile == ui::Profile::Emacs)
		{
			if (key == 16) key = terminal::KEY_UP;
			if (key == 14) key = terminal::KEY_DOWN;
		}
		HandleKey (key);
		return;
	}

	auto & map = m_Prefs.keymap;
	const bool pending = map.Pending ();
	const auto before = map.Display ();
	const auto intent = map.Feed (Context (), key, now, m_Prefs.timeout);
	if (intent.action == ui::Action::Pending)
	{
		m_PrefixShown = false;
		m_HintDeadline = now + std::min (250ms, m_Prefs.timeout / 2);
		return;
	}
	m_PrefixShown = false;
	if (m_Overlay == Overlay::DescribeKey)
	{
		CloseOverlay ();
		if (intent.action == ui::Action::Cancel) return;
		auto * cmd = ui::Lookup (intent.action);
		if (!cmd && intent.action == ui::Action::Legacy)
			for (const auto & item : ui::Registry)
				if (item.shortcut == intent.key && item.shortcut && CanUse (item)) { cmd = &item; break; }
		if (!cmd) return SetStatus ("No command for this key in this view", true);
		auto name = (pending ? before + " " : "") + ui::KeyName (ui::NormalizeKey (key));
		SetStatus (name + "  " + std::string (cmd->id) + "  " + std::string (i2p::i18n::tr (cmd->description)), false);
		return;
	}
	if (pending && intent.action == ui::Action::Cancel) return;
	Perform (intent);
}

void App::SyncSelection ()
{
	const auto & table = Current ();
	const auto * selected = table.Selected ();
	if (m_TableRow < 0) return;
	if (m_Tab == Tab::Config && selected && selected->source < m_Config.size ()) m_ConfigSelection = selected->source;
	if (m_Tab == Tab::Services)
		m_ServiceSelection = selected && selected->source < m_TunnelServices.size () ? static_cast<int> (selected->source) : -1;
	if (m_Tab == Tab::Torrents && !m_TorrentDetails)
	{
		m_TorrentSelection = selected && selected->source < m_TorrentView.size () ? static_cast<int> (selected->source) : -1;
		m_TorrentScroll = table.Top ();
	}
	if (m_DetailId != table.Id ())
	{
		m_DetailTop = 0;
		m_DetailId = table.Id ();
	}
}

void App::ToggleRows ()
{
	auto & table = Current ();
	if (m_TableRow < 0 || !table.Selected () || TargetLost ()) return;
	const auto region = [&] (int i)
	{
		return table.SelectionMode () == ui::Mode::Navigation ? i == table.Index () : table.InRegion (i);
	};
	if (m_Tab == Tab::Torrents && !m_TorrentDetails)
	{
		if (!m_ListPage.revision || !m_ListPage.count) return;
		auto marked = m_Marked;
		const bool remove = marked.contains (CurrentSelectedId ());
		for (int i = 0; i < table.Count (); ++i)
		{
			if (!region (i)) continue;
			const auto source = table.At (i).source;
			if (source >= m_TorrentView.size () || m_TorrentView[source] >= m_Torrents.size ()) return;
			const auto & item = m_Torrents[m_TorrentView[source]];
			if (remove) marked.erase (item.id);
			else if (marked.size () == 16 && !marked.contains (item.id))
				return SetStatus ("Selection limit: 16", true);
			else if (!ui::MarkTransfer (marked, item.id, item.name, item.hash))
				return SetStatus ("selected torrent changed; edit cancelled", true);
		}
		m_Marked = std::move (marked);
	}
	else if (m_Tab == Tab::Services)
	{
		auto marked = m_ServiceGroup;
		const auto * service = SelectedTunnelService ();
		if (!service || !service->controllable) return;
		const bool remove = std::ranges::find (marked, service->ticket, &TunnelServiceRow::ticket) != marked.end ();
		for (int i = 0; i < table.Count (); ++i)
		{
			if (!region (i)) continue;
			const auto source = table.At (i).source;
			if (source >= m_TunnelServices.size ()) return;
			const auto & item = m_TunnelServices[source];
			if (!item.controllable || !i2p::tui::TunnelTicket (item.ticket))
				return SetStatus ("Selection contains a read-only service", true);
			auto found = std::ranges::find (marked, item.name, &TunnelServiceRow::name);
			if (found != marked.end () && found->ticket != item.ticket)
				return SetStatus ("Batch unavailable. Refresh before retrying.", true);
			if (found != marked.end () && remove) marked.erase (found);
			else if (found == marked.end () && !remove) marked.push_back (item);
		}
		if (marked.size () > i2p::tui::ServiceReview::Limit) return SetStatus ("Selection limit: 64", true);
		m_ServiceGroup = std::move (marked);
	}
	else if (CursorInDetail () && m_TorrentDetailTab == TorrentDetailTab::Files)
	{
		if (!m_DetailPage.revision || m_MarkedFileRevision != m_DetailPage.revision) return;
		auto marked = m_MarkedFiles;
		const auto selected = table.Selected ()->source;
		if (selected >= m_TorrentDetail.files.size ()) return;
		const bool remove = marked.contains (m_TorrentDetail.files[selected].index);
		for (int i = 0; i < table.Count (); ++i)
		{
			if (!region (i)) continue;
			const auto source = table.At (i).source;
			if (source >= m_TorrentDetail.files.size ()) return;
			const auto index = m_TorrentDetail.files[source].index;
			if (remove) marked.erase (index);
			else marked.insert (index);
		}
		if (marked.size () > 128) return SetStatus ("Selection limit: 128", true);
		m_MarkedFiles = std::move (marked);
	}
	else table.Toggle ();
	table.CancelRegion ();
}

void App::TransferAction (ui::Action action)
{
	using enum ui::Action;
	if (!RequireTorrentTunnel ()) return;
	const auto * selected = SelectedTorrent ();
	switch (action)
	{
	case AddMagnet: return HandleKey ('a');
	case AddFile: return HandleKey ('A');
	case Create: return HandleKey ('n');
	case Limits: return HandleKey ('L');
	case Catalog: return HandleKey ('k');
	default: break;
	}
	if (!selected || selected->id < 0 || selected->hash.empty ()) return SetStatus ("select a torrent first", true);
	switch (action)
	{
	case Start:
	case Pause:
	{
		const auto state = ClassifyTorrentStatus (selected->status);
		if (state == TorrentRunState::Unknown) return SetStatus ("Transfer state unavailable", true);
		if ((action == Start) != (state == TorrentRunState::Stopped))
			return SetStatus ("Already in requested state", false);
		return ToggleSelected ();
	}
	case Remove:
	case RemoveFiles: return RemoveSelected (action == RemoveFiles);
	case Reannounce: return ReannounceSelected ();
	case Verify:
		SendTorrentCommand ("TORRENT-RECHECK " + std::to_string (m_TorrentTunnel) + " " + std::to_string (selected->id));
		return;
	case Priority: return HandleKey ('f');
	case Rate: return HandleKey ('j');
	case Properties:
	case Files:
	case TorrentPeers:
	case Trackers:
	case Comments:
		if (!m_TorrentDetails) EnterTorrentDetails ();
		if (!m_TorrentDetails) return;
		return ChooseDetail (action == Files ? TorrentDetailTab::Files
			: action == TorrentPeers ? TorrentDetailTab::Peers
			: action == Trackers ? TorrentDetailTab::Trackers
			: action == Comments ? TorrentDetailTab::Comments : TorrentDetailTab::General);
	default: return;
	}
}

void App::Perform (ui::Intent intent)
{
	using enum ui::Action;
	const auto action = intent.action;
	const auto * command = ui::Lookup (action);
	if (command && !CanUse (*command))
		return SetStatus ("Unavailable in this view or with the current connection", true);
	if (action == Refresh)
	{
		RefreshSoon ();
		m_NextConnect = m_NextRefresh;
		if (m_Tab == Tab::Torrents) ScheduleTorrentRefresh (true);
		return;
	}
	if (command && command->shortcut)
	{
		if (!m_GlobalSnapshot) m_Consume = { };
		return HandleKey (command->shortcut);
	}

	auto & table = Current ();
	const bool inTable = m_TableRow >= 0;
	if (m_SideFocus && (action == Up || action == Down || action == PageUp || action == PageDown
			|| action == First || action == Last || action == HalfUp || action == HalfDown))
	{
		const int page = std::max (1, m_Layout.detail.height - 2);
		const int step = (action == PageUp || action == PageDown) ? page :
			(action == HalfUp || action == HalfDown) ? std::max (1, page / 2) : 1;
		const int delta = (action == Up || action == PageUp || action == HalfUp ? -1 : 1) * step * intent.count;
		m_DetailTop = action == First ? 0 : action == Last ? m_DetailMax :
			std::clamp (m_DetailTop + delta, 0, m_DetailMax);
		return;
	}
	if (inTable && table.Move (intent))
	{
		if (m_Tab == Tab::Logs) m_Follow = action == Last && !intent.counted;
		if (table.Selected () && ui::SelectsRow (action)) TargetLost () = false;
		SyncSelection ();
		return;
	}

	switch (action)
	{
	case Pending:
	case Ignore: return;
	case Invalid: return SetStatus ("Incomplete or unassigned key sequence", true);
	case Legacy:
	{
		if (intent.key == 'Q' || (intent.key == 'q' && !CursorInDetail ())) return RequestExit ();
		if (m_Tab == Tab::Torrents && !m_TorrentDetails && (intent.key == '[' || intent.key == ']'))
			return CycleTorrentTunnel (intent.key == '[' ? -1 : 1);
		if (CursorInDetail () && intent.key == 'q') return LeaveTorrentDetails ();
		if (TargetLost ()) return SetStatus ("Selection changed. Choose a row again.", true);
		if (CursorInDetail () && !m_TorrentDetail.loaded && intent.key != 'q')
			return SetStatus ("loading torrent snapshot...", false);
		if (m_Tab == Tab::Config && (!inTable || !table.Selected ())
			&& (intent.key == 'e' || intent.key == 'E' || intent.key == terminal::KEY_ENTER))
			return SetStatus ("No matching rows", true);
		if (m_Tab == Tab::Torrents && !m_TorrentDetails && (!table.Filter ().empty () || table.MarkedCount ())
			&& (intent.key == 4 || intent.key == 24 || intent.key == 18 || intent.key == 'x' || intent.key == 'X'
				|| intent.key == 'z' || intent.key == 'Z'))
			return SetStatus ("Clear the filter and selection before a session action", true);
		if (!m_GlobalSnapshot) m_Consume = { };
		return HandleKey (intent.key);
	}
	case Quit: return RequestExit ();
	case Cancel:
		if (table.SelectionMode () != ui::Mode::Navigation) return table.CancelRegion ();
		if (m_SideFocus || m_Zoom)
		{
			m_SideFocus = m_Zoom = false;
			return;
		}
		if (CursorInDetail ()) return LeaveTorrentDetails ();
		if (m_Tab == Tab::NetDb && m_ShowTrust) return HandleKey ('t');
		if (m_Prefs.profile != ui::Profile::Vi && m_Prefs.profile != ui::Profile::Emacs)
		{
			auto previous = m_Navigation.Jump (true, Capture ());
			if (previous) Navigate (*previous, false);
		}
		return;
	case Next:
	case Previous:
		if (CursorInDetail ()) return HandleKey (action == Next ? terminal::KEY_RIGHT : terminal::KEY_LEFT);
		return SelectTab (static_cast<Tab> ((static_cast<int> (m_Tab) + static_cast<int> (TAB_NAMES.size ())
			+ (action == Next ? 1 : -1)) % static_cast<int> (TAB_NAMES.size ())));
	case Back:
	case Forward:
	{
		const auto previous = m_Navigation.Jump (action == Back, Capture ());
		if (previous) Navigate (*previous, false);
		else SetStatus ("No stored location", false);
		return;
	}
	case Bookmark:
	case Recall:
	{
		const char letter = intent.argument.empty () ? static_cast<char> (intent.key) : intent.argument.front ();
		if (action == Bookmark)
		{
			if (m_Navigation.Mark (letter, Capture ())) SetStatus ("Bookmark saved for this session", false);
		}
		else if (auto location = m_Navigation.Recall (letter)) Navigate (*location, true);
		else SetStatus ("No stored location", true);
		return;
	}
	case Focus:
	case SplitRight:
	case SplitBelow:
	case Maximize:
	case ClosePanel:
		if (action == ClosePanel)
		{
			m_Split = ui::Split::None;
			m_SideFocus = m_Zoom = false;
			return;
		}
		if (action == Maximize) { m_Zoom = !m_Zoom; return; }
		m_Zoom = false;
		if (action == SplitRight || action == SplitBelow || m_Split == ui::Split::None)
		{
			m_Split = action == SplitBelow ? ui::Split::Below : ui::Split::Right;
			m_SideFocus = true;
		}
		else m_SideFocus = !m_SideFocus;
		return;
	case Top:
	case LineStart:
	case First: return HandleKey (terminal::KEY_HOME);
	case Bottom:
	case LineEnd:
	case Last: return HandleKey (terminal::KEY_END);
	case Down: return HandleKey (terminal::KEY_DOWN);
	case Up: return HandleKey (terminal::KEY_UP);
	case PageUp:
	case HalfUp: return HandleKey (terminal::KEY_PPAGE);
	case PageDown:
	case HalfDown: return HandleKey (terminal::KEY_NPAGE);
	case PanLeft: return HandleKey (terminal::KEY_LEFT);
	case PanRight: return HandleKey (terminal::KEY_RIGHT);
	case Activate:
	case Edit:
		if (inTable && !table.Selected ()) return SetStatus ("No matching rows", true);
		if (m_Tab == Tab::Help && inTable)
		{
			const auto entry = table.Selected ()->source;
			if (entry >= ui::Registry.size ()) return ShowHelp (m_Prefs.profile);
			return OpenOverlay (Overlay::Reference, ui::Registry[entry].id);
		}
		if (m_Tab == Tab::Status && action == Activate && inTable)
		{
			const auto & id = table.Selected ()->id;
			if (id == "Peers / connections") return SelectTab (Tab::Peers);
			if (id == "NTCP2 / SSU2") return SelectTab (Tab::Connections);
			if (id == "Routers / floodfills" || id == "LeaseSets" || id == "Reseeding") return SelectTab (Tab::NetDb);
			if (id == "Router identity" || id == "Version / net ID") return OpenOverlay (Overlay::RouterInfo);
			if (id == "Tunnels in / out / transit" || id == "Tunnel creation success") return SelectTab (Tab::Tunnels);
			if (id == "Daemon log level") return SelectTab (Tab::Logs);
		}
		if (m_Tab == Tab::Config) return HandleKey (terminal::KEY_ENTER);
		if (m_Tab == Tab::Services)
		{
			const auto * item = SelectedTunnelService ();
			if (action == Edit && item)
				return BeginPrompt (PromptKind::ManagedName, "Managed service name: ", item->name);
			if (action == Edit && inTable && table.Selected ()->id.starts_with ("runtime/"))
				return BeginPrompt (PromptKind::ServiceSet, "Service id and state (sam|bob|i2cp|i2pcontrol ON|OFF): ",
					table.Selected ()->id.substr (8) + " ");
			if (action == Edit) return SetStatus ("Select an item before continuing", true);
			if (item && item->kind == "torrents" && m_Connected)
			{
				m_RequestedService = item->name;
				SelectTab (Tab::Torrents);
				m_TorrentTunnels.clear ();
				m_TorrentTunnel = -1;
				m_TorrentTunnelName.clear ();
				m_Torrents.clear ();
				m_TorrentView.clear ();
				m_TorrentsLoaded = false;
				LeaveTorrentDetails ();
				ResetTorrentAuxState ();
				return;
			}
		}
		if (m_Tab == Tab::Destinations && action == Edit) return HandleKey ('a');
		if (m_Tab == Tab::Status && action == Edit) return HandleKey ('w');
		if (m_Tab == Tab::Torrents && !m_TorrentDetails) return EnterTorrentDetails ();
		if (CursorInDetail () && m_TorrentDetailTab == TorrentDetailTab::Files) return Perform ({ Priority });
		if (CursorInDetail () && m_TorrentDetailTab == TorrentDetailTab::Trackers && action == Edit) return HandleKey ('t');
		if (m_SideFocus) { m_SideFocus = false; m_Zoom = false; return; }
		return Perform ({ SplitRight });
	case Visual:
	case Lines:
	case Mark:
		if (!inTable || !table.Selected ()) return SetStatus ("No matching rows", true);
		if (m_Tab == Tab::Logs) m_Follow = false;
		return table.BeginRegion (action == Visual ? ui::Mode::Visual : action == Lines ? ui::Mode::VisualLine : ui::Mode::Mark);
	case Exchange:
		table.Exchange ();
		return SyncSelection ();
	case Toggle: return ToggleRows ();
	case Copy:
	{
		if (!inTable || m_Tab == Tab::Logs || m_Tab == Tab::Config || m_Tab == Tab::Status
			|| (CursorInDetail () && (m_TorrentDetailTab == TorrentDetailTab::General
				|| m_TorrentDetailTab == TorrentDetailTab::Trackers)))
			return SetStatus ("Copy is disabled for sensitive content", true);
		auto copy = table.Copy ();
		if (!copy) return SetStatus ("Select up to 4096 bytes of plain text", true);
		m_Register = std::move (*copy);
		table.CancelRegion ();
		return SetStatus ("Copied locally. Use Insert in a text field.", false);
	}
	case Search:
	case Reverse:
	case Filter:
		if (!inTable) return SetStatus ("Search is unavailable in this panel", true);
		m_ReverseSearch = action == Reverse;
		if (!intent.argument.empty ())
		{
			if (m_Tab == Tab::Logs) m_Follow = false;
			if (action == Filter) ApplyFilter (intent.argument);
			else if (!table.Find (intent.argument, m_ReverseSearch)) SetStatus ("No matching rows", false);
			return SyncSelection ();
		}
		return OpenOverlay (action == Filter ? Overlay::Filter : Overlay::Search,
			action == Filter ? std::string_view (table.Filter ()) : std::string_view { });
	case FindCurrent:
	{
		if (!inTable || !table.Selected ()) return SetStatus ("No matching rows", false);
		auto & row = *table.Selected ();
		auto word = std::string_view (row.label);
		const auto begin = word.find_first_not_of (" >*");
		if (begin == word.npos) return;
		word.remove_prefix (begin);
		word = word.substr (0, word.find (' '));
		if (!table.Find (word, false)) return SetStatus ("No matching rows", false);
		[[fallthrough]];
	}
	case FindPrevious:
	case FindNext:
		if (!inTable || !table.RepeatSearch (action == FindPrevious, intent.count)) return SetStatus ("No matching rows", false);
		return SyncSelection ();
	case Clear:
		table.Find ({ }, false);
		ApplyFilter ({ });
		table.ClearMarks ();
		if (m_Tab == Tab::Logs) m_LogFilter.clear ();
		if (m_Tab == Tab::Torrents && !m_TorrentDetails)
		{
			m_Marked.clear ();
			if (!m_TorrentFilter.empty ()) HandleKey ('c');
		}
		return SyncSelection ();
	case Sort:
		if (m_Tab == Tab::Torrents && !m_TorrentDetails) return CycleTorrentSort ();
		if (inTable)
		{
			table.CycleSort ();
			if (m_Tab == Tab::Logs) m_Follow = false;
			SyncSelection ();
		}
		return;
	case LogPause:
		m_Follow = !m_Follow;
		if (m_Follow) table.Select (table.Count () - 1);
		return;
	case Wizard: return OpenOverlay (Overlay::Welcome);
	case About: return OpenOverlay (Overlay::About);
	case Help:
	case Bindings: return ShowHelp (ui::ParseProfile (intent.argument).value_or (m_Prefs.profile));
	case DescribeCommand: return OpenOverlay (Overlay::Reference, intent.argument);
	case DescribeKey: return OpenOverlay (Overlay::DescribeKey);
	case Messages: return OpenOverlay (Overlay::Messages);
	case Preferences: return OpenOverlay (Overlay::Preferences);
	case Palette: return OpenOverlay (Overlay::Palette);
	case CommandLine: return OpenOverlay (Overlay::Commands);
	case Dashboard: return SelectTab (Tab::Status);
	case Peers: return SelectTab (Tab::Peers);
	case Tunnels: return SelectTab (Tab::Tunnels);
	case NetDb: return SelectTab (Tab::NetDb);
	case RouterInfo: return OpenOverlay (Overlay::RouterInfo);
	case Services: return SelectTab (Tab::Services);
	case Torrents: return SelectTab (Tab::Torrents);
	case Logs: return SelectTab (Tab::Logs);
	case Destinations: return SelectTab (Tab::Destinations);
	case Config: return SelectTab (Tab::Config);
	case Connections: return SelectTab (Tab::Connections);
	case CreateTunnel: return HandleKey ('m');
	case EditNetwork:
		SelectTab (Tab::Status);
		return HandleKey ('w');
	case Save:
	case SaveQuit:
		if (SavePreferences (false) && action == SaveQuit) g_Stop = 1;
		return;
	case Export:
		SavePreferences (true);
		return;
	case Reload:
		if (m_Unsaved) return OpenOverlay (Overlay::Reload);
		return LoadPreferences (false);
	case Restore: return OpenOverlay (Overlay::Reset);
	case Language:
	case SwitchProfile:
	case Theme:
		if (intent.argument.empty ())
		{
			OpenOverlay (Overlay::Preferences);
			m_Choice = action == Language ? 2 : action == Theme ? 1 : 0;
			return;
		}
		if (action == SwitchProfile)
		{
			if (auto profile = ui::ParseProfile (intent.argument)) m_Prefs.profile = *profile;
			else return SetStatus ("Choose default, vi or emacs", true);
		}
		else if (action == Theme) m_Prefs.theme = intent.argument;
		else { m_Prefs.language = intent.argument; m_Prefs.ascii = false; }
		return ApplyPreferences (false);
	case Privacy: return TogglePrivacy ();
	case Mouse:
	case Numbers:
	case Set:
		if (action == Mouse) m_Prefs.mouse = !m_Prefs.mouse;
		else if (action == Numbers) m_Prefs.numbers = !m_Prefs.numbers;
		else if (!m_Prefs.Set (intent.argument)) return SetStatus ("Check the command and its arguments. Tab completes a name.", true);
		return ApplyPreferences (false);
	case AddMagnet:
	case AddFile:
	case Create:
	case Start:
	case Pause:
	case Verify:
	case Reannounce:
	case Files:
	case TorrentPeers:
	case Trackers:
	case Comments:
	case Properties:
	case Limits:
	case Catalog:
	case Priority:
	case Rate:
	case Remove:
	case RemoveFiles: return TransferAction (action);
	default: return SetStatus ("Unavailable in this view or with the current connection", true);
	}
}

// Bind the entire service page to the tickets the operator can see
// represented by name, endpoint and state. Tickets never enter the view.
std::string App::ServiceBatchCommand () const
{
	if (m_GroupAction != "start" && m_GroupAction != "stop" && m_GroupAction != "restart") return { };
	const auto first = m_Review.results.size ();
	const auto end = m_Review.End (m_ServiceGroup, ServiceGroupKey);
	if (end <= first || m_GroupPosition + 1 != end) return { };
	std::string command = "ADMIN TUNNEL-BATCH " + m_GroupAction + ":";
	for (size_t i = first; i < end; ++i)
	{
		const auto & item = m_ServiceGroup[i];
		if (!i2p::tui::TunnelTicket (item.ticket) || item.name.empty ()) return { };
		if (i != first) command.push_back (',');
		command += item.ticket;
	}
	return command;
}

void App::ApplyServiceBatch ()
{
	auto command = std::exchange (m_ReviewedServiceBatch, std::string { });
	if (command.empty () || !m_Connected || command != ServiceBatchCommand ())
		return SetStatus ("Batch unavailable. Refresh before retrying.", true);
	const size_t first = m_Review.results.size ();
	const size_t end = m_Review.End (m_ServiceGroup, ServiceGroupKey);
	std::string payload;
	const bool delivered = Request (command, payload, RequestMode::Write);
	const auto result = delivered ? ui::ServiceReply (payload, "batch") : std::string_view { };
	RefreshSoon ();
	if (!m_Review.Record (m_ServiceGroup.size (), end, result))
	{
		if (delivered && result == "accepted")
			SetStatus ("Batch pending. Refresh before retrying.", false);
		else if (delivered)
			SetStatus ("Batch unavailable. Refresh before retrying.", true);
	}
	m_GroupPosition = first;
}

std::string TunnelChangeText (const ui::TunnelReport::Entry & entry)
{
	auto label = [] (std::string_view token) -> std::string_view
	{
		if (token == "keep") return i2p::i18n::tr ("Unchanged tunnel");
		if (token == "add") return i2p::i18n::tr ("Add tunnel");
		if (token == "replace") return i2p::i18n::tr ("Replace tunnel");
		if (token == "remove") return i2p::i18n::tr ("Remove tunnel");
		if (token == "applied") return i2p::i18n::tr ("Change applied");
		if (token == "failed") return i2p::i18n::tr ("Change failed");
		if (token == "restored") return i2p::i18n::tr ("Service restored");
		if (token == "recovery-failed") return i2p::i18n::tr ("Recovery failed");
		if (token == "skipped") return i2p::i18n::tr ("Removal skipped");
		return { };
	};
	return std::string (label (entry.change)) + "  " + entry.name;
}

// Freeze facts when opening the prompt. Scrolling and resizing use
// these same fields even if a background snapshot arrives meanwhile.
void App::CapturePromptContext ()
{
	using i2p::i18n::tr;
	auto & context = m_PromptContext;
	context.clear ();
	m_ReviewedServiceBatch.clear ();
	switch (m_Prompt)
	{
	case PromptKind::ConfirmReloadTunnels:
		context.emplace_back (tr ("Tunnel reload preview"));
		for (const auto & entry : m_TunnelReport.Entries ()) context.push_back (TunnelChangeText (entry));
		break;
	case PromptKind::ConfirmServiceBatch:
	{
		m_ReviewedServiceBatch = ServiceBatchCommand ();
		context.emplace_back (m_GroupAction == "start" ? tr ("Start selected services")
				: m_GroupAction == "stop" ? tr ("Stop selected services") : tr ("Restart active services"));
		const auto end = m_Review.End (m_ServiceGroup, ServiceGroupKey);
		for (size_t i = m_Review.results.size (); i < end; ++i)
		{
			const auto & item = m_ServiceGroup[i];
			context.push_back (std::to_string (i + 1) + "/" + std::to_string (m_ServiceGroup.size ()) + "  "
				+ item.name + "  " + item.kind + "  " + item.endpoint + "  "
				+ std::string (tr (item.running ? "running" : "stopped")));
			if (!item.destination.empty ()) context.push_back (item.destination);
		}
		break;
	}
	case PromptKind::ConfirmManaged:
	case PromptKind::ConfirmRetire:
	{
		const auto & f = m_Profile;
		context.push_back (f[3] + "  " + f[4] + "  127.0.0.1:" + f[5] + "  I2P:" + f[6]);
		context.push_back (f[7]);
		context.push_back (std::string (tr ("Dedicated identity (1 persistent, 0 transient): ")) + f[8]);
		context.push_back (std::string (tr ("Start on load (1 yes, 0 no): ")) + f[9]);
		if (f[0] == "v3")
		{
			context.emplace_back (tr ("These records will be public. Never enter secrets. Restart the router "
									 "after changing records on an existing destination."));
			context.push_back ("LS2 " + f[22]);
			if (f[4].starts_with ("http"))
				context.push_back ("POST/PUT " + f[17] + "/" + f[18] + " " + f[19] + "s " + f[20] + "/" + f[21] + "s");
		}
		if (f[0] == "v4")
			context.push_back (std::string (tr ("Idle reduction / suspension (seconds)")) + "  " + f[17] + " / " + f[18]);
		if (f[0] != "v1")
		{
			std::string policy (tr ("Sessions / hops / quantities / second port / TLS"));
			for (size_t i = 10; i < 17; ++i) policy += " " + f[i];
			context.push_back (std::move (policy));
		}
		if ((f[7] == "-" && f[6] != "0") || f[4] == "streamrclient")
			context.emplace_back (tr ("Server publishes the authorized loopback backend."));
		break;
	}
	case PromptKind::ConfirmPool:
		if (m_PoolSelection < m_Pools.size ())
		{
			context.emplace_back (tr ("Hops, variance, quantity · inbound then outbound"));
			context.push_back ("#" + std::to_string (m_PoolOffset + m_PoolSelection + 1) + "  "
				+ m_Pools[m_PoolSelection].shape + " -> " + m_PoolDraft);
			context.emplace_back (tr ("Future builds only. Fewer hops can reduce privacy."));
		}
		break;
	case PromptKind::ChooseAgent:
	case PromptKind::ConfirmAgent:
	case PromptKind::ConfirmHTTPGzip:
	case PromptKind::ConfirmListenerTLS:
		context = { m_ServiceHeading, m_ServiceDetail };
		break;
	case PromptKind::ConfirmConfig: context.push_back (m_ConfigPreview); break;
	case PromptKind::ConfirmPlan: context.push_back (m_PlanPreview); break;
	case PromptKind::ConfirmRemove:
	case PromptKind::ConfirmRemoveFiles:
		context.push_back (std::string (tr ("Session")) + "  " + m_PendingTunnelName);
		context.push_back ("#" + std::to_string (m_PendingTorrentId) + "  BTIH  " + m_PendingInfoHash);
		break;
	case PromptKind::ConfirmRemoveAll:
	case PromptKind::ConfirmRemoveAllFiles:
		context.push_back (std::string (tr ("Session")) + "  #" + std::to_string (m_PendingTorrentTunnel));
		break;
	case PromptKind::ConfirmBatch:
		context.push_back (std::string (tr ("Session")) + "  " + m_PendingTunnelName);
		for (const auto & [id, mark] : m_Marked)
			context.push_back ("#" + std::to_string (id) + "  " + mark.name + "  BTIH  " + mark.hash);
		break;
	case PromptKind::ConfirmFiles:
		context.push_back (m_TorrentDetail.info.name);
		context.push_back ("BTIH  " + m_TorrentDetail.info.hash);
		context.push_back (m_FileBatch);
		break;
	default: break;
	}
}

/// @brief Run the render/input loop until the stop flag is published.
///
/// The console thread owns the model, editor, timers and terminal.
/// The IPC thread borrows one client for one background read at a time.
///
/// @return Always 0; transport or protocol problems appear in the UI.
/// @pre terminal::Init() succeeded and the process locale provides a
///      UTF-8 LC_CTYPE on POSIX for the renderer's column widths.
/// @post Drawing has stopped; the caller must still call
/// terminal::Shutdown() to restore the screen and input modes.
int App::Run ()
{
	LoadPreferences (true);
	MaybeShowWelcome ();
	while (!g_Stop)
	{
		Collect ();
		ConnectIfNeeded ();
		ExpireInput (Clock::now ());
		if (m_Dirty) Draw ();
		Refresh ();

		const bool active = m_Channel.Busy () || m_Prefs.keymap.Pending () || m_InputBuffer.Pending () || m_Command.Pending ();
		const int key = terminal::ReadKey (active ? 40 : 200);
		if (key == terminal::KEY_RESIZE)
		{
			m_Armed = false;
			m_PromptPages.Reset ();
			m_Frame.Invalidate ();
			m_Dirty = true;
			continue;
		}
		// Consume a key against the last displayed snapshot. Collecting
		// the next reply here could silently redirect a selected action.
		if (key != terminal::KEY_NONE) Dispatch (key);
	}
	return 0;
}

/// @brief Retry disconnected clients at most every two seconds.
///
/// A successful connect resets the auxiliary torrent state so rows from
/// the previous daemon instance can never be shown against a new one,
/// and schedules an immediate snapshot pass. Draw renders failures as
/// error text rather than exceptions or modal dialogs.
///
/// @post Success sets `m_Connected` and resets refresh deadlines.
void App::ConnectIfNeeded ()
{
	if (!m_AwaitingRestart.empty () && std::chrono::steady_clock::now () >= m_RestartDeadline)
	{
		m_AwaitingRestart.clear ();
		SetStatus ("Restart not confirmed", true);
	}
	if (m_Connected || m_Channel.Busy () || m_Curtain) return;
	auto now = std::chrono::steady_clock::now ();
	if (now < m_NextConnect) return;
	m_NextConnect = now + 2s;

	m_Connecting = m_Channel.Connect ();
	m_Dirty = true;
}

void App::Connected ()
{
	const auto now = Clock::now ();
	// Snapshot-bound prompts and selections belong to the old connection
	// generation. Drop the prompt before publishing the new connection so
	// a stale ticket or revision can never be confirmed against a new
	// daemon instance.
	if (m_Prompt != PromptKind::None) CancelPrompt ();
	ResetForReconnect ();
	m_Connected = true;
	m_Error.clear ();
	m_NextRefresh = now;
	m_NextTabRefresh = now;
	m_NextLogs = now;
	m_NextNetDbList = now;
	m_NextBanStatus = now;
	m_NextBlocklist = now;
	m_NextSybil = now;
	m_NextDestinationsAux = now;
	m_NextRuntimeServices = now;
	ScheduleTorrentRefresh (true);
	SetStatus ("connected to daemon", false);
	m_Dirty = true;
}

/// @brief Clear per-daemon snapshots before a new connection is used.
///
/// A restarted or different daemon may have different peers, tunnels,
/// services, address-book entries, configuration and log sequences.
/// Keeping a previous snapshot under a new connection would present old
/// rows as live; restarting log cursors from zero avoids discarding new
/// records when the new uptime happens to be larger than the last
/// observed value.
void App::ResetForReconnect ()
{
	if (Searching () || CommandEntry () || m_Overlay == Overlay::Messages || m_Overlay == Overlay::DescribeKey)
		CloseOverlay ();
	m_History.Clear ();
	m_Error.clear ();
	m_Profile.fill ({ });
	m_ProfileColumn = 0;
	m_PlanPreview.clear ();
	m_ObservedRates.clear ();
	m_PreviousPlan.reset ();
	m_ActivePlan = { };
	m_StoredPlan = { };
	m_DraftPlan = { };
	m_Lost.fill (false);
	m_DetailId.clear ();
	m_DetailTop = 0;
	m_SideFocus = m_Zoom = false;
	m_Register.clear ();
	m_SearchHistory.clear ();
	m_Notices.clear ();
	m_Tables = { };
	m_Navigation = { };
	m_Restore.reset ();
	m_TableRow = -1;
	m_Scrolls.fill (0);
	m_Follow = true;
	m_Prefs.keymap.CancelSequence ();
	m_StateLoaded = m_PeersLoaded = m_TunnelsLoaded = false;
	m_DestinationsLoaded = m_ServicesLoaded = m_LogsLoaded = false;
	m_State.clear ();
	m_NetDb.clear ();
	m_Blocklist.clear ();
	m_BlocklistLoaded = false;
	m_SybilState.clear ();
	m_SybilRows.clear ();
	m_SybilLoaded = false;
	m_SybilIncludeAll = false;
	m_WatchedBan.clear ();
	m_BanProgress.clear ();
	m_Trust.clear ();
	m_AccessTicket.clear ();
	m_AccessIndex = 0;
	m_TrustOffset = 0;
	m_ShowTrust = m_ShowAccess = false;
	m_PreviousFamily.clear ();
	m_PendingFamily.clear ();
	m_SaveFamily = false;
	m_PendingReseed.clear ();
	m_DirectoryFilter = "all";
	m_DirectorySignature = m_DirectoryCrypto = 0;
	m_DirectoryOffset = m_DirectoryRevision = m_DirectoryTotal = 0;
	m_DirectoryPartial = false;
	m_NetDbRouters.clear ();
	m_NetDbLeaseSets.clear ();
	m_NetDbRoutersLoaded = m_NetDbLeaseSetsLoaded = false;
	m_Config.clear ();
	m_ConfigSchema = 0;
	m_ConfigReadOnly = true;
	m_ConfigLoaded = false;
	m_ConfigSelection = 0;
	m_ConfigKey.clear ();
	m_ConfigProposal.clear ();
	m_ConfigTicket.clear ();
	m_ConfigPreview.clear ();
	m_NoteCommand.clear ();
	m_PrivateRevision.clear ();
	m_PrivateChange.clear ();
	m_Reviews.clear ();
	m_ReviewIndex = 0;
	ClearConflictState ();
	m_ReviewPreview.clear ();
	m_HostsTicket.clear ();
	m_HostsFilter.clear ();
	m_HostsBytes = 0;
	m_HostsExport = false;
	m_BookSearch.clear ();
	m_BookNext.clear ();
	m_PendingAddressName.clear ();
	m_PendingAddressDestination.clear ();
	m_ReplaceRevision = 0;
	m_PendingCommentId.clear ();
	m_LastAdminOutcome.clear ();
	m_Peers.clear ();
	m_Connections.clear ();
	m_Tunnels.clear ();
	m_PeersTruncated = m_ConnectionsTruncated = m_TunnelsTruncated = false;
	m_PeersTotal = m_ConnectionsTotal = m_TunnelsTotal = 0;
	m_LocalDestinations.clear ();
	m_AddressBookRows.clear ();
	m_BlockedAddresses.clear ();
	m_Subscriptions.clear ();
	m_AddressBookNames.clear ();
	m_Services.clear ();
	m_RuntimeServices.clear ();
	m_TunnelServices.clear ();
	m_ServiceGroup.clear ();
	m_ServiceSelection = m_ServiceOffset = m_ServiceTotal = 0;
	m_PoolsOpen = false;
	m_PoolsMore = false;
	m_Pools.clear ();
	m_PoolOffset = m_PoolSelection = 0;
	m_PoolDraft.clear ();
	m_PoolApply.clear ();
	m_GroupAction.clear ();
	m_GroupPosition = 0;
	m_Review = { };
	m_ServiceDetail.clear ();
	m_ServiceHeading.clear ();
	m_IdentityArt.Close ();
	m_AgentApply.clear ();
	m_GzipApply.clear ();
	m_TLSService.clear ();
	m_TLSName.clear ();
	m_TLSApply.clear ();
	m_TunnelReport = { };
	m_TunnelPosition = 0;
	m_Logs.clear ();
	m_ShowEvents = false;
	m_EventFloor = 0;
	m_EventGeneration = 0;
	m_LastLogSequence = 0;
	m_LastUptime = 0;
	m_LogsLoaded = false;
	m_WindowPreview.clear ();
	m_DaemonLogLevel = "info";
	m_NextHistorySample = { };
	m_InHistory.clear ();
	m_OutHistory.clear ();
	m_TorrentTunnels.clear ();
	m_RequestedService.clear ();
	m_TorrentTunnel = -1;
	m_TorrentTunnelName.clear ();
	m_Torrents.clear ();
	m_TorrentView.clear ();
	m_TorrentsLoaded = false;
	m_TorrentSelection = m_TorrentScroll = 0;
	m_TorrentDetails = false;
	m_TorrentDetail = TorrentDetail { };
	m_TorrentDetailTab = TorrentDetailTab::General;
	m_TorrentDetailScroll = 0;
	m_Marked.clear ();
	m_PendingBatch.clear ();
	m_BatchReport.clear ();
	m_MarkedFiles.clear ();
	m_FileBatch.clear ();
	m_PendingPolicy.clear ();
	m_FetchPreview.clear ();
	m_WebChoices.clear ();
	m_WebOffset = m_WebTotal = 0;
	m_TorrentCommentOffset = 0;
	m_PendingTorrentId = m_PendingTorrentTunnel = -1;
	m_RemovalRevision = 0;
	m_PendingTorrentName.clear ();
	m_PendingTrackerHash.clear ();
	m_PendingTrackerRevision = 0;
	m_PendingInfoHash.clear ();
	m_PendingFileRevision = m_MarkedFileRevision = 0;
	m_PendingServiceTicket.clear ();
	ResetTorrentAuxState ();
	m_Scroll = 0;
	m_NetDbScroll = 0;
	m_Dirty = true;
}

/// @brief Switch the active view and schedule its first refresh.
///
/// The shared state and tab timers are independent; resetting only the
/// selected tab's deadline makes the new panel load on the next loop
/// turn while keeping the console responsive between requests.
void App::SelectTab (Tab tab)
{
	if (tab != m_Tab)
	{
		if (m_Recording) m_Navigation.Visit (Capture ());
		m_Scrolls[static_cast<size_t> (m_Tab)] = m_Scroll;
		Current ().CancelRegion ();
		m_Restore.reset ();
		m_DetailTop = 0;
		m_TableRow = -1;
		m_SideFocus = false;
		m_Zoom = false;
		m_Prefs.keymap.CancelSequence ();
		if (!m_GlobalSnapshot) m_Consume = { };
	}
	if (tab != Tab::Destinations) ClearConflictState ();
	if (tab != Tab::Torrents) m_RequestedService.clear ();
	m_Tab = tab;
	m_Scroll = m_Scrolls[static_cast<size_t> (tab)];
	const auto now = std::chrono::steady_clock::now ();
	m_NextTabRefresh = now;
	if (tab == Tab::Torrents) ScheduleTorrentRefresh (true);
	if (tab == Tab::NetDb)
	{
		m_NextNetDbList = now;
		m_NextBanStatus = now;
		m_NextBlocklist = now;
		m_NextSybil = now;
	}
	if (tab == Tab::Logs) m_NextLogs = now;
	if (tab == Tab::Destinations) m_NextDestinationsAux = now;
	if (tab == Tab::Services) m_NextRuntimeServices = now;
	if (tab == Tab::Services || tab == Tab::Connections) m_NextRefresh = now;
	m_Dirty = true;
}

/// @brief Schedule the active panel and state for the next loop turn.
/// Used after an accepted administrative write so the view reflects the
/// daemon without an optimistic local edit.
void App::RefreshSoon ()
{
	const auto now = std::chrono::steady_clock::now ();
	m_NextRefresh = now;
	m_NextTabRefresh = now;
	if (m_Tab == Tab::Logs) m_NextLogs = now;
	if (m_Tab == Tab::NetDb)
	{
		m_NextNetDbList = now;
		m_NextBanStatus = now;
		m_NextBlocklist = now;
		m_NextSybil = now;
	}
	if (m_Tab == Tab::Destinations) m_NextDestinationsAux = now;
	if (m_Tab == Tab::Services) m_NextRuntimeServices = now;
}

/// Submit a bounded read to the sole outstanding request slot.
/// Collect invokes the consumer on the UI thread after a successful
/// reply. A canceled or stale read cannot update the reviewed model.
/// Optional companion snapshots may suppress remote error notices.
void App::Snapshot (std::string command, Consumer consumer, bool report)
{
	const bool global = command == "STATE";
	if (!m_Channel.Read (std::move (command))) return;
	m_GlobalSnapshot = global;
	m_ReportSnapshot = report;
	m_Consume = std::move (consumer);
}

bool App::Collect (bool discard)
{
	auto response = m_Channel.Take (discard);
	if (!response) return true;
	if (m_Connecting)
	{
		m_Connecting = false;
		m_Dirty = true;
		if (!*response)
		{
			m_Error = response->error ().message;
			m_NextConnect = Clock::now () + 2s;
			return false;
		}
		Connected ();
		return true;
	}
	auto consumer = std::exchange (m_Consume, Consumer { });
	std::string payload;
	if (!Receive (std::move (*response), payload, m_ReportSnapshot && !discard && consumer))
	{
		if (!m_GlobalSnapshot && m_TunnelReport.Loading ()) m_TunnelReport = { };
		return m_Connected;
	}
	if (!discard && consumer) consumer (payload);
	return true;
}

bool App::Request (std::string_view command, std::string & payload, RequestMode mode)
{
	// Administrative actions run against the reviewed model. Drain the
	// previous read without applying its rows. Never reconnect and replay.
	if (!m_Connected || !Collect (true))
	{
		if (mode == RequestMode::Write) SetStatus ("daemon is not connected", true);
		return false;
	}
	auto response = m_Client.Request (command);
	const bool uncertain = mode == RequestMode::Write && !response && response.error ().MayHaveApplied ();
	if (Receive (std::move (response), payload, mode != RequestMode::Quiet && !uncertain)) return true;
	if (uncertain)
		SetStatus ("Outcome unknown, check before retrying", true);
	return false;
}

bool App::Receive (Channel::Reply response, std::string & payload, bool reportRemoteError)
{
	if (!response)
	{
		const auto & error = response.error ();
		if (error.kind == i2p::tui::RequestErrorKind::Remote)
		{
			// A remote refusal leaves the connection usable. Filter
			// its explanation before copying it into the status bar.
			// Optional companion snapshots pass false so an older daemon
			// does not leave a permanent error in the status bar.
			if (reportRemoteError)
				SetStatus (std::string (i2p::tui::ErrorCodeName (error.code)) + ": "
					+ i2p::tui::RemoteDiagnostic (error.message), true);
			return false;
		}
		if (error.kind == i2p::tui::RequestErrorKind::Local)
		{
			// Nothing was written and the channel is still aligned.
			if (reportRemoteError) SetStatus (error.message, true);
			return false;
		}
		m_Error = error.message;
		m_Connected = false;
		if (CommandEntry () || Searching () || m_Overlay == Overlay::DescribeKey) CloseOverlay (true);
		m_Prefs.keymap.CancelSequence ();
		m_History.Clear ();
		m_TunnelReport = { };
		m_Client.Disconnect ();
		m_NextConnect = std::chrono::steady_clock::now () + 2s;
		m_Dirty = true;
		return false;
	}
	payload = std::move (*response);
	return true;
}

/// @brief Fetch one due snapshot for the active tab.
///
/// At most one asynchronous read is outstanding. The console owns
/// completion and drops results for an obsolete tab. STATE, logs,
/// NetDb pages and address-book auxiliaries keep independent deadlines.
/// The oldest due snapshot wins even if every request takes longer than
/// the interval between consecutive STATE updates.
///
/// Only the primary snapshot of a panel sets its `*Loaded` flag. A
/// failed request never marks a panel as refreshed, and a transport
/// failure stops the tick so the real error is not overwritten by a
/// follow-up NotConnected result.
///
/// @pre `m_Connected` is true; otherwise this is a no-op.
void App::Refresh ()
{
	if (!m_Connected || m_Channel.Busy () || m_Curtain) return;
	using Source = i2p::tui::SnapshotSource;
	const auto now = Clock::now ();
	i2p::tui::SnapshotSchedule schedule (now);
	schedule.Include (Source::State, m_NextRefresh);
	// Keep the target and the result set fixed during input.
	if (!CommandEntry () && !Searching () && m_Prompt == PromptKind::None)
	{
		switch (m_Tab)
		{
		case Tab::Logs:
			schedule.Include (Source::Logs, m_NextLogs);
			break;
		case Tab::Torrents:
			schedule.Include (Source::Sessions, m_NextTorrentTunnels);
			if (m_TorrentTunnel >= 0)
			{
				if (m_TorrentDetails) schedule.Include (Source::Detail, m_NextTorrentDetail);
				schedule.Include (Source::Transfers, m_NextTorrentList);
				schedule.Include (Source::Rates, m_NextTorrentSession);
				schedule.Include (Source::Dht, m_NextTorrentDht);
			}
			break;
		case Tab::Peers:
		case Tab::Connections:
		case Tab::Tunnels:
		case Tab::NetDb:
		case Tab::Config:
		case Tab::Services:
		case Tab::Destinations:
			schedule.Include (Source::Primary, m_NextTabRefresh);
			break;
		default: break;
		}
		if (m_Tab == Tab::NetDb && !m_ShowTrust)
		{
			if (!m_WatchedBan.empty ()) schedule.Include (Source::Bans, m_NextBanStatus);
			schedule.Include (Source::Directory, m_NextNetDbList);
			if (NetDbOverviewVisible ())
			{
				schedule.Include (Source::Blocklist, m_NextBlocklist);
				schedule.Include (Source::Sybil, m_NextSybil);
			}
		}
		if (m_Tab == Tab::Destinations) schedule.Include (Source::Addresses, m_NextDestinationsAux);
		if (m_Tab == Tab::Services) schedule.Include (Source::RuntimeServices, m_NextRuntimeServices);
	}
	const auto due = schedule.Next ();
	if (m_Tab == Tab::Services && m_TunnelReport.Loading () && now < m_NextRefresh)
		return ReadTunnelReport ();
	if (due == Source::Idle) return;
	if (due == Source::State)
	{
		m_NextRefresh = now + 2s;
		Snapshot ("STATE", [this] (const auto & payload)
		{
		ParseState (payload);
		m_StateLoaded = true;
		if (!m_AwaitingRestart.empty ())
		{
			const auto & generation = Field ("restart.generation");
			if (i2p::util::SupervisedRestart::ValidGeneration (generation) && generation != m_AwaitingRestart)
			{
				m_AwaitingRestart.clear ();
				SetStatus ("Connected to a new router generation", false);
			}
			else if (Field ("restart.pending") != "1" && Field ("restart.starting") != "1")
			{
				m_AwaitingRestart.clear ();
				SetStatus ("Restart not confirmed", true);
			}
		}
		});
		return;
	}

	if (due == Source::Logs)
	{
		m_NextLogs = now + 1s;
		const std::string command = "LOGS " + std::to_string (m_LastLogSequence) + " 200";
		Snapshot (command, [this] (const auto & payload)
		{
			ParseLogs (payload);
			m_LogsLoaded = true;
		});
		return;
	}

	if (m_Tab == Tab::Torrents)
	{
		RefreshTorrents (now, due);
		return;
	}

	if (due == Source::RuntimeServices)
	{
		// TUNNEL-LIST omits configured states. SERVICES limits only
		// the legacy rows. One is sufficient for all four runtime rows.
		m_NextRuntimeServices = now + 4s;
		Snapshot ("SERVICES 1", [this] (const auto & payload)
		{
			m_RuntimeServices = i2p::tui::ParseRuntimeServices (payload);
			m_Dirty = true;
		});
		return;
	}

	if (due == Source::Primary)
	{
		m_NextTabRefresh = now + 2s;
		switch (m_Tab)
		{
		case Tab::Peers:
			Snapshot ("PEERS 200", [this] (const auto & payload)
			{
				ParsePeers (payload);
				m_PeersLoaded = true;
			});
			break;
		case Tab::Connections:
			Snapshot ("CONNECTIONS 200", [this] (const auto & payload) { ParseConnections (payload); });
			break;
		case Tab::Tunnels:
			Snapshot ("TUNNELS", [this] (const auto & payload)
			{
				ParseTunnels (payload);
				m_TunnelsLoaded = true;
			});
			break;
		case Tab::NetDb:
			if (m_ShowTrust)
			{
				Snapshot (m_ShowAccess ? "ACCESS-LIST" : "TRUST " + std::to_string (m_TrustOffset),
					[this] (const auto & payload)
				{
					m_Trust = ParseFieldMap (payload);
					if (m_AccessIndex >= ToU64 (MapValue (m_Trust, "count"))) m_AccessIndex = 0;
					if (m_TrustOffset >= ToU64 (MapValue (m_Trust, "total"))) m_TrustOffset = 0;
					m_Dirty = true;
				});
			}
			else Snapshot ("NETDB", [this] (const auto & payload) { ParseNetDb (payload); });
			break;
		case Tab::Config:
			Snapshot ("CONFIG", [this] (const auto & payload) { ParseConfig (payload); });
			break;
		case Tab::Services:
			Snapshot ("TUNNEL-LIST " + std::to_string (m_ServiceOffset), [this] (const auto & payload)
			{
				ParseServices (payload);
				m_ServicesLoaded = true;
			});
			break;
		case Tab::Destinations:
			Snapshot ("DESTINATIONS", [this] (const auto & payload)
			{
				ParseDestinations (payload);
				m_DestinationsLoaded = true;
			});
			break;
		default: break;
		}
		return;
	}

	if (m_Tab == Tab::NetDb && !m_ShowTrust)
	{
		if (due == Source::Bans)
		{
			m_NextBanStatus = now + 2s;
			m_BanProgress.clear ();
			Snapshot ("NETDB-BAN-STATUS " + m_WatchedBan, [this] (const auto & payload)
			{
				const auto fields = Split (payload, '|');
				if (fields.size () == 4 && ToU64 (fields[0]))
				{
					const auto phase = fields[1];
					m_BanProgress = "#" + std::to_string (ToU64 (fields[0])) + " " + std::to_string (ToU64 (fields[2]))
						+ "/" + std::to_string (ToU64 (fields[3])) + " ";
					if (phase == "closed" && fields[2] == fields[3])
						m_BanProgress += i2p::i18n::tr ("Sessions closed");
					else if (phase == "pending")
						m_BanProgress += i2p::i18n::tr ("Closure pending");
					else
						m_BanProgress += i2p::i18n::tr ("Closure not confirmed");
				}
				else
					m_BanProgress = i2p::i18n::tr ("No closure ticket");
			});
			return;
		}
		if (due == Source::Directory)
		{
			m_NextNetDbList = now + 5s;
			auto filter = m_DirectoryFilter;
			if (m_NetDbView == NetDbView::Routers)
				filter += ":" + std::string (i2p::tui::RouterFilter::signatures[m_DirectorySignature]) + ":"
					+ std::string (i2p::tui::RouterFilter::encryption[m_DirectoryCrypto]);
			const auto command
				= std::string (m_NetDbView == NetDbView::Routers ? "NETDB-PAGE routers " : "NETDB-PAGE leases ")
				+ filter + " " + std::to_string (m_DirectoryOffset) + " "
				+ std::to_string (m_DirectoryOffset ? m_DirectoryRevision : 0);
			Snapshot (command, [this] (const auto & payload)
			{
				const auto fields = ParseFieldMap (payload);
				m_DirectoryTotal = ToU64 (MapValue (fields, "page.total"));
				m_DirectoryRevision = ToU64 (MapValue (fields, "page.revision"));
				m_DirectoryPartial = MapValue (fields, "page.partial") == "1";
				if (MapValue (fields, "page.stale") == "1")
				{
					m_DirectoryOffset = 0;
					m_Scroll = 0;
					m_NextNetDbList = Clock::now ();
				}
				if (m_NetDbView == NetDbView::Routers)
					ParseNetDbRouters (payload);
				else
					ParseNetDbLeaseSets (payload);
			});
			return;
		}
		if (due == Source::Blocklist)
		{
			m_NextBlocklist = now + 10s;
			Snapshot ("BLOCKLIST 200", [this] (const auto & payload) { ParseBlocklist (payload); }, false);
			return;
		}
		if (due == Source::Sybil)
		{
			m_NextSybil = now + 10s;
			Snapshot ("SYBIL 200", [this] (const auto & payload) { ParseSybil (payload); }, false);
			return;
		}
	}

	if (due == Source::Addresses)
	{
		m_NextDestinationsAux = now + 6s;
		const int section = m_DestinationsAux;
		m_DestinationsAux = (m_DestinationsAux + 1) % 3;
		switch (section)
		{
		case 0:
			Snapshot ("ADDRESSBOOK 200", [this] (const auto & payload) { ParseAddressBook (payload); }, false);
			break;
		case 1:
			Snapshot ("ADDRESSBOOK-BLOCKED 200", [this] (const auto & payload) { ParseBlockedAddresses (payload); }, false);
			break;
		default:
			Snapshot ("ADDRESSBOOK-SUBSCRIPTIONS 16", [this] (const auto & payload) { ParseSubscriptions (payload); }, false);
			break;
		}
	}
}

/// @brief Rotate polling of torrent tunnels and selected-tunnel data.
///
/// The caller has chosen exactly one due source. With no tunnel selected
/// the only eligible request is discovery of the available sessions.
///
/// @param now Monotonic timestamp sampled once by the caller.
/// @param due Eligible request with the earliest refresh deadline.
void App::RefreshTorrents (std::chrono::steady_clock::time_point now, i2p::tui::SnapshotSource due)
{
	using Source = i2p::tui::SnapshotSource;
	if (due == Source::Sessions)
	{
		m_NextTorrentTunnels = now + 5s;
		Snapshot ("TORRENT-TUNNELS", [this] (const auto & payload) { ParseTorrentTunnels (payload); });
		return;
	}
	if (m_TorrentTunnel < 0) return;

	if (due == Source::Transfers)
	{
		m_NextTorrentList = now + 2s;
		const auto page = m_ListCursor ? m_ListPage : TorrentPageCursor { };
		auto command = page.Request (m_TorrentTunnel, 0, "list") + " " + std::to_string (m_ListCursor) + " "
			+ SortName (m_TorrentSort) + (m_TorrentSortDescending ? " desc" : " asc");
		if (!m_ListCursor && !m_TorrentFilter.empty ()) command += " " + m_TorrentFilter;
		Snapshot (command, [this] (const auto & payload) { ParseTorrents (payload); });
		return;
	}
	if (due == Source::Rates)
	{
		m_NextTorrentSession = now + 5s;
		std::string command = "TORRENT-SESSION " + std::to_string (m_TorrentTunnel);
		Snapshot (command, [this] (const auto & payload) { ParseTorrentSession (payload); });
		return;
	}
	if (due == Source::Dht)
	{
		m_NextTorrentDht = now + 5s;
		std::string command = "TORRENT-DHT " + std::to_string (m_TorrentTunnel);
		Snapshot (command, [this] (const auto & payload) { ParseTorrentDht (payload); });
		return;
	}
	if (due == Source::Detail)
	{
		m_NextTorrentDetail = now + 2s;
		auto selected = SelectedTorrent ();
		int id = selected ? selected->id : m_TorrentDetail.info.id;
		if (id < 0) return;
		if (m_TorrentDetailTab != TorrentDetailTab::General && m_TorrentDetailTab != TorrentDetailTab::Comments)
		{
			const auto section = m_TorrentDetailTab == TorrentDetailTab::Files ? "files"
				: m_TorrentDetailTab == TorrentDetailTab::Peers				   ? "peers"
																			   : "trackers";
			Snapshot (m_DetailPage.Request (m_TorrentTunnel, id, section),
				[this, id, tab = m_TorrentDetailTab] (const auto & payload)
				{
					if (m_TorrentDetails && tab == m_TorrentDetailTab && CurrentSelectedId () == id)
						ParseTorrentDetail (payload, false);
				});
			return;
		}
		std::string command = "TORRENT-DETAIL " + std::to_string (m_TorrentTunnel) + " " + std::to_string (id);
		// The daemon emits at most one bounded comment page per response, so
		// the request carries the page explicitly. Offset 0 with the default
		// size keeps the pre-paging request line for the common case.
		if (m_TorrentCommentOffset > 0)
			command += " " + std::to_string (m_TorrentCommentOffset) + " "
				+ std::to_string (i2p::tui::MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST);
		Snapshot (command, [this, id, tab = m_TorrentDetailTab] (const auto & payload)
		{
			if (m_TorrentDetails && tab == m_TorrentDetailTab && CurrentSelectedId () == id)
				ParseTorrentDetail (payload, true);
		});
	}
}

void App::ParseState (const std::string & payload)
{
	m_State.clear ();
	for (auto line : Split (payload, '\n'))
	{
		if (line.empty ()) continue;
		auto equals = line.find ('=');
		if (equals == std::string_view::npos) continue;
		auto name = std::string (line.substr (0, equals));
		if (name.size () > i2p::tui::MAX_FIELD_NAME) continue;
		m_State[name] = BoundUtf8 (i2p::tui::UnescapeValue (line.substr (equals + 1)), 8192);
	}

	auto appendHistory = [] (std::deque<uint32_t> & history, std::string_view value)
	{
		history.push_back (static_cast<uint32_t> (std::min<uint64_t> (ToU64 (value), UINT32_MAX)));
		while (history.size () > 60) history.pop_front ();
	};
	if (m_State.contains ("log.level"))
		m_DaemonLogLevel = std::string (DaemonLogLevelName (ToInt (m_State["log.level"])));
	if (m_State.contains ("router.uptime"))
	{
		const uint64_t uptime = ToU64 (m_State["router.uptime"]);
		// A new daemon instance restarts its log sequence at 1. Without this
		// reset the Logs view remains frozen forever after a router restart.
		if (m_LastUptime != 0 && uptime < m_LastUptime)
		{
			m_NextHistorySample = { };
			m_InHistory.clear ();
			m_OutHistory.clear ();
			m_Logs.clear ();
			m_EventFloor = 0;
			m_LastLogSequence = 0;
		}
		m_LastUptime = uptime;
	}
	// STATE can arrive much faster than the rolling 15-second
	// measurement. Do not plot each poll as another time interval.
	const auto sample = Clock::now ();
	if (sample >= m_NextHistorySample && m_State.contains ("bandwidth.in15") && m_State.contains ("bandwidth.out15"))
	{
		if (sample > m_NextHistorySample + 15s)
		{
			m_InHistory.clear ();
			m_OutHistory.clear ();
		}
		appendHistory (m_InHistory, m_State["bandwidth.in15"]);
		appendHistory (m_OutHistory, m_State["bandwidth.out15"]);
		m_NextHistorySample = sample + 15s;
	}
	m_Dirty = true;
}

void App::ParseNetDb (const std::string & payload)
{
	m_NetDb.clear ();
	for (auto line : Split (payload, '\n'))
	{
		if (line.empty ()) continue;
		auto equals = line.find ('=');
		if (equals == std::string_view::npos) continue;
		auto name = std::string (line.substr (0, equals));
		if (name.size () > i2p::tui::MAX_FIELD_NAME) continue;
		m_NetDb[name] = BoundUtf8 (i2p::tui::UnescapeValue (line.substr (equals + 1)), 8192);
	}
	m_Dirty = true;
}

void App::ParseNetDbRouters (const std::string & payload)
{
	m_NetDbRouters.clear ();
	for (auto line : Split (payload, '\n'))
	{
		if (!line.starts_with ("netdb.router=")) continue;
		auto value = i2p::tui::UnescapeValue (line.substr (13));
		auto parts = Split (value, '|');
		if (parts.size () != 8 && parts.size () != 11 && parts.size () != 12) continue;
		NetDbRouterRow row;
		if (parts.size () == 12 && parts[11].size () <= 11
			&& parts[11].find_first_not_of ("0123456789/") == std::string_view::npos)
			row.types = parts[11];
		if (parts.size () >= 11)
			row.profile = SanitizeText (std::string (parts[8])) + " +" + std::to_string (ToU64 (parts[9])) + " -"
				+ std::to_string (ToU64 (parts[10]));
		row.hash = std::string (parts[0]);
		row.version = ToLong (parts[1]);
		row.caps = ToLong (parts[2]);
		row.floodfill = parts[3] == "1";
		row.v4 = parts[4] == "1";
		row.v6 = parts[5] == "1";
		row.timestamp = ToU64 (parts[6]);
		row.reachable = parts[7] == "1";
		m_NetDbRouters.push_back (std::move (row));
		if (m_NetDbRouters.size () >= i2p::tui::MAX_NETDB_RECORDS_PER_REQUEST) break;
	}
	std::sort (m_NetDbRouters.begin (), m_NetDbRouters.end (),
		[] (const NetDbRouterRow & left, const NetDbRouterRow & right) { return left.hash < right.hash; });
	m_NetDbRoutersLoaded = true;
	m_Dirty = true;
}

void App::ParseNetDbLeaseSets (const std::string & payload)
{
	m_NetDbLeaseSets.clear ();
	for (auto line : Split (payload, '\n'))
	{
		if (!line.starts_with ("netdb.leaseset=")) continue;
		auto value = i2p::tui::UnescapeValue (line.substr (15));
		auto parts = Split (value, '|');
		if (parts.size () != 7) continue;
		NetDbLeaseSetRow row;
		row.hash = std::string (parts[0]);
		row.storeType = ToLong (parts[1]);
		row.encryptionType = ToLong (parts[2]);
		row.expiration = ToU64 (parts[3]);
		row.earliestLease = ToU64 (parts[4]);
		row.valid = parts[5] == "1";
		row.expired = parts[6] == "1";
		m_NetDbLeaseSets.push_back (std::move (row));
		if (m_NetDbLeaseSets.size () >= i2p::tui::MAX_NETDB_RECORDS_PER_REQUEST) break;
	}
	std::sort (m_NetDbLeaseSets.begin (), m_NetDbLeaseSets.end (),
		[] (const NetDbLeaseSetRow & left, const NetDbLeaseSetRow & right) { return left.hash < right.hash; });
	m_NetDbLeaseSetsLoaded = true;
	m_Dirty = true;
}

void App::ParseConfig (const std::string & payload)
{
	auto fields = ParseFieldMap (payload);
	m_ConfigSchema = ToInt (MapValue (fields, "config.schema"));
	auto readonly = ToLowerAscii (MapValue (fields, "config.readonly"));
	m_ConfigReadOnly = readonly == "1" || readonly == "true" || readonly == "yes";
	const std::string selectedName
		= m_ConfigSelection < m_Config.size () ? m_Config[m_ConfigSelection].name : std::string { };

	std::map<long, ConfigOptionRow> rows;
	for (const auto & [key, value] : fields)
	{
		long index = 0;
		std::string_view field;
		if (!SplitIndexedKey (key, "config.option.", index, field)) continue;
		auto it = rows.find (index);
		if (it == rows.end ())
		{
			if (rows.size () >= i2p::tui::MAX_CONFIG_RECORDS_PER_REQUEST) continue;
			it = rows.emplace (index, ConfigOptionRow { }).first;
		}
		auto & option = it->second;
		if (field == "name")
			option.name = BoundUtf8 (value, 128);
		else if (field == "type")
			option.type = BoundUtf8 (value, 16);
		else if (field == "action")
			option.action = ToLowerAscii (BoundUtf8 (value, 32));
		else if (field == "value")
			option.value = BoundUtf8 (value, i2p::tui::MAX_CONFIG_VALUE_LENGTH);
	}

	m_Config.clear ();
	for (auto & [index, option] : rows)
	{
		(void)index;
		if (option.name.empty ()) continue;
		if (option.type.empty ()) option.type = "unknown";
		if (option.action != "live") option.action = "restart-required";
		m_Config.push_back (std::move (option));
		if (m_Config.size () >= i2p::tui::MAX_CONFIG_RECORDS_PER_REQUEST) break;
	}
	m_ConfigSelection = 0;
	if (!selectedName.empty ())
		for (size_t i = 0; i < m_Config.size (); ++i)
			if (m_Config[i].name == selectedName)
			{
				m_ConfigSelection = i;
				break;
			}
	for (const auto & option : m_Config)
	{
		if (option.name == "loglevel" && !option.value.empty ())
		{
			m_DaemonLogLevel = ToLowerAscii (option.value);
			break;
		}
	}
	m_ConfigLoaded = true;
	m_Dirty = true;
}

bool ParsePeerRow (std::string_view value, PeerRow & row)
{
	auto parts = Split (value, '|');
	if (parts.size () != 5 && parts.size () != 6) return false;
	row.hash = std::string (parts[0]);
	row.attempts = ToLong (parts[1]);
	row.sessions = ToLong (parts[2]);
	row.transports = ToLong (parts[3]);
	row.highBandwidth = parts[4] == "1";
	row.transportNames = parts.size () == 6 ? std::string (parts[5]) : TransportNamesFromMask (row.transports);
	return true;
}

void App::ParsePeers (const std::string & payload)
{
	m_Peers.clear ();
	m_PeersTotal = 0;
	m_PeersTruncated = false;
	bool sawTruncated = false;
	for (auto line : Split (payload, '\n'))
	{
		if (line.starts_with ("peers.total="))
			m_PeersTotal = ToU64 (line.substr (12));
		else if (line.starts_with ("peers.truncated="))
		{
			m_PeersTruncated = line.substr (16) == "1";
			sawTruncated = true;
		}
		else if (line.starts_with ("peer="))
		{
			auto value = i2p::tui::UnescapeValue (line.substr (5));
			PeerRow row;
			if (!ParsePeerRow (value, row)) continue;
			if (m_Peers.size () < i2p::tui::MAX_PEER_RECORDS_PER_REQUEST) m_Peers.push_back (std::move (row));
		}
	}
	if (!m_PeersTotal) m_PeersTotal = m_Peers.size ();
	if (!sawTruncated && m_PeersTotal > m_Peers.size ()) m_PeersTruncated = true;
	m_Dirty = true;
}

void App::ParseConnections (const std::string & payload)
{
	m_Connections.clear ();
	m_ConnectionsTotal = 0;
	m_ConnectionsTruncated = false;
	bool sawTruncated = false;
	for (auto line : Split (payload, '\n'))
	{
		if (line.starts_with ("connections.total="))
			m_ConnectionsTotal = ToU64 (line.substr (18));
		else if (line.starts_with ("connections.truncated="))
		{
			m_ConnectionsTruncated = line.substr (22) == "1";
			sawTruncated = true;
		}
		else if (line.starts_with ("connection="))
		{
			auto value = i2p::tui::UnescapeValue (line.substr (11));
			PeerRow row;
			if (!ParsePeerRow (value, row)) continue;
			if (m_Connections.size () < i2p::tui::MAX_CONNECTION_RECORDS_PER_REQUEST)
				m_Connections.push_back (std::move (row));
		}
	}
	std::sort (m_Connections.begin (), m_Connections.end (),
		[] (const PeerRow & left, const PeerRow & right)
		{
			if (left.sessions != right.sessions) return left.sessions > right.sessions;
			return left.hash < right.hash;
		});
	if (!m_ConnectionsTotal) m_ConnectionsTotal = m_Connections.size ();
	if (!sawTruncated && m_ConnectionsTotal > m_Connections.size ()) m_ConnectionsTruncated = true;
	m_Dirty = true;
}

void App::ParseTunnels (const std::string & payload)
{
	m_Tunnels.clear ();
	m_TunnelsTotal = 0;
	m_TunnelsTruncated = false;
	for (auto line : Split (payload, '\n'))
	{
		if (line.starts_with ("tunnels.listed="))
			m_TunnelsTotal = std::max<uint64_t> (m_TunnelsTotal, ToU64 (line.substr (15)));
		else if (line.starts_with ("tunnels.truncated="))
			m_TunnelsTruncated = line.substr (18) == "1";
		else if (line.starts_with ("tunnel="))
		{
			auto value = i2p::tui::UnescapeValue (line.substr (7));
			auto parts = Split (value, '|');
			if (parts.size () != 5) continue;
			m_Tunnels.push_back (TunnelRow { std::string (parts[0]), std::string (parts[1]), std::string (parts[2]),
				std::string (parts[3]), std::string (parts[4]) });
		}
	}
	if (m_TunnelsTotal < m_Tunnels.size ()) m_TunnelsTotal = m_Tunnels.size ();
	m_Dirty = true;
}

void App::ParseDestinations (const std::string & payload)
{
	m_LocalDestinations.clear ();
	for (auto line : Split (payload, '\n'))
	{
		if (!line.starts_with ("destination=")) continue;
		auto value = i2p::tui::UnescapeValue (line.substr (12));
		const auto separator = value.find ('|');
		DestinationRow row;
		if (separator == std::string_view::npos)
			row.b32 = BoundUtf8 (value, 1024);
		else
		{
			row.b32 = BoundUtf8 (value.substr (0, separator), 1024);
			row.publicBase64 = BoundUtf8 (value.substr (separator + 1), 2048);
		}
		if (row.b32.empty () && row.publicBase64.empty ()) continue;
		if (row.b32.empty ()) row.b32 = row.publicBase64;
		if (m_LocalDestinations.size () < 600) m_LocalDestinations.push_back (std::move (row));
	}
	m_Dirty = true;
}

// Load and validate one page of tunnel-pool editor rows. The response
// must have 4..20 lines with matching offset/count and a `more` flag
// consistent with the 16-row page limit, unique valid tickets and a
// six-field numeric shape; any deviation rejects the whole page so a
// stale or malformed snapshot cannot reach the apply step.
void App::ReadPools (size_t offset)
{
	m_Dirty = true;
	m_PoolsOpen = false;
	m_Pools.clear ();
	std::string payload;
	if (!Request ("POOL-LIST " + std::to_string (offset), payload)) return;
	const auto lines = Split (payload, '\n');
	if (lines.size () < 4 || lines.size () > 20 || !lines.back ().empty ()
		|| lines[0] != "offset=" + std::to_string (offset) || lines[1] != "count=" + std::to_string (lines.size () - 4)
		|| (lines[2] != "more=0" && (lines[2] != "more=1" || lines.size () != 20 || offset > 65519)))
		return SetStatus ("Invalid or expired pool edit", true);
	std::vector<PoolRow> rows;
	for (size_t i = 3; i + 1 < lines.size (); ++i)
	{
		if (!lines[i].starts_with ("pool=")) return SetStatus ("Invalid or expired pool edit", true);
		const auto parts = Split (lines[i].substr (5), '|');
		if (parts.size () != 4 || !i2p::tui::TunnelTicket (parts[0]) || (parts[1] != "0" && parts[1] != "1")
			|| (parts[2] != "0" && parts[2] != "1") || parts[3].size () > 71
			|| std::any_of (rows.begin (), rows.end (), [&] (const auto & item) { return item.ticket == parts[0]; }))
			return SetStatus ("Invalid or expired pool edit", true);
		const auto shape = Split (parts[3], ',');
		if (shape.size () != 6) return SetStatus ("Invalid or expired pool edit", true);
		for (auto value : shape)
		{
			if (value.starts_with ('-')) value.remove_prefix (1);
			if (value.empty () || value.size () > 10
				|| value.find_first_not_of ("0123456789") != std::string_view::npos)
				return SetStatus ("Invalid or expired pool edit", true);
		}
		rows.push_back ({ std::string (parts[0]), std::string (parts[3]), parts[1] == "1", parts[2] == "1" });
		const auto & item = rows.back ();
		if (item.editable && (!item.active || !i2p::tui::PoolEdit::Parse (item.ticket + ":" + item.shape)))
			return SetStatus ("Invalid or expired pool edit", true);
	}
	m_Pools = std::move (rows);
	m_PoolOffset = offset;
	m_PoolSelection = 0;
	m_PoolsMore = lines[2] == "more=1";
	m_PoolsOpen = true;
}

void App::ParseServices (const std::string & payload)
{
	m_Services.clear ();
	m_TunnelServices.clear ();
	for (auto line : Split (payload, '\n'))
	{
		if (line.starts_with ("total="))
		{
			m_ServiceTotal = std::clamp (ToInt (line.substr (6)), 0, 65536);
			if (m_ServiceOffset && m_ServiceOffset >= m_ServiceTotal) m_ServiceOffset = 0;
		}
		if (line.starts_with ("tunnel.service="))
		{
			auto value = i2p::tui::UnescapeValue (line.substr (15));
			auto parts = Split (value, '|');
			if (parts.size () < 7 || parts.size () > 9 || !i2p::tui::TunnelTicket (parts[5])) continue;
			TunnelServiceRow row;
			row.ticket = std::string (parts[5]);
			if (parts.size () >= 8) row.warning = OfflineWarning (parts[7]);
			if (parts.size () == 9)
			{
				if (parts[7] != "online" && parts[7] != "valid" && row.warning.empty ()) continue;
				if (parts[1] == "http" || parts[1] == "httpbidirserver")
				{
					const auto count = i2p::tui::detail::ParseUnsigned (parts[8]);
					if (!count || *count > UINT32_MAX || std::to_string (*count) != parts[8]) continue;
					row.postDenied = static_cast<uint32_t> (*count);
				}
				else
				{
					if (parts[2] != "1" || !i2p::tui::ClientDemand (parts[1], parts[8])) continue;
					row.demand = parts[8];
				}
			}
			row.controllable = parts[6] == "1";
			row.name = std::string (parts[0]);
			row.kind = std::string (parts[1]);
			row.running = parts[2] == "1";
			row.endpoint = std::string (parts[3]);
			row.destination = std::string (parts[4]);
			if (row.name.empty ()) continue;
			if (m_TunnelServices.size () < i2p::tui::MAX_SERVICE_RECORDS_PER_REQUEST)
				m_TunnelServices.push_back (std::move (row));
			continue;
		}
		if (!line.starts_with ("service=")) continue;
		auto value = i2p::tui::UnescapeValue (line.substr (8));
		auto parts = Split (value, '|');
		if (parts.size () != 5) continue;
		ServiceRow row;
		row.kind = std::string (parts[0]);
		row.name = std::string (parts[1]);
		row.endpoint = std::string (parts[2]);
		row.address = std::string (parts[3]);
		row.enabled = parts[4] == "1";
		if (m_Services.size () < i2p::tui::MAX_SERVICE_RECORDS_PER_REQUEST) m_Services.push_back (std::move (row));
	}
	const int maximum = std::max (0, static_cast<int> (m_TunnelServices.size ()) - 1);
	m_ServiceSelection = std::clamp (m_ServiceSelection, 0, maximum);
	m_Dirty = true;
}

bool App::LoadIdentityArt (
	i2p::tui::IdentityArtSubject subject, std::string_view ticket, const std::string & expectedIdentity)
{
	const std::string command = subject == i2p::tui::IdentityArtSubject::Router
		? std::string ("IDENTITY-ART router")
		: std::string ("IDENTITY-ART service ") + std::string (ticket);
	std::string payload;
	if (!Request (command, payload, RequestMode::Quiet))
	{
		SetStatus ("Identity art unavailable", true);
		return false;
	}
	auto art = i2p::tui::ParseIdentityArtPayload (payload);
	if (!art || art->subject != subject || (!expectedIdentity.empty () && art->identity != expectedIdentity))
	{
		SetStatus ("Identity art unavailable", true);
		return false;
	}
	m_IdentityArt.Show (std::move (*art));
	m_Dirty = true;
	return true;
}

void App::ParseAddressBook (const std::string & payload)
{
	std::vector<std::string> rows;
	std::set<std::string> names;
	for (auto line : Split (payload, '\n'))
	{
		if (!line.starts_with ("address=")) continue;
		auto value = i2p::tui::UnescapeValue (line.substr (8));
		auto parts = Split (value, '|');
		if (parts.size () != 3) continue;
		if (!parts[0].empty ()) names.insert (std::string (parts[0]));
		std::string row = "book " + std::string (parts[0]) + " -> " + std::string (parts[1]);
		if (parts[2] == "1") row.append (" (blinded)");
		if (rows.size () < i2p::tui::MAX_ADDRESS_BOOK_RECORDS_PER_REQUEST) rows.push_back (BoundUtf8 (row, 2048));
	}
	m_AddressBookRows = std::move (rows);
	m_AddressBookNames = std::move (names);
	m_Dirty = true;
}

void App::ParseBlockedAddresses (const std::string & payload)
{
	std::vector<std::string> rows;
	for (auto line : Split (payload, '\n'))
	{
		if (!line.starts_with ("blocked=")) continue;
		auto value = i2p::tui::UnescapeValue (line.substr (8));
		if (value.empty ()) continue;
		if (rows.size () < i2p::tui::MAX_ADDRESS_BOOK_RECORDS_PER_REQUEST)
			rows.push_back (BoundUtf8 ("blocked " + std::string (value), 1024));
	}
	m_BlockedAddresses = std::move (rows);
	m_Dirty = true;
}

void App::ParseSubscriptions (const std::string & payload)
{
	std::vector<std::string> rows;
	for (auto line : Split (payload, '\n'))
	{
		if (!line.starts_with ("subscription=")) continue;
		auto value = i2p::tui::UnescapeValue (line.substr (13));
		if (value.empty ()) continue;
		if (rows.size () < i2p::tui::MAX_SUBSCRIPTION_RECORDS_PER_REQUEST)
			rows.push_back (BoundUtf8 ("subscription " + std::string (value), 1024));
	}
	m_Subscriptions = std::move (rows);
	m_Dirty = true;
}

void App::ParseBlocklist (const std::string & payload)
{
	std::vector<std::string> rows;
	bool recognized = false;
	for (auto line : Split (payload, '\n'))
	{
		if (line.starts_with ("blocklist.banned="))
		{
			recognized = true;
			auto value = i2p::tui::UnescapeValue (line.substr (17));
			if (value.empty () || value.size () > i2p::tui::MAX_ROUTER_HASH_TEXT_LENGTH) continue;
			if (rows.size () >= i2p::tui::MAX_BLOCKLIST_RECORDS_PER_REQUEST) break;
			if (std::ranges::find (rows, value) == rows.end ()) rows.emplace_back (value);
		}
		else if (line.starts_with ("blocklist."))
			recognized = true;
	}
	if (!recognized) return;
	m_Blocklist = std::move (rows);
	m_BlocklistLoaded = true;
	m_Dirty = true;
}

void App::ParseSybil (const std::string & payload)
{
	const auto fields = ParseFieldMap (payload);
	const auto available = MapValue (fields, "sybil.available");
	if (available != "1")
	{
		m_SybilState = std::string (i2p::i18n::tr ("disabled"));
		m_SybilRows.clear ();
		m_SybilLoaded = true;
		m_Dirty = true;
		return;
	}
	const bool enabled = MapValue (fields, "sybil.enabled") == "1";
	const bool running = MapValue (fields, "sybil.running") == "1";
	const auto entries = MapValue (fields, "sybil.entries");
	const auto over = MapValue (fields, "sybil.overthreshold");
	const auto generated = MapValue (fields, "sybil.generated");
	m_SybilState = enabled ? (running ? i2p::i18n::tr ("running") : i2p::i18n::tr ("idle")) : i2p::i18n::tr ("stopped");
	if (!entries.empty ()) m_SybilState += " " + std::string (entries);
	if (!over.empty ()) m_SybilState += " / " + std::string (over);
	if (!generated.empty ()) m_SybilState += "  " + TimestampAged (ToU64 (generated) / 1000);
	std::vector<std::string> rows;
	for (auto line : Split (payload, '\n'))
	{
		if (!line.starts_with ("sybil.entry=")) continue;
		auto value = i2p::tui::UnescapeValue (line.substr (12));
		if (value.empty () || value.size () > 4096) continue;
		if (rows.size () >= i2p::tui::MAX_SYBIL_RECORDS_PER_REQUEST) break;
		rows.push_back (BoundUtf8 (value, 4096));
	}
	m_SybilRows = std::move (rows);
	m_SybilLoaded = true;
	m_Dirty = true;
}

void App::ParseLogs (const std::string & payload)
{
	for (auto line : Split (payload, '\n'))
	{
		if (!line.starts_with ("log=")) continue;
		auto value = i2p::tui::UnescapeValue (line.substr (4));
		auto parts = Split (value, '|');
		if (parts.size () < 4) continue;
		LogRow row;
		row.sequence = static_cast<uint64_t> (ToLong (parts[0]));
		if (row.sequence <= m_LastLogSequence) continue;
		row.timestamp = ToLong (parts[1]);
		row.level = static_cast<int> (ToLong (parts[2]));
		// The message may contain '|'; only the first three are separators.
		auto textStart = value.find ('|', value.find ('|', value.find ('|') + 1) + 1);
		row.text = textStart == std::string::npos ? std::string (parts[3]) : value.substr (textStart + 1);
		m_LastLogSequence = row.sequence;
		m_Logs.push_back (std::move (row));
		if (m_Logs.size () > 2000) m_Logs.pop_front ();
	}
	m_Dirty = true;
}

const std::string & App::Field (std::string_view name) const
{
	static const std::string empty;
	auto it = m_State.find (std::string (name));
	return it == m_State.end () ? empty : it->second;
}

void App::ParseTorrentTunnels (const std::string & payload)
{
	auto fields = ParseFieldMap (payload);
	std::map<long, TorrentTunnelRow> rows;
	for (const auto & [key, value] : fields)
	{
		long index = 0;
		std::string_view field;
		if (!SplitIndexedKey (key, "torrent.tunnel.", index, field)) continue;
		auto it = rows.find (index);
		if (it == rows.end ())
		{
			if (rows.size () >= 256) continue;
			it = rows.emplace (index, TorrentTunnelRow { }).first;
		}
		auto & row = it->second;
		if (row.index < 0) row.index = static_cast<int> (index);
		if (field == "name")
			row.name = BoundUtf8 (value, 512);
		else if (field == "torrents")
			row.torrents = ToInt (value);
		else if (field == "index")
			row.index = ToInt (value, row.index);
	}

	std::vector<TorrentTunnelRow> tunnels;
	for (auto & [index, row] : rows)
	{
		(void)index;
		if (row.index < 0) continue;
		if (row.name.empty ()) row.name = "tunnel " + std::to_string (row.index);
		tunnels.push_back (std::move (row));
		if (tunnels.size () >= 256) break;
	}
	std::sort (tunnels.begin (), tunnels.end (),
		[] (const TorrentTunnelRow & left, const TorrentTunnelRow & right)
		{
			if (left.index != right.index) return left.index < right.index;
			return left.name < right.name;
		});

	int previous = m_TorrentTunnel;
	auto previousName = m_TorrentTunnelName;
	m_TorrentTunnels = std::move (tunnels);
	if (!m_RequestedService.empty ())
	{
		const auto requested = std::exchange (m_RequestedService, std::string { });
		const auto found = std::ranges::find (m_TorrentTunnels, requested, &TorrentTunnelRow::name);
		if (found == m_TorrentTunnels.end ()
			|| std::ranges::count (m_TorrentTunnels, requested, &TorrentTunnelRow::name) != 1)
		{
			m_TorrentTunnels.clear ();
			SelectTab (Tab::Services);
			return SetStatus ("no torrent tunnel is available", true);
		}
		previous = found->index;
		previousName = found->name;
	}
	bool found = false;
	for (const auto & tunnel : m_TorrentTunnels)
	{
		// The index is only a position in the sorted snapshot: after a
		// tunnel is added or removed it can name a different tunnel. Keep
		// the previous selection only if both index and name still match.
		if (tunnel.index == previous && tunnel.name == previousName)
		{
			found = true;
			break;
		}
	}
	m_TorrentTunnel = found ? previous : (m_TorrentTunnels.empty () ? -1 : m_TorrentTunnels.front ().index);
	m_TorrentTunnelName.clear ();
	for (const auto & tunnel : m_TorrentTunnels)
	{
		if (tunnel.index == m_TorrentTunnel)
		{
			m_TorrentTunnelName = tunnel.name;
			break;
		}
	}

	bool clear = !found || (m_TorrentTunnels.empty () && !m_Torrents.empty ());
	if (clear)
	{
		m_Torrents.clear ();
		m_TorrentView.clear ();
		m_TorrentsLoaded = false;
		m_TorrentDetails = false;
		m_TorrentDetail = TorrentDetail { };
		m_TorrentSelection = 0;
		m_TorrentScroll = 0;
		const bool lost = previous >= 0 || TargetLost ();
		ResetTorrentAuxState ();
		if (lost)
		{
			TargetLost () = true;
			m_Prefs.keymap.CancelSequence ();
			m_Restore.reset ();
			SetStatus ("Selection changed. Choose a row again.", true);
		}
		auto now = std::chrono::steady_clock::now ();
		m_NextTorrentList = now;
		m_NextTorrentSession = now;
		m_NextTorrentDht = now;
		m_NextTorrentDetail = now;
	}
	m_Dirty = true;
}

void App::ParseTorrents (const std::string & payload)
{
	int preferred = CurrentSelectedId ();
	if (preferred < 0 && m_TorrentDetails) preferred = m_TorrentDetail.info.id;

	auto fields = ParseFieldMap (payload);
	const auto previousRevision = m_ListPage.revision;
	m_ListPage.Read (fields);
	if (previousRevision != m_ListPage.revision)
	{
		m_Marked.clear ();
		m_PendingBatch.clear ();
	}
	const auto cursor = ToU64 (MapValue (fields, "page.cursor"));
	if (MapValue (fields, "page.stale") == "1" || !cursor || (m_ListCursor && cursor != m_ListCursor)
		|| MapValue (fields, "torrent.tunnel.index") != std::to_string (m_TorrentTunnel)
		|| MapValue (fields, "torrent.tunnel.name") != m_TorrentTunnelName)
	{
		LeaveTorrentDetails ();
		RestartTorrentList ();
		m_NextTorrentTunnels = Clock::now ();
		SetStatus ("Collection changed, showing first page", false);
		return;
	}
	m_ListCursor = cursor;
	m_Torrents = BuildTorrentRows (fields);
	for (const auto & item : m_Torrents)
	{
		const auto mark = m_Marked.find (item.id);
		if (mark != m_Marked.end () && !mark->second.Matches (item.name, item.hash))
		{
			m_Marked.clear ();
			m_PendingBatch.clear ();
			SetStatus ("Selection changed. Choose a row again.", true);
			break;
		}
	}
	m_TorrentsLoaded = true;
	RebuildTorrentView (preferred);

	if (m_TorrentDetails)
	{
		bool present = false;
		for (const auto & torrent : m_Torrents)
		{
			if (torrent.id == m_TorrentDetail.info.id && !torrent.hash.empty ()
				&& torrent.hash == m_TorrentDetail.info.hash)
			{
				present = true;
				break;
			}
		}
		if (!present)
		{
			LeaveTorrentDetails ();
			TargetLost () = true;
			SetStatus ("selected torrent is no longer present", true);
		}
	}
	m_Dirty = true;
}

void App::ParseTorrentSession (const std::string & payload)
{
	auto fields = ParseFieldMap (payload);
	m_TorrentSession.downloaded = ToU64 (MapValue (fields, "session.downloaded"));
	m_TorrentSession.uploaded = ToU64 (MapValue (fields, "session.uploaded"));
	m_TorrentSession.active = ToInt (MapValue (fields, "session.active"));
	m_TorrentSession.paused = ToInt (MapValue (fields, "session.paused"));
	m_TorrentSession.downloadKiB = ToInt (MapValue (fields, "session.downloadKiB"));
	m_TorrentSession.uploadKiB = ToInt (MapValue (fields, "session.uploadKiB"));
	m_TorrentSession.uploadSlots = ToInt (MapValue (fields, "session.uploadSlots"));
	m_TorrentSession.peerCeiling = ToInt (MapValue (fields, "session.peerCeiling"));
	m_TorrentSession.minEffective = ToInt (MapValue (fields, "session.minEffective"));
	m_TorrentSession.maxEffective = ToInt (MapValue (fields, "session.maxEffective"));
	m_TorrentSession.metadataUploaded = ToU64 (MapValue (fields, "session.metadataUploaded"));
	m_TorrentSession.metadataRejected = ToU64 (MapValue (fields, "session.metadataRejected"));
	m_TorrentSession.protocolRejected = ToU64 (MapValue (fields, "session.protocolRejected"));
	m_TorrentSession.protocolWindowSeconds = ToU64 (MapValue (fields, "session.protocolWindowSeconds"));
	m_TorrentSession.activeUploadSlots = ToInt (MapValue (fields, "session.activeUploadSlots"));
	m_TorrentSession.fetchJob = ToU64 (MapValue (fields, "fetch.job"));
	m_TorrentSession.fetchBytes = ToU64 (MapValue (fields, "fetch.bytes"));
	m_TorrentSession.fetchPayload = ToU64 (MapValue (fields, "fetch.payload"));
	m_TorrentSession.fetchHost = SanitizeText (MapValue (fields, "fetch.host"));
	m_TorrentSession.fetchPhase = MapValue (fields, "fetch.phase");
	m_TorrentSession.fetchHash = SanitizeText (MapValue (fields, "fetch.hash"));
	m_TorrentSession.inboxRevision = ToU64 (MapValue (fields, "inbox.revision"));
	m_TorrentSession.inboxEnabled = MapValue (fields, "inbox.enabled") == "1";
	m_TorrentSession.inboxError = MapValue (fields, "inbox.error") == "1";
	m_TorrentSession.inboxFull = MapValue (fields, "inbox.full") == "1";
	m_TorrentSession.inbox.clear ();
	const auto pending = std::min<uint64_t> (8, ToU64 (MapValue (fields, "inbox.count")));
	for (size_t i = 0; i < pending; ++i)
	{
		auto prefix = "inbox." + std::to_string (i);
		auto item = SanitizeText (MapValue (fields, prefix + ".hash"));
		item += " " + HumanBytes (ToU64 (MapValue (fields, prefix + ".length")));
		if (MapValue (fields, prefix + ".private") == "1") item += " " + std::string (i2p::i18n::tr ("Private"));
		m_TorrentSession.inbox.push_back (std::move (item));
	}
	m_TorrentSession.catalogRevision
		= MapValue (fields, "catalog.pending") == "1" ? 0 : ToU64 (MapValue (fields, "catalog.revision"));
	m_TorrentSession.catalogError = MapValue (fields, "catalog.error") == "1";
	m_TorrentSession.catalog.clear ();
	const auto entries = std::min<uint64_t> (16, ToU64 (MapValue (fields, "catalog.count")));
	for (size_t i = 0; i < entries; ++i)
	{
		const auto prefix = "catalog." + std::to_string (i);
		m_TorrentSession.catalog.push_back ("@" + MapValue (fields, prefix + ".id") + ":"
			+ std::to_string (m_TorrentSession.catalogRevision) + " "
			+ SanitizeText (MapValue (fields, prefix + ".scope")) + " "
			+ SanitizeText (MapValue (fields, prefix + ".label")) + " " + SanitizeText (MapValue (fields, prefix)));
	}
	m_TorrentSession.idleRevision = ToU64 (MapValue (fields, "session.idleRevision"));
	m_TorrentSession.startupRevision = ToU64 (MapValue (fields, "session.startupRevision"));
	m_TorrentSession.historyDefault = MapValue (fields, "session.historyDefault") == "1";
	m_TorrentSession.limitsRevision = ToU64 (MapValue (fields, "session.limitsRevision"));
	m_TorrentSession.startup
		= MapValue (fields, "session.startup") + " / " + MapValue (fields, "session.startupRemaining") + " s";
	m_TorrentSession.persistence = MapValue (fields, "session.limitsPersisted") == "1"
		? i2p::i18n::tr ("Saved limits")
		: i2p::i18n::tr ("Runtime limits");
	if (MapValue (fields, "session.limitsClamped") == "1") m_TorrentSession.persistence += " [cap]";
	if (MapValue (fields, "session.limitsConfigured") == "1") m_TorrentSession.persistence += " [cfg]";
	for (const auto prefix : { std::string_view ("startup"), std::string_view ("limits") })
	{
		auto & display = prefix == "startup" ? m_TorrentSession.startup : m_TorrentSession.persistence;
		const auto base = "session." + std::string (prefix);
		if (MapValue (fields, base + "Pending") == "1")
			display += " […]";
		else if (MapValue (fields, base + "Error") == "1")
			display += " [!]";
	}
	m_TorrentSession.idleEnabled = MapValue (fields, "session.idleEnabled") == "1";
	m_TorrentSession.idleAvailable = MapValue (fields, "session.idleAvailable") == "1";
	const auto demand = MapValue (fields, "session.demand");
	m_TorrentSession.demand = !m_TorrentSession.idleEnabled ? i2p::i18n::tr ("disabled")
		: demand == "active"								? i2p::i18n::tr ("active")
		: demand == "reduced"								? i2p::i18n::tr ("reduced")
		: demand == "suspended"								? i2p::i18n::tr ("suspended")
															: i2p::i18n::tr ("not reported");
	m_TorrentSession.creationJob = ToU64 (MapValue (fields, "creation.job"));
	m_TorrentSession.creationBytesDone = ToU64 (MapValue (fields, "creation.bytesDone"));
	m_TorrentSession.creationTotalBytes = ToU64 (MapValue (fields, "creation.totalBytes"));
	m_TorrentSession.creationFilesDone = ToU64 (MapValue (fields, "creation.filesDone"));
	m_TorrentSession.creationTotalFiles = ToU64 (MapValue (fields, "creation.totalFiles"));
	m_TorrentSession.creationPending = ToInt (MapValue (fields, "creation.pending")) != 0;
	m_TorrentSession.creationSuccess = ToInt (MapValue (fields, "creation.success")) != 0;
	m_TorrentSession.creationTorrentId = ToInt (MapValue (fields, "creation.torrentId"));
	m_TorrentSession.creationMessage = SanitizeText (MapValue (fields, "creation.message"));
	m_TorrentSessionLoaded = true;
	m_Dirty = true;
}

void App::ParseTorrentDht (const std::string & payload)
{
	auto fields = ParseFieldMap (payload);
	auto supported = MapValue (fields, "dht.supported");
	m_TorrentDht.supported
		= supported == "1" || ToLowerAscii (supported) == "true" || ToLowerAscii (supported) == "yes";
	m_TorrentDht.numNodes = ToInt (MapValue (fields, "dht.numNodes"));
	m_TorrentDht.numBuckets = ToInt (MapValue (fields, "dht.numBuckets"));
	m_TorrentDht.numTorrents = ToInt (MapValue (fields, "dht.numTorrents"));
	m_TorrentDht.numHeardFrom = ToInt (MapValue (fields, "dht.numHeardFrom"));
	m_TorrentDht.numFailedPeers = ToInt (MapValue (fields, "dht.numFailedPeers"));
	m_TorrentDhtLoaded = true;
	m_Dirty = true;
}

void App::ParseTorrentDetail (const std::string & payload, bool commentResponse)
{
	int fallbackId = CurrentSelectedId ();
	if (fallbackId < 0) fallbackId = m_TorrentDetail.info.id;
	const int previousId = m_TorrentDetail.info.id;
	const auto response = ParseFieldMap (payload);
	const auto * selected = SelectedTorrent ();
	if (!selected || selected->id != ToInt (MapValue (response, "detail.id"))
		|| (response.contains ("torrent.tunnel.name") && MapValue (response, "torrent.tunnel.name") != m_TorrentTunnelName)
		|| (response.contains ("torrent.tunnel.index") && MapValue (response, "torrent.tunnel.index") != std::to_string (m_TorrentTunnel))
		|| selected->hash != MapValue (response, "detail.hash"))
	{
		LeaveTorrentDetails ();
		m_NextTorrentList = std::chrono::steady_clock::now ();
		SetStatus ("selected torrent is no longer present", true);
		return;
	}
	m_DetailPage.Read (response);
	if (m_TorrentDetailTab == TorrentDetailTab::Files && m_DetailPage.revision != m_MarkedFileRevision)
	{
		m_MarkedFiles.clear ();
		m_MarkedFileRevision = m_DetailPage.revision;
	}
	if (MapValue (response, "page.stale") == "1")
	{
		m_TorrentDetailScroll = 0;
		SetStatus ("Collection changed, showing first page", false);
	}
	m_TorrentDetail = BuildTorrentDetail (response, fallbackId);
	m_TorrentDetailScroll = std::max (0, m_TorrentDetailScroll);
	if (m_TorrentDetail.info.id != previousId) m_TorrentCommentOffset = 0;

	// Keep the requested page inside the retained set: moderation, expiry
	// or a reload can shrink the comment vector between requests, and an
	// offset past the end would otherwise show an empty tab forever.
	auto field = [] (const std::map<std::string, std::string> & fields, const char * key)
	{ return ToU64 (MapValue (fields, key)); };
	const auto & comments = m_TorrentDetail.comments;
	const auto total = std::min<uint64_t> (
		field (comments, "comments.total"), static_cast<uint64_t> (i2p::tui::MAX_TORRENT_COMMENT_OFFSET) + 1);
	const auto count = std::min<uint64_t> (
		field (comments, "comments.count"), static_cast<uint64_t> (i2p::tui::MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST));
	const auto offset = std::min<uint64_t> (
		field (comments, "comments.offset"), static_cast<uint64_t> (i2p::tui::MAX_TORRENT_COMMENT_OFFSET));
	const int previousOffset = m_TorrentCommentOffset;
	// Files/Peers/Trackers arrive through TORRENT-PAGE with a default
	// comments slice at offset zero. Only a comments detail response may
	// move the selected comment page; otherwise switching tabs would
	// silently rewind the operator to the newest comments.
	m_TorrentCommentOffset = i2p::tui::NextTorrentCommentOffset (
		m_TorrentCommentOffset, commentResponse, !comments.empty (), total, count, offset);
	if (m_TorrentCommentOffset != previousOffset) m_NextTorrentDetail = std::chrono::steady_clock::now ();
	m_Dirty = true;
}

CommandDisposition App::ParseCommandResult (
	const std::string & payload, std::string_view expectedTunnel, std::string_view adminRequest)
{
	m_LastAdminOutcome.clear ();
	const auto disposition = i2p::tui::ClientDisposition (payload, expectedTunnel, adminRequest);
	if (disposition == CommandDisposition::Unknown)
	{
		RefreshSoon ();
		SetStatus ("Outcome unknown, check before retrying", true);
		return disposition;
	}
	if (disposition == CommandDisposition::Accepted)
	{
		SetStatus ("Request pending. Refresh before retrying.", false);
		return disposition;
	}
	const auto fields = ParseFieldMap (payload);
	auto message = i2p::tui::RemoteDiagnostic (MapValue (fields, "message"));
	// Typed outcome of the verbs that have one. Protocol tokens stay
	// untranslated; the caller maps them to localized status text.
	m_LastAdminOutcome = ToLowerAscii (MapValue (fields, "outcome"));
	const bool error = disposition == CommandDisposition::Error;
	if (error && MapValue (fields, "page.stale") == "1")
	{
		m_DetailPage = { };
		SetStatus ("selected torrent changed; edit cancelled", true);
		return disposition;
	}
	if (message == "command outcome unknown")
		message = i2p::i18n::tr ("Outcome unknown, check before retrying");
	else if (message == "command timed out")
		message = i2p::i18n::tr ("Command timed out");
	else if (message == "removal unavailable")
		message = i2p::i18n::tr ("Removal unavailable");
	else if (message == "payload storage unavailable")
		message = i2p::i18n::tr ("Payload storage unavailable");
	else if (message == "recheck payload storage before resuming")
		message = i2p::i18n::tr ("Recheck storage before resuming");
	else if (message.empty ())
		message = error ? i2p::i18n::tr ("daemon rejected the command") : i2p::i18n::tr ("command accepted");
	SetStatus (message, error);
	return disposition;
}

/// @brief Translate a typed admin outcome token for display.
///
/// The tokens (`started`, `already-running`, `exists`, `disabled`, ...)
/// are protocol values shared with Android and must never be printed as
/// the result of a translation lookup; each one maps to a complete
/// translated sentence. An unknown token returns an empty string so the
/// caller keeps the daemon's own message instead of inventing an
/// outcome.
/// @return Localized text, or empty for a token this build does not
/// know.
std::string App::AdminOutcomeText (std::string_view outcome)
{
	if (outcome == "started") return std::string (i2p::i18n::tr ("tunnel started"));
	if (outcome == "stopped") return std::string (i2p::i18n::tr ("tunnel stopped"));
	if (outcome == "already-running") return std::string (i2p::i18n::tr ("tunnel is already running"));
	if (outcome == "already-stopped") return std::string (i2p::i18n::tr ("tunnel is already stopped"));
	if (outcome == "unknown") return std::string (i2p::i18n::tr ("no configured tunnel has that name"));
	if (outcome == "disabled") return std::string (i2p::i18n::tr ("reseed is disabled by configuration"));
	if (outcome == "exists") return std::string (i2p::i18n::tr ("that name already exists"));
	return { };
}

/// @brief Send one typed administrative verb and refresh on acceptance.
///
/// Administrative writes are a closed set of `ADMIN ...`/`TORRENT-...`
/// verbs handled by the daemon-owned queue; this client never builds
/// one from user text beyond the value already validated by the
/// prompting path. The last typed outcome is cleared first so this verb
/// cannot report a previous one, and an accepted command immediately
/// schedules a snapshot refresh so the panel reflects the daemon's
/// state rather than an optimistic local guess.
/// @return Only Ok confirms completion. Accepted keeps the write pending.
/// @warning Refuses to send while disconnected instead of queueing:
/// there is no persistent client-side queue, and a queued write could
/// be applied long after the operator saw it fail.
CommandDisposition App::SendAdminCommand (std::string_view command)
{
	// Never let a previous verb's outcome be observed by this one.
	m_LastAdminOutcome.clear ();
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return CommandDisposition::Error;
	}
	if (!i2p::tui::RequestLineFits (command.size ()))
	{
		SetStatus ("command is too long", true);
		return CommandDisposition::Error;
	}
	std::string payload;
	if (!Request (command, payload, RequestMode::Write)) return CommandDisposition::Unknown;
	const auto result = ParseCommandResult (payload, { }, command);
	if (result == CommandDisposition::Ok || result == CommandDisposition::Accepted)
	{
		RefreshSoon ();
		m_Dirty = true;
	}
	return result;
}

void App::BeginTransitPrompt ()
{
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return;
	}
	const auto & current = Field ("router.accepts_tunnels");
	if (current.empty ())
	{
		SetStatus ("transit state is not available yet", true);
		return;
	}
	m_PendingTransit = current != "1";
	BeginPrompt (PromptKind::ConfirmTransit,
		std::string (m_PendingTransit ? i2p::i18n::tr ("Enable transit tunnels? [y/N] ")
									  : i2p::i18n::tr ("Disable transit tunnels? [y/N] ")));
}

void App::BeginOnlinePrompt ()
{
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return;
	}
	const auto & current = Field ("transport.online");
	if (current.empty ())
	{
		SetStatus ("transport state is not available yet", true);
		return;
	}
	m_PendingOnline = current != "1";
	BeginPrompt (PromptKind::ConfirmOnline,
		std::string (m_PendingOnline ? i2p::i18n::tr ("Bring transports online? [y/N] ")
									 : i2p::i18n::tr ("Take transports offline (the router keeps running)? [y/N] ")));
}

void App::CycleDaemonLogLevel ()
{
	static constexpr std::array<std::string_view, 6> levels = { "none", "critical", "error", "warn", "info", "debug" };
	size_t current = 0;
	for (size_t i = 0; i < levels.size (); ++i)
		if (levels[i] == m_DaemonLogLevel)
		{
			current = i;
			break;
		}
	const auto next = levels[(current + 1) % levels.size ()];
	if (SendAdminCommand ("ADMIN LOGLEVEL " + std::string (next)) == CommandDisposition::Ok)
		m_DaemonLogLevel = std::string (next);
}

void App::BeginReseedPrompt ()
{
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return;
	}
	BeginPrompt (PromptKind::ConfirmReseed, std::string (i2p::i18n::tr ("Reseed the NetDb from the network? [y/N] ")));
}

void App::BeginReloadTunnelsPrompt ()
{
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return;
	}
	std::string payload;
	if (!Request ("ADMIN TUNNEL-PREVIEW", payload)) return;
	const auto fields = ParseFieldMap (payload);
	const auto ticket = ToInt (MapValue (fields, "value"));
	const auto result = i2p::tui::ParseCommandDisposition (payload, { }, "ADMIN TUNNEL-PREVIEW");
	if (result != CommandDisposition::Ok || ticket <= 0 || MapValue (fields, "value") != std::to_string (ticket))
	{
		m_TunnelReport = { };
		if (result == CommandDisposition::Accepted)
			return SetStatus ("Request pending. Refresh before retrying.", false);
		SetStatus ("Tunnel preview unavailable", true);
		return;
	}
	SelectTab (Tab::Services);
	m_TunnelReport = { ticket, true };
	m_TunnelPosition = 0;
	m_Dirty = true;
}

void App::EditProfile (PromptKind kind, const std::string & input)
{
	auto & fields = m_Profile;
	auto reject = [this] { SetStatus ("Profile unavailable or invalid", true); };
	if (!m_Connected) return reject ();
	if (kind == PromptKind::ManagedName || kind == PromptKind::RetireName)
	{
		if (!i2p::tui::ManagedLabel (input)) return reject ();
		std::string payload;
		if (!Request ("TUNNEL-PROFILE " + input, payload)) return;
		const auto data = ParseFieldMap (payload);
		const auto & record = MapValue (data, "profile");
		if (record == "new")
			fields = { "v2", "new", "0", input, "", "", "", "", "0", "0", "64", "3", "3", "5", "5", "0", "off", "6",
				"0", "60", "1200", "0", "-" };
		else
		{
			if (!i2p::tui::ManagedRecord (record)) return reject ();
			const auto parts = Split (record, '|');
			if ((parts.size () != 10 && parts.size () != 17 && parts.size () != 19 && parts.size () != fields.size ())
				|| parts[3] != input)
				return reject ();
			fields = { "", "", "", "", "", "", "", "", "", "", "64", "3", "3", "5", "5", "0", "off", "6", "0", "60",
				"1200", "0", "-" };
			for (size_t i = 0; i < parts.size (); ++i) fields[i] = parts[i];
		}
		if (kind == PromptKind::RetireName)
		{
			if (record == "new") return reject ();
			return BeginPrompt (PromptKind::ConfirmRetire, "Retire this service and keep any stored keys? [y/N] ");
		}
		if (fields[0] != "v4") fields[0] = "v2";
		m_ProfileColumn = fields[1] == "new" ? 4 : 5;
	}
	else if (kind == PromptKind::ConfirmManaged || kind == PromptKind::ConfirmRetire)
	{
		if (!IsAffirmative (input)) return;
		std::string record;
		const auto count = fields[0] == "v1" ? 10u : fields[0] == "v2" ? 17u : fields[0] == "v4" ? 19u : fields.size ();
		for (size_t i = 0; i < count; ++i)
		{
			const auto & field = fields[i];
			if (!record.empty ()) record.push_back ('|');
			record += field;
		}
		if (!i2p::tui::ManagedRecord (record)) return reject ();
		const bool retire = kind == PromptKind::ConfirmRetire;
		const auto result = SendAdminCommand ((retire ? "ADMIN TUNNEL-RETIRE " : "ADMIN TUNNEL-SAVE ") + record);
		if (result == CommandDisposition::Accepted || result == CommandDisposition::Unknown) return;
		if (retire)
		{
			if (result == CommandDisposition::Ok) SetStatus ("Service retired. Stored keys retained.", false);
			else SetStatus ("Retirement unconfirmed. Verify service status.", true);
		}
		else if (result == CommandDisposition::Ok) SetStatus ("Profile saved. Preview reload to apply.", false);
		else SetStatus ("Profile save unconfirmed. Check before retrying.", true);
		return;
	}
	else
	{
		if (input.empty () || input.size () > (m_ProfileColumn == 22 ? 640u : 67u) || m_ProfileColumn < 4
			|| m_ProfileColumn >= fields.size ())
			return reject ();
		switch (m_ProfileColumn)
		{
		case 4:
			if (input != "client" && input != "ircclient" && input != "server" && input != "http" && input != "socks"
				&& input != "socksirc" && input != "connectclient" && input != "httpproxy" && input != "irc"
				&& input != "httpbidirserver" && input != "streamrclient" && input != "streamrserver")
				return reject ();
			if (input.starts_with ("streamr")) fields[10] = "1";
			break;
		case 5:
		case 6:
			if (ToInt (input) < (m_ProfileColumn == 5 ? 1024 : 1) || ToInt (input) > 65535
				|| std::to_string (ToInt (input)) != input)
				return reject ();
			break;
		case 7:
			if (!input.ends_with (".i2p")
				|| input.find_first_not_of ("abcdefghijklmnopqrstuvwxyz0123456789.-") != input.npos)
				return reject ();
			break;
		case 10:
		case 11:
		case 12:
		case 13:
		case 14:
		case 15:
		{
			constexpr int high[] = { 1024, 7, 8, 16, 16, 65535 };
			const auto value = ToInt (input);
			if (value < (m_ProfileColumn == 15 ? 1024 : 1) || value > high[m_ProfileColumn - 10]
				|| std::to_string (value) != input)
				return reject ();
			break;
		}
		case 16:
			if (input != "off" && input != "listener" && input != "system") return reject ();
			break;
		case 17:
		case 18:
		case 19:
		case 20:
		case 21:
		{
			const int value = ToInt (input);
			if (fields[0] == "v4")
			{
				if ((value && (value < 30 || value > 86400)) || std::to_string (value) != input
					|| (m_ProfileColumn == 18 && value && value <= ToInt (fields[17])))
					return reject ();
				break;
			}
			if (value < (m_ProfileColumn == 19 ? 1 : 0) || value > (m_ProfileColumn < 19 ? 65535 : 86400)
				|| std::to_string (value) != input)
				return reject ();
			break;
		}
		case 22:
			if (input.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.:=,-")
				!= input.npos)
				return reject ();
			break;
		default:
			if (input != "0" && input != "1") return reject ();
		}
		fields[m_ProfileColumn++] = input;
		const auto & type = fields[4];
		const bool proxy = type == "socks" || type == "socksirc" || type == "connectclient" || type == "httpproxy";
		if (m_ProfileColumn == 6 && proxy)
		{
			fields[6] = "0";
			fields[7] = "-";
			m_ProfileColumn = 8;
		}
		if (m_ProfileColumn == 7 && type != "client" && type != "ircclient" && type != "streamrclient")
		{
			fields[7] = "-";
			fields[8] = "1";
			m_ProfileColumn = 9;
		}
		if (m_ProfileColumn == 8 && (fields[1] != "new" || type == "streamrclient")) m_ProfileColumn = 9;
		if (m_ProfileColumn == 15 && type != "httpbidirserver" && type != "streamrserver") ++m_ProfileColumn;
		if (m_ProfileColumn == 16 && (proxy || type.starts_with ("streamr"))) ++m_ProfileColumn;
		if (m_ProfileColumn == 17)
		{
			if (type == "http" || type == "httpbidirserver")
				fields[0] = "v3";
			else if (type == "server" || type == "irc")
			{
				fields[0] = "v3";
				m_ProfileColumn = 22;
			}
			else if (proxy || type == "client" || type == "ircclient")
			{
				if (fields[0] != "v4") fields[17] = fields[18] = "0";
				fields[0] = "v4";
			}
			else
				m_ProfileColumn = fields.size ();
		}
		if (fields[0] == "v4" && m_ProfileColumn == 19) m_ProfileColumn = fields.size ();
	}
	switch (m_ProfileColumn)
	{
	case 4: BeginPrompt (PromptKind::ManagedField, "Service type: "); break;
	case 5: BeginPrompt (PromptKind::ManagedField, "Loopback port (1024-65535): ", fields[5]); break;
	case 6: BeginPrompt (PromptKind::ManagedField, "I2P port (1-65535): ", fields[6]); break;
	case 7: BeginPrompt (PromptKind::ManagedField, "Destination (.i2p): ", fields[7]); break;
	case 8:
		BeginPrompt (PromptKind::ManagedField, "Dedicated identity (1 persistent, 0 transient): ", fields[8]);
		break;
	case 9: BeginPrompt (PromptKind::ManagedField, "Start on load (1 yes, 0 no): ", fields[9]); break;
	case 10: BeginPrompt (PromptKind::ManagedField, "Session limit: ", fields[10]); break;
	case 11:
	case 12:
	case 13:
	case 14:
	{
		const std::array names { i2p::i18n::tr ("Inbound hops"), i2p::i18n::tr ("Outbound hops"),
			i2p::i18n::tr ("Inbound tunnels"), i2p::i18n::tr ("Outbound tunnels") };
		BeginPrompt (
			PromptKind::ManagedField, std::string (names[m_ProfileColumn - 11]) + ": ", fields[m_ProfileColumn]);
		break;
	}
	case 15: BeginPrompt (PromptKind::ManagedField, "Second local port: ", fields[15]); break;
	case 16: BeginPrompt (PromptKind::ManagedField, "TLS (off, listener, system): ", fields[16]); break;
	case 17:
	case 18:
	case 19:
	case 20:
	case 21:
	case 22:
	{
		if (fields[0] == "v4")
		{
			const auto label = m_ProfileColumn == 17 ? i2p::i18n::tr ("Reduce after idle seconds (30–86400, 0 off)")
													 : i2p::i18n::tr ("Suspend after idle seconds (later, 0 off)");
			BeginPrompt (PromptKind::ManagedField, std::string (label) + ": ", fields[m_ProfileColumn]);
			break;
		}
		const std::array names { i2p::i18n::tr ("POST/PUT limit for all peers"),
			i2p::i18n::tr ("POST/PUT limit per peer"), i2p::i18n::tr ("Window (seconds)"),
			i2p::i18n::tr ("Peer ban (seconds)"), i2p::i18n::tr ("Global ban (seconds)"),
			i2p::i18n::tr ("Public LS2 records (key=value,key=value or -)") };
		BeginPrompt (
			PromptKind::ManagedField, std::string (names[m_ProfileColumn - 17]) + ": ", fields[m_ProfileColumn]);
		break;
	}
	default: BeginPrompt (PromptKind::ConfirmManaged, "Save managed service? [y/N] "); break;
	}
}

// Borrow the snapshot channel for one bounded page per turn. The
// operator can cancel while a large report is still being assembled.
void App::ReadTunnelReport ()
{
	const auto ticket = m_TunnelReport.Ticket ();
	const auto preview = m_TunnelReport.Preview ();
	const auto offset = m_TunnelReport.Entries ().size ();
	Snapshot ("TUNNEL-REPORT " + std::to_string (ticket) + " " + std::to_string (offset),
		[this, ticket, preview, offset] (const auto & payload)
		{
			if (ticket != m_TunnelReport.Ticket () || preview != m_TunnelReport.Preview ()
				|| offset != m_TunnelReport.Entries ().size ()) return;
			if (!m_TunnelReport.Append (payload)) SetStatus ("Reload report unavailable", true);
			m_Dirty = true;
		});
}

void App::EditPlan ()
{
	const std::array<std::string_view, 7> labels { i2p::i18n::tr ("Download KiB/s"), i2p::i18n::tr ("Upload KiB/s"),
		i2p::i18n::tr ("Burst KiB"), i2p::i18n::tr ("Inbound hops"), i2p::i18n::tr ("Outbound hops"),
		i2p::i18n::tr ("Inbound tunnels"), i2p::i18n::tr ("Outbound tunnels") };
	m_PlanPreview = m_Guide ? i2p::i18n::tr ("Suggest rates from line speeds") : i2p::i18n::tr ("Network settings");
	if (m_Guide && !m_ObservedRates.empty ())
	{
		m_PlanPreview += " | ";
		m_PlanPreview += i2p::i18n::tr ("Observed in/out KiB/s (not line speed)");
		m_PlanPreview += " " + m_ObservedRates;
	}
	m_PlanPreview += " | ";
	m_PlanPreview += i2p::i18n::tr ("Active");
	m_PlanPreview += " / ";
	m_PlanPreview += i2p::i18n::tr ("Next start");
	m_PlanPreview += " / ";
	m_PlanPreview += i2p::i18n::tr ("Review changes");
	for (size_t i = 0; i < labels.size (); ++i)
		m_PlanPreview += " | " + std::string (labels[i]) + " " + std::to_string (m_ActivePlan.values[i]) + "/"
			+ std::to_string (m_StoredPlan.values[i]) + "/" + std::to_string (m_DraftPlan.values[i]);
	m_PlanPreview += " | ";
	m_PlanPreview += i2p::i18n::tr ("Fewer hops can reduce privacy. Zero rate means unlimited.");
	const auto field = m_PlanIndex;
	if (!field && !m_Guide && m_PreviousPlan)
	{
		m_PlanPreview += " | R ";
		m_PlanPreview += i2p::i18n::tr ("Review previous settings");
	}
	if (field >= (m_Guide ? 2u : labels.size ()))
	{
		BeginPrompt (PromptKind::ConfirmPlan, std::string (i2p::i18n::tr ("Save for next start")) + "? [y/N] ");
		return;
	}
	auto label = std::string (labels[field]) + " (" + std::to_string (m_Guide ? 1u : m_DraftPlan.low[field]) + ".."
		+ std::to_string (m_DraftPlan.high[field]) + ") ";
	BeginPrompt (PromptKind::PlanField, label, m_Guide ? "" : std::to_string (m_DraftPlan.values[field]));
}

void App::BeginShutdownPrompt (bool immediate)
{
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return;
	}
	if (immediate)
		BeginPrompt (PromptKind::ConfirmShutdownImmediate, "Stop the daemon immediately? Type SHUTDOWN to confirm: ");
	else
		BeginPrompt (PromptKind::ConfirmShutdownGraceful, "Begin graceful shutdown (stop accepting tunnels)? [y/N] ");
}

void App::BeginBandwidthPrompt ()
{
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return;
	}
	BeginPrompt (PromptKind::Bandwidth, "bandwidth class K/L/M/N/O/P/X: ");
}

void App::BeginSharePrompt ()
{
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return;
	}
	BeginPrompt (PromptKind::Share, "share ratio percent 0-100: ");
}

using terminal::HostsFilename;
#ifdef _WIN32
// Explicit user SID and a protected DACL prevent inherited access.
HANDLE OpenHostsFile (const std::string & name, bool save)
{
	const std::wstring path (name.begin (), name.end ());
	if (!save)
		return CreateFileW (path.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
			FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	HANDLE token = nullptr;
	if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token)) return INVALID_HANDLE_VALUE;
	alignas (TOKEN_USER) std::array<BYTE, sizeof (TOKEN_USER) + SECURITY_MAX_SID_SIZE> storage { };
	DWORD used = 0;
	const auto fetched
		= GetTokenInformation (token, TokenUser, storage.data (), static_cast<DWORD> (storage.size ()), &used);
	CloseHandle (token);
	if (!fetched) return INVALID_HANDLE_VALUE;
	LPWSTR sid = nullptr;
	if (!ConvertSidToStringSidW (reinterpret_cast<TOKEN_USER *> (storage.data ())->User.Sid, &sid))
		return INVALID_HANDLE_VALUE;
	std::array<wchar_t, 512> policy { };
	const auto length = std::swprintf (policy.data (), policy.size (), L"O:%lsD:P(A;;FA;;;%ls)", sid, sid);
	LocalFree (sid);
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	if (length <= 0
		|| !ConvertStringSecurityDescriptorToSecurityDescriptorW (
			policy.data (), SDDL_REVISION_1, &descriptor, nullptr))
		return INVALID_HANDLE_VALUE;
	SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
	auto handle = CreateFileW (
		path.c_str (), GENERIC_READ | GENERIC_WRITE, 0, &attributes, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	LocalFree (descriptor);
	return handle;
}
#endif

// Reads require a regular, single-link file with the exact announced
// size. A failed exclusive export may leave a private partial file.
// Never unlink a path that may already identify a different file.
bool HostsFile (const std::string & name, std::string & data, bool save, bool reseed = false)
{
	if (reseed)
	{
		if (!save || name != "i2preseed.zip" || data.size () > i2p::tui::MAX_RESEED_EXPORT || data.size () < 22
			|| !data.starts_with ("PK\003\004") || data.compare (data.size () - 22, 4, "PK\005\006"))
			return false;
	}
	else if (!HostsFilename (name) || (save && (data.empty () || data.size () > 1048576)))
		return false;
	if (!save) data.reserve (262144);
#ifdef _WIN32
	auto handle = OpenHostsFile (name, save);
	if (handle == INVALID_HANDLE_VALUE) return false;
	BY_HANDLE_FILE_INFORMATION info { };
	bool ok = GetFileType (handle) == FILE_TYPE_DISK && GetFileInformationByHandle (handle, &info)
		&& !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
		&& info.nNumberOfLinks == 1 && !info.nFileSizeHigh;
	DWORD count = 0;
	if (ok && save)
	{
		DWORD flags = 0;
		ok = !info.nFileSizeLow
			&& GetVolumeInformationByHandleW (handle, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0)
			&& (flags & FILE_PERSISTENT_ACLS)
			&& WriteFile (handle, data.data (), static_cast<DWORD> (data.size ()), &count, nullptr)
			&& count == data.size () && FlushFileBuffers (handle);
	}
	else if (ok)
	{
		ok = info.nFileSizeLow && info.nFileSizeLow <= 262144;
		if (ok)
		{
			data.resize (info.nFileSizeLow);
			ok = ReadFile (handle, data.data (), info.nFileSizeLow, &count, nullptr) && count == data.size ();
		}
	}
	return CloseHandle (handle) && ok;
#else
	const int flags = O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY;
	const int fd = save ? ::open (name.c_str (), flags | O_WRONLY | O_CREAT | O_EXCL, 0600)
						: ::open (name.c_str (), flags | O_RDONLY);
	if (fd < 0) return false;
	struct stat info { };
	bool ok = !::fstat (fd, &info) && S_ISREG (info.st_mode) && info.st_nlink == 1;
	if (save)
		ok = ok && !info.st_size && !(info.st_mode & 0077);
	else if (ok)
	{
		ok = info.st_size > 0 && info.st_size <= 262144;
		if (ok) data.resize (static_cast<size_t> (info.st_size));
	}
	for (size_t pos = 0; ok && pos < data.size ();)
	{
		const auto amount = save ? ::write (fd, data.data () + pos, data.size () - pos)
								 : ::read (fd, data.data () + pos, data.size () - pos);
		if (amount <= 0)
			ok = false;
		else
			pos += static_cast<size_t> (amount);
	}
	char extra;
	if (ok) ok = save ? ::fsync (fd) == 0 : ::read (fd, &extra, 1) == 0;
	return ::close (fd) == 0 && ok;
#endif
}

void App::DropHosts ()
{
	auto id = std::exchange (m_HostsTicket, std::string { });
	std::string ignored;
	if (m_Connected && !id.empty ()) Request ("HOSTS-CANCEL " + id, ignored, RequestMode::Quiet);
}

// Stage a hosts.txt transfer before operator confirmation. A local
// import streams the selected file in 448-byte encoded parts under a
// 20 s deadline and checks every reply's acknowledged byte offset and
// final-part ticket condition; an export first validates the request
// line with the daemon. Any failure leaves no confirmation prompt and
// the ticket is cleared by DropHosts() or the next attempt.
bool App::PreviewHosts (const std::string & input, bool exporting)
{
	DropHosts ();
	std::string payload;
	m_HostsExport = exporting;
	if (exporting)
	{
		if (!i2p::tui::ParseRequest ("I2PDTUI/1 " + input) || !Request (input, payload, RequestMode::Quiet)) return false;
	}
	else
	{
		std::string data;
		if (!HostsFile (input, data, false)
			|| !Request ("HOSTS-BEGIN " + std::to_string (data.size ()), payload, RequestMode::Quiet))
			return false;
		auto id = MapValue (ParseFieldMap (payload), "ticket");
		if (!i2p::tui::HostsTicket (id)) return false;
		m_HostsTicket = id;
		const auto deadline = std::chrono::steady_clock::now () + 20s;
		for (size_t pos = 0; pos < data.size (); pos += 448)
		{
			const auto part = std::string_view (data).substr (pos, 448);
			if (g_Stop || std::chrono::steady_clock::now () >= deadline
				|| !Request ("HOSTS-PART " + id + " " + std::to_string (pos) + " " + i2p::tui::EncodeHostsPart (part),
					payload, RequestMode::Quiet))
				return false;
			const auto reply = ParseFieldMap (payload);
			if (ToInt (MapValue (reply, "bytes"), -1) != static_cast<int> (pos + part.size ())
				|| (MapValue (reply, "ticket") == id) == (pos + part.size () == data.size ()))
				return false;
		}
	}
	const auto fields = ParseFieldMap (payload);
	const auto & id = MapValue (fields, "ticket");
	if (!i2p::tui::HostsTicket (id)) return false;
	m_HostsTicket = id;
	m_HostsBytes = ToInt (MapValue (fields, "bytes"), -1);
	const auto records = ToInt (MapValue (fields, "records"), -1);
	if (records < 0 || records > 2048 || m_HostsBytes < 0 || m_HostsBytes > 1048576) return false;
	m_ReviewPreview = exporting ? i2p::i18n::tr ("Public entries: %d. Missing: %d. Private entries and notes excluded.",
									  records, ToInt (MapValue (fields, "missing")))
								: i2p::i18n::tr ("New: %d. Duplicates: %d. Conflicts: %d. Blocked: %d. Last new entry "
												 "wins. Existing names stay unchanged.",
									  records, ToInt (MapValue (fields, "duplicates")),
									  ToInt (MapValue (fields, "conflicts")), ToInt (MapValue (fields, "blocked")));
	if (!records)
	{
		DropHosts ();
		SetStatus (m_ReviewPreview, false);
	}
	else
		BeginPrompt (PromptKind::HostsConfirm, "Confirm hosts.txt transfer? [y/N] ");
	return true;
}

// Download the staged hosts.txt in 4096-byte pages under a 20 s
// deadline and create the local file exclusively through HostsFile().
// The payload must end in LF; a partial or stalled transfer writes no
// file, and the staging ticket is cleared only after every page
// arrived.
bool App::SaveHosts (const std::string & name)
{
	if (!HostsFilename (name) || m_HostsBytes <= 0 || m_HostsBytes > 1048576) return false;
	const auto deadline = std::chrono::steady_clock::now () + 20s;
	std::string data, page;
	data.reserve (static_cast<size_t> (m_HostsBytes));
	for (int pos = 0; pos < m_HostsBytes; pos += 4096)
	{
		if (g_Stop || std::chrono::steady_clock::now () >= deadline
			|| !Request ("HOSTS-READ " + m_HostsTicket + " " + std::to_string (pos), page, RequestMode::Quiet)
			|| page.size () != static_cast<size_t> (std::min (4096, m_HostsBytes - pos)))
			return false;
		data += page;
	}
	m_HostsTicket.clear ();
	return data.ends_with ('\n') && HostsFile (name, data, true);
}

void App::ReviewAddresses (std::string name)
{
	m_Reviews.clear ();
	m_ReviewIndex = 0;
	std::string payload, primary;
	const bool pending = name.empty ();
	if (!Request (pending ? "ADDRESS-PENDING" : "ADDRESS-CHOICES " + name, payload)) return;
	for (auto line : Split (payload, '\n'))
	{
		if (m_Reviews.size () >= 32) break;
		if (pending && line.starts_with ("change="))
		{
			const auto text = i2p::tui::UnescapeValue (line.substr (7));
			const auto parts = Split (text, '|');
			if (parts.size () != 6 || parts[0].size () != 32) continue;
			const std::string id (parts[0]);
			std::string description = SanitizeText (parts[1]) + " " + SanitizeText (parts[2]);
			if (!parts[3].empty ()) description += " <- " + SanitizeText (parts[3]);
			description += " (#" + SanitizeText (parts[4]) + ")";
			m_Reviews.push_back (
				{ description, "ADMIN ADDRESS-APPROVE " + id, "ADMIN ADDRESS-REJECT " + id, { }, { } });
		}
		else if (!pending && line.starts_with ("choice="))
		{
			const auto label = i2p::tui::UnescapeValue (line.substr (7));
			if (!i2p::tui::AddressLabel (label))
			{
				m_Reviews.clear ();
				break;
			}
			if (primary.empty ())
			{
				primary = label;
				m_Reviews.push_back ({ name + " " + primary, { }, { }, name, label });
			}
			else
			{
				const auto operands = name + " " + primary + " " + label;
				m_Reviews.push_back ({ name + " " + primary + " -> " + label, "ADMIN ADDRESS-SELECT " + operands,
					"ADMIN ADDRESS-DROP " + operands, name, label });
			}
		}
	}
	if (m_Reviews.empty ())
		SetStatus ("No changes or alternatives", false);
	else
		PromptReview ();
}

void App::ClearConflictState ()
{
	m_Conflicts.clear ();
	m_ConflictIndex = 0;
	m_ConflictRevision = 0;
	m_ConflictTruncated = false;
	m_ConflictPendingAdopt = false;
	m_ConflictPendingRevision = 0;
	m_ConflictPendingName.clear ();
	m_ConflictPendingOffered.clear ();
}

// Load the bounded conflict snapshot. Every row and header field is
// validated before replacing the cached list; the captured resolution
// revision belongs to exactly this snapshot and is discarded on cancel
// or on the next load.
bool App::LoadConflicts ()
{
	ClearConflictState ();
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return false;
	}
	std::string payload;
	if (!Request ("ADDRESS-CONFLICTS 200", payload)) return false;
	const auto reject = [this] ()
	{
		ClearConflictState ();
		SetStatus ("Invalid address conflict list", true);
		return false;
	};
	std::vector<AddressConflictRow> rows;
	uint64_t revision = 0, count = 0;
	bool haveRevision = false, haveCount = false, haveTruncated = false, truncated = false;
	for (auto line : Split (payload, '\n'))
	{
		if (line.empty ()) continue;
		if (line.starts_with ("revision="))
		{
			if (haveRevision) return reject ();
			const auto parsed = i2p::tui::detail::ParseUnsigned (i2p::tui::UnescapeValue (line.substr (9)));
			if (!parsed || !*parsed) return reject ();
			revision = *parsed;
			haveRevision = true;
		}
		else if (line.starts_with ("conflict.count="))
		{
			if (haveCount) return reject ();
			const auto parsed = i2p::tui::detail::ParseUnsigned (i2p::tui::UnescapeValue (line.substr (15)));
			if (!parsed || *parsed > i2p::tui::MAX_ADDRESS_CONFLICT_RECORDS_PER_REQUEST) return reject ();
			count = *parsed;
			haveCount = true;
		}
		else if (line.starts_with ("conflict.truncated="))
		{
			if (haveTruncated) return reject ();
			const auto value = i2p::tui::UnescapeValue (line.substr (19));
			if (value != "0" && value != "1") return reject ();
			truncated = value == "1";
			haveTruncated = true;
		}
		else if (line.starts_with ("conflict="))
		{
			if (rows.size () >= i2p::tui::MAX_ADDRESS_CONFLICT_RECORDS_PER_REQUEST) return reject ();
			const auto value = i2p::tui::UnescapeValue (line.substr (9));
			const auto parts = Split (value, '|');
			if (parts.size () != 5 || !i2p::tui::AddressHostName (parts[0]) || !i2p::tui::AddressLabel (parts[1])
				|| (parts[2] != "-" && !i2p::tui::AddressLabel (parts[2])))
				return reject ();
			const auto source = [] (std::string_view raw) -> std::optional<std::string>
			{
				if (raw == "-") return std::string { };
				if (raw.empty () || raw.size () > 256) return std::nullopt;
				auto clean = SanitizeText (raw);
				if (clean.empty ()) return std::nullopt;
				return clean;
			};
			auto offeredSource = source (parts[3]);
			auto currentSource = source (parts[4]);
			if (!offeredSource || !currentSource) return reject ();
			AddressConflictRow row;
			row.name = std::string (parts[0]);
			row.offered = std::string (parts[1]);
			row.current = parts[2] == "-" ? std::string { } : std::string (parts[2]);
			row.offeredSource = std::move (*offeredSource);
			row.currentSource = std::move (*currentSource);
			rows.push_back (std::move (row));
		}
		else
			return reject ();
	}
	if (!haveRevision || !revision || !haveCount || !haveTruncated || count != rows.size ()) return reject ();
	m_Conflicts = std::move (rows);
	m_ConflictRevision = revision;
	m_ConflictTruncated = truncated;
	m_ConflictIndex = 0;
	m_Dirty = true;
	return true;
}

void App::OpenConflicts ()
{
	if (!LoadConflicts ()) return;
	if (m_Conflicts.empty ())
	{
		SetStatus ("No address conflicts", false);
		return;
	}
	m_ConflictIndex = 0;
	PromptConflictReview ();
}

void App::PromptConflictReview ()
{
	if (m_Conflicts.empty () || m_ConflictIndex >= m_Conflicts.size () || !m_ConflictRevision)
	{
		ClearConflictState ();
		SetStatus ("Invalid address conflict list", true);
		return;
	}
	const auto & row = m_Conflicts[m_ConflictIndex];
	const auto current = row.current.empty () ? std::string ("-") : row.current;
	m_ReviewPreview = std::to_string (m_ConflictIndex + 1) + "/" + std::to_string (m_Conflicts.size ()) + " "
		+ SanitizeText (row.name) + " " + current + " -> " + row.offered + "  "
		+ std::string (i2p::i18n::tr ("Offered source")) + ": "
		+ (row.offeredSource.empty () ? std::string (i2p::i18n::tr ("unknown")) : row.offeredSource) + "  "
		+ std::string (i2p::i18n::tr ("Current source")) + ": "
		+ (row.currentSource.empty () ? std::string (i2p::i18n::tr ("local or unknown")) : row.currentSource) + "  "
		+ std::string (i2p::i18n::tr ("a adopt, k keep, Enter next"));
	if (m_ConflictTruncated) m_ReviewPreview += "  " + std::string (i2p::i18n::tr ("more conflicts exist"));
	BeginPrompt (PromptKind::ConflictReview, std::string (i2p::i18n::tr ("a/k ")));
}

void App::PrepareConflictResolution (bool adopt)
{
	if (m_ConflictIndex >= m_Conflicts.size () || !m_ConflictRevision)
	{
		ClearConflictState ();
		SetStatus ("Invalid address conflict list", true);
		return;
	}
	const auto row = m_Conflicts[m_ConflictIndex];
	if (!i2p::tui::AddressHostName (row.name) || !i2p::tui::AddressLabel (row.offered))
	{
		ClearConflictState ();
		SetStatus ("Invalid address conflict list", true);
		return;
	}
	m_ConflictPendingAdopt = adopt;
	m_ConflictPendingRevision = m_ConflictRevision;
	m_ConflictPendingName = row.name;
	m_ConflictPendingOffered = row.offered;
	const auto current = row.current.empty () ? std::string ("-") : row.current;
	std::string notice;
	if (adopt)
		notice = std::string (i2p::i18n::tr ("Adopting replaces the current binding with the offered destination."));
	else
		notice = std::string (i2p::i18n::tr ("Keeping dismisses this conflict without changing the current binding."));
	m_ReviewPreview = row.name + " " + current + " -> " + row.offered + "  " + notice;
	std::string label;
	if (adopt)
		label = std::string (i2p::i18n::tr ("Adopt the offered destination for '%s'? [y/N] ", row.name.c_str ()));
	else
		label = std::string (
			i2p::i18n::tr ("Keep the current binding for '%s' and dismiss this conflict? [y/N] ", row.name.c_str ()));
	BeginPrompt (PromptKind::ConfirmConflict, label);
}

void App::PromptReview ()
{
	const auto & item = m_Reviews.at (m_ReviewIndex);
	const bool pending = item.accept.starts_with ("ADMIN ADDRESS-APPROVE ");
	m_ReviewPreview = std::to_string (m_ReviewIndex + 1) + "/" + std::to_string (m_Reviews.size ()) + " "
		+ item.description + "   "
		+ std::string (pending		   ? i2p::i18n::tr ("+ approve, - reject, Enter next")
				: item.accept.empty () ? i2p::i18n::tr ("Aliases a all/f feed/u unknown, n note, Enter next")
									   : i2p::i18n::tr ("+ select, - drop, a/f/u aliases, n note, Enter next"));
	BeginPrompt (PromptKind::AddressReview, pending ? "+/- " : item.accept.empty () ? "a/f/u/n " : "+/-/a/f/u/n ");
}

void App::AskAddressReplace (std::string name, std::string destination)
{
	if (name.empty () || destination.empty ()) return;
	std::string page;
	if (!Request ("ADDRESS-FIND a " + name + " 0 *", page)) return;
	m_ReplaceRevision = ToU64 (MapValue (ParseFieldMap (page), "revision"));
	if (!m_ReplaceRevision)
	{
		SetStatus ("Search expired", true);
		return;
	}
	m_PendingAddressName = std::move (name);
	m_PendingAddressDestination = std::move (destination);
	BeginPrompt (PromptKind::AddressReplace,
		i2p::i18n::tr ("Address '%s' already exists. Replace its destination? [y/N] ", m_PendingAddressName.c_str ()));
}

const TunnelServiceRow * App::SelectedTunnelService () const
{
	if (m_ServiceSelection < 0 || m_ServiceSelection >= static_cast<int> (m_TunnelServices.size ())) return nullptr;
	return &m_TunnelServices[static_cast<size_t> (m_ServiceSelection)];
}

void App::EnsureServiceSelectionVisible (int visible)
{
	if (visible <= 0) return;
	if (m_ServiceSelection < m_Scroll)
		m_Scroll = m_ServiceSelection;
	else if (m_ServiceSelection >= m_Scroll + visible)
		m_Scroll = m_ServiceSelection - visible + 1;
	if (m_Scroll < 0) m_Scroll = 0;
	m_Dirty = true;
}

void App::BeginTunnelServicePrompt (bool start)
{
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return;
	}
	const auto * service = SelectedTunnelService ();
	if (!service)
	{
		SetStatus (std::string (i2p::i18n::tr ("no configured tunnel is selected")), true);
		return;
	}
	if (!service->controllable)
	{
		SetStatus ("Read-only service", true);
		return;
	}
	if (start == service->running)
	{
		SetStatus (std::string (start ? i2p::i18n::tr ("tunnel is already running")
									  : i2p::i18n::tr ("tunnel is already stopped")),
			false);
		return;
	}
	m_PendingServiceTicket = service->ticket;
	const std::string label = start ? i2p::i18n::tr ("Start tunnel '%s'?", service->name.c_str ())
									: i2p::i18n::tr ("Stop tunnel '%s'?", service->name.c_str ());
	BeginPrompt (start ? PromptKind::ConfirmTunnelStart : PromptKind::ConfirmTunnelStop,
		label + " " + std::string (i2p::i18n::tr ("[y/N] ")));
}

void App::SendTorrentCommand (std::string_view command)
{
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return;
	}
	if (!i2p::tui::RequestLineFits (command.size ()))
	{
		SetStatus ("command is too long", true);
		return;
	}
	// Bind the reply to the requested tunnel before lending the
	// connection to a write. Do not copy private operands to parse it.
	auto target = command;
	const auto verb = i2p::tui::detail::NextToken (target);
	const auto tunnel = i2p::tui::detail::NextToken (target);
	if (!verb.starts_with ("TORRENT-") || !i2p::tui::detail::ParseIndex (tunnel))
		return SetStatus ("Invalid request", true);
	std::string payload;
	if (!Request (command, payload, RequestMode::Write)) return;
	if (ParseCommandResult (payload, tunnel, { }) == CommandDisposition::Ok && verb == "TORRENT-BATCH")
	{
		const auto fields = ParseFieldMap (payload);
		m_ReportOffset = 0;
		const auto selected = ui::MarkedIds (m_Marked);
		std::optional<std::string_view> failures;
		if (fields.contains ("batch.failed")) failures = MapValue (fields, "batch.failed");
		m_BatchReport = i2p::tui::BatchReceipt (MapValue (fields, "batch.outcomes"),
			ToU64 (MapValue (fields, "batch.revision")), m_ListPage.revision, selected, failures);
		if (m_BatchReport.empty ())
		{
			// Old or partial response. Retain every mark.
			std::string ids;
			for (const auto id : selected) ids += std::to_string (id) + " ";
			SetStatus (std::string (i2p::i18n::tr ("Unconfirmed IDs: ")) + ids, true);
		}
		else
		{
			bool uncertain = false, pending = false;
			for (const auto & [id, status] : m_BatchReport)
			{
				if (status == "accepted" || status == "unchanged") m_Marked.erase (id);
				if (status == "unknown") uncertain = true;
				if (status == "accepted") pending = true;
			}
			if (uncertain) SetStatus ("Outcome unknown, check before retrying", true);
			else if (failures)
				SetStatus (std::string (i2p::i18n::tr ("Unconfirmed IDs: ")) + std::string (*failures), true);
			else if (pending) SetStatus ("Request pending. Refresh before retrying.", false);
			else SetStatus ("Already in requested state", false);
		}
		m_Dirty = true;
	}
	ScheduleTorrentRefresh (false);
}

void App::ScheduleTorrentRefresh (bool includeTunnels)
{
	auto now = std::chrono::steady_clock::now ();
	if (includeTunnels) m_NextTorrentTunnels = now;
	m_NextTorrentList = now;
	m_NextTorrentSession = now;
	m_NextTorrentDht = now;
	m_NextTorrentDetail = now;
}

void App::ResetTorrentAuxState ()
{
	if (!m_GlobalSnapshot) m_Consume = { };
	m_Tables[static_cast<size_t> (Tab::Torrents)] = { };
	m_Lost[static_cast<size_t> (Tab::Torrents)] = false;
	for (size_t i = TAB_NAMES.size (); i < TAB_NAMES.size () + m_SectionPages.size (); ++i)
	{
		m_Tables[i] = { };
		m_Lost[i] = false;
	}
	m_SectionPages = { };
	m_MarkedFiles.clear ();
	m_MarkedFileRevision = 0;
	m_ListPage = m_DetailPage = { };
	m_Marked.clear ();
	m_PendingBatch.clear ();
	m_BatchReport.clear ();
	m_ListCursor = 0;
	m_TorrentFilter.clear ();
	m_PendingFileRevision = 0;
	// Session and DHT counters belong to one tunnel (and one daemon
	// instance). Never keep showing the previous values while the new
	// snapshot is pending or if it fails.
	m_TorrentSession = TorrentSessionInfo { };
	m_TorrentSessionLoaded = false;
	m_TorrentDht = TorrentDhtInfo { };
	m_TorrentDhtLoaded = false;
	// A comment page belongs to one torrent of one tunnel; never carry an
	// offset across a session or selection change.
	m_TorrentCommentOffset = 0;
}

int App::CurrentSelectedId () const
{
	if (m_TorrentSelection < 0 || m_TorrentSelection >= static_cast<int> (m_TorrentView.size ())) return -1;
	size_t index = m_TorrentView[m_TorrentSelection];
	if (index >= m_Torrents.size ()) return -1;
	return m_Torrents[index].id;
}

const TorrentRow * App::SelectedTorrent () const
{
	if (m_TorrentSelection < 0 || m_TorrentSelection >= static_cast<int> (m_TorrentView.size ())) return nullptr;
	size_t index = m_TorrentView[m_TorrentSelection];
	if (index >= m_Torrents.size ()) return nullptr;
	return &m_Torrents[index];
}

const TorrentTunnelRow * App::ActiveTunnel () const
{
	for (const auto & tunnel : m_TorrentTunnels)
		if (tunnel.index == m_TorrentTunnel) return &tunnel;
	return nullptr;
}

bool App::RequireTorrentTunnel ()
{
	if (!m_Connected)
	{
		SetStatus ("daemon is not connected", true);
		return false;
	}
	if (m_TorrentTunnel < 0 || !ActiveTunnel () || ActiveTunnel ()->name != m_TorrentTunnelName)
	{
		SetStatus ("no torrent tunnel is available", true);
		return false;
	}
	return true;
}

void App::SetStatus (std::string message, bool error)
{
	m_StatusMessage = BoundUtf8 (SanitizeText (message), 1024);
	m_StatusError = error;
	m_StatusExpiry = std::chrono::steady_clock::now () + (error ? 20s : 8s);
	m_Dirty = true;
}

void App::RestartTorrentList ()
{
	if (!m_GlobalSnapshot) m_Consume = { };
	// Keep the revision for validating existing marks. A new
	// query starts with zero cursor, offset and wire revision.
	m_ListCursor = 0;
	m_ListPage.offset = m_ListPage.next = m_ListPage.count = m_ListPage.total = 0;
	m_Torrents.clear ();
	m_TorrentsLoaded = false;
	m_TorrentView.clear ();
	m_TorrentSelection = m_TorrentScroll = 0;
	m_NextTorrentList = std::chrono::steady_clock::now ();
}

void App::RebuildTorrentView (int preferredId)
{
	m_TorrentView.clear ();
	// A live metric can change after the cursor captured it.
	// Keep the global ordering from the daemon unchanged.
	for (size_t i = 0; i < m_Torrents.size (); ++i) m_TorrentView.push_back (i);

	int selection = 0;
	if (preferredId >= 0)
	{
		for (size_t i = 0; i < m_TorrentView.size (); ++i)
		{
			if (m_Torrents[m_TorrentView[i]].id == preferredId)
			{
				selection = static_cast<int> (i);
				break;
			}
		}
	}
	if (m_TorrentView.empty ())
		selection = 0;
	else
		selection = std::clamp (selection, 0, static_cast<int> (m_TorrentView.size ()) - 1);
	m_TorrentSelection = selection;
	m_TorrentScroll = std::clamp (m_TorrentScroll, 0, std::max (0, static_cast<int> (m_TorrentView.size ()) - 1));
	if (m_TorrentSelection < m_TorrentScroll) m_TorrentScroll = m_TorrentSelection;
}

void App::EnsureTorrentSelectionVisible (int visible)
{
	if (m_TorrentView.empty () || visible <= 0) return;
	m_TorrentSelection = std::clamp (m_TorrentSelection, 0, static_cast<int> (m_TorrentView.size ()) - 1);
	if (m_TorrentSelection < m_TorrentScroll) m_TorrentScroll = m_TorrentSelection;
	if (m_TorrentSelection >= m_TorrentScroll + visible) m_TorrentScroll = m_TorrentSelection - visible + 1;
	int maximum = std::max (0, static_cast<int> (m_TorrentView.size ()) - visible);
	m_TorrentScroll = std::clamp (m_TorrentScroll, 0, maximum);
}

int App::TorrentPageRows () const
{
	int height = 0;
	int width = 0;
	terminal::Dimensions (height, width);
	(void)width;
	int content = std::max (0, height - 4);
	return std::max (1, content - 1);
}

void App::EnterTorrentDetails ()
{
	auto torrent = SelectedTorrent ();
	if (!torrent)
	{
		SetStatus ("no torrent selected", true);
		return;
	}
	if (!RequireTorrentTunnel ()) return;
	if (!m_GlobalSnapshot) m_Consume = { };
	for (size_t i = TAB_NAMES.size (); i < TAB_NAMES.size () + m_SectionPages.size (); ++i)
	{
		m_Tables[i] = { };
		m_Lost[i] = false;
	}
	m_SectionPages = { };
	m_TableRow = -1;
	m_MarkedFiles.clear ();
	m_MarkedFileRevision = 0;
	m_TorrentDetails = true;
	m_TorrentDetail = TorrentDetail { };
	m_TorrentDetail.info = *torrent;
	m_TorrentDetail.loaded = false;
	m_TorrentDetailTab = TorrentDetailTab::General;
	m_DetailPage = { };
	m_TorrentDetailScroll = 0;
	m_TorrentCommentOffset = 0;
	m_NextTorrentDetail = Clock::time_point::min ();
	m_Dirty = true;
}

void App::ChooseDetail (TorrentDetailTab tab)
{
	if (!CursorInDetail () || tab == m_TorrentDetailTab) return;
	// Each section has its own server cursor. Files, trackers and peers
	// use unrelated revisions even when the displayed offsets coincide.
	if (!m_GlobalSnapshot) m_Consume = { };
	m_SectionPages[static_cast<size_t> (m_TorrentDetailTab)] = m_DetailPage;
	Current ().CancelRegion ();
	m_Restore.reset ();
	m_TorrentDetailTab = tab;
	m_DetailPage = m_SectionPages[static_cast<size_t> (tab)];
	m_TorrentDetail.loaded = false;
	m_TableRow = -1;
	m_TorrentDetailScroll = 0;
	m_NextTorrentDetail = Clock::time_point::min ();
	m_Dirty = true;
}

void App::LeaveTorrentDetails ()
{
	if (!m_GlobalSnapshot) m_Consume = { };
	m_Restore.reset ();
	m_TableRow = -1;
	m_MarkedFiles.clear ();
	m_MarkedFileRevision = 0;
	m_TorrentDetails = false;
	m_TorrentDetail = TorrentDetail { };
	m_TorrentCommentOffset = 0;
	m_Dirty = true;
}

/// @brief Move the retained-comment window by one daemon-side page.
///
/// The daemon keeps a larger retained set but emits at most
/// MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST records per TORRENT-DETAIL
/// reply, so paging is an offset request, not a local slice of what is
/// already on screen. The offset is clamped to the last page that still
/// holds a retained record; the display always refreshes, because only
/// the daemon knows whether the set shrank between pages.
///
/// @param direction Positive for older records, negative for newer; 0
/// is ignored.
/// @pre The comments tab is active; the caller checks that.
/// @post A daemon that does not report `comments.offset` produces a
/// status message instead of an offset argument the parser would
/// reject.
void App::PageTorrentComments (int direction)
{
	if (!direction) return;
	if (!m_TorrentDetail.comments.contains ("comments.offset"))
	{
		// A daemon without page reporting would reject the offset argument;
		// say so instead of showing a remote bad-argument error.
		SetStatus ("this daemon does not report comment paging", true);
		return;
	}
	const uint64_t page = i2p::tui::MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST;
	const uint64_t total = std::min<uint64_t> (ToU64 (MapValue (m_TorrentDetail.comments, "comments.total")),
		static_cast<uint64_t> (i2p::tui::MAX_TORRENT_COMMENT_OFFSET) + 1);
	int64_t next = static_cast<int64_t> (m_TorrentCommentOffset)
		+ (direction > 0 ? static_cast<int64_t> (page) : -static_cast<int64_t> (page));
	if (next < 0) next = 0;
	// The last page is the one that holds the oldest retained record;
	// never request an offset the parser would reject.
	const int64_t lastPage = total ? static_cast<int64_t> (((total - 1) / page) * page) : 0;
	if (next > lastPage) next = lastPage;
	if (next != m_TorrentCommentOffset)
	{
		if (!m_GlobalSnapshot) m_Consume = { };
		m_TorrentDetail.loaded = false;
		Current ().Update ({ }, 1, m_Prefs.ignoreCase);
		TargetLost () = false;
		m_TorrentCommentOffset = static_cast<int> (next);
		m_TorrentDetailScroll = 0;
		SetStatus (std::string (i2p::i18n::tr ("comments page from record "))
				+ std::to_string (m_TorrentCommentOffset + 1) + " " + std::string (i2p::i18n::tr ("of "))
				+ std::to_string (total),
			false);
	}
	// Refresh even when the page did not move: the retained set may have
	// shrunk and only the daemon knows the real offset.
	m_NextTorrentDetail = std::chrono::steady_clock::now ();
	m_Dirty = true;
}

bool App::TerminalTooSmall () const
{
	int height = 0, width = 0;
	terminal::Dimensions (height, width);
	return height < 6 || width < 40;
}

// Keep only redacted hosts from one revision and page.
// The command carries a slot number, never an arbitrary URL.
void App::ShowWebPage (int offset)
{
	const auto & info = m_TorrentDetail.info;
	m_WebChoices.clear ();
	if (offset < 0 || offset >= 32 || info.id != m_PendingTorrentId || info.hash != m_PendingTrackerHash
		|| m_PendingPolicy != std::to_string (info.policyRevision))
	{
		SetStatus ("selected torrent changed; edit cancelled", true);
		return;
	}
	std::string payload;
	if (!Request ("TORRENT-PAGE " + std::to_string (m_TorrentTunnel) + " " + std::to_string (info.id) + " web "
				+ std::to_string (offset) + " 3 " + m_PendingPolicy,
			payload))
		return;
	const auto fields = ParseFieldMap (payload);
	const auto count = ToInt (MapValue (fields, "page.count"));
	m_WebTotal = ToInt (MapValue (fields, "page.total"));
	if (MapValue (fields, "page.stale") != "0" || MapValue (fields, "page.revision") != m_PendingPolicy
		|| MapValue (fields, "detail.hash") != info.hash || ToInt (MapValue (fields, "detail.id")) != info.id
		|| m_WebTotal <= offset || m_WebTotal > 32 || count != std::min (3, m_WebTotal - offset))
	{
		SetStatus ("selected torrent changed; edit cancelled", true);
		return;
	}
	m_WebOffset = offset;
	m_FetchPreview
		= std::to_string (offset + 1) + "-" + std::to_string (offset + count) + "/" + std::to_string (m_WebTotal);
	for (int i = 0; i < count; ++i)
	{
		const auto prefix = "web." + std::to_string (i);
		const auto slot = ToInt (MapValue (fields, prefix + ".slot"));
		const auto & host = MapValue (fields, prefix + ".host");
		if (slot != offset + i + 1 || host.empty () || host.size () > 259
			|| host.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.:")
				!= std::string::npos)
		{
			SetStatus ("No I2P web seed available", true);
			return;
		}
		m_WebChoices.emplace (slot, host);
		m_FetchPreview += " | " + std::to_string (slot) + " " + host;
		if (info.webEnabled && slot == ToInt (MapValue (fields, "detail.webSlot")))
			m_FetchPreview += " " + std::string (i2p::i18n::tr (info.webActive ? "active" : "enabled"));
		const auto retry = ToInt (MapValue (fields, prefix + ".retry"));
		if (retry > 0)
		{
			m_FetchPreview += ' ';
			m_FetchPreview += i2p::i18n::tr ("Retry in %d s", retry);
		}
	}
	BeginPrompt (PromptKind::WebPage, "Source number (0 off, -/+ pages): ");
}

/// @brief Enter modal input mode for one prompt kind.
///
/// The prompt owns the keyboard until CommitPrompt or CancelPrompt
/// runs. The overload translates source literals; labels composed
/// with runtime values arrive localized and are never looked up again.
/// @param kind Prompt identity that CommitPrompt switches on.
/// @param label Already localized label; source literals use the
/// translating overload before reaching this ownership boundary.
/// @param initial Pre-filled buffer contents.
/// @warning Refuses to open a prompt on a terminal smaller than the
/// safety floor (see TerminalTooSmall): a destructive confirmation that
///          cannot be displayed must never be committed.
/// @post Input is bounded to 4096 bytes, or 2048 for magnets.
void App::BeginPrompt (PromptKind kind, std::string_view label, std::string initial)
{
	if (TerminalTooSmall ())
	{
		SetStatus ("Terminal is too small for an input prompt", true);
		return;
	}
	m_Prompt = kind;
	if (!m_GlobalSnapshot) m_Consume = { };
	m_Armed = false;
	m_PromptPages.Reset ();
	m_RemovalRevision = (kind == PromptKind::ConfirmRemove || kind == PromptKind::ConfirmRemoveFiles
			|| kind == PromptKind::ConfirmRemoveAll || kind == PromptKind::ConfirmRemoveAllFiles)
		? m_ListPage.revision : 0;
	m_Prefs.keymap.CancelSequence ();
	m_PendingTunnelName = m_TorrentTunnelName;
	m_PromptLabel.assign (label);
	CapturePromptContext ();
	// Only public, non-secret fields may retain undo and kill-ring data.
	const bool sensitive = kind != PromptKind::Filter && kind != PromptKind::LogFilter
		&& kind != PromptKind::Dashboard && kind != PromptKind::BookPrefix && kind != PromptKind::Share
		&& kind != PromptKind::Bandwidth && kind != PromptKind::CommentAdd && kind != PromptKind::PlanField
		&& kind != PromptKind::FilePriority && kind != PromptKind::TorrentLimits;
	const size_t limit = kind == PromptKind::AddMagnet ? 2048 : terminal::text::PromptBuffer::Limit;
	if (!m_InputBuffer.Reset (EditorProfile (), initial, sensitive, limit))
	{
		CancelPrompt ();
		SetStatus ("Text contains unsafe characters or exceeds the field limit", true);
		return;
	}
	m_Dirty = true;
}

static std::string_view BookSourcePrompt (char source)
{
	switch (source)
	{
	case 'f': return i2p::i18n::tr ("Subscriptions · Tab · prefix: ");
	case 'u': return i2p::i18n::tr ("No known source · Tab · prefix: ");
	case 'p': return i2p::i18n::tr ("Private · Tab · prefix: ");
	default: return i2p::i18n::tr ("All public · Tab · prefix: ");
	}
}

/// @brief Consume one key while a prompt is open.
///
/// Modal semantics are deliberate: navigation, tab switching and tool
/// keys are swallowed so a stray arrow or function key cannot trigger a
/// torrent or admin action behind the prompt. Backspace removes one
/// whole UTF-8 sequence rather than one byte, so a multibyte answer
/// (Spanish/Russian/Chinese) stays valid while editing.
///
/// @param key Shared terminal key code from terminal::ReadKey.
/// @return Always true; prompt input completely owns the key.
/// @post An earlier page or a suspended prompt cannot collect
/// consent. A dropped edit invalidates the field until reset.
bool App::HandlePromptKey (int key)
{
	int rows = 0, columns = 0;
	terminal::Dimensions (rows, columns);
	if (rows < 6 || columns < 40)
	{
		m_PromptPages.Reset ();
		m_Armed = false;
	}
	if (m_PromptPages.Count () > 1 && (key == terminal::KEY_PPAGE || key == terminal::KEY_NPAGE))
	{
		m_PromptPages.Turn (key == terminal::KEY_NPAGE);
		m_Armed = false;
		m_Dirty = true;
		return true;
	}
	if (!m_PromptPages.CanSubmit (columns, rows))
	{
		if (key == 27 || key == 7 || key == terminal::KEY_CTRL_C) CancelPrompt ();
		else if (ui::DiscardedEdit (key))
		{
			if (key == terminal::KEY_PASTE) (void)terminal::TakePaste ();
			(void)m_InputBuffer.Handle (terminal::KEY_PASTE_REJECTED);
		}
		m_Dirty = true;
		return true;
	}
	if (m_Prompt == PromptKind::BookPrefix && key == '\t' && !m_InputBuffer.Pending ())
	{
		constexpr std::string_view choices = "afup";
		m_BookOrigin = choices[(choices.find (m_BookOrigin) + 1) % choices.size ()];
		m_PromptLabel.assign (BookSourcePrompt (m_BookOrigin));
		m_PromptPages.Reset ();
		m_Armed = false;
		m_Dirty = true;
		return true;
	}
	// Only actual text fields accept a single framed paste. Never accept
	// pasted consent, a ticket, a batch selection or an administrative verb.
	const bool editable = m_Prompt == PromptKind::AddMagnet || m_Prompt == PromptKind::AddFile
		|| m_Prompt == PromptKind::AddTracker || m_Prompt == PromptKind::CreateTorrent
		|| m_Prompt == PromptKind::CreateTorrentAdvanced || m_Prompt == PromptKind::TorrentFetch
		|| m_Prompt == PromptKind::Filter || m_Prompt == PromptKind::LogFilter || m_Prompt == PromptKind::BookPrefix
		|| m_Prompt == PromptKind::AddressAdd || m_Prompt == PromptKind::AddressNote
		|| m_Prompt == PromptKind::CommentAdd || m_Prompt == PromptKind::ManagedField
		|| m_Prompt == PromptKind::HostsInput || m_Prompt == PromptKind::AddressSubAdd
		|| m_Prompt == PromptKind::ConfigValue;
	Editor::Result result;
	if (key == terminal::KEY_PASTE)
	{
		const auto paste = terminal::TakePaste ();
		result = editable ? m_InputBuffer.Paste (paste) : m_InputBuffer.Handle (terminal::KEY_PASTE_REJECTED);
	}
	else if (editable && key == terminal::KEY_IC && !m_Register.empty ()) result = m_InputBuffer.Paste (m_Register);
	else result = m_InputBuffer.Handle (key);
	if (m_InputBuffer.Pending ()) m_EditorDeadline = Clock::now () + m_Prefs.timeout;
	if (result == Editor::Result::Cancel) CancelPrompt ();
	else if (result == Editor::Result::Submit && m_Armed)
	{
		terminal::Dimensions (rows, columns);
		if (m_PromptPages.CanSubmit (columns, rows)) CommitPrompt ();
		else
		{
			m_PromptPages.Reset ();
			m_Armed = false;
		}
	}
	m_Dirty = true;
	return true;
}

/// @brief Apply a prompt as a filter, ledger edit or typed daemon verb.
///
/// The function is the single place where prompt text turns into an
/// action, so the accepted grammar of every verb is visible together.
///
/// The log filter stays local. A torrent filter opens an ordered
/// list cursor on the next local service request.
///
/// `Confirm*` prompts read yes/no through IsAffirmative before emitting
/// the typed `ADMIN`/`TORRENT-*` verb. The target captured when the
/// prompt opened (m_Pending*) retains its name, hash and id.
///
/// Value prompts are validated and bounded before SendAdminCommand or
/// SendTorrentCommand reports the daemon's typed outcome.
///
/// Prompts clear their state before dispatch, so no path can leave the
/// modal flag set or re-enter with a stale pending target.
///
/// @post The prompt is closed and the screen is scheduled for redraw
/// even when the entered value was rejected.
void App::CommitPrompt ()
{
	if (m_InputBuffer.Rejected () || m_InputBuffer.Pending ())
	{
		CancelPrompt ();
		SetStatus ("Text contains unsafe characters or exceeds the field limit", true);
		return;
	}
	auto kind = m_Prompt;
	auto tunnelName = std::move (m_PendingTunnelName);
	const auto removalRevision = std::exchange (m_RemovalRevision, 0);
	std::string input (m_InputBuffer.Text ());
	m_Prompt = PromptKind::None;
	m_PromptContext.clear ();
	m_PromptLabel.clear ();
	m_PromptPages.Reset ();
	m_Armed = false;
	m_InputBuffer.Reset ();
	m_Dirty = true;
	// Input arrives as bytes. Enter may follow a partial scalar.
	if (!terminal::text::IsValidUtf8 (input))
	{
		SetStatus ("input is not complete valid UTF-8", true);
		return;
	}

	if (kind == PromptKind::ConfirmServiceBatch)
	{
		if (IsAffirmative (Trim (input)))
			ApplyServiceBatch ();
		else
			m_ReviewedServiceBatch.clear ();
		return;
	}

	if (kind == PromptKind::ConfigValue)
	{
		if (!m_Connected)
		{
			SetStatus ("daemon is not connected", true);
			return;
		}
		const auto value = Trim (input);
		if (value.empty () || value.size () > i2p::tui::MAX_CONFIG_VALUE_LENGTH
			|| value.find_first_of (" \t\r\n") != std::string::npos)
		{
			SetStatus ("Invalid request", true);
			return;
		}
		const ConfigOptionRow * selected = nullptr;
		for (const auto & option : m_Config)
			if (option.name == m_ConfigKey)
			{
				selected = &option;
				break;
			}
		if (!selected || !selected->Live ())
		{
			SetStatus ("Change failed", true);
			return;
		}
		std::string payload;
		if (!Request ("CONFIG-PREVIEW " + m_ConfigKey + " " + value, payload)) return;
		const auto fields = ParseFieldMap (payload);
		const auto action = ToLowerAscii (MapValue (fields, "config.preview.action"));
		const auto current = BoundUtf8 (MapValue (fields, "config.preview.current"), i2p::tui::MAX_CONFIG_VALUE_LENGTH);
		const auto proposed
			= BoundUtf8 (MapValue (fields, "config.preview.proposed"), i2p::tui::MAX_CONFIG_VALUE_LENGTH);
		const auto notice = ToLowerAscii (MapValue (fields, "config.preview.notice"));
		m_ConfigPreview = m_ConfigKey + "\n" + std::string (i2p::i18n::tr ("current")) + ": " + current + "\n"
			+ std::string (i2p::i18n::tr ("Value")) + ": " + proposed + "\n" + action;
		if (action == "invalid")
		{
			SetStatus (std::string (i2p::i18n::tr ("Invalid request")) + ": " + notice, true);
			return;
		}
		if (action == "restart-required")
		{
			SetStatus (std::string (i2p::i18n::tr ("Change failed")) + ": " + action, true);
			return;
		}
		if (action != "live" || MapValue (fields, "config.preview.changed") != "1")
		{
			SetStatus (action == "live" ? std::string (i2p::i18n::tr ("No changes or alternatives"))
										: std::string (i2p::i18n::tr ("Change failed")),
				action != "live");
			return;
		}
		const auto ticket = MapValue (fields, "config.preview.ticket");
		if (!i2p::tui::ConfigTicket (ticket))
		{
			SetStatus ("Change failed", true);
			return;
		}
		m_ConfigTicket = ticket;
		m_ConfigProposal = proposed;
		BeginPrompt (PromptKind::ConfirmConfig, "Confirm? [y/N] ");
		return;
	}
	if (kind == PromptKind::ConfirmConfig)
	{
		const auto ticket = std::exchange (m_ConfigTicket, std::string { });
		const auto proposal = std::exchange (m_ConfigProposal, std::string { });
		if (proposal.empty ())
		{
			m_ConfigPreview.clear ();
			SetStatus ("Invalid request", true);
			return;
		}
		if (!IsAffirmative (Trim (input)))
		{
			m_ConfigPreview.clear ();
			SetStatus ("cancelled", false);
			return;
		}
		if (!i2p::tui::ConfigTicket (ticket))
		{
			m_ConfigPreview.clear ();
			SetStatus ("Invalid request", true);
			return;
		}
		std::string payload;
		const auto command = "ADMIN CONFIG-APPLY " + ticket;
		if (!Request (command, payload, RequestMode::Write))
		{
			m_ConfigPreview.clear ();
			return;
		}
		m_ConfigPreview.clear ();
		const auto fields = ParseFieldMap (payload);
		const auto result = i2p::tui::ParseCommandDisposition (payload, { }, command);
		const auto outcome = ToLowerAscii (MapValue (fields, "outcome"));
		if (result == CommandDisposition::Unknown)
		{
			RefreshSoon ();
			SetStatus ("Outcome unknown, check before retrying", true);
			return;
		}
		if (result == CommandDisposition::Ok && outcome == "noop")
		{
			SetStatus ("No changes or alternatives", false);
			return;
		}
		if (result == CommandDisposition::Ok)
		{
			SetStatus ("Change applied", false);
			RefreshSoon ();
			return;
		}
		if (result == CommandDisposition::Accepted)
		{
			RefreshSoon ();
			SetStatus ("Request pending. Refresh before retrying.", false);
			return;
		}
		const auto message = i2p::tui::RemoteDiagnostic (MapValue (fields, "message"));
		SetStatus (message.empty () ? std::string (i2p::i18n::tr ("Change failed"))
									: std::string (i2p::i18n::tr ("Change failed")) + ": " + message,
			true);
		return;
	}

	if (kind == PromptKind::ChooseAgent || kind == PromptKind::ConfirmAgent)
	{
		auto edit = std::exchange (m_AgentApply, std::string { });
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		m_ServiceDetail.clear ();
		auto heading = std::exchange (m_ServiceHeading, std::string { });
		if (height < 14 || width < 68) return SetStatus ("Terminal too small", true);
		if (kind == PromptKind::ChooseAgent)
		{
			if (input.size () != 1 || input[0] < '1' || input[0] > '6' || !i2p::tui::TunnelTicket (edit))
				return SetStatus ("Profile unavailable or invalid", true);
			const std::array profiles { "anonymous", "browser", "omit" };
			const auto choice = static_cast<size_t> (input[0] - '1');
			const auto profile = profiles[choice % 3];
			m_AgentApply = edit + (choice < 3 ? ":i2p:" : ":exit:") + profile;
			m_ServiceHeading = std::move (heading);
			m_ServiceDetail = (choice < 3 ? std::string ("I2P") : std::string (i2p::i18n::tr ("Exit proxy"))) + " "
				+ AgentLabel (profile) + "  "
				+ std::string (i2p::i18n::tr (
					"A distinctive profile can identify you. Changes affect new connections until restart."));
			return BeginPrompt (PromptKind::ConfirmAgent, "Apply profile? [y/N] ");
		}
		if (!IsAffirmative (Trim (input)) || !i2p::tui::HTTPAgent::Parse (edit) || edit.find (':') == edit.npos) return;
		std::string payload;
		RefreshSoon ();
		if (!Request ("ADMIN HTTP-AGENT " + edit, payload, RequestMode::Write)) return;
		const auto result = ui::ServiceReply (payload, "agent.result");
		if (result == "ok")
			SetStatus ("Applied", false);
		else if (result == "accepted")
			SetStatus ("Pending", false);
		else if (result == "failed")
			SetStatus ("Failed", true);
		else
			SetStatus ("Outcome unknown", true);
		return;
	}
	if (kind == PromptKind::ConfirmHTTPGzip)
	{
		auto edit = std::exchange (m_GzipApply, std::string { });
		m_ServiceHeading.clear ();
		m_ServiceDetail.clear ();
		if (!IsAffirmative (Trim (input))) return;
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		if (height < 12 || width < 68) return SetStatus ("Terminal too small", true);
		if (!i2p::tui::HTTPCompressionOperand (edit) || edit.find (':') == edit.npos) return;
		std::string payload;
		RefreshSoon ();
		if (!Request ("ADMIN HTTP-GZIP " + edit, payload, RequestMode::Write)) return;
		const auto result = ui::ServiceReply (payload, "gzip.result");
		if (result == "ok")
			SetStatus ("Applied", false);
		else if (result == "accepted")
			SetStatus ("Pending", false);
		else if (result == "failed")
			SetStatus ("Failed", true);
		else
			SetStatus ("Outcome unknown", true);
		return;
	}
	if (kind == PromptKind::ConfirmListenerTLS)
	{
		auto ticket = std::exchange (m_TLSApply, std::string { });
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		m_ServiceHeading.clear ();
		m_ServiceDetail.clear ();
		if (!IsAffirmative (Trim (input))) return;
		if (height < 12 || width < 68) return SetStatus ("Terminal too small", true);
		if (!i2p::tui::TunnelTicket (ticket)) return;
		std::string payload;
		RefreshSoon ();
		if (!Request ("ADMIN TUNNEL-TLS-APPLY " + ticket, payload, RequestMode::Write)) return;
		const auto result = ui::ServiceReply (payload, "listener.result");
		if (result == "ok")
			SetStatus ("Applied", false);
		else if (result == "accepted")
			SetStatus ("Pending", false);
		else if (result == "failed")
			SetStatus ("Failed", true);
		else
			SetStatus ("Outcome unknown", true);
		return;
	}
	if (kind == PromptKind::PoolValues || kind == PromptKind::ConfirmPool)
	{
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		if (height < 12 || width < 68) return SetStatus ("Terminal too small", true);
		if (!m_PoolsOpen || m_PoolSelection >= m_Pools.size () || !m_Pools[m_PoolSelection].editable)
			return SetStatus ("Invalid or expired pool edit", true);
		std::string payload;
		const bool apply = kind == PromptKind::ConfirmPool;
		if (apply)
		{
			auto ticket = std::exchange (m_PoolApply, std::string { });
			m_PoolDraft.clear ();
			if (!IsAffirmative (Trim (input))) return ReadPools (m_PoolOffset);
			m_PoolsOpen = false;
			m_Pools.clear ();
			if (!i2p::tui::TunnelTicket (ticket)) return SetStatus ("Invalid or expired pool edit", true);
			RefreshSoon ();
			if (!Request ("ADMIN POOL-APPLY " + ticket, payload, RequestMode::Write)) return;
		}
		else
		{
			const auto & item = m_Pools[m_PoolSelection];
			const auto operand = item.ticket + ":" + input;
			if (item.shape == input || !i2p::tui::PoolEdit::Parse (operand))
				return SetStatus ("Invalid or expired pool edit", true);
			if (!Request ("ADMIN POOL-PREVIEW " + operand, payload)) return;
		}
		const auto result = ui::ServiceReply (payload, "pool.result");
		if (result == "accepted")
		{
			m_PoolsOpen = false;
			m_Pools.clear ();
			return SetStatus ("Pool request pending. Refresh before retrying.", false);
		}
		if (apply)
		{
			if (result == "ok") return SetStatus ("Pool changes applied", false);
			if (payload != "pool.result=\n") return SetStatus ("Outcome unknown", true);
		}
		if (apply || !i2p::tui::TunnelTicket (result)) return SetStatus ("Invalid or expired pool edit", true);
		m_PoolApply = result;
		m_PoolDraft = input;
		BeginPrompt (PromptKind::ConfirmPool, "Apply pool changes? [y/N] ");
		return;
	}
	if (kind == PromptKind::FamilyName)
	{
		if ((input != "-" && !i2p::data::IsLocalFamilyName (input)) || input == m_PreviousFamily)
		{
			SetStatus ("Invalid or unchanged family", true);
			return;
		}
		m_PendingFamily = input;
		if (m_SaveFamily)
			BeginPrompt (PromptKind::ConfirmFamily,
				i2p::i18n::tr ("Public link after restart: %s -> %s. Save? [y/N] ", m_PreviousFamily.c_str (),
					m_PendingFamily.c_str ()));
		else
			BeginPrompt (PromptKind::ConfirmFamily,
				i2p::i18n::tr ("Public link for this run: %s -> %s. Confirm? [y/N] ", m_PreviousFamily.c_str (),
					m_PendingFamily.c_str ()));
		return;
	}
	if (kind == PromptKind::ConfirmFamily)
	{
		if (IsAffirmative (ToLowerAscii (Trim (input))))
		{
			SendAdminCommand (
				(m_SaveFamily ? "ADMIN FAMILY-SAVE " : "ADMIN FAMILY-SET ") + m_PreviousFamily + " " + m_PendingFamily);
			m_Trust.clear ();
		}
		return;
	}

	if (kind == PromptKind::PlanField)
	{
		const auto i = m_PlanIndex;
		if (!i && !m_Guide && m_PreviousPlan && input == "R")
		{
			m_DraftPlan.values = m_PreviousPlan->values;
			m_PlanIndex = m_DraftPlan.values.size ();
			EditPlan ();
			return;
		}
		uint32_t value = 0;
		auto result = std::from_chars (input.data (), input.data () + input.size (), value);
		if (result.ec != std::errc { } || result.ptr != input.data () + input.size () || value < m_DraftPlan.low[i]
			|| value > m_DraftPlan.high[i] || (m_Guide && !value))
		{
			EditPlan ();
			return;
		}
		m_DraftPlan.values[i] = m_Guide ? m_DraftPlan.Recommend (value) : value;
		++m_PlanIndex;
		EditPlan ();
		return;
	}
	if (kind == PromptKind::ConfirmPlan)
	{
		if (IsAffirmative (Trim (input)))
			SendAdminCommand ("ADMIN NETWORK-POLICY " + m_DraftPlan.Encode ());
		return;
	}
	if (kind == PromptKind::RetireName || kind == PromptKind::ConfirmRetire || kind == PromptKind::ManagedName
		|| kind == PromptKind::ManagedField || kind == PromptKind::ConfirmManaged)
		return EditProfile (kind, input);
	if (kind == PromptKind::ConfirmFiles)
	{
		const auto batch = std::move (m_FileBatch);
		if (!IsAffirmative (Trim (input))) return;
		if (batch.empty () || tunnelName != m_TorrentTunnelName || m_DetailPage.revision != m_PendingFileRevision)
		{
			SetStatus ("selected torrent changed; edit cancelled", true);
			return;
		}
		SendTorrentCommand (batch);
		return;
	}
	if (kind == PromptKind::ConfirmBatch)
	{
		auto command = std::move (m_PendingBatch);
		if (!IsAffirmative (Trim (input))) return;
		if (command.empty () || tunnelName != m_TorrentTunnelName || m_Marked.empty ())
		{
			SetStatus ("selected torrent changed; edit cancelled", true);
			return;
		}
		SendTorrentCommand (command);
		return;
	}

	if (kind == PromptKind::Filter)
	{
		m_Marked.clear ();
		m_TorrentFilter = BoundUtf8 (Trim (input), 256);
		RestartTorrentList ();
		SetStatus (m_TorrentFilter.empty () ? std::string (i2p::i18n::tr ("filter cleared"))
											: std::string (i2p::i18n::tr ("filter: ")) + m_TorrentFilter,
			false);
		return;
	}

	if (kind == PromptKind::LogWindow)
	{
		const std::string command = "ADMIN LOG-WINDOW " + input;
		auto parsed = i2p::tui::ParseRequest ("I2PDTUI/1 " + command);
		if (!parsed || parsed->type != i2p::tui::RequestType::AdminLogWindow)
			SetStatus ("invalid diagnostic window", true);
		else
			SendAdminCommand (command);
		return;
	}
	if (kind == PromptKind::LogFilter)
	{
		m_LogFilter = BoundUtf8 (Trim (input), 128);
		m_Scroll = 0;
		SetStatus (m_LogFilter.empty () ? std::string (i2p::i18n::tr ("log filter cleared"))
										: std::string (i2p::i18n::tr ("log filter: ")) + m_LogFilter,
			false);
		return;
	}

	if (kind == PromptKind::ConfirmTransit)
	{
		auto answer = ToLowerAscii (Trim (input));
		if (!IsAffirmative (answer))
		{
			SetStatus ("transit change cancelled", false);
			return;
		}
		SendAdminCommand (m_PendingTransit ? "ADMIN TRANSIT ON" : "ADMIN TRANSIT OFF");
		m_PendingTransit = false;
		return;
	}

	if (kind == PromptKind::ConfirmOnline)
	{
		auto answer = ToLowerAscii (Trim (input));
		if (!IsAffirmative (answer))
		{
			SetStatus ("transport state change cancelled", false);
			m_PendingOnline = false;
			return;
		}
		SendAdminCommand (m_PendingOnline ? "ADMIN ONLINE ON" : "ADMIN ONLINE OFF");
		m_PendingOnline = false;
		return;
	}

	if (kind == PromptKind::Dashboard)
	{
		if (!m_Prefs.dashboard.Set (input))
			SetStatus ("Invalid dashboard order", true);
		else
		{
			m_Unsaved = true;
			m_Scroll = 0;
		}
		return;
	}
	if (kind == PromptKind::ConfirmAccessImport || kind == PromptKind::ConfirmAccessRevoke)
	{
		if (IsAffirmative (ToLowerAscii (Trim (input))))
		{
			if (kind == PromptKind::ConfirmAccessImport)
			{
				std::string ready;
				if (Request ("ACCESS-PREPARE", ready, RequestMode::Quiet) && ready == "ready=1\n")
					SendAdminCommand ("ADMIN ACCESS-IMPORT");
				else
					SetStatus ("Transfer failed. Check filename, permissions and size.", true);
			}
			else if (i2p::tui::TunnelTicket (m_AccessTicket))
				SendAdminCommand ("ADMIN ACCESS-REVOKE " + m_AccessTicket);
			m_Trust.clear ();
		}
		m_AccessTicket.clear ();
		return;
	}
	if (kind == PromptKind::ConfirmHttpReload)
	{
		if (IsAffirmative (ToLowerAscii (Trim (input)))) SendAdminCommand ("ADMIN HTTP-ACCOUNTS-RELOAD");
		return;
	}
	if (kind == PromptKind::ConfirmSamReload)
	{
		if (IsAffirmative (ToLowerAscii (Trim (input)))) SendAdminCommand ("ADMIN SAM-ACCOUNTS-RELOAD");
		return;
	}
	if (kind == PromptKind::ConfirmBlocklistReload)
	{
		if (IsAffirmative (ToLowerAscii (Trim (input)))) SendAdminCommand ("ADMIN BLOCKLIST-RELOAD");
		return;
	}
	if (kind == PromptKind::ConfirmSybilRun)
	{
		if (IsAffirmative (ToLowerAscii (Trim (input))))
			SendAdminCommand (m_SybilIncludeAll ? "ADMIN SYBIL-RUN ALL" : "ADMIN SYBIL-RUN");
		m_SybilIncludeAll = false;
		return;
	}
	if (kind == PromptKind::ServiceSet)
	{
		auto normalized = Trim (input);
		auto space = normalized.find (' ');
		if (space == std::string::npos)
		{
			SetStatus ("Profile unavailable or invalid", true);
			return;
		}
		std::string id = ToLowerAscii (normalized.substr (0, space));
		const std::string mode = ToLowerAscii (Trim (normalized.substr (space + 1)));
		if (!i2p::tui::ParseAdminServiceId (id) || (mode != "on" && mode != "off"))
		{
			SetStatus ("Profile unavailable or invalid", true);
			return;
		}
		SendAdminCommand ("ADMIN SERVICE-SET " + id + " " + (mode == "on" ? "ON" : "OFF"));
		return;
	}
	if (kind == PromptKind::ConfirmExportReseed)
	{
		if (!IsAffirmative (Trim (input))) return;
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		if (width < 64 || height < 12) return SetStatus ("Terminal too small", true);
		std::string archive;
		if (Request ("ADMIN RESEED-EXPORT ACK-CACHE-DISCLOSURE", archive, RequestMode::Quiet)
			&& HostsFile ("i2preseed.zip", archive, true, true))
			SetStatus ("Export saved", false);
		else
			SetStatus ("ZIP export failed. Check sample and new file.", true);
		return;
	}
	if (kind == PromptKind::ConfirmCancelReseed)
	{
		auto ticket = std::exchange (m_PendingReseed, std::string { });
		if (IsAffirmative (Trim (input)) && i2p::tui::TunnelTicket (ticket))
			SendAdminCommand ("ADMIN RESEED-CANCEL " + ticket);
		return;
	}
	if (kind == PromptKind::ConfirmReseed || kind == PromptKind::ConfirmLocalReseed)
	{
		auto answer = ToLowerAscii (Trim (input));
		if (!IsAffirmative (answer))
		{
			SetStatus (std::string (i2p::i18n::tr ("reseed cancelled")), false);
			return;
		}
		const auto result
			= SendAdminCommand (kind == PromptKind::ConfirmLocalReseed ? "ADMIN RESEED-LOCAL" : "ADMIN RESEED");
		// The daemon starts the job and returns immediately; the typed
		// outcome distinguishes a new request from an already running or
		// disabled one.
		if (result == CommandDisposition::Ok && m_LastAdminOutcome == "already-running")
			SetStatus (std::string (i2p::i18n::tr ("reseed is already running")), false);
		else if (result == CommandDisposition::Error && m_LastAdminOutcome == "disabled")
			SetStatus (std::string (i2p::i18n::tr ("reseed is disabled by configuration")), true);
		else if (result == CommandDisposition::Ok && m_LastAdminOutcome == "started")
			SetStatus (std::string (i2p::i18n::tr ("reseed started")), false);
		else if (result == CommandDisposition::Error)
			SetStatus (std::string (i2p::i18n::tr ("reseed request failed")), true);
		else if (result == CommandDisposition::Ok && !m_LastAdminOutcome.empty ())
			SetStatus ("Outcome unknown, check before retrying", true);
		return;
	}

	if (kind == PromptKind::ConfirmTunnelStart || kind == PromptKind::ConfirmTunnelStop)
	{
		auto answer = ToLowerAscii (Trim (input));
		const bool start = kind == PromptKind::ConfirmTunnelStart;
		const std::string ticket = m_PendingServiceTicket;
		m_PendingServiceTicket.clear ();
		if (!IsAffirmative (answer))
		{
			SetStatus (std::string (i2p::i18n::tr ("tunnel action cancelled")), false);
			return;
		}
		if (!i2p::tui::TunnelTicket (ticket)) return;
		const std::string command = (start ? "ADMIN TUNNEL-SET start " : "ADMIN TUNNEL-SET stop ") + ticket;
		const auto result = SendAdminCommand (command);
		if (result == CommandDisposition::Error && m_LastAdminOutcome == "unknown")
			return SetStatus (AdminOutcomeText (m_LastAdminOutcome), true);
		if (result != CommandDisposition::Ok || m_LastAdminOutcome.empty ()) return;
		if (m_LastAdminOutcome != (start ? "started" : "stopped")
			&& m_LastAdminOutcome != (start ? "already-running" : "already-stopped"))
		{
			SetStatus ("Outcome unknown, check before retrying", true);
			return;
		}
		SetStatus (AdminOutcomeText (m_LastAdminOutcome), false);
		return;
	}

	if (kind == PromptKind::ConfirmReloadTunnels)
	{
		auto answer = ToLowerAscii (Trim (input));
		if (!IsAffirmative (answer))
		{
			SetStatus ("tunnel reload cancelled", false);
			return;
		}
		if (m_TunnelReport.Complete () && m_TunnelReport.Preview ())
		{
			// A refused reload can have a partial result. Pending
			// and ambiguous responses cannot describe one yet.
			const auto ticket = m_TunnelReport.Ticket ();
			m_TunnelReport = { };
			m_TunnelPosition = 0;
			const auto result = SendAdminCommand ("ADMIN TUNNEL-APPLY " + std::to_string (ticket));
			if (m_Connected && (result == CommandDisposition::Ok || result == CommandDisposition::Error))
				m_TunnelReport = { ticket, false };
		}
		return;
	}

	if (kind == PromptKind::ConfirmRestart || kind == PromptKind::ConfirmRestartNow)
	{
		const bool immediate = kind == PromptKind::ConfirmRestartNow;
		if (immediate ? Trim (input) != "RESTART" : !IsAffirmative (ToLowerAscii (Trim (input)))) return;
		const auto mode = immediate ? "ADMIN RESTART IMMEDIATE " : "ADMIN RESTART GRACEFUL ";
		const auto result = SendAdminCommand (mode + m_RestartPrompt);
		if (result == CommandDisposition::Ok || result == CommandDisposition::Accepted)
		{
			m_AwaitingRestart = m_RestartPrompt;
			m_RestartDeadline = std::chrono::steady_clock::now () + 720s;
			SetStatus ("Waiting for a new router generation", false);
		}
		return;
	}

	if (kind == PromptKind::ConfirmShutdownGraceful)
	{
		auto answer = ToLowerAscii (Trim (input));
		if (!IsAffirmative (answer))
		{
			SetStatus ("shutdown cancelled", false);
			return;
		}
		SendAdminCommand ("ADMIN SHUTDOWN GRACEFUL");
		return;
	}

	if (kind == PromptKind::ConfirmShutdownImmediate)
	{
		// Immediate shutdown is destructive to all active sessions, so the
		// confirmation is typed rather than a single key.
		if (Trim (input) != "SHUTDOWN")
		{
			SetStatus ("immediate shutdown cancelled", false);
			return;
		}
		SendAdminCommand ("ADMIN SHUTDOWN IMMEDIATE");
		return;
	}

	if (kind == PromptKind::Bandwidth)
	{
		auto value = Trim (input);
		bool valid = value.size () == 1
			&& (value[0] == 'K' || value[0] == 'L' || value[0] == 'M' || value[0] == 'N' || value[0] == 'O'
				|| value[0] == 'P' || value[0] == 'X');
		if (!valid)
		{
			SetStatus ("bandwidth class must be one of K/L/M/N/O/P/X", true);
			return;
		}
		SendAdminCommand ("ADMIN BANDWIDTH " + value);
		return;
	}

	if (kind == PromptKind::Share)
	{
		auto value = Trim (input);
		int percent = -1;
		auto parsed = std::from_chars (value.data (), value.data () + value.size (), percent);
		if (value.empty () || parsed.ec != std::errc () || parsed.ptr != value.data () + value.size () || percent < 0
			|| percent > 100)
		{
			SetStatus ("share ratio must be an integer from 0 to 100", true);
			return;
		}
		SendAdminCommand ("ADMIN SHARE " + std::to_string (percent));
		return;
	}

	if (kind == PromptKind::AddressChoices)
	{
		const auto name = Trim (input);
		if (name.empty () || name.size () > 255 || name.find_first_of (" \r\n\t") != name.npos)
			SetStatus ("address name must not be empty or contain spaces", true);
		else
			ReviewAddresses (name);
		return;
	}
	if (kind == PromptKind::AddressNote)
	{
		const auto token = i2p::tui::EncodeAddressNote (input);
		auto command = std::exchange (m_NoteCommand, std::string { });
		m_ReviewPreview.clear ();
		if (token.empty () || command.empty ())
			SetStatus ("Invalid note (maximum 255 UTF-8 bytes)", true);
		else
			SendAdminCommand (command + token);
		return;
	}
	if (kind == PromptKind::HostsFilter)
	{
		if (input.size () < 3 || input[1] != ' ' || input.find (' ', 2) != input.npos
			|| !i2p::tui::ParseRequest (
				"I2PDTUI/1 HOSTS-EXPORT " + input.substr (0, 1) + " primary " + input.substr (2)))
		{
			SetStatus ("Invalid export filter", true);
			return;
		}
		m_HostsFilter = input;
		BeginPrompt (PromptKind::HostsAlternatives, "Include alternative destinations? [y/N] ");
		return;
	}
	if (kind == PromptKind::HostsInput || kind == PromptKind::HostsAlternatives || kind == PromptKind::HostsOutput)
	{
		bool ok = false;
		if (kind == PromptKind::HostsInput)
			ok = PreviewHosts (input, false);
		else if (kind == PromptKind::HostsOutput)
		{
			ok = SaveHosts (input);
			if (ok) SetStatus ("Export saved", false);
		}
		else if (m_HostsFilter.size () >= 3)
		{
			const auto filter = std::exchange (m_HostsFilter, std::string { });
			ok = PreviewHosts ("HOSTS-EXPORT " + filter.substr (0, 1) + (IsAffirmative (input) ? " all " : " primary ")
					+ filter.substr (2),
				true);
		}
		if (!ok)
		{
			DropHosts ();
			SetStatus ("Transfer failed. Check filename, permissions and size.", true);
		}
		return;
	}
	if (kind == PromptKind::ConfirmConflict)
	{
		const bool adopt = m_ConflictPendingAdopt;
		const auto revision = m_ConflictPendingRevision;
		const auto name = std::move (m_ConflictPendingName);
		const auto offered = std::move (m_ConflictPendingOffered);
		const auto preview = m_ReviewPreview;
		ClearConflictState ();
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		if (width < 40 || height < 6 || static_cast<int> (WrapUtf8 (preview, width).size ()) > height - 4)
		{
			m_ReviewPreview.clear ();
			SetStatus ("Terminal too small", true);
			return;
		}
		m_ReviewPreview.clear ();
		if (!IsAffirmative (input))
		{
			SetStatus ("cancelled", false);
			return;
		}
		if (!revision || !i2p::tui::AddressHostName (name) || !i2p::tui::AddressLabel (offered))
		{
			SetStatus ("Invalid address conflict list", true);
			return;
		}
		const std::string command = std::string ("ADMIN ADDRESS-CONFLICT-") + (adopt ? "ADOPT " : "KEEP ")
			+ std::to_string (revision) + " " + name + " " + offered;
		if (SendAdminCommand (command) == CommandDisposition::Ok)
		{
			std::string message;
			if (adopt)
				message = std::string (i2p::i18n::tr ("address conflict adopted"));
			else
				message = std::string (i2p::i18n::tr ("address conflict kept"));
			RefreshSoon ();
			m_NextDestinationsAux = std::chrono::steady_clock::now ();
			if (LoadConflicts ())
			{
				SetStatus (message, false);
				if (!m_Conflicts.empty ())
				{
					m_ConflictIndex = 0;
					PromptConflictReview ();
				}
			}
		}
		else
		{
			// Stale revision or another refusal: reload the exact daemon
			// list but keep the failure visible in the status line.
			const auto message = m_StatusMessage;
			const bool error = m_StatusError;
			const auto expiry = m_StatusExpiry;
			LoadConflicts ();
			m_StatusMessage = message;
			m_StatusError = error;
			m_StatusExpiry = expiry;
			m_Dirty = true;
		}
		return;
	}
	if (kind == PromptKind::HostsConfirm)
	{
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		if (!IsAffirmative (input) || m_HostsTicket.empty ())
			CancelPrompt ();
		else if (width < 40 || height < 6 || static_cast<int> (WrapUtf8 (m_ReviewPreview, width).size ()) > height - 4)
		{
			DropHosts ();
			SetStatus ("Terminal too small", true);
		}
		else if (m_HostsExport)
			BeginPrompt (PromptKind::HostsOutput, "New .txt file here: ", "hosts-export.txt");
		else
			SendAdminCommand ("ADMIN HOSTS-APPLY " + std::exchange (m_HostsTicket, std::string { }));
		m_ReviewPreview.clear ();
		return;
	}
	if (kind == PromptKind::ConflictReview)
	{
		if (m_Conflicts.empty () || m_ConflictIndex >= m_Conflicts.size () || !m_ConflictRevision)
		{
			ClearConflictState ();
			SetStatus ("Invalid address conflict list", true);
			return;
		}
		if (input.empty ())
		{
			m_ConflictIndex = (m_ConflictIndex + 1) % m_Conflicts.size ();
			PromptConflictReview ();
			return;
		}
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		if (width < 40 || height < 6 || static_cast<int> (WrapUtf8 (m_ReviewPreview, width).size ()) > height - 4)
		{
			ClearConflictState ();
			m_ReviewPreview.clear ();
			SetStatus ("Terminal too small", true);
			return;
		}
		if (input == "a" || input == "A")
		{
			PrepareConflictResolution (true);
			return;
		}
		if (input == "k" || input == "K")
		{
			PrepareConflictResolution (false);
			return;
		}
		ClearConflictState ();
		m_ReviewPreview.clear ();
		SetStatus ("cancelled", false);
		return;
	}
	if (kind == PromptKind::AddressReview && m_ReviewIndex < m_Reviews.size ())
	{
		if (input.empty ())
		{
			m_ReviewIndex = (m_ReviewIndex + 1) % m_Reviews.size ();
			PromptReview ();
			return;
		}
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		if (width < 40 || height < 6 || static_cast<int> (WrapUtf8 (m_ReviewPreview, width).size ()) > height - 4)
			SetStatus ("Terminal too small", true);
		else if (!m_Reviews[m_ReviewIndex].label.empty ()
			&& (input == "a" || input == "f" || input == "u" || input == "n"))
		{
			const auto item = m_Reviews[m_ReviewIndex];
			m_Reviews.clear ();
			m_ReviewPreview.clear ();
			if (input == "n")
			{
				const auto binding = item.name + " " + item.label;
				std::string raw;
				if (!Request ("ADDRESS-NOTE " + binding, raw)) return;
				const auto fields = ParseFieldMap (raw);
				const auto revision = ToU64 (MapValue (fields, "revision"));
				auto note = i2p::tui::DecodeAddressNote (MapValue (fields, "note"));
				if (!revision || !note || !terminal::text::IsValidUtf8 (*note))
				{
					SetStatus ("Search expired", true);
					return;
				}
				m_NoteCommand = "ADMIN ADDRESS-NOTE " + std::to_string (revision) + " " + binding + " ";
				m_ReviewPreview = binding;
				BeginPrompt (PromptKind::AddressNote, i2p::i18n::tr ("Note (empty deletes): "), *note);
				return;
			}
			m_BookSearch = "ADDRESS-ALIASES " + input + " " + item.label + " ";
			m_BookNext = "0 *";
			kind = PromptKind::BookNext;
			input.clear ();
		}
		else if ((input == "+" || input == "-") && !m_Reviews[m_ReviewIndex].accept.empty ())
		{
			const auto item = m_Reviews[m_ReviewIndex];
			SendAdminCommand (input == "+" ? item.accept : item.decline);
		}
		else
			SetStatus ("cancelled", false);
		m_Reviews.clear ();
		m_ReviewPreview.clear ();
		if (kind != PromptKind::BookNext) return;
	}
	if (kind == PromptKind::PrivateConfirm)
	{
		auto change = std::exchange (m_PrivateChange, std::string { });
		m_ReviewPreview.clear ();
		if (change.empty () || (input != "!" && !IsAffirmative (Trim (input)))) return;
		const bool add = change.front () == '+';
		SendAdminCommand (std::string (add ? "ADMIN PRIVATE-BIND " : "ADMIN PRIVATE-REMOVE ") + m_PrivateRevision
			+ (input == "!" ? " shadow " : " strict ") + change.substr (2));
		return;
	}
	if (kind == PromptKind::BookPrefix || kind == PromptKind::BookNext)
	{
		if (kind == PromptKind::BookPrefix)
		{
			// Keep the original pasted "source prefix" form.
			if (input.find (' ') == input.npos)
				input = std::string (1, m_BookOrigin) + " " + (input.empty () ? "*" : input);
			if (input.find_first_of ("\r\n\t") != input.npos || std::count (input.begin (), input.end (), ' ') != 1)
			{
				SetStatus ("Search expired", true);
				return;
			}
			m_BookSearch = "ADDRESS-FIND " + input + " ";
			m_BookNext = "0 *";
		}
		else if (m_BookSearch.starts_with ("ADDRESS-FIND p ") && !m_PrivateRevision.empty ()
			&& (input.starts_with ("+ ") || input.starts_with ("- ")))
		{
			if (input.find_first_of ("\r\n\t") != input.npos || input.size () < 3) return;
			m_PrivateChange = input;
			m_ReviewPreview = input.substr (0, input.find (' ', 2)) + " · ! "
				+ std::string (i2p::i18n::tr ("Allow hiding or revealing a public binding?"));
			BeginPrompt (PromptKind::PrivateConfirm, "[y/N] ");
			return;
		}
		else if (!input.empty () || m_BookNext.empty ())
		{
			m_ReviewPreview.clear ();
			m_BookSearch.clear ();
			m_BookNext.clear ();
			m_PrivateRevision.clear ();
			return;
		}
		m_ReviewPreview.clear ();
		m_PrivateRevision.clear ();
		std::string page;
		if (!Request (m_BookSearch + m_BookNext, page)) return;
		if (m_BookNext != "0 *" && page == "revision=0\nnext=\nstale=1\n")
		{
			m_BookNext = "0 *";
			if (!Request (m_BookSearch + m_BookNext, page)) return;
			m_ReviewPreview = i2p::i18n::tr ("Book changed. Showing first page.");
			m_ReviewPreview += "  ";
		}
		const auto fields = ParseFieldMap (page);
		const auto revision = MapValue (fields, "revision");
		const auto after = MapValue (fields, "next");
		if (!ToU64 (revision) || (m_BookNext != "0 *" && !m_BookNext.starts_with (revision + " ")))
		{
			SetStatus ("Search expired", true);
			return;
		}
		m_BookNext = after.empty () ? "" : revision + " " + after;
		const bool aliases = m_BookSearch.starts_with ("ADDRESS-ALIASES ");
		int screenHeight = 0, screenWidth = 0;
		terminal::Dimensions (screenHeight, screenWidth);
		std::string lastName;
		for (auto line : Split (page, '\n'))
			if (line.starts_with ("entry="))
			{
				auto row = SanitizeText (i2p::tui::UnescapeValue (line.substr (6)));
				const auto split = row.find ('|');
				if (!split || split == row.npos) continue;
				const auto end = row.rfind ('|');
				if (end == split) continue;
				const auto origin = row.substr (end + 1);
				row.resize (aliases ? split : end);
				row += " · ";
				if (origin == "f")
					row += i2p::i18n::tr ("From subscription");
				else if (origin == "u")
					row += i2p::i18n::tr ("Unattributed");
				else if (origin == "p")
					row += i2p::i18n::tr ("Private entry");
				else if (origin == "shadow")
					row += i2p::i18n::tr ("Hides a public entry");
				else
					continue;
				// Resume at the last displayed name, even if a
				// small terminal fits fewer than ten matches.
				if (!lastName.empty ()
					&& static_cast<int> (WrapUtf8 (m_ReviewPreview + row + "  ", screenWidth).size ())
						> screenHeight - 5)
				{
					m_BookNext = revision + " " + lastName;
					break;
				}
				lastName = row.substr (0, split);
				m_ReviewPreview += row + "  ";
			}
		if (lastName.empty ()) m_ReviewPreview += i2p::i18n::tr ("No matches on this page");
		m_PrivateRevision = m_BookSearch.starts_with ("ADDRESS-FIND p ") ? revision : "";
		BeginPrompt (PromptKind::BookNext,
			!m_PrivateRevision.empty () ? i2p::i18n::tr ("Private · + name destination or - name")
				: m_BookNext.empty ()	? i2p::i18n::tr ("Enter to close")
										: i2p::i18n::tr ("Enter for next page"));
		return;
	}
	if (kind == PromptKind::AddressAdd)
	{
		auto value = Trim (input);
		auto separator = value.find (' ');
		if (separator == std::string::npos)
		{
			SetStatus (std::string (i2p::i18n::tr ("address input must be: name.i2p base64-destination")), true);
			return;
		}
		auto name = Trim (value.substr (0, separator));
		auto destination = Trim (value.substr (separator + 1));
		if (name.empty () || destination.empty () || destination.find (' ') != std::string::npos || name.size () > 255
			|| destination.size () > 1024)
		{
			SetStatus (std::string (i2p::i18n::tr ("address input must be: name.i2p base64-destination")), true);
			return;
		}
		// The daemon never re-points an existing name for ADDRESS-ADD. Ask
		// first when the bounded address-book snapshot already knows the
		// name, so the operator chooses the overwrite instead of discovering
		// it afterwards.
		if (m_AddressBookNames.contains (std::string (name)))
		{
			AskAddressReplace (std::string (name), std::string (destination));
			return;
		}
		if (SendAdminCommand ("ADMIN ADDRESS-ADD " + std::string (name) + " " + std::string (destination))
			!= CommandDisposition::Ok)
		{
			if (m_LastAdminOutcome == "exists")
			{
				// The snapshot was stale: the daemon knows the name. Offer the
				// explicit replacement instead of retrying the add.
				AskAddressReplace (std::string (name), std::string (destination));
				return;
			}
			return;
		}
		SetStatus (std::string (i2p::i18n::tr ("address added")), false);
		RefreshSoon ();
		return;
	}

	if (kind == PromptKind::AddressReplace)
	{
		auto answer = ToLowerAscii (Trim (input));
		if (!IsAffirmative (answer))
		{
			SetStatus (std::string (i2p::i18n::tr ("address replace cancelled")), false);
			return;
		}
		// The pending pair was bounded and validated by the add prompt.
		if (m_PendingAddressName.empty () || m_PendingAddressDestination.empty ())
		{
			SetStatus (std::string (i2p::i18n::tr ("no address replacement pending")), true);
			return;
		}
		const std::string command = "ADMIN ADDRESS-CAS " + std::to_string (m_ReplaceRevision) + " "
			+ m_PendingAddressName + " " + m_PendingAddressDestination;
		if (SendAdminCommand (command) == CommandDisposition::Ok)
			SetStatus (std::string (i2p::i18n::tr ("address replaced")), false);
		return;
	}

	if (kind == PromptKind::AddressRemove)
	{
		auto name = Trim (input);
		if (name.empty () || name.find (' ') != std::string::npos)
		{
			SetStatus (std::string (i2p::i18n::tr ("address name must not be empty or contain spaces")), true);
			return;
		}
		m_ReviewedValue = name;
		BeginPrompt (PromptKind::ConfirmAddressRemove, i2p::i18n::tr ("Remove address book entry %s? [y/N] ", name.c_str ()));
		return;
	}
	if (kind == PromptKind::ConfirmAddressRemove || kind == PromptKind::ConfirmUnsubscribe)
	{
		auto target = std::exchange (m_ReviewedValue, std::string { });
		if (IsAffirmative (Trim (input)) && !target.empty ())
			SendAdminCommand ((kind == PromptKind::ConfirmAddressRemove ? "ADMIN ADDRESS-REMOVE "
																	   : "ADMIN ADDRESS-SUB-REMOVE ") + target);
		return;
	}

	if (kind == PromptKind::AddressBlock || kind == PromptKind::AddressUnblock)
	{
		auto name = Trim (input);
		if (name.empty () || name.find (' ') != std::string::npos)
		{
			SetStatus ("address pattern must not be empty or contain spaces", true);
			return;
		}
		SendAdminCommand (
			(kind == PromptKind::AddressBlock ? "ADMIN ADDRESS-BLOCK " : "ADMIN ADDRESS-UNBLOCK ") + name);
		return;
	}

	if (kind == PromptKind::AddressSubAdd || kind == PromptKind::AddressSubRemove)
	{
		auto url = Trim (input);
		// The address book lowercases the scheme; accept the same spellings
		// here instead of requiring one exact case at the prompt.
		auto hasScheme = [] (std::string_view value, std::string_view prefix)
		{
			if (value.size () < prefix.size ()) return false;
			for (size_t i = 0; i < prefix.size (); ++i)
				if (std::tolower (static_cast<unsigned char> (value[i])) != prefix[i]) return false;
			return true;
		};
		if (url.empty () || url.size () > i2p::tui::MAX_SUBSCRIPTION_URL_LENGTH || url.find (' ') != std::string::npos
			|| url.find ('#') != std::string::npos || (!hasScheme (url, "http://") && !hasScheme (url, "https://")))
		{
			SetStatus ("subscription URL must be http(s)://host/path with no spaces or fragment", true);
			return;
		}
		if (kind == PromptKind::AddressSubAdd) SendAdminCommand ("ADMIN ADDRESS-SUB-ADD " + url);
		else
		{
			m_ReviewedValue = url;
			BeginPrompt (PromptKind::ConfirmUnsubscribe, "Unsubscribe from the entered address? [y/N] ");
		}
		return;
	}

	if (kind == PromptKind::NetDbBan || kind == PromptKind::NetDbUnban)
	{
		auto hash = Trim (input);
		const bool valid = !hash.empty () && hash.size () <= i2p::tui::MAX_ROUTER_HASH_TEXT_LENGTH
			&& std::all_of (hash.begin (), hash.end (),
				[] (unsigned char ch)
				{
					return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '+'
						|| ch == '/' || ch == '=' || ch == '~' || ch == '-';
				});
		if (!valid)
		{
			SetStatus ("router hash must be the base64 identity hash", true);
			return;
		}
		if (SendAdminCommand ((kind == PromptKind::NetDbBan ? "ADMIN NETDB-BAN " : "ADMIN NETDB-UNBAN ") + hash)
			== CommandDisposition::Ok)
		{
			m_WatchedBan = kind == PromptKind::NetDbBan ? hash : "";
			m_BanProgress.clear ();
			m_NextBanStatus = std::chrono::steady_clock::now ();
		}
		return;
	}

	if (kind == PromptKind::AddMagnet || kind == PromptKind::ConfirmMagnet)
	{
		const auto tunnel = std::exchange (m_PendingTorrentTunnel, -1);
		auto hash = std::exchange (m_PendingInfoHash, std::string { });
		if (!RequireTorrentTunnel () || tunnel != m_TorrentTunnel || tunnelName != m_TorrentTunnelName)
		{
			SetStatus ("selected torrent changed; edit cancelled", true);
			return;
		}
		if (kind == PromptKind::ConfirmMagnet)
		{
			int height = 0, width = 0;
			terminal::Dimensions (height, width);
			const auto lines = WrapUtf8 (std::exchange (m_FetchPreview, std::string { }), width);
			if (height < 6 || width < 40 || static_cast<int> (lines.size ()) > height - 4)
				SetStatus ("Terminal too small", true);
			else if (i2p::tui::IsBareInfoHash (hash) && IsAffirmative (Trim (input)))
				SendTorrentCommand ("TORRENT-ADD-MAGNET " + std::to_string (tunnel) + " magnet:?xt=urn:btih:" + hash);
			return;
		}
		const auto topic = input.starts_with ("maggot://") ? i2p::torrents::MaggotTopic (input)
														 : std::string_view (input);
		if (i2p::tui::IsBareInfoHash (topic))
		{
			hash = topic;
			BeginPrompt (PromptKind::ConfirmMagnet, "Import? [y/N] ");
			if (m_Prompt == PromptKind::ConfirmMagnet)
			{
				m_PendingTorrentTunnel = tunnel;
				m_PendingInfoHash = hash;
				m_FetchPreview = hash + " | "
					+ std::string (i2p::i18n::tr (
						"Discovery may share this hash with I2P trackers and DHT peers before privacy is known."));
			}
			return;
		}
		const auto & magnet = input;
		if (magnet.empty ())
		{
			SetStatus ("no magnet supplied", true);
			return;
		}
		if (magnet.size () > 2048)
		{
			SetStatus ("magnet is too long", true);
			return;
		}
		if (magnet.find ('\n') != std::string::npos || magnet.find ('\r') != std::string::npos)
		{
			SetStatus ("magnet contains a line break", true);
			return;
		}
		if (!magnet.starts_with ("magnet:?"))
		{
			SetStatus ("Invalid magnet or v1 infohash", true);
			return;
		}
		SendTorrentCommand ("TORRENT-ADD-MAGNET " + std::to_string (tunnel) + " " + magnet);
		return;
	}

	if (kind == PromptKind::TorrentFetch || kind == PromptKind::TorrentFetchConfirm)
	{
		const auto tunnel = m_PendingTorrentTunnel;
		m_PendingTorrentTunnel = -1;
		if (!RequireTorrentTunnel () || tunnel != m_TorrentTunnel || tunnelName != m_TorrentTunnelName)
		{
			SetStatus ("selected torrent changed; edit cancelled", true);
			return;
		}
		const auto target = std::to_string (tunnel) + " " + m_PendingPolicy;
		if (kind == PromptKind::TorrentFetchConfirm)
		{
			int height = 0, width = 0;
			terminal::Dimensions (height, width);
			if (height < 6 || width < 40 || static_cast<int> (WrapUtf8 (m_FetchPreview, width).size ()) > height - 4)
				SetStatus ("Terminal too small", true);
			else if (IsAffirmative (Trim (input)))
				SendTorrentCommand ("TORRENT-FETCH-CONFIRM " + target);
		}
		else if (input.starts_with ("http://") && input.find_first_of (" \r\n\t") == std::string::npos)
			SendTorrentCommand ("TORRENT-FETCH " + target + " " + input);
		else
			SetStatus ("Invalid I2P resource", true);
		return;
	}
	if (kind == PromptKind::TorrentInbox || kind == PromptKind::ConfirmInbox)
	{
		if (!RequireTorrentTunnel () || m_PendingTorrentTunnel != m_TorrentTunnel || tunnelName != m_TorrentTunnelName)
			return;
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		if (static_cast<int> (WrapUtf8 (m_FetchPreview, width).size ()) > height - 4)
		{
			SetStatus ("Terminal too small", true);
			return;
		}
		if (kind == PromptKind::ConfirmInbox)
		{
			if (IsAffirmative (Trim (input)))
				SendTorrentCommand ("TORRENT-INBOX " + std::to_string (m_TorrentTunnel) + " " + m_PendingPolicy);
			return;
		}
		if (std::to_string (m_TorrentSession.inboxRevision) != m_PendingPolicy)
		{
			SetStatus ("selected torrent changed; edit cancelled", true);
			return;
		}
		if (input == "*")
		{
			m_PendingPolicy += m_TorrentSession.inboxEnabled ? " off" : " on";
			m_FetchPreview = m_TorrentSession.inboxEnabled ? i2p::i18n::tr ("Stop scanning the inbox?")
														   : i2p::i18n::tr ("Scan .openi2pd-state/inbox?");
		}
		else if (m_InboxIndex < m_TorrentSession.inbox.size () && (input == "+" || input == "-"))
		{
			m_PendingPolicy += (input == "+" ? " approve " : " drop ") + std::to_string (m_InboxIndex);
			m_FetchPreview += " | ";
			m_FetchPreview += input == "+" ? i2p::i18n::tr ("Import and allow network activity?")
										   : i2p::i18n::tr ("Discard this preview?");
		}
		else
			return;
		BeginPrompt (PromptKind::ConfirmInbox, "Confirm? [y/N] ");
		return;
	}
	if (kind == PromptKind::TorrentCatalog || kind == PromptKind::ConfirmCatalog)
	{
		if (!RequireTorrentTunnel () || m_PendingTorrentTunnel != m_TorrentTunnel || tunnelName != m_TorrentTunnelName)
			return;
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		if (static_cast<int> (WrapUtf8 (m_FetchPreview, width).size ()) > height - 4)
		{
			SetStatus ("Terminal too small", true);
			return;
		}
		if (kind == PromptKind::ConfirmCatalog)
		{
			if (IsAffirmative (Trim (input)))
				SendTorrentCommand ("TORRENT-CATALOG " + std::to_string (m_TorrentTunnel) + " " + m_PendingPolicy);
			return;
		}
		if (std::to_string (m_TorrentSession.catalogRevision) != m_PendingPolicy) return;
		if (input == "-" && m_CatalogIndex < m_TorrentSession.catalog.size ())
			m_PendingPolicy += " remove " + std::to_string (m_CatalogIndex);
		else if (input == "*")
		{
			m_PendingPolicy += " reset";
			m_FetchPreview = i2p::i18n::tr ("Reset supplemental catalog for future transfers?");
		}
		else if ((input.starts_with ("http://") || input.starts_with ("udp://")) && input.size () <= 384
			&& input.find_first_of ("@?# \r\n\t") == std::string::npos)
		{
			m_PendingPolicy += " add " + input;
			m_FetchPreview = std::string (i2p::i18n::tr ("New public transfers without trackers only")) + " "
				+ SanitizeText (input);
		}
		else
		{
			const auto edit = m_PendingPolicy + " put " + input;
			if (!i2p::tui::ParseRequest ("I2PDTUI/1 TORRENT-CATALOG " + std::to_string (m_TorrentTunnel) + " " + edit))
			{
				SetStatus ("Catalog error", true);
				return;
			}
			m_PendingPolicy = edit;
			m_FetchPreview
				= std::string (i2p::i18n::tr ("Use 0 for new, ID to edit. Scopes: manual, common (public), private."))
				+ " " + SanitizeText (input);
		}
		BeginPrompt (PromptKind::ConfirmCatalog, "Confirm? [y/N] ");
		return;
	}
	if (kind == PromptKind::TorrentIdle)
	{
		const auto tunnel = m_PendingTorrentTunnel;
		m_PendingTorrentTunnel = -1;
		if (!IsAffirmative (Trim (input))) return;
		if (!RequireTorrentTunnel () || tunnel != m_TorrentTunnel || tunnelName != m_TorrentTunnelName)
		{
			SetStatus ("selected torrent changed; edit cancelled", true);
			return;
		}
		SendTorrentCommand ("TORRENT-IDLE " + std::to_string (tunnel) + " " + m_PendingPolicy);
		return;
	}
	if (kind == PromptKind::TorrentLimits)
	{
		const int tunnel = m_PendingTorrentTunnel;
		m_PendingTorrentTunnel = -1;
		if (!RequireTorrentTunnel () || tunnel != m_TorrentTunnel || tunnelName != m_TorrentTunnelName)
		{
			SetStatus ("Session changed, limits unchanged", true);
			return;
		}
		const auto value = Trim (input);
		const auto id = std::to_string (tunnel) + " ";
		const auto command = value.starts_with ("start ")
			? "TORRENT-STARTUP " + id + std::to_string (m_PromptStartup) + " " + value.substr (6)
			: value.starts_with ("save ")
			? "TORRENT-LIMITS-SAVE " + id + std::to_string (m_PromptLimits) + " " + value.substr (5)
			: m_TorrentSession.peerCeiling ? "TORRENT-LIMITS-SET " + id + std::to_string (m_PromptLimits) + " " + value
										   : "TORRENT-LIMITS " + id + value;
		if (!i2p::tui::ParseRequest ("I2PDTUI/1 " + command))
		{
			SetStatus ("Enter two rates (0-1048576 KiB/s), slots (1-200) and optional peer ceiling (1-40)", true);
			return;
		}
		SendTorrentCommand (command);
		return;
	}

	if (kind == PromptKind::CreateTorrent || kind == PromptKind::CreateTorrentAdvanced)
	{
		const int tunnel = m_PendingTorrentTunnel;
		m_PendingTorrentTunnel = -1;
		auto source = Trim (input);
		// Quick creation names stay within 2048 bytes; advanced V3 options
		// may use the full 4096-byte request-line budget.
		const size_t limit = kind == PromptKind::CreateTorrentAdvanced ? i2p::tui::MAX_REQUEST_LINE : 2048;
		if (source.empty () || source.size () > limit
			|| std::any_of (source.begin (), source.end (), [] (unsigned char c) { return c < 32 || c == 127; }))
		{
			SetStatus ("invalid source name", true);
			return;
		}
		if (!RequireTorrentTunnel () || tunnel != m_TorrentTunnel || tunnelName != m_TorrentTunnelName)
		{
			SetStatus ("torrent session changed; creation cancelled", true);
			return;
		}
		// The daemon validates sizes, tracker tiers, hex metadata, web seeds
		// and paths. The terminal never opens the source.
		SendTorrentCommand (std::string (kind == PromptKind::CreateTorrent ? "TORRENT-CREATE " : "TORRENT-CREATE-V3 ")
			+ std::to_string (tunnel) + " " + source);
		return;
	}

	if (kind == PromptKind::AddFile)
	{
		if (input.empty () || Trim (input).empty ())
		{
			SetStatus ("no .torrent path supplied", true);
			return;
		}
		if (input.size () > 2048)
		{
			SetStatus ("path is too long", true);
			return;
		}
		if (input.find ('\n') != std::string::npos || input.find ('\r') != std::string::npos)
		{
			SetStatus ("path contains a line break", true);
			return;
		}
		if (!RequireTorrentTunnel ()) return;
		// The daemon validates and reads the file; the TUI never opens it.
		SendTorrentCommand ("TORRENT-ADD-FILE " + std::to_string (m_TorrentTunnel) + " " + input);
		return;
	}

	if (kind == PromptKind::WebPage)
	{
		const auto & info = m_TorrentDetail.info;
		auto value = Trim (input);
		if (tunnelName != m_TorrentTunnelName || m_PendingTorrentTunnel != m_TorrentTunnel
			|| m_PendingTorrentId != info.id || m_PendingTrackerHash != info.hash
			|| m_PendingPolicy != std::to_string (info.policyRevision))
		{
			SetStatus ("selected torrent changed; edit cancelled", true);
			return;
		}
		if (value == "+" || value == "-")
		{
			const int target = m_WebOffset + (value == "+" ? 3 : -3);
			ShowWebPage (target >= 0 && target < m_WebTotal ? target : m_WebOffset);
			return;
		}
		const int slot = ToInt (value);
		if (value != std::to_string (slot) || (slot ? !m_WebChoices.contains (slot) : !info.webEnabled))
		{
			SetStatus ("No I2P web seed available", true);
			return;
		}
		m_PendingPolicy += slot ? " web-select " + std::to_string (slot) : " web-off";
		m_FetchPreview = slot
			? i2p::i18n::tr ("Allow %s to observe requests for torrent files?", m_WebChoices.at (slot).c_str ())
			: i2p::i18n::tr ("Disable source %s?", info.webHost.c_str ());
		BeginPrompt (PromptKind::TorrentPolicy, "Confirm? [y/N] ");
		return;
	}

	if (kind == PromptKind::TorrentPolicy || kind == PromptKind::FilePriority || kind == PromptKind::CommentsToggle
		|| kind == PromptKind::CommentAdd || kind == PromptKind::CommentRating || kind == PromptKind::CommentHide
		|| kind == PromptKind::CommentUnhide || kind == PromptKind::TorrentMetaComment
		|| kind == PromptKind::TorrentMetaCreatedBy)
	{
		const auto id = m_PendingTorrentId;
		const auto tunnel = m_PendingTorrentTunnel;
		auto hash = std::move (m_PendingTrackerHash);
		m_PendingTorrentId = m_PendingTorrentTunnel = -1;
		m_PendingTorrentName.clear ();
		bool present = false;
		if (tunnel == m_TorrentTunnel && tunnelName == m_TorrentTunnelName && !hash.empty ())
			for (const auto & torrent : m_Torrents)
				if (torrent.id == id && torrent.hash == hash) present = true;
		if (!present)
		{
			SetStatus ("selected torrent changed; edit cancelled", true);
			return;
		}
		auto value = Trim (input);
		bool valid = !value.empty () && value.size () <= 2048;
		for (unsigned char ch : value)
			if (ch < 32 || ch == 127) valid = false;
		auto digits = [] (std::string_view text)
		{
			return !text.empty () && text.size () <= 20
				&& std::all_of (text.begin (), text.end (), [] (char c) { return c >= '0' && c <= '9'; });
		};
		std::string command;
		if (kind == PromptKind::TorrentPolicy)
		{
			if (!IsAffirmative (value)) return;
			command = "TORRENT-POLICY ";
			if (m_PendingPolicy.find (" web-select ") != std::string::npos || m_PendingPolicy.ends_with (" web-off"))
			{
				int height = 0, width = 0;
				terminal::Dimensions (height, width);
				if (static_cast<int> (WrapUtf8 (m_FetchPreview, width).size ()) > height - 4)
				{
					SetStatus ("Terminal too small", true);
					return;
				}
			}
			if (m_PendingPolicy.find (" comment-view ") != std::string::npos) m_TorrentCommentOffset = 0;
			value = std::move (m_PendingPolicy);
		}
		else if (kind == PromptKind::CommentRating)
		{
			const auto split = value.find (' ');
			valid = valid && split != std::string::npos && digits (value.substr (0, split))
				&& split + 2 == value.size () && value.back () >= '0' && value.back () <= '5';
			command = "TORRENT-POLICY ";
			value = m_PendingPolicy + " rating " + value;
		}
		else if (kind == PromptKind::FilePriority)
		{
			valid = valid && m_PendingFileRevision && m_PendingFileRevision == m_DetailPage.revision
				&& m_PendingFileRevision == m_MarkedFileRevision;
			const auto visible = [&] (uint64_t index)
			{
				return index < 10000 && index >= m_DetailPage.offset
					&& index - m_DetailPage.offset < m_DetailPage.count;
			};
			if (valid && value.starts_with ("+ "))
			{
				const auto index = ToU64 (value.substr (2), 10000);
				if (!visible (index))
					SetStatus ("Invalid file mark or selection full", true);
				else if (!m_MarkedFiles.erase (static_cast<long> (index)))
				{
					if (m_MarkedFiles.size () < 128)
						m_MarkedFiles.insert (static_cast<long> (index));
					else
						SetStatus ("Invalid file mark or selection full", true);
				}
				m_Dirty = true;
				return;
			}
			const bool folder = value.starts_with ("d ");
			if (valid && (folder || value.starts_with ("* ")))
			{
				std::string batch = "TORRENT-FILES-SET " + std::to_string (tunnel) + " " + std::to_string (id) + " "
					+ std::to_string (m_PendingFileRevision);
				const auto priority = value.back ();
				const auto separator = value.rfind (' ');
				const auto anchor = folder && separator > 2 ? ToU64 (value.substr (2, separator - 2), 10000) : 10000;
				if (priority < '0' || priority > '2' || separator + 2 != value.size ()
					|| (folder ? !visible (anchor) : (value.size () != 3 || m_MarkedFiles.empty ())))
				{
					SetStatus ("invalid edit; check the prompt format and size limits", true);
					return;
				}
				if (folder)
					batch += " folder " + std::to_string (anchor) + ":" + priority;
				else
				{
					batch += " files";
					for (auto selected : m_MarkedFiles) batch += " " + std::to_string (selected) + ":" + priority;
				}
				m_FileBatch = std::move (batch);
				BeginPrompt (PromptKind::ConfirmFiles,
					folder ? i2p::i18n::tr ("Folder of file %u and all subfolders, priority %d? [y/N] ",
								 static_cast<unsigned> (anchor), priority - '0')
						   : i2p::i18n::tr ("Marked files %u, priority %d? [y/N] ",
								 static_cast<unsigned> (m_MarkedFiles.size ()), priority - '0'));
				return;
			}
			auto split = value.find (' ');
			valid = valid && split != std::string::npos && digits (value.substr (0, split))
				&& split + 2 == value.size () && value.back () >= '0' && value.back () <= '2';
			const auto index = ToU64 (value.substr (0, split), 10000);
			valid = valid && m_PendingFileRevision && m_PendingFileRevision == m_DetailPage.revision
				&& index >= m_DetailPage.offset && index - m_DetailPage.offset < m_DetailPage.count;
			command = "TORRENT-FILE-SET ";
			value = std::to_string (m_PendingFileRevision) + " " + value;
			m_PendingFileRevision = 0;
		}
		else if (kind == PromptKind::CommentsToggle)
		{
			valid = valid && (value == "ON" || value == "OFF");
			command = "TORRENT-COMMENTS ";
		}
		else if (kind == PromptKind::CommentHide || kind == PromptKind::CommentUnhide)
		{
			valid = valid && digits (value);
			command = kind == PromptKind::CommentHide ? "TORRENT-COMMENT-HIDE " : "TORRENT-COMMENT-UNHIDE ";
		}
		else if (kind == PromptKind::TorrentMetaComment || kind == PromptKind::TorrentMetaCreatedBy)
		{
			valid = valid && value.size () <= (kind == PromptKind::TorrentMetaComment ? 1024u : 255u);
			command = kind == PromptKind::TorrentMetaComment ? "TORRENT-META-COMMENT " : "TORRENT-META-CREATED-BY ";
		}
		else
		{
			valid = valid && i2p::tui::ValidLocalCommentInput (value);
			command = "TORRENT-COMMENT-ADD ";
		}
		if (!valid)
		{
			SetStatus ("invalid edit; check the prompt format and size limits", true);
			return;
		}
		if (kind == PromptKind::CommentHide || kind == PromptKind::CommentUnhide)
		{
			// Moderation changes the retained local store, so confirm it
			// explicitly. The torrent id/tunnel/hash captured above stay
			// pending and are re-validated when the confirmation arrives.
			const bool hide = kind == PromptKind::CommentHide;
			m_PendingTorrentId = id;
			m_PendingTorrentTunnel = tunnel;
			m_PendingTrackerHash = std::move (hash);
			m_PendingCommentId = value;
			BeginPrompt (hide ? PromptKind::ConfirmCommentHide : PromptKind::ConfirmCommentUnhide,
				hide ? i2p::i18n::tr ("Hide local comment %s? [y/N] ", value.c_str ())
					 : i2p::i18n::tr ("Unhide local comment %s? [y/N] ", value.c_str ()));
			return;
		}
		SendTorrentCommand (command + std::to_string (tunnel) + " " + std::to_string (id) + " " + value);
		return;
	}
	if (kind == PromptKind::MagnetPreview)
	{
		m_FetchPreview.clear ();
		return;
	}
	if (kind == PromptKind::RemoveTracker)
	{
		m_ReviewedValue = Trim (input);
		if (m_ReviewedValue.empty () || tunnelName != m_TorrentTunnelName) return CancelPrompt ();
		return BeginPrompt (PromptKind::ConfirmTrackerRemoval, "Remove this tracker from the selected transfer? [y/N] ");
	}
	if (kind == PromptKind::ConfirmTrackerRemoval)
	{
		if (!IsAffirmative (Trim (input))) return CancelPrompt ();
		input = std::exchange (m_ReviewedValue, std::string { });
	}
	if (kind == PromptKind::AddTracker || kind == PromptKind::ConfirmTrackerRemoval || kind == PromptKind::EditTracker
		|| kind == PromptKind::MagnetSources)
	{
		const int id = m_PendingTorrentId;
		const int tunnel = m_PendingTorrentTunnel;
		auto hash = std::move (m_PendingTrackerHash);
		m_PendingTorrentId = -1;
		m_PendingTorrentTunnel = -1;
		m_PendingTorrentName.clear ();
		if (!RequireTorrentTunnel ()) return;
		bool present = tunnel == m_TorrentTunnel && tunnelName == m_TorrentTunnelName && !hash.empty ();
		if (present)
		{
			present = false;
			for (const auto & torrent : m_Torrents)
				if (torrent.id == id && torrent.hash == hash)
				{
					present = true;
					break;
				}
		}
		if (!present)
		{
			SetStatus ("selected torrent changed; tracker edit cancelled", true);
			return;
		}
		if (kind == PromptKind::MagnetSources)
		{
			const auto command = "TORRENT-MAGNET " + std::to_string (tunnel) + " " + std::to_string (id) + " "
				+ std::to_string (m_PendingTrackerRevision) + " " + Trim (input);
			const auto query = i2p::tui::ParseRequest ("I2PDTUI/1 " + command);
			if (!query || query->magnetSlots.empty ()
				|| m_PendingTrackerRevision != m_TorrentDetail.info.trackerRevision
				|| !std::ranges::all_of (query->magnetSlots,
					[&] (uint32_t slot)
					{
						return std::ranges::any_of (m_TorrentDetail.trackers, [slot] (const auto & item)
							{ return item.shareable && item.slot == static_cast<int> (slot); });
					}))
			{
				SetStatus ("Invalid tracker selection or stale page", true);
				return;
			}
			std::string payload;
			if (!Request (command, payload)) return;
			const auto fields = ParseFieldMap (payload);
			const auto & uri = MapValue (fields, "magnet.uri");
			if (MapValue (fields, "magnet.state") == "too-long")
				SetStatus ("Magnet exceeds 2048 bytes", true);
			else if (MapValue (fields, "magnet.state") != "ok" || ToInt (MapValue (fields, "magnet.id")) != id
				|| ToU64 (MapValue (fields, "magnet.revision")) != m_PendingTrackerRevision
				|| MapValue (fields, "magnet.hash") != hash || uri.size () > 2048
				|| !uri.starts_with ("magnet:?xt=urn:btih:" + hash + "&")
				|| std::ranges::any_of (uri, [] (unsigned char c) { return c <= 32 || c >= 127; }))
				SetStatus ("Invalid tracker selection or stale page", true);
			else
			{
				BeginPrompt (PromptKind::MagnetPreview, "Copy from terminal, Enter to close: ");
				if (m_Prompt == PromptKind::MagnetPreview) m_FetchPreview = uri;
			}
			return;
		}
		if (kind == PromptKind::EditTracker)
		{
			const auto command = "TORRENT-TRACKER-EDIT " + std::to_string (tunnel) + " " + std::to_string (id) + " "
				+ std::to_string (m_PendingTrackerRevision) + " " + Trim (input);
			const auto request = i2p::tui::ParseRequest ("I2PDTUI/1 " + command);
			if (!request || request->type != i2p::tui::RequestType::TorrentEditTracker
				|| m_PendingTrackerRevision != m_TorrentDetail.info.trackerRevision
				|| (request->trackerSlot
					&& !std::ranges::any_of (m_TorrentDetail.trackers,
						[&] (const auto & item) { return item.slot == static_cast<int> (request->trackerSlot); })))
			{
				SetStatus ("Invalid tracker edit or stale page", true);
				return;
			}
			SendTorrentCommand (command);
			return;
		}
		auto url = Trim (input);
		if (url.empty () || url.size () > 2048)
		{
			SetStatus ("supply a tracker URL of at most 2048 bytes", true);
			return;
		}
		for (unsigned char ch : url)
			if (ch <= 0x20 || ch == 0x7F)
			{
				SetStatus ("tracker URL contains whitespace or a control character", true);
				return;
			}
		// Only the daemon parses and authorizes the I2P URL. No DNS, tracker
		// connection or torrent-file access occurs in this terminal process.
		SendTorrentCommand (
			std::string (kind == PromptKind::AddTracker ? "TORRENT-TRACKER-ADD " : "TORRENT-TRACKER-REMOVE ")
			+ std::to_string (tunnel) + " " + std::to_string (id) + " " + url);
		return;
	}

	if (kind == PromptKind::ConfirmCommentHide || kind == PromptKind::ConfirmCommentUnhide)
	{
		const bool hide = kind == PromptKind::ConfirmCommentHide;
		const auto answer = ToLowerAscii (Trim (input));
		const int id = m_PendingTorrentId;
		const int tunnel = m_PendingTorrentTunnel;
		auto hash = std::move (m_PendingTrackerHash);
		auto commentId = std::move (m_PendingCommentId);
		m_PendingTorrentId = -1;
		m_PendingTorrentTunnel = -1;
		m_PendingTorrentName.clear ();
		m_PendingCommentId.clear ();
		if (!IsAffirmative (answer))
		{
			SetStatus ("comment moderation cancelled", false);
			return;
		}
		if (!RequireTorrentTunnel () || tunnel != m_TorrentTunnel || tunnelName != m_TorrentTunnelName)
		{
			SetStatus ("torrent session changed; comment moderation cancelled", true);
			return;
		}
		bool present = false;
		if (id >= 0 && !hash.empty ())
			for (const auto & torrent : m_Torrents)
				if (torrent.id == id && torrent.hash == hash) present = true;
		if (!present)
		{
			SetStatus ("selected torrent changed; comment moderation cancelled", true);
			return;
		}
		const bool digits = !commentId.empty () && commentId.size () <= 20
			&& std::all_of (commentId.begin (), commentId.end (), [] (char ch) { return ch >= '0' && ch <= '9'; });
		if (!digits)
		{
			SetStatus ("invalid comment ID", true);
			return;
		}
		SendTorrentCommand (std::string (hide ? "TORRENT-COMMENT-HIDE " : "TORRENT-COMMENT-UNHIDE ")
			+ std::to_string (tunnel) + " " + std::to_string (id) + " " + commentId);
		return;
	}

	if (kind == PromptKind::ConfirmRemove || kind == PromptKind::ConfirmRemoveFiles)
	{
		const bool confirmed = kind == PromptKind::ConfirmRemoveFiles ? Trim (input) == "YES" : IsAffirmative (input);
		if (!confirmed)
		{
			SetStatus ("removal cancelled", false);
			m_PendingTorrentId = -1;
			m_PendingTorrentTunnel = -1;
			m_PendingTorrentName.clear ();
			return;
		}
		if (!RequireTorrentTunnel ())
		{
			m_PendingTorrentId = -1;
			m_PendingTorrentTunnel = -1;
			m_PendingTorrentName.clear ();
			return;
		}
		bool present = false;
		if (removalRevision && removalRevision == m_ListPage.revision && m_PendingTorrentId >= 0
			&& m_PendingTorrentTunnel == m_TorrentTunnel && tunnelName == m_TorrentTunnelName)
		{
			for (const auto & torrent : m_Torrents)
			{
				// A reloaded session can reuse both an ID and a file name.
				if (torrent.id == m_PendingTorrentId && torrent.name == m_PendingTorrentName
					&& !m_PendingInfoHash.empty () && torrent.hash == m_PendingInfoHash)
				{
					present = true;
					break;
				}
			}
		}
		if (!present)
		{
			SetStatus ("selected torrent changed; removal cancelled", true);
			m_PendingTorrentId = -1;
			m_PendingTorrentTunnel = -1;
			m_PendingTorrentName.clear ();
			return;
		}
		std::string command
			= "TORRENT-REMOVE " + std::to_string (m_TorrentTunnel) + " " + std::to_string (m_PendingTorrentId)
			+ " if-revision " + std::to_string (removalRevision);
		if (kind == PromptKind::ConfirmRemoveFiles) command += " files";
		m_PendingTorrentId = -1;
		m_PendingTorrentTunnel = -1;
		m_PendingTorrentName.clear ();
		SendTorrentCommand (command);
		return;
	}

	if (kind == PromptKind::ConfirmRemoveAll || kind == PromptKind::ConfirmRemoveAllFiles)
	{
		const bool confirmed = kind == PromptKind::ConfirmRemoveAllFiles ? Trim (input) == "YES" : IsAffirmative (input);
		if (!confirmed)
		{
			SetStatus ("removal cancelled", false);
			m_PendingTorrentId = -1;
			m_PendingTorrentTunnel = -1;
			m_PendingTorrentName.clear ();
			return;
		}
		if (!RequireTorrentTunnel ())
		{
			m_PendingTorrentId = -1;
			m_PendingTorrentTunnel = -1;
			m_PendingTorrentName.clear ();
			return;
		}
		// The prompt is only valid for the session it was opened on: the
		// snapshot may have been reloaded or switched meanwhile.
		if (!removalRevision || removalRevision != m_ListPage.revision
			|| m_PendingTorrentTunnel != m_TorrentTunnel || tunnelName != m_TorrentTunnelName)
		{
			SetStatus ("torrent session changed; removal cancelled", true);
			m_PendingTorrentId = -1;
			m_PendingTorrentTunnel = -1;
			m_PendingTorrentName.clear ();
			return;
		}
		if (m_Torrents.empty ())
		{
			SetStatus ("no torrent to remove", true);
			m_PendingTorrentId = -1;
			m_PendingTorrentTunnel = -1;
			m_PendingTorrentName.clear ();
			return;
		}
		std::string command = "TORRENT-REMOVE-ALL " + std::to_string (m_TorrentTunnel)
			+ " if-revision " + std::to_string (removalRevision);
		if (kind == PromptKind::ConfirmRemoveAllFiles) command += " files";
		m_PendingTorrentId = -1;
		m_PendingTorrentTunnel = -1;
		m_PendingTorrentName.clear ();
		SendTorrentCommand (command);
		return;
	}
}

void App::CancelPrompt ()
{
	m_PromptPages.Reset ();
	m_PromptContext.clear ();
	m_ReviewedServiceBatch.clear ();
	m_Armed = false;
	m_RemovalRevision = 0;
	m_ReviewedValue.clear ();
	m_PromptLabel.clear ();
	if (m_Prompt == PromptKind::ConfirmHTTPGzip || m_Prompt == PromptKind::ChooseAgent
		|| m_Prompt == PromptKind::ConfirmAgent)
	{
		m_AgentApply.clear ();
		m_GzipApply.clear ();
		m_ServiceDetail.clear ();
		m_ServiceHeading.clear ();
	}
	if (m_Prompt == PromptKind::ConfirmListenerTLS)
	{
		m_TLSApply.clear ();
		m_ServiceDetail.clear ();
		m_ServiceHeading.clear ();
	}
	m_PendingReseed.clear ();
	// Preview consumed the view ticket even if the edit is abandoned.
	if (m_Prompt == PromptKind::ConfirmPool)
	{
		m_PoolsOpen = false;
		m_Pools.clear ();
	}
	m_PoolApply.clear ();
	m_PoolDraft.clear ();
	m_ConfigKey.clear ();
	m_ConfigProposal.clear ();
	m_ConfigTicket.clear ();
	m_ConfigPreview.clear ();
	DropHosts ();
	m_HostsFilter.clear ();
	m_PrivateChange.clear ();
	m_PrivateRevision.clear ();
	m_NoteCommand.clear ();
	m_BookSearch.clear ();
	m_BookNext.clear ();
	ClearConflictState ();
	m_Prompt = PromptKind::None;
	m_PendingTunnelName.clear ();
	m_Reviews.clear ();
	m_ReviewPreview.clear ();
	m_InputBuffer.Reset ();
	m_PendingTorrentId = -1;
	m_PendingTorrentTunnel = -1;
	m_PendingTorrentName.clear ();
	m_PendingTransit = false;
	m_PendingTrackerHash.clear ();
	m_PendingInfoHash.clear ();
	m_FetchPreview.clear ();
	m_PendingCommentId.clear ();
	SetStatus ("cancelled", false);
}

void App::ToggleSelected ()
{
	auto torrent = SelectedTorrent ();
	if (!torrent)
	{
		SetStatus ("no torrent selected", true);
		return;
	}
	if (!RequireTorrentTunnel ()) return;
	// Running or queued torrents take the stop-side action. Pausing a
	// queued torrent must not start it; only an explicitly stopped torrent
	// takes the start-side action.
	//
	// Unknown tokens never send a command: guessing would either start a
	// torrent the user stopped or stop one that is downloading.
	bool pause = true;
	switch (ClassifyTorrentStatus (torrent->status))
	{
	case TorrentRunState::Running:
	case TorrentRunState::Queued: pause = true; break;
	case TorrentRunState::Stopped: pause = false; break;
	case TorrentRunState::Unknown:
		// Echo the status token the row already shows. The catalogs own
		// user-facing sentences, and this path must never invent a command
		// from a token this build does not classify.
		SetStatus (std::string (i2p::i18n::tr ("unknown")), true);
		return;
	}
	std::string command = std::string (pause ? "TORRENT-PAUSE " : "TORRENT-RESUME ") + std::to_string (m_TorrentTunnel)
		+ " " + std::to_string (torrent->id);
	SendTorrentCommand (command);
}

void App::ReannounceSelected ()
{
	auto torrent = SelectedTorrent ();
	if (!torrent)
	{
		SetStatus ("no torrent selected", true);
		return;
	}
	if (!RequireTorrentTunnel ()) return;
	SendTorrentCommand ("TORRENT-REANNOUNCE " + std::to_string (m_TorrentTunnel) + " " + std::to_string (torrent->id));
}

void App::RemoveSelected (bool files)
{
	auto torrent = SelectedTorrent ();
	if (!torrent)
	{
		SetStatus ("no torrent selected", true);
		return;
	}
	if (!RequireTorrentTunnel ()) return;
	m_PendingTorrentId = torrent->id;
	m_PendingTorrentTunnel = m_TorrentTunnel;
	m_PendingTorrentName = torrent->name;
	m_PendingInfoHash = torrent->hash;
	const auto name = SanitizeText (torrent->name);
	if (files)
		BeginPrompt (PromptKind::ConfirmRemoveFiles,
			i2p::i18n::tr ("Type YES to remove \"%s\" and local data: ", name.c_str ()));
	else
		BeginPrompt (PromptKind::ConfirmRemove, i2p::i18n::tr ("Remove \"%s\"? [y/N] ", name.c_str ()));
}

void App::RemoveAllTorrents (bool files)
{
	if (!RequireTorrentTunnel ()) return;
	if (!m_TorrentFilter.empty () || !m_Marked.empty () || !Current ().Filter ().empty ()
		|| Current ().MarkedCount ())
	{
		SetStatus ("Clear the filter and selection before a session action", true);
		return;
	}
	if (m_Torrents.empty ())
	{
		SetStatus ("no torrent to remove", true);
		return;
	}
	// Session-wide removal is bound to the tunnel that owns the list, so a
	// tunnel switch while the prompt is open must cancel it.
	m_PendingTorrentId = -1;
	m_PendingTorrentTunnel = m_TorrentTunnel;
	m_PendingTorrentName.clear ();
	// The snapshot is bounded, so the prompt names the session instead of
	// a count that could understate a truncated list.
	const auto session = SanitizeText (m_TorrentTunnelName);
	if (files)
		BeginPrompt (PromptKind::ConfirmRemoveAllFiles,
			i2p::i18n::tr ("Type YES to remove all torrents of \"%s\" and local data: ", session.c_str ()));
	else
		BeginPrompt (
			PromptKind::ConfirmRemoveAll, i2p::i18n::tr ("Remove all torrents of \"%s\"? [y/N] ", session.c_str ()));
}

void App::CycleTorrentSort ()
{
	switch (m_TorrentSort)
	{
	case TorrentSort::Name:
		m_TorrentSort = TorrentSort::Status;
		m_TorrentSortDescending = false;
		break;
	case TorrentSort::Status:
		m_TorrentSort = TorrentSort::Progress;
		m_TorrentSortDescending = true;
		break;
	case TorrentSort::Progress:
		m_TorrentSort = TorrentSort::Down;
		m_TorrentSortDescending = true;
		break;
	case TorrentSort::Down:
		m_TorrentSort = TorrentSort::Up;
		m_TorrentSortDescending = true;
		break;
	case TorrentSort::Up:
		m_TorrentSort = TorrentSort::Peers;
		m_TorrentSortDescending = true;
		break;
	case TorrentSort::Peers: m_TorrentSort = TorrentSort::Size; break;
	case TorrentSort::Size: m_TorrentSort = TorrentSort::Ratio; break;
	case TorrentSort::Ratio:
		m_TorrentSort = TorrentSort::ID;
		m_TorrentSortDescending = false;
		break;
	case TorrentSort::ID:
		m_TorrentSort = TorrentSort::Name;
		m_TorrentSortDescending = false;
		break;
	}
	RestartTorrentList ();
	SetStatus (std::string (i2p::i18n::tr ("sort: ")) + std::string (i2p::i18n::tr (SortName (m_TorrentSort)))
			+ (m_TorrentSortDescending ? " " + std::string (i2p::i18n::tr ("desc"))
									   : " " + std::string (i2p::i18n::tr ("asc"))),
		false);
}

void App::ToggleTorrentSortDirection ()
{
	m_TorrentSortDescending = !m_TorrentSortDescending;
	RestartTorrentList ();
	SetStatus (std::string (i2p::i18n::tr ("sort: ")) + std::string (i2p::i18n::tr (SortName (m_TorrentSort)))
			+ (m_TorrentSortDescending ? " " + std::string (i2p::i18n::tr ("desc"))
									   : " " + std::string (i2p::i18n::tr ("asc"))),
		false);
}

void App::CycleTorrentTunnel (int delta)
{
	if (m_TorrentTunnels.empty ())
	{
		m_TorrentTunnel = -1;
		m_TorrentTunnelName.clear ();
		SetStatus ("no torrent tunnel is available", true);
		return;
	}
	int position = 0;
	for (size_t i = 0; i < m_TorrentTunnels.size (); ++i)
	{
		if (m_TorrentTunnels[i].index == m_TorrentTunnel)
		{
			position = static_cast<int> (i);
			break;
		}
	}
	int count = static_cast<int> (m_TorrentTunnels.size ());
	position = (position + delta % count + count) % count;
	m_TorrentTunnel = m_TorrentTunnels[position].index;
	m_TorrentTunnelName = m_TorrentTunnels[position].name;
	m_Torrents.clear ();
	m_TorrentView.clear ();
	m_TorrentsLoaded = false;
	m_TorrentDetails = false;
	m_TorrentDetail = TorrentDetail { };
	m_TorrentSelection = 0;
	m_TorrentScroll = 0;
	ResetTorrentAuxState ();
	m_NextTorrentList = std::chrono::steady_clock::now ();
	m_NextTorrentSession = m_NextTorrentList;
	m_NextTorrentDht = m_NextTorrentList;
	m_NextTorrentDetail = m_NextTorrentList;
	SetStatus (std::string (i2p::i18n::tr ("tunnel: ")) + m_TorrentTunnels[position].name, false);
}

// Trusted labels are translated before mixing them with snapshot data.
// The frame is the final control-character and cell boundary for every
// consumer, including views that render multiple spans on one row.
void App::Paint (int row, int x, int width, std::string_view text, ThemeRole role)
{
	m_Frame.Write (row, x, width, text, Style (role));
}

void App::PutLine (int row, std::string_view text, int width, int attributes)
{
	if (width < 1) return;
	m_Frame.Write (row, m_Origin, width, TruncateUtf8 (SanitizeText (text), width, true), attributes);
}

std::string App::Shortcut (ui::Action action) const
{
	auto result = m_Prefs.keymap.Hint (Context (), action);
	if (!result.empty ()) return result;
	const auto * command = ui::Lookup (action);
	if (!command) return { };
	if (command->shortcut) return "\\ " + ui::KeyName (command->shortcut);
	return ":" + std::string (command->alias.empty () ? command->id : command->alias);
}

std::string App::ActionHint (ui::Action action) const
{
	const auto * command = ui::Lookup (action);
	return command ? Shortcut (action) + " " + std::string (i2p::i18n::tr (command->description)) : std::string ();
}

std::string App::ModeLabel () const
{
	std::string mode;
	if (m_Prompt != PromptKind::None) mode = m_InputBuffer.Mode ();
	else if (Searching ()) mode = "SEARCH";
	else if (CommandEntry () || m_Overlay == Overlay::Reference) mode = "COMMAND";
	else if (m_Overlay == Overlay::None)
	{
		switch (Current ().SelectionMode ())
		{
		case ui::Mode::Visual: mode = "VISUAL"; break;
		case ui::Mode::VisualLine: mode = "VISUAL LINE"; break;
		case ui::Mode::Mark: mode = "MARK"; break;
		default:
			if (m_Prefs.profile == ui::Profile::Vi) mode = "NORMAL";
			break;
		}
	}
	return mode.empty () ? mode : "-- " + mode + " --";
}

void App::DrawHeader (int width)
{
	using i2p::i18n::tr;
	const auto tab = static_cast<size_t> (m_Tab);
	const auto brand = width < 66 ? " " + std::string (i2p::tui::branding::ProductName) + " "
		: " " + std::string (i2p::tui::branding::ProductName) + " " + VERSION + " ";
	Paint (0, 0, width, brand, ThemeRole::Title);
	int x = DisplayWidth (brand);
	const std::string ipc = " IPC " + std::string (m_Connected ? tr ("connected") :
		m_Connecting ? tr ("Connecting") : tr ("disconnected")) + " ";
	Paint (0, x, width - x, ipc, m_Connected ? ThemeRole::Connected :
		m_Connecting ? ThemeRole::Connecting : ThemeRole::Disconnected);
	x += DisplayWidth (ipc);
	if (!m_Connected && m_StateLoaded) Paint (0, x, width - x, tr ("[stale]"), ThemeRole::Warning);
	else if (m_StateLoaded)
	{
		auto field = [&] (std::string text, ThemeRole role)
		{
			const int cells = DisplayWidth (text);
			if (x + cells <= width) { Paint (0, x, cells, text, role); x += cells; }
		};
		if (Field ("netdb.reseeding") == "1") field (" " + std::string (tr ("Reseeding")) + " ", ThemeRole::Synchronizing);
		else if (Field ("transport.online") == "0") field (" " + std::string (tr ("Offline")) + " ", ThemeRole::Warning);
		if (!Field ("router.uptime").empty ())
			field (" " + HumanUptime (ToLong (Field ("router.uptime"))) + " ", ThemeRole::Primary);
		if (!Field ("bandwidth.in").empty () && !Field ("bandwidth.out").empty ())
		{
			const std::string down = (m_Prefs.ascii ? " v " : " ↓ ") + HumanRateShort (ToU64 (Field ("bandwidth.in")));
			const std::string up = (m_Prefs.ascii ? " ^ " : " ↑ ") + HumanRateShort (ToU64 (Field ("bandwidth.out")));
			if (x + DisplayWidth (down) + DisplayWidth (up) <= width)
			{
				field (down, ThemeRole::Download);
				field (up, ThemeRole::Upload);
			}
		}
	}
	if (m_Tab == Tab::Torrents) return DrawTorrentContext (width);
	std::string title = " " + std::string (tr (TAB_NAMES[tab])) + "  " + std::to_string (tab + 1) + "/"
		+ std::to_string (TAB_NAMES.size ());
	if (!m_Connected && !m_Error.empty ()) title += "   ! " + m_Error;
	else if (m_Tab == Tab::Logs && !m_ShowEvents) title += "   " + std::string (m_Follow ? tr ("Following logs") : tr ("Paused"));
	else if (m_StateLoaded && m_Tab != Tab::Status)
	{
		for (const auto family : { "4", "6" })
			if (const auto & state = Field (std::string ("network.status") + family); !state.empty ())
				title += std::string ("    IPv") + family + "  " + std::string (RouterStatusText (state));
	}
	if (TargetLost ()) title += "   ! " + std::string (tr ("Selection changed. Choose a row again."));
	Paint (1, 0, width, title, ThemeRole::HeaderBar);
}

void App::DrawFooter (int height, int width)
{
	using i2p::i18n::tr;
	const int row = height - 1;
	const auto & table = Current ();
	const bool editing = m_Prompt != PromptKind::None;
	const std::string prefix = editing ? std::string (m_InputBuffer.Prefix ()) :
		m_Command.Pending () ? std::string (m_Command.Prefix ()) : m_Prefs.keymap.Display ();
	std::string profile = " " + std::string (ui::ProfileIds[static_cast<size_t> (m_Prefs.profile)]);
	if (m_Unsaved) profile += " *";
	profile += " ";
	const auto mode = m_Prefs.showMode ? ModeLabel () : std::string ();
	Paint (row, 0, width, profile, ThemeRole::StatusBar);
	int x = DisplayWidth (profile);
	const auto role = editing && m_InputBuffer.Mode () == "INSERT" ? ThemeRole::InsertMode :
		Searching () || CommandEntry () ? ThemeRole::CommandMode :
		table.SelectionMode () == ui::Mode::Navigation ? ThemeRole::NormalMode : ThemeRole::VisualMode;
	Paint (row, x, width - x, mode, role);
	x += DisplayWidth (mode);
	std::string status;
	if (!prefix.empty ()) status += "  [" + prefix + "]";
	if (editing)
	{
		if (m_PromptPages.Count () > 1)
			status += "  PgUp/PgDn " + std::to_string (m_PromptPages.Page () + 1) + "/"
				+ std::to_string (m_PromptPages.Count ());
		if (m_InputBuffer.Rejected ()) status += "  ! " + std::string (tr ("Clear the field or cancel"));
		else if (m_Prefs.hints) status += "  Enter  " + std::string (tr ("Confirm")) + "    C-g  " + std::string (tr ("Cancel"));
	}
	else if (m_Overlay != Overlay::None || Modal ())
	{
		status += "  C-g " + std::string (tr ("Cancel"));
		if (m_Prefs.hints && m_Overlay == Overlay::Preferences)
			status += "   < > " + std::string (tr ("Change")) + "   s " + std::string (tr ("Save"));
		else if (m_Prefs.hints && (CommandEntry () || m_Overlay == Overlay::Reference))
			status += "   Tab " + std::string (tr ("Complete")) + "   Enter " + std::string (tr ("Select"));
		else if (Searching ())
			status += "   " + std::to_string (table.MatchNumber ()) + "/" + std::to_string (table.MatchCount ());
	}
	else
	{
		if (m_TableRow >= 0)
		{
			status += "  " + std::to_string (table.Selected () ? table.Index () + 1 : 0) + "/" + std::to_string (table.Count ());
			if (const auto marks = table.MarkedCount ()) status += "  [+ " + std::to_string (marks) + "]";
			if (!table.Filter ().empty ()) status += "  " + std::string (tr ("Filter")) + "*";
			if (!table.Search ().empty ())
				status += "  / " + std::to_string (table.MatchNumber ()) + "/" + std::to_string (table.MatchCount ());
			if (table.Pan ()) status += "  >" + std::to_string (table.Pan ());
			if (table.Order () != ui::SortOrder::Server)
				status += table.Order () == ui::SortOrder::Ascending ? "  A-Z" : "  Z-A";
		}
		if (m_SideFocus) status += "  [" + std::string (tr ("Details")) + "]";
		if (m_Prefs.hints)
		{
			auto hint = [&] (ui::Action action, std::string_view caption)
			{
				const auto label = "  " + Shortcut (action) + " " + std::string (tr (caption));
				if (x + DisplayWidth (status) + DisplayWidth (label) < width) status += label;
			};
			hint (ui::Action::Help, "Help");
			hint (m_Prefs.palette ? ui::Action::Palette : ui::Action::CommandLine, "Commands");
			hint (ui::Action::Quit, "Quit");
			if (m_TableRow >= 0) hint (ui::Action::Search, "Search");
			hint (ui::Action::Focus, "Details");
			hint (ui::Action::Preferences, "Console preferences");
		}
	}
	Paint (row, x, width - x, status, ThemeRole::StatusBar);
}

void App::DrawWorkspace ()
{
	const auto & rail = m_Layout.rail;
	if (!rail.width) return;
	const bool full = rail.width > 16;
	const auto active = static_cast<size_t> (m_Tab);
	for (size_t i = 0; i < TAB_NAMES.size () && static_cast<int> (i) < rail.height; ++i)
	{
		std::string text = i == active ? "> " : "  ";
		if (m_Prefs.profile == ui::Profile::Default) text += std::string (TAB_KEYS[i]) + " ";
		text += i2p::i18n::tr (full ? TAB_NAMES[i] : TAB_SHORT_NAMES[i]);
		Paint (rail.y + static_cast<int> (i), rail.x, rail.width - 1, FitUtf8 (text, rail.width - 1),
			i == active ? ThemeRole::SelectedTab : ThemeRole::SecondaryText);
	}
	if (m_Prefs.borders)
		for (int y = rail.y; y < rail.y + rail.height; ++y)
			Paint (y, rail.x + rail.width - 1, 1, m_Prefs.ascii ? "|" : "│", ThemeRole::Border);
}

void App::DrawDetails ()
{
	using i2p::i18n::tr;
	const auto & pane = m_Layout.detail;
	if (!pane.width || !pane.height) return;
	if (pane.x == m_Layout.body.x && pane.y == m_Layout.body.y)
		for (int y = pane.y; y < pane.y + pane.height; ++y) m_Frame.Cover (y);
	const int columns = pane.width - 2;
	const int page = std::max (0, pane.height - 1);
	std::vector<std::string> content;
	auto add = [&] (std::string_view text)
	{
		for (auto & line : WrapUtf8 (SanitizeText (text), columns)) content.emplace_back (std::move (line));
	};
	const auto * item = m_TableRow >= 0 ? Current ().Selected () : nullptr;
	if (item) add (item->detail.empty () ? item->label : item->detail);
	else if (!m_Connected) add (tr ("daemon disconnected, reconnecting"));
	else add (tr (TAB_NAMES[static_cast<size_t> (m_Tab)]));
	if (TargetLost ()) add (tr ("Selection changed. Choose a row again."));
	if (!m_Error.empty ()) add (m_Error);
	content.emplace_back ();
	add (tr ("Commands"));
	for (const auto & command : ui::Registry)
	{
		if (command.scope == ui::Scope::Local || command.scope == ui::Scope::Connected || !CanUse (command)) continue;
		add (std::string (":") + std::string (command.alias.empty () ? command.id : command.alias) + "  "
			+ std::string (tr (command.description)));
	}
	if (m_Prefs.palette) add (Shortcut (ui::Action::Palette) + "  " + std::string (tr ("Command palette")));
	m_DetailMax = std::max (0, static_cast<int> (content.size ()) - page);
	m_DetailTop = std::clamp (m_DetailTop, 0, m_DetailMax);
	std::string headline = (m_SideFocus ? "> " : "  ") + std::string (tr ("Details"));
	if (m_DetailMax) headline += "  " + std::to_string (m_DetailTop + 1) + "/" + std::to_string (m_DetailMax + 1);
	Paint (pane.y, pane.x, pane.width, FitUtf8 (headline, pane.width), m_SideFocus ? ThemeRole::Focus : ThemeRole::Surface);
	for (int i = 0; i < page && i + m_DetailTop < static_cast<int> (content.size ()); ++i)
	{
		if (m_Prefs.borders && pane.x > m_Layout.body.x)
			Paint (pane.y + 1 + i, pane.x, 1, m_Prefs.ascii ? "|" : "│", ThemeRole::Border);
		Paint (pane.y + i + 1, pane.x + 1, columns, content[static_cast<size_t> (m_DetailTop + i)], ThemeRole::Text);
	}
}

void App::Pointer (terminal::PointerEvent event)
{
	using enum terminal::PointerAction;
	const auto [row, column, action] = event;
	if (!m_Layout.screen.Contains (row, column) || Modal ()) return;
	const bool wheel = action == ScrollUp || action == ScrollDown;
	m_Prefs.keymap.CancelSequence ();
	m_PrefixShown = false;
	if (m_Overlay != Overlay::None)
	{
		// Mouse events never provide consent, submit a command, or
		// forward through a covering dialog to the row underneath it.
		if (m_Overlay == Overlay::DescribeKey || Searching ()) return;
		if (wheel)
		{
			m_Choice = std::clamp (m_Choice + (action == ScrollUp ? -1 : 1), 0, std::max (0, m_ChoiceCount - 1));
			m_Chosen = true;
		}
		else if (row >= m_ChoiceRow && row < m_ChoiceEnd)
		{
			m_Choice = m_ChoiceTop + row - m_ChoiceRow;
			m_Chosen = true;
			if (m_Overlay == Overlay::Preferences && action == Activate && m_Choice < 4 + static_cast<int> (ui::Preferences::Flags.size ()))
				EditPreference (1);
		}
		return;
	}
	if (m_Layout.rail.Contains (row, column))
	{
		const auto tab = static_cast<size_t> (row - m_Layout.rail.y);
		if (!wheel && tab < TAB_NAMES.size ()) SelectTab (static_cast<Tab> (tab));
		return;
	}
	m_SideFocus = m_Layout.detail.Contains (row, column);
	if (wheel) return Perform ({ action == ScrollUp ? ui::Action::Up : ui::Action::Down, 3 });
	if (m_SideFocus || !m_Layout.body.Contains (row, column) || row < m_TableRow || m_TableRow < 0) return;
	auto & table = Current ();
	const auto target = table.Top () + row - m_TableRow;
	if (target >= table.End ()) return;
	if (m_Tab == Tab::Logs) m_Follow = false;
	TargetLost () = false;
	table.Select (target);
	SyncSelection ();
	if (action == Activate) Perform ({ ui::Action::Activate });
}

void App::DrawTable (int first, int height, int width, std::vector<ui::Row> rows, bool follow)
{
	auto & table = Current ();
	if (height < 1 || width < 6) return;
	m_TableRow = first;
	const int digits = Gutter (rows.size ()) - 2;
	const std::string previous = table.Id ();
	table.Update (std::move (rows), height, m_Prefs.ignoreCase, follow);
	if (m_Restore && m_Restore->view == m_Tab)
	{
		const bool found = table.Restore (*m_Restore);
		TargetLost () = m_Restore->projection.lost || (!found && !m_Restore->id.empty ());
		m_Restore.reset ();
	}
	else if (!previous.empty () && previous != table.Id () && !follow && !Searching ()
		&& (m_Tab == Tab::Config || m_Tab == Tab::Services || m_Tab == Tab::Torrents))
	{
		TargetLost () = true;
		SetStatus ("Selection changed. Choose a row again.", true);
	}
	SyncSelection ();
	if (!table.Count ())
	{
		PutLine (first, i2p::i18n::tr ("No matching rows"), width, Style (ThemeRole::Muted));
		return;
	}
	for (int i = table.Top (); i < table.End (); ++i)
	{
		const auto & item = table.At (i);
		const bool cursor = i == table.Index ();
		const int row = first + i - table.Top ();
		bool marked = table.Marked (i);
		if (m_Tab == Tab::Services && item.source < m_TunnelServices.size ())
		{
			const auto & service = m_TunnelServices[item.source];
			marked |= std::ranges::find (m_ServiceGroup, service.ticket, &TunnelServiceRow::ticket) != m_ServiceGroup.end ();
		}
		else if (m_Tab == Tab::Torrents && !m_TorrentDetails && item.source < m_TorrentView.size ())
		{
			const auto index = m_TorrentView[item.source];
			if (index < m_Torrents.size ()) marked |= m_Marked.contains (m_Torrents[index].id);
		}
		else if (CursorInDetail () && m_TorrentDetailTab == TorrentDetailTab::Files && item.source < m_TorrentDetail.files.size ())
			marked |= m_MarkedFiles.contains (m_TorrentDetail.files[item.source].index);
		std::string gutter = cursor ? (TargetLost () ? "!": ">") : " ";
		gutter += marked ? "+" : table.Matches (i) ? "*" : " ";
		if (digits)
		{
			const auto number = m_Prefs.relative && !cursor ? std::abs (table.Index () - i) : i + 1;
			gutter += FitUtf8 (std::to_string (number), digits - 1, true) + " ";
		}
		Paint (row, m_Origin, digits + 2, gutter, cursor ? ThemeRole::Focus :
			marked || table.Matches (i) ? ThemeRole::Warning : ThemeRole::Muted);
		const int available = width - digits - 2;
		const int attributes = cursor && !m_SideFocus ? Style (ThemeRole::Selection) :
			marked ? Style (ThemeRole::Accent) : table.Matches (i) ? Style (ThemeRole::Information) : item.attributes;
		auto text = SanitizeText (table.Pan () && !item.detail.empty () ? item.detail : item.label);
		if (table.Pan ())
		{
			const int cells = DisplayWidth (text);
			if (cells > available) text = TailUtf8 (text, std::max (available, cells - table.Pan ()));
		}
		m_Frame.Write (row, m_Origin + digits + 2, available,
			cursor && !m_SideFocus ? FitUtf8 (text, available) : TruncateUtf8 (text, available, true), attributes);
	}
}

// Fit around the insertion point, never around a byte index in the
// middle of a character. The region and cursor share the editor's
// boundary table. No selection is sent to a desktop clipboard.
void App::DrawEditor (const Editor & editor, std::string_view label)
{
	const int row = m_Layout.screen.height - 2;
	const int width = m_Layout.screen.width;
	m_Frame.Cover (row);
	const auto caption = " " + TruncateUtf8 (label, width / 3, true) + " ";
	Paint (row, 0, width, caption, ThemeRole::CommandMode);
	const int left = DisplayWidth (caption);
	if (editor.Rejected ())
	{
		Paint (row, left, width - left, i2p::i18n::tr ("Input rejected. Delete clears the field. C-g cancels."), ThemeRole::Error);
		return;
	}
	const auto text = editor.Text ();
	const auto [begin, end] = editor.Selection ();
	const auto point = editor.Cursor ();
	size_t first = point;
	int offset = 0;
	const int room = width - left - 2;
	while (first)
	{
		const auto previous = editor.Previous (first);
		const int cells = DisplayWidth (text.substr (previous, first - previous));
		if (offset + cells > room - 2) break;
		offset += cells;
		first = previous;
	}
	if (first) Paint (row, left, 1, "<", ThemeRole::Secondary);
	int x = left + 1;
	auto start = first;
	int used = 0;
	const auto flush = [&] (size_t last)
	{
		if (start == last) return;
		const bool selected = start >= begin && start < end;
		Paint (row, x, used, text.substr (start, last - start), selected ? ThemeRole::Selection : ThemeRole::Text);
		start = last;
		x += used;
		used = 0;
	};
	for (size_t pos = first; pos < text.size ();)
	{
		if (pos == begin || pos == end) flush (pos);
		const auto next = editor.Next (pos);
		const int cells = DisplayWidth (text.substr (pos, next - pos));
		if (x + used + cells > width - 1)
		{
			flush (pos);
			Paint (row, width - 1, 1, ">", ThemeRole::Secondary);
			break;
		}
		used += cells;
		pos = next;
		if (pos == text.size ()) flush (pos);
	}
	m_Frame.Cursor (row, left + 1 + offset);
}

// Obtain every suffix from the same scope resolver as dispatch.
// A count is visible immediately in the footer, without a separate
// menu. Only incomplete chords need a delayed list of continuations.
void App::DrawPrefix ()
{
	if (!m_PrefixShown || !m_Prefs.hints || m_Overlay != Overlay::None || Modal ()) return;
	const auto prefix = m_Prefs.keymap.Prefix ();
	if (prefix.empty ()) return;
	const int width = m_Layout.screen.width;
	std::vector<std::string> lines;
	std::set<ui::Action> families;
	for (const auto * binding : m_Prefs.keymap.Bindings (Context ()))
	{
		const auto & seq = binding->sequence;
		if (seq.size () <= prefix.size () || !ui::Keymap::IsPrefix (prefix, seq)) continue;
		const auto * command = ui::Lookup (binding->action);
		if (!command || !CanUse (*command)) continue;
		auto suffix = ui::SequenceName (std::span<const int> (seq).subspan (prefix.size ()));
		if (command->argument == ui::Argument::Letter)
		{
			if (!families.insert (command->action).second) continue;
			suffix = "a-z";
		}
		const auto label = suffix + "  " + std::string (i2p::i18n::tr (command->description));
		if (lines.empty () || DisplayWidth (lines.back ()) + DisplayWidth (label) + 4 > width) lines.emplace_back ();
		lines.back () += "   " + label;
	}
	const int shown = std::min (static_cast<int> (lines.size ()), std::max (1, m_Layout.screen.height / 3));
	for (int i = 0; i < shown; ++i)
	{
		const int row = m_Layout.screen.height - 2 - shown + 1 + i;
		m_Frame.Cover (row);
		Paint (row, 0, width, FitUtf8 (lines[static_cast<size_t> (i)], width), ThemeRole::Elevated);
	}
}

void App::DrawBrandPanel (int top, int side, int budget, bool full, bool statement)
{
	auto centered = [&] (int row, std::string_view text, ThemeRole role)
	{
		if (budget < 1) return;
		const auto fitted = TruncateUtf8 (text, budget, false);
		const int cells = DisplayWidth (fitted);
		const int offset = side + std::max (0, (budget - cells) / 2);
		Paint (row, offset, budget - (offset - side), fitted, role);
	};
	const auto logo = i2p::tui::branding::Logo (m_Prefs.ascii, !full);
	int row = top;
	std::size_t start = 0;
	while (start <= logo.size ())
	{
		const auto end = logo.find ('\n', start);
		const auto line = logo.substr (start, end == std::string_view::npos ? std::string_view::npos : end - start);
		const bool wordmark = line.find (i2p::tui::branding::ProductName) != std::string_view::npos;
		centered (row++, line, wordmark ? ThemeRole::Title : ThemeRole::Primary);
		if (end == std::string_view::npos) break;
		start = end + 1;
	}
	if (statement)
		centered (row, i2p::i18n::tr ("Private routing for the I2P network."), ThemeRole::Secondary);
}

void App::DrawAboutOverlay (int side, int budget, int width, int height)
{
	using i2p::i18n::tr;
	auto centered = [&] (int row, std::string_view text, ThemeRole role)
	{
		if (budget < 1) return;
		const auto fitted = TruncateUtf8 (text, budget, true);
		const int cells = DisplayWidth (fitted);
		const int offset = side + std::max (0, (budget - cells) / 2);
		Paint (row, offset, budget - (offset - side), fitted, role);
	};
	auto info = [&] (int row, std::string_view label, std::string_view value)
	{
		const int room = std::max (1, budget - 2);
		const std::string line = std::string (label) + "  " + std::string (value);
		Paint (row, side + 2, room, TruncateUtf8 (line, room, true), ThemeRole::Primary);
	};
	const std::string heading = " " + std::string (tr ("About OpenI2Pd"));
	Paint (1, side, budget, TruncateUtf8 (heading, budget, true), ThemeRole::Title);
	const bool full = width >= 58 && height >= 18;
	if (full)
	{
		const std::size_t logoRows = static_cast<std::size_t> (
			i2p::tui::branding::LineCount (i2p::tui::branding::Logo (m_Prefs.ascii, false)));
		DrawBrandPanel (2, side, budget, true, true);
		const int base = 2 + static_cast<int> (logoRows) + 1;
		info (base, tr ("Version"), VERSION);
		info (base + 1, tr ("License"), "BSD-3-Clause");
		info (base + 2, tr ("Project"), i2p::tui::branding::ProductName);
	}
	else if (height >= 9)
	{
		DrawBrandPanel (2, side, budget, false, true);
		info (4, tr ("Version"), VERSION);
		info (5, tr ("License"), "BSD-3-Clause");
		info (6, tr ("Project"), i2p::tui::branding::ProductName);
	}
	else
	{
		const std::string product = " " + std::string (i2p::tui::branding::ProductName) + " " + VERSION;
		Paint (2, side, budget, TruncateUtf8 (product, budget, true), ThemeRole::Primary);
		const std::string identity = "  BSD-3-Clause | " + std::string (i2p::tui::branding::ProductName);
		Paint (3, side, budget, TruncateUtf8 (identity, budget, true), ThemeRole::Secondary);
	}
	const int note = height - 2;
	if (note > 1)
	{
		const std::string footer = " " + std::string (tr ("Esc close"));
		centered (note, footer, ThemeRole::Secondary);
	}
}

void App::DrawOverlay ()
{
	using i2p::i18n::tr;
	const int width = m_Layout.screen.width, height = m_Layout.screen.height;
	m_ChoiceRow = m_ChoiceEnd = 0;
	if (Searching ())
	{
		DrawEditor (m_Command, m_Overlay == Overlay::Filter ? tr ("Filter") : m_ReverseSearch ? "?" : "/");
		return;
	}
	if (m_Overlay == Overlay::DescribeKey)
	{
		m_Frame.Cover (height - 2);
		Paint (height - 2, 0, width, tr ("Describe the next key"), ThemeRole::CommandMode);
		return;
	}
	for (int row = 1; row < height - 1; ++row) m_Frame.Cover (row);
	const int side = m_Prefs.compact ? 0 : std::max (0, (width - 100) / 2);
	const int budget = width - 2 * side;
	if (m_Overlay == Overlay::About)
	{
		m_ChoiceCount = 0;
		DrawAboutOverlay (side, budget, width, height);
		return;
	}
	const bool welcomeFull = m_Overlay == Overlay::Welcome && width >= 56 && height >= 20;
	const bool welcomeCompact = m_Overlay == Overlay::Welcome && !welcomeFull && width >= 40 && height >= 15;
	const int welcomeBrandRows = welcomeFull
		? i2p::tui::branding::LineCount (i2p::tui::branding::Logo (m_Prefs.ascii, false)) + 1
		: welcomeCompact ? 2 : 0;
	struct Entry
	{
		std::string name, help;
		bool enabled = true;
	};
	std::vector<Entry> entries;
	std::string heading;
	auto add = [&] (std::string_view label, std::string value = { }, bool enabled = true)
	{
		entries.push_back ({ std::string (tr (label)), std::move (value), enabled });
	};
	const bool commands = CommandEntry () || m_Overlay == Overlay::Reference;
	std::string note;
	if (commands)
	{
		heading = m_Overlay == Overlay::Palette ? tr ("Command palette") :
			m_Overlay == Overlay::Reference ? tr ("Command reference") : tr ("Enter a command");
		const auto matches = Suggestions ();
		for (const auto * command : matches)
		{
			const bool colon = m_Prefs.profile != ui::Profile::Emacs && !command->alias.empty ();
			const std::string name (colon ? command->alias : command->id);
			entries.push_back ({ name, std::string (tr (command->description)), CanUse (*command) });
		}
		if (m_Choice >= 0 && static_cast<size_t> (m_Choice) < matches.size ())
		{
			const auto & command = *matches[static_cast<size_t> (m_Choice)];
			note = std::string (command.id);
			if (!command.alias.empty () && command.alias != command.id) note += "   :" + std::string (command.alias);
			switch (command.argument)
			{
			case ui::Argument::OptionalProfile: note += " [default|vi|emacs]"; break;
			case ui::Argument::OptionalTheme: note += " [auto|dark|light|terminal|contrast|mono|compact]"; break;
			case ui::Argument::Locale: note += " [en|es|ru|zh-Hans]"; break;
			case ui::Argument::Topic: note += " [keybindings|vi|emacs|default]"; break;
			case ui::Argument::Option: note += "  [no]number|[no]relativenumber|[no]ignorecase|..."; break;
			case ui::Argument::Letter: note += "  a-z"; break;
			case ui::Argument::Text: note += "  \"...\""; break;
			case ui::Argument::Command: note += "  [<id>]"; break;
			default: break;
			}
			if (!CanUse (command)) note = "! " + std::string (tr ("Unavailable in this view or with the current connection"));
			else if (command.scope != ui::Scope::Local && command.scope != ui::Scope::Log) note += "   [IPC]";
			if (auto key = m_Prefs.keymap.Hint (Context (), command.action); !key.empty ()) note += "   " + key;
			else if (command.shortcut) note += "   \\ " + ui::KeyName (command.shortcut);
		}
		if (!m_CommandDiagnostic.empty ()) note = "! " + m_CommandDiagnostic;
	}
	else if (m_Overlay == Overlay::Preferences)
	{
		heading = tr ("Console preferences");
		add ("Keyboard profile", std::string (ui::ProfileIds[static_cast<size_t> (m_Prefs.profile)]));
		add ("Color theme", m_Prefs.theme);
		add ("Interface language", i2p::i18n::GetLanguageTag ());
		add ("Sequence timeout", std::to_string (m_Prefs.timeout.count ()) + " ms");
		constexpr std::array labels { "Mouse input", "Keyboard hints", "Show input mode", "Command palette",
			"Row numbers", "Relative row numbers", "Ignore case", "Compact layout", "Reduce motion", "Panel borders",
			"ASCII and English", "Start with the privacy screen" };
		static_assert (labels.size () == ui::Preferences::Flags.size ());
		for (size_t i = 0; i < labels.size (); ++i)
		{
			const auto flag = ui::Preferences::Flags[i].value;
			auto label = std::string (m_Prefs.*flag ? tr ("yes") : tr ("no"));
			if (flag == &ui::Preferences::mouse && m_Prefs.mouse && !m_MouseActive) label += " (!)";
			add (labels[i], label);
		}
		add ("Save", ":write", !m_Options.noPreferences);
		add ("Restore default shortcuts", ":defaults");
		add ("Router settings", ":settings");
		note = tr ("Console settings apply immediately. Save to keep them.");
	}
	else if (m_Overlay == Overlay::Bindings)
	{
		heading = std::string (tr ("Keyboard shortcuts")) + "   "
			+ std::string (ui::ProfileIds[static_cast<size_t> (m_HelpContext.profile)])
			+ "   " + std::string (tr (TAB_NAMES[static_cast<size_t> (m_HelpContext.view)]));
		for (const auto * item : m_Prefs.keymap.Bindings (m_HelpContext))
		{
			const auto * command = ui::Lookup (item->action);
			if (!command) continue;
			entries.push_back ({ ui::SequenceName (item->sequence), std::string (tr (command->description)), CanUse (*command) });
		}
		for (const auto & command : ui::Registry)
		{
			if (!command.shortcut || !command.Available (m_Tab, true, true, CursorInDetail ())) continue;
			entries.push_back ({ "\\ " + ui::KeyName (command.shortcut),
				std::string (tr (command.description)) + "   :" + std::string (command.alias), CanUse (command) });
		}
		note = tr ("Use :describe to search commands. F2 opens preferences.");
	}
	else if (m_Overlay == Overlay::Welcome)
	{
		heading = tr ("Getting started");
		add ("Interface language", ":language");
		add ("Console preferences", "F2");
		add ("Network settings", ":network", m_Connected);
		add ("Services", ":services");
		add ("Torrents", ":torrents");
		add ("Router settings", ":settings");
		add ("Keyboard shortcuts", "F1");
		add ("About OpenI2Pd", ":about");
		add ("Cancel", "Esc");
		note = std::string (tr ("I2P connects services through tunnels. The router runs separately from this console."))
			+ "  " + std::string (tr ("Esc close"));
	}
	else if (m_Overlay == Overlay::Messages)
	{
		heading = tr ("Recent notices");
		for (const auto & item : m_Notices)
			for (auto & line : WrapUtf8 (item, width - 5)) entries.push_back ({ std::move (line), { } });
	}
	else if (m_Overlay == Overlay::RouterInfo)
	{
		heading = tr ("Router information");
		auto field = [&] (std::string_view label, std::string_view key)
		{
			const auto & value = Field (key);
			if (value.empty ()) return add (label, std::string (tr ("Unknown")), false);
			for (auto & part : WrapUtf8 (SanitizeText (value), width / 2 - 3))
			{
				add (label, std::move (part));
				label = { };
			}
		};
		field ("Router identity", "router.hash");
		field ("Version", "router.version");
		field ("Net ID", "router.netid");
		field ("Capabilities", "router.caps");
		field ("Floodfill", "router.floodfill");
		field ("NTCP2", "transport.ntcp2");
		field ("SSU2", "transport.ssu2");
		field ("Routers", "netdb.routers");
		field ("LeaseSets", "netdb.leasesets");
		note = m_Connected ? tr ("Router information") : tr ("[stale]");
	}
	else
	{
		heading = m_Overlay == Overlay::Reset ? tr ("Restore default shortcuts") :
			m_Overlay == Overlay::Reload ? tr ("Reload console preferences") : tr ("Unsaved console preferences");
		add ("Cancel");
		if (m_Overlay == Overlay::Exit)
		{
			add ("Save and quit");
			add ("Quit without saving");
		}
		else if (m_Overlay == Overlay::Reset) add ("Restore default shortcuts");
		else add ("Discard changes and reload");
		note = tr ("The router keeps running.");
	}
	m_ChoiceCount = static_cast<int> (entries.size ());
	m_Choice = std::clamp (m_Choice, 0, std::max (0, m_ChoiceCount - 1));
	m_ChoiceRow = 2 + welcomeBrandRows;
	const auto page = std::max (1, height - (commands ? 5 : 4) - welcomeBrandRows);
	m_ChoiceTop = std::clamp (m_ChoiceTop, std::max (0, m_Choice - page + 1), m_Choice);
	m_ChoiceTop = std::min (m_ChoiceTop, std::max (0, m_ChoiceCount - page));
	m_ChoiceEnd = m_ChoiceRow + std::min (page, m_ChoiceCount - m_ChoiceTop);
	if (m_ChoiceCount) heading += "   " + std::to_string (m_Choice + 1) + "/" + std::to_string (m_ChoiceCount);
	Paint (1, side, budget, FitUtf8 (" " + heading, budget), ThemeRole::Title);
	if (welcomeFull) DrawBrandPanel (2, side, budget, true, true);
	else if (welcomeCompact) DrawBrandPanel (2, side, budget, false, true);
	if (!m_ChoiceCount) Paint (m_ChoiceRow, side + 2, budget - 2, tr ("No matching rows"), ThemeRole::SecondaryText);
	for (int y = m_ChoiceRow; y < m_ChoiceEnd; ++y)
	{
		const int index = m_ChoiceTop + y - m_ChoiceRow;
		const auto & entry = entries[static_cast<size_t> (index)];
		std::string line = index == m_Choice ? "> " : "  ";
		line += entry.enabled ? "  " : "- ";
		if (entry.help.empty ()) line += entry.name;
		else
		{
			const auto columns = std::min (m_Overlay == Overlay::Bindings ? 16 : 38, budget / 2 - 2);
			line += FitUtf8 (entry.name, columns) + " " + entry.help;
		}
		Paint (y, side, budget, FitUtf8 (line, budget), index == m_Choice ? ThemeRole::Selection :
			entry.enabled ? ThemeRole::Text : ThemeRole::Disabled);
	}
	if (!commands && !m_StatusMessage.empty () && (m_Overlay == Overlay::Preferences || m_Overlay == Overlay::Messages))
		note = (m_StatusError ? "! " : "> ") + m_StatusMessage;
	Paint (height - (commands ? 3 : 2), side, budget, note, note.starts_with ("!") ? ThemeRole::Error : ThemeRole::Secondary);
	if (commands) DrawEditor (m_Command, m_Prefs.profile == ui::Profile::Emacs ? "M-x" : ":");
}

void App::DrawTorrentContext (int width)
{
	std::string line = " " + std::string (i2p::i18n::tr ("Torrents")) + ": ";
	if (!m_Connected)
	{
		line += i2p::i18n::tr ("daemon disconnected, reconnecting");
	}
	else if (m_TorrentTunnels.empty ())
	{
		line += i2p::i18n::tr ("no torrent service tunnel");
	}
	else
	{
		auto tunnel = ActiveTunnel ();
		if (!m_TorrentDetails)
			line += ActionHint (ui::Action::Toggle) + " " + std::to_string (m_Marked.size ()) + "/16 | ";
		if (!m_TorrentDetails && m_ListPage.total > 16) line += ", / . " + m_ListPage.Range () + " | ";
		size_t position = 0;
		for (size_t i = 0; i < m_TorrentTunnels.size (); ++i)
			if (m_TorrentTunnels[i].index == m_TorrentTunnel) position = i;
		line += std::string (i2p::i18n::tr ("tunnel ")) + (tunnel ? tunnel->name : std::string ("?")) + " ["
			+ std::to_string (m_TorrentTunnel) + "] " + std::to_string (position + 1) + "/"
			+ std::to_string (m_TorrentTunnels.size ());
		line += " | " + std::string (i2p::i18n::tr ("sort ")) + std::string (i2p::i18n::tr (SortName (m_TorrentSort)))
			+ (m_TorrentSortDescending ? " " + std::string (i2p::i18n::tr ("desc"))
									   : " " + std::string (i2p::i18n::tr ("asc")));
		if (!m_TorrentFilter.empty ())
			line += " | " + std::string (i2p::i18n::tr ("filter ")) + TruncateUtf8 (m_TorrentFilter, 40);
		line += " | ";
		if (m_TorrentSessionLoaded)
			line += std::string (i2p::i18n::tr ("session down ")) + HumanBytes (m_TorrentSession.downloaded) + " "
				+ std::string (i2p::i18n::tr ("up")) + " " + HumanBytes (m_TorrentSession.uploaded) + " "
				+ std::string (i2p::i18n::tr ("active")) + " " + std::to_string (m_TorrentSession.active) + " "
				+ std::string (i2p::i18n::tr ("paused")) + " " + std::to_string (m_TorrentSession.paused);
		else
			line += i2p::i18n::tr ("session loading");
		if (m_TorrentSession.uploadSlots > 0)
			line += " | " + std::string (i2p::i18n::tr ("L slots")) + " "
				+ std::to_string (m_TorrentSession.activeUploadSlots) + "/"
				+ std::to_string (m_TorrentSession.uploadSlots);
		if (m_TorrentSessionLoaded)
			line += " | " + std::string (i2p::i18n::tr ("B Idle policy")) + " " + m_TorrentSession.demand;
		if (m_TorrentSession.fetchPhase == "reading")
		{
			line += i2p::i18n::tr (" | Fetching metainfo");
			if (m_TorrentSession.fetchBytes) line += " " + HumanBytes (m_TorrentSession.fetchBytes);
		}
		if (m_TorrentSession.fetchPhase == "ready") line += i2p::i18n::tr (" | w Confirm import");
		if (m_TorrentSession.fetchPhase == "failed") line += i2p::i18n::tr (" | Import failed");
		if (m_TorrentSession.creationJob)
		{
			line += " | " + std::string (i2p::i18n::tr ("Creation job "))
				+ std::to_string (m_TorrentSession.creationJob) + " "
				+ (m_TorrentSession.creationPending
						? std::string (i2p::i18n::tr ("working: "))
						: m_TorrentSession.creationSuccess ? std::string (i2p::i18n::tr ("complete: "))
														   : std::string (i2p::i18n::tr ("failed: ")));
			line += i2p::i18n::tr ("%s / %s | files %s / %s",
				HumanBytes (m_TorrentSession.creationBytesDone).c_str (),
				HumanBytes (m_TorrentSession.creationTotalBytes).c_str (),
				std::to_string (m_TorrentSession.creationFilesDone).c_str (),
				std::to_string (m_TorrentSession.creationTotalFiles).c_str ());
		}
		line += " | DHT ";
		if (!m_TorrentDhtLoaded)
			line += i2p::i18n::tr ("loading");
		else if (!m_TorrentDht.supported)
			line += i2p::i18n::tr ("unsupported");
		else
			line += std::to_string (m_TorrentDht.numNodes) + " " + ntr ("node", "nodes", m_TorrentDht.numNodes) + ", "
				+ std::to_string (m_TorrentDht.numBuckets) + " " + ntr ("bucket", "buckets", m_TorrentDht.numBuckets)
				+ ", " + std::to_string (m_TorrentDht.numTorrents) + " "
				+ ntr ("torrent", "torrents", m_TorrentDht.numTorrents);
	}
	PutLine (1, line, width, m_Theme.Attributes (ThemeRole::Title));
}

void App::DrawStatus (int top, int height, int width)
{
	int row = top;
	if (!m_StateLoaded)
	{
		if (m_Connected)
			PutLine (row, "  " + std::string (i2p::i18n::tr ("waiting for the first router state snapshot...")), width,
				m_Theme.Attributes (ThemeRole::Muted));
		else
		{
			PutLine (row++, "  " + std::string (i2p::i18n::tr (m_Connecting ? "Connecting" : "daemon is not connected")),
				width, m_Theme.Attributes (m_Connecting ? ThemeRole::Connecting : ThemeRole::Disconnected));
			if (row < top + height)
				PutLine (row, "  " + std::string (i2p::i18n::tr ("reconnecting automatically - see the footer for details")),
					width, m_Theme.Attributes (ThemeRole::Muted));
		}
		return;
	}
	const bool stale = !m_Connected && m_StateLoaded;
	if (stale)
		PutLine (row++, "  " + std::string (i2p::i18n::tr ("[stale]")) + "   "
				+ std::string (i2p::i18n::tr ("daemon is not connected")),
			width, m_Theme.Attributes (ThemeRole::Error));
	auto hasStatePrefix = [this] (std::string_view prefix)
	{
		for (const auto & entry : m_State)
			if (entry.first.starts_with (prefix) && !entry.second.empty ()) return true;
		return false;
	};
	auto publicationLine = [this] ()
	{
		return "acknowledged=" + Field ("publication.acknowledged") + " verified=" + Field ("publication.verified")
			+ " unavailable=" + Field ("publication.unavailable") + " timed_out=" + Field ("publication.timed_out")
			+ " resent=" + Field ("publication.resent") + " pending=" + Field ("publication.pending");
	};
	auto adminQueueLine = [this] ()
	{
		return "pending=" + Field ("admin.queue.pending") + "/" + Field ("admin.queue.capacity") + " busy="
			+ Field ("admin.queue.busy") + " running=" + Field ("admin.queue.running");
	};
	auto transportSelectionLine = [this] ()
	{
		return "ntcp2=" + Field ("transport.selection.ntcp2") + " ssu2=" + Field ("transport.selection.ssu2")
			+ " mesh=" + Field ("transport.selection.mesh") + " reused=" + Field ("transport.selection.reused")
			+ " capacity_fallback=" + Field ("transport.selection.capacity_fallback")
			+ " saturated=" + Field ("transport.selection.saturated");
	};
	// The Status page has more rows than a 24-line terminal. Scroll over
	// the fixed rows; the bandwidth history is only drawn on the first
	// page so a scrolled view never hides a status field behind it.

	if (m_ShowQueues && m_Prompt != PromptKind::Dashboard)
	{
		constexpr std::array titles {
			"Queue stalled",
			"Depth / limit / peak / rejected / age / wait / idle (ms) / drained",
			"Sessions / limit / refused / idle min–max (s) / idle closes",
			"Builds / limit / lag (ms) / deferred / diversity refusals",
			"Bootstrap / auto floodfill / health / HTTP accounts (U) / SAM / revision / rules (K/L)",
			"Auth / TLS / valid certificate / auth failures",
			"Datagram / RAW (B) / rejected options",
			"Peer test rounds without candidates (IPv4 / IPv6)",
			"Version masks (NTCP2 v4/v6, SSU2 v4/v6) · 15 min",
			"Attempts NTCP2 / SSU2 / mesh / reuse / fallback / refused",
			"Client builds · ms / samples / limit / reason",
			"Exploratory builds · ms / samples / limit / reason",
		};
		constexpr std::array names { "netDb", "Tunnel", "Build", "Log", "NTCP2", "Tunnel", "netDb", "SAM", "I2CP",
			"SAM", "SSU2", "NTCP2/SSU2", "NTCP2/SSU2", "Tunnel", "Tunnel" };
		constexpr std::array indices { 1, 1, 1, 1, 2, 3, 4, 5, 5, 6, 7, 8, 9, 10, 11 };
		static_assert (indices.size () == names.size ());
		const auto stalled = ToU64 (Field ("queue.stalled"));
		std::vector<std::string> lines;
		lines.reserve (48);
		auto put = [&] (const std::string & text) { lines.push_back (text); };
		if (ToU64 (Field ("memory.pressure")))
			put (std::string (i2p::i18n::tr ("Memory pressure")) + " " + Field ("memory.pressure") + "/3");
		const auto unresponsive = ToU64 (Field ("progress.stalled"));
		if (unresponsive)
		{
			std::string warning (i2p::i18n::tr ("Unresponsive services"));
			constexpr std::array services { "NTCP2/SSU2", "SAM", "I2CP", "netDb", "Tunnel", "Build", "Log" };
			for (size_t i = 0; i < services.size (); ++i)
				if (unresponsive & (uint64_t { 1 } << i)) warning += " " + std::string (services[i]);
			put (warning);
		}
		constexpr std::array reasons {
			"Path · No recent evidence",
			"Path · Family disabled",
			"Path · Offline",
			"Path · Restricted path",
			"Path · SSU2 not bound",
			"Path · Testing",
			"Path · Reachable",
			"Path · Firewalled",
			"Path · Firewalled after mapping failure",
			"Path · Firewalled despite mapping",
			"Path · Clock skew",
		};
		const auto causes = Split (Field ("connectivity"), '/');
		if (causes.size () == 2)
			for (size_t i = 0; i < causes.size (); ++i)
			{
				const auto code = ToU64 (std::string (causes[i]));
				put (std::string (i ? " IPv6 " : " IPv4 ")
					+ std::string (i2p::i18n::tr (reasons[code < reasons.size () ? code : 0])));
			}
		put (" SSU2 IPC " + Field ("network.udp") + " NTCP2 IPC " + Field ("network.tcp"));
		const auto net = Split (Field ("reachability"), '/');
		if (net.size () == 13)
		{
			put (" UPnP " + std::string (net[0]) + "/" + std::string (net[1]) + " " + std::string (net[2]) + "s");
			for (size_t i : { 3U, 8U })
			{
				const auto age = ToU64 (net[i + 3]);
				put (std::string (i == 3 ? " p IPv4 " : " P IPv6 ")
					+ Field (i == 3 ? "network.status4" : "network.status6") + " E" + std::string (net[i + 1])
					+ " PeerTest " + std::string (net[i + 2]) + " " + (age ? std::to_string (age - 1) + "s" : "-")
					+ " MTU " + std::string (net[i + 4]));
			}
		}
		put (std::string (i2p::i18n::tr ("Peak share in tenths (0 unknown)")) + " "
			+ std::string (i2p::i18n::tr ("Family / IPv4 / IPv6 / hops")) + " " + Field ("diversity"));
		const auto trend = Split (Field ("diversity.trend"), '/');
		if (trend.size () == 6)
		{
			put (std::string (i2p::i18n::tr ("Family / IPv4 / IPv6 · mean peak in tenths (0 unknown)")));
			put (std::string (i2p::i18n::tr ("5 min · previous -> current")) + " " + std::string (trend[0]) + "/"
				+ std::string (trend[1]) + "/" + std::string (trend[2]) + " -> " + std::string (trend[3]) + "/"
				+ std::string (trend[4]) + "/" + std::string (trend[5]));
		}
		const auto & hybrid = Field ("hybrid");
		if (hybrid.size () == 12 && hybrid.find_first_not_of ("CPDAM+.-") == std::string::npos)
		{
			put (std::string (i2p::i18n::tr ("ML-KEM 512/768/1024 · C build, P provider, D disabled")));
			put (std::string (i2p::i18n::tr ("A no address, M MTU, + advertised, . omitted, - N/A")));
			put (" NTCP2 IPv4 " + hybrid.substr (0, 3) + " IPv6 " + hybrid.substr (3, 3));
			put (" SSU2  IPv4 " + hybrid.substr (6, 3) + " IPv6 " + hybrid.substr (9));
		}
		for (size_t i = 0; i < names.size (); ++i)
		{
			if (!i || indices[i] != indices[i - 1]) put (" " + std::string (i2p::i18n::tr (titles[indices[i]])));
			const auto & fields = Field (i < 4 ? "queue." + std::to_string (i) : "metric." + std::to_string (i - 4));
			std::string text = "  " + std::string (names[i]) + "  " + (fields.empty () ? "-" : fields);
			if (i < 4 && (stalled & (uint64_t { 1 } << i))) text += " " + std::string (i2p::i18n::tr (titles[0]));
			put (text);
		}
		put (
			std::string (i2p::i18n::tr ("Dispatch · wait and run (count / p50 / p95 ms)")) + " " + Field ("latency.0"));
		put (std::string (i2p::i18n::tr ("RouterInfo save · wait and run (count / p50 / p95 ms)")) + " "
			+ Field ("latency.1"));
		put (std::string (i2p::i18n::tr ("Late closes · kept / replies / confirmed / refused / expired")) + " "
			+ Field ("ssu2.closed"));
		auto decisions = [&] (std::string_view title, std::string_view values)
		{
			const auto labels = Split (title, '/');
			const auto counts = Split (values, '/');
			if (labels.size () != 8 || counts.size () != 8) return;
			for (size_t i = 0; i < counts.size (); ++i) put (std::string (labels[i]) + "  " + std::string (counts[i]));
		};
		decisions (i2p::i18n::tr (
					   "Profile · absent / unreachable / duplicate / declined / unproven / ratio / timeout / accepted"),
			Field ("selection.0"));
		decisions (
			i2p::i18n::tr ("Hop · identity / blocklist / ban / policy / version / congestion / link / diversity"),
			Field ("selection.1"));
		decisions (
			i2p::i18n::tr ("Transport · offline / ineligible / bandwidth / queue / slow / quota / subnet / accepted"),
			Field ("selection.2"));
		if (hasStatePrefix ("publication."))
			put (std::string (i2p::i18n::tr ("Publication")) + "  " + publicationLine ());
		if (hasStatePrefix ("admin.queue."))
			put (std::string (i2p::i18n::tr ("Admin queue")) + "  " + adminQueueLine ());
		if (hasStatePrefix ("transport.selection."))
			put (std::string (i2p::i18n::tr ("Transport selection")) + "  " + transportSelectionLine ());
		std::vector<ui::Row> queues;
		for (auto & line : lines)
			queues.push_back ({ "queue/" + std::to_string (queues.size ()), std::move (line), { }, queues.size () });
		DrawTable (row, top + height - row, width, std::move (queues));
		return;
	}
	// Critical conditions never depend on the optional group list.
	const auto & signer = Field ("router.signer");
	std::string alarm;
	auto alert = [&] (std::string_view key)
	{
		if (!alarm.empty ()) alarm += " | ";
		alarm += i2p::i18n::tr (key);
	};
	if (signer == "2") alert ("Signing unavailable");
	if (ToU64 (Field ("progress.stalled"))) alert ("Unresponsive services");
	if (ToU64 (Field ("queue.stalled"))) alert ("Queue stalled");
	if (ToU64 (Field ("memory.pressure"))) alert ("Memory pressure");
	const auto alerts = alarm.empty () ? std::vector<std::string> { } : WrapUtf8 (alarm, width);
	const bool restart = i2p::util::SupervisedRestart::ValidGeneration (Field ("restart.generation"));
	const auto pinned = static_cast<size_t> (i2p::tui::Dashboard::PinnedAlerts (
		static_cast<int> (alerts.size ()), std::max (0, height - (stale ? 1 : 0)), restart));
	for (size_t i = 0; i < pinned; ++i) PutLine (row++, alerts[i], width, m_Theme.Attributes (ThemeRole::Error));
	if (row < top + height && restart)
		PutLine (row++,
			Field ("restart.pending") == "1" ? i2p::i18n::tr ("Restart pending | c cancel")
											 : i2p::i18n::tr ("Restart | x after drain | X now"),
			width);
	if (m_Prompt == PromptKind::Dashboard)
	{
		if (row < top + height)
			PutLine (row++, i2p::i18n::tr ("Dashboard order (RBPTLC). Omit groups to hide them."), width);
		constexpr std::array labels { "Router identity", "Bandwidth in / out", "Peers / connections",
			"Tunnels in / out / transit", "Daemon log level", "Local time" };
		for (size_t i = 0; i < labels.size () && row < top + height; ++i)
			PutLine (row++,
				std::string (1, i2p::tui::Dashboard::Defaults[i]) + "  " + std::string (i2p::i18n::tr (labels[i])),
				width);
		return;
	}
	std::vector<std::pair<std::string_view, std::string>> lines;
	auto show = [&] (std::string_view label, std::string_view value) { lines.emplace_back (label, value); };

	for (size_t i = pinned; i < alerts.size (); ++i) show ({ }, alerts[i]);
	if (signer == "1" || signer == "2")
	{
		show ("RouterInfo signer",
			signer == "1" ? i2p::i18n::tr ("Last signature verified") : i2p::i18n::tr ("Signing unavailable"));
		if (Field ("router.signer.ssu2") == "1") show ("SSU2 signing", i2p::i18n::tr ("Worker policy"));
		show ("Signature refusals", Field ("router.signer.rejects"));
	}
	show ("Network status (IPv4)",
		std::string (RouterStatusText (Field ("network.status4"))) + " "
			+ std::string (RouterErrorText (Field ("network.error4"))));
	show ("Network status (IPv6)",
		std::string (RouterStatusText (Field ("network.status6"))) + " "
			+ std::string (RouterErrorText (Field ("network.error6"))));
	show ("NAT / testing",
		std::string ("v4 ")
			+ std::string (Field ("network.testing4") == "1" ? i2p::i18n::tr ("testing") : i2p::i18n::tr ("ok"))
			+ ", v6 "
			+ std::string (Field ("network.testing6") == "1" ? i2p::i18n::tr ("testing") : i2p::i18n::tr ("ok")));
	const auto clock = i2p::tui::ClockReport::Parse (Field ("clock.synchronized"), Field ("clock.applied_ms"),
		Field ("clock.target_ms"), Field ("clock.consensus"), Field ("clock.consensus_age_s"));
	const bool clockSynced = clock.known && clock.synchronized;
	show ("Clock synchronization",
		!clock.known			 ? std::string (i2p::i18n::tr ("Unknown"))
			: clock.synchronized ? std::string (i2p::i18n::tr ("Synchronized"))
								 : std::string (i2p::i18n::tr ("Not synchronized")));
	show ("Clock offset applied / target (ms)",
		clockSynced ? std::to_string (clock.appliedMs) + " / " + std::to_string (clock.targetMs)
					: std::string (i2p::i18n::tr ("Unknown")));
	show ("Clock consensus age (s)",
		clockSynced && clock.consensus ? std::to_string (clock.consensusAgeSeconds)
									   : std::string (i2p::i18n::tr ("Unknown")));
	show ("NTCP2 / SSU2",
		std::string (Field ("transport.ntcp2") == "1" ? "NTCP2" : "-") + " / "
			+ (Field ("transport.ssu2") == "1" ? "SSU2" : "-"));
	show ("Transport online", Field ("transport.online") == "1" ? i2p::i18n::tr ("yes") : i2p::i18n::tr ("no"));
	if (hasStatePrefix ("publication.")) lines.emplace_back ("Publication", publicationLine ());
	if (hasStatePrefix ("admin.queue.")) lines.emplace_back ("Admin queue", adminQueueLine ());
	if (hasStatePrefix ("transport.selection."))
		lines.emplace_back ("Transport selection", transportSelectionLine ());
	// Surface platform/isolation markers and retained legacy core authority
	// as status facts only; they are not proof of sandbox installation or
	// worker liveness.
	if (!Field ("security.platform").empty ())
	{
		const auto & platform = Field ("security.platform");
		const auto & isolation = Field ("security.isolation");
		show (i2p::i18n::tr ("Platform"),
			platform == "Unknown" ? i2p::i18n::tr ("Unknown") : std::string_view (platform));
		show (i2p::i18n::tr ("Isolation"),
			isolation == "partial" ? i2p::i18n::tr ("partial") : i2p::i18n::tr ("monolithic"));
		std::string workers;
		auto addWorker = [&] (std::string_view key, std::string_view label)
		{
			if (Field (key) != "1") return;
			if (!workers.empty ()) workers += ", ";
			workers.append (label);
		};
		addWorker ("security.worker.log", i2p::i18n::tr ("log"));
		addWorker ("security.worker.artifacts", i2p::i18n::tr ("artifacts"));
		addWorker ("security.worker.router_storage", i2p::i18n::tr ("router-storage"));
		addWorker ("security.worker.signer", i2p::i18n::tr ("signer"));
		addWorker ("security.worker.reseed", i2p::i18n::tr ("reseed"));
		addWorker ("security.worker.network_udp", i2p::i18n::tr ("network-udp"));
		addWorker ("security.worker.network_tcp", i2p::i18n::tr ("network-tcp"));
		if (workers.empty ()) workers = std::string (i2p::i18n::tr ("none"));
		show (i2p::i18n::tr ("Active workers"), workers);
		show (i2p::i18n::tr ("Core network and writes"),
			Field ("security.core.network") == "1" && Field ("security.core.persistent_write") == "1"
				? i2p::i18n::tr ("yes")
				: i2p::i18n::tr ("no"));
	}
	for (char group : m_Prefs.dashboard.Order ())
	{
		switch (group)
		{
		case 'R':
			show ("Router identity", Field ("router.hash"));
			show ("Version / net ID",
				Field ("router.version") + " / " + Field ("router.netid") + " ("
					+ std::string (i2p::i18n::tr ("protocol")) + " " + Field ("protocol") + ")");
			show ("Uptime", HumanUptime (ToLong (Field ("router.uptime"))));
			show ("Capabilities", Field ("router.caps"));
			show ("Floodfill", Field ("router.floodfill") == "1" ? i2p::i18n::tr ("yes") : i2p::i18n::tr ("no"));
			break;
		case 'B':
			show ("Bandwidth in / out",
				HumanRate (ToU64 (Field ("bandwidth.in"))) + " / " + HumanRate (ToU64 (Field ("bandwidth.out"))));
			show ("Bandwidth 15s in / out",
				HumanRate (ToU64 (Field ("bandwidth.in15"))) + " / " + HumanRate (ToU64 (Field ("bandwidth.out15"))));
			show ("Transferred",
				HumanBytes (ToU64 (Field ("traffic.received"))) + " " + std::string (i2p::i18n::tr ("received")) + ", "
					+ HumanBytes (ToU64 (Field ("traffic.sent"))) + " " + std::string (i2p::i18n::tr ("sent")));
			show ("Transit bandwidth", HumanRate (ToU64 (Field ("bandwidth.transit"))));
			show ("Transit transferred", HumanBytes (ToU64 (Field ("traffic.transit"))));
			show ("Max bandwidth", HumanBytes (ToLong (Field ("router.bandwidth_limit")) * 1024) + "/s");
			break;
		case 'P':
			show ("Peers / connections", Field ("peers.count") + " / " + Field ("connections.count"));
			show ("Routers / floodfills", Field ("netdb.routers") + " / " + Field ("netdb.floodfills"));
			show ("LeaseSets", Field ("netdb.leasesets"));
			show ("Reseeding", Field ("netdb.reseeding") == "1" ? i2p::i18n::tr ("active") : i2p::i18n::tr ("idle"));
			break;
		case 'T':
			if (const auto & slots = Field ("storage.slots");
				!slots.empty () && slots.size () <= 8 && slots.find_first_not_of ("+-") == std::string::npos)
				show ("Storage slots (+ free)",
					std::to_string (std::count (slots.begin (), slots.end (), '+')) + "/"
						+ std::to_string (slots.size ()) + " " + slots);
			show ("Tunnels in / out / transit",
				Field ("tunnels.inbound") + " / " + Field ("tunnels.outbound") + " / " + Field ("tunnels.transit"));
			show ("Transit tunnels",
				Field ("router.accepts_tunnels") == "1" ? i2p::i18n::tr ("accepted (t to change)")
														: i2p::i18n::tr ("declined (t to change)"));
			show ("Tunnel creation success", Field ("tunnels.success") + "%");
			show ("Tunnel queues",
				Field ("tunnels.queue") + " " + std::string (i2p::i18n::tr ("data")) + " / "
					+ Field ("tunnels.build_queue") + " " + std::string (i2p::i18n::tr ("build")));
			break;
		case 'L':
			show ("Daemon log level", LogLevelText (m_DaemonLogLevel));
			show ("Log file status", Field ("log.file"));
			show ("Log queue drops", Field ("log.dropped"));
			if (!Field ("log.local.dropped").empty ()) show ("Total local log drops", Field ("log.local.dropped"));
			if (!Field ("storage.fixed.delegated").empty ())
				show ("Router files (4)",
					std::string (Field ("storage.fixed.delegated") == "1" ? i2p::i18n::tr ("Worker reads and writes")
																		  : i2p::i18n::tr ("Daemon reads and writes")));
			if (!Field ("storage.fixed.writer").empty ())
				show ("Storage callbacks (fixed / artifacts)",
					Field ("storage.fixed.writer") + " / " + Field ("storage.artifact.writer"));
			if (Field ("log.worker.slot") == "1" || Field ("log.worker.slot") == "2")
				show ("Last confirmed log slot", Field ("log.worker.slot"));
			if (!Field ("log.worker.dropped").empty ()) show ("Worker log drops", Field ("log.worker.dropped"));
			if (!Field ("log.worker.confirmed").empty ())
				show ("Log confirmed / unknown", Field ("log.worker.confirmed") + " / " + Field ("log.worker.unknown"));
			break;
		case 'C': show ("Local time", Timestamp (static_cast<long> (std::time (nullptr)))); break;
		}
	}
	const bool bandwidth = m_Prefs.dashboard.Order ().find ('B') != std::string::npos;
	// Never hide the selected metric or an alert behind the chart. The
	// same values remain in the table when the chart is suppressed.
	if (bandwidth && (!m_Prefs.reduceMotion || m_RatePeriod) && top + height - row >= 10)
		DrawRateHistory (row, top, height, width);
	const int columns = std::min (32, width / 2);
	std::vector<ui::Row> stats;
	stats.reserve (lines.size ());
	for (const auto & [label, value] : lines)
	{
		if (label.empty ())
			stats.push_back ({ "!" + value, value, { }, stats.size (), Style (ThemeRole::Error) });
		else
		{
			const auto localized = i2p::i18n::tr (label);
			stats.push_back ({ std::string (label), FitUtf8 (localized, columns) + " " + value,
				std::string (localized) + "  " + value, stats.size () });
		}
	}
	DrawTable (row, top + height - row, width, std::move (stats));
}

void App::DrawRateHistory (int & row, int top, int height, int width)
{
	if (width < 28 || row + 4 > top + height) return;
	static constexpr std::string_view ascii = " .-=+*#@";
	if (m_RatePeriod)
	{
		constexpr std::array periods { "15 s", "60 s", "300 s", "3600 s", "6 h", "24 h" };
		const bool delays = m_RatePeriod > 3 && m_RatePeriod <= 6;
		const auto period = m_RatePeriod > 3 ? m_RatePeriod - 3 : m_RatePeriod;
		PutLine (row++, " " + Shortcut (ui::Action::ShowHistory) + "  " + periods.at (period) + (delays ? "  ms" : "  B/s"), width);
		constexpr std::array keys { "in", "out", "transit", "rtt", "dbAge", "tunnelAge" };
		constexpr std::array labels { "in", "out", "transit", "Tunnel RTT", "netDb queue age", "Tunnel queue age" };
		for (size_t i = delays ? 3 : 0; i < (delays ? 6u : 3u); ++i)
		{
			std::istringstream input (Field ("rates." + std::to_string (period) + "." + keys[i]));
			std::vector<std::string> values;
			uint64_t peak = 1;
			for (std::string value; values.size () < 16 && std::getline (input, value, ',');)
			{
				if (value != "-") peak = std::max<uint64_t> (peak, ToU64 (value));
				values.push_back (value);
			}
			std::string line = "  ";
			static constexpr std::array blocks { " ", "\xE2\x96\x81", "\xE2\x96\x82", "\xE2\x96\x83", "\xE2\x96\x84",
				"\xE2\x96\x85", "\xE2\x96\x86", "\xE2\x96\x87" };
			for (const auto & value : values)
			{
				const auto rate = ToU64 (value);
				const auto index = static_cast<size_t> (7.0 * static_cast<double> (rate) / static_cast<double> (peak));
				const auto cell = rate ? std::clamp<size_t> (index, 1, 7) : 0;
				if (value == "-") line += "-";
				else if (m_Prefs.ascii) line += ascii[cell];
				else line += blocks[cell];
			}
			line += " " + std::string (i2p::i18n::tr (labels[i])) + " ";
			if (!values.empty () && values.back () != "-")
				line += delays ? std::to_string (ToU64 (values.back ())) + " ms" : HumanRate (ToU64 (values.back ()));
			else
				line += "-";
			PutLine (row++, line, width);
		}
		return;
	}
	if (m_InHistory.empty ()) return;
	PutLine (row++, "", width);
	PutLine (row++, " " + std::string (i2p::i18n::tr ("Bandwidth history (15-second samples)")), width,
		m_Theme.Attributes (ThemeRole::Muted));
	static constexpr std::array<const char *, 8> blocks = { " ", "\xE2\x96\x81", "\xE2\x96\x82", "\xE2\x96\x83",
		"\xE2\x96\x84", "\xE2\x96\x85", "\xE2\x96\x86", "\xE2\x96\x87" };
	uint32_t maximum = 1;
	for (auto value : m_InHistory) maximum = std::max (maximum, value);
	for (auto value : m_OutHistory) maximum = std::max (maximum, value);
	auto draw = [&] (std::string_view label, const std::deque<uint32_t> & history, ThemeRole role)
	{
		const std::string prefix = "  " + std::string (i2p::i18n::tr (label)) + " ";
		const int available = std::max (0, width - DisplayWidth (prefix));
		if (available <= 0) return;
		const size_t start = history.size () > static_cast<size_t> (available) ? history.size () - available : 0;
		std::string line = prefix;
		for (size_t i = start; i < history.size (); ++i)
		{
			const uint64_t scaled = static_cast<uint64_t> (history[i]) * 7 / maximum;
			const size_t index = history[i] ? static_cast<size_t> (std::max<uint64_t> (1, scaled)) : 0;
			if (m_Prefs.ascii) line += ascii[index];
			else line.append (blocks[std::min (index, blocks.size () - 1)]);
		}
		PutLine (row++, line, width, m_Theme.Attributes (role));
	};
	draw ("in ", m_InHistory, ThemeRole::TorrentDownload);
	draw ("out", m_OutHistory, ThemeRole::TorrentUpload);
}

void App::DrawPeerRows (int first, int height, int width, const std::vector<PeerRow> & peers)
{
	using i2p::i18n::tr;
	const int gutter = Gutter (peers.size ());
	const bool extra = width - gutter >= 73;
	const int name = std::clamp (width - gutter - (extra ? 43 : 24), 10, 46);
	const int transports = std::min (21, width - name - gutter - 7);
	auto format = [&] (std::string_view peer, std::string_view sessions, std::string_view types,
					 std::string_view attempts, std::string_view high)
	{
		std::string line = FitUtf8 (peer, name) + " " + FitUtf8 (sessions, 5, true) + " " + FitUtf8 (types, transports);
		if (extra) line += " " + FitUtf8 (attempts, 9, true) + " " + std::string (high);
		return line;
	};
	std::vector<ui::Row> rows;
	rows.reserve (peers.size ());
	for (const auto & peer : peers)
	{
		const auto sessions = std::to_string (peer.sessions);
		const auto attempts = std::to_string (peer.attempts);
		const auto high = peer.highBandwidth ? tr ("yes") : tr ("no");
		auto detail = peer.hash + "   " + peer.transportNames + "   " + std::string (tr ("Sess")) + " " + sessions
			+ "   " + std::string (tr ("Attempts")) + " " + attempts + "   " + std::string (tr ("High")) + " " + std::string (high);
		rows.push_back ({ peer.hash, format (peer.hash, sessions, peer.transportNames, attempts, high),
			std::move (detail), rows.size () });
	}
	if (height > 1)
	{
		Paint (first++, m_Origin + gutter, width - gutter,
			format (tr ("Peer"), tr ("Sess"), tr ("Transports"), tr ("Attempts"), tr ("High")), ThemeRole::Primary);
		--height;
	}
	DrawTable (first, height, width, std::move (rows));
}

void App::DrawPeers (int top, int height, int width)
{
	std::string title = "  ";
	if (m_PeersTruncated) title += std::string (i2p::i18n::tr ("(truncated)")) + " ";
	title += std::string (i2p::i18n::tr ("Known peers: ")) + std::to_string (m_Peers.size ());
	if (m_PeersTotal > m_Peers.size ())
		title += " " + std::string (i2p::i18n::tr ("of ")) + std::to_string (m_PeersTotal);
	title += " " + std::string (i2p::i18n::tr ("(bounded snapshot, Up/Down scroll)"));
	if (!m_Connected) title += " " + std::string (i2p::i18n::tr ("[stale]"));
	PutLine (top, title, width, Style (ThemeRole::Primary));
	if (m_Peers.empty ())
		return PutLine (top + 1, m_PeersLoaded ? i2p::i18n::tr ("no known peers")
			: i2p::i18n::tr ("waiting for the first peer snapshot"), width, Style (ThemeRole::Muted));
	DrawPeerRows (top + 1, height - 1, width, m_Peers);
}

void App::DrawConnections (int top, int height, int width)
{
	std::string title = "  ";
	if (m_ConnectionsTruncated) title += std::string (i2p::i18n::tr ("(truncated)")) + " ";
	title += std::string (i2p::i18n::tr ("Active transport connections: "))
		+ std::to_string (m_Connections.size ());
	if (m_ConnectionsTotal > m_Connections.size ())
		title += " " + std::string (i2p::i18n::tr ("of ")) + std::to_string (m_ConnectionsTotal);
	if (!m_Connected) title = "  " + std::string (i2p::i18n::tr ("Active transport connections: daemon disconnected"));
	PutLine (top, title, width, Style (ThemeRole::Primary));
	if (m_Connections.empty ())
		return PutLine (top + 1, m_Connected ? i2p::i18n::tr ("no established transport connections")
			: i2p::i18n::tr ("waiting for daemon"), width, Style (ThemeRole::Muted));
	DrawPeerRows (top + 1, height - 1, width, m_Connections);
}

void App::DrawTunnels (int top, int height, int width)
{
	using i2p::i18n::tr;
	std::string title = "  ";
	if (m_TunnelsTruncated) title += std::string (tr ("(truncated)")) + " ";
	title += std::string (tr ("Tunnels: in ")) + Field ("tunnels.inbound") + ", " + std::string (tr ("out")) + " "
		+ Field ("tunnels.outbound") + ", " + std::string (tr ("transit")) + " " + Field ("tunnels.transit") + ", "
		+ std::string (tr ("success")) + " " + Field ("tunnels.success") + "%";
	if (!m_Connected) title += " " + std::string (tr ("[stale]"));
	PutLine (top, title, width, Style (ThemeRole::Primary));
	if (m_Tunnels.empty ())
		return PutLine (top + 1, m_TunnelsLoaded ? tr ("no tunnels") : tr ("waiting for the first tunnel snapshot"),
			width, Style (ThemeRole::Muted));
	const int gutter = Gutter (m_Tunnels.size ());
	const int state = std::clamp (width - gutter - 28, 8, 18);
	const bool time = width - gutter >= 58;
	int row = top + 1;
	auto format = [&] (std::string_view id, std::string_view direction, std::string_view status,
		std::string_view hops, std::string_view created)
	{
		auto line = FitUtf8 (id, 11) + FitUtf8 (direction, 10) + FitUtf8 (status, state) + FitUtf8 (hops, 5, true);
		if (time) line += "  " + std::string (created);
		return line;
	};
	if (height > 2)
		Paint (row++, m_Origin + gutter, width - gutter,
			format (tr ("Tunnel ID"), tr ("Direction"), tr ("State"), tr ("Hops"), tr ("Created")), ThemeRole::Primary);
	std::vector<ui::Row> rows;
	rows.reserve (m_Tunnels.size ());
	for (const auto & tunnel : m_Tunnels)
	{
		const auto direction = TunnelDirectionText (tunnel.direction);
		const auto status = TunnelStateText (tunnel.state);
		const auto created = Timestamp (ToLong (tunnel.created));
		auto line = format (tunnel.id, direction, status, tunnel.hops, created);
		auto detail = tunnel.id + "   " + std::string (direction) + "   " + std::string (status) + "   "
			+ std::string (tr ("Hops")) + " " + tunnel.hops + "   " + created;
		ThemeRole role = ThemeRole::Muted;
		if (tunnel.state == "established") role = ThemeRole::Success;
		else if (tunnel.state == "failed" || tunnel.state == "build-failed" || tunnel.state == "test-failed") role = ThemeRole::Error;
		else if (tunnel.state == "pending" || tunnel.state == "build-reply" || tunnel.state == "expiring") role = ThemeRole::Warning;
		rows.push_back ({ tunnel.direction + "/" + tunnel.id + "/" + tunnel.created, std::move (line),
			std::move (detail), rows.size (), Style (role) });
	}
	DrawTable (row, top + height - row, width, std::move (rows));
}

bool App::NetDbOverviewVisible () const
{
	return !m_ShowTrust && !m_DirectorySignature && !m_DirectoryCrypto && m_DirectoryFilter == "all";
}

void App::DrawNetDb (int top, int height, int width)
{
	int row = top;
	if (m_Prompt == PromptKind::ConfirmExportReseed)
	{
		for (const auto & line :
			WrapUtf8 (i2p::i18n::tr ("Unsigned ZIP reveals 50 cached peers. Sharing it may link you to them."), width))
			if (row < top + height) PutLine (row++, line, width);
		if (row < top + height) PutLine (row, "i2preseed.zip", width);
		return;
	}
	if (!m_Connected && row < top + height)
		PutLine (row++, "  " + std::string (i2p::i18n::tr ("netDb snapshot is stale: daemon disconnected")), width,
			m_Theme.Attributes (ThemeRole::Warning));
	auto value = [this] (std::string_view name)
	{
		auto it = m_NetDb.find (std::string (name));
		if (it != m_NetDb.end ()) return it->second;
		return Field (name);
	};
	struct PageLine
	{
		std::string text;
		int attributes = 0;
	};
	std::vector<ui::Row> directory;
	auto renderPage = [&] (const std::vector<PageLine> & lines)
	{
		for (const auto & line : lines)
			directory.push_back ({ "overview/" + std::to_string (directory.size ()), line.text, { }, directory.size (), line.attributes });
		if (m_ShowTrust) DrawTable (row, top + height - row, width, std::move (directory));
	};
	if (m_ShowTrust)
	{
		std::vector<PageLine> lines;
		auto field = [&] (const std::string & key) { return MapValue (m_Trust, key); };
		auto show = [&] (std::string_view label, std::string text)
		{ lines.push_back ({ "  " + FitUtf8 (i2p::i18n::tr (label), 26) + std::move (text), 0 }); };
		auto line = [&] (std::string text) { lines.push_back ({ "  " + std::move (text), 0 }); };
		if (m_ShowAccess)
		{
			line (std::string (i2p::i18n::tr ("K back | [ ] select | I import | X revoke")));
			const auto count = ToU64 (field ("count"));
			if (m_AccessIndex < count)
			{
				const auto prefix = "key." + std::to_string (m_AccessIndex);
				line (std::to_string (m_AccessIndex + 1) + "/" + std::to_string (count) + "  "
					+ field (prefix + ".alias") + "  " + field (prefix + ".type"));
				show ("Expires (Unix time)", field (prefix + ".expires"));
			}
			else
				line ("0");
			renderPage (lines);
			return;
		}
		line (std::string (i2p::i18n::tr ("Trust at load time | t back | [ ] page")));
		line (std::string (i2p::i18n::tr ("K encrypted destinations")));
		const auto membership = field ("membership");
		if (membership == "-" || i2p::data::IsLocalFamilyName (membership)) show ("Family | J change", membership);
		// The daemon omits savedMembership when no saved value exists;
		// treat absence as the dash used by the save/remove dialog.
		auto saved = field ("savedMembership");
		if (saved.empty ()) saved = "-";
		if (saved == "-" || i2p::data::IsLocalFamilyName (saved)) show ("Next start | Y save", std::move (saved));
		line (std::string (i2p::i18n::tr ("Loaded / rejected / revoked / date or digest alerts")));
		for (const std::string purpose : { "family", "reseed" })
		{
			std::string counts = field (purpose + ".loaded") + " / " + field (purpose + ".rejected") + " / "
				+ field (purpose + ".revoked") + " / " + field (purpose + ".warnings");
			if (field (purpose + ".attempted") != "1")
				counts = std::string (i2p::i18n::tr ("not loaded"));
			else if (field (purpose + ".complete") != "1")
				counts += " " + std::string (i2p::i18n::tr ("load failed"));
			show (purpose == "family" ? "Family certificates" : "Reseed certificates", counts);
		}
		line ("SHA-256 " + std::to_string (m_TrustOffset) + "/" + field ("total"));
		for (size_t i = 0; i < 6 && i < ToU64 (field ("count")); ++i)
		{
			const auto prefix = "anchor." + std::to_string (i);
			const auto validity = field (prefix + ".window");
			const auto label = field (prefix + ".purpose") == "family" ? i2p::i18n::tr ("Family certificates")
																	   : i2p::i18n::tr ("Reseed certificates");
			show (label,
				std::string (validity == "valid" ? i2p::i18n::tr ("current")
						: validity == "soon"	 ? i2p::i18n::tr ("expires within 30 days")
												 : i2p::i18n::tr ("outside validity window")));
			const auto hash = field (prefix + ".sha256");
			line (hash.empty () ? std::string (i2p::i18n::tr ("unknown")) : hash);
		}
		renderPage (lines);
		return;
	}
	// Timestamps are milliseconds since the epoch in the protocol; the
	// view shows them through the same age formatter the rest of the panel
	// uses.
	auto millis = [] (std::string_view text)
	{
		if (text.empty ()) return std::string ();
		return TimestampAged (ToU64 (text) / 1000);
	};
	if (NetDbOverviewVisible ())
	{
		std::vector<PageLine> lines;
		auto show = [&] (std::string_view label, std::string text)
		{ lines.push_back ({ "  " + FitUtf8 (i2p::i18n::tr (label), 26) + std::move (text), 0 }); };
		auto hint
			= [&] (std::string text) { lines.push_back ({ std::move (text), m_Theme.Attributes (ThemeRole::Muted) }); };
		auto line = [&] (std::string text) { lines.push_back ({ "  " + std::move (text), 0 }); };
		if (!m_BanProgress.empty ()) show ("Ban retirement", m_BanProgress);
		show ("Routers", value ("netdb.routers"));
		show ("Floodfills", value ("netdb.floodfills"));
		show ("LeaseSets", value ("netdb.leasesets"));
		show ("Reseeding",
			value ("netdb.reseeding") == "1" ? std::string (i2p::i18n::tr ("active"))
											 : std::string (i2p::i18n::tr ("idle")));
		const bool verifier = value ("netdb.reseed.verifier") == "1";
		if (verifier || value ("netdb.reseed.local") == "1")
			show (verifier ? "SU3 verifier" : "Local SU3",
				value ("netdb.reseed.imported") + " / " + value ("netdb.reseed.skipped") + " "
					+ std::string (i2p::i18n::tr ("imported / stale")));
		const auto phase = value ("netdb.reseed.phase");
		show ("Reseed phase",
			(phase.empty () ? std::string (i2p::i18n::tr ("unknown")) : phase)
				+ (i2p::tui::TunnelTicket (value ("netdb.reseed.request"))
						? "  " + std::string (i2p::i18n::tr ("X cancel reseed"))
						: ""));
		show ("Reseed enabled",
			std::string (
				value ("netdb.reseed.enabled") == "0" ? i2p::i18n::tr ("disabled") : i2p::i18n::tr ("enabled")));
		show ("Reseed attempts",
			value ("netdb.reseed.attempts") + " (" + value ("netdb.reseed.succeeded") + " "
				+ std::string (i2p::i18n::tr ("succeeded")) + ")");
		show ("Last reseed attempt", millis (value ("netdb.reseed.last_attempt_ms")));
		show ("Last reseed success", millis (value ("netdb.reseed.last_success_ms")));
		const auto reseedError = value ("netdb.reseed.last_error");
		show ("Reseed last error", reseedError.empty () ? std::string (i2p::i18n::tr ("none")) : reseedError);
		std::string floodfillMode = value ("router.floodfill") == "1"
			? std::string (i2p::i18n::tr ("enabled"))
			: std::string (i2p::i18n::tr ("disabled"));
		show ("Floodfill mode", floodfillMode);
		if (!value ("router.automatic_floodfill").empty ())
			line (std::string (i2p::i18n::tr ("Automatic floodfill")) + "  "
				+ std::string (value ("router.automatic_floodfill")));
		if (!value ("router.floodfill_health").empty ())
			line (std::string (i2p::i18n::tr ("Floodfill health")) + "  "
				+ std::string (value ("router.floodfill_health")));
		show ("Hidden mode",
			value ("router.hidden") == "1" ? std::string (i2p::i18n::tr ("enabled"))
										   : std::string (i2p::i18n::tr ("disabled")));
		show ("Family",
			value ("router.family").empty () ? std::string (i2p::i18n::tr ("none")) : value ("router.family"));
		if (!value ("netdb.router_age.sampled").empty ())
		{
			line (std::string (i2p::i18n::tr ("Router age")) + "  sampled="
				+ std::string (value ("netdb.router_age.sampled")) + " expired="
				+ std::string (value ("netdb.router_age.expired")) + " refresh_due="
				+ std::string (value ("netdb.router_age.refresh_due")) + " oldest="
				+ millis (value ("netdb.router_age.oldest_ms")));
			line (std::string (i2p::i18n::tr ("Router age rejects")) + "  capacity="
				+ std::string (value ("netdb.router_age.rejected_capacity")) + " pressure="
				+ std::string (value ("netdb.router_age.rejected_pressure")) + " random="
				+ std::string (value ("netdb.router_age.rejected_random")) + " skipped="
				+ std::string (value ("netdb.router_age.refresh_skipped")));
			line (std::string (i2p::i18n::tr ("Router age lookups")) + "  history="
				+ std::string (value ("netdb.router_age.lookup_history")) + " suppressed="
				+ std::string (value ("netdb.router_age.lookup_suppressed")) + " evictions="
				+ std::string (value ("netdb.router_age.pressure_evictions")));
		}
		if (!value ("netdb.leaseset_cache.depth").empty ())
			line (std::string (i2p::i18n::tr ("LeaseSet cache")) + "  depth="
				+ std::string (value ("netdb.leaseset_cache.depth")) + "/"
				+ std::string (value ("netdb.leaseset_cache.capacity")) + " evictions="
				+ std::string (value ("netdb.leaseset_cache.evictions")) + " expired="
				+ std::string (value ("netdb.leaseset_cache.expired")));
		show ("Peers / connections", value ("peers.count") + " / " + value ("connections.count"));
		show ("Tunnel build queue", value ("tunnels.build_queue"));
		if (!value ("publication.acknowledged").empty ())
			line (std::string (i2p::i18n::tr ("Publication")) + "  acknowledged="
				+ std::string (value ("publication.acknowledged")) + " verified="
				+ std::string (value ("publication.verified")) + " unavailable="
				+ std::string (value ("publication.unavailable")) + " timed_out="
				+ std::string (value ("publication.timed_out")) + " resent="
				+ std::string (value ("publication.resent")) + " pending="
				+ std::string (value ("publication.pending")));
		if (!value ("admin.queue.pending").empty ())
			line (std::string (i2p::i18n::tr ("Admin queue")) + "  pending="
				+ std::string (value ("admin.queue.pending")) + "/"
				+ std::string (value ("admin.queue.capacity")) + " busy="
				+ std::string (value ("admin.queue.busy")) + " running="
				+ std::string (value ("admin.queue.running")));
		if (!value ("transport.selection.ntcp2").empty ())
			line (std::string (i2p::i18n::tr ("Transport selection")) + "  ntcp2="
				+ std::string (value ("transport.selection.ntcp2")) + " ssu2="
				+ std::string (value ("transport.selection.ssu2")) + " mesh="
				+ std::string (value ("transport.selection.mesh")) + " reused="
				+ std::string (value ("transport.selection.reused")) + " capacity_fallback="
				+ std::string (value ("transport.selection.capacity_fallback")) + " saturated="
				+ std::string (value ("transport.selection.saturated")));
		const int v4Ranges = static_cast<int> (std::min<int64_t> (ToLong (value ("blocklist.ipv4")), 1000000));
		const int v6Addresses = static_cast<int> (std::min<int64_t> (ToLong (value ("blocklist.ipv6")), 1000000));
		show ("Blocklist IPv4/CIDR", value ("blocklist.ipv4") + " " + ntr ("range", "ranges", v4Ranges));
		show ("Blocklist IPv6", value ("blocklist.ipv6") + " " + ntr ("address", "addresses", v6Addresses));
		show ("Blocklist router hashes", value ("blocklist.hashes"));
		if (!value ("blocklist.regions").empty ()) show ("Regional prefixes", value ("blocklist.regions"));
		show ("Banned routers",
			value ("blocklist.runtime")
				+ (value ("blocklist.loaded") == "1"
						? ""
						: std::string (" ") + std::string (i2p::i18n::tr ("(blocklist not loaded)"))));
		if (m_BlocklistLoaded)
		{
			for (const auto & hash : m_Blocklist) show ("Hash", hash);
		}
		if (m_SybilLoaded)
		{
			show ("Sybil analysis", m_SybilState);
			size_t shown = 0;
			for (const auto & sybilRow : m_SybilRows)
			{
				if (shown++ >= 8) break;
				lines.push_back ({ "  " + SanitizeText (sybilRow), 0 });
			}
		}
		hint ("  " + std::string (i2p::i18n::tr ("e reseed now, b/u ban or unban a router hash")));
		hint ("  " + std::string (i2p::i18n::tr ("y/Y run Sybil analysis (ALL includes all routers)")));
		hint ("  " + std::string (i2p::i18n::tr ("Z export unsigned reseed ZIP")));
		renderPage (lines);
	}
	const bool routers = m_NetDbView == NetDbView::Routers;
	const size_t count = routers ? m_NetDbRouters.size () : m_NetDbLeaseSets.size ();
	std::string title = routers ? "  " + std::string (i2p::i18n::tr ("Router directory ("))
								: "  " + std::string (i2p::i18n::tr ("LeaseSet directory ("));
	title += std::to_string (m_DirectoryOffset + count) + "/" + std::to_string (m_DirectoryTotal)
		+ (m_DirectoryPartial ? "+) " : ") ") + "[ ] f=" + m_DirectoryFilter + " | "
		+ std::string (i2p::i18n::tr ("n switches view"));
	PutLine (row++, title, width, m_Theme.Attributes (ThemeRole::Primary));
	if (routers && row + 1 < top + height)
	{
		const auto hint = std::string (i2p::i18n::tr ("[,] signature")) + " "
			+ std::string (i2p::tui::RouterFilter::signatures[m_DirectorySignature]) + "  "
			+ std::string (i2p::i18n::tr ("[.] encryption")) + " "
			+ std::string (i2p::tui::RouterFilter::encryption[m_DirectoryCrypto]);
		PutLine (row++, hint, width, m_Theme.Attributes (ThemeRole::Muted));
	}
	if (row >= top + height) return;
	const bool loaded = routers ? m_NetDbRoutersLoaded : m_NetDbLeaseSetsLoaded;
	if (!loaded)
	{
		directory.push_back ({ "loading", std::string (i2p::i18n::tr ("loading directory...")), { }, 0, Style (ThemeRole::Muted) });
		DrawTable (row, top + height - row, width, std::move (directory));
		return;
	}
	if (!count)
	{
		directory.push_back ({ "empty", std::string (routers ? i2p::i18n::tr ("no router records")
			: i2p::i18n::tr ("no LeaseSet records")), { }, 0, Style (ThemeRole::Muted) });
		DrawTable (row, top + height - row, width, std::move (directory));
		return;
	}

	// Keep the overview and directory in one scroll domain. The first
	// page must not hide the directory when the overview fills the screen.
	const int columns = std::clamp (width - 51, 10, 46);
	if (routers)
	{
		std::string header = FitUtf8 ("S/E", 6) + FitUtf8 (i2p::i18n::tr ("Hash"), columns)
			+ FitUtf8 (i2p::i18n::tr ("Ver"), 5, true) + FitUtf8 (i2p::i18n::tr ("Caps#"), 5, true)
			+ " F V4 V6 " + FitUtf8 (i2p::i18n::tr ("Updated"), 12) + FitUtf8 (i2p::i18n::tr ("Reach"), 6);
		directory.push_back ({ "routers", std::move (header), { }, 0, Style (ThemeRole::Primary) });
		for (const auto & router : m_NetDbRouters)
		{
			std::string info = FitUtf8 (std::to_string (router.version), 5, true)
				+ FitUtf8 (std::to_string (router.caps), 5, true) + (router.floodfill ? " F " : " - ")
				+ (router.v4 ? "Y  " : "-  ") + (router.v6 ? "Y  " : "-  ")
				+ FitUtf8 (TimestampAged (router.timestamp), 12)
				+ FitUtf8 (router.reachable ? i2p::i18n::tr ("yes") : i2p::i18n::tr ("no"), 6) + " " + router.profile;
			directory.push_back ({ "router/" + router.hash, FitUtf8 (router.types, 6) + FitUtf8 (router.hash, columns) + info,
				router.hash + "   " + router.types + "   " + info, directory.size () });
		}
	}
	else
	{
		auto header = FitUtf8 (i2p::i18n::tr ("Hash"), columns) + FitUtf8 (i2p::i18n::tr ("Store"), 6, true)
			+ FitUtf8 (i2p::i18n::tr ("Enc"), 5, true) + FitUtf8 (i2p::i18n::tr ("Expires"), 12) + " "
			+ FitUtf8 (i2p::i18n::tr ("Earliest"), 12) + " " + FitUtf8 (i2p::i18n::tr ("State"), 8);
		directory.push_back ({ "leasesets", std::move (header), { }, 0, Style (ThemeRole::Primary) });
		for (const auto & leaseSet : m_NetDbLeaseSets)
		{
			const auto state = leaseSet.expired ? i2p::i18n::tr ("expired") :
				leaseSet.valid ? i2p::i18n::tr ("valid") : i2p::i18n::tr ("invalid");
			auto info = FitUtf8 (std::to_string (leaseSet.storeType), 6, true)
				+ FitUtf8 (std::to_string (leaseSet.encryptionType), 5, true)
				+ FitUtf8 (TimestampAged (leaseSet.expiration / 1000), 12) + " "
				+ FitUtf8 (TimestampAged (leaseSet.earliestLease / 1000), 12) + " " + std::string (state);
			directory.push_back ({ "leaseset/" + leaseSet.hash, FitUtf8 (leaseSet.hash, columns) + info,
				leaseSet.hash + "  " + info, directory.size (), leaseSet.expired ? Style (ThemeRole::Warning) : 0 });
		}
	}
	DrawTable (row, top + height - row, width, std::move (directory));
}

void App::DrawConfig (int top, int height, int width)
{
	if (m_Prompt == PromptKind::ConfigValue)
	{
		const auto lines = WrapUtf8 (m_ConfigPreview, width);
		if (static_cast<int> (lines.size ()) > height)
			PutLine (top, i2p::i18n::tr ("Terminal too small"), width);
		else
			for (size_t i = 0; i < lines.size (); ++i) PutLine (top + static_cast<int> (i), lines[i], width);
		return;
	}
	int row = top;
	const bool anyLive = std::any_of (
		m_Config.begin (), m_Config.end (), [] (const ConfigOptionRow & option) { return option.Live (); });
	std::string title = "  " + std::string (i2p::i18n::tr ("Router configuration ("));
	title += !m_ConfigReadOnly || anyLive ? std::string (i2p::i18n::tr ("snapshot"))
										  : std::string (i2p::i18n::tr ("read-only"));
	if (m_ConfigSchema > 0) title += ", " + std::string (i2p::i18n::tr ("schema ")) + std::to_string (m_ConfigSchema);
	title += ")";
	if (!m_Connected) title += " " + std::string (i2p::i18n::tr ("[stale]"));
	PutLine (row++, title, width, m_Theme.Attributes (ThemeRole::Primary));

	if (!m_ConfigLoaded)
	{
		PutLine (row, "  " + std::string (i2p::i18n::tr ("loading configuration snapshot...")), width);
		return;
	}
	if (m_Config.empty ())
	{
		PutLine (row, "  " + std::string (i2p::i18n::tr ("no allowlisted configuration options reported")), width);
		return;
	}
	const int gutter = Gutter (m_Config.size ());
	const int nameColumns = width >= 72 ? 28 : width >= 56 ? 22 : 16;
	const int typeColumns = width >= 86 ? 26 : width >= 56 ? 19 : 0;
	const int valueColumns = std::max (8, width - gutter - nameColumns - typeColumns);
	if (height > 2)
	{
		std::string header = FitUtf8 (i2p::i18n::tr ("Option"), nameColumns)
			+ FitUtf8 (i2p::i18n::tr ("Type"), typeColumns) + FitUtf8 (i2p::i18n::tr ("Value"), valueColumns);
		Paint (row++, m_Origin + gutter, width - gutter, header, ThemeRole::Primary);
	}
	std::vector<ui::Row> rows;
	rows.reserve (m_Config.size ());
	for (const auto & option : m_Config)
	{
		auto rule = option.type + "/" + option.action;
		auto line = FitUtf8 (option.name, nameColumns) + FitUtf8 (rule, typeColumns) + option.value;
		rows.push_back ({ option.name, std::move (line), option.name + "  " + rule + "  " + option.value,
			rows.size (), option.Live () ? Style (ThemeRole::Primary) : Style (ThemeRole::Text) });
	}
	DrawTable (row, top + height - row, width, std::move (rows));
}

void App::DrawDestinations (int top, int height, int width)
{
	if (m_Prompt == PromptKind::HostsConfirm || m_Prompt == PromptKind::PrivateConfirm
		|| m_Prompt == PromptKind::AddressReview || m_Prompt == PromptKind::ConflictReview
		|| m_Prompt == PromptKind::ConfirmConflict || m_Prompt == PromptKind::BookNext
		|| m_Prompt == PromptKind::AddressNote)
	{
		auto preview = m_ReviewPreview;
		if (m_Prompt == PromptKind::AddressNote) preview += "   " + SanitizeText (m_InputBuffer.Text ());
		const auto lines = WrapUtf8 (preview, width);
		if (static_cast<int> (lines.size ()) > height)
			PutLine (top, i2p::i18n::tr ("Terminal too small"), width);
		else
			for (size_t i = 0; i < lines.size (); ++i) PutLine (top + static_cast<int> (i), lines[i], width);
		return;
	}
	const size_t counts[] = { m_LocalDestinations.size (), m_AddressBookRows.size (), m_BlockedAddresses.size (),
		m_Subscriptions.size () };
	const size_t total = counts[0] + counts[1] + counts[2] + counts[3];
	if (!total)
	{
		PutLine (top,
			m_DestinationsLoaded
				? "  " + std::string (i2p::i18n::tr ("No local client destinations or address-book entries."))
				: "  " + std::string (i2p::i18n::tr ("Waiting for the first destination snapshot.")),
			width, m_Theme.Attributes (ThemeRole::Muted));
		PutLine (top + 1,
			m_Connected ? "  "
					+ std::string (i2p::i18n::tr ("Configure a client tunnel or press a to add an address-book entry."))
						: "  " + std::string (i2p::i18n::tr ("daemon disconnected; showing no cached destinations")),
			width, m_Theme.Attributes (ThemeRole::Muted));
		return;
	}
	std::string title = "  "
		+ std::string (
			i2p::i18n::tr ("Local destinations and address book (a add, d remove, b/u block/unblock, c conflicts)"));
	if (!m_Connected) title += " " + std::string (i2p::i18n::tr ("[stale]"));
	PutLine (top, title, width, m_Theme.Attributes (ThemeRole::Primary));
	auto rowAt = [&] (size_t index) -> std::string_view
	{
		if (index < counts[0]) return m_LocalDestinations[index].b32;
		index -= counts[0];
		if (index < counts[1]) return m_AddressBookRows[index];
		index -= counts[1];
		if (index < counts[2]) return m_BlockedAddresses[index];
		index -= counts[2];
		return m_Subscriptions[index];
	};
	std::vector<ui::Row> rows;
	rows.reserve (total);
	for (size_t i = 0; i < total; ++i)
	{
		const auto text = rowAt (i);
		const auto section = i < counts[0] ? "local" : i < counts[0] + counts[1] ? "book" :
			i < counts[0] + counts[1] + counts[2] ? "block" : "subscription";
		std::string detail;
		if (i < counts[0])
		{
			// Keep the complete public DESTINATIONS payload available to
			// the detail pane and the existing local copy action. The
			// daemon never includes private keys here.
			const auto & entry = m_LocalDestinations[i];
			detail = entry.b32;
			if (!entry.publicBase64.empty () && entry.publicBase64 != entry.b32)
				detail += "   " + entry.publicBase64;
		}
		rows.push_back ({ std::string (section) + "/" + std::string (text), std::string (text), std::move (detail), i });
	}
	DrawTable (top + 1, height - 1, width, std::move (rows));
}

void App::DrawIdentityArt (int top, int height, int width)
{
	const auto * art = m_IdentityArt.Get ();
	if (!art) return;
	int row = top;
	const std::string identity
		= art->identity + (art->subject == i2p::tui::IdentityArtSubject::Service ? ".b32.i2p" : "");
	const auto identityLines = WrapUtf8 (SanitizeText (identity), width);
	if (!i2p::tui::IdentityArtFits (width, height, identityLines.size ()))
	{
		PutLine (row++, i2p::i18n::tr ("Terminal too small"), width, m_Theme.Attributes (ThemeRole::Error));
		if (row < top + height) PutLine (row, i2p::i18n::tr ("Esc close"), width);
		return;
	}
	const auto title = art->subject == i2p::tui::IdentityArtSubject::Router ? i2p::i18n::tr ("Router identity")
																			: i2p::i18n::tr ("Destination");
	const std::string heading = std::string (title) + " · RandomArt · Esc";
	PutLine (row++, heading, width, m_Theme.Attributes (ThemeRole::Primary));
	for (const auto & line : identityLines) PutLine (row++, line, width);
	PutLine (row++, i2p::i18n::tr ("Visual aid only, not identity proof. Verify the full address above."), width,
		m_Theme.Attributes (ThemeRole::Muted));
	for (const auto & line : art->lines) PutLine (row++, i2p::tui::IdentityArtDisplayLine (line), width);
	if (row < top + height) PutLine (row, i2p::i18n::tr ("Esc close"), width, m_Theme.Attributes (ThemeRole::Primary));
}

void App::DrawServices (int top, int height, int width)
{
	int row = top;
	if (m_PoolsOpen)
	{
		const int bottom = top + height;
		auto line = [&] (const std::string & text)
		{
			if (row < bottom) PutLine (row++, text, width);
		};
		line (std::string (i2p::i18n::tr ("Destination pools")) + "  "
			+ std::string (i2p::i18n::tr ("Enter edit · [ ] page · r refresh · Esc back")));
		line (std::string (i2p::i18n::tr ("Hops, variance, quantity · inbound then outbound")));
		if (m_Pools.empty ()) line (std::string (i2p::i18n::tr ("No destination pools")));
		const auto visible = static_cast<size_t> (std::max (1, bottom - row));
		const auto first = m_PoolSelection >= visible ? m_PoolSelection + 1 - visible : 0;
		for (size_t i = first; i < m_Pools.size () && row < bottom; ++i)
		{
			const auto & item = m_Pools[i];
			auto label
				= (m_PoolSelection == i ? "> #" : "  #") + std::to_string (m_PoolOffset + i + 1) + "  " + item.shape;
			if (!item.editable)
				label
					+= "  " + std::string (item.active ? i2p::i18n::tr ("Read only") : i2p::i18n::tr ("Inactive pool"));
			line (label);
		}
		return;
	}
	if (!m_ServiceDetail.empty ())
	{
		PutLine (row++, m_ServiceHeading, width, m_Theme.Attributes (ThemeRole::Primary));
		for (const auto & line : WrapUtf8 (m_ServiceDetail, width))
			if (row < top + height) PutLine (row++, line, width);
		return;
	}
	if (!m_GroupAction.empty ())
	{
		auto title = m_GroupAction == "start" ? i2p::i18n::tr ("Start selected services")
			: m_GroupAction == "stop"		  ? i2p::i18n::tr ("Stop selected services")
											  : i2p::i18n::tr ("Restart active services");
		PutLine (row++,
			std::string (title) + "  " + std::to_string (m_GroupPosition + 1) + "/"
				+ std::to_string (m_ServiceGroup.size ()),
			width, m_Theme.Attributes (ThemeRole::Primary));
		const auto & item = m_ServiceGroup.at (m_GroupPosition);
		for (const auto & line : WrapUtf8 (SanitizeText (item.name), width))
			if (row < top + height) PutLine (row++, line, width);
		PutLine (row++,
			item.kind + "  " + item.endpoint + "  "
				+ std::string (i2p::i18n::tr (item.running ? "running" : "stopped")),
			width);
		const size_t end = m_Review.End (m_ServiceGroup, ServiceGroupKey);
		if (m_GroupPosition < m_Review.results.size ())
		{
			const auto code = m_Review.results.at (m_GroupPosition);
			PutLine (row++,
				code == 'a'		  ? i2p::i18n::tr ("Applied")
					: code == 'p' ? i2p::i18n::tr ("Pending")
					: code == 'n' ? i2p::i18n::tr ("Not submitted")
					: code == 'u' ? i2p::i18n::tr ("Outcome unknown")
					: code == 'f' ? i2p::i18n::tr ("Failed")
								  : i2p::i18n::tr ("Skipped"),
				width);
		}
		else
			PutLine (row++,
				std::string (i2p::i18n::tr ("Review page")) + " " + std::to_string (m_Review.results.size () + 1) + "-"
					+ std::to_string (end),
				width);
		auto hint = std::string (i2p::i18n::tr ("Up/Down browse, Esc close"));
		if (m_GroupPosition >= m_Review.results.size () && m_GroupPosition + 1 == end)
			hint = "a " + std::string (i2p::i18n::tr ("Review page")) + "  " + hint;
		PutLine (std::min (row, top + height - 1), hint, width);
		return;
	}
	if (m_Prompt == PromptKind::ManagedField && m_ProfileColumn == 4)
	{
		PutLine (row++, m_Profile[3], width, m_Theme.Attributes (ThemeRole::Primary));
		for (const auto & line : WrapUtf8 ("client ircclient server http irc httpbidirserver socks socksirc "
										   "httpproxy connectclient streamrclient streamrserver", width))
			if (row < top + height) PutLine (row++, line, width);
		return;
	}
	if (m_TunnelReport.Ticket ())
	{
		const auto & entries = m_TunnelReport.Entries ();
		auto title
			= m_TunnelReport.Preview () ? i2p::i18n::tr ("Tunnel reload preview") : i2p::i18n::tr ("Tunnel reload results");
		if (m_TunnelReport.Loading ())
			return PutLine (row, std::string (title) + "  " + std::string (i2p::i18n::tr ("loading"))
				+ "  " + std::to_string (entries.size ()), width, m_Theme.Attributes (ThemeRole::Muted));
		PutLine (row++,
			std::string (title) + "  " + std::to_string (entries.empty () ? 0 : m_TunnelPosition + 1) + "/"
				+ std::to_string (entries.size ()),
			width, m_Theme.Attributes (ThemeRole::Primary));
		for (size_t i = m_TunnelPosition; i < entries.size (); ++i)
		{
			if (row >= top + height - 1) break;
			PutLine (row++, "  " + TunnelChangeText (entries[i]), width, m_Theme.Attributes (ThemeRole::Muted));
		}
		if (row < top + height)
			PutLine (row,
				m_TunnelReport.Preview () ? i2p::i18n::tr ("Up/Down browse, a apply, Esc cancel")
								: i2p::i18n::tr ("Up/Down browse, Esc close"),
				width, m_Theme.Attributes (ThemeRole::Primary));
		return;
	}
	using i2p::i18n::tr;
	std::string title = "  " + std::string (tr ("Configured client tunnels: "))
		+ std::to_string (m_ServiceOffset + static_cast<int> (m_TunnelServices.size ())) + "/"
		+ std::to_string (m_ServiceTotal);
	if (m_ServiceTotal > 16) title += "   " + std::string (tr ("[ ] pages, Enter opens Torrents"));
	if (!m_ServiceGroup.empty ()) title += "   +" + std::to_string (m_ServiceGroup.size ()) + "/64";
	if (!m_Connected) title += " " + std::string (tr ("[stale]"));
	PutLine (row++, title, width, Style (ThemeRole::Primary));

	std::vector<ui::Row> services;
	const auto covered = [this] (const ServiceRow & service)
	{
		return !m_RuntimeServices.empty () && i2p::tui::ParseAdminServiceId (service.kind).has_value ();
	};
	const auto count = m_TunnelServices.size () + m_Services.size () + m_RuntimeServices.size ()
		- static_cast<size_t> (std::ranges::count_if (m_Services, covered));
	if (!count)
		return PutLine (row, m_Connected ? tr ("no client or server tunnels configured") : tr ("waiting for daemon"),
			width, Style (ThemeRole::Muted));
	services.reserve (count);
	const int gutter = Gutter (count);
	const int name = std::clamp (width - gutter - 36, 12, 26);
	const int kind = width >= 62 ? 15 : 11;
	const int state = width >= 56 ? 14 : 9;
	const bool endpoint = width - gutter - name - kind - state >= 12;
	auto format = [&] (std::string_view label, std::string_view type, std::string_view status,
		std::string_view address, std::string_view destination)
	{
		auto text = FitUtf8 (label, name) + FitUtf8 (type, kind) + FitUtf8 (status, state);
		if (endpoint) text += FitUtf8 (address, 26) + " " + std::string (destination);
		return text;
	};
	if (height > 2)
		Paint (row++, m_Origin + gutter, width - gutter,
			format (tr ("Name"), tr ("Kind"), tr ("State"), tr ("Endpoint"), tr ("Destination")), ThemeRole::Primary);

	for (const auto & service : m_TunnelServices)
	{
		const auto status = service.running ? tr ("running") : tr ("stopped");
		auto label = (service.warning.empty () ? "" : "! ") + service.name;
		if (!service.controllable) label = "* " + label;
		auto detail = service.name + "   " + service.kind + "   " + std::string (status)
			+ "   " + service.endpoint + "   " + service.destination;
		if (!service.warning.empty ()) detail += "   ! " + service.warning;
		if (service.postDenied) detail += "   " + std::string (tr ("POST/PUT blocked")) + " " + std::to_string (*service.postDenied);
		if (!service.demand.empty ()) detail += "   " + std::string (tr ("Pool demand")) + " " + std::string (tr (service.demand));
		if (!service.controllable) detail += "   " + std::string (tr ("read-only"));
		services.push_back ({ "tunnel/" + service.kind + "/" + service.name,
			format (label, service.kind, status, service.endpoint, service.destination), std::move (detail), services.size (),
			Style (!service.warning.empty () ? ThemeRole::Warning : service.running ? ThemeRole::Success : ThemeRole::Muted) });
	}
	// All rows share the viewport. Only the leading tunnel records have
	// an administrative ticket. A proxy or runtime row must never resolve
	// to the previously highlighted tunnel.
	for (const auto & service : m_Services)
	{
		if (covered (service)) continue;
		const auto status = service.enabled ? tr ("up") : tr ("off");
		auto detail = service.name + "   " + service.kind + "   " + std::string (status)
			+ "   " + service.endpoint + "   " + service.address;
		services.push_back ({ "proxy/" + service.kind + "/" + service.name,
			format (service.name, service.kind, status, service.endpoint, service.address), std::move (detail),
			services.size (), Style (service.enabled ? ThemeRole::Success : ThemeRole::Muted) });
	}
	for (const auto & service : m_RuntimeServices)
	{
		const auto status = service.running ? tr ("running") : tr ("stopped");
		const auto enabled = service.configured ? tr ("enabled") : tr ("disabled");
		const auto detail = service.id + "   " + std::string (status) + "   " + std::string (enabled) + "   :service";
		services.push_back ({ "runtime/" + service.id, format (service.id, tr ("Services"), status, enabled, { }),
			detail, services.size (), Style (service.running ? ThemeRole::Success : ThemeRole::Muted) });
	}
	m_ServiceVisible = top + height - row;
	DrawTable (row, m_ServiceVisible, width, std::move (services));
}

void App::DrawLogs (int top, int height, int width)
{
	if (m_Prompt == PromptKind::LogWindow)
	{
		int row = top;
		for (const auto & line : WrapUtf8 (m_WindowPreview, width))
			if (row < top + height) PutLine (row++, line, width);
		return;
	}
	if (m_ShowEvents)
	{
		const auto cursor = ToU64 (Field ("events.cursor"));
		const auto generation = ToU64 (Field ("events.generation"));
		if (cursor < m_EventFloor || generation != m_EventGeneration) m_EventFloor = 0;
		m_EventGeneration = generation;
		const auto lost = ToU64 (Field ("events.lost"));
		std::vector<std::string> lines;
		const auto filter = ToLowerAscii (m_LogFilter);
		const auto at = filter.find ('@');
		for (const auto entry : Split (Field ("events"), ','))
		{
			if (ToU64 (entry.substr (0, entry.find ('/'))) <= m_EventFloor) continue;
			if (at != std::string::npos)
			{
				const auto fields = Split (entry, '/');
				if (fields.size () != 6 || (at && ToLowerAscii (std::string (fields[3])) != filter.substr (0, at))
					|| ToU64 (fields[2]) < ToU64 (filter.substr (at + 1), UINT64_MAX))
					continue;
				lines.push_back (SanitizeText (entry));
				continue;
			}
			auto line = SanitizeText (entry);
			if (filter.empty () || ToLowerAscii (line).find (filter) != std::string::npos)
				lines.push_back (std::move (line));
		}
		PutLine (top,
			std::string (i2p::i18n::tr ("Router events")) + " #" + std::to_string (cursor) + " (-"
				+ std::to_string (lost > m_EventFloor ? lost - m_EventFloor : 0) + ")  e / x",
			width);
		std::vector<ui::Row> rows;
		rows.reserve (lines.size ());
		for (auto & line : lines)
		{
			auto id = "event/" + std::to_string (generation) + "/" + line.substr (0, line.find ('/'));
			rows.push_back ({ std::move (id), std::move (line), { }, rows.size () });
		}
		DrawTable (top + 1, height - 1, width, std::move (rows), m_Follow);
		return;
	}
	std::vector<const LogRow *> visible;
	const auto filter = ToLowerAscii (m_LogFilter);
	for (const auto & record : m_Logs)
	{
		if (record.level > m_LogLevel) continue;
		if (!filter.empty () && ToLowerAscii (record.text).find (filter) == std::string::npos) continue;
		visible.push_back (&record);
	}
	int row = top;
	std::string header = "  " + Shortcut (ui::Action::LogLevel) + " " + std::string (LevelName (m_LogLevel))
		+ " | " + ActionHint (ui::Action::LogFilter);
	if (!m_LogFilter.empty ()) header += " " + TruncateUtf8 (m_LogFilter, 32);
	header += " | " + std::string (i2p::i18n::tr ("Daemon log level")) + " "
		+ std::string (LogLevelText (m_DaemonLogLevel)) + " | " + ActionHint (ui::Action::Diagnostics);
	if (!m_Connected) header += " " + std::string (i2p::i18n::tr ("[stale]"));
	PutLine (row++, header, width, m_Theme.Attributes (ThemeRole::Primary));
	if (visible.empty ())
	{
		PutLine (row,
			!m_LogsLoaded ? "  " + std::string (i2p::i18n::tr ("waiting for the first log snapshot"))
						  : (filter.empty () ? "  " + std::string (i2p::i18n::tr ("no log records at this level"))
											 : "  " + std::string (i2p::i18n::tr ("no log records match the filter"))),
			width, m_Theme.Attributes (ThemeRole::Muted));
		return;
	}
	std::vector<ui::Row> rows;
	rows.reserve (visible.size ());
	for (const auto * record : visible)
	{
		const std::string prefix = Timestamp (record->timestamp) + " " + std::string (LevelName (record->level)) + "  ";
		rows.push_back ({ "log/" + std::to_string (record->sequence), prefix + SanitizeText (record->text),
			{ }, rows.size (), LevelAttribute (m_Theme, record->level) });
	}
	DrawTable (row, height - 1, width, std::move (rows), m_Follow);
}

void App::DrawHelp (int top, int height, int available)
{
	using i2p::i18n::tr;
	using ui::Scope;
	if (height < 1) return;
	const auto heading = "  " + std::string (tr ("Available commands")) + "   "
		+ std::string (ui::ProfileIds[static_cast<size_t> (m_Prefs.profile)]) + "   "
		+ ActionHint (ui::Action::Search) + "   " + ActionHint (ui::Action::Bindings);
	PutLine (top, heading, available, Style (ThemeRole::Primary));
	if (height < 2) return;

	std::vector<ui::Row> reference;
	reference.reserve (ui::Registry.size () + 12);
	const int width = std::max (1, available - Gutter (ui::Registry.size () + 100));
	auto note = [&] (std::string_view key, std::string_view translated)
	{
		size_t part = 0;
		for (auto & line : WrapUtf8 (translated, width))
			reference.push_back ({ std::string (key) + "/" + std::to_string (part++), std::move (line),
				std::string (translated), ui::Registry.size (), Style (ThemeRole::Muted) });
	};
	note ("actions", tr ("Actions are sent to the daemon over the local IPC endpoint."));
	note ("confirm", tr ("Removal with local data is a separate, typed confirmation."));
	note ("storage", tr ("The TUI never opens torrent files, peers or trackers directly."));

	// The catalog is searchable by either spelling and the translated
	// description. Enter describes an entry without invoking its action.
	for (size_t i = 0; i < ui::Registry.size (); ++i)
	{
		const auto & item = ui::Registry[i];
		const auto name = std::string (item.alias.empty () ? item.id : item.alias);
		std::string label = ":" + name + "  " + std::string (tr (item.description));
		std::string detail = "M-x " + std::string (item.id) + "   ";
		std::optional<Tab> view;
		switch (item.scope)
		{
		case Scope::Detail:
		case Scope::List:
		case Scope::Torrent:
		case Scope::Transfer: view = Tab::Torrents; break;
		case Scope::Service: view = Tab::Services; break;
		case Scope::Log: view = Tab::Logs; break;
		case Scope::Directory: view = Tab::NetDb; break;
		case Scope::Address: view = Tab::Destinations; break;
		case Scope::Router:
		case Scope::RouterOrDirectory:
		case Scope::RouterOrServices:
		case Scope::RouterOrConnections: view = Tab::Status; break;
		default: break;
		}
		auto context = Context ();
		if (view)
		{
			context.view = *view;
			context.detail = item.scope == Scope::Detail;
			detail += std::string (tr (TAB_NAMES[static_cast<size_t> (*view)])) + "   ";
		}
		if (auto key = m_Prefs.keymap.Hint (context, item.action); !key.empty ()) detail += key;
		else if (item.shortcut) detail += "\\ " + ui::KeyName (item.shortcut);
		if (item.scope != Scope::Local && item.scope != Scope::Log) detail += "   [IPC]";
		reference.push_back ({ std::string (item.id), std::move (label), std::move (detail), i });
	}
	DrawTable (top + 1, height - 1, available, std::move (reference));
}

void App::DrawTorrents (int top, int height, int width)
{
	if (!m_Connected)
	{
		PutLine (top, "  " + std::string (i2p::i18n::tr ("daemon is disconnected; torrent state is unavailable")),
			width, m_Theme.Attributes (ThemeRole::Error));
		PutLine (top + 1,
			"  " + std::string (i2p::i18n::tr ("reconnecting automatically - see the footer for details")), width,
			m_Theme.Attributes (ThemeRole::Muted));
		return;
	}
	if (m_TorrentTunnels.empty ())
	{
		PutLine (top, "  " + std::string (i2p::i18n::tr ("No torrent service tunnel is available on this router.")),
			width, m_Theme.Attributes (ThemeRole::Warning));
		PutLine (top + 1,
			"  " + std::string (i2p::i18n::tr ("Start a torrent client tunnel in OpenI2Pd, then press r.")), width,
			m_Theme.Attributes (ThemeRole::Muted));
		PutLine (top + 2,
			"  "
				+ std::string (i2p::i18n::tr ("Torrent administration does not open any files or network links here.")),
			width, m_Theme.Attributes (ThemeRole::Muted));
		return;
	}

	if (!m_BatchReport.empty ())
	{
		PutLine (top, std::string (i2p::i18n::tr ("Selection results | Up/Down | Enter to close")), width,
			m_Theme.Attributes (ThemeRole::Primary));
		int row = top + 1;
		for (size_t i = m_ReportOffset; i < m_BatchReport.size () && row < top + height; ++i)
		{
			const auto & [id, status] = m_BatchReport[i];
			const auto label = status == "accepted" ? i2p::i18n::tr ("Change accepted")
				: status == "unchanged"				? i2p::i18n::tr ("Already in requested state")
				: status == "missing"				? i2p::i18n::tr ("Transfer no longer present")
				: status == "busy"					? i2p::i18n::tr ("Session not ready")
				: status == "blocked"				? i2p::i18n::tr ("Could not resume transfer")
													: i2p::i18n::tr ("Outcome unknown, check before retrying");
			const auto role = status == "accepted" || status == "unchanged" ? ThemeRole::Primary : ThemeRole::Warning;
			PutLine (row++, std::to_string (id) + "  " + std::string (label), width, m_Theme.Attributes (role));
		}
		return;
	}

	const int gutter = Gutter (m_TorrentView.size ());
	const auto layout = ComputeTorrentLayout (width - gutter + 2);
	auto column
		= [] (std::string_view text, int columns, bool right = false) { return FitUtf8 (text, columns, right); };

	std::string header (static_cast<size_t> (gutter), ' ');
	header += column (i2p::i18n::tr ("Name"), layout.name);
	header += column (i2p::i18n::tr ("Status"), TORRENT_STATUS_COLS);
	if (layout.showSize) header += column (i2p::i18n::tr ("Size"), TORRENT_SIZE_COLS, true);
	header += column (i2p::i18n::tr ("Prog"), TORRENT_PROGRESS_COLS, true);
	if (layout.showDown) header += column (i2p::i18n::tr ("Down"), TORRENT_DOWN_COLS, true);
	if (layout.showUp) header += column (i2p::i18n::tr ("Up"), TORRENT_UP_COLS, true);
	if (layout.showPeers) header += column (i2p::i18n::tr ("Peers S/L"), TORRENT_PEERS_COLS);
	if (layout.showRatio) header += column (i2p::i18n::tr ("Ratio/ETA"), TORRENT_RATIO_COLS);
	if (layout.showError) header += column (i2p::i18n::tr ("Error"), TORRENT_ERROR_COLS);
	PutLine (top, header, width, m_Theme.Attributes (ThemeRole::Primary));

	if (!m_TorrentsLoaded)
	{
		PutLine (top + 1, "  " + std::string (i2p::i18n::tr ("loading torrent snapshot...")), width);
		return;
	}
	if (m_Torrents.empty () && m_TorrentFilter.empty ())
	{
		PutLine (top + 1, "  " + std::string (i2p::i18n::tr ("no torrents in this tunnel")), width);
		PutLine (top + 2, "  " + ActionHint (ui::Action::AddMagnet), width);
		if (height > 3) PutLine (top + 3, "  " + ActionHint (ui::Action::AddFile), width);
		return;
	}
	if (m_TorrentView.empty ())
	{
		const auto message = i2p::i18n::tr ("no torrent matches the current filter");
		PutLine (top + 1, "  " + std::string (message), width);
		PutLine (top + 2, "  " + ActionHint (ui::Action::ServerFilter) + "   " + ActionHint (ui::Action::ClearTransfers), width);
		return;
	}

	std::vector<ui::Row> rows;
	rows.reserve (m_TorrentView.size ());
	auto percent = [] (const TorrentRow & transfer)
	{
		if (!(transfer.percent >= 0.0 && transfer.percent <= 100.0)) return std::string ("-");
		char number[32];
		const int used = std::snprintf (number, sizeof (number), "%.1f%%", transfer.percent);
		return used > 0 && static_cast<size_t> (used) < sizeof (number) ? std::string (number) : "-";
	};
	for (size_t i = 0; i < m_TorrentView.size (); ++i)
	{
		if (m_TorrentView[i] >= m_Torrents.size ()) continue;
		const auto & torrent = m_Torrents[m_TorrentView[i]];
		const auto status = TorrentStatusText (torrent.status);
		const auto progress = percent (torrent);
		const auto down = HumanRateShort (torrent.downRate);
		const auto up = HumanRateShort (torrent.upRate);
		const auto peers = std::to_string (torrent.peers) + " " + std::to_string (torrent.seeders) + "/"
			+ std::to_string (torrent.leechers);
		const auto ratio = RatioEtaText (torrent);
		const auto error = torrent.error.empty () ? std::string () : "! " + std::string (TorrentErrorText (torrent.error));
		std::string line = column ((error.empty () ? "" : "! ") + torrent.name, layout.name) + column (status, TORRENT_STATUS_COLS);
		if (layout.showSize) line += column (HumanBytes (torrent.total), TORRENT_SIZE_COLS, true);
		line += column (progress, TORRENT_PROGRESS_COLS, true);
		if (layout.showDown) line += column (down, TORRENT_DOWN_COLS, true);
		if (layout.showUp) line += column (up, TORRENT_UP_COLS, true);
		if (layout.showPeers) line += column (peers, TORRENT_PEERS_COLS);
		if (layout.showRatio) line += column (ratio, TORRENT_RATIO_COLS);
		if (layout.showError) line += column (error, TORRENT_ERROR_COLS);
		auto info = torrent.name + "   " + std::string (status) + "   " + progress + "   "
			+ HumanBytes (torrent.have) + " / " + HumanBytes (torrent.total) + "   "
			+ std::string (i2p::i18n::tr ("Down")) + " " + down + "   "
			+ std::string (i2p::i18n::tr ("Up")) + " " + up + "   "
			+ std::string (i2p::i18n::tr ("Peers S/L")) + " " + peers + "   "
			+ std::string (i2p::i18n::tr ("Ratio/ETA")) + " " + ratio + "  " + error;
		rows.push_back ({ std::to_string (torrent.id) + "/" + torrent.hash, std::move (line), std::move (info),
			i, error.empty () ? 0 : Style (ThemeRole::Error) });
	}
	DrawTable (top + 1, height - 1, width, std::move (rows));
	const auto & table = Current ();
	if (m_TableRow < 0 || table.Pan ()) return;
	// Overlay only cells occupied by the three known numeric fields.
	// Use the original row index even when filtering hid earlier rows.
	for (int i = table.Top (); i < table.End (); ++i)
	{
		if (table.Index () == i || table.Marked (i) || table.Matches (i)) continue;
		const auto & torrent = m_Torrents[m_TorrentView[table.At (i).source]];
		const int row = m_TableRow + i - table.Top ();
		int x = gutter + layout.name + TORRENT_STATUS_COLS + (layout.showSize ? TORRENT_SIZE_COLS : 0);
		auto overlay = [&] (std::string value, int cells, ThemeRole role)
		{
			Paint (row, m_Origin + x, std::min (width - x, cells), column (value, cells, true), role);
			x += cells;
		};
		overlay (percent (torrent), TORRENT_PROGRESS_COLS, torrent.percent >= 99.95 ? ThemeRole::Success : ThemeRole::TorrentProgress);
		if (layout.showDown) overlay (HumanRateShort (torrent.downRate), TORRENT_DOWN_COLS, ThemeRole::Download);
		if (layout.showUp) overlay (HumanRateShort (torrent.upRate), TORRENT_UP_COLS, ThemeRole::Upload);
	}
}

void App::BuildDetailGeneral (std::vector<std::string> & lines, const TorrentRow & info, int width) const
{
	auto add = [&] (std::string_view label, std::string_view value)
	{
		// Display width, not byte length: a Russian or Chinese label must not
		// shrink the wrap budget or shift the continuation indent.
		const std::string prefix = "  " + std::string (i2p::i18n::tr (label)) + ": ";
		const int prefixColumns = DisplayWidth (prefix);
		int available = std::max (8, width - prefixColumns);
		auto text = SanitizeText (value);
		bool clipped = false;
		if (text.size () > 4096)
		{
			text = BoundUtf8 (text, 4096);
			clipped = true;
		}
		auto wrapped = WrapUtf8 (text, available);
		if (wrapped.empty ()) wrapped.emplace_back ();
		for (size_t i = 0; i < wrapped.size (); ++i)
		{
			if (i == 0)
				lines.push_back (prefix + wrapped[i]);
			else
				lines.push_back (std::string (static_cast<size_t> (prefixColumns), ' ') + wrapped[i]);
		}
		if (clipped) lines.push_back (std::string (static_cast<size_t> (prefixColumns), ' ') + "...");
	};

	lines.push_back ("  " + std::string (i2p::i18n::tr ("General")));
	add ("Name", info.name);
	add ("ID", std::to_string (info.id));
	add ("Status", TorrentStatusText (info.status));
	add ("Privacy",
		info.privateTorrent ? std::string (i2p::i18n::tr ("private swarm (DHT/PEX/comments disabled)"))
							: std::string (i2p::i18n::tr ("public")));
	add ("Hash", info.hash.empty () ? std::string (i2p::i18n::tr ("unknown")) : info.hash);
	if (!info.privateTorrent && !info.magnet.empty ()) add ("Magnet", info.magnet);
	if (!info.metaComment.empty ()) add ("Comment", info.metaComment);
	if (!info.createdBy.empty ()) add ("Created by", info.createdBy);
	char percent[32];
	snprintf (percent, sizeof (percent), "%.1f%%", info.percent);
	add ("Size", HumanBytes (info.total));
	add ("Selection progress", percent);
	if (info.effectivePeers)
	{
		add ("Effective peer limit", std::to_string (info.effectivePeers));
		add ("BEP 9 bytes sent / rejections",
			std::to_string (info.metadataUploaded) + " / " + std::to_string (info.metadataRejected));
	}
	if (info.policyRevision)
	{
		add ("I Sequential", i2p::i18n::tr (info.inOrder ? "yes" : "no"));
		add ("J Save history", i2p::i18n::tr (info.historyEnabled ? "yes" : "no"));
		if (!info.webHost.empty ())
		{
			add ("g I2P web seed", info.webHost);
			add ("HTTP source",
				info.webActive		  ? i2p::i18n::tr ("active")
					: info.webEnabled ? i2p::i18n::tr ("enabled")
									  : i2p::i18n::tr ("disabled"));
		}
		if (info.historyEnabled)
		{
			add ("Y Clear history", HumanBytes (info.uploadedHistory));
			add ("Activity (Unix hour)", info.activityHour ? std::to_string (info.activityHour) : "-");
			add ("Added (Unix hour)", info.addedHour ? std::to_string (info.addedHour) : "-");
			add ("Completed (Unix hour)", info.completedHour ? std::to_string (info.completedHour) : "-");
		}
		if (info.settingsError)
			add ("Settings", i2p::i18n::tr ("Save failed"));
		else if (info.settingsPending)
			add ("Settings", i2p::i18n::tr ("Save pending"));
	}
	if (info.checkJob && info.checkDone <= info.checkTotal && info.checkTotal <= 1048576
		&& info.checkInvalid <= info.checkDone && info.checkErrors <= info.checkDone - info.checkInvalid)
	{
		const auto filled = static_cast<size_t> (info.checkTotal ? 10 * info.checkDone / info.checkTotal : 0);
		add (info.checkActive						? "Checking pieces"
				: info.checkDone == info.checkTotal ? "Last check"
													: "Check interrupted",
			"[" + std::string (filled, '#') + std::string (10 - filled, '.') + "] " + std::to_string (info.checkDone)
				+ "/" + std::to_string (info.checkTotal));
		add ("Invalid / errors", std::to_string (info.checkInvalid) + " / " + std::to_string (info.checkErrors));
	}
	add ("Full torrent verified",
		info.swarmSeed ? (*info.swarmSeed ? i2p::i18n::tr ("yes") : i2p::i18n::tr ("no"))
					   : i2p::i18n::tr ("not reported"));
	if (info.wanted && info.wanted != info.total)
		add ("Selected size",
			HumanBytes (info.wanted) + " (" + std::string (i2p::i18n::tr ("skipped bytes are not requested)")));
	add ("Have", HumanBytes (info.have));
	add ("Downloaded / uploaded", HumanBytes (info.downloaded) + " / " + HumanBytes (info.uploaded));
	add ("Rate down / up", HumanRate (info.downRate) + " / " + HumanRate (info.upRate));
	add ("Peers", i2p::i18n::tr ("%d (%d seeders, %d leechers)", info.peers, info.seeders, info.leechers));
	add ("Ratio", RatioText (info));
	add ("ETA", info.eta ? HumanDuration (*info.eta) : std::string (i2p::i18n::tr ("not reported")));
	add ("Error",
		info.error.empty () ? std::string (i2p::i18n::tr ("none")) : std::string (TorrentErrorText (info.error)));
	add ("Detail",
		m_TorrentDetail.loaded ? std::string (i2p::i18n::tr ("loaded from TORRENT-DETAIL"))
							   : std::string (i2p::i18n::tr ("waiting for daemon snapshot")));
	lines.push_back ("");
	lines.push_back ("  " + std::string (i2p::i18n::tr ("Session")));
	if (m_TorrentSessionLoaded)
	{
		add ("Downloaded / uploaded",
			HumanBytes (m_TorrentSession.downloaded) + " / " + HumanBytes (m_TorrentSession.uploaded));
		add ("Active / paused",
			std::to_string (m_TorrentSession.active) + " / " + std::to_string (m_TorrentSession.paused));
		if (m_TorrentSession.uploadSlots > 0)
		{
			add ("Down / up (KiB/s, 0 unlimited)",
				std::to_string (m_TorrentSession.downloadKiB) + " / " + std::to_string (m_TorrentSession.uploadKiB));
			if (m_TorrentSession.protocolWindowSeconds)
			{
				add ("Protocol refusals this session", std::to_string (m_TorrentSession.protocolRejected));
				add ("Fault window (s)", std::to_string (m_TorrentSession.protocolWindowSeconds));
			}
			add ("B Idle policy", m_TorrentSession.demand);
			if (m_TorrentSession.peerCeiling)
			{
				add ("Peer ceiling per torrent", std::to_string (m_TorrentSession.peerCeiling));
				if (m_TorrentSession.minEffective)
					add ("Effective peer limits",
						std::to_string (m_TorrentSession.minEffective) + " - "
							+ std::to_string (m_TorrentSession.maxEffective));
				add ("BEP 9 bytes sent / rejections",
					std::to_string (m_TorrentSession.metadataUploaded) + " / "
						+ std::to_string (m_TorrentSession.metadataRejected));
			}
			add (i2p::i18n::tr ("Startup (min)"), m_TorrentSession.startup);
			add ("L History for new metadata", m_TorrentSession.historyDefault ? "history-on" : "history-off");
			add ("L Saved policy", m_TorrentSession.persistence);
			add ("Upload slots in use",
				std::to_string (m_TorrentSession.activeUploadSlots) + " / "
					+ std::to_string (m_TorrentSession.uploadSlots));
		}
		if (m_TorrentSession.creationJob)
		{
			add (std::string (i2p::i18n::tr ("Creation job ")) + std::to_string (m_TorrentSession.creationJob),
				(m_TorrentSession.creationPending		   ? std::string (i2p::i18n::tr ("working: "))
						: m_TorrentSession.creationSuccess ? std::string (i2p::i18n::tr ("complete: "))
														   : std::string (i2p::i18n::tr ("failed: ")))
					+ m_TorrentSession.creationMessage);
			add ("Creation progress",
				i2p::i18n::tr ("%s / %s | files %s / %s", HumanBytes (m_TorrentSession.creationBytesDone).c_str (),
					HumanBytes (m_TorrentSession.creationTotalBytes).c_str (),
					std::to_string (m_TorrentSession.creationFilesDone).c_str (),
					std::to_string (m_TorrentSession.creationTotalFiles).c_str ()));
		}
	}
	else
		add ("State", std::string (i2p::i18n::tr ("not loaded yet")));
	lines.push_back ("");
	lines.push_back ("  DHT");
	if (!m_TorrentDhtLoaded)
		add ("State", std::string (i2p::i18n::tr ("not loaded yet")));
	else if (!m_TorrentDht.supported)
		add ("State", std::string (i2p::i18n::tr ("not supported by this daemon")));
	else
	{
		add ("Nodes / buckets",
			std::to_string (m_TorrentDht.numNodes) + " / " + std::to_string (m_TorrentDht.numBuckets));
		add ("Torrents / heard from",
			std::to_string (m_TorrentDht.numTorrents) + " / " + std::to_string (m_TorrentDht.numHeardFrom));
		add ("Failed peers", std::to_string (m_TorrentDht.numFailedPeers));
	}
	lines.push_back ("");
	lines.push_back (
		"  " + std::string (i2p::i18n::tr ("Esc returns to the torrent table. Left/Right changes detail tab.")));
}

void App::BuildDetailFiles (std::vector<std::string> & lines, const TorrentDetail & detail, int width) const
{
	lines.push_back ("  " + std::string (i2p::i18n::tr ("f set file index and priority: 0 skip, 1 normal, 2 high")));
	lines.push_back (std::string (i2p::i18n::tr ("+ index: mark | * priority: marked | d index priority: folder | "))
		+ std::to_string (m_MarkedFiles.size ()) + "/128");
	int nameColumns = std::max (8, width - 2 - 9 - 9 - 7);
	lines.push_back ("  " + FitUtf8 (i2p::i18n::tr ("File"), nameColumns) + FitUtf8 (i2p::i18n::tr ("Size"), 9, true)
		+ FitUtf8 (i2p::i18n::tr ("Done"), 9, true) + FitUtf8 (i2p::i18n::tr ("Prog"), 7, true));
	if (detail.files.empty ())
	{
		lines.push_back ("  " + std::string (i2p::i18n::tr ("no file information reported")));
		return;
	}
	for (const auto & file : detail.files)
	{
		double percent
			= file.length ? 100.0 * static_cast<double> (file.completed) / static_cast<double> (file.length) : 0.0;
		if (percent > 100.0) percent = 100.0;
		char progress[32];
		snprintf (progress, sizeof (progress), "%.1f%%", percent);
		lines.push_back ((m_MarkedFiles.contains (file.index) ? "* " : "  ")
			+ FitUtf8 ("[" + std::to_string (file.index) + "] p" + std::to_string (file.priority) + " "
					+ SanitizeText (file.name),
				nameColumns)
			+ FitUtf8 (HumanBytes (file.length), 9, true) + FitUtf8 (HumanBytes (file.completed), 9, true)
			+ FitUtf8 (progress, 7, true));
	}
}

void App::BuildDetailPeers (std::vector<std::string> & lines, const TorrentDetail & detail, int width) const
{
	bool showClient = width >= 72;
	bool showFlags = width >= 60;
	bool showRates = width >= 84;
	int fixed = 2 + 7;
	if (showClient) fixed += 14;
	if (showFlags) fixed += 7;
	if (showRates) fixed += 18;
	int identColumns = std::max (8, width - fixed);
	std::string header = "  " + FitUtf8 (i2p::i18n::tr ("Peer"), identColumns);
	if (showClient) header += FitUtf8 (i2p::i18n::tr ("Client"), 14);
	if (showFlags) header += FitUtf8 (i2p::i18n::tr ("Flags"), 7);
	header += FitUtf8 (i2p::i18n::tr ("Prog"), 7, true);
	if (showRates) header += FitUtf8 (i2p::i18n::tr ("Down"), 9, true) + FitUtf8 (i2p::i18n::tr ("Up"), 9, true);
	lines.push_back (header);
	if (detail.peers.empty ())
	{
		lines.push_back ("  " + std::string (i2p::i18n::tr ("no peer information reported")));
		return;
	}
	for (const auto & peer : detail.peers)
	{
		char progress[32];
		snprintf (progress, sizeof (progress), "%.1f%%", std::clamp (peer.progress, 0.0, 100.0));
		std::string line = "  " + FitUtf8 (peer.ident, identColumns);
		if (showClient) line += FitUtf8 (peer.client, 14);
		if (showFlags) line += FitUtf8 (peer.flags, 7);
		line += FitUtf8 (progress, 7, true);
		if (showRates)
			line += FitUtf8 (HumanRateShort (peer.downRate), 9, true) + FitUtf8 (HumanRateShort (peer.upRate), 9, true);
		lines.push_back (line);
	}
}

void App::BuildDetailTrackers (std::vector<std::string> & lines, const TorrentDetail & detail, int width) const
{
	lines.push_back ("  " + std::string (i2p::i18n::tr ("Trackers")));
	if (detail.info.trackerPending)
		lines.emplace_back (i2p::i18n::tr ("Save pending"));
	else if (detail.info.trackerError)
		lines.emplace_back (i2p::i18n::tr ("Save failed"));
	else if (detail.info.trackerEdited)
		lines.emplace_back (i2p::i18n::tr ("Tracker changes saved"));
	if (!detail.info.privateTorrent)
		lines.emplace_back (
			i2p::i18n::tr ("t Edit: slot (0 add), tier (0 keep), 0 keep/1 primary/2 delete, optional URL"));
	if (std::ranges::any_of (detail.trackers, [] (const auto & item) { return item.shareable; }))
		lines.emplace_back (i2p::i18n::tr ("M Preview magnet with selected public trackers (+)"));
	if (detail.trackers.empty ())
	{
		lines.push_back ("  " + std::string (i2p::i18n::tr ("no tracker information reported")));
		return;
	}
	for (const auto & tracker : detail.trackers)
	{
		lines.push_back (std::string (tracker.shareable ? "+" : " ") + std::to_string (tracker.slot)
			+ (tracker.primary ? "* " : "  ")
			+ TruncateUtf8 (SanitizeText (tracker.announce), std::max (8, width - 6), true));
		lines.push_back ("    " + std::string (i2p::i18n::tr ("tier "))
			+ (tracker.tier >= 0 ? std::to_string (tracker.tier + 1) : std::string (i2p::i18n::tr ("common"))) + " | "
			+ std::string (i2p::i18n::tr ("peers")) + " " + std::to_string (tracker.peers) + " ("
			+ std::string (i2p::i18n::tr ("seeders")) + " " + std::to_string (tracker.seeders) + ", "
			+ std::string (i2p::i18n::tr ("leechers")) + " " + std::to_string (tracker.leechers) + ") | "
			+ std::string (i2p::i18n::tr ("result: "))
			+ TruncateUtf8 (
				SanitizeText (tracker.lastResult.empty () ? std::string (i2p::i18n::tr ("none")) : tracker.lastResult),
				std::max (8, width - 48), true));
		lines.push_back ("    " + std::string (i2p::i18n::tr ("last announce ")) + Timestamp64 (tracker.lastAnnounce)
			+ ", " + std::string (i2p::i18n::tr ("next announce ")) + Timestamp64 (tracker.nextAnnounce));
	}
}

void App::BuildDetailComments (std::vector<std::string> & lines, const TorrentDetail & detail, int width) const
{
	lines.push_back ("  "
		+ std::string (
			i2p::i18n::tr ("c enable/disable | C add | j my rating | H/U hide/unhide (confirmed) | o/O text/ratings")));
	lines.push_back (
		"  " + std::string (i2p::i18n::tr ("[ / ] previous/next comment page | author is an unverified pseudonym")));
	if (detail.comments.empty ())
	{
		lines.push_back ("  " + std::string (i2p::i18n::tr ("no comment snapshot reported")));
		return;
	}
	auto summary = [&] (std::string_view key)
	{
		auto it = detail.comments.find (std::string (key));
		return it == detail.comments.end () ? std::string () : SanitizeText (it->second);
	};
	// Every displayed bound is clamped again locally: the daemon bounds
	// the page, but this renderer must stay correct with any snapshot.
	const uint64_t maxOffset = i2p::tui::MAX_TORRENT_COMMENT_OFFSET;
	const uint64_t total = std::min<uint64_t> (ToU64 (summary ("comments.total")), maxOffset + 1);
	const uint64_t count
		= std::min<uint64_t> (ToU64 (summary ("comments.count")), i2p::tui::MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST);
	const uint64_t offset = std::min<uint64_t> (ToU64 (summary ("comments.offset")), maxOffset);
	const bool truncated = summary ("comments.truncated") == "1";

	const std::string enabled = summary ("comments.enabled");
	const bool commentsEnabled = enabled == "1" || enabled == "true";
	const auto view = detail.comments.contains ("comments.view") ? summary ("comments.view") : "3";
	const bool textVisible = view == "1" || view == "3";
	const bool ratingsVisible = view == "2" || view == "3";
	const auto flag
		= [] (bool on) { return std::string (on ? i2p::i18n::tr ("enabled") : i2p::i18n::tr ("disabled")); };
	if (detail.comments.contains ("comments.view") && !detail.info.privateTorrent)
	{
		lines.push_back ("  " + std::string (i2p::i18n::tr ("o Text: ")) + flag (textVisible) + " | "
			+ std::string (i2p::i18n::tr ("O Ratings: ")) + flag (ratingsVisible));
		for (auto & line : WrapUtf8 (i2p::i18n::tr ("Display only. Exchange always includes text and ratings."), width))
			lines.push_back (std::move (line));
	}
	std::string state = "  " + std::string (i2p::i18n::tr ("Exchange: ")) + flag (commentsEnabled);
	if (ratingsVisible)
		state += " | " + std::string (i2p::i18n::tr ("ratings: ")) + summary ("comments.ratingCount") + " "
			+ std::string (i2p::i18n::tr ("avg ")) + summary ("comments.average");
	lines.push_back (state);
	std::string page = "  " + std::string (i2p::i18n::tr ("records "));
	page += count ? std::to_string (offset + 1) + "-" + std::to_string (offset + count)
				  : std::string (i2p::i18n::tr ("none"));
	page += " " + std::string (i2p::i18n::tr ("of ")) + std::to_string (total) + " | "
		+ std::string (i2p::i18n::tr ("visible ")) + summary ("comments.visible") + ", "
		+ std::string (i2p::i18n::tr ("hidden ")) + summary ("comments.hidden") + ", "
		+ std::string (i2p::i18n::tr ("local ")) + summary ("comments.local");
	if (offset > 0 && truncated)
		page += " | " + std::string (i2p::i18n::tr ("[ newer, ] older"));
	else if (offset > 0)
		page += " | " + std::string (i2p::i18n::tr ("[ newer"));
	else if (truncated)
		page += " | " + std::string (i2p::i18n::tr ("] older"));
	if (textVisible) lines.push_back (page);
	const std::string persistence = summary ("comments.persistenceError");
	// A failed local-state write is the reason a moderation decision may
	// not survive a restart; never hide it.
	if (!persistence.empty ()) lines.push_back ("  " + std::string (i2p::i18n::tr ("persistence: ")) + persistence);

	if (!textVisible) return;
	const int textColumns = std::max (16, width - 4);
	for (uint64_t i = 0; i < count; ++i)
	{
		const auto prefix = "comment." + std::to_string (i);
		auto value = [&] (const char * suffix) -> const std::string &
		{
			static const std::string empty;
			auto it = detail.comments.find (prefix + suffix);
			return it == detail.comments.end () ? empty : it->second;
		};
		const std::string id = SanitizeText (value (".id"));
		// The local id is a positive decimal integer; anything else is not an
		// addressable record and cannot be shown as one.
		if (id.empty () || id.size () > 20u
			|| !std::all_of (id.begin (), id.end (), [] (char ch) { return ch >= '0' && ch <= '9'; }))
			continue;
		const bool hidden = value (".hidden") == "1" || value (".hidden") == "true";
		const bool localComment = value (".local") == "1" || value (".local") == "true";
		std::string owner = SanitizeCommentText (value (".owner"));
		if (owner.empty ()) owner = std::string (i2p::i18n::tr ("anonymous"));
		std::string rating = SanitizeText (value (".rating"));
		rating = rating == "0" || rating.empty () ? std::string (i2p::i18n::tr ("unrated")) : rating + "/5";
		std::string header = "  [" + id + "] " + (ratingsVisible ? rating + " | " : "") + owner + " | "
			+ TimestampAged (ToU64 (value (".time")));
		if (localComment) header += " | " + std::string (i2p::i18n::tr ("yours"));
		if (hidden) header += " | " + std::string (i2p::i18n::tr ("hidden locally (U unhides)"));
		lines.push_back (TruncateUtf8 (header, std::max (8, width - 1), true));
		// Hidden records keep their peer-supplied preview so an operator can
		// decide whether to unhide instead of only seeing an opaque id.
		const auto text = SanitizeCommentText (value (".text"));
		if (!text.empty ()) lines.push_back ("    " + TruncateUtf8 (text, textColumns, true));
	}
	if (!count) lines.push_back ("  " + std::string (i2p::i18n::tr ("this page has no comment records")));
}

void App::DrawTorrentDetails (int top, int height, int width)
{
	const TorrentRow * selected = SelectedTorrent ();
	const TorrentRow * info = selected;
	if (m_TorrentDetail.loaded && selected && m_TorrentDetail.info.id == selected->id
		&& m_TorrentDetail.info.hash == selected->hash) info = &m_TorrentDetail.info;
	if (!info)
	{
		PutLine (top, "  " + std::string (i2p::i18n::tr ("torrent is no longer available; press Esc")), width);
		return;
	}

	int row = top;
	if (height > 2)
		PutLine (row++, "  " + FitUtf8 (info->name, std::max (1, width - 2)), width, Style (ThemeRole::Primary));

	static constexpr std::array<std::string_view, 5> tabNames = { "General", "Files", "Peers", "Trackers", "Comments" };
	std::string tabs = "  ";
	for (size_t i = 0; i < tabNames.size (); ++i)
	{
		if (static_cast<size_t> (m_TorrentDetailTab) == i)
			tabs += "[" + std::string (i2p::i18n::tr (tabNames[i])) + "] ";
		else
			tabs += " " + std::string (i2p::i18n::tr (tabNames[i])) + "  ";
	}
	if (DisplayWidth (tabs) > width)
		tabs = "  < " + std::string (i2p::i18n::tr (tabNames[static_cast<size_t> (m_TorrentDetailTab)])) + " >";
	if (m_Prefs.profile != ui::Profile::Vi) tabs += " " + std::string (i2p::i18n::tr ("(Left/Right, Tab)"));
	if (m_TorrentDetailTab == TorrentDetailTab::Comments)
		tabs += " " + std::string (i2p::i18n::tr ("[ / ] page"));
	else if (m_DetailPage.revision)
		tabs = "  [ / ] " + m_DetailPage.Range () + " " + tabs;
	PutLine (row++, tabs, width);
	if (!m_TorrentDetail.loaded)
		return PutLine (row, i2p::i18n::tr ("loading torrent snapshot..."), width, Style (ThemeRole::Secondary));

	std::vector<std::string> lines;
	switch (m_TorrentDetailTab)
	{
	case TorrentDetailTab::General: BuildDetailGeneral (lines, *info, width); break;
	case TorrentDetailTab::Files: BuildDetailFiles (lines, m_TorrentDetail, width); break;
	case TorrentDetailTab::Peers: BuildDetailPeers (lines, m_TorrentDetail, width); break;
	case TorrentDetailTab::Trackers: BuildDetailTrackers (lines, m_TorrentDetail, width); break;
	case TorrentDetailTab::Comments: BuildDetailComments (lines, m_TorrentDetail, width); break;
	}

	// Descriptions stay outside the selectable file range. A page may
	// start at an arbitrary file index. Only the exact source record
	// carries the index and revision used when applying priorities.
	std::vector<ui::Row> rows;
	const bool files = m_TorrentDetailTab == TorrentDetailTab::Files && !m_TorrentDetail.files.empty ();
	const bool peers = m_TorrentDetailTab == TorrentDetailTab::Peers && !m_TorrentDetail.peers.empty ();
	const bool trackers = m_TorrentDetailTab == TorrentDetailTab::Trackers && !m_TorrentDetail.trackers.empty ();
	const size_t records = files ? m_TorrentDetail.files.size () : peers ? m_TorrentDetail.peers.size ()
		: trackers ? m_TorrentDetail.trackers.size () * 3 : lines.size ();
	const auto first = lines.size () - std::min (records, lines.size ());
	for (size_t i = 0; i < first && row + 1 < top + height; ++i)
		PutLine (row++, lines[i], width, Style (i + 1 == first ? ThemeRole::Primary : ThemeRole::Muted));
	for (size_t i = first; i < lines.size (); ++i)
	{
		const auto source = i - first;
		auto & label = lines[i];
		if (files)
		{
			const auto & item = m_TorrentDetail.files[source];
			const auto index = std::to_string (item.index);
			std::string detail = "[" + index + "] p" + std::to_string (item.priority) + "   " + item.name + "   "
				+ HumanBytes (item.completed) + " / " + HumanBytes (item.length);
			rows.push_back ({ "file/" + index + "/" + item.name, label.substr (2), std::move (detail), source });
		}
		else if (peers)
		{
			const auto & peer = m_TorrentDetail.peers[source];
			auto detail = peer.ident + "  " + peer.client + "  " + peer.flags + "  "
				+ HumanRateShort (peer.downRate) + " / " + HumanRateShort (peer.upRate);
			rows.push_back ({ "peer/" + peer.ident, label.substr (2), std::move (detail), source });
		}
		else if (trackers && i + 2 < lines.size ())
		{
			const auto & tracker = m_TorrentDetail.trackers[source / 3];
			std::string detail = tracker.announce + "  " + lines[i + 1] + "  " + lines[i + 2];
			rows.push_back ({ "tracker/" + std::to_string (tracker.slot) + "/" + tracker.announce,
				label + "  " + lines[i + 1], std::move (detail), source / 3 });
			i += 2;
		}
		else
		{
			auto id = m_TorrentDetailTab == TorrentDetailTab::Comments ? "comment/" + label :
				"info/" + std::to_string (source);
			rows.push_back ({ std::move (id), std::move (label), { }, source });
		}
	}
	DrawTable (row, top + height - row, width, std::move (rows));
}

void App::DrawTorrentStatusLine (int height, int width)
{
	const int row = height - 2;
	if (m_Prompt != PromptKind::None)
	{
		// Consent fields use the entire area above the editor. Keep ordinary
		// prompts in the header so the current table stays in view.
		const int available = m_PromptContext.empty () ? 2 : row;
		for (int i = 0; i < available; ++i) m_Frame.Cover (i);
		std::vector<std::string> lines;
		auto append = [&](const std::string & field)
		{
			if (lines.size () > ui::ReviewPages::MaxLines) return;
			const auto budget = ui::ReviewPages::MaxLines + 1 - lines.size ();
			for (auto & line : WrapUtf8 (SanitizeText (field), width - 2, budget))
				lines.push_back (std::move (line));
		};
		for (const auto & field : m_PromptContext) append (field);
		const auto firstLabel = lines.size ();
		append (m_PromptLabel);
		m_PromptPages.Layout (width, height, static_cast<int> (lines.size ()), available);
		if (!m_PromptPages.Count ())
		{
			Paint (0, 1, width - 2, i2p::i18n::tr ("Terminal too small"), ThemeRole::Warning);
			DrawEditor (m_InputBuffer, "Esc");
			return;
		}
		for (int i = 0; i < available; ++i)
		{
			const auto index = static_cast<size_t> (m_PromptPages.Offset () + i);
			if (index == lines.size ()) break;
			Paint (i, 1, width - 2, lines[index], index < firstLabel ? ThemeRole::Text : ThemeRole::Primary);
		}
		DrawEditor (m_InputBuffer, m_PromptPages.Last () ? ">" : "PgDn");
		return;
	}
	if (!m_StatusMessage.empty ())
	{
		if (std::chrono::steady_clock::now () >= m_StatusExpiry)
		{
			m_StatusMessage.clear ();
			m_StatusError = false;
			return;
		}
		std::string line = " " + std::string (m_StatusError ? "! " : "> ") + m_StatusMessage;
		PutLine (row, line, width, m_Theme.Attributes (m_StatusError ? ThemeRole::Error : ThemeRole::Success));
		return;
	}

	if (m_Tab == Tab::Torrents && m_TorrentsLoaded && !m_TorrentDetails && m_TableRow >= 0)
	{
		uint64_t total = 0, have = 0, down = 0, up = 0;
		int active = 0;
		const auto & visible = Current ();
		for (int i = 0; i < visible.Count (); ++i)
		{
			const auto source = visible.At (i).source;
			if (source >= m_TorrentView.size ()) continue;
			const auto index = m_TorrentView[source];
			if (index >= m_Torrents.size ()) continue;
			const auto & torrent = m_Torrents[index];
			total += torrent.total;
			have += torrent.have;
			down += torrent.downRate;
			up += torrent.upRate;
			// "active" is the same classification the toggle uses, so a
			// queued or unknown row is never counted as running.
			if (ClassifyTorrentStatus (torrent.status) == TorrentRunState::Running) ++active;
		}
		std::string line = "  "
			+ std::string (i2p::i18n::tr ("%s/%s shown, %s active | %s / %s | %s down %s up",
				std::to_string (visible.Count ()).c_str (), std::to_string (m_Torrents.size ()).c_str (),
				std::to_string (active).c_str (), HumanBytes (have).c_str (), HumanBytes (total).c_str (),
				HumanRateShort (down).c_str (), HumanRateShort (up).c_str ()));
		PutLine (row, line, width, m_Theme.Attributes (ThemeRole::Muted));
	}
}

/// Render a complete logical frame and present only changed rows.
/// Modal reviews always have the full body they measure at submission.
/// Terminal state, theme, layout and presentation live on the UI thread.
void App::Draw ()
{
	using i2p::i18n::tr;
	int rows = 0, columns = 0;
	terminal::Dimensions (rows, columns);
	m_Layout = ui::Layout::Measure (rows, columns, Modal (), m_Prefs.compact || m_Prefs.theme == "compact",
		m_Split, m_Zoom, m_SideFocus);
	m_Frame.Begin (m_Layout.screen, m_Prefs.ascii);
	const int height = m_Layout.screen.height;
	const int screenWidth = m_Layout.screen.width;
	m_Armed = false;
	m_Origin = 0;
	m_TableRow = -1;
	m_Dirty = false;
	if (height < 6 || screenWidth < 40)
	{
		m_PromptPages.Reset ();
		Paint (0, 0, screenWidth, tr ("Terminal too small"), ThemeRole::Warning);
		const bool rejected = m_Prompt != PromptKind::None ? m_InputBuffer.Rejected ()
			: (CommandEntry () || Searching () || m_Overlay == Overlay::Reference) && m_Command.Rejected ();
		if (!m_Curtain && rejected)
			Paint (1, 0, screenWidth, tr ("Input rejected. Delete clears the field. C-g cancels."), ThemeRole::Error);
		else if (m_Prompt != PromptKind::None)
			Paint (1, 0, screenWidth, tr ("Prompt suspended; Esc cancels"), ThemeRole::Error);
		else if (Modal ()) Paint (1, 0, screenWidth, tr ("Esc close"), ThemeRole::Secondary);
		m_Frame.Commit (m_Output);
		return;
	}
	if (m_Curtain)
	{
		const bool branded = screenWidth >= 40 && height >= 12;
		if (branded)
		{
			const bool full = screenWidth >= 56 && height >= 18;
			const int brandRows
				= i2p::tui::branding::LineCount (i2p::tui::branding::Logo (m_Prefs.ascii, !full)) + 1;
			const int total = brandRows + 2;
			const int top = std::max (2, (height - total) / 2);
			const int side = m_Prefs.compact ? 0 : std::max (0, (screenWidth - 100) / 2);
			const int budget = screenWidth - 2 * side;
			DrawBrandPanel (top, side, budget, full, true);
			Paint (top + brandRows, 2, screenWidth - 4, tr ("Privacy screen"), ThemeRole::Primary);
			Paint (top + brandRows + 1, 2, screenWidth - 4, tr ("F11 or C-g to show the console"),
				ThemeRole::Secondary);
		}
		else
		{
			Paint (height / 2 - 1, 2, screenWidth - 4, i2p::tui::branding::ProductName, ThemeRole::Title);
			Paint (height / 2, 2, screenWidth - 4, tr ("Privacy screen"), ThemeRole::Primary);
			Paint (height / 2 + 1, 2, screenWidth - 4, tr ("F11 or C-g to show the console"), ThemeRole::Secondary);
		}
		if (m_Overlay == Overlay::Exit) DrawOverlay ();
		m_Frame.Commit (m_Output);
		return;
	}
	DrawHeader (screenWidth);
	DrawWorkspace ();
	const int top = m_Layout.body.y;
	const int width = m_Layout.body.width;
	const int contentHeight = m_Layout.body.height;
	m_Origin = m_Layout.body.x;
	// A frozen review replaces the entire table for this frame.
	if (m_IdentityArt.Open ()) DrawIdentityArt (top, contentHeight, width);
	else if (m_Prompt == PromptKind::None || m_PromptContext.empty ())
	switch (m_Tab)
	{
	case Tab::Status:
		if (m_Prompt == PromptKind::PlanField)
		{
			const auto lines = WrapUtf8 (m_PlanPreview, width);
			if (static_cast<int> (lines.size ()) > contentHeight)
				PutLine (top, i2p::i18n::tr ("Terminal too small"), width);
			else
				for (size_t i = 0; i < lines.size (); ++i) PutLine (top + static_cast<int> (i), lines[i], width);
		}
		else
			DrawStatus (top, contentHeight, width);
		break;
	case Tab::Peers: DrawPeers (top, contentHeight, width); break;
	case Tab::Connections: DrawConnections (top, contentHeight, width); break;
	case Tab::Tunnels: DrawTunnels (top, contentHeight, width); break;
	case Tab::NetDb: DrawNetDb (top, contentHeight, width); break;
	case Tab::Destinations: DrawDestinations (top, contentHeight, width); break;
	case Tab::Torrents:
		if (m_Prompt == PromptKind::MagnetPreview)
		{
			// A partial URI could silently drop a selected source.
			// Magnet previews contain a percent-encoded ASCII URI.
			const auto previewColumns = static_cast<size_t> (std::max (width - 1, 1));
			if (contentHeight < 1 || m_FetchPreview.size () > previewColumns * static_cast<size_t> (contentHeight))
				PutLine (top, i2p::i18n::tr ("Terminal too small"), width);
			else
				for (size_t offset = 0; offset < m_FetchPreview.size (); offset += previewColumns)
					PutLine (top + static_cast<int> (offset / previewColumns), m_FetchPreview.substr (offset, previewColumns), width);
		}
		else if (m_Prompt == PromptKind::WebPage || m_Prompt == PromptKind::TorrentInbox
			|| m_Prompt == PromptKind::ConfirmInbox || m_Prompt == PromptKind::TorrentCatalog
			|| m_Prompt == PromptKind::ConfirmCatalog || m_Prompt == PromptKind::ConfirmMagnet
			|| m_Prompt == PromptKind::TorrentFetchConfirm
			|| (m_Prompt == PromptKind::TorrentPolicy
				&& (m_PendingPolicy.find (" web-select ") != std::string::npos
					|| m_PendingPolicy.ends_with (" web-off"))))
		{
			const auto lines = WrapUtf8 (m_FetchPreview, width);
			if (static_cast<int> (lines.size ()) > contentHeight)
				PutLine (top, i2p::i18n::tr ("Terminal too small"), width);
			else
				for (size_t i = 0; i < lines.size (); ++i) PutLine (top + static_cast<int> (i), lines[i], width);
		}
		else if (m_TorrentDetails)
			DrawTorrentDetails (top, contentHeight, width);
		else
			DrawTorrents (top, contentHeight, width);
		break;
	case Tab::Logs: DrawLogs (top, contentHeight, width); break;
	case Tab::Services: DrawServices (top, contentHeight, width); break;
	case Tab::Help: DrawHelp (top, contentHeight, width); break;
	case Tab::Config: DrawConfig (top, contentHeight, width); break;
	}
	m_Origin = 0;
	DrawDetails ();
	DrawTorrentStatusLine (height, screenWidth);
	if (m_Overlay != Overlay::None) DrawOverlay ();
	DrawPrefix ();
	DrawFooter (height, screenWidth);
	m_Frame.Commit (m_Output);
	if (m_Prompt != PromptKind::None && m_Overlay == Overlay::None)
	{
		m_PromptPages.Present ();
		m_Armed = !m_InputBuffer.Rejected () && m_PromptPages.CanSubmit (screenWidth, height);
	}
}

/// @brief Dispatch one non-modal key press to the active view.
///
/// Dispatch is layered and first-match-wins: modal prompt, then the
/// torrent table/detail block, then the NetDb and Status shortcuts, and
/// finally the global keys (refresh, tab switch, help, quit). Because
/// the earlier layers return on the keys they own, a view action can
/// deliberately shadow a global letter; the important case is `q`,
/// which quits only from the torrent table and returns from a torrent
/// detail view instead, so a modal view can never end the session by
/// accident.
/// @param key Shared terminal key code; printable input arrives one
/// UTF-8 byte at a time, matching the terminal boundary contract.
void App::HandleKey (int key)
{
	if (m_Prompt != PromptKind::None)
	{
		HandlePromptKey (key);
		return;
	}
	if (m_IdentityArt.Open ())
	{
		m_Dirty = true;
		m_IdentityArt.CloseOnKey (key);
		return;
	}
	if (m_Tab == Tab::Services && m_PoolsOpen)
	{
		m_Dirty = true;
		if (key == 27 || key == 'P')
		{
			m_PoolsOpen = false;
			m_Pools.clear ();
		}
		else if (key == 'r')
			ReadPools (m_PoolOffset);
		else if (key == '[' && m_PoolOffset >= 16)
			ReadPools (m_PoolOffset - 16);
		else if (key == ']' && m_PoolsMore)
			ReadPools (m_PoolOffset + 16);
		else if (key == terminal::KEY_UP && m_PoolSelection)
			--m_PoolSelection;
		else if (key == terminal::KEY_DOWN && m_PoolSelection + 1 < m_Pools.size ())
			++m_PoolSelection;
		else if ((key == terminal::KEY_ENTER || key == '\r' || key == '\n') && m_PoolSelection < m_Pools.size ()
			&& m_Pools[m_PoolSelection].editable)
		{
			int height = 0, width = 0;
			terminal::Dimensions (height, width);
			if (height < 12 || width < 68) return SetStatus ("Terminal too small", true);
			BeginPrompt (PromptKind::PoolValues, "Pool values: ", m_Pools[m_PoolSelection].shape);
		}
		return;
	}

	if (m_Tab == Tab::Torrents)
	{
		if (!m_BatchReport.empty ())
		{
			if (key == terminal::KEY_UP && m_ReportOffset) --m_ReportOffset;
			if (key == terminal::KEY_DOWN && m_ReportOffset + 1 < m_BatchReport.size ()) ++m_ReportOffset;
			if (key == 27 || key == terminal::KEY_ENTER || key == '\r' || key == '\n') m_BatchReport.clear ();
			m_Dirty = true;
			return;
		}
		if (key == 'w' || key == 'W')
		{
			const auto & session = m_TorrentSession;
			if (!RequireTorrentTunnel () || !m_TorrentSessionLoaded || !session.fetchJob) return;
			m_PendingPolicy = std::to_string (session.fetchJob);
			m_PendingTorrentTunnel = m_TorrentTunnel;
			if (key == 'W')
				SendTorrentCommand ("TORRENT-FETCH-CANCEL " + std::to_string (m_TorrentTunnel) + " " + m_PendingPolicy);
			else if (session.fetchPhase == "ready")
			{
				m_FetchPreview = i2p::i18n::tr ("Import %s from %s (%s, payload %s)?", session.fetchHash.c_str (),
					session.fetchHost.c_str (), HumanBytes (session.fetchBytes).c_str (),
					HumanBytes (session.fetchPayload).c_str ());
				BeginPrompt (PromptKind::TorrentFetchConfirm, "Import? [y/N] ");
			}
			else if (session.fetchPhase == "reading")
				SetStatus ("Fetching metainfo, W cancels", false);
			else
				BeginPrompt (PromptKind::TorrentFetch, "I2P metainfo URL (http://host.i2p/file): ");
			return;
		}
		if (key == 'u')
		{
			if (!RequireTorrentTunnel ()) return;
			const auto & session = m_TorrentSession;
			if (!m_TorrentSessionLoaded || !session.inboxRevision) return;
			m_PendingTorrentTunnel = m_TorrentTunnel;
			m_PendingPolicy = std::to_string (session.inboxRevision);
			m_FetchPreview = session.inboxEnabled ? i2p::i18n::tr ("Inbox enabled") : i2p::i18n::tr ("Inbox disabled");
			if (session.inboxError) m_FetchPreview += " | " + std::string (i2p::i18n::tr ("Inbox unavailable"));
			if (session.inboxFull) m_FetchPreview += " | " + std::string (i2p::i18n::tr ("Inbox limit reached"));
			if (session.inbox.empty ())
				m_FetchPreview += " | 0/8";
			else
			{
				m_InboxIndex = (m_InboxIndex + 1) % session.inbox.size ();
				m_FetchPreview += " | " + std::to_string (m_InboxIndex + 1) + "/"
					+ std::to_string (session.inbox.size ()) + " " + session.inbox[m_InboxIndex];
			}
			BeginPrompt (PromptKind::TorrentInbox, "* toggle / + import / - skip / Esc u next: ");
			return;
		}
		if (key == 'k')
		{
			if (!RequireTorrentTunnel ()) return;
			const auto & session = m_TorrentSession;
			if (!m_TorrentSessionLoaded || !session.catalogRevision)
			{
				SetStatus ("Tracker catalog pending", true);
				return;
			}
			m_PendingTorrentTunnel = m_TorrentTunnel;
			m_PendingPolicy = std::to_string (session.catalogRevision);
			m_FetchPreview = i2p::i18n::tr ("Use 0 for new, ID to edit. Scopes: manual, common (public), private.");
			if (session.catalogError) m_FetchPreview += " | " + std::string (i2p::i18n::tr ("Catalog error"));
			if (session.catalog.empty ())
				m_FetchPreview += " | 0/16";
			else
			{
				m_CatalogIndex = (m_CatalogIndex + 1) % session.catalog.size ();
				m_FetchPreview += " | " + std::to_string (m_CatalogIndex + 1) + "/"
					+ std::to_string (session.catalog.size ()) + " " + session.catalog[m_CatalogIndex];
			}
			BeginPrompt (PromptKind::TorrentCatalog, "ID scope name URL / - remove / * reset / Esc k next: ");
			return;
		}
		if (key == 'B')
		{
			if (!RequireTorrentTunnel ()) return;
			if (!m_TorrentSessionLoaded || !m_TorrentSession.idleRevision
				|| (!m_TorrentSession.idleAvailable && !m_TorrentSession.idleEnabled))
			{
				SetStatus ("Idle policy requires a dedicated transient destination without DHT", true);
				return;
			}
			m_PendingTorrentTunnel = m_TorrentTunnel;
			m_PendingPolicy
				= std::to_string (m_TorrentSession.idleRevision) + (m_TorrentSession.idleEnabled ? " off" : " on");
			BeginPrompt (PromptKind::TorrentIdle,
				m_TorrentSession.idleEnabled ? i2p::i18n::tr ("Restore full tunnel count? [y/N] ")
											 : i2p::i18n::tr ("Reduce idle tunnels and suspend when stopped? [y/N] "));
			return;
		}
		if (key == 'L')
		{
			if (!RequireTorrentTunnel ()) return;
			if (!m_TorrentSessionLoaded || m_TorrentSession.uploadSlots < 1)
			{
				SetStatus ("Session limits unavailable", true);
				return;
			}
			m_PendingTorrentTunnel = m_TorrentTunnel;
			m_PromptStartup = m_TorrentSession.startupRevision;
			m_PromptLimits = m_TorrentSession.limitsRevision;
			BeginPrompt (PromptKind::TorrentLimits,
				"[save] down up slots [peers] | start 0-1440/pause/history-on/history-off: ",
				std::to_string (m_TorrentSession.downloadKiB) + " " + std::to_string (m_TorrentSession.uploadKiB) + " "
					+ std::to_string (m_TorrentSession.uploadSlots)
					+ (m_TorrentSession.peerCeiling ? " " + std::to_string (m_TorrentSession.peerCeiling) : ""));
			return;
		}
		if (key == 'K')
		{
			if (RequireTorrentTunnel ())
				SendTorrentCommand ("TORRENT-CREATE-CANCEL " + std::to_string (m_TorrentTunnel));
			return;
		}
		if (m_TorrentDetails)
		{
			switch (key)
			{
			case 27:
			case 'q':
				// q in a modal detail view leaves the detail; quitting the TUI
				// is Q (and works from the table). The footer documents this.
				LeaveTorrentDetails ();
				return;
			case 'M':
			case 't':
			{
				const auto * selected = SelectedTorrent ();
				const auto & info = m_TorrentDetail.info;
				if (!selected || m_TorrentDetailTab != TorrentDetailTab::Trackers || !m_TorrentDetail.loaded
					|| info.id != selected->id || info.hash != selected->hash || info.privateTorrent
					|| !info.trackerRevision || info.trackerPending || !RequireTorrentTunnel ())
					return;
				m_PendingTorrentId = info.id;
				m_PendingTorrentTunnel = m_TorrentTunnel;
				m_PendingTrackerHash = info.hash;
				m_PendingTrackerRevision = info.trackerRevision;
				if (key == 'M')
					BeginPrompt (PromptKind::MagnetSources, "Confirmed public slots (+), separated by spaces: ");
				else
					BeginPrompt (PromptKind::EditTracker, "Slot tier action [URL]: ");
				return;
			}
			case 'o':
			case 'O':
			case 'g':
			case 'I':
			case 'J':
			case 'Y':
			case 'f':
			case 'c':
			case 'C':
			case 'j':
			case 'H':
			case 'U':
			case 'e':
			case 'E':
			{
				const auto * torrent = SelectedTorrent ();
				if (!RequireTorrentTunnel () || !torrent || torrent->hash.empty ()) return;
				if ((key == 'c' || key == 'C' || key == 'j') && m_TorrentDetail.info.privateTorrent)
				{
					SetStatus ("comments are disabled for private torrents", true);
					return;
				}
				if (key == 'C' || key == 'j')
				{
					auto enabled = m_TorrentDetail.comments.find ("comments.enabled");
					if (enabled == m_TorrentDetail.comments.end () || enabled->second != "1")
					{
						SetStatus ("enable comments before adding a local comment", true);
						return;
					}
				}
				m_PendingTorrentId = torrent->id;
				m_PendingTorrentTunnel = m_TorrentTunnel;
				m_PendingTrackerHash = torrent->hash;
				if (key == 'I' || key == 'J' || key == 'Y' || key == 'g' || key == 'j' || key == 'o' || key == 'O')
				{
					const auto & info = m_TorrentDetail.info;
					if (!m_TorrentDetail.loaded || info.id != torrent->id || info.hash != torrent->hash
						|| !info.policyRevision || (key == 'Y' && !info.historyEnabled))
					{
						SetStatus ("selected torrent changed; edit cancelled", true);
						return;
					}
					if (key == 'o' || key == 'O')
					{
						if (info.privateTorrent || m_TorrentDetailTab != TorrentDetailTab::Comments) return;
						const auto view = MapValue (m_TorrentDetail.comments, "comments.view");
						if (view.size () != 1 || view.front () < '0' || view.front () > '3') return;
						const int mask = (view.front () - '0') ^ (key == 'o' ? 1 : 2);
						m_PendingPolicy
							= std::to_string (info.policyRevision) + " comment-view " + std::to_string (mask);
						BeginPrompt (PromptKind::TorrentPolicy,
							key == 'o' ? i2p::i18n::tr ("Toggle text display? [y/N] ")
									   : i2p::i18n::tr ("Toggle ratings display? [y/N] "));
						return;
					}
					if (key == 'j')
					{
						m_PendingPolicy = std::to_string (info.policyRevision);
						BeginPrompt (PromptKind::CommentRating, "my comment ID and rating (0 removes, 1-5): ");
						return;
					}
					if (key == 'g')
					{
						if (info.webHost.empty () || info.privateTorrent)
						{
							SetStatus ("No I2P web seed available", true);
							return;
						}
						m_PendingPolicy = std::to_string (info.policyRevision);
						ShowWebPage (0);
						return;
					}
					const auto action = key == 'I' ? (info.inOrder ? "sequence-off" : "sequence-on")
						: key == 'J'			   ? (info.historyEnabled ? "history-off" : "history-on")
												   : "history-clear";
					m_PendingPolicy = std::to_string (info.policyRevision) + " " + action;
					BeginPrompt (PromptKind::TorrentPolicy,
						key == 'I'		 ? i2p::i18n::tr ("Toggle sequential download? [y/N] ")
							: key == 'Y' ? i2p::i18n::tr ("Clear local transfer history? [y/N] ")
							: info.historyEnabled
							? i2p::i18n::tr ("Disable and erase history? [y/N] ")
							: i2p::i18n::tr ("Save uploaded bytes and activity and completion hours locally? [y/N] "));
					return;
				}
				if (key == 'f')
				{
					if (m_TorrentDetailTab != TorrentDetailTab::Files || !m_DetailPage.count)
					{
						SetStatus ("Open a file page first", true);
						return;
					}
					m_PendingFileRevision = m_DetailPage.revision;
					const auto * selectedFile = Current ().Selected ();
					const auto initial = selectedFile && selectedFile->source < m_TorrentDetail.files.size ()
						? std::to_string (m_TorrentDetail.files[selectedFile->source].index) + " " : std::string ();
					BeginPrompt (PromptKind::FilePriority, "file index and priority (0 skip, 1 normal, 2 high): ", initial);
				}
				else if (key == 'c')
					BeginPrompt (PromptKind::CommentsToggle, "comments ON or OFF: ");
				else if (key == 'C')
					BeginPrompt (PromptKind::CommentAdd, "rating (0-5) author|text (author optional): ");
				else if (key == 'e')
					BeginPrompt (PromptKind::TorrentMetaComment, "metainfo comment (paused torrent): ");
				else if (key == 'E')
					BeginPrompt (PromptKind::TorrentMetaCreatedBy, "metainfo created-by (paused torrent): ");
				else if (key == 'U')
					BeginPrompt (PromptKind::CommentUnhide, "unhide local comment ID: ");
				else
					BeginPrompt (PromptKind::CommentHide, "hide local comment ID: ");
				return;
			}
			case terminal::KEY_LEFT:
			case terminal::KEY_BTAB:
			{
				int tab = static_cast<int> (m_TorrentDetailTab);
				return ChooseDetail (static_cast<TorrentDetailTab> ((tab + 4) % 5));
			}
			case terminal::KEY_RIGHT:
			case '\t':
			{
				int tab = static_cast<int> (m_TorrentDetailTab);
				return ChooseDetail (static_cast<TorrentDetailTab> ((tab + 1) % 5));
			}
			case '[':
			case ']':
			{
				if (m_TorrentDetailTab == TorrentDetailTab::Comments)
					PageTorrentComments (key == ']' ? 1 : -1);
				else if (m_DetailPage.Move (key == ']'))
				{
					if (!m_GlobalSnapshot) m_Consume = { };
					m_TorrentDetail.loaded = false;
					Current ().Update ({ }, 1, m_Prefs.ignoreCase);
					TargetLost () = false;
					m_TorrentDetailScroll = 0;
					m_NextTorrentDetail = std::chrono::steady_clock::now ();
				}
				return;
			}
			case terminal::KEY_UP:
				if (m_TorrentDetailScroll > 0) --m_TorrentDetailScroll;
				m_Dirty = true;
				return;
			case terminal::KEY_DOWN:
				m_TorrentDetailScroll = terminal::AdvanceScroll (m_TorrentDetailScroll, 1);
				m_Dirty = true;
				return;
			case terminal::KEY_PPAGE:
				m_TorrentDetailScroll = std::max (0, m_TorrentDetailScroll - 10);
				m_Dirty = true;
				return;
			case terminal::KEY_NPAGE:
				m_TorrentDetailScroll = terminal::AdvanceScroll (m_TorrentDetailScroll, 10);
				m_Dirty = true;
				return;
			case terminal::KEY_HOME:
				m_TorrentDetailScroll = 0;
				m_Dirty = true;
				return;
			case terminal::KEY_END:
				m_TorrentDetailScroll = INT_MAX;
				m_Dirty = true;
				return;
			default: break;
			}
		}
		else
		{
			int page = TorrentPageRows ();
			switch (key)
			{
			case terminal::KEY_UP:
				if (m_TorrentSelection > 0) --m_TorrentSelection;
				EnsureTorrentSelectionVisible (page);
				m_Dirty = true;
				return;
			case terminal::KEY_DOWN:
				if (m_TorrentSelection + 1 < static_cast<int> (m_TorrentView.size ())) ++m_TorrentSelection;
				EnsureTorrentSelectionVisible (page);
				m_Dirty = true;
				return;
			case terminal::KEY_PPAGE:
				m_TorrentSelection = std::max (0, m_TorrentSelection - page);
				EnsureTorrentSelectionVisible (page);
				m_Dirty = true;
				return;
			case terminal::KEY_NPAGE:
				m_TorrentSelection = std::min (static_cast<int> (m_TorrentView.size ()) - 1, m_TorrentSelection + page);
				EnsureTorrentSelectionVisible (page);
				m_Dirty = true;
				return;
			case terminal::KEY_HOME:
				m_TorrentSelection = 0;
				EnsureTorrentSelectionVisible (page);
				m_Dirty = true;
				return;
			case terminal::KEY_END:
				m_TorrentSelection = std::max (0, static_cast<int> (m_TorrentView.size ()) - 1);
				EnsureTorrentSelectionVisible (page);
				m_Dirty = true;
				return;
			case '\n':
			case '\r':
			case terminal::KEY_ENTER: EnterTorrentDetails (); return;
			case '/': BeginPrompt (PromptKind::Filter, "filter name/hash: ", m_TorrentFilter); return;
			case 's': CycleTorrentSort (); return;
			case 'S': ToggleTorrentSortDirection (); return;
			case 'c':
			case 'C':
			{
				const auto previous = Current ().Id ();
				Current ().ClearProjection ();
				TargetLost () = TargetLost () || previous != Current ().Id ();
				m_Marked.clear ();
				m_TorrentFilter.clear ();
				RestartTorrentList ();
				SetStatus ("filter cleared", false);
				return;
			}
			case '[': CycleTorrentTunnel (-1); return;
			case ']': CycleTorrentTunnel (1); return;
			case ',':
			case '.':
				if (m_ListPage.Move (key == '.'))
				{
					Current ().Update ({ }, 1, m_Prefs.ignoreCase);
					TargetLost () = false;
					m_Torrents.clear ();
					m_TorrentsLoaded = false;
					m_TorrentView.clear ();
					m_TorrentSelection = m_TorrentScroll = 0;
					m_NextTorrentList = std::chrono::steady_clock::now ();
				}
				return;
			case 'a':
				m_PendingTorrentTunnel = m_TorrentTunnel;
				BeginPrompt (PromptKind::AddMagnet, "magnet URI or v1 infohash: ");
				return;
			case 'A': BeginPrompt (PromptKind::AddFile, "add .torrent path: "); return;
			case 'n':
			case 'N':
				if (!RequireTorrentTunnel ()) return;
				m_PendingTorrentTunnel = m_TorrentTunnel;
				if (key == 'n')
					BeginPrompt (PromptKind::CreateTorrent, "create from file/directory name in torrent root: ");
				else
				{
					// The daemon validates the hex metadata and web seeds
					// and never echoes rejected operands. Field tokens stay
					// untranslated.
					BeginPrompt (PromptKind::CreateTorrentAdvanced,
						"create: pieceBytes public|private trackerCount tier:URL|@ID:revision... "
						"commentHex createdByHex webSeedCount webSeedURL... source: ",
						"0 public 0 - - 0 ");
				}
				return;
			case 't':
			case 'T':
			{
				if (!RequireTorrentTunnel ()) return;
				const auto * torrent = SelectedTorrent ();
				if (!torrent || torrent->hash.empty ())
				{
					SetStatus ("select a torrent first", true);
					return;
				}
				if (torrent->privateTorrent)
				{
					SetStatus ("private torrent tracker list is fixed", true);
					return;
				}
				m_PendingTorrentId = CurrentSelectedId ();
				m_PendingTorrentTunnel = m_TorrentTunnel;
				m_PendingTrackerHash = torrent->hash;
				BeginPrompt (key == 't' ? PromptKind::AddTracker : PromptKind::RemoveTracker,
					std::string (key == 't' ? i2p::i18n::tr ("add I2P tracker URL: ")
											: i2p::i18n::tr ("remove I2P tracker URL: ")));
				return;
			}
			case 'p':
			case 'P': ToggleSelected (); return;
			case 'R': ReannounceSelected (); return;
			case 'V':
			{
				if (!RequireTorrentTunnel ()) return;
				auto id = CurrentSelectedId ();
				if (id < 0)
				{
					SetStatus ("select a torrent first", true);
					return;
				}
				SendTorrentCommand ("TORRENT-RECHECK " + std::to_string (m_TorrentTunnel) + " " + std::to_string (id));
				return;
			}
			case 'd': RemoveSelected (false); return;
			case 'D': RemoveSelected (true); return;
			case 24: // Ctrl-X: session-wide removal, keeping local data
				RemoveAllTorrents (false);
				return;
			case 4: // Ctrl-D: session-wide removal with local data
				RemoveAllTorrents (true);
				return;
			case 'm':
			{
				const auto * item = SelectedTorrent ();
				if (!item || item->id <= 0 || !m_ListPage.revision || !m_ListPage.count) return;
				if (!m_Marked.erase (item->id))
				{
					if (m_Marked.size () == 16)
						SetStatus ("Selection limit: 16", true);
					else if (!ui::MarkTransfer (m_Marked, item->id, item->name, item->hash))
						SetStatus ("selected torrent changed; edit cancelled", true);
				}
				m_Dirty = true;
				return;
			}
			case 'M':
				m_Marked.clear ();
				m_Dirty = true;
				return;
			case '+':
			case '-':
			{
				if (!RequireTorrentTunnel ()) return;
				if (m_Marked.empty () || !m_ListPage.revision)
				{
					SetStatus ("select a torrent first", true);
					return;
				}
				m_PendingBatch = "TORRENT-BATCH " + std::to_string (m_TorrentTunnel) + " "
					+ std::to_string (m_ListPage.revision) + (key == '+' ? " start" : " stop");
				for (const auto & entry : m_Marked) m_PendingBatch += " " + std::to_string (entry.first);
				BeginPrompt (PromptKind::ConfirmBatch,
					std::string (key == '+' ? i2p::i18n::tr ("Start selected? ") : i2p::i18n::tr ("Stop selected? "))
						+ std::to_string (m_Marked.size ()) + " " + std::string (i2p::i18n::tr ("[y/N] ")));
				return;
			}
			case 'x':
			case 'X':
				if (!Current ().Filter ().empty () || Current ().MarkedCount () || !m_TorrentFilter.empty ()
					|| !m_Marked.empty ())
					SetStatus ("Use m and +/- for selected transfers", true);
				else if (RequireTorrentTunnel ())
					SendTorrentCommand ("TORRENT-START-ALL " + std::to_string (m_TorrentTunnel));
				return;
			case 'z':
			case 'Z':
				if (!Current ().Filter ().empty () || Current ().MarkedCount () || !m_TorrentFilter.empty ()
					|| !m_Marked.empty ())
					SetStatus ("Use m and +/- for selected transfers", true);
				else if (RequireTorrentTunnel ())
					SendTorrentCommand ("TORRENT-STOP-ALL " + std::to_string (m_TorrentTunnel));
				return;
			case 18: // Ctrl-R
				if (!Current ().Filter ().empty () || Current ().MarkedCount () || !m_TorrentFilter.empty ()
					|| !m_Marked.empty ())
					SetStatus ("Clear the filter and selection before a session action", true);
				else if (RequireTorrentTunnel ())
					SendTorrentCommand ("TORRENT-REANNOUNCE-ALL " + std::to_string (m_TorrentTunnel));
				return;
			default: break;
			}
		}
	}

	if (m_Tab == Tab::Config && m_ConfigLoaded && !m_Config.empty ())
	{
		m_ConfigSelection = std::min (m_ConfigSelection, m_Config.size () - 1);
		if (key == terminal::KEY_UP && m_ConfigSelection)
		{
			--m_ConfigSelection;
			m_Dirty = true;
			return;
		}
		if (key == terminal::KEY_DOWN && m_ConfigSelection + 1 < m_Config.size ())
		{
			++m_ConfigSelection;
			m_Dirty = true;
			return;
		}
		if (key == terminal::KEY_PPAGE)
		{
			m_ConfigSelection = m_ConfigSelection > 10 ? m_ConfigSelection - 10 : 0;
			m_Dirty = true;
			return;
		}
		if (key == terminal::KEY_NPAGE)
		{
			m_ConfigSelection = std::min (m_Config.size () - 1, m_ConfigSelection + 10);
			m_Dirty = true;
			return;
		}
		if (key == terminal::KEY_HOME)
		{
			m_ConfigSelection = 0;
			m_Dirty = true;
			return;
		}
		if (key == terminal::KEY_END)
		{
			m_ConfigSelection = m_Config.size () - 1;
			m_Dirty = true;
			return;
		}
		if (key == terminal::KEY_ENTER || key == '\r' || key == '\n' || key == 'e' || key == 'E')
		{
			const auto & option = m_Config[m_ConfigSelection];
			if (!option.Live ())
			{
				SetStatus (std::string (i2p::i18n::tr ("Change failed")) + ": restart-required", true);
				return;
			}
			if (!m_Connected)
			{
				SetStatus ("daemon is not connected", true);
				return;
			}
			m_ConfigKey = option.name;
			m_ConfigProposal.clear ();
			m_ConfigTicket.clear ();
			m_ConfigPreview = option.name + "\n" + std::string (i2p::i18n::tr ("current")) + ": " + option.value;
			BeginPrompt (PromptKind::ConfigValue, std::string (i2p::i18n::tr ("Value")) + ": ", option.value);
			return;
		}
	}

	if ((m_Tab == Tab::Status || m_Tab == Tab::Connections) && (key == 't' || key == 'T'))
	{
		BeginTransitPrompt ();
		return;
	}

	if (m_Tab == Tab::Logs)
	{
		if (key == 'D')
		{
			std::string payload;
			if (!Request ("LOG-WINDOWS", payload)) return;
			const auto fields = ParseFieldMap (payload);
			constexpr std::array names { "NTCP2", "SSU2", "netDb", "Tunnel", "I2PSnark", "SAM", "I2CP", "Streaming" };
			m_WindowPreview = i2p::i18n::tr ("Fixed events only. Level / seconds left");
			for (size_t i = 0; i < names.size (); ++i)
				m_WindowPreview += " | " + std::to_string (i) + " " + names[i] + " "
					+ MapValue (fields, "window." + std::to_string (i));
			m_WindowPreview += " | 3 warn, 4 info, 5 debug";
			BeginPrompt (PromptKind::LogWindow, "component level seconds (0-900): ");
			return;
		}
		if (key == 'e' || (m_ShowEvents && key == 'x'))
		{
			if (key == 'e')
				m_ShowEvents = !m_ShowEvents;
			else
				m_EventFloor = ToU64 (Field ("events.cursor"));
			m_Scroll = 0;
			m_Dirty = true;
			return;
		}
		if (key == '/')
		{
			BeginPrompt (PromptKind::LogFilter, "filter log text: ", m_LogFilter);
			return;
		}
		if (key == 'c' || key == 'C')
		{
			m_LogFilter.clear ();
			m_Scroll = 0;
			SetStatus ("log filter cleared", false);
			return;
		}
		if (key == 'L')
		{
			CycleDaemonLogLevel ();
			return;
		}
		if (key == 'O')
		{
			SendAdminCommand ("ADMIN LOG-REOPEN");
			return;
		}
	}

	if (m_Tab == Tab::NetDb && (key == 't' || key == 'T'))
	{
		m_ShowTrust = !m_ShowTrust;
		m_ShowAccess = false;
		m_TrustOffset = 0;
		m_Trust.clear ();
		m_NetDbScroll = 0;
		m_NextTabRefresh = std::chrono::steady_clock::now ();
		m_NextNetDbList = m_NextTabRefresh;
		return;
	}
	if (m_Tab == Tab::NetDb && m_ShowTrust)
	{
		if (key == 'K')
		{
			m_ShowAccess = !m_ShowAccess;
			m_Trust.clear ();
			m_AccessIndex = 0;
			m_NetDbScroll = 0;
			m_NextTabRefresh = std::chrono::steady_clock::now ();
			return;
		}
		if (m_ShowAccess)
		{
			if (key == '[' && m_AccessIndex) --m_AccessIndex;
			if (key == ']' && m_AccessIndex + 1 < ToU64 (MapValue (m_Trust, "count"))) ++m_AccessIndex;
			if (key == 'I')
				BeginPrompt (PromptKind::ConfirmAccessImport, "Import private lease-access for this run? [y/N] ");
			if (key == 'X')
			{
				const auto prefix = "key." + std::to_string (m_AccessIndex);
				m_AccessTicket = MapValue (m_Trust, prefix + ".ticket");
				if (i2p::tui::TunnelTicket (m_AccessTicket))
					BeginPrompt (PromptKind::ConfirmAccessRevoke,
						i2p::i18n::tr ("Revoke access for %s? [y/N] ", MapValue (m_Trust, prefix + ".alias").c_str ()));
			}
			m_Dirty = true;
			return;
		}
		switch (key)
		{
		case '[':
			if (m_TrustOffset >= 6) m_TrustOffset -= 6;
			m_Trust.clear ();
			m_NetDbScroll = 0;
			m_NextTabRefresh = std::chrono::steady_clock::now ();
			return;
		case ']':
			if (m_TrustOffset + 6 < ToU64 (MapValue (m_Trust, "total"))) m_TrustOffset += 6;
			m_Trust.clear ();
			m_NetDbScroll = 0;
			m_NextTabRefresh = std::chrono::steady_clock::now ();
			return;
		case 'J':
		case 'Y':
			m_SaveFamily = key == 'Y';
			m_PreviousFamily = MapValue (m_Trust, m_SaveFamily ? "savedMembership" : "membership");
			if (m_PreviousFamily.empty ()) m_PreviousFamily = "-";
			if (m_PreviousFamily == "-" || i2p::data::IsLocalFamilyName (m_PreviousFamily))
				BeginPrompt (PromptKind::FamilyName, "Installed family (- to leave): ");
			return;
		case 'b':
		case 'B':
		case 'u':
		case 'U':
		case 'f':
		case 'n':
		case 'N': return;
		default: break;
		}
	}
	if (m_Tab == Tab::NetDb
		&& (key == '[' || key == ']' || key == 'f'
			|| (m_NetDbView == NetDbView::Routers && (key == ',' || key == '.'))))
	{
		if (key == 'f' || key == ',' || key == '.')
		{
			if (key == ',')
				m_DirectorySignature = (m_DirectorySignature + 1) % i2p::tui::RouterFilter::signatures.size ();
			else if (key == '.')
				m_DirectoryCrypto = (m_DirectoryCrypto + 1) % i2p::tui::RouterFilter::encryption.size ();
			else
				m_DirectoryFilter
					= i2p::tui::NextDirectoryFilter (m_NetDbView == NetDbView::Routers, m_DirectoryFilter);
			m_DirectoryOffset = 0;
			m_DirectoryRevision = m_DirectoryTotal = 0;
		}
		else if (key == '[' && m_DirectoryOffset >= 200)
			m_DirectoryOffset -= 200;
		else if (key == ']' && m_DirectoryRevision && m_DirectoryOffset + 200 < m_DirectoryTotal)
			m_DirectoryOffset += 200;
		else
			return;
		m_Scroll = 0;
		m_NetDbScroll = 0;
		m_NetDbRoutersLoaded = m_NetDbLeaseSetsLoaded = false;
		m_NextNetDbList = std::chrono::steady_clock::now ();
		return;
	}
	if (m_Tab == Tab::NetDb && (key == 'n' || key == 'N'))
	{
		m_DirectoryOffset = m_DirectoryRevision = m_DirectoryTotal = 0;
		m_DirectoryFilter = "all";
		m_DirectorySignature = m_DirectoryCrypto = 0;
		m_NetDbRoutersLoaded = m_NetDbLeaseSetsLoaded = false;
		m_NetDbView = m_NetDbView == NetDbView::Routers ? NetDbView::LeaseSets : NetDbView::Routers;
		m_Scroll = 0;
		m_NetDbScroll = 0;
		m_NextNetDbList = std::chrono::steady_clock::now ();
		SetStatus (std::string (m_NetDbView == NetDbView::Routers ? i2p::i18n::tr ("netDb: router directory")
																  : i2p::i18n::tr ("netDb: LeaseSet directory")),
			false);
		return;
	}

	if (m_Tab == Tab::Services && !m_ServiceDetail.empty ())
	{
		if (key == 'r' && !m_TLSService.empty ())
		{
			int height = 0, width = 0;
			terminal::Dimensions (height, width);
			if (height < 12 || width < 68) return SetStatus ("Terminal too small", true);
			std::string payload;
			if (!Request ("ADMIN TUNNEL-TLS-PREVIEW " + m_TLSService, payload)) return;
			const auto result = ui::ServiceReply (payload, "listener.result");
			if (result == "accepted") return SetStatus ("Pending", false);
			if (result.size () != 96 || result.find_first_not_of ("0123456789abcdef") != result.npos)
				return SetStatus ("Profile unavailable or invalid", true);
			m_TLSApply = result.substr (0, 32);
			m_TLSService.clear ();
			m_ServiceHeading = i2p::i18n::tr ("New TLS certificate");
			m_ServiceDetail = SanitizeText (m_TLSName) + "  SHA-256  " + std::string (result.substr (32));
			m_TLSName.clear ();
			BeginPrompt (PromptKind::ConfirmListenerTLS, "Replace listener certificate? [y/N] ");
		}
		if (key == 27)
		{
			m_TLSService.clear ();
			m_TLSName.clear ();
			m_ServiceDetail.clear ();
			m_ServiceHeading.clear ();
			m_Dirty = true;
		}
		return;
	}
	if (m_Tab == Tab::Services && !m_GroupAction.empty ())
	{
		m_Dirty = true;
		int height = 0, width = 0;
		terminal::Dimensions (height, width);
		if (key != 27 && (height < 11 || width < 40))
		{
			SetStatus ("Terminal too small", true);
			return;
		}
		const size_t first = m_Review.results.size ();
		const size_t end = m_Review.End (m_ServiceGroup, ServiceGroupKey);
		if (key == 27)
		{
			m_GroupAction.clear ();
			m_ServiceGroup.clear ();
			m_Review.results.clear ();
		}
		else if (key == terminal::KEY_DOWN && m_GroupPosition + 1 < end)
			++m_GroupPosition;
		else if (key == terminal::KEY_UP && m_GroupPosition)
			--m_GroupPosition;
		else if (key == 'a' && end > first && m_GroupPosition + 1 == end)
			BeginPrompt (PromptKind::ConfirmServiceBatch, "Confirm? [y/N] ");
		return;
	}
	if (m_Tab == Tab::Services && m_TunnelReport.Ticket ())
	{
		if (key == 27)
			m_TunnelReport = { };
		else if (!m_TunnelReport.Complete ()) return;
		else if (key == terminal::KEY_DOWN && m_TunnelPosition + 1 < m_TunnelReport.Entries ().size ())
			++m_TunnelPosition;
		else if (key == terminal::KEY_UP && m_TunnelPosition > 0)
			--m_TunnelPosition;
		else if (key == 'a' && m_TunnelReport.Preview ())
			BeginPrompt (PromptKind::ConfirmReloadTunnels, "Reload tunnel configuration? [y/N] ");
		m_Dirty = true;
		return;
	}
	if (m_Tab == Tab::Services)
	{
		if (key == 'u' || key == 'U')
		{
			int height = 0, width = 0;
			terminal::Dimensions (height, width);
			if (height < 14 || width < 68) return SetStatus ("Terminal too small", true);
			const auto * item = key == 'u' ? SelectedTunnelService () : nullptr;
			if (key == 'u' && (!item || item->kind != "httpproxy"))
				return SetStatus ("Profile unavailable or invalid", true);
			const std::string target = item ? item->ticket : "main";
			const std::string heading
				= item ? SanitizeText (item->name) : std::string (i2p::i18n::tr ("Main HTTP proxy"));
			std::string payload;
			if (!Request ("ADMIN HTTP-AGENT " + target, payload)) return;
			const auto result = ui::ServiceReply (payload, "agent.result");
			if (result == "accepted") return SetStatus ("Pending", false);
			const auto state = i2p::tui::HTTPAgent::Parse (result, true);
			if (!state || (target != "main" && state->ticket != target))
				return SetStatus ("Profile unavailable or invalid", true);
			m_AgentApply.assign (state->ticket);
			m_ServiceHeading = heading;
			const std::string external (i2p::i18n::tr ("Exit proxy"));
			m_ServiceDetail = "I2P (" + AgentLabel (state->first) + ")  1 " + AgentLabel ("anonymous") + "  2 "
				+ AgentLabel ("browser") + "  3 " + AgentLabel ("omit") + "     " + external + " ("
				+ AgentLabel (state->second) + ")  4 " + AgentLabel ("anonymous") + "  5 " + AgentLabel ("browser")
				+ "  6 " + AgentLabel ("omit");
			return BeginPrompt (PromptKind::ChooseAgent, "Select profile (1-6): ");
		}
		if (key == 'g' || key == 'G')
		{
			int height = 0, width = 0;
			terminal::Dimensions (height, width);
			if (height < 12 || width < 68) return SetStatus ("Terminal too small", true);
			const auto * item = key == 'g' ? SelectedTunnelService () : nullptr;
			if (key == 'g' && !item) return;
			const std::string target = item ? item->ticket : "main";
			const std::string heading
				= item ? SanitizeText (item->name) : std::string (i2p::i18n::tr ("Main HTTP proxy"));
			std::string payload;
			if (!Request ("ADMIN HTTP-GZIP " + target, payload)) return;
			const auto result = ui::ServiceReply (payload, "gzip.result");
			if (result == "accepted") return SetStatus ("Pending", false);
			const auto state = i2p::tui::HTTPGzipReport::Parse (result);
			if (!state || (target != "main" && state->ticket != target))
				return SetStatus ("Profile unavailable or invalid", true);
			m_GzipApply = state->enabled ? "off:" : "on:";
			m_GzipApply += state->ticket;
			m_ServiceHeading = heading;
			m_ServiceDetail = std::string (i2p::i18n::tr ("Plain / gzip bytes")) + "  " + std::string (state->plain)
				+ " / " + std::string (state->encoded) + "  "
				+ std::string (i2p::i18n::tr ("Compression can reveal content size. New requests only."));
			if (state->enabled)
				BeginPrompt (PromptKind::ConfirmHTTPGzip, "Disable HTTP gzip? [y/N] ");
			else
				BeginPrompt (PromptKind::ConfirmHTTPGzip, "Enable HTTP gzip? [y/N] ");
			return;
		}
		if (key == 'P') return ReadPools (0);
		if ((key == '[' && m_ServiceOffset > 0) || (key == ']' && m_ServiceOffset + 16 < m_ServiceTotal))
		{
			m_ServiceOffset += key == '[' ? -16 : 16;
			m_Scroll = m_ServiceSelection = 0;
			m_TunnelServices.clear ();
			RefreshSoon ();
			return;
		}
		if (key == 10 || key == 13)
		{
			if (const auto * service = SelectedTunnelService (); service && service->kind == "torrents")
				SelectTab (Tab::Torrents);
			return;
		}
		const int count = static_cast<int> (m_TunnelServices.size ());
		const int page = std::max (1, m_ServiceVisible);
		switch (key)
		{
		case terminal::KEY_UP:
			if (m_ServiceSelection > 0) --m_ServiceSelection;
			EnsureServiceSelectionVisible (page);
			return;
		case terminal::KEY_DOWN:
			if (m_ServiceSelection + 1 < count) ++m_ServiceSelection;
			EnsureServiceSelectionVisible (page);
			return;
		case terminal::KEY_PPAGE:
			m_ServiceSelection = std::max (0, m_ServiceSelection - page);
			EnsureServiceSelectionVisible (page);
			return;
		case terminal::KEY_NPAGE:
			m_ServiceSelection = std::min (std::max (0, count - 1), m_ServiceSelection + page);
			EnsureServiceSelectionVisible (page);
			return;
		case terminal::KEY_HOME:
			m_ServiceSelection = 0;
			EnsureServiceSelectionVisible (page);
			return;
		case terminal::KEY_END:
			m_ServiceSelection = std::max (0, count - 1);
			EnsureServiceSelectionVisible (page);
			return;
		case 'p':
		{
			const auto * item = SelectedTunnelService ();
			if (!item || !i2p::tui::IsPublicIdentityArtServiceKind (item->kind)
				|| !i2p::tui::AddressLabel (item->destination) || !i2p::tui::TunnelTicket (item->ticket))
				return;
			LoadIdentityArt (i2p::tui::IdentityArtSubject::Service, item->ticket, item->destination);
			return;
		}
		case 'o':
		{
			const auto * item = SelectedTunnelService ();
			if (!item) return;
			std::string reply;
			if (!Request ("TUNNEL-OFFLINE " + item->ticket, reply)) return;
			const auto state = MapValue (ParseFieldMap (reply), "offline");
			auto warning = OfflineWarning (state);
			if (state == "valid")
				SetStatus ("Offline signature valid", false);
			else if (!warning.empty ())
				SetStatus (warning, true);
			else
				SetStatus ("Profile unavailable or invalid", true);
			return;
		}
		case 'c':
		{
			const auto * item = SelectedTunnelService ();
			if (!item) return;
			// A certificate review grants no authority over the next
			// service, even when the new query fails or shows backend TLS.
			m_TLSName.clear ();
			m_TLSService.clear ();
			m_TLSApply.clear ();
			m_AgentApply.clear ();
			m_GzipApply.clear ();
			const bool backend = item->kind == "server" || item->kind == "http" || item->kind == "irc"
				|| item->kind == "httpbidirserver";
			if (!backend && item->kind != "tlsclient" && item->kind != "tlsircclient") return;
			std::string reply;
			if (!Request ("TUNNEL-CERT " + item->ticket, reply)) return;
			const auto value = MapValue (ParseFieldMap (reply), "certificate");
			const auto fields = Split (value, '|');
			if (backend)
			{
				std::string detail;
				if (value == "backend|off|idle")
					detail = i2p::i18n::tr ("Backend TLS disabled");
				else if (fields.size () == 3 && fields[0] == "backend"
					&& (fields[1] == "private" || fields[1] == "system"))
				{
					std::string_view result;
					if (fields[2] == "idle")
						result = i2p::i18n::tr ("No connection result yet");
					else if (fields[2] == "setup")
						result = i2p::i18n::tr ("Cannot configure backend TLS");
					else if (fields[2] == "connect")
						result = i2p::i18n::tr ("Backend TCP connection failed");
					else if (fields[2] == "timeout")
						result = i2p::i18n::tr ("TLS handshake timed out");
					else if (fields[2] == "handshake")
						result = i2p::i18n::tr ("TLS handshake failed");
					else if (fields[2] == "trust")
						result = i2p::i18n::tr ("Certificate chain rejected");
					else if (fields[2] == "time")
						result = i2p::i18n::tr ("Certificate outside validity period");
					else if (fields[2] == "identity")
						result = i2p::i18n::tr ("Certificate name or IP mismatch");
					else if (fields[2] == "verified")
						result = i2p::i18n::tr ("Last connection verified");
					if (!result.empty ())
					{
						detail = fields[1] == "private" ? i2p::i18n::tr ("Configured CA bundle")
														: i2p::i18n::tr ("Default trust store");
						detail += " · ";
						detail += result;
					}
				}
				if (detail.empty ()) return SetStatus ("Profile unavailable or invalid", true);
				m_ServiceHeading = std::string (i2p::i18n::tr ("Backend TLS")) + " · Esc";
				m_ServiceDetail = std::move (detail);
				m_Dirty = true;
				return;
			}
			if (fields.size () != 2 || fields[1].size () != 64
				|| fields[1].find_first_not_of ("0123456789abcdef") != std::string_view::npos)
			{
				SetStatus ("Profile unavailable or invalid", true);
				return;
			}
			const auto state = fields[0] == "current" ? i2p::i18n::tr ("current")
				: fields[0] == "soon"				  ? i2p::i18n::tr ("expires within 30 days")
													  : i2p::i18n::tr ("outside validity window");
			m_ServiceHeading = "TLS SHA-256 · Esc · " + std::string (state);
			if (item->running)
			{
				m_TLSService = item->ticket;
				m_TLSName = item->name;
				m_ServiceHeading += " · ";
				m_ServiceHeading += i2p::i18n::tr ("r review renewal");
			}
			m_ServiceDetail = fields[1];
			m_Dirty = true;
			return;
		}
		case 'b':
		{
			const auto * item = SelectedTunnelService ();
			if (!item || !item->controllable) return;
			auto found = std::ranges::find (m_ServiceGroup, item->name, &TunnelServiceRow::name);
			if (found != m_ServiceGroup.end ())
				m_ServiceGroup.erase (found);
			else if (m_ServiceGroup.size () < i2p::tui::ServiceReview::Limit)
				m_ServiceGroup.push_back (*item);
			else
				SetStatus ("Selection limit: 64", true);
			m_Dirty = true;
			return;
		}
		case 'B':
			m_ServiceGroup.clear ();
			m_Dirty = true;
			return;
		case '+':
		case '-':
		case 'R':
			if (m_ServiceGroup.empty ()) return;
			std::stable_sort (m_ServiceGroup.begin (), m_ServiceGroup.end (),
				[] (const auto & a, const auto & b) { return ServiceGroupKey (a) < ServiceGroupKey (b); });
			for (size_t i = 16; i < m_ServiceGroup.size (); ++i)
				if (!ServiceGroupKey (m_ServiceGroup[i]).empty ()
					&& ServiceGroupKey (m_ServiceGroup[i]) == ServiceGroupKey (m_ServiceGroup[i - 16]))
					return SetStatus ("Batch unavailable. Refresh before retrying.", true);
			m_GroupAction = key == '+' ? "start" : key == '-' ? "stop" : "restart";
			m_GroupPosition = 0;
			m_Dirty = true;
			return;
		case 's':
		case 'S': BeginTunnelServicePrompt (true); return;
		case 'd': BeginPrompt (PromptKind::RetireName, "Managed service name: "); return;
		case 'm': BeginPrompt (PromptKind::ManagedName, "Managed service name: "); return;
		case 'H': BeginReloadTunnelsPrompt (); return;
		case 'x':
		case 'X': BeginTunnelServicePrompt (false); return;
		case 'k':
		case 'K':
			BeginPrompt (
				PromptKind::ServiceSet, i2p::i18n::tr ("Service id and state (sam|bob|i2cp|i2pcontrol ON|OFF): "));
			return;
		default: break;
		}
	}

	if (m_Tab == Tab::NetDb && !m_ShowTrust && key == 'Z')
	{
		BeginPrompt (PromptKind::ConfirmExportReseed, "Create i2preseed.zip here? [y/N] ");
		return;
	}
	if (m_Tab == Tab::NetDb && !m_ShowTrust && key == 'X')
	{
		m_PendingReseed = MapValue (m_NetDb, "netdb.reseed.request");
		if (i2p::tui::TunnelTicket (m_PendingReseed))
			BeginPrompt (PromptKind::ConfirmCancelReseed, "Cancel this reseed before import? [y/N] ");
		else
			SetStatus ("No cancellable reseed", true);
		return;
	}
	if (m_Tab == Tab::NetDb && !m_ShowTrust && (key == 'i' || key == 'I'))
	{
		BeginPrompt (PromptKind::ConfirmLocalReseed, "Import signed i2preseed.su3 from the data directory? [y/N] ");
		return;
	}
	if (m_Tab == Tab::NetDb && !m_ShowTrust && (key == 'e' || key == 'E'))
	{
		BeginReseedPrompt ();
		return;
	}

	if (m_Tab == Tab::Destinations && key == '/')
	{
		m_BookOrigin = 'a';
		BeginPrompt (PromptKind::BookPrefix, BookSourcePrompt (m_BookOrigin));
		return;
	}
	if (m_Tab == Tab::Destinations && (key == 'I' || key == 'E'))
	{
		if (key == 'I')
			BeginPrompt (PromptKind::HostsInput, "Local .txt file here: ", "hosts.txt");
		else
			BeginPrompt (PromptKind::HostsFilter, "a all, f feeds, u other + prefix or *: ", "a *");
		return;
	}
	if (m_Tab == Tab::Destinations && (key == 'c' || key == 'C'))
	{
		OpenConflicts ();
		return;
	}
	if (m_Tab == Tab::Destinations && (key == 'p' || key == 'j'))
	{
		if (key == 'p')
			ReviewAddresses ({ });
		else
			BeginPrompt (PromptKind::AddressChoices, "Alternatives for name.i2p: ");
		return;
	}
	if (m_Tab == Tab::Destinations && (key == 'a' || key == 'A'))
	{
		BeginPrompt (
			PromptKind::AddressAdd, std::string (i2p::i18n::tr ("address name.i2p and full base64 destination: ")));
		return;
	}
	if (m_Tab == Tab::Destinations && (key == 'd' || key == 'D'))
	{
		BeginPrompt (PromptKind::AddressRemove, "address name.i2p to remove: ");
		return;
	}
	if (m_Tab == Tab::Destinations && (key == 'b' || key == 'B'))
	{
		BeginPrompt (PromptKind::AddressBlock, "address name/wildcard.i2p to block from subscriptions: ");
		return;
	}
	if (m_Tab == Tab::Destinations && (key == 'u' || key == 'U'))
	{
		BeginPrompt (PromptKind::AddressUnblock, "address name/wildcard.i2p to unblock: ");
		return;
	}
	if (m_Tab == Tab::Destinations && (key == 's' || key == 'S'))
	{
		BeginPrompt (PromptKind::AddressSubAdd, "address-book subscription URL (http://host/path/hosts.txt): ");
		return;
	}
	if (m_Tab == Tab::Destinations && (key == 'x' || key == 'X'))
	{
		BeginPrompt (PromptKind::AddressSubRemove, "subscription URL to remove: ");
		return;
	}
	if (m_Tab == Tab::NetDb && !m_ShowTrust && (key == 'y' || key == 'Y'))
	{
		m_SybilIncludeAll = key == 'Y';
		BeginPrompt (PromptKind::ConfirmSybilRun,
			m_SybilIncludeAll ? i2p::i18n::tr ("Run Sybil analysis including all routers? [y/N] ")
							  : i2p::i18n::tr ("Run Sybil analysis? [y/N] "));
		return;
	}
	if (m_Tab == Tab::NetDb && (key == 'b' || key == 'B'))
	{
		BeginPrompt (PromptKind::NetDbBan, "base64 router hash to ban until restart: ");
		return;
	}
	if (m_Tab == Tab::NetDb && (key == 'u' || key == 'U'))
	{
		BeginPrompt (PromptKind::NetDbUnban, "base64 router hash to unban: ");
		return;
	}

	if (m_Tab == Tab::Status)
	{
		switch (key)
		{
		case 'U': BeginPrompt (PromptKind::ConfirmHttpReload, "Reload HTTP accounts? [y/N] "); return;
		case 'K': BeginPrompt (PromptKind::ConfirmSamReload, "Reload SAM accounts? [y/N] "); return;
		case 'L': BeginPrompt (PromptKind::ConfirmBlocklistReload, "Reload operator blocklist? [y/N] "); return;
		case 'e':
		case 'E': BeginReseedPrompt (); return;
		case 'o':
		case 'O': BeginOnlinePrompt (); return;
		case 'H': BeginReloadTunnelsPrompt (); return;
		case 'i': LoadIdentityArt (i2p::tui::IdentityArtSubject::Router, { }, Field ("router.hash")); return;
		case 'G': m_RatePeriod = (m_RatePeriod + 1) % (Field ("rates.4.in").empty () ? 7u : 9u); return;
		case 'w':
		case 'W':
		{
			std::string reply;
			if (!Request ("NETWORK-POLICY", reply)) return;
			auto fields = ParseFieldMap (reply);
			auto active = i2p::util::NetworkPlan::Parse (MapValue (fields, "policy.active"));
			auto next = i2p::util::NetworkPlan::Parse (MapValue (fields, "policy.pending"));
			if (!active || !next || MapValue (fields, "policy.locked") != "0")
			{
				SetStatus ("Settings locked or unavailable", true);
				return;
			}
			m_PreviousPlan = i2p::util::NetworkPlan::Parse (MapValue (fields, "policy.previous"));
			if (m_PreviousPlan && (!next->revision || m_PreviousPlan->revision != next->revision - 1))
				m_PreviousPlan.reset ();
			m_ActivePlan = *active;
			m_StoredPlan = m_DraftPlan = *next;
			m_PlanIndex = 0;
			m_Guide = key == 'W';
			m_ObservedRates = MapValue (fields, "policy.observed");
			if (m_ObservedRates.size () > 15 || m_ObservedRates.find_first_not_of ("0123456789/") != std::string::npos)
				m_ObservedRates.clear ();
			EditPlan ();
			return;
		}
		case 'p': SendAdminCommand ("ADMIN PEERTEST 4"); return;
		case 'P': SendAdminCommand ("ADMIN PEERTEST 6"); return;
		case 'D': BeginPrompt (PromptKind::Dashboard, "Order (0 resets): ", m_Prefs.dashboard.Order ()); return;
		case 'J':
			m_ShowQueues = !m_ShowQueues;
			m_Scroll = 0;
			return;
		case 'x':
		case 'X':
			m_RestartPrompt = Field ("restart.generation");
			if (!m_Connected || !i2p::util::SupervisedRestart::ValidGeneration (m_RestartPrompt)
				|| Field ("restart.pending") != "0" || !m_AwaitingRestart.empty ())
			{
				SetStatus ("Supervised restart unavailable", true);
				return;
			}
			if (key == 'x')
				BeginPrompt (PromptKind::ConfirmRestart, "Restart after draining transit tunnels? [y/N] ");
			else
				BeginPrompt (PromptKind::ConfirmRestartNow, "Restart now? Type RESTART to confirm: ");
			return;
		case 's': BeginShutdownPrompt (false); return;
		case 'S': BeginShutdownPrompt (true); return;
		case 'b':
		case 'B': BeginBandwidthPrompt (); return;
		case '%': BeginSharePrompt (); return;
		case 'c':
		case 'C':
			if (SendAdminCommand ("ADMIN SHUTDOWN CANCEL") == CommandDisposition::Ok) m_AwaitingRestart.clear ();
			return;
		default: break;
		}
	}

	switch (key)
	{
	case 'q':
	case 'Q': g_Stop = 1; return;
	case '1': SelectTab (Tab::Status); break;
	case '2': SelectTab (Tab::Peers); break;
	case '3': SelectTab (Tab::Tunnels); break;
	case '4': SelectTab (Tab::Torrents); break;
	case '5': SelectTab (Tab::NetDb); break;
	case '6': SelectTab (Tab::Logs); break;
	case 'v':
	case 'V': SelectTab (Tab::Services); break;
	case '7':
	case '?':
		SelectTab (Tab::Help);
		break;
	case '8': SelectTab (Tab::Destinations); break;
	case '9': SelectTab (Tab::Config); break;
	case '0': SelectTab (Tab::Connections); break;
	case '\t':
	{
		auto next = (static_cast<int> (m_Tab) + 1) % static_cast<int> (TAB_NAMES.size ());
		SelectTab (static_cast<Tab> (next));
		break;
	}
	case terminal::KEY_RIGHT:
	{
		auto next = (static_cast<int> (m_Tab) + 1) % static_cast<int> (TAB_NAMES.size ());
		SelectTab (static_cast<Tab> (next));
		break;
	}
	case terminal::KEY_LEFT:
	{
		auto previous = (static_cast<int> (m_Tab) + static_cast<int> (TAB_NAMES.size ()) - 1)
			% static_cast<int> (TAB_NAMES.size ());
		SelectTab (static_cast<Tab> (previous));
		break;
	}
	case 'r':
	{
		RefreshSoon ();
		if (!m_Connected) m_NextConnect = m_NextRefresh;
		if (m_Tab == Tab::Torrents) ScheduleTorrentRefresh (true);
		m_Dirty = true;
		return;
	}
	case 'l':
		if (m_LogLevel > eLogCritical)
			--m_LogLevel;
		else
			m_LogLevel = eLogDebug;
		break;
	case terminal::KEY_UP:
		if (m_Tab == Tab::NetDb)
		{
			auto & scroll = (m_ShowTrust || NetDbOverviewVisible ()) ? m_NetDbScroll : m_Scroll;
			if (scroll > 0) --scroll;
		}
		else if (m_Tab == Tab::Status || m_Tab == Tab::Config || m_Tab == Tab::Destinations || m_Tab == Tab::Connections
			|| m_Tab == Tab::Services)
		{
			if (m_Scroll > 0) --m_Scroll;
		}
		else
			m_Scroll = terminal::AdvanceScroll (m_Scroll, 1);
		m_Dirty = true;
		return;
	case terminal::KEY_DOWN:
		if (m_Tab == Tab::NetDb)
		{
			auto & scroll = (m_ShowTrust || NetDbOverviewVisible ()) ? m_NetDbScroll : m_Scroll;
			scroll = terminal::AdvanceScroll (scroll, 1);
		}
		else if (m_Tab == Tab::Status || m_Tab == Tab::Config || m_Tab == Tab::Destinations || m_Tab == Tab::Connections
			|| m_Tab == Tab::Services)
			m_Scroll = terminal::AdvanceScroll (m_Scroll, 1);
		else if (m_Scroll > 0)
			--m_Scroll;
		m_Dirty = true;
		return;
	case terminal::KEY_PPAGE:
		if (m_Tab == Tab::NetDb)
		{
			auto & scroll = (m_ShowTrust || NetDbOverviewVisible ()) ? m_NetDbScroll : m_Scroll;
			scroll = std::max (0, scroll - 10);
		}
		else if (m_Tab == Tab::Status || m_Tab == Tab::Config || m_Tab == Tab::Destinations || m_Tab == Tab::Connections
			|| m_Tab == Tab::Services)
			m_Scroll = std::max (0, m_Scroll - 10);
		else
			m_Scroll = terminal::AdvanceScroll (m_Scroll, 10);
		m_Dirty = true;
		return;
	case terminal::KEY_NPAGE:
		if (m_Tab == Tab::NetDb)
		{
			auto & scroll = (m_ShowTrust || NetDbOverviewVisible ()) ? m_NetDbScroll : m_Scroll;
			scroll = terminal::AdvanceScroll (scroll, 10);
		}
		else if (m_Tab == Tab::Status || m_Tab == Tab::Config || m_Tab == Tab::Destinations || m_Tab == Tab::Connections
			|| m_Tab == Tab::Services)
			m_Scroll = terminal::AdvanceScroll (m_Scroll, 10);
		else if (m_Scroll > 10)
			m_Scroll -= 10;
		else
			m_Scroll = 0;
		m_Dirty = true;
		return;
	case terminal::KEY_HOME:
		if (m_Tab == Tab::NetDb)
		{
			auto & scroll = (m_ShowTrust || NetDbOverviewVisible ()) ? m_NetDbScroll : m_Scroll;
			scroll = 0;
		}
		else if (m_Tab == Tab::Peers || m_Tab == Tab::Tunnels || m_Tab == Tab::Logs)
			// These views anchor at the newest/bottom row; a large offset
			// clamps to the first row when drawn.
			m_Scroll = INT_MAX;
		else
			m_Scroll = 0;
		m_Dirty = true;
		return;
	case terminal::KEY_END:
		if (m_Tab == Tab::NetDb)
		{
			auto & scroll = (m_ShowTrust || NetDbOverviewVisible ()) ? m_NetDbScroll : m_Scroll;
			scroll = INT_MAX;
		}
		else if (m_Tab == Tab::Peers || m_Tab == Tab::Tunnels || m_Tab == Tab::Logs)
			m_Scroll = 0;
		else if (m_Tab == Tab::Status || m_Tab == Tab::Config || m_Tab == Tab::Destinations || m_Tab == Tab::Connections
			|| m_Tab == Tab::Services)
			m_Scroll = INT_MAX;
		m_Dirty = true;
		return;
	default: return;
	}
	m_Dirty = true;
}
}

namespace
{
std::string_view ConsoleStatusText (i2p::tui::console::Status status)
{
	using enum i2p::tui::console::Status;
	switch (status)
	{
	case Ok: return i2p::i18n::tr ("Operation confirmed");
	case Unavailable: return i2p::i18n::tr ("Cannot reach the local router");
	case Rejected: return i2p::i18n::tr ("daemon rejected the command");
	case Pending: return i2p::i18n::tr ("Request pending. Refresh before retrying.");
	default: return i2p::i18n::tr ("Outcome unknown, check before retrying");
	}
}

int PrintConsoleReport (const i2p::tui::ClientOptions & options, const i2p::tui::console::Report & report)
{
	using i2p::tui::console::Status;
	const auto & operation = *options.operation;
	std::string output;
	if (options.json) output = report.Json (operation);
	else
	{
		output = operation.Name () + "  ";
		output += ConsoleStatusText (report.Result ());
		output += '\n';
		for (const auto & [key, value] : report.Values ()) output += key + " = " + value + "\n";
	}
	if (std::fwrite (output.data (), 1, output.size (), stdout) != output.size () || std::fflush (stdout) != 0)
		return static_cast<int> (operation.IsWrite () ? Status::Unknown : Status::Unavailable);
	return static_cast<int> (report.Result ());
}

int RunConsoleOperation (const i2p::tui::ClientOptions & options)
{
	using i2p::tui::console::Report;
	using i2p::tui::console::Status;
	using i2p::tui::RequestErrorKind;
	const auto & operation = *options.operation;
	auto exchange = [&] () -> Report
	{
		i2p::tui::Client client (options.socketPath);
		if (g_Stop || !client.Connect () || g_Stop) return Report (Status::Unavailable);
		const auto reply = client.Request (operation.Wire ());
		if (reply) return Report::Read (operation, *reply);
		if (operation.IsWrite () && reply.error ().MayHaveApplied ()) return Report (Status::Unknown);
		switch (reply.error ().kind)
		{
		case RequestErrorKind::Remote: return Report (Status::Rejected);
		case RequestErrorKind::NotConnected:
		case RequestErrorKind::Local: return Report (Status::Unavailable);
		default: return Report (Status::Unknown);
		}
	};
	return PrintConsoleReport (options, exchange ());
}
}

/// @brief Parse options, establish the locale, then own the console.
///
/// Order is load-bearing. Options are resolved (including the `[tui]
/// socket` key from i2pd.conf) before any terminal work, so
/// `--help`/`--version` never require a console. The locale is then
/// established before ncursesw starts. POSIX width calculation and
/// keyboard entry need a UTF-8 locale. Signals publish a stop flag only,
/// which lets the normal shutdown path restore the alternate screen,
/// cursor and input modes instead of dying inside a handler.
///
/// @return EXIT_SUCCESS on a clean exit, EXIT_FAILURE for bad options
/// or an unusable terminal. Single operations also return the receipt
/// status defined in ConsoleReport.h.
/// @post terminal::Shutdown() restored the console before returning.
int main (int argc, char * argv[])
{
#ifdef _WIN32
	(void)argc;
	(void)argv;
	const auto arguments = Utf8Arguments ();
	if (arguments.empty () || arguments.size () > static_cast<std::size_t> (INT_MAX)) return EXIT_FAILURE;
	std::vector<char *> wideArguments;
	try
	{
		wideArguments.reserve (arguments.size ());
		for (const auto & argument : arguments) wideArguments.push_back (const_cast<char *> (argument.c_str ()));
	}
	catch (...)
	{
		return EXIT_FAILURE;
	}
	auto options = i2p::tui::ParseOptions (static_cast<int> (wideArguments.size ()), wideArguments.data ());
#else
	auto options = i2p::tui::ParseOptions (argc, argv);
#endif
	if (!options)
	{
		i2p::i18n::SetLanguage ({ });
		std::fprintf (stderr, "i2pd-tui: %s\n",
			terminal::text::DiagnosticLine (LocalClientErrorText (options.error ())).c_str ());
		return EXIT_FAILURE;
	}
	// Help and pre-terminal diagnostics use the same explicit/environment
	// catalog selection as the interactive console.
	i2p::i18n::SetLanguage (options->language);
	if (options->showHelp)
	{
		std::printf ("OpenI2Pd i2pd-tui %s - %s\n\n", VERSION,
			std::string (i2p::i18n::tr ("local console for the OpenI2Pd router")).c_str ());
		std::printf ("%s\n\n",
			std::string (i2p::i18n::tr ("Usage: i2pd-tui [--socket PATH] [--datadir PATH] [--conf PATH] [--service]"))
				.c_str ());
		auto option = [] (const char * syntax, std::string_view description)
		{ std::printf ("  %-19s %s\n", syntax, std::string (i2p::i18n::tr (description)).c_str ()); };
		option ("--socket ENDPOINT", "local IPC endpoint (Unix socket; Windows pipe name)");
		option ("--datadir PATH", "data directory (default: user data directory)");
		option ("--conf PATH", "i2pd.conf used to read [tui] socket");
		option ("--service", "use the system service data directory");
		option ("--lang LANG", "UI language: en, es, ru, zh-Hans");
		option ("--dashboard=IDS", "Dashboard order (RBPTLC). Omit groups to hide them.");
		option ("--keymap PROFILE", "Choose default, vi or emacs");
		option ("--theme NAME", "auto, dark, light, contrast, mono, terminal, compact");
		option ("--mouse, --no-mouse", "Mouse input");
		option ("--compact", "Hide the navigation rail");
		option ("--ascii", "Use ASCII display");
		option ("--privacy", "Hide details until F11");
		option ("--no-preferences", "Ignore private preferences and disable saving");
		option ("--help", "show this help");
		option ("--version", "show the version");
		option ("--watch-progress", "Observe router progress without a terminal");
		option ("--query NAME", "Read a summary and exit");
		std::puts ("    status info peers tunnels stats diagnostics isolation config netdb\n"
				   "    services destinations torrents torrents:INDEX[:OFFSET:REVISION]");
		option ("--apply ACTION", "Send one administrative request and exit");
		std::puts ("    online:on|off transit:on|off service:ID:on|off peertest:4|6\n"
				   "    share:0..100 bandwidth:K|L|M|N|O|P|X loglevel:LEVEL log-reopen\n"
				   "    reload-http-accounts reload-sam-accounts reload-blocklist\n"
				   "    torrent-start:INDEX:REVISION:ID torrent-stop:INDEX:REVISION:ID");
		option ("--json", "Write one JSON result for --query or --apply");
		return EXIT_SUCCESS;
	}
	if (options->showVersion)
	{
		std::printf ("OpenI2Pd i2pd-tui %s\n", VERSION);
		return EXIT_SUCCESS;
	}

#ifndef _WIN32
	// A closed output pipe can lose a receipt after dispatch.
	// Preserve the exit status without replaying the operation.
	if (options->operation) std::signal (SIGPIPE, SIG_IGN);
#endif
	auto resolved = i2p::tui::ResolveSocket (*options);
	if (!resolved)
	{
		if (options->operation && options->json)
			return PrintConsoleReport (*options, i2p::tui::console::Report (i2p::tui::console::Status::Unavailable));
		std::fprintf (stderr, "i2pd-tui: %s\n",
			terminal::text::DiagnosticLine (LocalClientErrorText (resolved.error ())).c_str ());
		return EXIT_FAILURE;
	}

#ifdef _WIN32
	// Input and output use native wide APIs. Use UTF-8 for CRT character
	// classification where available.
	if (!setlocale (LC_CTYPE, ".UTF-8")) setlocale (LC_CTYPE, "");
	// A console close/logoff would otherwise terminate without restoring
	// the alternate screen and input modes.
	//
	// The handler only publishes g_Stop.
	(void)SetConsoleCtrlHandler (HandleConsoleEvent, TRUE);
#else
	setlocale (LC_CTYPE, "");
	// Multibyte legacy locales may still interpret a UTF-8 key incorrectly.
	if (!terminal::text::HasUtf8Locale ()) (void)setlocale (LC_CTYPE, "C.UTF-8");
	if (!terminal::text::HasUtf8Locale ()) (void)setlocale (LC_CTYPE, "en_US.UTF-8");
	// ncurses owns SIGWINCH and emits KEY_RESIZE after resizing stdscr.
	struct sigaction stopAction { };
	stopAction.sa_handler = HandleStop;
	sigemptyset (&stopAction.sa_mask);
	sigaction (SIGINT, &stopAction, nullptr);
	sigaction (SIGTERM, &stopAction, nullptr);
	sigaction (SIGHUP, &stopAction, nullptr);
#endif

	// ResolveSocket may have loaded [tui] language from configuration.
	// Selecting it again keeps explicit --lang precedence and never
	// changes LC_CTYPE or the already pinned numeric formatting locale.
	i2p::i18n::SetLanguage (resolved->language);

	if (resolved->operation) return RunConsoleOperation (*resolved);
	if (resolved->watchProgress)
	{
		i2p::tui::Client client (resolved->socketPath);
		i2p::tui::ProgressWatch observer;
		std::string_view previous;
		while (!g_Stop)
		{
			uint64_t sequence = 0, stalled = 0;
			if (client.IsConnected () || client.Connect ())
			{
				if (auto reply = client.Request ("PROGRESS"))
				{
					const auto fields = ParseFieldMap (*reply);
					stalled = ToU64 (MapValue (fields, "stalled"), 128);
					if (stalled <= 127) sequence = ToU64 (MapValue (fields, "sequence"));
				}
			}
			const auto reason = observer.Observe (std::chrono::steady_clock::now (), sequence, stalled != 0);
			if (reason != previous)
			{
				if (std::printf ("%.*s %llu\n", static_cast<int> (reason.size ()), reason.data (),
						static_cast<unsigned long long> (sequence))
						< 0
					|| std::fflush (stdout))
					return EXIT_FAILURE;
				previous = reason;
			}
			for (int tick = 0; tick < 10 && !g_Stop; ++tick)
				std::this_thread::sleep_for (std::chrono::milliseconds (200));
		}
		return EXIT_SUCCESS;
	}

	struct TerminalSession
	{
		~TerminalSession () { terminal::Shutdown (); }
	};
	try
	{
		// Restores partial setup as well as a fully initialized session.
		TerminalSession session;
		if (!i2p::tui::terminal::Init ())
		{
			const char * error = i2p::tui::terminal::LastError ();
			// LastError is a backend-owned literal with no peer data.
			const std::string description (
				error ? i2p::i18n::tr (std::string_view (error)) : i2p::i18n::tr ("unable to initialize the terminal"));
			std::fprintf (stderr, "i2pd-tui: %s\n", terminal::text::DiagnosticLine (description).c_str ());
			return EXIT_FAILURE;
		}
		i2p::tui::Theme theme;
		App app (std::move (*resolved), theme);
		return app.Run ();
	}
	catch (...)
	{
		// Avoid printing exception strings that may include a private
		// path, IPC payload or partial prompt in restored scrollback.
		std::fprintf (stderr, "i2pd-tui: %s\n",
			terminal::text::DiagnosticLine (i2p::i18n::tr ("Console interrupted")).c_str ());
		return EXIT_FAILURE;
	}
}
