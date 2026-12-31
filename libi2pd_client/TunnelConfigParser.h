/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: tunnel section parsing over a single owned input.
 */

#ifndef OPENI2PD_TUNNEL_CONFIG_PARSER_H
#define OPENI2PD_TUNNEL_CONFIG_PARSER_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <istream>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <boost/property_tree/ini_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include "SecureBytes.h"
#include "TunnelConfigInput.h"
#include "TunnelDestinationCache.h"

namespace i2p::client
{
	inline constexpr std::size_t MAX_TUNNEL_CONFIG_SECTIONS = 1024;

	enum class TunnelParseMode { Startup, Reload };

	/// Query the original fields, including mixed-case aliases. The INI
	/// reader only detects duplicates with identical spelling.
	[[nodiscard]] inline bool ReadTunnelBoolean (
		const boost::property_tree::ptree & section, std::string_view name, bool fallback)
	{
		using i2p::util::TunnelBooleanOption;
		auto setting = TunnelBooleanOption::Unrelated;
		for (const auto & [key, field] : section)
		{
			const auto option = i2p::util::ParseTunnelBooleanOption (key, field.data (), name);
			if (option == TunnelBooleanOption::Unrelated) continue;
			if (option == TunnelBooleanOption::Invalid || setting != TunnelBooleanOption::Unrelated)
				throw std::invalid_argument ("Invalid or duplicate tunnel boolean");
			setting = option;
		}
		return setting == TunnelBooleanOption::Unrelated ? fallback : setting == TunnelBooleanOption::Enabled;
	}

	[[nodiscard]] inline bool IsolatedTorrentStorage (const boost::property_tree::ptree & section)
	{
		return ReadTunnelBoolean (section, i2p::util::TUNNEL_ISOLATED_STORAGE, false);
	}

	/// Java `option.i2cp.delayOpen` is normalized to `i2cp.delayOpen`.
	/// The client tunnel owns the deferred-pool lifecycle; a missing or
	/// malformed value fails closed as disabled/invalid.
	[[nodiscard]] inline bool ReadTunnelDelayOpen (const boost::property_tree::ptree & section)
	{
		return ReadTunnelBoolean (section, "i2cp.delayOpen", false);
	}

	namespace TunnelImportDetail
	{
		inline std::string_view Trim (std::string_view text)
		{
			constexpr std::string_view space = " \t\r\n\v\f";
			const auto first = text.find_first_not_of (space);
			if (first == std::string_view::npos) return { };
			const auto last = text.find_last_not_of (space);
			return text.substr (first, last - first + 1);
		}

		inline std::string Lower (std::string_view text)
		{
			std::string result;
			result.reserve (text.size ());
			for (char ch : text)
				result.push_back (ch >= 'A' && ch <= 'Z' ? static_cast<char> (ch + ('a' - 'A')) : ch);
			return result;
		}

		inline bool EqualIgnoreCase (std::string_view left, std::string_view right)
		{
			if (left.size () != right.size ()) return false;
			for (size_t i = 0; i < left.size (); ++i)
			{
				char a = left[i], b = right[i];
				if (a >= 'A' && a <= 'Z') a = static_cast<char> (a + ('a' - 'A'));
				if (b >= 'A' && b <= 'Z') b = static_cast<char> (b + ('a' - 'A'));
				if (a != b) return false;
			}
			return true;
		}

		inline bool ParseBoolean (std::string_view raw, bool & value)
		{
			const auto text = Trim (raw);
			if (EqualIgnoreCase (text, "true") || EqualIgnoreCase (text, "yes") || text == "1")
			{
				value = true;
				return true;
			}
			if (EqualIgnoreCase (text, "false") || EqualIgnoreCase (text, "no") || text == "0")
			{
				value = false;
				return true;
			}
			return false;
		}

		inline std::optional<std::string_view> FindLeaf (
			const boost::property_tree::ptree & fields, std::string_view name)
		{
			for (const auto & entry : fields)
				if (std::string_view (entry.first) == name && entry.second.empty ())
					return std::string_view (entry.second.data ());
			return std::nullopt;
		}

		struct TypeInfo
		{
			std::string type;
			bool clientListener = false;
			bool streamrClient = false;
			bool httpBidir = false;
			bool serverBackend = false;
			bool httpServer = false;
			bool httpProxy = false;
			bool connect = false;
			bool socks = false;
			bool ircClient = false;
			bool socksIrc = false;
			bool javaClient = false;
			bool proxyScope = false;
			bool clientDestination = false;

			static TypeInfo From (std::string_view raw)
			{
				TypeInfo info;
				info.type = Lower (Trim (raw));
				if (info.type == "httpclient") info.type = "httpproxy";
				else if (info.type == "httpserver") info.type = "http";
				else if (info.type == "sockstunnel") info.type = "socks";
				else if (info.type == "socksirctunnel") info.type = "socksirc";
				else if (info.type == "ircserver") info.type = "irc";
				info.clientListener = info.type == "client" || info.type == "ircclient" || info.type == "udpclient"
					|| info.type == "httpproxy" || info.type == "socks" || info.type == "socksirc"
					|| info.type == "connectclient" || info.type == "websocks";
				info.streamrClient = info.type == "streamrclient";
				info.httpBidir = info.type == "httpbidirserver";
				info.serverBackend = info.type == "server" || info.type == "http" || info.type == "httpbidirserver"
					|| info.type == "irc" || info.type == "udpserver";
				info.httpServer = info.type == "http" || info.type == "httpbidirserver";
				info.httpProxy = info.type == "httpproxy";
				info.connect = info.type == "connectclient";
				info.socks = info.type == "socks" || info.type == "socksirc";
				info.ircClient = info.type == "ircclient";
				info.socksIrc = info.type == "socksirc";
				info.javaClient = info.clientListener || info.streamrClient;
				info.proxyScope = info.httpProxy || info.connect || info.socks;
				info.clientDestination
					= info.type == "client" || info.type == "ircclient" || info.type == "udpclient"
					|| info.type == "streamrclient";
				return info;
			}
		};

		inline std::optional<std::string> SignatureTypeCode (std::string_view raw)
		{
			const auto text = Trim (raw);
			struct Entry
			{
				std::string_view name, code;
			};
			constexpr std::array<Entry, 10> names { { { "DSA_SHA1", "0" }, { "ECDSA_SHA256_P256", "1" },
				{ "ECDSA_SHA384_P384", "2" }, { "ECDSA_SHA512_P521", "3" }, { "RSA_SHA256_2048", "4" },
				{ "RSA_SHA384_3072", "5" }, { "RSA_SHA512_4096", "6" }, { "EdDSA_SHA512_Ed25519", "7" },
				{ "EdDSA_SHA512_Ed25519ph", "8" }, { "RedDSA_SHA512_Ed25519", "11" } } };
			for (const auto & entry : names)
				if (EqualIgnoreCase (text, entry.name)) return std::string (entry.code);
			if (text.empty () || text.size () > 2) return std::nullopt;
			unsigned value = 0;
			for (char ch : text)
			{
				if (ch < '0' || ch > '9') return std::nullopt;
				value = value * 10 + static_cast<unsigned> (ch - '0');
			}
			if (value > 11) return std::nullopt;
			return std::to_string (value);
		}

		inline bool IsGenericJavaOption (std::string_view rest)
		{
			for (const auto prefix : { std::string_view ("i2cp."), std::string_view ("i2p."),
					 std::string_view ("inbound."), std::string_view ("outbound."), std::string_view ("crypto."),
					 std::string_view ("latency.") })
				if (rest.starts_with (prefix)) return true;
			constexpr std::array<std::string_view, 14> exact { "explicitPeers", "trustedRouters", "maxPosts",
				"maxTotalPosts", "postCheckTime", "postBanTime", "postTotalBanTime", "rejectInproxy",
				"rejectReferer", "rejectUserAgents", "userAgentRejectList", "keepalive.i2p", "i2pheaders",
				"shouldBundleReplyInfo" };
			return std::find (exact.begin (), exact.end (), rest) != exact.end ();
		}

		/// Translate the Java TunnelController/TunnelConfig field and
		/// `option.*` spellings into the existing flat native section
		/// keys. Native keys keep their meaning; direct duplicates must
		/// agree, and conflicting aliases are rejected without echoing
		/// values. Unknown options remain inert and never create a direct
		/// IRC/DCC path.
		inline void NormalizeSection (boost::property_tree::ptree & fields)
		{
			using boost::property_tree::ptree;
			if (fields.empty ()) return;

			const auto typeText = FindLeaf (fields, "type");
			const auto type = TypeInfo::From (typeText ? *typeText : std::string_view { });
			std::map<std::string, std::string_view> original;
			for (const auto & entry : fields)
				if (entry.second.empty ())
					original.emplace (entry.first, std::string_view (entry.second.data ()));
			const auto findOriginal = [&original] (std::string_view name) -> std::optional<std::string_view>
			{
				const auto it = original.find (std::string (name));
				if (it == original.end ()) return std::nullopt;
				return it->second;
			};

			std::optional<bool> persistentClientKey;
			for (const auto name : { std::string_view ("option.persistentClientKey"),
					 std::string_view ("persistentClientKey") })
			{
				if (auto value = findOriginal (name))
				{
					bool parsed = false;
					if (!ParseBoolean (*value, parsed))
						throw std::invalid_argument ("Invalid Java persistentClientKey option");
					if (persistentClientKey && *persistentClientKey != parsed)
						throw std::invalid_argument ("Conflicting tunnel import options");
					persistentClientKey = parsed;
				}
			}
			const bool mapPrivateKey = !type.javaClient || persistentClientKey.value_or (false);
			const bool mappedKeysPresent
				= original.contains ("keys") || (mapPrivateKey && original.contains ("privKeyFile"));

			std::optional<std::string_view> proxyAuthValue;
			bool proxyAuthEnabled = false;
			if (type.proxyScope)
			{
				for (const auto name : { std::string_view ("option.proxyAuth"), std::string_view ("proxyAuth") })
				{
					if (auto value = findOriginal (name))
					{
						if (proxyAuthValue && *proxyAuthValue != *value)
							throw std::invalid_argument ("Conflicting tunnel import options");
						proxyAuthValue = *value;
					}
				}
				if (proxyAuthValue)
				{
					const auto value = Lower (Trim (*proxyAuthValue));
					proxyAuthEnabled = !(value.empty () || value == "false");
				}
			}

			struct Emission
			{
				std::string key;
				std::string_view value;
			};
			struct Plan
			{
				bool keepOriginal = false;
				std::string destKey;
				std::vector<Emission> emissions;
			};
			std::vector<Plan> plans (fields.size ());
			std::deque<std::string> synthetic;
			std::map<std::string, std::string_view> planned;

			auto addEmission = [&] (Plan & plan, const std::string & sourceKey, const std::string & destKey,
									std::string_view value, bool fromOriginal) -> bool
			{
				if (destKey != sourceKey)
				{
					if (auto existing = findOriginal (destKey))
					{
						if (*existing != value) throw std::invalid_argument ("Conflicting tunnel import fields");
						return false;
					}
				}
				const auto [it, inserted] = planned.emplace (destKey, value);
				if (!inserted)
				{
					if (it->second == value) return false;
					throw std::invalid_argument ("Conflicting tunnel import options");
				}
				if (fromOriginal)
				{
					if (plan.keepOriginal && plan.destKey != destKey)
						throw std::invalid_argument ("Conflicting tunnel import options");
					plan.keepOriginal = true;
					plan.destKey = destKey;
				}
				else
					plan.emissions.push_back (Emission { destKey, value });
				return true;
			};
			auto addSynthetic = [&] (Plan & plan, const std::string & sourceKey, const std::string & destKey,
									 std::string value)
			{
				const auto & stored = synthetic.emplace_back (std::move (value));
				addEmission (plan, sourceKey, destKey, std::string_view (stored.data (), stored.size ()), false);
			};

			size_t index = 0;
			for (auto & field : fields)
			{
				auto & plan = plans[index++];
				const std::string & key = field.first;
				if (!field.second.empty ())
				{
					plan.keepOriginal = true;
					plan.destKey = key;
					continue;
				}
				const std::string_view value (field.second.data ());
				const bool isOption = std::string_view (key).starts_with ("option.");
				const std::string_view rest = isOption ? std::string_view (key).substr (7) : std::string_view { };
				const auto keep = [&] { addEmission (plan, key, key, value, true); };
				const auto alias = [&] (std::string_view dest)
				{ addEmission (plan, key, std::string (dest), value, true); };
				const auto drop = [&] { };
				const auto modifier = [&] (std::string_view name)
				{ return std::string_view (key) == name || (isOption && rest == name); };

				if (key == "interface")
				{
					if (type.clientListener) alias ("address");
					else keep ();
				}
				else if (key == "listenPort")
				{
					if (type.clientListener || type.streamrClient) alias ("port");
					else if (type.httpBidir) alias ("proxyport");
					else keep ();
				}
				else if (key == "targetHost")
				{
					if (type.serverBackend) alias ("host");
					else if (type.streamrClient) alias ("address");
					else keep ();
				}
				else if (key == "targetPort")
				{
					if (type.serverBackend) alias ("port");
					else keep ();
				}
				else if (key == "targetDestination")
				{
					if (type.clientDestination) alias ("destination");
					else keep ();
				}
				else if (key == "spoofedHost")
				{
					if (type.httpServer) alias ("hostoverride");
					else keep ();
				}
				else if (key == "privKeyFile")
				{
					if (type.streamrClient) drop ();
					else if (mapPrivateKey) alias ("keys");
					else if (type.javaClient) drop ();
					else keep ();
				}
				else if (key == "sharedClient")
				{
					if (!type.javaClient || type.streamrClient)
					{
						if (type.streamrClient) drop ();
						else keep ();
					}
					else if (mappedKeysPresent)
					{
						drop ();
					}
					else
					{
						bool shared = false;
						if (!ParseBoolean (value, shared))
							throw std::invalid_argument ("Invalid Java sharedClient option");
						if (shared) addSynthetic (plan, key, "keys", "shareddest");
					}
				}
				else if (key == "proxyList")
				{
					// HTTP proxy outproxy lists use the same comma-separated
					// form. SOCKS has a single upstream plus destinationport;
					// leave its Java list unmapped rather than guessing ports
					// or admitting a non-I2P upstream.
					if (type.httpProxy || type.connect) alias ("outproxy");
					else keep ();
				}
				else if (modifier ("persistentClientKey"))
				{
					// Consumed above to gate privKeyFile on client tunnels.
					drop ();
				}
				else if (modifier ("useSSL"))
				{
					bool enabled = false;
					if (!ParseBoolean (value, enabled))
						throw std::invalid_argument ("Invalid Java useSSL option");
					if (type.serverBackend)
						addSynthetic (plan, key, "ssl", enabled ? "true" : "false");
					else if (type.type == "client" || type.type == "ircclient")
						addSynthetic (plan, key, "listentls", enabled ? "true" : "false");
					else if (enabled)
						throw std::invalid_argument ("Listener TLS is not supported for this Java tunnel type");
				}
				else if (modifier ("enableUniqueLocal"))
				{
					if (type.serverBackend) alias ("enableuniquelocal");
					else drop ();
				}
				else if (modifier ("i2ptunnel.ircclient.enableDCC"))
				{
					// Java's DCC opt-in has no native equivalent. The IRC
					// filters always drop DCC/XDCC and never forward a raw
					// direct address or port, so consume the option.
					drop ();
				}
				else if (modifier ("i2ptunnel.gzip"))
				{
					if (type.httpServer || type.httpProxy || type.connect) alias ("httpgzip");
					else drop ();
				}
				else if (modifier ("i2ptunnel.httpclient.sendUserAgent"))
				{
					if (type.httpProxy || type.connect) alias ("senduseragent");
					else drop ();
				}
				else if (modifier ("i2ptunnel.httpclient.disableAddressHelper"))
				{
					if (type.httpProxy || type.connect)
					{
						bool disabled = false;
						if (!ParseBoolean (value, disabled))
							throw std::invalid_argument ("Invalid Java address helper option");
						addSynthetic (plan, key, "addresshelper", disabled ? "false" : "true");
					}
					else
						drop ();
				}
				else if (modifier ("proxyUsername"))
				{
					if (!type.proxyScope) keep ();
					else if (proxyAuthEnabled) alias ("auth.username");
					else drop ();
				}
				else if (modifier ("proxyPassword"))
				{
					if (!type.proxyScope) keep ();
					else if (proxyAuthEnabled) alias ("auth.password");
					else drop ();
				}
				else if (modifier ("proxyAuth"))
				{
					if (!type.proxyScope)
					{
						keep ();
					}
					else
					{
						const auto normalized = Lower (Trim (value));
						const bool enabled = !(normalized.empty () || normalized == "false");
						addSynthetic (plan, key, "auth.enabled", enabled ? "true" : "false");
						if (enabled && (type.httpProxy || type.connect))
						{
							if (normalized == "true" || normalized == "basic")
								addSynthetic (plan, key, "auth.type", "basic");
							else if (normalized == "digest")
							{
								addSynthetic (plan, key, "auth.type", "digest");
								addSynthetic (plan, key, "auth.realm",
									type.httpProxy ? "I2P HTTP Proxy" : "I2P SSL Proxy");
							}
							else
								addSynthetic (plan, key, "auth.type", normalized);
						}
					}
				}
				else if (modifier ("outproxyType"))
				{
					if (!type.socks)
					{
						keep ();
					}
					else
					{
						const auto normalized = Lower (Trim (value));
						if (normalized == "connect") addSynthetic (plan, key, "outproxytype", "connect");
						else if (normalized == "socks" || normalized == "socks5" || normalized == "auto")
							addSynthetic (plan, key, "outproxytype", "socks5");
						else
							alias ("outproxytype");
					}
				}
				else if (modifier ("i2cp.destination.sigType"))
				{
					const auto code = SignatureTypeCode (value);
					if (!code) throw std::invalid_argument ("Invalid Java signature type");
					addSynthetic (plan, key, "signaturetype", *code);
				}
				else if (isOption && rest.starts_with ("targetForPort."))
				{
					alias (rest);
				}
				else if (isOption && rest.starts_with ("spoofedHost."))
				{
					if (type.httpServer) alias (rest);
					else keep ();
				}
				else if (isOption && rest.starts_with ("ipmapping."))
				{
					if (type.socks) alias (rest);
					else keep ();
				}
				else if (EqualIgnoreCase (std::string_view (key), "i2cp.delayOpen")
					|| (std::string_view (key).size () > 7 && EqualIgnoreCase (std::string_view (key).substr (0, 7), "option.")
						&& EqualIgnoreCase (std::string_view (key).substr (7), "i2cp.delayOpen")))
				{
					bool parsed = false;
					if (!ParseBoolean (value, parsed))
						throw std::invalid_argument ("Invalid Java delayOpen option");
					alias ("i2cp.delayOpen");
				}
				else if (isOption && IsGenericJavaOption (rest))
				{
					alias (rest);
				}
				else
				{
					keep ();
				}
			}

			ptree normalized;
			size_t position = 0;
			for (auto it = fields.begin (); it != fields.end (); ++it, ++position)
			{
				auto & plan = plans[position];
				if (plan.keepOriginal)
				{
					normalized.push_back (std::make_pair (plan.destKey, ptree ()));
					normalized.back ().second.swap (it->second);
				}
				else
				{
					for (const auto & emission : plan.emissions)
					{
						ptree child (std::string (emission.value.data (), emission.value.size ()));
						normalized.push_back (std::make_pair (emission.key, std::move (child)));
					}
				}
			}
			fields.swap (normalized);
		}

		inline void NormalizeSections (boost::property_tree::ptree & sections)
		{
			for (auto & section : sections)
				if (!section.second.empty ()) NormalizeSection (section.second);
		}
	}

	/// An explicit empty key has the same meaning as the omitted option
	/// for torrents. A leading zero tells the DHT to keep state in memory.
	[[nodiscard]] inline bool ConfigureTorrentIdentity (std::string & keys, std::string & dhtFileName)
	{
		if (keys.empty ()) keys = "transient";
		if (!UsesTransientTunnelKeys (keys)) return false;
		if (dhtFileName.empty ()) dhtFileName.push_back ('\0');
		return true;
	}

	// Avoid materializing an arbitrarily large number of sections just
	// to reject the file afterward. Like read_ini, ignore empty sections
	// and count a key before the first header as a top-level entry. A
	// malformed file still gets the usual per-section startup recovery.
	inline bool FitsTunnelSectionBudget (std::string_view text, std::size_t remaining)
	{
		bool header = false, populated = false;
		while (!text.empty ())
		{
			const auto end = text.find ('\n');
			const auto line = text.substr (0, end);
			text.remove_prefix (end == text.npos ? text.size () : end + 1);
			const auto first = line.find_first_not_of (" \t\r\v\f");
			if (first == line.npos || line[first] == ';' || line[first] == '#') continue;
			if (line[first] == '[')
			{
				header = true;
				populated = false;
			}
			else if ((!header || !populated) && line.find ('=', first + 1) != line.npos)
			{
				if (!remaining) return false;
				--remaining;
				populated = true;
			}
		}
		return true;
	}

	// Boost reads an istream. Avoid copying tunnel credentials to another
	// owning stringstream. No writer has access to this get area.
	class TunnelSectionBuffer final : public std::streambuf
	{
	public:
		explicit TunnelSectionBuffer (std::span<std::uint8_t> bytes)
		{
			if (bytes.empty ()) return;
			auto * first = reinterpret_cast<char *> (bytes.data ());
			setg (first, first, first + bytes.size ());
		}
	};

	/// Return false for startup recovery. Reload never accepts part of
	/// the file. The caller owns the bytes throughout the synchronous parse.
	inline bool ParseTunnelSections (SecureBytes & source, TunnelParseMode mode,
		boost::property_tree::ptree & output, std::size_t remaining)
	{
		const auto text = source.as_string_view ();
		auto parse = [&] (std::size_t begin, std::size_t size, boost::property_tree::ptree & result)
		{
			TunnelSectionBuffer buffer (source.mutable_view ().subspan (begin, size));
			std::istream input (&buffer);
			// A stream failure must not look like recoverable INI syntax.
			input.exceptions (std::ios::badbit);
			boost::property_tree::read_ini (input, result);
			if (result.size () > remaining) throw std::length_error ("Tunnel section limit");
			TunnelImportDetail::NormalizeSections (result);
		};
		if (!FitsTunnelSectionBudget (text, remaining))
		{
			if (mode == TunnelParseMode::Reload) throw std::length_error ("Tunnel section limit");
		}
		else
		{
			try
			{
				parse (0, source.size (), output);
				return true;
			}
			catch (const boost::property_tree::ini_parser_error &)
			{
				if (mode == TunnelParseMode::Reload) throw;
			}
		}

		// Startup historically salvages other sections after a syntax
		// error. Never reread the path, log a section name or expose an
		// exception that may contain input supplied by the administrator.
		output.clear ();
		auto recover = [&] (std::size_t begin, std::size_t end)
		{
			if (begin == end) return;
			// A preamble has no section delimiter. Bound its top-level
			// entries even on the recovery path.
			if (!begin && !FitsTunnelSectionBudget (text.substr (0, end), MAX_TUNNEL_CONFIG_SECTIONS))
				throw std::length_error ("Tunnel section limit");
			boost::property_tree::ptree section;
			try
			{
				parse (begin, end - begin, section);
			}
			catch (const boost::property_tree::ini_parser_error &)
			{
				return;
			}
			for (const auto & field : section) output.push_back (field);
			remaining -= section.size ();
		};
		std::size_t begin = 0;
		for (std::size_t line = 0; line < text.size ();)
		{
			const auto end = text.find ('\n', line);
			const auto part = text.substr (line, end == text.npos ? text.npos : end - line);
			const auto first = part.find_first_not_of (" \t\r\v\f");
			if (first != part.npos && part[first] == '[')
			{
				recover (begin, line);
				begin = line;
			}
			if (end == text.npos) break;
			line = end + 1;
		}
		recover (begin, text.size ());
		return false;
	}
}

#endif
