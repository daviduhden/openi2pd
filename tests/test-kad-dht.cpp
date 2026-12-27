/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test kad dht.
 *
 * Checks deterministic Kademlia insertion and insertion-order
 * independence, exact-hash lookup, duplicate replacement, leaf removal
 * with sibling promotion, filtered cleanup and collapse, throwing and
 * reentrant const queries, zero-count/default filters and full node
 * release on destruction.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Identity.h"
#include "KadDHT.h"
#include "RouterInfo.h"

// Deterministic Kademlia ownership and tree-shape checks. The
// identities are built from fixed key bytes rather than generated keys,
// and no network, filesystem or netDb component is used.

namespace
{
using namespace i2p::data;

class TestRouterInfo : public RouterInfo
{
public:
	TestRouterInfo () = default;
};

struct TestNode
{
	std::shared_ptr<RouterInfo> router;
	IdentHash hash;
};

void TestTagBitBounds ()
{
	IdentHash hash;
	hash.Fill (0xff);
	for (int bit = 0; bit < static_cast<int> (IdentHash::len * 8); ++bit)
		assert (hash.GetBit (bit) == (0x80 >> (bit % 8)));
	assert (hash.GetBit (-1) == 0);
	assert (hash.GetBit (std::numeric_limits<int>::min ()) == 0);
	assert (hash.GetBit (static_cast<int> (IdentHash::len * 8)) == 0);
	assert (hash.GetBit (std::numeric_limits<int>::max ()) == 0);

	// The boundary belongs to each tag width, not only identity hashes.
	Tag<8> shortTag;
	shortTag.Fill (0xff);
	assert (shortTag.GetBit (63) == 1);
	assert (shortTag.GetBit (64) == 0);
	assert (shortTag.GetBit (-8) == 0);
	hash.Fill (0);
	assert (hash.GetBit (0) == 0);
	assert (hash.GetBit (255) == 0);
}

template <std::size_t width> void TestTagEncodingBoundsForWidth ()
{
	Tag<width> tag;
	tag.Fill (0);
	const auto full64 = tag.ToBase64 ();
	const auto full32 = tag.ToBase32 ();
	for (const auto length : std::array<std::size_t, 4> { 0, 1, width / 2, width })
	{
		// Zero-filled prefixes provide independent encoding vectors.
		const auto expected64 = std::string ((length * 8 + 5) / 6, 'A') + std::string ((3 - length % 3) % 3, '=');
		const auto expected32 = std::string ((length * 8 + 4) / 5, 'a');
		assert (tag.ToBase64 (length) == expected64);
		assert (tag.ToBase32 (length) == expected32);
	}

	const int negative = -1;
	for (const auto length : std::array<std::size_t, 3> {
			 width + 1, std::numeric_limits<std::size_t>::max (), static_cast<std::size_t> (negative) })
	{
		bool rejected64 = false, rejected32 = false;
		try
		{
			(void)tag.ToBase64 (length);
		}
		catch (const std::length_error &)
		{
			rejected64 = true;
		}
		try
		{
			(void)tag.ToBase32 (length);
		}
		catch (const std::length_error &)
		{
			rejected32 = true;
		}
		assert (rejected64 && rejected32);
		// Rejection cannot damage later full-width encodings or tag bytes.
		assert (tag.ToBase64 () == full64);
		assert (tag.ToBase32 () == full32);
		assert (tag.IsZero ());
	}
}

void TestTagEncodingBounds ()
{
	TestTagEncodingBoundsForWidth<8> ();
	TestTagEncodingBoundsForWidth<32> ();
}

TestNode MakeNode (uint32_t seed)
{
	Identity identity { };
	uint32_t state = seed * 2654435761u + 1u;
	auto next = [&state] ()
	{
		state = state * 1664525u + 1013904223u;
		return static_cast<uint8_t> (state >> 24);
	};
	for (auto & byte : identity.publicKey) byte = next ();
	for (auto & byte : identity.signingKey) byte = next ();
	identity.certificate[0] = 0;
	identity.certificate[1] = 0;
	identity.certificate[2] = 0;

	auto identityEx = std::make_shared<IdentityEx> (identity);
	auto router = std::make_shared<TestRouterInfo> ();
	router->SetRouterIdentity (identityEx);
	auto hash = router->GetIdentHash ();
	return { std::move (router), hash };
}

std::vector<TestNode> MakeNodes (size_t count)
{
	std::vector<TestNode> nodes;
	nodes.reserve (count);
	for (size_t i = 0; i < count; ++i) nodes.push_back (MakeNode (static_cast<uint32_t> (i)));
	return nodes;
}

const TestNode * FindFirstBit (const std::vector<TestNode> & nodes, bool one)
{
	for (const auto & node : nodes)
		if ((node.hash.GetBit (0) != 0) == one) return &node;
	return nullptr;
}

void TestInsertFindAndDuplicates ()
{
	DHTTable table;
	auto probe = MakeNode (0);
	assert (table.GetSize () == 0);
	assert (!table.FindClosest (probe.hash));
	assert (table.FindClosest (probe.hash, 0, nullptr).empty ());

	table.Insert (nullptr);
	assert (table.GetSize () == 0);

	auto nodes = MakeNodes (4);
	for (const auto & node : nodes)
	{
		table.Insert (node.router);
		assert (table.FindClosest (node.hash) == node.router);
	}
	assert (table.GetSize () == nodes.size ());

	// Every inserted identity is reachable at its exact hash.
	for (const auto & node : nodes) assert (table.FindClosest (node.hash) == node.router);

	// A rejected filter must hide an exact match, an accepting one must
	// return it. This is the existing filter contract, not a new one.
	assert (table.FindClosest (nodes[0].hash, [] (const std::shared_ptr<RouterInfo> &) { return false; }) == nullptr);
	assert (table.FindClosest (
				nodes[0].hash, [&nodes] (const std::shared_ptr<RouterInfo> & r) { return r == nodes[0].router; })
		== nodes[0].router);

	auto closest = table.FindClosest (nodes[0].hash, 10, nullptr);
	assert (closest.size () == nodes.size ());
	for (const auto & node : nodes)
		assert (std::find (closest.begin (), closest.end (), node.router) != closest.end ());
	assert (closest.front () == nodes[0].router);

	// A duplicate router replaces the stored object without growing the
	// table. Two RouterInfo instances can share one identity hash.
	auto sameIdentity = MakeNode (1);
	assert (sameIdentity.hash == nodes[1].hash);
	assert (sameIdentity.router != nodes[1].router);
	table.Insert (sameIdentity.router);
	assert (table.GetSize () == nodes.size ());
	assert (table.FindClosest (nodes[1].hash) == sameIdentity.router);
	table.Insert (sameIdentity.router);
	assert (table.GetSize () == nodes.size ());
}

void TestRemoveLeafAndPromotion ()
{
	auto candidates = MakeNodes (16);
	auto zero = FindFirstBit (candidates, false);
	auto one = FindFirstBit (candidates, true);
	assert (zero && one);
	assert (zero->hash.GetBit (0) == 0);
	assert (one->hash.GetBit (0) != 0);

	DHTTable table;
	table.Insert (zero->router);
	table.Insert (one->router);
	assert (table.GetSize () == 2);

	assert (table.Remove (zero->hash));
	assert (table.GetSize () == 1);
	assert (table.FindClosest (zero->hash) == one->router);
	assert (table.FindClosest (one->hash) == one->router);

	// Removing one side of the root split promotes the surviving router to
	// the root, so the printed tree is a single leaf again.
	std::stringstream promoted;
	table.Print (promoted);
	assert (promoted.str () == ">" + GetIdentHashAbbreviation (one->hash) + "\n");

	assert (!table.Remove (zero->hash));
	assert (table.GetSize () == 1);
	assert (table.Remove (one->hash));
	assert (table.GetSize () == 0);
	assert (!table.FindClosest (one->hash));
	assert (!table.Remove (one->hash));
}

void TestClear ()
{
	DHTTable table;
	auto nodes = MakeNodes (6);
	for (const auto & node : nodes) table.Insert (node.router);
	assert (table.GetSize () == nodes.size ());

	table.Clear ();
	assert (table.GetSize () == 0);
	assert (!table.FindClosest (nodes[0].hash));

	// The root remains usable after Clear and repeated Clear is safe.
	table.Insert (nodes[2].router);
	assert (table.GetSize () == 1);
	assert (table.FindClosest (nodes[2].hash) == nodes[2].router);
	table.Clear ();
	table.Clear ();
	assert (table.GetSize () == 0);
	assert (!table.FindClosest (nodes[2].hash));
}

void TestCleanupWithFilter ()
{
	auto nodes = MakeNodes (5);
	DHTTable table;
	for (const auto & node : nodes) table.Insert (node.router);

	// Keep exactly one router and prune every other leaf and branch.
	const auto keep = nodes[2];
	table.Cleanup ([&keep] (const std::shared_ptr<RouterInfo> & r) { return r == keep.router; });
	assert (table.GetSize () == 1);
	assert (table.FindClosest (keep.hash) == keep.router);
	for (const auto & node : nodes)
		if (node.hash != keep.hash) assert (table.FindClosest (node.hash) == keep.router);

	// A filter accepting everything leaves the table unchanged.
	table.Clear ();
	for (const auto & node : nodes) table.Insert (node.router);
	table.Cleanup ([] (const std::shared_ptr<RouterInfo> &) { return true; });
	assert (table.GetSize () == nodes.size ());
	for (const auto & node : nodes) assert (table.FindClosest (node.hash) == node.router);

	// A filter rejecting everything is equivalent to Clear, but the filter
	// path must still prune all nodes and promote nothing.
	table.Cleanup ([] (const std::shared_ptr<RouterInfo> &) { return false; });
	assert (table.GetSize () == 0);
	assert (!table.FindClosest (nodes[0].hash));

	// An empty filter takes the unconditional Clear path.
	std::function<bool (const std::shared_ptr<RouterInfo> &)> emptyFilter;
	for (const auto & node : nodes) table.Insert (node.router);
	table.Cleanup (emptyFilter);
	assert (table.GetSize () == 0);
	assert (!table.FindClosest (nodes[0].hash));

	// Filtering one side of a split must promote the kept sibling.
	auto candidates = MakeNodes (16);
	auto zero = FindFirstBit (candidates, false);
	auto one = FindFirstBit (candidates, true);
	assert (zero && one);

	DHTTable filtered;
	filtered.Insert (zero->router);
	filtered.Insert (one->router);
	filtered.Cleanup ([one] (const std::shared_ptr<RouterInfo> & r) { return r == one->router; });
	assert (filtered.GetSize () == 1);
	std::stringstream promoted;
	filtered.Print (promoted);
	assert (promoted.str () == ">" + GetIdentHashAbbreviation (one->hash) + "\n");
}

void TestThrowingPredicateStateRestoration ()
{
	auto nodes = MakeNodes (16);
	DHTTable table;
	for (const auto & node : nodes) table.Insert (node.router);

	int calls = 0;
	bool threw = false;
	try
	{
		(void)table.FindClosest (nodes[0].hash,
			[&calls] (const std::shared_ptr<RouterInfo> &) -> bool
			{
				++calls;
				throw std::runtime_error ("find");
			});
	}
	catch (const std::runtime_error &)
	{
		threw = true;
	}
	assert (threw && calls == 1);

	// A throwing query must not leave a filter behind for later calls.
	assert (table.FindClosest (nodes[0].hash) == nodes[0].router);
	assert (table.FindClosest (nodes[0].hash, 4).size () == 4);

	threw = false;
	try
	{
		(void)table.FindClosest (nodes[0].hash, 4,
			[] (const std::shared_ptr<RouterInfo> &) -> bool { throw std::runtime_error ("find-many"); });
	}
	catch (const std::runtime_error &)
	{
		threw = true;
	}
	assert (threw);
	assert (table.FindClosest (nodes[0].hash, 4).size () == 4);

	// Cleanup predicate failures propagate without stale state or
	// structural damage; earlier decisions stay counted consistently.
	threw = false;
	try
	{
		table.Cleanup ([] (const std::shared_ptr<RouterInfo> &) -> bool { throw std::runtime_error ("cleanup"); });
	}
	catch (const std::runtime_error &)
	{
		threw = true;
	}
	assert (threw);
	assert (table.GetSize () == nodes.size ());
	assert (table.FindClosest (nodes[0].hash) == nodes[0].router);

	int seen = 0;
	threw = false;
	try
	{
		table.Cleanup (
			[&seen] (const std::shared_ptr<RouterInfo> &) -> bool
			{
				if (++seen == 2) throw std::runtime_error ("cleanup-partial");
				return false;
			});
	}
	catch (const std::runtime_error &)
	{
		threw = true;
	}
	assert (threw && seen == 2);
	assert (table.GetSize () == nodes.size () - 1);
	assert (table.FindClosest (nodes[0].hash) != nullptr);

	table.Cleanup ([] (const std::shared_ptr<RouterInfo> &) { return true; });
	assert (table.GetSize () == nodes.size () - 1);
	assert (table.FindClosest (nodes[0].hash, nodes.size (), [] (const std::shared_ptr<RouterInfo> &) { return true; })
				.size ()
		== nodes.size () - 1);
}

void TestConstReentrantQueries ()
{
	auto nodes = MakeNodes (16);
	DHTTable table;
	for (const auto & node : nodes) table.Insert (node.router);

	const DHTTable & constTable = table;
	const auto outerTarget = nodes[3].hash;
	const auto innerTarget = nodes[11].hash;
	const auto expectedInner = constTable.FindClosest (innerTarget);
	assert (expectedInner == nodes[11].router);

	size_t predicateCalls = 0;
	const auto outer = constTable.FindClosest (outerTarget,
		[&] (const std::shared_ptr<RouterInfo> & router)
		{
			++predicateCalls;
			const auto inner
				= constTable.FindClosest (innerTarget, [] (const std::shared_ptr<RouterInfo> &) { return true; });
			assert (inner == expectedInner);
			return router == nodes[3].router;
		});
	assert (outer == nodes[3].router);
	assert (predicateCalls == 1);

	const auto list = constTable.FindClosest (outerTarget, 4,
		[&] (const std::shared_ptr<RouterInfo> &)
		{
			const auto innerList
				= constTable.FindClosest (innerTarget, 2, [] (const std::shared_ptr<RouterInfo> &) { return true; });
			assert (innerList.size () == 2);
			assert (innerList.front () == nodes[11].router);
			return true;
		});
	assert (list.size () == 4);
	assert (list.front () == nodes[3].router);
}

void TestNoFilterAndZeroCount ()
{
	auto nodes = MakeNodes (8);
	DHTTable table;
	for (const auto & node : nodes) table.Insert (node.router);

	const auto target = nodes[2].hash;
	const auto expected
		= table.FindClosest (target, nodes.size (), [] (const std::shared_ptr<RouterInfo> &) { return true; });
	assert (expected.size () == nodes.size ());

	using Filter = std::function<bool (const std::shared_ptr<RouterInfo> &)>;
	const Filter empty;
	assert (table.FindClosest (target, nodes.size ()) == expected);
	assert (table.FindClosest (target, nodes.size (), empty) == expected);
	assert (table.FindClosest (target) == expected.front ());
	assert (table.FindClosest (target, empty) == expected.front ());
	assert (table.FindClosest (target, nullptr) == expected.front ());

	int invocations = 0;
	const auto none = table.FindClosest (target, 0,
		[&invocations] (const std::shared_ptr<RouterInfo> &)
		{
			++invocations;
			return true;
		});
	assert (none.empty ());
	assert (invocations == 0);
	assert (table.FindClosest (target, 0, nullptr).empty ());
	assert (table.FindClosest (target, 0, empty).empty ());

	DHTTable emptyTable;
	assert (!emptyTable.FindClosest (target));
	assert (emptyTable.FindClosest (target, 4).empty ());
	assert (emptyTable.FindClosest (target, 4, empty).empty ());
}

void TestCleanupCollapse ()
{
	auto nodes = MakeNodes (16);
	DHTTable table;
	for (const auto & node : nodes) table.Insert (node.router);

	const auto keep = nodes[7];
	table.Cleanup ([&keep] (const std::shared_ptr<RouterInfo> & r) { return r == keep.router; });
	assert (table.GetSize () == 1);
	assert (table.FindClosest (keep.hash) == keep.router);
	for (const auto & node : nodes) assert (table.FindClosest (node.hash) == keep.router);
	assert (table.FindClosest (keep.hash, 4).size () == 1);

	std::stringstream collapsed;
	table.Print (collapsed);
	assert (collapsed.str () == ">" + GetIdentHashAbbreviation (keep.hash) + "\n");
}

void TestInsertionOrdering ()
{
	auto nodes = MakeNodes (16);
	DHTTable forward;
	DHTTable reverse;
	for (const auto & node : nodes) forward.Insert (node.router);
	for (auto it = nodes.rbegin (); it != nodes.rend (); ++it) reverse.Insert (it->router);
	assert (forward.GetSize () == nodes.size ());
	assert (reverse.GetSize () == nodes.size ());

	for (const auto & probe : nodes)
	{
		assert (forward.FindClosest (probe.hash) == probe.router);
		assert (reverse.FindClosest (probe.hash) == probe.router);
		const auto all = forward.FindClosest (
			probe.hash, nodes.size (), [] (const std::shared_ptr<RouterInfo> &) { return true; });
		const auto reversed = reverse.FindClosest (
			probe.hash, nodes.size (), [] (const std::shared_ptr<RouterInfo> &) { return true; });
		assert (all == reversed);
		assert (all.size () == nodes.size ());
		assert (all.front () == probe.router);
	}

	const auto & rejected = nodes[0].router;
	const auto rejectFirst = [&rejected] (const std::shared_ptr<RouterInfo> & r) { return r != rejected; };
	assert (forward.FindClosest (nodes[0].hash, rejectFirst) == reverse.FindClosest (nodes[0].hash, rejectFirst));
	assert (forward.FindClosest (nodes[0].hash, nodes.size (), rejectFirst)
		== reverse.FindClosest (nodes[0].hash, nodes.size (), rejectFirst));
}

void TestDestructionAndRelease ()
{
	auto nodes = MakeNodes (16);

	// Destroying a populated tree must release every node through the
	// unique_ptr chain.
	{
		DHTTable table;
		for (const auto & node : nodes) table.Insert (node.router);
		assert (table.GetSize () == nodes.size ());
	}

	// Clear, rebuild and remove every node. This exercises leaf deletion,
	// branch pruning and promotion before the final destructor runs.
	{
		DHTTable table;
		for (const auto & node : nodes) table.Insert (node.router);
		table.Clear ();
		for (const auto & node : nodes) table.Insert (node.router);
		for (const auto & node : nodes) assert (table.Remove (node.hash));
		assert (table.GetSize () == 0);
	}
}
}

int main ()
{
	TestTagBitBounds ();
	TestTagEncodingBounds ();
	TestInsertFindAndDuplicates ();
	TestRemoveLeafAndPromotion ();
	TestClear ();
	TestCleanupWithFilter ();
	TestThrowingPredicateStateRestoration ();
	TestConstReentrantQueries ();
	TestNoFilterAndZeroCount ();
	TestCleanupCollapse ();
	TestInsertionOrdering ();
	TestDestructionAndRelease ();
	return 0;
}
