/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: firewall.
 *
 * Renders outbound allow rules for NTCP2/SSU2 endpoints in iptables,
 * nftables, Windows Firewall and OpenBSD PF syntax. Numeric peers
 * must pass the address policy, including at the render boundary.
 * No firewall command runs here.
 */

#ifndef I2PD_TOOLS_FIREWALL_HPP
#define I2PD_TOOLS_FIREWALL_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include <boost/asio/ip/address.hpp>
#include "AddressFormat.h"
#include "util.h"

namespace i2p::tools::firewall
{
enum class Backend
{
	IptablesLegacy, // -f: preserve the historical rule fragment
	Iptables, // explicit --firewall=iptables: full commands
	Nftables,
	Windows,
	Pf
};

enum class Transport
{
	NTCP2,
	SSU2
};

struct Endpoint
{
	std::string address; // canonical text, no brackets
	uint16_t port;
	Transport transport;
	bool ipv6;
};

struct RenderOptions
{
	Backend backend = Backend::IptablesLegacy;
	std::string nftFamily = "inet";
	std::string nftTable = "filter";
	std::string nftChain = "output";
	std::string ruleTag; // public router hash prefix for unambiguous names
	bool allowYggdrasil = false;
};

inline const char * TransportName (Transport transport)
{
	return transport == Transport::NTCP2 ? "NTCP2" : "SSU2";
}

inline const char * L4Protocol (Transport transport)
{
	return transport == Transport::NTCP2 ? "tcp" : "udp";
}

/// Exclude scope IDs, brackets and whitespace before parsing.
/// The address parser checks the structure of the literal.
inline bool IsNumericAddressText (std::string_view text)
{
	if (text.empty ()) return false;
	return std::all_of (text.begin (), text.end (),
		[] (unsigned char ch)
		{
			return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F') || ch == ':'
				|| ch == '.';
		});
}

/// Only a policy exclusion can be skipped during rule generation.
enum class EndpointRejection
{
	None, ///< accepted and written to the endpoint argument
	NonPublic, ///< numeric but outside the public address policy
	Malformed ///< unparsable or structurally invalid tuple
};

/// Apply the core reserved ranges independently of the transport
/// switch used when inspecting a RouterInfo. Keep the four example
/// networks available for offline fixtures. The router has a separate
/// NTCP2 mesh slot, selected only by an explicit request.
inline bool IsPermittedAddress (const boost::asio::ip::address & address, Transport transport, bool allowYggdrasil)
{
	if (address.is_unspecified () || address.is_loopback () || address.is_multicast ()) return false;
	if (address.is_v4 ())
	{
		const auto network = address.to_v4 ().to_uint () & 0xffffff00u;
		if (network == 0xc0000200u || network == 0xc6336400u || network == 0xcb007100u) return true;
	}
	else
	{
		const auto v6 = address.to_v6 ();
		if (v6.scope_id ()) return false;
		if (i2p::util::net::IsYggdrasilAddress (address)) return allowYggdrasil && transport == Transport::NTCP2;

		// Limit ordinary IPv6 destinations to 2000::/3. Exclude the
		// IETF protocol assignments, 6to4 and 3fff::/20 inside it.
		const auto bytes = v6.to_bytes ();
		if ((bytes[0] & 0xe0) != 0x20) return false;
		if (bytes[0] == 0x20 && bytes[1] == 0x01)
		{
			if (bytes[2] <= 0x01) return false; // 2001::/23
			if (bytes[2] == 0x0d && bytes[3] == 0xb8) return true; // 2001:db8::/32
		}
		if (bytes[0] == 0x20 && bytes[1] == 0x02) return false;
		if (bytes[0] == 0x3f && bytes[1] == 0xff && (bytes[2] & 0xf0) == 0) return false;
	}
	return !i2p::util::net::IsInReservedRange (address);
}

/// Parse a numeric endpoint without consulting DNS. On success write
/// its canonical form to endpoint. Otherwise leave endpoint untouched
/// and distinguish malformed input from a policy exclusion.
inline EndpointRejection ValidateEndpoint (std::string_view addressText, int port, Transport transport,
	Endpoint & endpoint, bool allowYggdrasil = false)
{
	if (transport != Transport::NTCP2 && transport != Transport::SSU2) return EndpointRejection::Malformed;
	if (port < 1 || port > 65535) return EndpointRejection::Malformed;
	if (addressText.empty () || addressText.size () > 64) return EndpointRejection::Malformed;

	if (!IsNumericAddressText (addressText)) return EndpointRejection::Malformed;

	boost::system::error_code ec;
	auto address = boost::asio::ip::make_address (std::string (addressText), ec);
	if (ec) return EndpointRejection::Malformed;
	if (!IsPermittedAddress (address, transport, allowYggdrasil)) return EndpointRejection::NonPublic;

	const auto canonical = i2p::util::net::FormatAddress (address);
	if (!IsNumericAddressText (canonical)) return EndpointRejection::Malformed;
	endpoint = Endpoint { canonical, static_cast<uint16_t> (port), transport, address.is_v6 () };
	return EndpointRejection::None;
}

/// Return a canonical endpoint or no value on any rejection.
inline std::optional<Endpoint> MakeEndpoint (
	std::string_view addressText, int port, Transport transport, bool allowYggdrasil = false)
{
	Endpoint endpoint { };
	if (ValidateEndpoint (addressText, port, transport, endpoint, allowYggdrasil) != EndpointRejection::None)
		return std::nullopt;
	return endpoint;
}

/// A hand-built aggregate must satisfy the current rendering policy
/// even if its creator previously enabled the NTCP2 mesh exception.
inline bool IsValidEndpoint (const Endpoint & endpoint, bool allowYggdrasil = false)
{
	auto parsed = MakeEndpoint (endpoint.address, endpoint.port, endpoint.transport, allowYggdrasil);
	return parsed && parsed->address == endpoint.address && parsed->ipv6 == endpoint.ipv6;
}

inline bool IsAsciiAlpha (unsigned char ch)
{
	return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

inline bool IsAsciiAlnum (unsigned char ch)
{
	return IsAsciiAlpha (ch) || (ch >= '0' && ch <= '9');
}

inline char AsciiLower (unsigned char ch)
{
	return (ch >= 'A' && ch <= 'Z') ? static_cast<char> (ch - 'A' + 'a') : static_cast<char> (ch);
}

inline bool IsReservedNftWord (std::string_view value)
{
	// Retain the reserved-word restrictions for option compatibility.
	// Quote custom identifiers independently of this partial list.
	static constexpr std::array<std::string_view, 38> reserved { { "accept", "add", "chain", "comment", "continue",
		"counter", "ct", "delete", "dnat", "drop", "dup", "flush", "fwd", "goto", "handle", "hook", "inet", "insert",
		"ip", "ip6", "jump", "limit", "list", "log", "masquerade", "meta", "policy", "priority", "queue", "redirect",
		"reject", "return", "rule", "snat", "table", "tcp", "type", "udp" } };
	std::string lower (value.begin (), value.end ());
	std::transform (lower.begin (), lower.end (), lower.begin (), [] (unsigned char ch) { return AsciiLower (ch); });
	return std::find (reserved.begin (), reserved.end (), std::string_view (lower)) != reserved.end ();
}

inline bool IsSafeIdentifier (std::string_view value)
{
	if (value.empty () || value.size () > 64) return false;
	// nft's scanner starts a plain identifier with a letter; a leading
	// underscore is accepted by our old check but not by nft itself.
	if (!IsAsciiAlpha (static_cast<unsigned char> (value.front ()))) return false;
	if (!std::all_of (value.begin () + 1, value.end (),
			[] (unsigned char ch) { return IsAsciiAlnum (ch) || ch == '_' || ch == '-' || ch == '.'; }))
		return false;
	return !IsReservedNftWord (value);
}

/// Catch common hook-name mistakes. The operator must check how
/// traffic reaches the selected chain on the target machine.
inline bool IsSafeOutputChain (std::string_view value)
{
	if (!IsSafeIdentifier (value)) return false;
	std::string lower (value.begin (), value.end ());
	std::transform (lower.begin (), lower.end (), lower.begin (), [] (unsigned char ch) { return AsciiLower (ch); });
	return lower != "input" && lower != "forward" && lower != "prerouting" && lower != "postrouting"
		&& lower != "ingress" && lower != "egress";
}

/// Restrict names, comments and labels to printable characters that
/// cannot break shell, nft, PowerShell or PF quoting.
inline bool IsSafeRuleTag (std::string_view value)
{
	if (value.size () > 64) return false;
	return std::all_of (value.begin (), value.end (),
		[] (unsigned char ch)
		{
			return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '+'
				|| ch == '/' || ch == '=' || ch == '_' || ch == '-' || ch == '~' || ch == '.';
		});
}

/*
	 * Quote-safe escaping for a PowerShell single-quoted literal: each
	 * apostrophe is doubled and CR/LF are dropped so a value cannot end
	 * the string or inject a second command. Other characters pass
	 * through; callers still restrict input with IsSafeRuleTag() and
	 * endpoint validation before rendering.
	 */
inline std::string EscapePowerShell (std::string_view value)
{
	std::string escaped;
	escaped.reserve (value.size ());
	for (char ch : value)
	{
		if (ch == '\'')
			escaped += "''";
		else if (ch != '\r' && ch != '\n')
			escaped.push_back (ch);
	}
	return escaped;
}

/// Reject invalid aggregates even when called outside Render().
/// Preserve the leading space on historical IPv4 fragments.
inline std::optional<std::string> IptablesLegacy (const Endpoint & endpoint, bool allowYggdrasil = false)
{
	if (!IsValidEndpoint (endpoint, allowYggdrasil)) return std::nullopt;
	const std::string rule = " -A OUTPUT -p " + std::string (L4Protocol (endpoint.transport)) + " -d "
		+ endpoint.address + " --dport " + std::to_string (endpoint.port) + " -j ACCEPT";
	return endpoint.ipv6 ? "ip6tables" + rule : rule;
}

/// IPv6 already has its executable prefix in legacy mode.
inline std::optional<std::string> IptablesCommand (const Endpoint & endpoint, bool allowYggdrasil = false)
{
	auto rule = IptablesLegacy (endpoint, allowYggdrasil);
	if (rule && !endpoint.ipv6) rule->insert (0, "iptables");
	return rule;
}

inline std::optional<std::string> Nftables (const Endpoint & endpoint, const RenderOptions & options)
{
	if (!IsValidEndpoint (endpoint, options.allowYggdrasil)) return std::nullopt;
	if (!IsSafeIdentifier (options.nftTable) || !IsSafeOutputChain (options.nftChain)
		|| !IsSafeRuleTag (options.ruleTag))
		return std::nullopt;

	const bool useInet = options.nftFamily == "inet";
	const bool useIp = options.nftFamily == "ip";
	const bool useIp6 = options.nftFamily == "ip6";
	if (!useInet && !useIp && !useIp6) return std::nullopt;
	if ((useIp && endpoint.ipv6) || (useIp6 && !endpoint.ipv6)) return std::nullopt;

	// nft parses the arguments again after the shell removes its
	// quotes. Preserve literal double quotes around custom identifiers
	// and comments, including hyphens and spaces. Both input grammars
	// above exclude single and double quotes.
	const auto identifier = [] (const std::string & name)
	{
		if (name == "filter" || name == "output") return name;
		return "'\"" + name + "\"'";
	};
	const char * family = endpoint.ipv6 ? "ip6" : "ip";
	std::string rule = "nft add rule " + options.nftFamily + " " + identifier (options.nftTable) + " "
		+ identifier (options.nftChain) + " " + family + " daddr " + endpoint.address + " "
		+ L4Protocol (endpoint.transport) + " dport " + std::to_string (endpoint.port) + " accept";
	if (!options.ruleTag.empty ())
		rule += " comment '\"openi2pd " + std::string (TransportName (endpoint.transport)) + " " + options.ruleTag
			+ "\"'";
	return rule;
}

inline std::optional<std::string> Windows (const Endpoint & endpoint, const RenderOptions & options)
{
	if (!IsValidEndpoint (endpoint, options.allowYggdrasil)) return std::nullopt;
	if (!IsSafeRuleTag (options.ruleTag)) return std::nullopt;
	const std::string family = endpoint.ipv6 ? "v6" : "v4";
	std::string addressId = endpoint.address;
	std::replace (addressId.begin (), addressId.end (), ':', '_');
	const auto displayAddress = endpoint.ipv6 ? "[" + endpoint.address + "]" : endpoint.address;
	const std::string name = "openi2pd " + std::string (TransportName (endpoint.transport)) + " " + family + " "
		+ options.ruleTag + " " + displayAddress + ":" + std::to_string (endpoint.port);
	std::string tagId = options.ruleTag;
	std::replace_if (
		tagId.begin (), tagId.end (), [] (unsigned char ch)
		{ return !(IsAsciiAlnum (ch) || ch == '_' || ch == '-' || ch == '.' || ch == '~'); }, '_');
	const std::string ruleName = "openi2pd_" + std::string (TransportName (endpoint.transport)) + "_" + family + "_"
		+ tagId + "_" + addressId + "_" + std::to_string (endpoint.port);
	return "New-NetFirewallRule -Name '" + EscapePowerShell (ruleName) + "' -DisplayName '" + EscapePowerShell (name)
		+ "' -Group 'openi2pd' -Direction Outbound -Action Allow -Protocol "
		+ (endpoint.transport == Transport::NTCP2 ? "TCP" : "UDP") + " -RemoteAddress '"
		+ EscapePowerShell (endpoint.address) + "' -RemotePort " + std::to_string (endpoint.port)
		+ " -ErrorAction Stop";
}

inline std::optional<std::string> Pf (const Endpoint & endpoint, const RenderOptions & options)
{
	if (!IsValidEndpoint (endpoint, options.allowYggdrasil)) return std::nullopt;
	if (!IsSafeRuleTag (options.ruleTag)) return std::nullopt;
	std::string rule = std::string ("pass out quick ") + (endpoint.ipv6 ? "inet6" : "inet") + " proto "
		+ L4Protocol (endpoint.transport) + " to " + endpoint.address + " port " + std::to_string (endpoint.port)
		+ " keep state";
	if (!options.ruleTag.empty ())
	{
		// PF_RULE_LABEL_SIZE includes the terminating NUL. The two
		// transport names contribute different numbers of bytes.
		const auto label = "openi2pd " + std::string (TransportName (endpoint.transport)) + " " + options.ruleTag;
		if (label.size () >= 64) return std::nullopt;
		rule += " label \"" + label + "\"";
	}
	return rule;
}

/// Return true when the selected family includes this endpoint.
inline bool IsSelectedByFamily (const Endpoint & endpoint, const RenderOptions & options)
{
	if (options.backend != Backend::Nftables) return true;
	if (options.nftFamily == "ip") return !endpoint.ipv6;
	if (options.nftFamily == "ip6") return endpoint.ipv6;
	if (options.nftFamily == "inet") return true;
	return false;
}

/// Each renderer checks its own inputs, including the endpoint.
/// An unknown backend or invalid input yields no rule text.
inline std::optional<std::string> Render (const Endpoint & endpoint, const RenderOptions & options)
{
	switch (options.backend)
	{
	case Backend::IptablesLegacy: return IptablesLegacy (endpoint, options.allowYggdrasil);
	case Backend::Iptables: return IptablesCommand (endpoint, options.allowYggdrasil);
	case Backend::Nftables: return Nftables (endpoint, options);
	case Backend::Windows: return Windows (endpoint, options);
	case Backend::Pf: return Pf (endpoint, options);
	default: return std::nullopt;
	}
}

/* Stable deduplication key across multiple RouterInfo files. */
inline std::string EndpointKey (const Endpoint & endpoint)
{
	return std::string (endpoint.ipv6 ? "6|" : "4|") + std::to_string (static_cast<int> (endpoint.transport)) + "|"
		+ endpoint.address + "|" + std::to_string (endpoint.port);
}

/// Track one CLI run across all input files. Call after address
/// validation. Duplicate and excluded endpoints remain harmless even
/// at capacity. The caller must discard its buffered output on Full
/// or on any subsequent failure to render a selected endpoint.
class RuleSelection
{
public:
	static constexpr std::size_t Limit = 4096;
	enum class Result
	{
		Selected,
		Skipped,
		Full
	};

	[[nodiscard]] Result Select (const Endpoint & endpoint, const RenderOptions & options)
	{
		if (!IsSelectedByFamily (endpoint, options)) return Result::Skipped;
		auto key = EndpointKey (endpoint);
		if (m_Seen.contains (key)) return Result::Skipped;
		if (m_Seen.size () >= Limit) return Result::Full;
		m_Seen.insert (std::move (key));
		return Result::Selected;
	}

	bool Empty () const noexcept { return m_Seen.empty (); }

private:
	std::set<std::string> m_Seen;
};
}

#endif
