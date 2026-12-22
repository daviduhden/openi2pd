/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TuiClient.
 *
 * Declares the local IPC client used by i2pd-tui, including
 * command-line parsing, endpoint resolution and a framed request API.
 * Requests return either a payload or a typed transport, protocol or
 * remote error so callers can distinguish recoverable daemon errors
 * from a broken connection.
 */

#ifndef I2PD_TUI_CLIENT_H__
#define I2PD_TUI_CLIENT_H__

#include "Expected.h"
#include "Dashboard.h"
#include "TuiProtocol.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace i2p
{
namespace tui
{
	/// Count UTF-16 code units for the shared ut_comment limits.
	/// Invalid UTF-8, C0/DEL/C1 controls and scalars above U+10FFFF
	/// fail closed with `static_cast<size_t>(-1)`.
	inline size_t Utf16Units (std::string_view text)
	{
		size_t units = 0;
		for (size_t i = 0; i < text.size ();)
		{
			auto ch = static_cast<unsigned char> (text[i++]);
			uint32_t cp = ch;
			size_t extra = 0;
			if (ch < 0x80)
			{
				if (ch < 0x20 || ch == 0x7f) return static_cast<size_t> (-1);
			}
			else if (ch >= 0xC2 && ch <= 0xDF)
			{
				cp = ch & 0x1F;
				extra = 1;
			}
			else if (ch >= 0xE0 && ch <= 0xEF)
			{
				cp = ch & 0x0F;
				extra = 2;
			}
			else if (ch >= 0xF0 && ch <= 0xF4)
			{
				cp = ch & 0x07;
				extra = 3;
			}
			else
				return static_cast<size_t> (-1);
			if (extra > text.size () - i) return static_cast<size_t> (-1);
			for (size_t n = 0; n < extra; ++n)
			{
				auto next = static_cast<unsigned char> (text[i++]);
				if ((next & 0xC0) != 0x80) return static_cast<size_t> (-1);
				cp = (cp << 6) | (next & 0x3F);
			}
			if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000)
				|| cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF) || cp < 0x20
				|| (cp >= 0x7F && cp <= 0x9F))
				return static_cast<size_t> (-1);
			units += cp >= 0x10000 ? 2 : 1;
		}
		return units;
	}

	/// Validate one trimmed `rating author|text` local comment operand.
	/// An empty author is anonymous. A nonempty rating may have empty
	/// text (a rating-only comment); rating 0 still requires nonempty
	/// text, matching the daemon's local-comment store.
	inline bool ValidLocalCommentInput (std::string_view value)
	{
		if (value.size () < 3 || value.size () > 2048 || value[0] < '0' || value[0] > '5' || value[1] != ' ')
			return false;
		const auto separator = value.find ('|');
		if (separator == std::string_view::npos || separator < 2) return false;
		const auto owner = Utf16Units (value.substr (2, separator - 2));
		const auto text = Utf16Units (value.substr (separator + 1));
		if (owner == static_cast<size_t> (-1) || text == static_cast<size_t> (-1) || owner > 32 || text > 512)
			return false;
		if (value[0] == '0' && separator + 1 == value.size ()) return false;
		return true;
	}

	/// Number of decimal digits in a nonnegative integer.
	constexpr size_t DecimalDigits (uint32_t value)
	{
		size_t digits = 1;
		while (value >= 10)
		{
			value /= 10;
			++digits;
		}
		return digits;
	}

	/// Bytes prepended before the command text in one request line.
	inline constexpr size_t REQUEST_LINE_PREFIX_SIZE
		= PROTOCOL_NAME.size () + 1 + DecimalDigits (PROTOCOL_VERSION) + 1;

	/// Whether a command fits the protocol's line ceiling.
	inline constexpr bool RequestLineFits (size_t commandSize)
	{
		return commandSize <= MAX_REQUEST_LINE - REQUEST_LINE_PREFIX_SIZE;
	}

	/// Reconcile the selected comment page after one torrent detail
	/// response. A non-comment `TORRENT-PAGE` response carries a default
	/// comments slice (offset 0) and must not rewind the selected page.
	inline int NextTorrentCommentOffset (int current, bool commentResponse, bool hasComments, uint64_t total,
		uint64_t count, uint64_t offset)
	{
		if (!hasComments || !commentResponse) return current;
		total = std::min<uint64_t> (total, static_cast<uint64_t> (MAX_TORRENT_COMMENT_OFFSET) + 1);
		count = std::min<uint64_t> (count, static_cast<uint64_t> (MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST));
		offset = std::min<uint64_t> (offset, static_cast<uint64_t> (MAX_TORRENT_COMMENT_OFFSET));
		if (count == 0 && total > 0 && offset > 0)
		{
			const auto page = static_cast<uint64_t> (MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST);
			const auto clamped = std::min<uint64_t> (
				((total - 1) / page) * page, static_cast<uint64_t> (MAX_TORRENT_COMMENT_OFFSET));
			return static_cast<int> (clamped);
		}
		return static_cast<int> (offset);
	}

	struct ClientOptions
	{
		std::string socketPath;
		std::string dataDir;
		std::string configPath;
		std::string language;
		bool showHelp = false;
		bool showVersion = false;
		Dashboard dashboard {};
		bool watchProgress = false;
	};

	/*
	 * Parse command line options without depending on the router's
	 * config code. */
	i2p::expected<ClientOptions, std::string> ParseOptions (int argc, char * argv[]);

	/*
	 * Resolve the local IPC endpoint from --socket, the config file, or
	 * the data dir. */
	i2p::expected<ClientOptions, std::string> ResolveSocket (ClientOptions options);

	/// @brief Failure classification for one request.
	///
	/// The distinction matters to callers: Remote means the daemon
	/// understood the verb and rejected it, so the connection is still
	/// usable and the UI can show a status message.
	/// Transport/Protocol/NotConnected mean the channel itself is unusable
	/// and the caller must reconnect before the next request.
	enum class RequestErrorKind
	{
		NotConnected,
		Transport,
		Protocol,
		Remote,
		/// The command was rejected locally (line break or oversized
		/// request line) before anything was sent; the channel stays
		/// usable.
		Local
	};

	struct RequestError
	{
		RequestErrorKind kind;
		std::string message;
		ErrorCode code = ErrorCode::None;
	};

	/// @brief Single-threaded synchronous client for the local TUI
	/// endpoint.
	/// One request may be in flight at a time: the wire protocol has no
	/// request ids, so a caller must not issue a second command before the
	/// previous reply was consumed. The TUI event loop is the only caller,
	/// which is why no internal locking is needed.
	///
	/// Connect resolves a Unix socket (POSIX) or the derived local named
	/// pipe (Windows). Both platforms apply a bounded connect and
	/// per-request deadline; on Windows the server process identity is
	/// additionally verified before the first command.
	///
	/// @warning Not copyable and not safe to share across threads.
	class Client
	{
	public:
		explicit Client (std::string socketPath);
		~Client ();

		Client (const Client &) = delete;
		Client & operator= (const Client &) = delete;

		bool IsConnected () const;
		i2p::expected<void, std::string> Connect ();
		void Disconnect ();

		/*
			 * Send one command and return its response payload. Transport and
			 * protocol failures close the connection and report the matching
			 * kind. A well-formed remote error response keeps the connection
			 * usable and is reported as RequestErrorKind::Remote. A locally
			 * rejected command reports Local without changing the channel.
			 * One absolute deadline bounds the whole write/read exchange, not
			 * each syscall.
			 */
		i2p::expected<std::string, RequestError> Request (std::string_view command);

	private:
		class Impl;
		std::unique_ptr<Impl> m_Impl;
	};
}
}

#endif // I2PD_TUI_CLIENT_H__
