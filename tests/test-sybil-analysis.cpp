/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: sybil analysis regression.
 *
 * Exercises the pure deterministic bounded Sybil analyzer: biLog2
 * vectors, IP/IPv6 grouping, local proximity, pair distances and
 * caps, routing-key proximity, family matrix, version/caps, runtime
 * ban, profile first-heard/lookup-rate points, threshold clamping,
 * ordering, truncation and reason bounds.
 * No network, filesystem, clock or RNG operations are involved.
 *
 */

#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "SybilAnalysis.h"

using namespace i2p::data;

namespace
{
using Ipv4Bytes = std::array<uint8_t, 4>;
using Ipv6Bytes = std::array<uint8_t, 16>;

bool Near (double left, double right)
{
	return std::fabs (left - right) < 1.0e-9;
}

IdentHash MakeHash (uint8_t first, uint8_t last = 0)
{
	IdentHash hash;
	hash.Fill (0);
	uint8_t * bytes = hash ();
	bytes[0] = first;
	bytes[31] = last;
	return hash;
}

IdentHash MakeSelfHash ()
{
	IdentHash hash;
	hash.Fill (0xEE);
	return hash;
}

IdentHash MakeIndexedHash (size_t index)
{
	IdentHash hash;
	hash.Fill (0);
	uint8_t * bytes = hash ();
	bytes[0] = static_cast<uint8_t> (index & 0xFF);
	bytes[1] = static_cast<uint8_t> ((index >> 8) & 0xFF);
	bytes[2] = static_cast<uint8_t> ((index >> 16) & 0xFF);
	bytes[3] = static_cast<uint8_t> ((index >> 24) & 0xFF);
	bytes[30] = static_cast<uint8_t> (index & 0x55);
	bytes[31] = 1;
	return hash;
}

Ipv4Bytes V4 (uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
	return { a, b, c, d };
}

Ipv6Bytes V6Base ()
{
	return { 0x20, 0x01, 0x0d, 0xb8, 0x00, 0x01, 0x00, 0x02,
		0x00, 0x03, 0x00, 0x04, 0x00, 0x05, 0x00, 0x06 };
}

SybilAnalysisRequest BaseRequest ()
{
	SybilAnalysisRequest request;
	request.selfHash = MakeSelfHash ();
	request.localRoutingKeyToday = MakeHash (0xFF, 0);
	request.localRoutingKeyTomorrow = MakeHash (0xFE, 0);
	request.ourVersion = { 1, 0, 0 }; // suppresses Java 0.9 caps/version block
	request.threshold = SYBIL_DEFAULT_BLOCK_THRESHOLD;
	request.generatedAt = 123456789;
	return request;
}

SybilRouterFacts Router (const IdentHash & hash, bool floodfill = true, bool reachable = true)
{
	SybilRouterFacts facts;
	facts.hash = hash;
	facts.isFloodfill = floodfill;
	facts.hasReachableCapability = reachable;
	facts.version = { 0, 9, 71 };
	return facts;
}

const SybilEntry * FindEntry (const SybilReport & report, const IdentHash & hash)
{
	for (const auto & entry : report.entries)
		if (entry.hash == hash) return &entry;
	return nullptr;
}

double PointsFor (const SybilReport & report, const IdentHash & hash)
{
	const SybilEntry * entry = FindEntry (report, hash);
	assert (entry != nullptr);
	return entry->points;
}

bool HasReasonContaining (const SybilEntry & entry, std::string_view text)
{
	for (const auto & reason : entry.reasons)
		if (reason.find (text) != std::string::npos) return true;
	return false;
}

void TestBiLog2 ()
{
	IdentHash distance;
	distance.Fill (0);
	assert (Near (SybilBiLog2 (distance), -1.0));

	distance ()[31] = 1;
	assert (Near (SybilBiLog2 (distance), 0.5));

	distance.Fill (0);
	distance ()[31] = 2;
	assert (Near (SybilBiLog2 (distance), 1.5));

	distance.Fill (0);
	distance ()[31] = 3;
	assert (Near (SybilBiLog2 (distance), 1.75));

	distance.Fill (0);
	distance ()[31] = 0x80;
	assert (Near (SybilBiLog2 (distance), 7.5));

	distance.Fill (0);
	distance ()[0] = 0x80;
	assert (Near (SybilBiLog2 (distance), 255.5));

	distance.Fill (0);
	distance ()[0] = 0xC0;
	assert (Near (SybilBiLog2 (distance), 255.75));

	distance.Fill (0xFF);
	assert (Near (SybilBiLog2 (distance), 256.0));
}

void TestFixedFormatting ()
{
	assert (SybilFormatFixed2 (0.0) == "0.00");
	assert (SybilFormatFixed2 (12.34) == "12.34");
	assert (SybilFormatFixed2 (-0.5) == "-0.50");
	assert (SybilFormatFixed2 (-100.0) == "-100.00");
	assert (SybilFormatFixed2 (std::numeric_limits<double>::quiet_NaN ()) == "0.00");
	assert (SybilFormatFixed2 (std::numeric_limits<double>::infinity ()) == "0.00");
}

void TestFamilyMatrix ()
{
	struct Case
	{
		SybilFamilyStatus status;
		const char * family;
		const char * ourFamily;
		double expectedPoints;
		bool expectEntry;
	};
	const Case cases[] = {
		{ SybilFamilyStatus::NoFamily, "", "", 0.0, false },
		{ SybilFamilyStatus::UnknownFamily, "other", "", -10.0, true },
		{ SybilFamilyStatus::UnsupportedKey, "other", "", -10.0, true },
		{ SybilFamilyStatus::VerifiedKnownKey, "other", "", -40.0, true },
		{ SybilFamilyStatus::NoSignature, "other", "", 20.0, true },
		{ SybilFamilyStatus::BadSignature, "other", "", 20.0, true },
		{ SybilFamilyStatus::VerifiedKnownKey, "OurFam", "OurFam", -100.0, true },
		{ SybilFamilyStatus::NoSignature, "OurFam", "OurFam", 100.0, true },
		{ SybilFamilyStatus::BadSignature, "OurFam", "OurFam", 100.0, true },
		{ SybilFamilyStatus::UnknownFamily, "OurFam", "OurFam", 100.0, true },
		{ SybilFamilyStatus::UnsupportedKey, "OurFam", "OurFam", 100.0, true },
		{ SybilFamilyStatus::VerifiedKnownKey, "", "", -10.0, true },
	};

	for (const auto & item : cases)
	{
		SybilAnalysisRequest request = BaseRequest ();
		request.ourFamilyName = item.ourFamily;
		SybilRouterFacts router = Router (MakeHash (0x10, 0));
		router.family.status = item.status;
		router.family.name = item.family;
		const std::vector<SybilRouterFacts> routers { router };
		const SybilReport report = AnalyzeSybil (request, routers);
		const SybilEntry * entry = FindEntry (report, router.hash);
		if (!item.expectEntry)
		{
			assert (entry == nullptr);
			continue;
		}
		assert (entry != nullptr);
		assert (Near (entry->points, item.expectedPoints));
		assert (!entry->reasons.empty ());
	}

	// Malicious family text is sanitized and never rendered as HTML.
	SybilAnalysisRequest request = BaseRequest ();
	SybilRouterFacts router = Router (MakeHash (0x10, 0));
	router.family.status = SybilFamilyStatus::UnknownFamily;
	router.family.name = "<a href=\"x\">&bad";
	const std::vector<SybilRouterFacts> routers { router };
	const SybilReport report = AnalyzeSybil (request, routers);
	const SybilEntry * entry = FindEntry (report, router.hash);
	assert (entry != nullptr);
	for (const auto & reason : entry->reasons)
	{
		assert (reason.find ('<') == std::string::npos);
		assert (reason.find ('&') == std::string::npos);
		assert (reason.size () <= SYBIL_MAX_REASON_LENGTH);
	}
}

void TestFamilyExemption ()
{
	const char * exemptNames[] = { "SUNYSB", "stormycloud" };
	for (const char * exemptName : exemptNames)
	{
		SybilAnalysisRequest request = BaseRequest ();
		SybilRouterFacts exempt = Router (MakeHash (0x10, 0));
		exempt.ipv4 = V4 (10, 1, 2, 1);
		exempt.family.status = SybilFamilyStatus::VerifiedKnownKey;
		exempt.family.name = exemptName;
		SybilRouterFacts normal = Router (MakeHash (0x20, 0));
		normal.ipv4 = V4 (10, 1, 2, 2);
		normal.family.status = SybilFamilyStatus::VerifiedKnownKey;
		normal.family.name = "OtherFam";
		const std::vector<SybilRouterFacts> routers { exempt, normal };
		const SybilReport report = AnalyzeSybil (request, routers);
		// Verified other family -40; non-exempt /24 with 1 other +4.
		// The exempt router still counts for the group but gets no /24.
		assert (Near (PointsFor (report, exempt.hash), -40.0));
		const SybilEntry * exemptEntry = FindEntry (report, exempt.hash);
		assert (exemptEntry != nullptr);
		assert (!HasReasonContaining (*exemptEntry, "/24"));
		assert (Near (PointsFor (report, normal.hash), -36.0));
		const SybilEntry * normalEntry = FindEntry (report, normal.hash);
		assert (normalEntry != nullptr);
		assert (HasReasonContaining (*normalEntry, "/24"));
	}
}

void TestIpv4Groups ()
{
	{
		SybilAnalysisRequest request = BaseRequest ();
		SybilRouterFacts first = Router (MakeHash (0x10, 0));
		first.ipv4 = V4 (192, 0, 2, 1);
		SybilRouterFacts second = Router (MakeHash (0x20, 0));
		second.ipv4 = V4 (192, 0, 2, 1);
		const std::vector<SybilRouterFacts> routers { first, second };
		const SybilReport report = AnalyzeSybil (request, routers);
		// Same /32 also belongs to a 2-router /24.
		assert (Near (PointsFor (report, first.hash), 9.0));
		assert (Near (PointsFor (report, second.hash), 9.0));
		assert (HasReasonContaining (*FindEntry (report, first.hash), "/32"));
		assert (HasReasonContaining (*FindEntry (report, first.hash), "/24"));
	}
	{
		SybilAnalysisRequest request = BaseRequest ();
		SybilRouterFacts first = Router (MakeHash (0x10, 0));
		first.ipv4 = V4 (10, 1, 2, 1);
		SybilRouterFacts second = Router (MakeHash (0x20, 0));
		second.ipv4 = V4 (10, 1, 2, 2);
		const std::vector<SybilRouterFacts> routers { first, second };
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (Near (PointsFor (report, first.hash), 4.0));
		assert (!HasReasonContaining (*FindEntry (report, first.hash), "/32"));
		assert (HasReasonContaining (*FindEntry (report, first.hash), "/24"));
	}
	{
		SybilAnalysisRequest request = BaseRequest ();
		std::vector<SybilRouterFacts> routers;
		for (uint8_t i = 0; i < 4; ++i)
		{
			SybilRouterFacts router = Router (MakeHash (static_cast<uint8_t> (0x10 + i * 0x10), 0));
			router.ipv4 = V4 (10, 0, static_cast<uint8_t> (i + 1), 1);
			routers.push_back (router);
		}
		const SybilReport report = AnalyzeSybil (request, routers);
		for (const auto & router : routers)
		{
			assert (Near (PointsFor (report, router.hash), 0.75));
			assert (HasReasonContaining (*FindEntry (report, router.hash), "/16"));
			assert (!HasReasonContaining (*FindEntry (report, router.hash), "/24"));
		}
	}
}

void TestIpv6Groups ()
{
	{
		SybilAnalysisRequest request = BaseRequest ();
		SybilRouterFacts first = Router (MakeHash (0x10, 0));
		first.ipv6 = V6Base ();
		SybilRouterFacts second = Router (MakeHash (0x20, 0));
		Ipv6Bytes secondIp = V6Base ();
		secondIp[15] = 7;
		second.ipv6 = secondIp;
		const std::vector<SybilRouterFacts> routers { first, second };
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (Near (PointsFor (report, first.hash), 2.0));
		assert (HasReasonContaining (*FindEntry (report, first.hash), "/64"));
		assert (!HasReasonContaining (*FindEntry (report, first.hash), "/48"));
	}
	{
		SybilAnalysisRequest request = BaseRequest ();
		std::vector<SybilRouterFacts> routers;
		for (uint8_t i = 0; i < 4; ++i)
		{
			SybilRouterFacts router = Router (MakeHash (static_cast<uint8_t> (0x10 + i * 0x10), 0));
			Ipv6Bytes ip = V6Base ();
			ip[6] = static_cast<uint8_t> (i + 1);
			router.ipv6 = ip;
			routers.push_back (router);
		}
		const SybilReport report = AnalyzeSybil (request, routers);
		for (const auto & router : routers)
		{
			assert (Near (PointsFor (report, router.hash), 1.5));
			assert (HasReasonContaining (*FindEntry (report, router.hash), "/48"));
			assert (!HasReasonContaining (*FindEntry (report, router.hash), "/64"));
		}
	}
}

void TestOurIpProximity ()
{
	struct Case
	{
		std::optional<Ipv4Bytes> local;
		std::optional<Ipv4Bytes> peer;
		double expected;
		bool expectEntry;
	};
	const Case cases[] = {
		{ V4 (10, 1, 2, 3), V4 (10, 1, 2, 3), 25.0, true },
		{ V4 (10, 1, 2, 3), V4 (10, 1, 2, 4), 20.0, true },
		{ V4 (10, 1, 2, 3), V4 (10, 1, 3, 1), 10.0, true },
		{ V4 (10, 1, 2, 3), V4 (10, 2, 0, 1), 0.0, false },
	};
	for (const auto & item : cases)
	{
		SybilAnalysisRequest request = BaseRequest ();
		request.localIpv4 = item.local;
		SybilRouterFacts router = Router (MakeHash (0x10, 0));
		router.ipv4 = item.peer;
		const std::vector<SybilRouterFacts> routers { router };
		const SybilReport report = AnalyzeSybil (request, routers);
		const SybilEntry * entry = FindEntry (report, router.hash);
		if (!item.expectEntry)
		{
			assert (entry == nullptr);
			continue;
		}
		assert (entry != nullptr);
		assert (Near (entry->points, item.expected));
	}

	{
		SybilAnalysisRequest request = BaseRequest ();
		request.localIpv6 = V6Base ();
		SybilRouterFacts same = Router (MakeHash (0x10, 0));
		same.ipv6 = V6Base ();
		const std::vector<SybilRouterFacts> routers { same };
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (Near (PointsFor (report, same.hash), 12.5));
	}
	{
		SybilAnalysisRequest request = BaseRequest ();
		request.localIpv6 = V6Base ();
		SybilRouterFacts same48 = Router (MakeHash (0x10, 0));
		Ipv6Bytes ip = V6Base ();
		ip[7] = 0x09; // same /48, different /64
		same48.ipv6 = ip;
		const std::vector<SybilRouterFacts> routers { same48 };
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (Near (PointsFor (report, same48.hash), 5.0));
	}
	{
		SybilAnalysisRequest request = BaseRequest ();
		request.localIpv6 = V6Base ();
		SybilRouterFacts different = Router (MakeHash (0x10, 0));
		Ipv6Bytes ip = V6Base ();
		ip[5] = 0x09; // different /48
		different.ipv6 = ip;
		const std::vector<SybilRouterFacts> routers { different };
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (FindEntry (report, different.hash) == nullptr);
	}
	{
		// Java skips ::1 and 64:ff9b::/96 in IPv6 extraction.
		SybilAnalysisRequest request = BaseRequest ();
		Ipv6Bytes localhost {};
		localhost[15] = 1;
		request.localIpv6 = localhost;
		SybilRouterFacts router = Router (MakeHash (0x10, 0));
		router.ipv6 = localhost;
		const std::vector<SybilRouterFacts> routers { router };
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (FindEntry (report, router.hash) == nullptr);

		Ipv6Bytes nat64 {};
		nat64[1] = 0x64;
		nat64[2] = 0xff;
		nat64[3] = 0x9b;
		nat64[15] = 9;
		SybilAnalysisRequest nat64Request = BaseRequest ();
		nat64Request.localIpv6 = nat64;
		SybilRouterFacts nat64Router = Router (MakeHash (0x10, 0));
		nat64Router.ipv6 = nat64;
		const std::vector<SybilRouterFacts> nat64Routers { nat64Router };
		const SybilReport nat64Report = AnalyzeSybil (nat64Request, nat64Routers);
		assert (FindEntry (nat64Report, nat64Router.hash) == nullptr);

		// The last prefix bit must still participate in the comparison.
		nat64[11] = 1;
		nat64Request.localIpv6 = nat64;
		nat64Router.ipv6 = nat64;
		const std::vector<SybilRouterFacts> adjacentRouters { nat64Router };
		const SybilReport adjacentReport = AnalyzeSybil (nat64Request, adjacentRouters);
		assert (Near (PointsFor (adjacentReport, nat64Router.hash), 12.5));
	}
}

void TestPairDistance ()
{
	{
		SybilAnalysisRequest request = BaseRequest ();
		SybilRouterFacts first = Router (MakeHash (0x00, 0));
		SybilRouterFacts second = Router (MakeHash (0x00, 1));
		const std::vector<SybilRouterFacts> routers { first, second };
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (report.pairCount == 1);
		assert (!report.pairLimitReached);
		assert (Near (PointsFor (report, first.hash), 483.0));
		assert (Near (PointsFor (report, second.hash), 483.0));
		const SybilEntry * firstEntry = FindEntry (report, first.hash);
		assert (firstEntry != nullptr);
		assert (HasReasonContaining (*firstEntry, "Very close"));
		assert (HasReasonContaining (*firstEntry, "0.50"));
	}
	{
		SybilAnalysisRequest request = BaseRequest ();
		std::vector<SybilRouterFacts> routers;
		for (uint8_t i = 0; i < 7; ++i)
			routers.push_back (Router (MakeHash (0x00, i)));
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (report.pairCount == SYBIL_PAIR_MAX);
		size_t reasonCount = 0;
		for (const auto & entry : report.entries)
		{
			reasonCount += entry.reasons.size ();
			for (const auto & reason : entry.reasons)
				assert (reason.find ("Very close") != std::string::npos);
		}
		assert (reasonCount == 2 * SYBIL_PAIR_MAX);

		std::vector<SybilRouterFacts> reversed (routers.rbegin (), routers.rend ());
		const SybilReport reversedReport = AnalyzeSybil (request, reversed);
		assert (report.entries.size () == reversedReport.entries.size ());
		for (size_t i = 0; i < report.entries.size (); ++i)
		{
			assert (report.entries[i].hash == reversedReport.entries[i].hash);
			assert (Near (report.entries[i].points, reversedReport.entries[i].points));
			assert (report.entries[i].reasons == reversedReport.entries[i].reasons);
		}
	}
	{
		SybilAnalysisRequest request = BaseRequest ();
		std::vector<SybilRouterFacts> routers;
		routers.reserve (1500);
		for (size_t i = 0; i < 1500; ++i)
		{
			SybilRouterFacts facts = Router (MakeIndexedHash (i));
			facts.family.status = SybilFamilyStatus::UnknownFamily;
			facts.family.name = "all";
			routers.push_back (facts);
		}
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (report.pairLimitReached);
		assert (report.pairCount <= SYBIL_PAIR_MAX);
		assert (report.entries.size () == SYBIL_MAX_REPORT_ENTRIES);
		assert (report.entriesTruncated);
	}
}

void TestKeyProximity ()
{
	// Self routing key close to the only router: distance 0.5 => 966.
	SybilAnalysisRequest request = BaseRequest ();
	request.localRoutingKeyToday = MakeHash (0x10, 1);
	request.localRoutingKeyTomorrow = MakeHash (0xFF, 0);
	request.selfHash = MakeHash (0xEE, 0);
	SybilRouterFacts router = Router (MakeHash (0x10, 0));
	const std::vector<SybilRouterFacts> routers { router };
	const SybilReport report = AnalyzeSybil (request, routers);
	assert (Near (PointsFor (report, router.hash), 966.0));
	const SybilEntry * entry = FindEntry (report, router.hash);
	assert (entry != nullptr);
	assert (HasReasonContaining (*entry, "our key our rkey"));
}

void TestVersionAndCaps ()
{
	SybilAnalysisRequest request = BaseRequest ();
	request.ourVersion = { 0, 9, 71 };
	request.includeAll = true;
	std::vector<SybilRouterFacts> routers;
	struct Case
	{
		uint8_t first;
		bool floodfill;
		bool reachable;
		SybilVersion version;
		double expected;
		bool expectEntry;
	};
	const Case cases[] = {
		{ 0x10, true, true, { 0, 9, 71 }, 0.0, false },
		{ 0x11, true, true, { 0, 9, 68 }, 3.0, true },
		{ 0x12, false, true, { 0, 9, 71 }, -5.0, true },
		{ 0x13, true, false, { 0, 9, 71 }, 4.0, true },
		{ 0x14, true, true, { 1, 0, 0 }, 0.0, false },
		{ 0x15, true, true, { 0, 8, 50 }, 20.0, true },
		{ 0x16, true, true, { 2, 0, 0 }, 20.0, true },
		{ 0x17, true, true, { 0, 9, 80 }, 0.0, false },
	};
	for (const auto & item : cases)
	{
		SybilRouterFacts facts = Router (MakeHash (item.first, 0), item.floodfill, item.reachable);
		facts.version = item.version;
		routers.push_back (facts);
	}
	const SybilReport report = AnalyzeSybil (request, routers);
	for (size_t i = 0; i < routers.size (); ++i)
	{
		const SybilEntry * entry = FindEntry (report, routers[i].hash);
		if (!cases[i].expectEntry)
		{
			assert (entry == nullptr);
			continue;
		}
		assert (entry != nullptr);
		assert (Near (entry->points, cases[i].expected));
	}

	// Java returns before caps/version scoring if our version is not
	// 0.9.x; runtime ban scoring is separate and still applies.
	SybilAnalysisRequest early = BaseRequest ();
	early.includeAll = true;
	SybilRouterFacts oldRouter = Router (MakeHash (0x20, 0), false, false);
	oldRouter.version = { 0, 8, 50 };
	const std::vector<SybilRouterFacts> earlyRouters { oldRouter };
	const SybilReport earlyReport = AnalyzeSybil (early, earlyRouters);
	assert (FindEntry (earlyReport, oldRouter.hash) == nullptr);

	SybilRouterFacts banned = oldRouter;
	banned.runtimeBanned = true;
	const std::vector<SybilRouterFacts> bannedRouters { banned };
	const SybilReport bannedReport = AnalyzeSybil (early, bannedRouters);
	assert (Near (PointsFor (bannedReport, banned.hash), SYBIL_POINTS_BANLIST));
	assert (HasReasonContaining (*FindEntry (bannedReport, banned.hash), "Runtime banned"));
}

void TestThresholdAndOrdering ()
{
	SybilAnalysisRequest request = BaseRequest ();
	SybilRouterFacts router = Router (MakeHash (0x10, 0));
	router.family.status = SybilFamilyStatus::BadSignature;
	router.family.name = "bad";
	const std::vector<SybilRouterFacts> routers { router };

	request.threshold = 1.0;
	SybilReport report = AnalyzeSybil (request, routers);
	assert (Near (report.threshold, SYBIL_MIN_BLOCK_POINTS));
	assert (report.overThresholdCount == 1);
	assert (report.generatedAt == request.generatedAt);

	request.threshold = 50.0;
	report = AnalyzeSybil (request, routers);
	assert (Near (report.threshold, 50.0));
	assert (report.overThresholdCount == 0);

	request.threshold = std::numeric_limits<double>::quiet_NaN ();
	report = AnalyzeSybil (request, routers);
	assert (Near (report.threshold, SYBIL_MIN_BLOCK_POINTS));

	SybilAnalysisRequest orderRequest = BaseRequest ();
	SybilRouterFacts z = Router (MakeHash (0x30, 0));
	z.family.status = SybilFamilyStatus::UnknownFamily;
	z.family.name = "z";
	SybilRouterFacts a = Router (MakeHash (0x10, 0));
	a.family.status = SybilFamilyStatus::UnknownFamily;
	a.family.name = "a";
	SybilRouterFacts m = Router (MakeHash (0x20, 0));
	m.family.status = SybilFamilyStatus::UnknownFamily;
	m.family.name = "m";
	const std::vector<SybilRouterFacts> unordered { z, a, m };
	const SybilReport ordered = AnalyzeSybil (orderRequest, unordered);
	assert (ordered.entries.size () == 3);
	assert (ordered.entries[0].hash == a.hash);
	assert (ordered.entries[1].hash == m.hash);
	assert (ordered.entries[2].hash == z.hash);

	SybilRouterFacts high = Router (MakeHash (0x40, 0));
	high.family.status = SybilFamilyStatus::BadSignature;
	high.family.name = "high";
	const std::vector<SybilRouterFacts> orderedInput { a, high, m };
	const SybilReport ranked = AnalyzeSybil (orderRequest, orderedInput);
	assert (ranked.entries.size () == 3);
	assert (ranked.entries[0].hash == high.hash);
	assert (ranked.entries[1].hash == a.hash);

	std::vector<SybilRouterFacts> reversed { m, high, a };
	const SybilReport reversedRanked = AnalyzeSybil (orderRequest, reversed);
	assert (reversedRanked.entries.size () == ranked.entries.size ());
	for (size_t i = 0; i < ranked.entries.size (); ++i)
	{
		assert (ranked.entries[i].hash == reversedRanked.entries[i].hash);
		assert (Near (ranked.entries[i].points, reversedRanked.entries[i].points));
		assert (ranked.entries[i].reasons == reversedRanked.entries[i].reasons);
	}

	// includeAll=false filters non-floodfills completely.
	SybilAnalysisRequest filterRequest = BaseRequest ();
	SybilRouterFacts nonff = Router (MakeHash (0x50, 0), false, true);
	nonff.family.status = SybilFamilyStatus::UnknownFamily;
	nonff.family.name = "x";
	const std::vector<SybilRouterFacts> nonffRouters { nonff };
	assert (AnalyzeSybil (filterRequest, nonffRouters).entries.empty ());
	filterRequest.includeAll = true;
	const SybilReport included = AnalyzeSybil (filterRequest, nonffRouters);
	assert (Near (PointsFor (included, nonff.hash), -10.0));
}

void TestHardCaps ()
{
	// Router input cap.
	{
		SybilAnalysisRequest request = BaseRequest ();
		request.includeAll = true;
		std::vector<SybilRouterFacts> routers;
		routers.reserve (SYBIL_MAX_ROUTERS + 1);
		for (size_t i = 0; i <= SYBIL_MAX_ROUTERS; ++i)
			routers.push_back (Router (MakeIndexedHash (i), false, true));
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (report.inputTruncated);
		assert (report.analyzedRouters == SYBIL_MAX_ROUTERS);
		assert (report.floodfillCount == 0);
		assert (report.entries.empty ());
	}

	// Report entry cap with non-floodfill points.
	{
		SybilAnalysisRequest request = BaseRequest ();
		request.includeAll = true;
		request.ourVersion = { 0, 9, 71 };
		std::vector<SybilRouterFacts> routers;
		routers.reserve (300);
		for (size_t i = 0; i < 300; ++i)
		{
			SybilRouterFacts facts = Router (MakeIndexedHash (i), false, true);
			facts.version = { 0, 9, 71 };
			routers.push_back (facts);
		}
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (!report.inputTruncated);
		assert (report.entriesTruncated);
		assert (report.scoredRouters == 300);
		assert (report.entries.size () == SYBIL_MAX_REPORT_ENTRIES);
	}

	// Destination cap, point accumulation beyond the reason cap, label
	// sanitization and reason length.
	{
		SybilAnalysisRequest request = BaseRequest ();
		const IdentHash routerHash = MakeHash (0x10, 0);
		SybilRouterFacts router = Router (routerHash);
		const IdentHash closeKey = MakeHash (0x10, 1);
		for (size_t i = 0; i < SYBIL_MAX_LOCAL_DESTINATIONS + 1; ++i)
		{
			SybilLocalDestination destination;
			destination.hash = MakeIndexedHash (i + 1000);
			destination.routingKeyToday = closeKey;
			destination.routingKeyTomorrow = MakeHash (0xFF, 0);
			destination.label = i == 0 ? std::string ("<a href=\"x\">bad")
				: std::string (200, 'A');
			request.localDestinations.push_back (std::move (destination));
		}
		const std::vector<SybilRouterFacts> routers { router };
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (report.destinationsTruncated);
		assert (report.entries.size () == 1);
		const SybilEntry & entry = report.entries[0];
		assert (entry.reasons.size () == SYBIL_MAX_REASONS_PER_ROUTER);
		assert (entry.reasonPoints.size () == entry.reasons.size ());
		// 64 destinations, each with one close routing key: 966 each.
		assert (Near (entry.points, 64.0 * 966.0));
		for (size_t i = 0; i < entry.reasons.size (); ++i)
		{
			const auto & reason = entry.reasons[i];
			assert (Near (entry.reasonPoints[i], 966.0));
			assert (reason.size () <= SYBIL_MAX_REASON_LENGTH);
			assert (reason.find ('<') == std::string::npos);
			assert (reason.find ('&') == std::string::npos);
		}
	}
}

void TestDestinationProximity ()
{
	SybilAnalysisRequest request = BaseRequest ();
	SybilRouterFacts router = Router (MakeHash (0x10, 0));
	SybilLocalDestination destination;
	destination.hash = MakeIndexedHash (5000);
	destination.routingKeyToday = MakeHash (0x10, 1);
	destination.routingKeyTomorrow = MakeHash (0xFF, 0);
	destination.label = "mysite.i2p";
	request.localDestinations.push_back (destination);
	const std::vector<SybilRouterFacts> routers { router };
	const SybilReport report = AnalyzeSybil (request, routers);
	assert (!report.destinationsTruncated);
	assert (Near (PointsFor (report, router.hash), 966.0));
	const SybilEntry * entry = FindEntry (report, router.hash);
	assert (entry != nullptr);
	assert (HasReasonContaining (*entry, "mysite.i2p"));
}

void TestProfilePoints ()
{
	constexpr uint64_t DAY = SYBIL_DAY_MS;
	constexpr uint64_t NOW = 10 * DAY;
	auto expectedNewPoints = [] (uint64_t ageMs)
	{
		if (ageMs < 1) ageMs = 1;
		if (ageMs >= SYBIL_PROFILE_NEW_AGE_MS) return 0.0;
		const double window = static_cast<double> (SYBIL_PROFILE_NEW_AGE_MS);
		return std::min (SYBIL_POINTS_NEW, (window - static_cast<double> (ageMs)) / (window / SYBIL_POINTS_NEW));
	};
	auto requestFor = [] (uint64_t now)
	{
		SybilAnalysisRequest request = BaseRequest ();
		request.generatedAt = now;
		return request;
	};

	// First-heard boundaries: age 0 and 1 both clamp to 1 ms, a future
	// timestamp also clamps to 1, 2 days minus 1 ms still scores and
	// exactly 2 days or an unknown timestamp does not.
	{
		const uint64_t heardAges[] = { 0, 1, 2 * DAY - 1 };
		for (size_t i = 0; i < std::size (heardAges); ++i)
		{
			SybilAnalysisRequest request = requestFor (NOW + i);
			const uint64_t heard = request.generatedAt - heardAges[i];
			SybilRouterFacts router = Router (MakeHash (static_cast<uint8_t> (0x10 + i), 0));
			router.firstHeardAtMs = heard;
			const std::vector<SybilRouterFacts> routers { router };
			const SybilReport report = AnalyzeSybil (request, routers);
			const auto age = heardAges[i] == 0 ? 1 : heardAges[i];
			assert (Near (PointsFor (report, router.hash), expectedNewPoints (age)));
			const SybilEntry * entry = FindEntry (report, router.hash);
			assert (entry != nullptr);
			assert (HasReasonContaining (*entry, "First heard"));
			for (const auto & reason : entry->reasons)
				assert (reason.size () <= SYBIL_MAX_REASON_LENGTH && reason.find ('<') == std::string::npos
					&& reason.find ('&') == std::string::npos);
		}

		SybilAnalysisRequest request = requestFor (NOW);
		SybilRouterFacts future = Router (MakeHash (0x14, 0));
		future.firstHeardAtMs = NOW + 5000;
		SybilRouterFacts twoDays = Router (MakeHash (0x15, 0));
		twoDays.firstHeardAtMs = NOW - 2 * DAY;
		SybilRouterFacts unknown = Router (MakeHash (0x16, 0));
		unknown.firstHeardAtMs = 0;
		const std::vector<SybilRouterFacts> routers { future, twoDays, unknown };
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (Near (PointsFor (report, future.hash), expectedNewPoints (1)));
		assert (FindEntry (report, twoDays.hash) == nullptr);
		assert (FindEntry (report, unknown.hash) == nullptr);
	}

	// request.generatedAt is the only clock used for age.
	{
		SybilRouterFacts router = Router (MakeHash (0x20, 0));
		router.firstHeardAtMs = NOW - 6 * 60 * 60 * 1000ULL; // 6 hours old
		const std::vector<SybilRouterFacts> routers { router };
		const SybilReport first = AnalyzeSybil (requestFor (NOW), routers);
		assert (Near (PointsFor (first, router.hash), 3.5));
		const SybilReport later = AnalyzeSybil (requestFor (NOW + 6 * 60 * 60 * 1000ULL), routers);
		assert (Near (PointsFor (later, router.hash), 3.0));
	}

	// Profile terms are floodfill-only. Runtime-ban scoring still applies
	// to a selected non-floodfill router when includeAll is true.
	{
		SybilAnalysisRequest request = requestFor (NOW);
		request.includeAll = true;
		SybilRouterFacts nonFloodfill = Router (MakeHash (0x30, 0), false, true);
		nonFloodfill.firstHeardAtMs = NOW;
		nonFloodfill.lookupFailures = 100;
		nonFloodfill.lookupEvents = 100;
		const std::vector<SybilRouterFacts> single { nonFloodfill };
		assert (FindEntry (AnalyzeSybil (request, single), nonFloodfill.hash) == nullptr);

		nonFloodfill.runtimeBanned = true;
		const SybilReport banned = AnalyzeSybil (request, single);
		assert (Near (PointsFor (banned, nonFloodfill.hash), SYBIL_POINTS_BANLIST));
		const SybilEntry * entry = FindEntry (banned, nonFloodfill.hash);
		assert (entry != nullptr && entry->reasons.size () == 1);
		assert (HasReasonContaining (*entry, "Runtime banned"));
		assert (!HasReasonContaining (*entry, "First heard"));
		assert (!HasReasonContaining (*entry, "Lookup fail"));
	}

	// Floodfill runtime ban combines with both profile terms.
	{
		SybilAnalysisRequest request = requestFor (NOW);
		SybilRouterFacts router = Router (MakeHash (0x40, 0));
		router.runtimeBanned = true;
		router.firstHeardAtMs = NOW;
		router.lookupFailures = 100;
		router.lookupEvents = 100;
		const std::vector<SybilRouterFacts> routers { router };
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (Near (PointsFor (report, router.hash),
			expectedNewPoints (1) + SYBIL_POINTS_BANLIST + 10.0));
		const SybilEntry * entry = FindEntry (report, router.hash);
		assert (entry != nullptr);
		assert (HasReasonContaining (*entry, "Runtime banned"));
		assert (HasReasonContaining (*entry, "First heard"));
		assert (HasReasonContaining (*entry, "Lookup fail rate 100%"));
	}

	// Failed lookup rate: events == 0, exactly 40%, just above 40% and
	// 100%. Reasons remain bounded plain text.
	{
		struct Case { uint32_t failures; uint32_t events; bool expect; double expected; };
		const Case cases[] = {
			{ 0, 0, false, 0.0 },
			{ 4, 10, false, 0.0 }, // avg == 40
			{ 41, 100, true, (41.0 - 40.0) / 6.0 },
			{ 5, 10, true, (50.0 - 40.0) / 6.0 },
			{ 100, 100, true, 10.0 },
			{ 0, 100, false, 0.0 },
		};
		SybilAnalysisRequest request = requestFor (NOW);
		for (size_t i = 0; i < std::size (cases); ++i)
		{
			SybilRouterFacts router = Router (MakeHash (static_cast<uint8_t> (0x50 + i), 0));
			router.lookupFailures = cases[i].failures;
			router.lookupEvents = cases[i].events;
			const std::vector<SybilRouterFacts> routers { router };
			const SybilReport report = AnalyzeSybil (request, routers);
			const SybilEntry * entry = FindEntry (report, router.hash);
			if (!cases[i].expect)
			{
				assert (entry == nullptr);
				continue;
			}
			assert (entry != nullptr);
			assert (Near (entry->points, cases[i].expected));
			assert (HasReasonContaining (*entry, "Lookup fail rate"));
			if (i == 2) assert (HasReasonContaining (*entry, "41%"));
			for (const auto & reason : entry->reasons)
				assert (reason.size () <= SYBIL_MAX_REASON_LENGTH && reason.find ('<') == std::string::npos
					&& reason.find ('&') == std::string::npos);
		}
	}

	// Saturated counters do not overflow the percentage or point math.
	{
		SybilAnalysisRequest request = requestFor (NOW);
		SybilRouterFacts full = Router (MakeHash (0x60, 0));
		full.lookupFailures = std::numeric_limits<uint32_t>::max ();
		full.lookupEvents = std::numeric_limits<uint32_t>::max ();
		SybilRouterFacts half = Router (MakeHash (0x61, 0));
		half.lookupFailures = std::numeric_limits<uint32_t>::max () / 2;
		half.lookupEvents = std::numeric_limits<uint32_t>::max ();
		const std::vector<SybilRouterFacts> routers { full, half };
		const SybilReport report = AnalyzeSybil (request, routers);
		assert (Near (PointsFor (report, full.hash), 10.0));
		const double avg = 100.0 * static_cast<double> (half.lookupFailures)
			/ static_cast<double> (half.lookupEvents);
		assert (Near (PointsFor (report, half.hash), (avg - 40.0) / 6.0));
		assert (std::isfinite (PointsFor (report, half.hash)));
	}
}

void TestReasonPoints ()
{
	SybilAnalysisRequest request = BaseRequest ();
	request.ourFamilyName = "ours";
	request.localIpv4 = V4 (10, 1, 2, 3);
	SybilRouterFacts router = Router (MakeHash (0x10, 0));
	router.ipv4 = V4 (10, 1, 2, 3);
	router.family.status = SybilFamilyStatus::BadSignature;
	router.family.name = "ours";
	router.runtimeBanned = true;
	const std::vector<SybilRouterFacts> routers { router };
	const SybilReport report = AnalyzeSybil (request, routers);
	const SybilEntry * entry = FindEntry (report, router.hash);
	assert (entry != nullptr);
	assert (entry->reasonPoints.size () == entry->reasons.size ());
	assert (entry->reasons.size () == 3);
	assert (Near (entry->reasonPoints[0], SYBIL_POINTS_BAD_OUR_FAMILY));
	assert (Near (entry->reasonPoints[1], SYBIL_POINTS_US_IPV4_32));
	assert (Near (entry->reasonPoints[2], SYBIL_POINTS_BANLIST));
	double reasonSum = 0.0;
	for (double points : entry->reasonPoints) reasonSum += points;
	assert (Near (reasonSum, entry->points));
	assert (Near (entry->points, 100.0 + 25.0 + 10.0));
}

void TestReasonSanitization ()
{
	std::string controls = "a";
	controls.push_back ('\0');
	controls += "b\r\nc\x1f" "d";
	controls.push_back ('\x7f');
	controls += "e";
	const std::string cleaned = SanitizeSybilReason (controls);
	assert (cleaned == "a b  c d e");
	for (char ch : cleaned)
		assert (ch >= 0x20 && ch != 0x7f);

	const std::string bidi
		= "x\xE2\x80\xAEy\xE2\x81\xA6z\xD8\x9Cq\xC2\x85w\xEF\xBB\xBFv";
	assert (SanitizeSybilReason (bidi) == "xyzq wv");

	assert (SanitizeSybilReason ("a\xFF") == "a_");
	assert (SanitizeSybilReason ("a\xC3") == "a_");
	assert (SanitizeSybilReason ("\xC0\xAF") == "__");

	std::string atLimit (158, 'a');
	atLimit += "\xC3\xA9";
	assert (SanitizeSybilReason (atLimit).size () == 160);
	std::string splitLimit (159, 'a');
	splitLimit += "\xC3\xA9";
	const std::string truncated = SanitizeSybilReason (splitLimit);
	assert (truncated.size () == 159);
	assert (SanitizeSybilReason (std::string (200, 'A')).size ()
		== SYBIL_MAX_REASON_LENGTH);
}
} // namespace

int main ()
{
	TestBiLog2 ();
	TestFixedFormatting ();
	TestFamilyMatrix ();
	TestFamilyExemption ();
	TestIpv4Groups ();
	TestIpv6Groups ();
	TestOurIpProximity ();
	TestPairDistance ();
	TestKeyProximity ();
	TestVersionAndCaps ();
	TestThresholdAndOrdering ();
	TestHardCaps ();
	TestDestinationProximity ();
	TestProfilePoints ();
	TestReasonPoints ();
	TestReasonSanitization ();
	return 0;
}
