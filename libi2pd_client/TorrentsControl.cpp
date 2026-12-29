/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentsControl.
 *
 * Implements the bounded control-plane helpers: BEP 9 magnet parsing
 * and building, I2P-only tracker host validation, and bounded .torrent
 * file reads that reject a leaf observed as a symlink or non-regular
 * file. The final read opens the caller-supplied path by name, so a
 * concurrent replacement is outside this check.
 *
 */

#ifndef NO_TORRENTS

#include "TorrentsControl.h"
#include "TorrentTopic.h"
#include "Torrents.h"

#include <fstream>
#include <algorithm>
#include <utility>
#include "HTTP.h"

namespace i2p
{
namespace torrents
{
	namespace
	{
		bool IsUnreservedMagnetChar (char ch)
		{
			auto uch = static_cast<unsigned char> (ch);
			return (uch >= 'A' && uch <= 'Z') || (uch >= 'a' && uch <= 'z') || (uch >= '0' && uch <= '9') || ch == '-'
				|| ch == '.' || ch == '_' || ch == '~';
		}

		std::string EncodeMagnetValue (std::string_view name)
		{
			static constexpr char hex[] = "0123456789ABCDEF";
			std::string encoded;
			encoded.reserve (name.size ());
			for (char ch : name)
			{
				if (IsUnreservedMagnetChar (ch))
					encoded.push_back (ch);
				else
				{
					auto uch = static_cast<unsigned char> (ch);
					encoded.push_back ('%');
					encoded.push_back (hex[uch >> 4]);
					encoded.push_back (hex[uch & 0x0F]);
				}
			}
			return encoded;
		}
	}

	// Query values are percent-decoded (`+` becomes a space) and must
	// not contain controls. A repeated xt must agree on the info hash,
	// unknown parameters do not grant authority, and tracker hints are
	// kept only when they are credential-free I2P http/udp endpoints.
	// Bare topics accept only the exact hex or base32 spelling.
	std::optional<TorrentMagnet> ParseTorrentMagnet (std::string_view uri)
	{
		if (uri.size () > MAX_CONTROL_ARGUMENT || uri.find ('#') != std::string_view::npos) return std::nullopt;
		const auto hex = [] (char c) -> int
		{
			if (c >= '0' && c <= '9') return c - '0';
			if (c >= 'a' && c <= 'f') return c - 'a' + 10;
			if (c >= 'A' && c <= 'F') return c - 'A' + 10;
			return -1;
		};
		const auto decode = [&hex] (std::string_view text) -> std::optional<std::string>
		{
			std::string out;
			for (size_t i = 0; i < text.size (); ++i)
			{
				unsigned char c = text[i];
				if (c == '%')
				{
					if (text.size () - i < 3 || hex (text[i + 1]) < 0 || hex (text[i + 2]) < 0) return std::nullopt;
					c = static_cast<unsigned char> ((hex (text[i + 1]) << 4) | hex (text[i + 2]));
					i += 2;
				}
				else if (c == '+')
					c = ' ';
				if (c < 0x20 || c == 0x7f) return std::nullopt;
				out.push_back (c);
			}
			return out;
		};
		TorrentMagnet result;
		bool found = false;
		const auto parseHash = [&hex, &found, &result] (std::string_view hash)
		{
			std::array<uint8_t, 20> parsed { };
			if (hash.size () == 40)
			{
				for (size_t i = 0; i < parsed.size (); ++i)
				{
					if (hex (hash[2 * i]) < 0 || hex (hash[2 * i + 1]) < 0) return false;
					parsed[i] = static_cast<uint8_t> ((hex (hash[2 * i]) << 4) | hex (hash[2 * i + 1]));
				}
			}
			else if (hash.size () == 32)
			{
				uint32_t bits = 0;
				unsigned count = 0;
				size_t offset = 0;
				for (char c : hash)
				{
					if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
					int n = c >= 'A' && c <= 'Z' ? c - 'A' : c >= '2' && c <= '7' ? c - '2' + 26 : -1;
					if (n < 0) return false;
					bits = (bits << 5) | static_cast<uint32_t> (n);
					count += 5;
					if (count >= 8)
					{
						count -= 8;
						parsed[offset++] = static_cast<uint8_t> (bits >> count);
					}
				}
			}
			else
				return false;
			if (found && parsed != result.infoHash) return false;
			result.infoHash = parsed;
			found = true;
			return true;
		};
		// A bare v1 topic has no query grammar. Accept only the
		// original ASCII digits, without decoding or trimming.
		if (!uri.starts_with ("magnet:?"))
		{
			if (uri.starts_with ("maggot://")) uri = MaggotTopic (uri);
			if (!parseHash (uri)) return std::nullopt;
			return result;
		}
		uri.remove_prefix (8);
		while (!uri.empty ())
		{
			const auto amp = uri.find ('&');
			auto part = uri.substr (0, amp);
			uri = amp == std::string_view::npos ? std::string_view { } : uri.substr (amp + 1);
			const auto equal = part.find ('=');
			if (equal == std::string_view::npos) return std::nullopt;
			auto key = decode (part.substr (0, equal));
			auto value = decode (part.substr (equal + 1));
			if (!key || !value) return std::nullopt;
			if (*key == "xt" && value->starts_with ("urn:btih:"))
			{
				std::string_view hash (*value);
				hash.remove_prefix (9);
				if (!parseHash (hash)) return std::nullopt;
			}
			else if (*key == "dn")
			{
				if (!IsValidTorrentMetaText (*value, MAX_CONTROL_ARGUMENT)) return std::nullopt;
				result.name = std::move (*value);
			}
			else if (*key == "tr")
			{
				if (!IsValidTorrentMetaText (*value, MAX_CONTROL_ARGUMENT)) return std::nullopt;
				i2p::http::URL url (*value);
				if (value->find_first_of (" \t\r\n") == std::string::npos
					&& (url.schema == "http" || url.schema == "udp") && IsI2PTrackerHost (url.host) && url.user.empty ()
					&& url.pass.empty () && !url.ipv6
					&& std::find (result.trackers.begin (), result.trackers.end (), *value) == result.trackers.end ())
				{
					if (result.trackers.size () >= MAX_CONTROL_TRACKERS) return std::nullopt;
					result.trackers.push_back (std::move (*value));
				}
			}
		}
		if (!found) return std::nullopt;
		return result;
	}

	bool IsI2PTrackerHost (std::string_view host)
	{
		static constexpr std::string_view suffix { ".i2p" };
		if (host.size () <= suffix.size ()) return false;
		if (host.find ("..") != std::string_view::npos) return false;
		for (char ch : host)
		{
			const auto byte = static_cast<unsigned char> (ch);
			if (byte <= 0x20 || byte >= 0x7F || ch == '/' || ch == '\\' || ch == '@' || ch == ':' || ch == '?'
				|| ch == '#')
				return false;
		}
		for (size_t i = 0; i < suffix.size (); ++i)
		{
			char actual = host[host.size () - suffix.size () + i];
			if (actual >= 'A' && actual <= 'Z') actual = static_cast<char> (actual - 'A' + 'a');
			if (actual != suffix[i]) return false;
		}
		return true;
	}

	std::string ToHexString (std::span<const uint8_t> data)
	{
		static constexpr char hex[] = "0123456789abcdef";
		std::string out;
		out.resize (data.size () * 2);
		for (size_t i = 0; i < data.size (); i++)
		{
			out[i * 2] = hex[data[i] >> 4];
			out[i * 2 + 1] = hex[data[i] & 0x0F];
		}
		return out;
	}

	bool CanShareTracker (const Torrent & torrent, std::string_view endpoint)
	{
		// Only export a canonical public announce URI. A redacted
		// label can hide a passkey or collide with another slot.
		if (!torrent.IsValid () || torrent.IsPrivate () || torrent.IsRemoved () || endpoint.empty ()
			|| endpoint.size () > MAX_CONTROL_ARGUMENT || endpoint.find_first_of ("@?#%") != std::string_view::npos)
			return false;
		i2p::http::URL url;
		if (!url.parse (endpoint) || (url.schema != "http" && url.schema != "udp") || !url.user.empty ()
			|| !url.pass.empty () || url.ipv6 || !IsI2PTrackerHost (url.host)
			|| (url.path != "/announce" && url.path != "/") || url.hasquery || !url.frag.empty ()
			|| url.to_string () != endpoint || url.host.size () > 253 || url.host.front () == '.'
			|| url.host.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.")
				!= std::string::npos)
			return false;
		const auto & tiers = torrent.GetTrackerTiers ();
		if (tiers.empty ()) return torrent.GetAnnounce () == endpoint;
		return std::ranges::any_of (
			tiers, [endpoint] (const auto & tier) { return std::ranges::find (tier, endpoint) != tier.end (); });
	}

	std::string BuildTorrentMagnet (const Torrent & torrent, std::span<const std::string> trackers, bool * tooLong)
	{
		if (tooLong) *tooLong = false;
		if (trackers.size () > 16) return { };
		if (!torrent.IsValid () || torrent.IsPrivate () || torrent.IsRemoved ()
			|| torrent.GetError () == eTorrentErrorMalformedMetaInfo || torrent.GetError () == eTorrentErrorLocation)
			return { };
		const auto & infoHash = torrent.GetInfoHash ();
		const auto name = torrent.GetName ();
		std::string magnet = "magnet:?xt=urn:btih:";
		magnet += ToHexString (std::span<const uint8_t> (infoHash.data (), infoHash.size ()));
		if (!name.empty ())
		{
			magnet += "&dn=";
			magnet += EncodeMagnetValue (name);
		}
		// BEP 9 length is metadata about the swarm, independent of whether
		// source hints are included (Java MagnetURI.toMagnetLink does the
		// same).
		if (torrent.GetLength ()) magnet += "&xl=" + std::to_string (torrent.GetLength ());
		if (!trackers.empty ())
		{
			for (size_t i = 0; i < trackers.size (); ++i)
			{
				const auto & endpoint = trackers[i];
				const auto previous = trackers.first (i);
				if (!CanShareTracker (torrent, endpoint) || std::ranges::find (previous, endpoint) != previous.end ())
					return { };
				magnet += "&tr=";
				magnet += EncodeMagnetValue (endpoint);
			}
		}
		if (magnet.size () > MAX_CONTROL_ARGUMENT)
		{
			if (tooLong) *tooLong = true;
			return { };
		}
		return magnet;
	}

	// The leaf is inspected without following it, then opened by name
	// and read up to the observed size. The observed-status check and
	// the open are not one atomic operation, so callers must not treat a
	// successful return as proof that the path was not replaced.
	bool ReadTorrentFileBounded (
		const std::filesystem::path & path, size_t maxBytes, std::vector<uint8_t> & content, std::string & error)
	{
		content.clear ();
		error.clear ();
		if (path.empty ())
		{
			error = "empty file path";
			return false;
		}
		if (path.extension () != ".torrent")
		{
			error = "not a .torrent file";
			return false;
		}

		std::error_code ec;
		auto status = std::filesystem::symlink_status (path, ec);
		if (ec)
		{
			error = "can't inspect file";
			return false;
		}
		if (std::filesystem::is_symlink (status) || !std::filesystem::is_regular_file (status))
		{
			error = "not a regular file";
			return false;
		}

		auto size = std::filesystem::file_size (path, ec);
		if (ec)
		{
			error = "can't determine file size";
			return false;
		}
		if (!size)
		{
			error = "empty torrent file";
			return false;
		}
		if (size > maxBytes)
		{
			error = "torrent file is too large";
			return false;
		}

		std::ifstream file (path, std::ifstream::binary);
		if (!file)
		{
			error = "can't open torrent file";
			return false;
		}
		content.resize (static_cast<size_t> (size));
		file.read (reinterpret_cast<char *> (content.data ()), size);
		if (!file || file.gcount () != static_cast<std::streamsize> (size))
		{
			content.clear ();
			error = "can't read torrent file";
			return false;
		}
		return true;
	}
}
}

#endif // NO_TORRENTS
