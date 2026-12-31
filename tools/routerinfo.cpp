/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: routerinfo.
 *
 * Reads RouterInfo files and prints their NTCP2/SSU2 addresses,
 * optionally rendered as outbound firewall rules for iptables,
 * nftables, Windows or PF. Listing reports parsed transport slots.
 * Rule generation requires a published numeric endpoint that passes
 * the selected address policy. It only writes text. A separate
 * offline export publishes an unsigned ZIP after explicit consent.
 *
 */

#include "common/getopt.h"
#include <iostream>
#include <memory>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "Crypto.h"
#include "RouterInfo.h"
#include "Transports.h"
#include "common/crypto.hpp"
#include "firewall.hpp"
#include "reseed.hpp"

namespace
{
using i2p::tools::firewall::Backend;
using i2p::tools::firewall::Endpoint;
using i2p::tools::firewall::RenderOptions;
using i2p::tools::firewall::RuleSelection;
using i2p::tools::firewall::Transport;

struct Options
{
	bool ipv6 = false;
	bool legacyFirewall = false;
	bool printPort = false;
	bool yggdrasil = false;
	bool help = false;
	std::optional<Backend> backend;
	bool nftFamilyGiven = false;
	bool nftTableGiven = false;
	bool nftChainGiven = false;
	RenderOptions render;

	bool HasNftOptions () const { return nftFamilyGiven || nftTableGiven || nftChainGiven; }
};

// A later option must not widen a selected family or redirect the rules.
bool SetNftOption (std::string & field, bool & given, std::string_view value)
{
	if (given && field != value)
	{
		std::cerr << "routerinfo: conflicting nftables options\n";
		return false;
	}
	field = value;
	given = true;
	return true;
}

void Usage (const char * program, std::ostream & out)
{
	out << "usage: " << program
		<< " [-6] [-p] [-y] [--firewall=BACKEND] [NFT OPTIONS] routerinfo.dat...\n"
		   "\n"
		   "Print addresses from one or more RouterInfo files.\n"
		   "\n"
		   "  -6                     include IPv6 addresses\n"
		   "  -p                     print ports in address listing (listing only; ignored with a backend)\n"
		   "  -y                     include NTCP2 Yggdrasil addresses (firewall mode requires -6)\n"
		   "  -f                     print legacy iptables OUTPUT fragments\n"
		   "  --firewall=iptables    print full iptables/ip6tables commands\n"
		   "  --firewall=nftables    print nft(8) commands\n"
		   "  --firewall=windows     print PowerShell New-NetFirewallRule commands\n"
		   "  --firewall=pf          print OpenBSD pf.conf rules\n"
		   "  --nft-family=FAMILY    nftables family: inet (default), ip or ip6\n"
		   "  --nft-table=NAME       nftables table (default: filter)\n"
		   "  --nft-chain=NAME       nftables output chain (default: output)\n"
		   "  -h, --help             this help\n"
		   "\n"
		   "All backends produce outbound peer rules for review. The tool only\n"
		   "writes text and never executes or reloads a firewall.\n\n"
		   "Offline export discloses part of your cache in an unsigned ZIP:\n"
		   "  routerinfo --export-reseed --acknowledge-cache-disclosure DATADIR NEW.zip\n";
}

std::optional<Backend> ParseBackend (std::string_view name)
{
	if (name == "iptables") return Backend::Iptables;
	if (name == "nftables") return Backend::Nftables;
	if (name == "windows") return Backend::Windows;
	if (name == "pf") return Backend::Pf;
	return std::nullopt;
}

std::string_view AddressStyle (const i2p::data::RouterInfo::Address & address)
{
	switch (address.transportStyle)
	{
	case i2p::data::RouterInfo::eTransportNTCP2: return "NTCP2";
	case i2p::data::RouterInfo::eTransportSSU2: return "SSU2";
	default: return "???";
	}
}

std::optional<Transport> TransportOf (const i2p::data::RouterInfo::Address & address)
{
	switch (address.transportStyle)
	{
	case i2p::data::RouterInfo::eTransportNTCP2: return Transport::NTCP2;
	case i2p::data::RouterInfo::eTransportSSU2: return Transport::SSU2;
	default: return std::nullopt;
	}
}

void AddAddress (std::vector<std::shared_ptr<const i2p::data::RouterInfo::Address>> & addresses,
	const std::shared_ptr<const i2p::data::RouterInfo::Address> & address)
{
	if (address) addresses.push_back (address);
}

bool PrintRules (const std::string & hash,
	const std::vector<std::shared_ptr<const i2p::data::RouterInfo::Address>> & addresses, const Options & options,
	RuleSelection & selection, std::ostream & out)
{
	bool headerPrinted = false;
	RenderOptions render = options.render;
	render.ruleTag = hash.substr (0, 8);
	for (const auto & address : addresses)
	{
		auto transport = TransportOf (*address);
		if (!transport) continue;
		// Introducer-only SSU2 records lack a direct peer endpoint.
		if (!address->published || address->host.is_unspecified () || address->port <= 0) continue;

		Endpoint endpoint { };
		const auto endpointResult = i2p::tools::firewall::ValidateEndpoint (
			i2p::util::net::FormatAddress (address->host), address->port, *transport, endpoint, render.allowYggdrasil);
		if (endpointResult == i2p::tools::firewall::EndpointRejection::NonPublic) continue;
		if (endpointResult != i2p::tools::firewall::EndpointRejection::None)
		{
			std::cerr << "routerinfo: invalid endpoint\n";
			return false;
		}
		const auto result = selection.Select (endpoint, render);
		if (result == RuleSelection::Result::Skipped) continue;
		if (result == RuleSelection::Result::Full)
		{
			std::cerr << "routerinfo: too many distinct endpoints (max " << RuleSelection::Limit << ")\n";
			return false;
		}
		auto rule = i2p::tools::firewall::Render (endpoint, render);
		if (!rule)
		{
			std::cerr << "routerinfo: cannot render endpoint\n";
			return false;
		}
		if (!headerPrinted)
		{
			out << "# " << hash << std::endl;
			headerPrinted = true;
		}
		out << *rule << std::endl;
	}
	return true;
}

// The caller has already checked explicit disclosure consent.
int ExportSample (const char * cache, const char * output)
{
	i2p::tools::CryptoGuard guard;
	if (!guard)
	{
		std::cerr << "Crypto initialization failed" << std::endl;
		return 1;
	}
	try
	{
		const auto count = i2p::tools::reseed::Export (cache, output);
		if (count)
		{
			std::cout << "Unsigned ZIP exposes a cache sample of " << count << " records.\n";
			return 0;
		}
	}
	catch (...)
	{
	} // Avoid reporting paths or peer identities.
	std::cerr << "routerinfo: export failed (check cache, sample size and new destination)\n";
	return 1;
}
}

/// @brief Render RouterInfo data or explicitly export a cache sample.
///
/// The separate export command requires consent. It keeps public
/// endpoint admission enabled and never emits a firewall rule.
///
/// The default listing and firewall modes inspect the same parsed
/// transport slots. Only a published endpoint can produce a rule.
/// Skip policy exclusions and reject malformed renderer inputs.
///
/// Buffer all inputs before publishing any text. A rejected input
/// leaves stdout empty. A write failure can leave partial output on
/// the destination, so the caller must check the exit status.
///
/// The listing alone uses `-p`. Mesh rules need both `-6` and `-y`.
/// nftables options require `--firewall=nftables`. Legacy `-f` cannot
/// be combined with an explicit backend. Duplicate rules across files
/// are collapsed by family, transport, address and port.
///
/// @return 0 on success (including an empty, already-diagnosed rule
/// set), 1 on usage error, unreadable input, invalid endpoint,
/// conflicting options, output failure or over 4096 distinct rules.
int main (int argc, char * argv[])
{
	if (argc > 1 && std::string_view (argv[1]) == "--export-reseed")
	{
		if (argc != 5 || std::string_view (argv[2]) != "--acknowledge-cache-disclosure")
		{
			Usage (argv[0], std::cerr);
			return 1;
		}
		return ExportSample (argv[3], argv[4]);
	}
	Options options;
	static const option longOptions[]
		= { { "help", no_argument, nullptr, 'h' }, { "firewall", required_argument, nullptr, 'F' },
			  { "nft-family", required_argument, nullptr, 'A' }, { "nft-table", required_argument, nullptr, 'B' },
			  { "nft-chain", required_argument, nullptr, 'C' }, { nullptr, 0, nullptr, 0 } };

	// getopt implementations can echo an entire unrecognized operand.
	opterr = 0;
	int opt;
	while ((opt = getopt_long (argc, argv, "6fpyh", longOptions, nullptr)) != -1)
	{
		switch (opt)
		{
		case '6': options.ipv6 = true; break;
		case 'f': options.legacyFirewall = true; break;
		case 'p': options.printPort = true; break;
		case 'y': options.yggdrasil = true; break;
		case 'h': options.help = true; break;
		case 'F':
		{
			auto backend = ParseBackend (optarg);
			if (!backend)
			{
				std::cerr << "routerinfo: unknown firewall backend" << std::endl;
				return 1;
			}
			if (options.backend && *options.backend != *backend)
			{
				std::cerr << "routerinfo: conflicting firewall backends" << std::endl;
				return 1;
			}
			options.backend = *backend;
			break;
		}
		case 'A':
			if (!SetNftOption (options.render.nftFamily, options.nftFamilyGiven, optarg)) return 1;
			break;
		case 'B':
			if (!SetNftOption (options.render.nftTable, options.nftTableGiven, optarg)) return 1;
			break;
		case 'C':
			if (!SetNftOption (options.render.nftChain, options.nftChainGiven, optarg)) return 1;
			break;
		default: Usage (argv[0], std::cerr); return 1;
		}
	}

	if (options.help)
	{
		Usage (argv[0], std::cout);
		return 0;
	}
	if (options.legacyFirewall && options.backend)
	{
		std::cerr << "routerinfo: -f cannot be combined with --firewall" << std::endl;
		return 1;
	}
	if (options.legacyFirewall && options.HasNftOptions ())
	{
		std::cerr << "routerinfo: nftables options cannot be combined with -f" << std::endl;
		return 1;
	}
	if (optind >= argc)
	{
		Usage (argv[0], std::cerr);
		return 1;
	}
	if (options.legacyFirewall) options.backend = Backend::IptablesLegacy;
	if (options.backend != Backend::Nftables && options.HasNftOptions ())
	{
		std::cerr << "routerinfo: nftables options require --firewall=nftables" << std::endl;
		return 1;
	}
	if (options.backend)
	{
		options.render.backend = *options.backend;
		options.render.allowYggdrasil = options.yggdrasil;
		if (*options.backend == Backend::Nftables)
		{
			if (options.render.nftFamily != "inet" && options.render.nftFamily != "ip"
				&& options.render.nftFamily != "ip6")
			{
				std::cerr << "routerinfo: nft family must be inet, ip or ip6" << std::endl;
				return 1;
			}
			if (!i2p::tools::firewall::IsSafeIdentifier (options.render.nftTable)
				|| !i2p::tools::firewall::IsSafeOutputChain (options.render.nftChain))
			{
				std::cerr << "routerinfo: invalid nft table or chain name" << std::endl;
				return 1;
			}
			if (options.render.nftFamily == "ip6" && !options.ipv6)
			{
				std::cerr << "routerinfo: --nft-family=ip6 requires -6" << std::endl;
				return 1;
			}
		}
	}
	if (options.yggdrasil && options.backend && !options.ipv6)
	{
		std::cerr << "routerinfo: -y firewall rules require -6" << std::endl;
		return 1;
	}

	i2p::tools::CryptoGuard cryptoGuard;
	if (!cryptoGuard)
	{
		std::cerr << "Crypto initialization failed" << std::endl;
		return 1;
	}

	// Preserve documentation ranges in the signed fixture. This
	// process starts no transport. ValidateEndpoint() checks the core
	// ranges independently and requires an opt-in for NTCP2 mesh peers.
	i2p::transport::transports.SetCheckReserved (false);

	RuleSelection selection;
	bool inputError = false;
	std::ostringstream output;
	for (int index = optind; index < argc; ++index)
	{
		const auto inputNumber = index - optind + 1;
		try
		{
			// Share the daemon's bounded regular-file reader. In particular,
			// opening a named pipe must not wait for a writer.
			i2p::data::RouterInfo router (argv[index]);
			if (!router.GetBufferLen ())
			{
				std::cerr << "routerinfo: cannot read input " << inputNumber << '\n';
				inputError = true;
				continue;
			}
			if (router.IsUnreachable () || !router.GetRouterIdentity ())
			{
				std::cerr << "routerinfo: malformed or invalid RouterInfo at input " << inputNumber << '\n';
				inputError = true;
				continue;
			}
			// IsUnreachable() reports a failed parse here. A valid signed
			// descriptor can separately withhold publication via H or U.
			// Match IsPublished() for those flags, including the mesh slot
			// outside its ordinary IPv6 mask. The listing stays diagnostic.
			if (options.backend && (router.IsHidden () || (router.GetCaps () & i2p::data::RouterInfo::eUnreachable)))
				continue;
			const auto hash = router.GetIdentHashBase64 ();

			std::vector<std::shared_ptr<const i2p::data::RouterInfo::Address>> addresses;
			AddAddress (addresses, router.GetPublishedNTCP2V4Address ());
			AddAddress (addresses, router.GetSSU2V4Address ());
			if (options.ipv6)
			{
				AddAddress (addresses, router.GetPublishedNTCP2V6Address ());
				// Diagnostic listing must still show a legacy SSU2 Yggdrasil
				// slot; transport selection uses the strict getter/SelectAddress.
				AddAddress (addresses, router.GetDiagnosticSSU2V6Address ());
			}
			if (options.yggdrasil) AddAddress (addresses, router.GetYggdrasilAddress ());

			if (options.backend)
			{
				if (!PrintRules (hash, addresses, options, selection, output)) return 1;
			}
			else
			{
				output << "Router Hash: " << hash << std::endl;
				for (const auto & address : addresses)
				{
					output << AddressStyle (*address) << ": " << i2p::util::net::FormatAddress (address->host);
					if (options.printPort) output << ":" << address->port;
					output << std::endl;
				}
			}
		}
		catch (...)
		{
			// Exceptions may include paths or peer-controlled data.
			std::cerr << "routerinfo: cannot process input " << inputNumber << '\n';
			return 1;
		}
	}

	if (inputError) return 1;
	if (!output)
	{
		std::cerr << "routerinfo: cannot buffer output\n";
		return 1;
	}
	if (options.backend && selection.Empty ())
		std::cerr << "routerinfo: no endpoint matched the selected backend and family" << std::endl;
	if (!(std::cout << output.str () << std::flush))
	{
		std::cerr << "routerinfo: cannot write output\n";
		return 1;
	}
	return 0;
}
