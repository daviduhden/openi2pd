/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */

#ifndef I2P_TORRENT_TOPIC_H
#define I2P_TORRENT_TOPIC_H

#include <string_view>

namespace i2p::torrents
{
	/// Return the borrowed BTIH from a legacy I2PSnark maggot URI.
	/// The optional metainfo digest is syntax only. Never use it to
	/// authorize a download or override BEP 9 verification.
	constexpr std::string_view MaggotTopic (std::string_view uri)
	{
		constexpr std::string_view scheme = "maggot://";
		constexpr auto isHexDigest = [] (std::string_view text)
		{
			return text.size () == 40 && text.find_first_not_of ("0123456789abcdefABCDEF") == text.npos;
		};
		if (!uri.starts_with (scheme)) return { };
		uri.remove_prefix (scheme.size ());
		const auto colon = uri.find (':');
		if (colon != uri.npos && !isHexDigest (uri.substr (colon + 1))) return { };
		const auto topic = uri.substr (0, colon);
		if (isHexDigest (topic) || (topic.size () == 32
			&& topic.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ234567") == topic.npos))
			return topic;
		return { };
	}
}

#endif
