/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: offline export of public, signed RouterInfo records.
 */

#ifndef I2PD_TOOLS_RESEED_HPP
#define I2PD_TOOLS_RESEED_HPP

#include <algorithm>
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
#include "Timestamp.h"
#include "util.h"
#include "firewall.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace i2p::tools::reseed
{
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;
inline constexpr size_t Minimum = 50, Maximum = 100;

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

	// Inspect the opened leaf. The operator owns the parent hierarchy.
	inline Bytes Read (const fs::path & path)
	{
		Bytes bytes;
#ifdef _WIN32
		auto file = CreateFileW (path.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr,
			OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (file == INVALID_HANDLE_VALUE) return {};
		auto cleanup = modern::ScopeExit ([file] { CloseHandle (file); });
		BY_HANDLE_FILE_INFORMATION info {};
		if (!GetFileInformationByHandle (file, &info) || GetFileType (file) != FILE_TYPE_DISK
			|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
			|| info.nNumberOfLinks != 1 || info.nFileSizeHigh || !info.nFileSizeLow
			|| info.nFileSizeLow > data::MAX_RI_BUFFER_SIZE) return {};
		bytes.resize (info.nFileSizeLow);
		DWORD readCount = 0;
		if (!::ReadFile (file, bytes.data (), info.nFileSizeLow, &readCount, nullptr)
			|| readCount != info.nFileSizeLow) return {};
#else
		int file = open (path.c_str (), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
		if (file < 0) return {};
		auto cleanup = modern::ScopeExit ([file] { close (file); });
		struct stat info {};
		if (fstat (file, &info) || !S_ISREG (info.st_mode) || info.st_nlink != 1 || info.st_size <= 0
			|| static_cast<uint64_t> (info.st_size) > data::MAX_RI_BUFFER_SIZE) return {};
		bytes.resize (static_cast<size_t> (info.st_size));
		if (read (file, bytes.data (), bytes.size ()) != info.st_size) return {};
#endif
		return bytes;
	}

	// Use a direct, public IPv4 subset. A parser-discarded address
	// makes the whole descriptor unsuitable for verbatim sharing.
	inline bool Eligible (const data::RouterInfo & peer, const Bytes & bytes, uint64_t now,
		std::set<std::string> & hosts)
	{
		if (peer.IsUnreachable () || !peer.GetRouterIdentity () || peer.IsHidden ()
			|| (peer.GetCaps () & data::RouterInfo::eUnreachable) || peer.HasSSUIntroducers ()
			|| !peer.IsPublished (true) || peer.GetVersion () < MAKE_VERSION_NUMBER (0, 9, 59)
			|| peer.GetBandwidthCap () == 'K' || peer.GetCongestion () == data::RouterInfo::eRejectAll
			|| peer.GetTimestamp () > now || now - peer.GetTimestamp () > 60 * 60 * 1000ULL)
			return false;
		const size_t countOffset = peer.GetRouterIdentity ()->GetFullLen () + 8;
		auto addresses = peer.GetAddresses ();
		if (!addresses || countOffset >= bytes.size ()) return false;
		std::set<const data::RouterInfo::Address *> seen;
		std::set<std::string> current;
		for (const auto & address : *addresses)
		{
			if (!address || !seen.insert (address.get ()).second) continue;
			firewall::Endpoint endpoint {};
			const auto transport = address->IsNTCP2 () ? firewall::Transport::NTCP2 : firewall::Transport::SSU2;
			if (!address->published || util::net::IsInReservedRange (address->host)
				|| firewall::ValidateEndpoint (util::net::FormatAddress (address->host), address->port,
					transport, endpoint) != firewall::EndpointRejection::None
				|| hosts.contains (endpoint.address)) return false;
			current.insert (endpoint.address);
		}
		if (current.empty () || seen.size () != bytes[countOffset]) return false;
		hosts.merge (current);
		return true;
	}

	// ZIP32, stored entries with a fixed DOS epoch. Never include a
	// source pathname, filesystem time, user name or archive comment.
	class Archive
	{
		public:
			size_t Count () const { return count; }
			void Add (const std::string & hash, const Bytes & bytes)
			{
				const std::string name = "routerInfo-" + hash + ".dat";
				const auto crc = static_cast<uint32_t> (crc32 (0, bytes.data (), static_cast<uInt> (bytes.size ())));
				const auto offset = static_cast<uint32_t> (output.size ());
				for (auto * target : { &output, &index })
				{
					const bool central = target == &index;
					Put (*target, central ? 0x02014b50 : 0x04034b50);
					if (central) Put (*target, 20, 2);
					Put (*target, 20, 2);
					Put (*target, 0); // flags, method
					Put (*target, 0x00210000); // 1980-01-01
					Put (*target, crc);
					Put (*target, static_cast<uint32_t> (bytes.size ()));
					Put (*target, static_cast<uint32_t> (bytes.size ()));
					Put (*target, static_cast<uint32_t> (name.size ())); // name, no extra
					if (central)
					{
						Put (*target, 0); // comment length, disk
						Put (*target, 0, 2); // internal attributes
						Put (*target, 0); // external attributes
						Put (*target, offset);
					}
					target->append (name);
				}
				output.append (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
				++count;
			}
			std::string Finish () &&
			{
				const auto start = static_cast<uint32_t> (output.size ());
				output.append (index);
				Put (output, 0x06054b50);
				Put (output, 0);
				Put (output, count, 2);
				Put (output, count, 2);
				Put (output, static_cast<uint32_t> (index.size ()));
				Put (output, start);
				Put (output, 0, 2);
				return std::move (output);
			}
		private:
			static void Put (std::string & target, uint32_t value, unsigned width = 4)
			{
				for (unsigned i = 0; i < width; ++i)
				{
					target.push_back (static_cast<char> (value & 255));
					value >>= 8;
				}
			}
			uint32_t count = 0;
			std::string output, index;
	};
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
	if (destination.extension () != ".zip" || !detail::Directory (root)
		|| !detail::Directory (cache) || !detail::Directory (parent)) return 0;
	const auto local = detail::Read (root / "router.info");
	if (local.empty ()) return 0;
	data::RouterInfo self (local.data (), local.size ());
	if (self.IsUnreachable () || !self.GetRouterIdentity ()) return 0;

	std::vector<fs::path> paths;
	constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-~";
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
	const auto stage = parent / (".reseed-" + std::to_string (crypto::RandomUInt32 ()) + "-"
		+ std::to_string (crypto::RandomUInt32 ()) + "-" + std::to_string (crypto::RandomUInt32 ()));
	if (fs::exists (fs::symlink_status (stage))) return 0;
	if (!i2p::fs::AtomicWritePrivate (stage.string (), std::move (zip).Finish ())) return 0;
	auto cleanup = modern::ScopeExit ([&] { std::error_code ignored; fs::remove (stage, ignored); });
	std::error_code error;
	fs::create_hard_link (stage, destination, error);
	return error ? 0 : count;
}
}

#endif
