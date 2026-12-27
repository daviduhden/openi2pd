/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: offline export of public, signed RouterInfo records.
 */

#ifndef I2PD_TOOLS_RESEED_HPP
#define I2PD_TOOLS_RESEED_HPP

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include <zlib.h>

#include "FS.h"
#include "Modern.h"
#include "NetDb.hpp"
#include "Random.h"
#include "RouterInfo.h"
#include "ReseedExport.h"
#include "Timestamp.h"
#include "util.h"
#include "firewall.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace i2p::tools::reseed
{
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;
// Export publishes between Minimum and Maximum peer records; Maximum
// bounds an operator-generated sample while Minimum is the core
// bootstrap floor.
inline constexpr size_t Minimum = data::bootstrap::Minimum, Maximum = 100;

namespace detail
{
	inline bool Directory (const fs::path & path)
	{
#ifdef _WIN32
		const auto attributes = GetFileAttributesW (path.c_str ());
		return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)
			&& !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
		std::error_code error;
		return fs::is_directory (fs::symlink_status (path, error));
#endif
	}

	// Inspect the opened leaf. The operator owns the parent hierarchy;
	// reject a symlink/reparse point, directory, hard-linked entry,
	// empty file or one larger than MAX_RI_BUFFER_SIZE. Any failure
	// returns an empty buffer so the caller skips the entry.
	inline Bytes Read (const fs::path & path)
	{
		Bytes bytes;
#ifdef _WIN32
		auto file = CreateFileW (path.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
			FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (file == INVALID_HANDLE_VALUE) return { };
		auto cleanup = modern::ScopeExit ([file] { CloseHandle (file); });
		BY_HANDLE_FILE_INFORMATION info { };
		if (!GetFileInformationByHandle (file, &info) || GetFileType (file) != FILE_TYPE_DISK
			|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
			|| info.nNumberOfLinks != 1 || info.nFileSizeHigh || !info.nFileSizeLow
			|| info.nFileSizeLow > data::MAX_RI_BUFFER_SIZE)
			return { };
		bytes.resize (info.nFileSizeLow);
		DWORD readCount = 0;
		if (!::ReadFile (file, bytes.data (), info.nFileSizeLow, &readCount, nullptr) || readCount != info.nFileSizeLow)
			return { };
#else
		int file = open (path.c_str (), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
		if (file < 0) return { };
		auto cleanup = modern::ScopeExit ([file] { close (file); });
		struct stat info { };
		if (fstat (file, &info) || !S_ISREG (info.st_mode) || info.st_nlink != 1 || info.st_size <= 0
			|| static_cast<uint64_t> (info.st_size) > data::MAX_RI_BUFFER_SIZE)
			return { };
		bytes.resize (static_cast<size_t> (info.st_size));
		size_t offset = 0;
		while (offset < bytes.size ())
		{
			const ssize_t count = read (file, bytes.data () + offset, bytes.size () - offset);
			if (count < 0)
			{
				if (errno == EINTR) continue;
				return { };
			}
			if (count == 0) return { };
			offset += static_cast<size_t> (count);
		}
#endif
		return bytes;
	}

	using Archive = data::bootstrap::Archive;

	inline bool Eligible (
		const data::RouterInfo & peer, const Bytes & bytes, uint64_t now, std::set<std::string> & hosts)
	{
		return data::bootstrap::Eligible (peer, bytes, now, hosts,
			[] (const auto & address)
			{
				firewall::Endpoint endpoint { };
				const auto transport = address.IsNTCP2 () ? firewall::Transport::NTCP2 : firewall::Transport::SSU2;
				return firewall::ValidateEndpoint (
						   util::net::FormatAddress (address.host), address.port, transport, endpoint)
					== firewall::EndpointRejection::None;
			});
	}
}

/// Export one bounded unsigned ZIP into an operator-owned directory.
/// Read only the local public identity and canonical cache leaves.
/// Returns the number of records published or zero on rejection.
/// Filesystems without a no-replace hard-link operation fail closed.
/// Filesystem and provider exceptions propagate to the CLI boundary.
inline size_t Export (const fs::path & root, const fs::path & destination)
{
	const auto cache = root / "netDb";
	const auto parent = destination.has_parent_path () ? destination.parent_path () : fs::path (".");
	if (destination.extension () != ".zip" || !detail::Directory (root) || !detail::Directory (cache)
		|| !detail::Directory (parent))
		return 0;
	const auto local = detail::Read (root / "router.info");
	if (local.empty ()) return 0;
	data::RouterInfo self (local.data (), local.size ());
	if (self.IsUnreachable () || !self.GetRouterIdentity ()) return 0;

	std::vector<fs::path> paths;
	constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-~";
	// Bound the directory walk independently of the selected sample so
	// a large cache cannot make one export scan without limit.
	size_t visited = 0;
	for (char shard : alphabet)
	{
		auto directory = cache / (std::string ("r") + shard);
		if (!detail::Directory (directory)) continue;
		for (const auto & file : fs::directory_iterator (directory))
		{
			if (++visited > 16384) return 0;
			std::string hash;
			if (data::ClassifyRouterInfoFile (file.path ().string (), hash) == data::RouterInfoFileKind::Load
				&& hash.size () == 44 && hash.front () == shard && hash != self.GetIdentHashBase64 ())
				paths.push_back (file.path ());
		}
	}
	const auto now = util::GetMillisecondsSinceEpoch ();
	std::set<std::string> hosts;
	detail::Archive zip;
	while (!paths.empty () && zip.Count () < Maximum)
	{
		std::swap (paths.back (), paths[crypto::RandomBelow (static_cast<uint32_t> (paths.size ()))]);
		auto path = std::move (paths.back ());
		paths.pop_back ();
		auto bytes = detail::Read (path);
		if (bytes.empty ()) continue;
		data::RouterInfo peer (bytes.data (), bytes.size ());
		if (peer.IsUnreachable () || !peer.GetRouterIdentity () || peer.GetIdentHash () == self.GetIdentHash ())
			continue;
		const auto hash = peer.GetIdentHashBase64 ();
		if (path.filename () == "routerInfo-" + hash + ".dat" && detail::Eligible (peer, bytes, now, hosts))
			zip.Add (hash, bytes);
	}
	const auto count = zip.Count ();
	if (count < Minimum) return 0;

	// Link only the finished private archive. An existing output,
	// including a symlink, can never be replaced by this operation.
	const auto stage = parent
		/ (".reseed-" + std::to_string (crypto::RandomUInt32 ()) + "-" + std::to_string (crypto::RandomUInt32 ()) + "-"
			+ std::to_string (crypto::RandomUInt32 ()));
	if (fs::exists (fs::symlink_status (stage))) return 0;
	if (!i2p::fs::AtomicWritePrivate (stage.string (), std::move (zip).Finish ())) return 0;
	auto cleanup = modern::ScopeExit (
		[&]
		{
			std::error_code ignored;
			fs::remove (stage, ignored);
		});
	std::error_code error;
	fs::create_hard_link (stage, destination, error);
	return error ? 0 : count;
}
}

#endif
