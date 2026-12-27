/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2PTunnelAccessFilter.
 *
 * Implements Java interval thresholds and the native ordered
 * `explicit`, `file` and `record` elements with first-match-wins
 * evaluation, an immutable definition, bounded file caching with
 * mtime/size reload and per-destination record counters. Invalid
 * grammar is rejected at configuration load; entry values and file
 * contents are never logged.
 *
 */

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <system_error>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "I2PTunnelAccessFilter.h"
#include "Log.h"
#include "Modern.h"

namespace i2p
{
namespace client
{
	namespace
	{
		bool IsSpace (char ch)
		{
			return ch == ' ' || ch == '\t' || ch == '\r';
		}

		std::string_view Trim (std::string_view text)
		{
			while (!text.empty () && IsSpace (text.front ())) text.remove_prefix (1);
			while (!text.empty () && IsSpace (text.back ())) text.remove_suffix (1);
			return text;
		}

		bool EqualsIgnoreCase (std::string_view text, std::string_view expected)
		{
			if (text.size () != expected.size ()) return false;
			for (size_t i = 0; i < text.size (); ++i)
			{
				char a = text[i], b = expected[i];
				if (a >= 'A' && a <= 'Z') a = static_cast<char> (a + ('a' - 'A'));
				if (b >= 'A' && b <= 'Z') b = static_cast<char> (b + ('a' - 'A'));
				if (a != b) return false;
			}
			return true;
		}

		bool ParseOctet (std::string_view text, int & value)
		{
			if (text.empty () || text.size () > 3) return false;
			int result = 0;
			for (char ch : text)
			{
				if (ch < '0' || ch > '9') return false;
				result = result * 10 + (ch - '0');
			}
			if (result > 255) return false;
			value = result;
			return true;
		}

		bool ParseAddressMask (std::string_view text, FilterDefinition::AddressMask & mask)
		{
			std::array<int, 4> octets { -1, -1, -1, -1 };
			size_t index = 0, start = 0;
			while (start <= text.size ())
			{
				auto dot = text.find ('.', start);
				auto component
					= text.substr (start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
				if (index >= octets.size ()) return false;
				if (component == "*")
					octets[index] = -1;
				else if (!ParseOctet (component, octets[index]))
					return false;
				++index;
				if (dot == std::string_view::npos) break;
				start = dot + 1;
			}
			if (index != octets.size ()) return false;
			mask.octets = octets;
			return true;
		}

		bool AppendTarget (std::string_view target, FilterDefinition::Element & element, std::string & error)
		{
			std::vector<i2p::data::IdentHash> destinations;
			std::vector<FilterDefinition::AddressMask> masks;
			bool matchesAny = false;
			if (!ParseFilterTarget (target, destinations, masks, matchesAny, error)) return false;
			element.destinations.insert (element.destinations.end (), destinations.begin (), destinations.end ());
			element.masks.insert (element.masks.end (), masks.begin (), masks.end ());
			element.matchesAny = element.matchesAny || matchesAny;
			return true;
		}

		bool MatchesEntries (const std::vector<i2p::data::IdentHash> & destinations,
			const std::vector<FilterDefinition::AddressMask> & masks, bool matchesAny,
			const i2p::data::IdentHash & peer)
		{
			if (matchesAny) return true;
			for (const auto & destination : destinations)
				if (destination == peer) return true;
			for (const auto & mask : masks)
				if (MatchesAddressMask (mask, peer)) return true;
			return false;
		}

		enum class FilterFileStatus
		{
			eLoaded,
			eUnchanged,
			eMissing,
			eTooLarge,
			eUnsafe,
			eError
		};

#ifndef _WIN32
		uint64_t FilterFileMetadata (const struct stat & info)
		{
#ifdef __APPLE__
			return static_cast<uint64_t> (info.st_mtime) * 1000ULL
				+ static_cast<uint64_t> (info.st_mtimespec.tv_nsec) / 1000000ULL;
#else
			return static_cast<uint64_t> (info.st_mtime) * 1000ULL
				+ static_cast<uint64_t> (info.st_mtim.tv_nsec) / 1000000ULL;
#endif
		}
#endif

		/*
		 * Open one descriptor-bound regular file, refuse symlinks and
		 * reparse points, compare the descriptor metadata with a cached
		 * snapshot and read at most MAX_FILE_BYTES from that descriptor.
		 * A post-read metadata check rejects growth, truncation or a
		 * concurrent replacement.
		 */
		FilterFileStatus LoadFilterFile (const std::string & path, bool haveCached, uint64_t cachedMtime,
			uint64_t cachedSize, uint64_t & mtime, uint64_t & size, std::string & contents)
		{
			contents.clear ();
			if (path.find ('\0') != std::string::npos) return FilterFileStatus::eUnsafe;
#ifdef _WIN32
			const auto file = CreateFileW (std::filesystem::path (path).c_str (), GENERIC_READ, FILE_SHARE_READ,
				nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (file == INVALID_HANDLE_VALUE)
			{
				const auto error = GetLastError ();
				return (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) ? FilterFileStatus::eMissing
																						: FilterFileStatus::eError;
			}
			auto closeFile = i2p::modern::ScopeExit ([file] { CloseHandle (file); });
			BY_HANDLE_FILE_INFORMATION before { };
			if (!GetFileInformationByHandle (file, &before)) return FilterFileStatus::eError;
			if (GetFileType (file) != FILE_TYPE_DISK
				|| (before.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
				|| before.nNumberOfLinks != 1)
				return FilterFileStatus::eUnsafe;
			if (before.nFileSizeHigh || before.nFileSizeLow > FilterDefinition::MAX_FILE_BYTES)
				return FilterFileStatus::eTooLarge;
			mtime = (static_cast<uint64_t> (before.ftLastWriteTime.dwHighDateTime) << 32)
				| before.ftLastWriteTime.dwLowDateTime;
			size = before.nFileSizeLow;
			if (haveCached && cachedMtime == mtime && cachedSize == size) return FilterFileStatus::eUnchanged;
			contents.resize (static_cast<size_t> (size));
			DWORD used = 0;
			if (!contents.empty ()
				&& (!ReadFile (file, contents.data (), static_cast<DWORD> (contents.size ()), &used, nullptr)
					|| used != static_cast<DWORD> (contents.size ())))
				return FilterFileStatus::eError;
			BY_HANDLE_FILE_INFORMATION after { };
			if (!GetFileInformationByHandle (file, &after)) return FilterFileStatus::eError;
			if (GetFileType (file) != FILE_TYPE_DISK
				|| (after.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
				|| after.nNumberOfLinks != 1)
				return FilterFileStatus::eUnsafe;
			if (after.nFileSizeHigh || after.nFileSizeLow != size
				|| after.ftLastWriteTime.dwHighDateTime != before.ftLastWriteTime.dwHighDateTime
				|| after.ftLastWriteTime.dwLowDateTime != before.ftLastWriteTime.dwLowDateTime)
				return FilterFileStatus::eError;
			return FilterFileStatus::eLoaded;
#else
			const int file = open (path.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
			if (file < 0)
			{
				if (errno == ENOENT) return FilterFileStatus::eMissing;
				if (errno == ELOOP || errno == ENOTDIR) return FilterFileStatus::eUnsafe;
				return FilterFileStatus::eError;
			}
			auto closeFile = i2p::modern::ScopeExit ([file] { close (file); });
			struct stat before { };
			if (fstat (file, &before) != 0) return FilterFileStatus::eError;
			if (!S_ISREG (before.st_mode) || before.st_nlink != 1) return FilterFileStatus::eUnsafe;
			if (before.st_size < 0 || static_cast<uintmax_t> (before.st_size) > FilterDefinition::MAX_FILE_BYTES)
				return FilterFileStatus::eTooLarge;
			mtime = FilterFileMetadata (before);
			size = static_cast<uint64_t> (before.st_size);
			if (haveCached && cachedMtime == mtime && cachedSize == size) return FilterFileStatus::eUnchanged;
			contents.resize (static_cast<size_t> (size));
			for (size_t used = 0; used < contents.size ();)
			{
				const auto count = read (file, contents.data () + used, contents.size () - used);
				if (count < 0 && errno == EINTR) continue;
				if (count <= 0) return FilterFileStatus::eError;
				used += static_cast<size_t> (count);
			}
			struct stat after { };
			if (fstat (file, &after) != 0 || !S_ISREG (after.st_mode) || after.st_nlink != 1)
				return FilterFileStatus::eUnsafe;
			if (after.st_size < 0 || static_cast<uintmax_t> (after.st_size) != size || after.st_mtime != before.st_mtime
				|| after.st_ctime != before.st_ctime)
				return FilterFileStatus::eError;
#ifdef __APPLE__
			if (after.st_mtimespec.tv_nsec != before.st_mtimespec.tv_nsec
				|| after.st_ctimespec.tv_nsec != before.st_ctimespec.tv_nsec)
				return FilterFileStatus::eError;
#else
			if (after.st_mtim.tv_nsec != before.st_mtim.tv_nsec || after.st_ctim.tv_nsec != before.st_ctim.tv_nsec)
				return FilterFileStatus::eError;
#endif
			return FilterFileStatus::eLoaded;
#endif
		}
	}

	bool ParseFilterTarget (std::string_view target, std::vector<i2p::data::IdentHash> & destinations,
		std::vector<FilterDefinition::AddressMask> & masks, bool & matchesAny, std::string & error)
	{
		matchesAny = false;
		if (target.empty ())
		{
			error = "empty target";
			return false;
		}
		if (target.size () > FilterDefinition::MAX_TARGET_LENGTH)
		{
			error = "target too long";
			return false;
		}
		if (target == "*")
		{
			matchesAny = true;
			return true;
		}
		if (target.find ('.') != std::string_view::npos || target.find ('*') != std::string_view::npos)
		{
			FilterDefinition::AddressMask mask;
			if (!ParseAddressMask (target, mask))
			{
				error = "invalid address mask";
				return false;
			}
			masks.push_back (mask);
			return true;
		}
		i2p::data::IdentHash destination;
		// Base32 of a 32-byte hash is 52 characters, base64 is 44.
		constexpr size_t BASE32_LENGTH = (32 * 8 + 4) / 5;
		if (target.size () == BASE32_LENGTH && destination.FromBase32 (target) == destination.len)
		{
			destinations.push_back (destination);
			return true;
		}
		if (destination.FromBase64 (target) == destination.len)
		{
			destinations.push_back (destination);
			return true;
		}
		// A zero hash would silently match (or refuse) every peer, so an
		// unparsable entry is a configuration error instead.
		error = "unsupported target (expected base32, base64, address mask or *)";
		return false;
	}

	bool MatchesAddressMask (const FilterDefinition::AddressMask & mask, const i2p::data::IdentHash & peer)
	{
		// Same convention as the Linux unique-local mapping: 127 followed by
		// the first three identity bytes.
		const uint8_t * ident = peer;
		const std::array<uint8_t, 4> address { 127, ident[0], ident[1], ident[2] };
		for (size_t i = 0; i < mask.octets.size (); ++i)
		{
			if (mask.octets[i] < 0) continue;
			if (mask.octets[i] != static_cast<int> (address[i])) return false;
		}
		return true;
	}

	std::shared_ptr<const FilterDefinition> FilterDefinition::AllowAll ()
	{
		auto definition = std::make_shared<FilterDefinition> ();
		definition->m_DefaultAllow = true;
		return definition;
	}

	std::shared_ptr<const FilterDefinition> FilterDefinition::DenyAll ()
	{
		auto definition = std::make_shared<FilterDefinition> ();
		definition->m_DefaultAllow = false;
		return definition;
	}

	std::shared_ptr<const FilterDefinition> FilterDefinition::FromAccessList (
		const std::vector<i2p::data::IdentHash> & destinations)
	{
		auto definition = std::make_shared<FilterDefinition> ();
		definition->m_DefaultAllow = false;
		if (destinations.empty ()) return definition;
		Element element;
		element.kind = ElementKind::eExplicit;
		element.allow = true;
		element.destinations = destinations;
		definition->m_Elements.push_back (std::move (element));
		return definition;
	}

	std::shared_ptr<const FilterDefinition> ParseLegacyAccessList (std::string_view value, size_t & invalidEntries)
	{
		invalidEntries = 0;
		std::vector<i2p::data::IdentHash> destinations;
		size_t pos = 0, comma = 0;
		do
		{
			comma = value.find (',', pos);
			auto entry = value.substr (pos, comma == std::string_view::npos ? std::string_view::npos : comma - pos);
			auto begin = entry.find_first_not_of (" \t");
			auto end = entry.find_last_not_of (" \t");
			if (begin != std::string_view::npos)
			{
				entry = entry.substr (begin, end - begin + 1);
				i2p::data::IdentHash destination;
				if (destination.FromBase32 (entry) == destination.len)
					destinations.push_back (destination);
				else
					++invalidEntries;
			}
			pos = comma + 1;
		} while (comma != std::string_view::npos);
		// An operator-supplied whitelist is a trust boundary: a value whose
		// every entry is invalid still denies every peer instead of falling
		// back to an open tunnel, which FromAccessList() already expresses
		// for an empty list.
		return FilterDefinition::FromAccessList (destinations);
	}

	bool FilterDefinition::ImportList (std::string & definition, std::string_view contents)
	{
		constexpr std::string_view marker = " file tunnel-filter.b32";
		if (!definition.starts_with ("java-v1:") || definition.size () > MAX_DEFINITION_LENGTH || contents.empty ()
			|| contents.size () > 16384 || contents.find ('\0') != contents.npos)
			return false;
		const auto end = definition.find (marker);
		if (end == definition.npos || end < 8) return false;
		const auto previous = definition.find_last_of (";\n", end);
		const auto begin = previous == definition.npos ? 8 : previous + 1;
		const auto action = Trim (std::string_view (definition).substr (begin, end - begin));
		if (action.empty () || action.size () > 16 || action.find_first_of (" \t") != action.npos) return false;
		std::string expanded = definition.substr (0, begin);
		size_t count = 0;
		while (!contents.empty ())
		{
			const auto split = contents.find ('\n');
			const auto line = Trim (contents.substr (0, split));
			contents.remove_prefix (split == contents.npos ? contents.size () : split + 1);
			if (line.empty () || line.front () == '#') continue;
			if (line.size () != 60 || !line.ends_with (".b32.i2p")
				|| line.substr (0, 52).find_first_not_of ("abcdefghijklmnopqrstuvwxyz234567") != line.npos
				|| ++count > MAX_ELEMENTS)
				return false;
			if (count > 1) expanded += ';';
			expanded.append (action).append (" explicit ").append (line);
		}
		expanded.append (definition, end + marker.size ());
		std::string error;
		if (!count || !Parse (expanded, error)) return false;
		definition.swap (expanded);
		return true;
	}

	std::shared_ptr<const FilterDefinition> FilterDefinition::ParseJavaV1 (std::string_view text, std::string & error)
	{
		auto result = std::make_shared<FilterDefinition> ();
		result->m_JavaV1 = true;
		bool hasDefault = false;
		auto number = [] (std::string_view token, uint32_t & out)
		{
			if (token.empty ()) return false;
			const auto end = token.data () + token.size ();
			const auto parsed = std::from_chars (token.data (), end, out);
			return parsed.ec == std::errc { } && parsed.ptr == end;
		};
		error = "invalid java-v1 interval or destination";
		while (!text.empty ())
		{
			auto split = text.find_first_of (";\n");
			auto line = Trim (text.substr (0, split));
			text.remove_prefix (split == text.npos ? text.size () : split + 1);
			if (line.empty () || line.front () == '#') continue;
			auto next = [&line]
			{
				auto token = line.substr (0, line.find_first_of (" \t"));
				line = Trim (line.substr (token.size ()));
				return token;
			};
			const auto threshold = next ();
			const auto kind = next ();
			Element entry;
			if (EqualsIgnoreCase (threshold, "deny"))
				entry.allow = false;
			else if (!EqualsIgnoreCase (threshold, "allow"))
			{
				auto slash = threshold.find ('/');
				auto & limit = entry.interval;
				if (slash == threshold.npos || !number (threshold.substr (0, slash), limit.attempts)
					|| !number (threshold.substr (slash + 1), limit.seconds) || !limit.seconds || limit.seconds > 86400
					|| limit.attempts > 256)
					return nullptr;
				entry.allow = limit.attempts > 1;
			}
			if (EqualsIgnoreCase (kind, "default"))
			{
				if (hasDefault || !line.empty ()) return nullptr;
				result->m_DefaultAllow = entry.allow;
				result->m_DefaultInterval = entry.interval;
				hasDefault = true;
			}
			else if (EqualsIgnoreCase (kind, "explicit"))
			{
				if (result->m_Elements.size () >= MAX_ELEMENTS || line.size () != 60 || !line.ends_with (".b32.i2p"))
					return nullptr;
				i2p::data::IdentHash peer;
				const auto label = line.substr (0, 52);
				if (peer.FromBase32 (label) != peer.len || peer.ToBase32 () != label) return nullptr;
				entry.destinations.push_back (peer);
				result->m_Elements.push_back (std::move (entry));
			}
			else
			{
				error = "java-v1 accepts only default and explicit rules";
				return nullptr;
			}
		}
		if (!hasDefault && result->m_Elements.empty ()) return nullptr;
		error.clear ();
		return result;
	}

	std::shared_ptr<const FilterDefinition> FilterDefinition::Parse (std::string_view definition, std::string & error)
	{
		error.clear ();
		if (definition.size () > MAX_DEFINITION_LENGTH)
		{
			error = "definition too long";
			return nullptr;
		}

		definition = Trim (definition);
		if (definition.starts_with ("java-v1:")) return ParseJavaV1 (definition.substr (8), error);

		auto parsed = std::make_shared<FilterDefinition> ();
		std::vector<std::string_view> tokens;
		size_t start = 0;
		while (start <= definition.size ())
		{
			auto end = definition.find_first_of (";\n", start);
			auto chunk
				= definition.substr (start, end == std::string_view::npos ? std::string_view::npos : end - start);
			chunk = Trim (chunk);
			if (!chunk.empty () && chunk.front () != '#') tokens.push_back (chunk);
			if (end == std::string_view::npos) break;
			start = end + 1;
		}

		bool defaultSeen = false;
		size_t numFileElements = 0;
		for (const auto & token : tokens)
		{
			auto equal = token.find ('=');
			if (equal != std::string_view::npos)
			{
				auto key = Trim (token.substr (0, equal));
				auto value = Trim (token.substr (equal + 1));
				if (!EqualsIgnoreCase (key, "default"))
				{
					error = "unknown assignment";
					return nullptr;
				}
				if (defaultSeen)
				{
					error = "duplicate default";
					return nullptr;
				}
				if (EqualsIgnoreCase (value, "allow"))
					parsed->m_DefaultAllow = true;
				else if (EqualsIgnoreCase (value, "deny"))
					parsed->m_DefaultAllow = false;
				else
				{
					error = "invalid default value";
					return nullptr;
				}
				defaultSeen = true;
				continue;
			}

			// `&lt;kind&gt; &lt;allow|deny&gt; &lt;value&gt;`
			size_t pos = 0;
			auto next = [&token, &pos] () -> std::string_view
			{
				while (pos < token.size () && IsSpace (token[pos])) ++pos;
				auto begin = pos;
				while (pos < token.size () && !IsSpace (token[pos])) ++pos;
				return token.substr (begin, pos - begin);
			};
			auto kind = next ();
			auto action = next ();
			auto value = Trim (token.substr (pos));

			if (parsed->m_Elements.size () >= MAX_ELEMENTS)
			{
				error = "too many elements";
				return nullptr;
			}
			Element element;
			if (EqualsIgnoreCase (kind, "explicit"))
				element.kind = ElementKind::eExplicit;
			else if (EqualsIgnoreCase (kind, "file"))
			{
				element.kind = ElementKind::eFile;
				if (++numFileElements > MAX_FILE_ELEMENTS)
				{
					error = "too many file elements";
					return nullptr;
				}
			}
			else if (EqualsIgnoreCase (kind, "record"))
				element.kind = ElementKind::eRecord;
			else
			{
				error = "unknown element";
				return nullptr;
			}

			if (EqualsIgnoreCase (action, "allow"))
				element.allow = true;
			else if (EqualsIgnoreCase (action, "deny"))
				element.allow = false;
			else
			{
				error = "invalid element action";
				return nullptr;
			}
			if (value.empty ())
			{
				error = "missing element value";
				return nullptr;
			}

			if (element.kind == ElementKind::eRecord)
			{
				uint64_t threshold = 0;
				if (value.size () > 9)
				{
					error = "invalid record threshold";
					return nullptr;
				}
				for (char ch : value)
				{
					if (ch < '0' || ch > '9')
					{
						error = "invalid record threshold";
						return nullptr;
					}
					threshold = threshold * 10 + static_cast<uint64_t> (ch - '0');
				}
				element.threshold
					= static_cast<uint32_t> (std::min<uint64_t> (threshold, std::numeric_limits<uint32_t>::max ()));
			}
			else if (element.kind == ElementKind::eFile)
			{
				if (value.size () > 4096)
				{
					error = "file element path too long";
					return nullptr;
				}
				if (value.find ('\0') != value.npos || value.find ('\n') != value.npos
					|| value.find ('\r') != value.npos)
				{
					error = "file element path contains an invalid character";
					return nullptr;
				}
				if (!std::filesystem::path (std::string (value)).is_absolute ())
				{
					error = "file element path must be absolute";
					return nullptr;
				}
				element.path.assign (value);
			}
			else if (!AppendTarget (value, element, error))
				return nullptr;

			parsed->m_Elements.push_back (std::move (element));
		}

		return parsed;
	}

	TunnelAccessFilter::TunnelAccessFilter (std::shared_ptr<const FilterDefinition> definition)
		: m_Definition (definition ? std::move (definition) : FilterDefinition::AllowAll ())
	{
	}

	TunnelAccessFilter::Decision TunnelAccessFilter::EvaluateNow (const i2p::data::IdentHash & peer)
	{
		using namespace std::chrono;
		const auto now = duration_cast<milliseconds> (steady_clock::now ().time_since_epoch ()).count ();
		return EvaluateMilliseconds (peer, static_cast<uint64_t> (now));
	}

	TunnelAccessFilter::Decision TunnelAccessFilter::EvaluateMilliseconds (
		const i2p::data::IdentHash & peer, uint64_t now)
	{
		return EvaluateInternal (peer, now, true);
	}

	// AccessCounter.isBreached counts the current attempt, including
	// denied attempts. Only the most recent N stamps can affect the
	// next decision because earlier stamps expire first.
	bool TunnelAccessFilter::WithinInterval (
		const i2p::data::IdentHash & peer, FilterDefinition::Interval interval, uint64_t now, bool consume) const
	{
		if (interval.attempts <= 1) return false;
		const uint64_t window = interval.seconds * 1000ULL;
		auto it = m_Histories.find (peer);
		if (it == m_Histories.end ())
		{
			if (m_Histories.size () >= MAX_RECORDS && now >= m_LastPurge && now - m_LastPurge >= 1000)
			{
				m_LastPurge = now;
				std::erase_if (m_Histories,
					[now] (const auto & item)
					{
						const auto & history = item.second;
						return history.attempts.empty ()
							|| (now >= history.attempts.back () && now - history.attempts.back () > history.window);
					});
			}
			if (m_Histories.size () >= MAX_RECORDS) return false;
			if (!consume) return true;
			it = m_Histories.try_emplace (peer).first;
			it->second.window = window;
		}
		auto & attempts = it->second.attempts;
		if (!attempts.empty () && attempts.back () > now) return false;
		while (!attempts.empty () && now - attempts.front () > window) attempts.pop_front ();
		if (consume)
		{
			attempts.push_back (now);
			if (attempts.size () > interval.attempts) attempts.pop_front ();
		}
		return attempts.size () < interval.attempts;
	}

	TunnelAccessFilter::Decision TunnelAccessFilter::Evaluate (const i2p::data::IdentHash & peer, uint64_t nowSeconds)
	{
		return EvaluateInternal (peer, nowSeconds * 1000, true);
	}

	TunnelAccessFilter::Decision TunnelAccessFilter::Peek (const i2p::data::IdentHash & peer, uint64_t nowSeconds) const
	{
		return EvaluateInternal (peer, nowSeconds * 1000, false);
	}

	TunnelAccessFilter::Decision TunnelAccessFilter::EvaluateInternal (
		const i2p::data::IdentHash & peer, uint64_t now, bool consumeRecord) const
	{
		const uint64_t nowSeconds = now / 1000;
		std::lock_guard<std::mutex> lock (m_Mutex);
		for (const auto & element : m_Definition->GetElements ())
		{
			bool matches = false;
			switch (element.kind)
			{
			case FilterDefinition::ElementKind::eExplicit:
				matches = MatchesEntries (element.destinations, element.masks, element.matchesAny, peer);
				break;
			case FilterDefinition::ElementKind::eFile:
			{
				const auto & cache = GetFileCacheLocked (element.path, nowSeconds);
				matches = MatchesEntries (cache.destinations, cache.masks, cache.matchesAny, peer);
				break;
			}
			case FilterDefinition::ElementKind::eRecord:
				// A `record` element decides while the peer is within the first
				// `threshold` connections it made. An unknown peer (no record
				// yet, Peek path) never matches.
				if (element.threshold)
				{
					const auto count
						= consumeRecord ? NextRecordCountLocked (peer, nowSeconds) : PeekRecordCountLocked (peer);
					matches = count != 0 && count <= element.threshold;
				}
				break;
			}
			if (matches)
			{
				if (element.interval.seconds)
					return { WithinInterval (peer, element.interval, now, consumeRecord), true };
				return { element.allow, true };
			}
		}
		const auto interval = m_Definition->DefaultInterval ();
		if (interval.seconds) return { WithinInterval (peer, interval, now, consumeRecord), false };
		return Decision { m_Definition->IsDefaultAllow (), false };
	}

	TunnelAccessFilter::FileCache & TunnelAccessFilter::GetFileCacheLocked (
		const std::string & path, uint64_t nowSeconds) const
	{
		auto it = m_Files.find (path);
		if (it == m_Files.end ()) it = m_Files.emplace (path, FileCache { }).first;
		auto & cache = it->second;

		// The metadata check rate is bounded for every state, including a
		// missing, unreadable or oversized file, so a bad path cannot make
		// every SYN perform filesystem I/O.
		if (cache.attempted && m_FileCacheSeconds && nowSeconds >= cache.lastCheck
			&& nowSeconds < cache.lastCheck + m_FileCacheSeconds)
			return cache;

		const bool wasLoaded = cache.loaded;
		uint64_t mtime = 0, size = 0;
		std::string contents;
		const auto status = LoadFilterFile (path, cache.loaded, cache.mtime, cache.size, mtime, size, contents);
		if (status == FilterFileStatus::eUnchanged)
		{
			cache.lastCheck = nowSeconds;
			cache.attempted = true;
			return cache;
		}
		const auto inactive = [&] () -> FileCache &
		{
			cache = FileCache { };
			cache.attempted = true;
			cache.lastCheck = nowSeconds;
			return cache;
		};
		switch (status)
		{
		case FilterFileStatus::eMissing:
			if (wasLoaded)
				LogPrint (eLogWarning, "I2PTunnel: a filter file became unreadable; its entries are inactive");
			return inactive ();
		case FilterFileStatus::eTooLarge:
			LogPrint (eLogWarning, "I2PTunnel: a filter file exceeds the size limit; its entries are inactive");
			return inactive ();
		case FilterFileStatus::eUnsafe:
			LogPrint (eLogWarning, "I2PTunnel: a filter file is not a safe regular file; its entries are inactive");
			return inactive ();
		case FilterFileStatus::eError:
			LogPrint (eLogWarning, "I2PTunnel: a filter file could not be read; its entries are inactive");
			return inactive ();
		case FilterFileStatus::eUnchanged: return cache;
		case FilterFileStatus::eLoaded: break;
		}

		FileCache reloaded;
		reloaded.attempted = true;
		reloaded.lastCheck = nowSeconds;
		reloaded.mtime = mtime;
		reloaded.size = size;
		size_t entries = 0;
		std::string_view remaining (contents);
		while (!remaining.empty () && entries < FilterDefinition::MAX_FILE_ENTRIES)
		{
			const auto newline = remaining.find ('\n');
			const auto line
				= Trim (remaining.substr (0, newline == std::string_view::npos ? std::string_view::npos : newline));
			remaining.remove_prefix (newline == std::string_view::npos ? remaining.size () : newline + 1);
			if (line.empty () || line.front () == '#') continue;
			std::string error;
			if (!ParseFilterTarget (line, reloaded.destinations, reloaded.masks, reloaded.matchesAny, error))
			{
				++reloaded.rejectedLines;
				continue;
			}
			++entries;
		}
		if (reloaded.rejectedLines)
			LogPrint (eLogWarning, "I2PTunnel: a filter file contains ", reloaded.rejectedLines,
				" invalid entries that were skipped");
		reloaded.loaded = true;
		cache = std::move (reloaded);
		return cache;
	}

	uint32_t TunnelAccessFilter::NextRecordCountLocked (const i2p::data::IdentHash & peer, uint64_t nowSeconds) const
	{
		auto it = m_Records.find (peer);
		if (it == m_Records.end ())
		{
			if (m_Records.size () >= MAX_RECORDS)
			{
				// Displace expired entries first, then the oldest record. A
				// bounded table must not grow with the peer count.
				for (auto record = m_Records.begin (); record != m_Records.end ();)
				{
					if (nowSeconds > record->second.lastSeen + RECORD_TIMEOUT)
						record = m_Records.erase (record);
					else
						++record;
				}
				if (m_Records.size () >= MAX_RECORDS)
				{
					auto oldest = m_Records.begin ();
					for (auto record = m_Records.begin (); record != m_Records.end (); ++record)
						if (record->second.lastSeen < oldest->second.lastSeen) oldest = record;
					if (oldest != m_Records.end ()) m_Records.erase (oldest);
				}
			}
			it = m_Records.emplace (peer, RecordEntry { }).first;
		}
		if (it->second.count != std::numeric_limits<uint32_t>::max ()) ++it->second.count;
		it->second.lastSeen = nowSeconds;
		return it->second.count;
	}

	uint32_t TunnelAccessFilter::PeekRecordCountLocked (const i2p::data::IdentHash & peer) const
	{
		auto it = m_Records.find (peer);
		return it == m_Records.end () ? 0 : it->second.count;
	}

	void TunnelAccessFilter::ClearRecords ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_Records.clear ();
		m_Histories.clear ();
	}

	size_t TunnelAccessFilter::GetNumRecords () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_Records.size () + m_Histories.size ();
	}

	size_t TunnelAccessFilter::GetNumFileElements () const
	{
		size_t count = 0;
		for (const auto & element : m_Definition->GetElements ())
			if (element.kind == FilterDefinition::ElementKind::eFile) ++count;
		return count;
	}
}
}
