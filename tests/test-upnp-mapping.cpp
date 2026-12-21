/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test upnp mapping.
 *
 * Compile-free regression for the UPnP mapping policy helpers: lease
 * bounds, same-host IGD refusal, public-routability/double-NAT address
 * validation, mapping ownership decisions, bounded owned-mapping and
 * per-port status snapshots, permanent-only lease handling and
 * rate-limited IGD revalidation. No IGD, network or MiniUPnPc call is
 * made.
 *
 */

#include <iostream>
#include <string>

#include "../daemon/UPnP.h"

namespace
{
int failures = 0;

void Check (bool condition, const std::string & what)
{
	if (condition) return;
	std::cerr << "FAIL: " << what << std::endl;
	++failures;
}
}

int main ()
{
	using namespace i2p::transport;

	// --- lease duration
	// ---------------------------------------------------
	{
		Check (UPNP_LEASE_DURATION_SECONDS == 3 * 60 * 60, "default lease is three hours");
		Check (FormatUPnPLeaseDuration () == "10800", "default lease is 10800 seconds");
		Check (FormatUPnPLeaseDuration (1) == "1", "a short lease is honoured");
		Check (FormatUPnPLeaseDuration (60) == "60", "explicit lease is honoured");
		Check (FormatUPnPLeaseDuration (0) == "10800", "zero falls back to the default lease");
		Check (FormatUPnPLeaseDuration (0) != "0", "a permanent lease is never formatted");
		Check (FormatUPnPLeaseDuration (UPNP_MAX_LEASE_DURATION_SECONDS)
				== std::to_string (UPNP_MAX_LEASE_DURATION_SECONDS),
			"maximum lease is honoured exactly");
		Check (FormatUPnPLeaseDuration (UPNP_MAX_LEASE_DURATION_SECONDS + 1000)
				== std::to_string (UPNP_MAX_LEASE_DURATION_SECONDS),
			"lease above the maximum is clamped");
		Check (FormatUPnPLeaseDuration (static_cast<unsigned> (-1))
				== std::to_string (UPNP_MAX_LEASE_DURATION_SECONDS),
			"overflowing lease input is clamped");
	}

	// --- same-host IGD
	// ----------------------------------------------------
	{
		Check (IsSameHostIGD ("", "192.168.1.10"), "empty external address is refused");
		Check (IsSameHostIGD ("0.0.0.0", "192.168.1.10"), "0.0.0.0 is refused");
		Check (IsSameHostIGD ("127.0.0.1", "192.168.1.10"), "loopback is refused");
		Check (IsSameHostIGD ("127.10.0.2", "192.168.1.10"), "loopback range is refused");
		Check (IsSameHostIGD ("::1", "192.168.1.10"), "IPv6 loopback is refused");
		Check (IsSameHostIGD ("::", "192.168.1.10"), "unspecified IPv6 is refused");
		Check (IsSameHostIGD ("192.168.1.10", "192.168.1.10"), "external equal to the local address is refused");
		Check (IsSameHostIGD (" 192.168.1.10 ", "\t192.168.1.10"), "whitespace does not hide a same-host IGD");
		Check (!IsSameHostIGD ("203.0.113.7", "192.168.1.10"), "an ordinary IGD is accepted");
		Check (!IsSameHostIGD ("2001:db8::1", "192.168.1.10"), "an IPv6 IGD is accepted");
		Check (!IsSameHostIGD ("203.0.113.7", ""), "a missing local address does not refuse an IGD");
	}

	// --- external address validation
	// -----------------------------------------
	{
		using Class = UPnPExternalAddressClass;
		Check (ClassifyUPnPExternalAddress ("") == Class::Empty, "empty external address is empty");
		Check (ClassifyUPnPExternalAddress ("   ") == Class::Empty, "whitespace external address is empty");
		Check (ClassifyUPnPExternalAddress ("example.com") == Class::Invalid,
			"an IGD-supplied hostname is not parsed as an address");
		Check (ClassifyUPnPExternalAddress ("not-an-address") == Class::Invalid,
			"malformed external address is invalid");
		Check (ClassifyUPnPExternalAddress ("192.168.1.10") == Class::Private, "RFC1918 is private");
		Check (ClassifyUPnPExternalAddress ("10.1.2.3") == Class::Private, "10/8 is private");
		Check (ClassifyUPnPExternalAddress ("172.16.0.1") == Class::Private, "172.16/12 is private");
		Check (ClassifyUPnPExternalAddress ("172.31.255.255") == Class::Private, "172.31 is private");
		Check (ClassifyUPnPExternalAddress ("100.64.0.1") == Class::CarrierGradeNat, "CGNAT is detected");
		Check (ClassifyUPnPExternalAddress ("100.127.255.255") == Class::CarrierGradeNat,
			"upper CGNAT bound is detected");
		Check (ClassifyUPnPExternalAddress ("127.0.0.1") == Class::Loopback, "IPv4 loopback is detected");
		Check (ClassifyUPnPExternalAddress ("169.254.1.2") == Class::LinkLocal, "IPv4 link-local is detected");
		Check (ClassifyUPnPExternalAddress ("0.0.0.0") == Class::Unspecified, "IPv4 unspecified is detected");
		Check (ClassifyUPnPExternalAddress ("224.0.0.1") == Class::Multicast, "IPv4 multicast is detected");
		Check (ClassifyUPnPExternalAddress ("255.255.255.255") == Class::Reserved, "broadcast is reserved");
		Check (ClassifyUPnPExternalAddress ("192.0.2.1") == Class::Reserved, "documentation IPv4 is reserved");
		Check (ClassifyUPnPExternalAddress ("198.18.0.1") == Class::Reserved, "benchmark IPv4 is reserved");
		Check (ClassifyUPnPExternalAddress ("198.51.100.1") == Class::Reserved,
			"documentation IPv4 /24 is reserved");
		Check (ClassifyUPnPExternalAddress ("203.0.113.1") == Class::Reserved,
			"second documentation IPv4 /24 is reserved");
		Check (ClassifyUPnPExternalAddress ("::1") == Class::Loopback, "IPv6 loopback is detected");
		Check (ClassifyUPnPExternalAddress ("::") == Class::Unspecified, "IPv6 unspecified is detected");
		Check (ClassifyUPnPExternalAddress ("fe80::1") == Class::LinkLocal, "IPv6 link-local is detected");
		Check (ClassifyUPnPExternalAddress ("fc00::1") == Class::Private, "IPv6 ULA is private");
		Check (ClassifyUPnPExternalAddress ("fd12:3456::1") == Class::Private, "IPv6 ULA fd00::/8 is private");
		Check (ClassifyUPnPExternalAddress ("ff02::1") == Class::Multicast, "IPv6 multicast is detected");
		Check (ClassifyUPnPExternalAddress ("2001:db8::1") == Class::Reserved,
			"IPv6 documentation address is reserved");
		Check (ClassifyUPnPExternalAddress ("64:ff9b::808:808") == Class::Nat64,
			"NAT64 well-known prefix is refused");
		Check (ClassifyUPnPExternalAddress ("64:ff9b::192.168.0.1") == Class::Nat64,
			"NAT64 embedding a private address is refused");
		Check (ClassifyUPnPExternalAddress ("64:ff9b:1::1") == Class::Nat64,
			"NAT64 local-use prefix is refused");
		Check (ClassifyUPnPExternalAddress ("::ffff:192.168.0.1") == Class::Ipv4Mapped,
			"IPv4-mapped private address is detected");
		Check (ClassifyUPnPExternalAddress ("::ffff:8.8.8.8") == Class::Ipv4Mapped,
			"IPv4-mapped public address is still refused by reserved policy");
		Check (ClassifyUPnPExternalAddress ("::127.0.0.1") == Class::Ipv4Compatible,
			"IPv4-compatible loopback is detected");

		for (const char * address : { "1.1.1.1", "8.8.8.8", "93.184.216.34", "2606:4700:4700::1111",
				 "2001:4860:4860::8888" })
			Check (IsPubliclyRoutableUPnPExternalAddress (address),
				std::string ("public address accepted: ") + address);
		Check (IsPubliclyRoutableUPnPExternalAddress ("  8.8.8.8  "),
			"surrounding whitespace is trimmed before validation");
		for (const char * address : { "", "example.com", "0.0.0.0", "10.0.0.1", "100.64.0.1",
				 "127.0.0.1", "169.254.1.1", "172.16.0.1", "192.168.1.1", "198.18.0.1",
				 "224.0.0.1", "255.255.255.255", "::", "::1", "fe80::1", "fc00::1", "ff02::1",
				 "2001:db8::1", "64:ff9b::808:808", "64:ff9b:1::1", "::ffff:8.8.8.8",
				 "::ffff:10.0.0.1", "::127.0.0.1" })
			Check (!IsPubliclyRoutableUPnPExternalAddress (address),
				std::string ("non-public address refused: ") + address);
	}

	// --- existing mapping ownership
	// ---------------------------------------
	{
		Check (IsOwnUPnPMapping ("192.168.1.10", "28080", "192.168.1.10", "28080"),
			"identical mapping is renewable in place");
		Check (IsOwnUPnPMapping (" 192.168.1.10 ", "28080\t", "192.168.1.10", "28080"),
			"mapping comparison trims IGD fields");
		Check (!IsOwnUPnPMapping ("192.168.1.11", "28080", "192.168.1.10", "28080"),
			"mapping owned by another host is not ours");
		Check (!IsOwnUPnPMapping ("192.168.1.10", "28081", "192.168.1.10", "28080"),
			"mapping for another internal port is not ours");
		Check (!IsOwnUPnPMapping ("", "", "192.168.1.10", "28080"), "empty mapping is not ours");
		Check (!IsOwnUPnPMapping ("192.168.1.10", "28080", "", ""), "missing local target is not ours");
	}

	// --- mapping decisions and alternate ports
	// -----------------------------
	{
		Check (DecideUPnPMapping (false, "", "", "192.168.1.10", "28080", false)
				== UPnPMappingDecision::AddNew,
			"absent mapping is added");
		Check (DecideUPnPMapping (true, "192.168.1.10", "28080", "192.168.1.10", "28080", false)
				== UPnPMappingDecision::RenewOwned,
			"own mapping is renewed in place");
		Check (DecideUPnPMapping (true, "192.168.1.11", "28080", "192.168.1.10", "28080", true)
				== UPnPMappingDecision::ChooseAlternateExternalPort,
			"foreign mapping causes an alternate external port choice");
		Check (DecideUPnPMapping (true, "192.168.1.11", "28080", "192.168.1.10", "28080", false)
				== UPnPMappingDecision::RefuseConflict,
			"foreign mapping with no alternate is refused");
		Check (DecideUPnPMapping (true, "192.168.1.10", "28081", "192.168.1.10", "28080", false)
				== UPnPMappingDecision::RefuseConflict,
			"another internal port with no alternate is refused");
		Check (DecideUPnPMapping (true, "", "", "192.168.1.10", "28080", true)
				== UPnPMappingDecision::ChooseAlternateExternalPort,
			"incomplete mapping details are never treated as ours");

		Check (!SelectUPnPExternalPort (0, 0).has_value (), "zero internal port has no candidate");
		Check (!SelectUPnPExternalPort (28080, UPNP_MAX_EXTERNAL_PORT_ATTEMPTS).has_value (),
			"candidate selection is bounded");
		Check (SelectUPnPExternalPort (28080, 0).value_or (0) == 28080, "first candidate matches internal port");
		Check (SelectUPnPExternalPort (28080, 1).value_or (0) == 28081, "next candidate advances by one");
		Check (SelectUPnPExternalPort (65535, 1).value_or (0) == 1024,
			"alternate candidate wraps into the user port range");
		Check (SelectUPnPExternalPort (1023, 1).value_or (0) == 1024,
			"alternate candidate never drops below the user port range");
		for (size_t attempt = 0; attempt < UPNP_MAX_EXTERNAL_PORT_ATTEMPTS; ++attempt)
		{
			const auto candidate = SelectUPnPExternalPort (28080, attempt);
			Check (candidate.has_value (), "all bounded candidate attempts exist");
			if (!candidate) continue;
			Check (*candidate >= UPNP_MIN_ALTERNATE_EXTERNAL_PORT || attempt == 0,
				"alternate candidate is a user port");
			if (attempt > 0)
				Check (*candidate != SelectUPnPExternalPort (28080, attempt - 1).value_or (*candidate),
					"successive candidates are distinct");
		}
	}

	// --- permanent-only lease failure (725)
	// --------------------------------
	{
		Check (ClassifyUPnPMappingResult (0) == UPnPMappingResult::Success, "zero is success");
		Check (ClassifyUPnPMappingResult (718) == UPnPMappingResult::ConflictInMappingEntry,
			"718 is a mapping conflict");
		Check (ClassifyUPnPMappingResult (725) == UPnPMappingResult::PermanentLeaseUnsupported,
			"725 reports permanent-lease-only refusal");
		Check (ClassifyUPnPMappingResult (724) == UPnPMappingResult::Failed, "724 is a general failure");
		Check (ClassifyUPnPMappingResult (501) == UPnPMappingResult::Failed, "501 is a general failure");
		Check (ClassifyUPnPMappingResult (-3) == UPnPMappingResult::Failed, "transport failure is a failure");
	}

	// --- bounded owned mapping snapshot
	// ------------------------------------
	{
		UPnPOwnedMappings owned;
		Check (owned.Size () == 0, "owned snapshot starts empty");
		Check (!owned.Record (UPnPProtocol::Udp, 28080, "", 28080), "empty host is rejected");
		Check (!owned.Record (UPnPProtocol::Udp, 28080, "192.168.1.10", 0), "zero internal port is rejected");
		Check (!owned.Record (UPnPProtocol::Udp, 28080, "this-host-is-too-long", 28080),
			"oversized host is rejected by the bounded snapshot");
		Check (owned.Record (UPnPProtocol::Udp, 28080, " 192.168.1.10 ", 28080),
			"owned mapping is recorded");
		Check (owned.Record (UPnPProtocol::Udp, 28080, "192.168.1.10", 28080),
			"duplicate record is idempotent");
		Check (owned.Size () == 1, "duplicate does not consume capacity");
		Check (owned.Contains (UPnPProtocol::Udp, 28080, "192.168.1.10", 28080), "exact key is found");
		Check (!owned.Contains (UPnPProtocol::Tcp, 28080, "192.168.1.10", 28080),
			"protocol is part of the key");
		Check (!owned.Contains (UPnPProtocol::Udp, 28081, "192.168.1.10", 28080),
			"external port is part of the key");
		Check (!owned.Contains (UPnPProtocol::Udp, 28080, "192.168.1.11", 28080),
			"internal host is part of the key");
		uint16_t externalPort = 0;
		Check (owned.FindByTarget (UPnPProtocol::Udp, "192.168.1.10", 28080, externalPort)
				&& externalPort == 28080,
			"owned target resolves to its external port");
		Check (!owned.FindByTarget (UPnPProtocol::Udp, "192.168.1.10", 28081, externalPort),
			"unknown target is not owned");
		Check (owned.Record (UPnPProtocol::Tcp, 28081, "192.168.1.10", 28081), "second mapping is recorded");
		Check (owned.Size () == 2, "second mapping grows the bounded snapshot");
		Check (owned.Remove (UPnPProtocol::Udp, 28080, "192.168.1.10", 28080), "exact mapping is removed");
		Check (!owned.Contains (UPnPProtocol::Udp, 28080, "192.168.1.10", 28080), "removed mapping is gone");
		Check (owned.Size () == 1, "removal shrinks the snapshot");
		Check (owned.RemoveByTarget (UPnPProtocol::Tcp, "192.168.1.10", 28081), "target removal works");
		Check (owned.Size () == 0, "target removal shrinks the snapshot");

		UPnPOwnedMappings full;
		for (size_t i = 0; i < UPNP_MAX_OWNED_MAPPINGS; ++i)
			Check (full.Record (UPnPProtocol::Udp, static_cast<uint16_t> (40000 + i), "192.168.1.10",
					  static_cast<uint16_t> (40000 + i)),
				"capacity fill succeeds");
		Check (full.Size () == UPNP_MAX_OWNED_MAPPINGS, "snapshot reaches its bound");
		Check (!full.Record (UPnPProtocol::Udp, 50000, "192.168.1.10", 50000),
			"owned snapshot refuses additions beyond its bound");
		Check (full.Size () == UPNP_MAX_OWNED_MAPPINGS, "refused addition does not change size");
		Check (full.RemoveByTarget (UPnPProtocol::Udp, "192.168.1.10", 40000),
			"bounded snapshot can still release an owned entry");
	}

	// --- per-port status aggregation
	// -------------------------------------
	{
		const UPnPStatus status;
		Check (!status.enabled && !status.mapped && status.lastError == 0, "status defaults are inert");
		Check (status.reason == UPnPStatusReason::None, "default status reason is none");
		Check (status.externalAddressClass == UPnPExternalAddressClass::Unknown,
			"default external address class is unknown");
		Check (status.portCount == 0 && status.mappedPortCount == 0, "default port counts are zero");
		Check (!status.ports[0].present, "default port entries are absent");
	}
	{
		UPnPStatus status;
		Check (RecordUPnPPortStatus (status, UPnPProtocol::Udp, 28080, 28080, true, UPnPStatusReason::Mapped, 0),
			"mapped port status is recorded");
		Check (status.mapped && status.portCount == 1 && status.mappedPortCount == 1,
			"one mapped port sets the global summary");
		Check (status.lastError == 0, "successful mapping clears the last error");
		const auto * udpStatus = FindUPnPPortStatus (status, UPnPProtocol::Udp, 28080);
		Check (udpStatus && udpStatus->present && udpStatus->mapped && udpStatus->externalPort == 28080
				&& udpStatus->reason == UPnPStatusReason::Mapped && udpStatus->error == 0,
			"per-port mapped details are stored");

		Check (RecordUPnPPortStatus (status, UPnPProtocol::Tcp, 28081, 30081, false,
				  UPnPStatusReason::PermanentLeaseUnsupported, 725),
			"failed port status is recorded");
		Check (status.mapped && status.portCount == 2 && status.mappedPortCount == 1,
			"a second port failure does not clear the mapped summary of another port");
		Check (status.lastError == 725, "per-port failure is visible at the top level");
		const auto * tcpStatus = FindUPnPPortStatus (status, UPnPProtocol::Tcp, 28081);
		Check (tcpStatus && !tcpStatus->mapped && tcpStatus->externalPort == 30081 && tcpStatus->error == 725
				&& tcpStatus->reason == UPnPStatusReason::PermanentLeaseUnsupported,
			"725 failure details are retained per port");

		Check (RecordUPnPPortStatus (status, UPnPProtocol::Udp, 28080, 28080, false,
				  UPnPStatusReason::MappingFailed, 501),
			"existing mapped port can transition to failed");
		Check (!status.mapped && status.portCount == 2 && status.mappedPortCount == 0,
			"all failed ports clear the global mapped summary");
		Check (status.lastError == 501, "latest port failure is visible");
		udpStatus = FindUPnPPortStatus (status, UPnPProtocol::Udp, 28080);
		Check (udpStatus && !udpStatus->mapped && udpStatus->error == 501
				&& udpStatus->reason == UPnPStatusReason::MappingFailed,
			"failed entry keeps its own error");

		for (size_t i = 0; i < UPNP_MAX_STATUS_PORTS + 2; ++i)
			Check (RecordUPnPPortStatus (status, UPnPProtocol::Udp, static_cast<uint16_t> (30000 + i),
					  static_cast<uint16_t> (30000 + i), true, UPnPStatusReason::Mapped, 0),
				"status entry is recorded within bound");
		Check (status.portCount == UPNP_MAX_STATUS_PORTS,
			"status port snapshot remains bounded");
		Check (status.mappedPortCount <= status.portCount
				&& status.mappedPortCount <= UPNP_MAX_STATUS_PORTS,
			"mapped port count remains bounded");
	}

	// --- revalidation and rediscovery decisions
	// -----------------------------
	{
		using Decision = UPnPRevalidationDecision;
		Check (DecideUPnPRevalidation (false, false, 0, 0, 0) == Decision::Rediscover,
			"never-attempted IGD is rediscovered");
		Check (DecideUPnPRevalidation (false, false, 1000, 900, 0) == Decision::KeepCurrent,
			"failed IGD rediscovery respects the cooldown");
		Check (DecideUPnPRevalidation (false, false, 900 + UPNP_REDISCOVERY_COOLDOWN_SECONDS, 900, 0)
				== Decision::Rediscover,
			"failed IGD rediscovery resumes after the cooldown");
		Check (DecideUPnPRevalidation (true, false, 1000 + UPNP_REDISCOVERY_INTERVAL_SECONDS - 1, 900, 1000)
				== Decision::KeepCurrent,
			"healthy IGD is not rediscovered before the periodic interval");
		Check (DecideUPnPRevalidation (true, false, 1000 + UPNP_REDISCOVERY_INTERVAL_SECONDS, 900, 1000)
				== Decision::Rediscover,
			"healthy IGD is refreshed at the periodic interval");
		Check (DecideUPnPRevalidation (true, true, 1000 + UPNP_REDISCOVERY_COOLDOWN_SECONDS - 1, 1000, 1000)
				== Decision::KeepCurrent,
			"dead mapping rediscovery respects the cooldown");
		Check (DecideUPnPRevalidation (true, true, 1000 + UPNP_REDISCOVERY_COOLDOWN_SECONDS, 1000, 1000)
				== Decision::Rediscover,
			"dead mapping triggers rediscovery after the cooldown");
		Check (DecideUPnPRevalidation (true, true, 500, 1000, 1000) == Decision::KeepCurrent,
			"backwards clock does not cause excessive rediscovery");
	}

	if (failures)
	{
		std::cerr << failures << " UPnP mapping checks failed" << std::endl;
		return 1;
	}
	std::cout << "UPnP mapping checks passed" << std::endl;
	return 0;
}
