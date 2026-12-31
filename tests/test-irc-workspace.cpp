/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional desktop IRC input and account ownership.
 */

#include "irc/Runtime.h"

#include <cassert>
#include <chrono>
#include <initializer_list>
#include <thread>

namespace
{
using namespace openi2pd::irc;
using namespace std::chrono_literals;

std::optional<Preferences> ParseArgs (std::initializer_list<std::string_view> args)
{
	return Preferences::Parse ({ args.begin (), args.size () });
}

#ifdef _WIN32
constexpr auto LocalSocketPath = "C:\\tmp\\local";
constexpr auto ProfilePath = "C:\\unused";
#else
constexpr auto LocalSocketPath = "/tmp/local";
constexpr auto ProfilePath = "/unused";
#endif

void TestAccounts ()
{
	assert (!ParseArgs ({ }));
	assert (!ParseArgs ({ "--network", "one", "chat.example", "6668", "6667", "Guest" }));
	assert (!ParseArgs ({ "--network", "one", "chat.i2p", "6668", "-1", "Guest" }));
	assert (!ParseArgs ({ "--network", "one", "chat.i2p", "65536", "0", "Guest" }));
	assert (!ParseArgs ({ "--network", "one", "chat.i2p", "6668", "0", "Guest", "--join", "#r", "--join", "#R" }));
	assert (!ParseArgs ({ "--network", "one", "chat.i2p", "6668", "0", "Guest", "--password", "unused" }));
	assert (!ParseArgs ({ "--network", "one", "chat.i2p", "6668", "0", "Guest", "--socket", LocalSocketPath,
		"--trust-external-tunnel" }));
	assert (!ParseArgs ({ "--network", "one", "chat.i2p", "6668", "0", "Guest",
		"--network", "ONE", "other.i2p", "6669", "1", "Guest" }));
	assert (!ParseArgs ({ "--network", "one", "chat.i2p", "6668", "0", "Guest",
		"--network", "other", "other.i2p", "6668", "1", "Guest" }));
	assert (!ParseArgs ({ "--network", "one", "chat.i2p", "6668", "0", "Guest", "--create-identity", "one" }));
	assert (!ParseArgs ({ "--network", "one", "chat.i2p", "6668", "0", "Guest", "--otr-profile", ProfilePath,
		"--create-identity", "one", "--connect" }));
	const auto create = ParseArgs ({ "--network", "one", "chat.i2p", "6668", "0", "Guest", "--otr-profile",
		ProfilePath, "--create-identity", "one" });
	assert (create && create->create == "one" && !create->accounts.at (0).connect);
	const auto alt = ParseArgs ({ "--network", "one", "chat.i2p", "6668", "0", "Guest",
		"--alt-nick", "Guest_" });
	assert (alt && alt->accounts.at (0).config.altNick == "Guest_");
	assert (!ParseArgs ({ "--network", "one", "chat.i2p", "6668", "0", "Guest",
		"--alt-nick", "Guest" }));
#ifdef _WIN32
	constexpr auto NestedProfilePath = "C:\\unused\\nested";
#else
	constexpr auto NestedProfilePath = "/unused/nested";
#endif
	assert (!ParseArgs ({ "--network", "one", "chat.i2p", "6668", "0", "Guest",
		"--otr-profile", ProfilePath, "--network", "two", "other.i2p", "6669", "0", "Guest",
		"--otr-profile", NestedProfilePath }));
}

void TestReview ()
{
	Selection selection;
	assert (RequiredReview (selection, "/OTR PoLiCy plain") == Review::Policy);
	assert (RequiredReview (selection, "/otr policy unknown") == Review::Invalid);
	assert (RequiredReview (selection, "/otr trust AABB") == Review::Invalid);
	selection.target = "Peer";
	selection.fingerprint = "AABB CCDD";
	assert (RequiredReview (selection, "/otr start") == Review::None);
	assert (RequiredReview (selection, "/otr refresh pEeR") == Review::None);
	assert (RequiredReview (selection, "/otr stop Other") == Review::Invalid);
	assert (RequiredReview (selection, "/otr untrust") == Review::Untrust);
	assert (RequiredReview (selection, "/otr untrust Other") == Review::Invalid);
	assert (RequiredReview (selection, "/otr verify AABB CCDD") == Review::Verify);
	assert (RequiredReview (selection, "/otr trust AABB CCDE") == Review::Invalid);
	assert (RequiredReview (selection, "/otr verify Other AABB CCDD") == Review::Invalid);
	assert (RequiredReview (selection, "/otr smp shared secret") == Review::Smp);
	assert (RequiredReview (selection, "/otr smp  ") == Review::Smp);
	assert (RequiredReview (selection, "/otr smp " + std::string (Session::MaxSmpSecret, 'a')) == Review::Smp);
	assert (RequiredReview (selection, "/otr smp  " + std::string (Session::MaxSmpSecret, 'a')) == Review::Invalid);
	assert (RequiredReview (selection, "/otr smp") == Review::Invalid);
	assert (RequiredReview (selection, "/otr smp " + std::string (Session::MaxSmpSecret + 1, 'a')) == Review::Invalid);
	assert (RequiredReview (selection, "/otr smp-abort") == Review::None);
	assert (RequiredReview (selection, "/otr smp-abort Other") == Review::Invalid);
	selection.target = "#room";
	assert (RequiredReview (selection, "/otr start Peer") == Review::Invalid);
	assert (RequiredReview (selection, "/otr refresh") == Review::Invalid);
	assert (RequiredReview (selection, "/otr trust AABB CCDD") == Review::Invalid);
	assert (RequiredReview (selection, "/otr smp shared secret") == Review::Invalid);
	assert (RequiredReview (selection, "/otr smp-abort") == Review::Invalid);
	const std::vector<Member> members { { "ABC", "@" }, { "Def", "+" }, { "Dee", "" } };
	assert (Completion ("/quer", CaseMap::Ascii, members, { }) == "/query ");
	assert (Completion ("hi ab", CaseMap::Ascii, members, { }) == "hi ABC ");
	assert (!Completion ("De", CaseMap::Ascii, members, { }));
	assert (!Completion ("/who", CaseMap::Ascii, members, { }));
	assert (Completion ("/switch #t", CaseMap::Ascii, members, { "#test" }) == "/switch #test ");
	assert (!Completion ("/otR verify AB", CaseMap::Ascii, members, { }));
	assert (!Completion ("/otr smp shared", CaseMap::Ascii, members, { }));
	for (const auto line : { " /msg AB", "/msg NickServ AB", "/join #room AB", "/mode +k AB", "/pass AB" })
	{
		assert (RequiredReview (selection, line) == Review::Invalid);
		assert (!Completion (line, CaseMap::Ascii, members, { }));
	}
}

void TestReopenedQuery ()
{
	Session session ({ "chat.i2p", 6668, "Guest", { }, false, Privacy::RequireOtr, { } });
	assert (session.Command ("/connect"));
	session.Opened (Session::Clock::now ());
	while (!session.Pending ().empty ()) session.Consume (session.Pending ().size ());
	assert (session.Feed (":srv 001 Guest :Welcome\r\n", Session::Clock::now ()));
	assert (session.Command ("/query Peer"));
	const auto first = Selection::Capture (0, session);
	assert (session.Feed (":Other QUIT :bye\r\n", Session::Clock::now ()));
	assert (first == Selection::Capture (0, session));
	assert (session.Feed (":Peer QUIT :bye\r\n", Session::Clock::now ()));
	assert (session.Command ("/query Peer"));
	const auto next = Selection::Capture (0, session);
	assert (first.epoch == next.epoch && first.target == next.target && first != next);
}

/// Operate entirely offline. No profile, DNS, daemon, socket or I2P
/// session is opened. A stale input selection must be consumed once
/// with a changed result, even if the second nickname is identical.
void TestOwnership ()
{
	auto prefs = ParseArgs ({ "--keymap", "vi", "--network", "a", "chat.i2p", "6668", "0", "Guest",
		"--join", "#test", "--network", "b", "other.i2p", "6669", "6667", "Guest" });
	assert (prefs && prefs->accounts.size () == 2 && prefs->profile == Editor::Profile::Vi);
	Runtime runtime (*prefs, { });
	auto collect = [&] (std::uint64_t completed)
	{
		const auto deadline = Session::Clock::now () + 5s;
		for (;;)
		{
			auto view = runtime.Snapshot ();
			if (view && view->completed == completed) return view;
			assert (!runtime.Failed () && Session::Clock::now () < deadline);
			std::this_thread::sleep_for (1ms);
		}
	};
	const auto first = collect (0);
	assert (first->selection.policy == Privacy::RequireOtr && first->selection.phase == Phase::Offline);
	assert (!runtime.Submit (first->selection, "/otr policy plain", Review::None));
	assert (!runtime.Submit (first->selection, "a\r\n/connect", Review::None));
	assert (!runtime.Switch (2) && runtime.Switch (1));
	const auto second = collect (1);
	assert (second->selection.network == 1 && second->selection != first->selection);
	assert (runtime.Submit (first->selection, "/otr policy plain", Review::Policy));
	const auto stale = collect (2);
	assert (stale->result == View::Result::Changed && stale->selection.policy == Privacy::RequireOtr);
	assert (runtime.Submit (second->selection, "/otr policy plain", Review::Policy));
	const auto switched = collect (3);
	assert (switched->result == View::Result::Accepted && switched->selection.policy == Privacy::AllowPlain);
	assert (runtime.Switch (0));
	assert (collect (4)->selection == first->selection);
}
}

int main ()
{
	TestAccounts ();
	TestReview ();
	TestReopenedQuery ();
	TestOwnership ();
}
