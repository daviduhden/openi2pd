/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: server-tunnel access filter regression.
 *
 * Exercises the `filterDefinition` grammar
 * (default/explicit/file/record),
 * first-match-wins ordering, the record threshold, bounded file
 * reloading,
 * invalid-grammar rejection and the legacy accesslist upgrade. No
 * sockets,
 * threads or timers are used.
 *
 */

#include <cassert>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "I2PTunnelAccessFilter.h"
#include "Identity.h"

namespace
{
using i2p::client::FilterDefinition;
using i2p::client::ParseLegacyAccessList;
using i2p::client::TunnelAccessFilter;

i2p::data::IdentHash MakeIdentity (uint8_t first, uint8_t second, uint8_t third)
{
	i2p::data::IdentHash identity;
	identity.Fill (0);
	uint8_t * bytes = identity;
	bytes[0] = first;
	bytes[1] = second;
	bytes[2] = third;
	bytes[3] = 0x11;
	return identity;
}

std::string MakeDefinition (const std::string & text, bool expectValid = true)
{
	std::string error;
	auto definition = FilterDefinition::Parse (text, error);
	if (expectValid)
	{
		assert (definition);
		assert (error.empty ());
	}
	else
	{
		assert (!definition);
		assert (!error.empty ());
	}
	return error;
}

bool Allows (TunnelAccessFilter & filter, const i2p::data::IdentHash & peer, uint64_t now)
{
	return filter.Evaluate (peer, now).allow;
}
} // namespace

int main ()
{
	const auto allowed = MakeIdentity (5, 0, 0x2a);
	const auto other = MakeIdentity (9, 9, 9);
	const uint64_t now = 1000;

	{
		const auto target = allowed.ToBase32 () + ".b32.i2p";
		std::string rule = "java-v1:deny default;3/5 file tunnel-filter.b32";
		const auto original = rule;
		assert (!FilterDefinition::ImportList (rule, target + "\ninvalid\n"));
		assert (!FilterDefinition::ImportList (rule, "# no entries\n"));
		assert (!FilterDefinition::ImportList (rule, std::string (16385, 'x')));
		assert (rule == original);
		assert (FilterDefinition::ImportList (rule, "# list\n" + target + "\n"));
		assert (rule == "java-v1:deny default;3/5 explicit " + target);
		std::string error;
		auto definition = FilterDefinition::Parse ("java-v1:deny default;3/5 explicit " + target
			+ ";allow explicit " + target, error);
		assert (definition && definition->IsJavaV1 () && error.empty ());
		TunnelAccessFilter filter (definition);
		assert (!filter.EvaluateMilliseconds (other, 1000).allow);
		assert (filter.EvaluateMilliseconds (allowed, 1000).allow);
		assert (filter.EvaluateMilliseconds (allowed, 2000).allow);
		assert (!filter.EvaluateMilliseconds (allowed, 6000).allow);
		assert (!filter.EvaluateMilliseconds (allowed, 6001).allow);
		assert (filter.EvaluateMilliseconds (allowed, 11001).allow);
		assert (filter.GetNumRecords () == 1);
		filter.ClearRecords ();
		assert (filter.GetNumRecords () == 0);
		for (auto bad : { "java-v1:", "java-v1:allow default;deny default", "java-v1:2/0 default",
			"java-v1:257/3 default", "java-v1:2/86401 default", "java-v1:2/3 record /tmp/log",
			"java-v1:deny file /tmp/list", "java-v1:allow explicit *", "java-v1:allow default extra" })
		{
			assert (!FilterDefinition::Parse (bad, error));
			assert (!error.empty () && error.find ("/tmp") == error.npos);
		}
		assert (!filter.Evaluate (other, 12000).allow);
		auto timed = FilterDefinition::Parse ("java-v1:2/3 default", error);
		assert (timed);
		TunnelAccessFilter fallback (timed);
		assert (fallback.Evaluate (allowed, 10).allow);
		assert (!fallback.Evaluate (allowed, 13).allow);
		assert (fallback.Evaluate (other, 13).allow);
		assert (fallback.Evaluate (allowed, 17).allow);
	}

	// default=allow / default=deny with no rules.
	{
		std::string error;
		auto allowAll = FilterDefinition::Parse ("default=allow", error);
		assert (allowAll && allowAll->IsDefaultAllow () && allowAll->GetNumElements () == 0);
		TunnelAccessFilter filter (allowAll);
		assert (filter.Evaluate (other, now).allow);
		assert (!filter.Evaluate (other, now).matched);

		auto denyAll = FilterDefinition::Parse ("default=deny", error);
		assert (denyAll && !denyAll->IsDefaultAllow ());
		TunnelAccessFilter denyFilter (denyAll);
		assert (!denyFilter.Evaluate (other, now).allow);
	}

	// Explicit destination entries and first-match-wins ordering.
	{
		std::string error;
		auto definition = FilterDefinition::Parse (
			"default=deny;explicit allow " + allowed.ToBase32 () + ";explicit deny " + other.ToBase32 (), error);
		assert (definition);
		TunnelAccessFilter filter (definition);
		assert (Allows (filter, allowed, now));
		assert (!Allows (filter, other, now));
		auto unknown = MakeIdentity (1, 2, 3);
		assert (!Allows (filter, unknown, now)); // the default decides
	}

	// A deny rule before an allow-all rule wins for its destination.
	{
		std::string error;
		auto definition = FilterDefinition::Parse (
			"default=allow;explicit deny " + allowed.ToBase32 () + ";explicit allow *", error);
		assert (definition && definition->GetNumElements () == 2);
		TunnelAccessFilter filter (definition);
		assert (!Allows (filter, allowed, now));
		assert (Allows (filter, other, now));
	}

	// Masked address entries use the 127.<hash byte> mapping.
	{
		std::string error;
		auto definition = FilterDefinition::Parse ("default=deny;explicit allow 127.5.0.*", error);
		assert (definition);
		TunnelAccessFilter filter (definition);
		assert (Allows (filter, allowed, now)); // 127.5.0.42
		assert (!Allows (filter, other, now)); // 127.9.9.9
	}

	// record allow N: the first N connections match, later ones fall
	// through to the default.
	{
		std::string error;
		auto definition = FilterDefinition::Parse ("default=deny;record allow 2", error);
		assert (definition);
		TunnelAccessFilter filter (definition);
		assert (Allows (filter, allowed, now)); // count 1
		assert (Allows (filter, allowed, now)); // count 2
		assert (!Allows (filter, allowed, now)); // count 3 falls through
		assert (filter.GetNumRecords () == 1);
		// An unknown peer is counted on its first evaluation and matches the
		// threshold from its own count 1.
		assert (Allows (filter, other, now));
		assert (filter.GetNumRecords () == 2);
		filter.ClearRecords ();
		assert (filter.GetNumRecords () == 0);
	}

	// record deny 1 denies the first connection only.
	{
		std::string error;
		auto definition = FilterDefinition::Parse ("default=allow;record deny 1", error);
		assert (definition);
		TunnelAccessFilter filter (definition);
		assert (!Allows (filter, allowed, now));
		assert (Allows (filter, allowed, now));
	}

	// File entries: parsed, cached and reloaded when the size/mtime
	// changes.
	{
		auto path = std::filesystem::temp_directory_path () / "openi2pd-filter-test.txt";
		{
			std::ofstream out (path, std::ofstream::binary | std::ofstream::trunc);
			out << allowed.ToBase32 () << "\n";
			out << "# comment\n";
			out << "not-a-valid-target\n";
		}
		const auto specification = std::string ("default=deny;file allow ") + path.string ();
		std::string error;
		auto definition = FilterDefinition::Parse (specification, error);
		assert (definition && definition->GetNumElements () == 1);
		TunnelAccessFilter filter (definition);
		filter.SetFileCacheSeconds (0); // stat on every evaluation
		assert (Allows (filter, allowed, now));
		assert (!Allows (filter, other, now));

		// A longer file changes the size, so the reload does not depend on
		// the filesystem timestamp resolution.
		{
			std::ofstream out (path, std::ofstream::binary | std::ofstream::trunc);
			out << other.ToBase32 () << "\n";
			out << allowed.ToBase32 () << "\n";
		}
		assert (Allows (filter, other, now));
		std::filesystem::remove (path);
		// A missing file deactivates its entries instead of matching
		// everyone.
		assert (!Allows (filter, other, now));
	}

	// A path containing NUL is refused at parse time, and a symlink,
	// non-regular file or oversized file leaves the list inactive rather
	// than following it or reading unbounded data.
	{
		std::string error;
		const std::string withNul = std::string ("default=deny;file allow /tmp/") + '\0' + "filter.txt";
		assert (!FilterDefinition::Parse (withNul, error) && !error.empty ());

		const auto root = std::filesystem::temp_directory_path () / "openi2pd-filter-hardening";
		std::error_code ignored;
		std::filesystem::remove_all (root, ignored);
		assert (std::filesystem::create_directory (root));
		const auto target = root / "entries.txt";
		{
			std::ofstream out (target, std::ofstream::binary | std::ofstream::trunc);
			out << allowed.ToBase32 () << "\n";
		}
		const auto oversized = root / "oversized.txt";
		{
			std::ofstream out (oversized, std::ofstream::binary | std::ofstream::trunc);
			std::string body = allowed.ToBase32 () + "\n";
			body.resize (FilterDefinition::MAX_FILE_BYTES + 1, ' ');
			out.write (body.data (), static_cast<std::streamsize> (body.size ()));
		}
		auto makeFilter = [&] (const std::filesystem::path & path)
		{
			auto definition = FilterDefinition::Parse (
				std::string ("default=deny;file allow ") + path.string (), error);
			assert (definition && error.empty ());
			auto result = std::make_unique<TunnelAccessFilter> (definition);
			result->SetFileCacheSeconds (0);
			return result;
		};
		auto large = makeFilter (oversized);
		assert (!Allows (*large, allowed, now));
#ifndef _WIN32
		const auto link = root / "link.txt";
		std::error_code linkError;
		std::filesystem::create_symlink (target, link, linkError);
		if (!linkError)
		{
			auto linked = makeFilter (link);
			assert (!Allows (*linked, allowed, now));
		}
		const auto directoryAsFile = root / "directory";
		assert (std::filesystem::create_directory (directoryAsFile));
		auto dir = makeFilter (directoryAsFile);
		assert (!Allows (*dir, allowed, now));
		std::filesystem::remove (link, ignored);
		std::filesystem::remove (directoryAsFile, ignored);
#endif
		std::filesystem::remove (oversized, ignored);
		std::filesystem::remove (target, ignored);
		std::filesystem::remove (root, ignored);
	}

	// A failed or missing file check is rate-limited too; the file is
	// re-observed only after the cache interval.
	{
		auto path = std::filesystem::temp_directory_path () / "openi2pd-filter-missing-rate.txt";
		std::error_code ignored;
		std::filesystem::remove (path, ignored);
		std::string error;
		auto definition = FilterDefinition::Parse (
			std::string ("default=deny;file allow ") + path.string (), error);
		assert (definition && error.empty ());
		TunnelAccessFilter filter (definition);
		assert (!Allows (filter, allowed, 1000));
		{
			std::ofstream out (path, std::ofstream::binary | std::ofstream::trunc);
			out << allowed.ToBase32 () << "\n";
		}
		assert (!Allows (filter, allowed, 1002));
		assert (Allows (filter, allowed, 1006));
		std::filesystem::remove (path, ignored);
	}

	// Legacy inline accesslist upgrade: listed destinations only.
	{
		auto definition = FilterDefinition::FromAccessList ({ allowed, other });
		assert (definition && !definition->IsDefaultAllow ());
		TunnelAccessFilter filter (definition);
		assert (Allows (filter, allowed, now));
		assert (Allows (filter, other, now));
		assert (!Allows (filter, MakeIdentity (7, 7, 7), now));

		auto empty = FilterDefinition::FromAccessList ({ });
		TunnelAccessFilter denyFilter (empty);
		assert (!Allows (denyFilter, allowed, now));
	}

	// The comma-separated configuration value keeps that contract: entries
	// that are not base32 destinations are counted, and a value whose
	// every entry is unusable still denies every peer instead of falling
	// back to an open tunnel.
	{
		size_t invalid = 0;
		auto parsed = ParseLegacyAccessList (" " + allowed.ToBase32 () + " , " + other.ToBase32 () + " ", invalid);
		assert (parsed && !parsed->IsDefaultAllow ());
		assert (invalid == 0);
		TunnelAccessFilter legacy (parsed);
		assert (Allows (legacy, allowed, now));
		assert (Allows (legacy, other, now));
		assert (!Allows (legacy, MakeIdentity (7, 7, 7), now));

		invalid = 0;
		auto allInvalid = ParseLegacyAccessList ("not-a-hash,also-not", invalid);
		assert (allInvalid && !allInvalid->IsDefaultAllow ());
		assert (invalid == 2);
		TunnelAccessFilter denyAll (allInvalid);
		assert (!Allows (denyAll, allowed, now));

		invalid = 0;
		auto blank = ParseLegacyAccessList (" , ", invalid);
		assert (blank && !blank->IsDefaultAllow ());
		assert (invalid == 0);
		TunnelAccessFilter denyBlank (blank);
		assert (!Allows (denyBlank, allowed, now));
	}

	// Invalid grammar is rejected at parse time without a definition.
	{
		MakeDefinition ("default=maybe", false);
		MakeDefinition ("boo allow 1.2.3.4", false);
		MakeDefinition ("explicit maybe 1.2.3.4", false);
		MakeDefinition ("explicit allow not-a-destination", false);
		MakeDefinition ("explicit allow", false);
		MakeDefinition ("default=allow;default=deny", false);
		MakeDefinition ("file allow relative/path.txt", false);
		MakeDefinition ("record allow abc", false);
		MakeDefinition ("record allow 4294967296", false);
		MakeDefinition ("default deny", false);
		MakeDefinition ("explicit allow 127.5.0.300", false);
		// Comments, whitespace and newline separators are accepted.
		MakeDefinition ("default=allow;\n  # comment\n explicit deny 127.5.0.* ");
	}

	// Peek never consumes a record count and never matches an unknown
	// peer.
	{
		std::string error;
		auto definition = FilterDefinition::Parse ("default=deny;record allow 1", error);
		assert (definition);
		TunnelAccessFilter filter (definition);
		assert (!filter.Peek (other, now).allow);
		assert (filter.GetNumRecords () == 0);
		assert (Allows (filter, other, now));
		assert (filter.Peek (other, now).allow);
		assert (filter.GetNumRecords () == 1);
	}

	return 0;
}
