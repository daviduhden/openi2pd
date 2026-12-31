/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: deterministic keyboard, layout and presentation regressions.
 */
#include "tui/ConsoleOptions.h"
#include "tui/Navigation.h"
#include "tui/Preferences.h"
#include "tui/Presentation.h"
#include <cassert>
#include <chrono>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
using namespace i2p::tui;
using namespace i2p::tui::ui;
using namespace std::chrono_literals;

struct MemoryTerminal
{
	struct WriteRecord { int row; Span span; };
	int cleared = 0, erased = 0, cursor = -1;
	std::vector<WriteRecord> records;

	void Clear () { ++cleared; }
	void Erase (int) { ++erased; }
	void Write (int row, const Span & span) { records.push_back ({ row, span }); }
	void Finish (int y, int) { cursor = y; }
};

void Events ()
{
	Keymap map;
	Keymap::Clock::time_point now { };
	KeyContext context;
	auto key = [&] (int code) { return map.Feed (context, code, now, 500ms); };
	assert (NormalizeKey ('\r') == NormalizeKey ('\n'));
	assert (NormalizeKey (0) == terminal::KEY_MARK);
	assert (NormalizeKey (127) == terminal::KEY_BACKSPACE);
	assert (ParseStroke ("C-i") == ParseStroke ("Tab"));
	assert (ParseStroke ("C-[") == ParseStroke ("Esc"));
	assert (key (terminal::KEY_F2).action == Action::Preferences);
	assert (key (16).action == Action::Palette);
	assert (key ('?').action == Action::Help);
	assert (key ('4').action == Action::Legacy);
	context.profile = Profile::Vi;
	assert (key ('g').action == Action::Pending);
	assert (map.Pending () && map.Display () == "g");
	assert (key ('i').action == Action::Torrents);
	assert (key ('g').action == Action::Pending);
	assert (key (27).action == Action::Cancel);
	assert (!map.Pending ());
	assert (key ('d').action == Action::Ignore && key ('d').action == Action::Ignore);
	assert (key ('x').action == Action::Invalid);
	assert (key ('\\').action == Action::Pending && key ('x').action == Action::Legacy);
	context.view = View::Torrents;
	assert (key ('l').action == Action::Activate);
	assert (key (23).action == Action::Pending && key ('l').action == Action::Next);
	context.detail = true;
	assert (key ('l').action == Action::Next);
	context.detail = false;
	assert (SelectsRow (Action::First) && SelectsRow (Action::Down));
	assert (!SelectsRow (Action::Center) && !SelectsRow (Action::PanLeft) && !SelectsRow (Action::LineEnd));
	assert (key (']').action == Action::Legacy && key ('.').action == Action::Legacy);
	assert (key ('X').action == Action::Invalid);
	context.view = View::Status;
	assert (key ('1').action == Action::Pending && key ('0').action == Action::Pending);
	auto ten = key ('j');
	assert (ten.action == Action::Down && ten.counted && ten.count == 10);
	for (int i = 0; i < 10; ++i) assert (key ('9').action == Action::Pending);
	assert (key ('G').count == Keymap::MaxCount);
	assert (key ('3').action == Action::Pending);
	assert (key (4).action == Action::HalfDown);
	assert (key ('4').action == Action::Pending && key ('x').action == Action::Invalid);
	assert (key ('z').action == Action::Pending);
	now += 501ms;
	assert (key ('b').action == Action::Invalid);
	assert (!map.Pending ());
	assert (key ('g').action == Action::Pending);
	now += 501ms;
	assert (map.Expire (now).action == Action::Ignore && !map.Pending ());
	assert (key ('x').action == Action::Invalid);
	assert (key ('j').action == Action::Down);
	assert (key ('m').action == Action::Pending && key ('a').action == Action::Bookmark);
	assert (key ('\'').action == Action::Pending && key ('a').action == Action::Recall);
	assert (key (23).action == Action::Pending && key ('w').action == Action::Focus);
	context.mode = Mode::VisualLine;
	assert (key ('o').action == Action::Exchange);
	assert (key ('y').action == Action::Copy);
	assert (key ('x').action == Action::Invalid);
	context.mode = Mode::Navigation;
	assert (key ('g').action == Action::Pending);
	context.profile = Profile::Emacs;
	assert (key ('i').action == Action::Invalid);
	assert (key (16).action == Action::Up);
	assert (key ('x').action == Action::Invalid && key ('z').action == Action::Invalid);
	assert (key (21).action == Action::Pending && key (21).action == Action::Pending);
	assert (key (14).count == 16);
	assert (key (21).action == Action::Pending && key (27).action == Action::Pending);
	const auto metaPage = key ('v');
	assert (metaPage.action == Action::PageUp && metaPage.count == 4);
	assert (key (21).action == Action::Pending && key ('3').action == Action::Pending);
	assert (key (22).count == 3);
	assert (key (21).action == Action::Pending && key ('0').action == Action::Pending);
	assert (key ('x').action == Action::Invalid);
	assert (key (24).action == Action::Pending && key (7).action == Action::Cancel);
	assert (key (24).action == Action::Pending && key (19).action == Action::Save);
	assert (key (24).action == Action::Pending && key (3).action == Action::Quit);
	assert (key (27).action == Action::Pending && key ('x').action == Action::CommandLine);
	assert (key (27).action == Action::Pending && key ('v').action == Action::PageUp);
	assert (key (8).action == Action::Pending && key ('k').action == Action::DescribeKey);
	assert (key (8).action == Action::Pending);
	assert (map.Expire (now + 499ms).action == Action::Ignore && map.Pending ());
	assert (map.Expire (now + 500ms).action == Action::Help && !map.Pending ());
	assert (key (27).action == Action::Pending && map.Expire (now + 500ms).action == Action::Cancel);
	assert (key ('\\').action == Action::Pending && key ('j').action == Action::Legacy);
	for (auto profile : { Profile::Default, Profile::Vi, Profile::Emacs })
	{
		context.profile = profile;
		std::set<std::string> seen;
		for (auto * item : map.Bindings (context))
		{
			assert (!item->sequence.empty () && Lookup (item->action));
			assert (seen.insert (SequenceName (item->sequence)).second);
			assert (ParseSequence (SequenceName (item->sequence)) == item->sequence);
		}
	}
}

void PreferencesAndCommands ()
{
	Preferences settings;
	assert (settings.profile == Profile::Default);
	assert (!settings.Load ("[tui]\nkeymap=vi\ntheme=contrast\nsequence-timeout=200\n"
		"[tui.keybindings.vi]\nj=move-up\nk=disabled\ngi=open-torrents\n"
		"[tui.keybindings.vi.peers.visual]\nj=move-down\n"
		"[tui.keybindings.emacs]\nM-f=move-first\nC-x b=open-preferences\n"));
	assert (settings.profile == Profile::Vi && settings.timeout == 200ms);
	assert (settings.Set ("relativenumber") && settings.relative);
	assert (settings.Set ("nomotion") && settings.reduceMotion);
	assert (settings.Set ("noignorecase") && !settings.ignoreCase);
	const auto original = settings.Serialize ();
	Preferences restored;
	assert (restored.Load (original) == 0 && restored.Serialize () == original);
	assert (restored.Load (settings.Serialize (true)) == 0 && restored.keymap.Custom ().size () == 4);
	Preferences welcome;
	assert (welcome.Load ("[tui]\nwelcome-seen = true\n") == 0 && welcome.welcomeSeen);
	assert (welcome.Serialize ().find ("welcome-seen = true\n") != std::string::npos);
	assert (welcome.Load ("[tui]\nwelcome-seen = maybe\n") > 0 && welcome.welcomeSeen);
	Preferences legacy;
	assert (legacy.Load ("[tui]\ntheme = dark\n") == 0 && !legacy.welcomeSeen);
	KeyContext context { Profile::Vi, View::Peers, Mode::Visual, false };
	assert (settings.keymap.Feed (context, 'j', { }, 500ms).action == Action::Down);
	context.mode = Mode::Navigation;
	assert (settings.keymap.Feed (context, 'j', { }, 500ms).action == Action::Up);
	assert (settings.keymap.Feed (context, 'k', { }, 500ms).action == Action::Ignore);
	for (auto invalid : { "[tui]\nkeymap=bad", "[tui]\nkeymap=vi\nkeymap=emacs",
		"[tui]\nsequence-timeout=5010", "[tui]\nmouse=truex", "[tui]\ntheme=!external",
		"[tui.keybindings.vi]\ng=move-up", "[tui.keybindings]\nF10=disabled", "[tui.keybindings]\nEsc=disabled",
		"[tui.keybindings]\nC-g=disabled", "[tui.keybindings.emacs]\nM-x=disabled", "[tui.keybindings.vi]\n2=copy",
		"[tui.keybindings]\nq=run", "[tui.keybindings.vi]\nj=move-up\nj=move-down",
		"[tui.keybindings.vi]\nq=move-up\nq k=move-down", "[tui.keybindings.vi.mark]\nw=move-up" })
	{
		assert (settings.Load (invalid) > 0);
		assert (settings.Serialize () == original);
	}
	for (const auto & command : Registry)
	{
		assert (Lookup (command.id) == &command);
		assert (Lookup (command.action) == &command);
		if (!command.alias.empty ()) assert (Lookup (command.alias) == &command);
	}
	for (auto action : {Action::ReloadHttpAccounts, Action::ReloadSamAccounts, Action::ReloadBlocklist,
			 Action::SybilRun, Action::SybilRunAll, Action::CancelReseed, Action::HttpAgent,
			 Action::HttpAgentMain, Action::HttpGzip, Action::HttpGzipMain, Action::ServiceCertificate})
	{
		const auto * command = Lookup (action);
		assert (command && command->shortcut != 0 && !command->description.empty ());
	}
	const auto * about = Lookup ("about");
	assert (about && about->action == Action::About && about->Available (View::Status, false, false, false));
	assert (Lookup (Action::ReloadHttpAccounts)->Available (View::Status, true, false, false));
	assert (!Lookup (Action::ReloadHttpAccounts)->Available (View::Peers, true, false, false));
	assert (Lookup (Action::SybilRun)->Available (View::NetDb, true, false, false));
	assert (Lookup (Action::HttpAgent)->Available (View::Services, true, false, false));
	assert (Lookup (Action::ServiceCertificate)->Available (View::Services, true, false, false));
	assert (!Lookup (Action::ServiceCertificate)->Available (View::Status, true, false, false));
	for (auto invalid : { "!", "!rm", "quit all", "torrent remove files", "set other", "theme x", "wq now",
		"search 'unclosed", "keymap vi\nquit", "filter a b", "search \"one\"two", "source profile" })
		assert (!ParseCommand (invalid));
	assert (ParseCommand ("search 'two words'")->argument == "two words");
	assert (ParseCommand ("torrent resume")->action == Action::Start);
	assert (ParseCommand ("torrent trackers")->action == Action::Trackers);
	assert (ParseCommand ("open-torrent-manager")->action == Action::Torrents);
	assert (ParseCommand ("q")->action == Action::Quit);
	assert (!Lookup (Action::RemoveFiles)->Available (View::Torrents, false, true, false));
	assert (!Lookup (Action::Remove)->Available (View::Status, true, true, false));
	CommandHistory history;
	history.Add (Action::Search);
	assert (history.Items ().empty ());
	history.Add (Action::Help);
	history.Add (Action::Torrents);
	history.Add (Action::Help);
	assert (history.Items ().size () == 2 && history.Items ().front ()->action == Action::Help);
	auto matches = history.Matches ("opntrntmngr", [] (auto value) { return value; });
	assert (!matches.empty () && matches.front ()->action == Action::Torrents);

	char app[] = "console", profile[] = "--keymap", vi[] = "vi", theme[] = "--theme=light";
	char mouse[] = "--no-mouse", safe[] = "--no-preferences", wrong[] = "--keymap=unknown";
	char * args[] = { app, profile, vi, theme, mouse, safe, wrong };
	bool service = false;
	auto options = ParseArguments (6, args, service);
	assert (options && options->keymap == "vi" && options->theme == "light" && options->noPreferences);
	assert (options->mouse && !*options->mouse);
	assert (!ParseArguments (7, args, service));
	char secret[] = "--invalid=never-print", operand[] = "/home/private/account", escape[] = "--a\033[2J";
	char * bad[] = { app, secret };
	auto rejected = ParseArguments (2, bad, service);
	assert (!rejected && rejected.error () == "unknown option: --invalid");
	for (auto * value : { operand, escape })
	{
		bad[1] = value;
		auto hidden = ParseArguments (2, bad, service);
		assert (!hidden && hidden.error () == "unknown option: ?");
	}
}

void RegisteredOperations ()
{
	const std::pair<Action, int> shortcuts[] = {
		{ Action::Refresh, 'r' },
		{ Action::TorrentSort, 's' },
		{ Action::TorrentSortReverse, 'S' },
		{ Action::ClearTransfers, 'c' },
		{ Action::PreviousTransferService, '[' },
		{ Action::NextTransferService, ']' },
		{ Action::PreviousTransferPage, ',' },
		{ Action::NextTransferPage, '.' },
		{ Action::MarkTransfer, 'm' },
		{ Action::ToggleTransfer, 'p' },
		{ Action::StartAllTransfers, 'x' },
		{ Action::StopAllTransfers, 'z' },
		{ Action::ReannounceAllTransfers, 18 },
		{ Action::FetchCancel, 'W' },
		{ Action::CreateCancel, 'K' },
		{ Action::CloseTransferDetails, 'q' },
		{ Action::EditTracker, 't' },
		{ Action::WebSeeds, 'g' },
		{ Action::CommentsToggle, 'c' },
		{ Action::CommentText, 'o' },
		{ Action::CommentRatings, 'O' },
		{ Action::HistoryToggle, 'J' },
		{ Action::HistoryClear, 'Y' },
		{ Action::MetainfoComment, 'e' },
		{ Action::MetainfoCreatedBy, 'E' },
		{ Action::AddMagnet, 'a' },
		{ Action::AddFile, 'A' },
		{ Action::Create, 'n' },
		{ Action::Priority, 'f' },
		{ Action::Rate, 'j' },
		{ Action::ShowServiceIdentity, 'p' },
		{ Action::CheckServiceOffline, 'o' },
		{ Action::MarkService, 'b' },
		{ Action::ClearServiceGroup, 'B' },
		{ Action::PreviousServicePage, '[' },
		{ Action::NextServicePage, ']' },
		{ Action::CycleDirectoryFilter, 'f' },
		{ Action::CycleSignatureFilter, ',' },
		{ Action::CycleEncryptionFilter, '.' },
		{ Action::PreviousDirectoryPage, '[' },
		{ Action::NextDirectoryPage, ']' },
		{ Action::ToggleAccessList, 'K' },
		{ Action::ImportAccess, 'I' },
		{ Action::RevokeAccess, 'X' },
		{ Action::SetFamily, 'J' },
		{ Action::SaveFamily, 'Y' },
		{ Action::ReviewAddresses, 'p' },
		{ Action::AddressAlternatives, 'j' },
		{ Action::ClearLogFilter, 'c' },
		{ Action::ClearEvents, 'x' }
	};
	for (const auto & [action, key] : shortcuts)
	{
		const auto * command = Lookup (action);
		assert (command && command->shortcut == key && !command->description.empty ());
	}
	for (const auto & command : Registry)
	{
		if (command.argument == Argument::Letter || command.argument == Argument::Option) continue;
		const auto parsed = ParseCommand (command.id);
		assert (parsed && parsed->action == command.action);
	}
	assert (ParseCommand ("set-option number")->action == Action::Set);
	assert (ParseCommand ("set-bookmark a")->action == Action::Bookmark);

	const std::pair<std::string_view, Action> aliases[] = {
		{ "torrent sort", Action::TorrentSort },
		{ "torrent reverse-sort", Action::TorrentSortReverse },
		{ "torrent clear", Action::ClearTransfers },
		{ "torrent previous-service", Action::PreviousTransferService },
		{ "torrent next-service", Action::NextTransferService },
		{ "torrent previous-page", Action::PreviousTransferPage },
		{ "torrent next-page", Action::NextTransferPage },
		{ "torrent mark", Action::MarkTransfer },
		{ "torrent toggle", Action::ToggleTransfer },
		{ "torrent start-all", Action::StartAllTransfers },
		{ "torrent stop-all", Action::StopAllTransfers },
		{ "torrent reannounce-all", Action::ReannounceAllTransfers },
		{ "torrent fetch-cancel", Action::FetchCancel },
		{ "torrent create-cancel", Action::CreateCancel },
		{ "torrent close", Action::CloseTransferDetails },
		{ "torrent edit-tracker", Action::EditTracker },
		{ "torrent web-seeds", Action::WebSeeds },
		{ "torrent comments-toggle", Action::CommentsToggle },
		{ "torrent comment-text", Action::CommentText },
		{ "torrent comment-ratings", Action::CommentRatings },
		{ "torrent history", Action::HistoryToggle },
		{ "torrent clear-history", Action::HistoryClear },
		{ "torrent meta-comment", Action::MetainfoComment },
		{ "torrent created-by", Action::MetainfoCreatedBy },
		{ "service-identity", Action::ShowServiceIdentity },
		{ "service-offline", Action::CheckServiceOffline },
		{ "service-mark", Action::MarkService },
		{ "service-unmark", Action::ClearServiceGroup },
		{ "service-previous-page", Action::PreviousServicePage },
		{ "service-next-page", Action::NextServicePage },
		{ "netdb-filter", Action::CycleDirectoryFilter },
		{ "netdb-signature", Action::CycleSignatureFilter },
		{ "netdb-encryption", Action::CycleEncryptionFilter },
		{ "netdb-previous-page", Action::PreviousDirectoryPage },
		{ "netdb-next-page", Action::NextDirectoryPage },
		{ "access-list", Action::ToggleAccessList },
		{ "access-import", Action::ImportAccess },
		{ "access-revoke", Action::RevokeAccess },
		{ "family", Action::SetFamily },
		{ "family-save", Action::SaveFamily },
		{ "address-review", Action::ReviewAddresses },
		{ "address-alternatives", Action::AddressAlternatives },
		{ "log-clear", Action::ClearLogFilter },
		{ "events-clear", Action::ClearEvents }
	};
	for (const auto & [name, action] : aliases)
	{
		const auto parsed = ParseCommand (name);
		assert (parsed && parsed->action == action);
	}
	for (const auto * invalid : { "!sh", "sh -c id", "system ls", "| cat", "`id`", "$HOME", "/bin/sh",
			 "open-help;quit", "eval quit" })
		assert (!ParseCommand (invalid));

	const auto * reseed = Lookup (Action::Reseed);
	assert (reseed->Available (View::Status, true, false, false));
	assert (reseed->Available (View::NetDb, true, false, false));
	assert (!reseed->Available (View::Peers, true, false, false));
	assert (AllowedInNetDbPanel (Action::Reseed, false));
	assert (!AllowedInNetDbPanel (Action::Reseed, true));
	assert (AllowedInNetDbPanel (Action::InspectTrust, true));
	assert (!AllowedInNetDbPanel (Action::Ban, true));
	assert (!AllowedInNetDbPanel (Action::ToggleAccessList, false));
	assert (AllowedInNetDbPanel (Action::SetFamily, true));
	assert (AllowedInNetDbPanel (Action::SybilRun, false));
	const auto * transit = Lookup (Action::Transit);
	assert (transit->Available (View::Status, true, false, false));
	assert (transit->Available (View::Connections, true, false, false));
	assert (!transit->Available (View::Peers, true, false, false));
	const auto * reload = Lookup (Action::ReloadTunnels);
	assert (reload->Available (View::Status, true, false, false));
	assert (reload->Available (View::Services, true, false, false));
	assert (!reload->Available (View::Peers, true, false, false));
	assert (Lookup (Action::TorrentSort)->Available (View::Torrents, true, true, false));
	assert (!Lookup (Action::TorrentSort)->Available (View::Torrents, true, true, true));
	assert (Lookup (Action::CloseTransferDetails)->Available (View::Torrents, true, true, true));
	assert (!Lookup (Action::CloseTransferDetails)->Available (View::Torrents, true, true, false));
	assert (Lookup (Action::ShowServiceIdentity)->Available (View::Services, true, false, false));
	assert (!Lookup (Action::ShowServiceIdentity)->Available (View::Status, true, false, false));
	assert (Lookup (Action::SaveFamily)->Available (View::NetDb, true, false, false));
	assert (Lookup (Action::ClearLogFilter)->Available (View::Logs, false, false, false));
	assert (!Lookup (Action::ClearLogFilter)->Available (View::Status, true, false, false));
	assert (KeyName (Lookup (Action::ReannounceAllTransfers)->shortcut) == "C-r");

	Keymap map;
	KeyContext context;
	Keymap::Clock::time_point now { };
	constexpr auto timeout = std::chrono::milliseconds (500);
	assert (map.Bind ({ { Profile::Default, { }, { }, { } }, ParseSequence ("F7"), Action::TorrentSort }));
	assert (map.Hint (context, Action::TorrentSort) == "F7");
	assert (map.Feed (context, terminal::KEY_F7, now, timeout).action == Action::TorrentSort);
	assert (map.Feed (context, '\\', now, timeout).action == Action::Pending);
	const auto legacy = map.Feed (context, 's', now, timeout);
	assert (legacy.action == Action::Legacy && legacy.key == 's');
	assert (Lookup (Action::TorrentSort)->shortcut == legacy.key);
	assert (!map.Bind ({ { Profile::Default, { }, { }, { } }, ParseSequence ("F7"), Action::Refresh }));
	assert (!map.Bind ({ { Profile::Default, { }, { }, { } }, ParseSequence ("F7 F8"), Action::Refresh }));
	assert (!map.Bind ({ { Profile::Default, { }, { }, { } }, ParseSequence ("C-g"), Action::TorrentSort }));
	assert (!map.Bind ({ { Profile::Default, { }, { }, { } }, ParseSequence ("M-x"), Action::TorrentSort }));
	assert (map.Bind ({ { Profile::Vi, View::Logs, { }, { } }, ParseSequence ("F8"), Action::ClearLogFilter }));
	KeyContext logs { Profile::Vi, View::Logs };
	assert (map.Hint (logs, Action::ClearLogFilter) == "F8");
	Keymap emacsMap;
	KeyContext emacs { Profile::Emacs };
	assert (emacsMap.Bind ({ { Profile::Emacs, { }, { }, { } }, ParseSequence ("C-x p"), Action::ShowServiceIdentity }));
	assert (emacsMap.Hint (emacs, Action::ShowServiceIdentity) == "C-x p");
	assert (emacsMap.Feed (emacs, 24, now, timeout).action == Action::Pending);
	assert (emacsMap.Feed (emacs, 'p', now, timeout).action == Action::ShowServiceIdentity);
}

void Lists ()
{
	Table table;
	std::vector<Row> rows { { "a", "Café", "Café", 0 }, { "b", "РУТЕР", "РУТЕР", 1 },
		{ "c", "节点", "节点", 2 }, { "d", "café", "café", 3 } };
	table.Update (rows, 2, true);
	assert (table.Find ("CAFÉ", false) && table.MatchCount () == 2);
	assert (table.RepeatSearch (false, 1) && table.Id () == "d");
	assert (table.RepeatSearch (true, 1) && table.Id () == "a");
	assert (table.Find ("рутер", true) && table.Id () == "b");
	auto saved = table.Save (View::Peers);
	assert (table.Find ("节点", false));
	table.BeginRegion (Mode::VisualLine);
	assert (table.Move ({ Action::Down }));
	assert (table.MarkedCount () == 2);
	table.Exchange ();
	assert (table.Id () == "c" && table.Copy () == "节点 café");
	table.Toggle ();
	std::swap (rows.front (), rows[2]);
	table.Update (rows, 1, true);
	assert (table.Top () == 0 && table.Id () == "c" && table.MarkedCount () == 2);
	table.BeginRegion (Mode::Mark);
	table.Move ({ Action::Down });
	rows.erase (rows.begin ());
	table.Update (rows, 3, true);
	assert (table.SelectionMode () == Mode::Navigation && table.MarkedCount () == 1);
	assert (table.SetFilter ("café") && table.Count () == 2);
	assert (table.Restore (saved) && table.Id () == "b");
	assert (!table.SetFilter (std::string (161, 'x')));
	table.Move ({ Action::Last, 2, 0, { }, true });
	assert (table.Index () == 1);
	table.Move ({ Action::PageDown, 9999 });
	assert (table.Index () == 2);
	Navigation navigation;
	navigation.Visit (saved);
	assert (navigation.Mark ('a', saved));
	assert (navigation.Recall ('a')->id == "b");
	assert (navigation.Jump (true, table.Save (View::Logs))->view == View::Peers);
	assert (navigation.Jump (false, saved)->view == View::Logs);
}

void ReloadReports ()
{
	const std::string header = "ticket=37\npreview=1\noffset=0\ntotal=1\n";
	const std::string row = "item=replace|proxy=west\\\\east\n";
	TunnelReport one (37, true);
	assert (one.Loading () && !one.Complete ());
	assert (one.Append (header + row));
	assert (one.Complete () && one.Preview () && !one.Loading ());
	assert (one.Entries ().front ().change == "replace" && one.Entries ().front ().name == "proxy=west\\east");
	assert (!one.Append (header + row) && !one.Ticket ());

	auto rejected = [] (const std::string & frame)
	{
		TunnelReport report (37, true);
		assert (!report.Append (frame));
		assert (!report.Ticket () && !report.Complete () && !report.Loading () && report.Entries ().empty ());
	};
	for (const auto * tail : { "ticket=37\n", "preview=1\n", "total=1\n", "offset=0\n", "\n", "malformed\n",
			 "message=more\n", "item=add|extra\n", "item=unknown\n", "item=remove|", "item=\n" })
		rejected (header + row + tail);
	for (const auto * item : { "", "item=keep|incomplete", "item=unknown|entry\n", "item=applied|entry\n",
			 "item=keep|a|b\n", "item=keep|\n", "item=keep|  \n", "item=add|bad\\q\n", "item=remove|a\\nb\n",
			 "item=replace|\x1b[2J\n", "item=add|\xc0\x80\n", "item=add|hidden\u202e\n", "item=keep|a\r\n" })
		rejected (header + item);
	rejected (header + "item=add|" + std::string (MAX_TUNNEL_SERVICE_NAME_LENGTH + 1, 'a') + "\n");
	rejected (header + "item=keep|a" + std::string (1, '\0') + "b\n");
	for (const auto * metadata : { "ticket=38\npreview=1\noffset=0\ntotal=1\n",
			 "ticket=037\npreview=1\noffset=0\ntotal=1\n", "ticket=37\npreview=0\noffset=0\ntotal=1\n",
			 "ticket=37\npreview=1\noffset=1\ntotal=1\n", "ticket=37\npreview=1\noffset=0\ntotal=0\n",
			 "ticket=37\npreview=1\noffset=0\ntotal=01\n", "ticket=37\npreview=1\noffset=0\ntotal=2\n",
			 "ticket=37\npreview=1\noffset=0\n", "ticket=37\npreview=1\ntotal=1\n",
			 "ticket=37\noffset=0\ntotal=1\n", "preview=1\noffset=0\ntotal=1\n" })
		rejected (metadata + row);
	TunnelReport empty (37, true);
	assert (empty.Append ("ticket=37\npreview=1\noffset=0\ntotal=0\n"));
	assert (empty.Complete () && empty.Entries ().empty ());
	TunnelReport results (37, false);
	assert (results.Append ("ticket=37\npreview=0\noffset=0\ntotal=6\nitem=keep|one\nitem=applied|two\n"
		"item=failed|three\nitem=restored|four\nitem=recovery-failed|five\nitem=skipped|six\n"));
	assert (results.Complete () && !results.Preview ());
	TunnelReport wrongPhase (37, false);
	assert (!wrongPhase.Append ("ticket=37\npreview=0\noffset=0\ntotal=1\nitem=remove|one\n"));

	std::string rows;
	for (int i = 0; i < 16; ++i) rows += "item=add|service" + std::to_string (i) + "\n";
	const std::string first = "ticket=37\npreview=1\noffset=0\ntotal=17\n" + rows;
	rejected (first + "item=add|surplus\n");
	rejected (first + "item=invalid\n");
	rejected ("ticket=37\npreview=1\noffset=0\ntotal=2049\n" + rows);
	TunnelReport pages (37, true);
	assert (pages.Append (first) && pages.Loading () && !pages.Complete ());
	assert (pages.Append ("ticket=37\npreview=1\noffset=16\ntotal=17\nitem=remove|节点\n"));
	assert (pages.Complete () && pages.Entries ().size () == 17 && pages.Entries ().back ().name == "节点");
	for (const auto * next : { "ticket=37\npreview=1\noffset=16\ntotal=17\nitem=remove|service0\n",
			 "ticket=37\npreview=1\noffset=16\ntotal=16\n", "ticket=37\npreview=1\noffset=17\ntotal=17\n",
			 "ticket=38\npreview=1\noffset=16\ntotal=17\nitem=remove|other\n",
			 "ticket=37\npreview=0\noffset=16\ntotal=17\nitem=keep|other\n" })
	{
		TunnelReport partial (37, true);
		assert (partial.Append (first));
		assert (!partial.Append (next) && !partial.Ticket () && partial.Entries ().empty ());
	}
}

void Confirmations ()
{
	static_assert (DiscardedEdit ('y') && DiscardedEdit (0xD0) && DiscardedEdit (terminal::KEY_PASTE));
	static_assert (DiscardedEdit (terminal::KEY_DC) && DiscardedEdit (terminal::KEY_PASTE_REJECTED));
	static_assert (!DiscardedEdit (terminal::KEY_ENTER) && !DiscardedEdit (terminal::KEY_NPAGE));
	TransferMarks selected;
	const std::string firstHash (40, 'a'), secondHash (40, 'b');
	assert (MarkTransfer (selected, 17, "second", secondHash));
	assert (MarkTransfer (selected, 1, "first", firstHash));
	assert (MarkedIds (selected) == (std::set<int> { 1, 17 }));
	assert (!MarkTransfer (selected, 1, "first", secondHash));
	assert (!MarkTransfer (selected, 17, "renamed", secondHash));
	assert (selected.at (17).Matches ("second", secondHash));
	assert (selected.at (1).Matches ("first", firstHash));
	assert (!MarkTransfer (selected, 2, "short", "abc"));
	for (int i = 2; i < 16; ++i) assert (MarkTransfer (selected, i, "other", firstHash));
	assert (MarkTransfer (selected, 1, "first", firstHash));
	assert (!MarkTransfer (selected, 16, "other", firstHash) && selected.size () == 16);
	selected.erase (1);
	assert (MarkTransfer (selected, 16, "other", firstHash));
	assert (!MarkedIds (selected).contains (1));

	assert (ServiceReply ("batch=asf\n", "batch") == "asf");
	assert (ServiceReply ("agent.result=accepted\n", "agent.result") == "accepted");
	assert (ServiceReply ("gzip.result=ok\n", "agent.result").empty ());
	const std::string tls (96, 'a');
	assert (ServiceReply ("listener.result=" + tls + "\n", "listener.result") == tls);
	assert (ServiceReply ("listener.result=" + tls + "b\n", "listener.result").empty ());
	for (const auto reply : { "batch=", "batch=\n", "batch=a", "batch=a\n\n", "batch=a\r\n",
			 "batch=accepted\nbatch=asf\n", "unrelated=x\nbatch=asf\n", "batch=asf\nx=1\n" })
		assert (ServiceReply (reply, "batch").empty ());
	assert (ServiceReply (std::string ("batch=a\0s\n", 10), "batch").empty ());

	ReviewPages pages;
	assert (!pages.CanSubmit (40, 6));
	pages.Layout (40, 6, 9, 4);
	assert (pages.Count () == 3 && !pages.Last ());
	pages.Turn (true);
	assert (pages.Page () == 0);
	pages.Present ();
	pages.Turn (true);
	pages.Turn (true);
	assert (pages.Page () == 1 && pages.Offset () == 4 && !pages.CanSubmit (40, 6));
	pages.Layout (40, 6, 9, 4);
	pages.Present ();
	pages.Turn (true);
	assert (pages.Last () && !pages.CanSubmit (40, 6));
	pages.Layout (40, 6, 9, 4);
	pages.Present ();
	assert (pages.CanSubmit (40, 6) && !pages.CanSubmit (40, 7) && !pages.CanSubmit (41, 6));
	pages.Layout (40, 7, 9, 5);
	pages.Present ();
	assert (pages.Page () == 0 && !pages.CanSubmit (40, 7));
	pages.Turn (true);
	pages.Layout (40, 7, 9, 5);
	pages.Present ();
	pages.Turn (false);
	assert (pages.Page () == 0 && !pages.CanSubmit (40, 7));
	for (int lines : { 0, ReviewPages::MaxLines + 1 })
	{
		pages.Layout (40, 7, lines, 5);
		pages.Present ();
		assert (pages.Count () == 0 && !pages.CanSubmit (40, 7));
	}
	pages.Layout (40, 7, 2, 2);
	pages.Present ();
	assert (pages.CanSubmit (40, 7));
	pages.Layout (terminal::MaxColumns + 1, 7, 2, 2);
	pages.Present ();
	assert (!pages.Count ());
	pages.Layout (40, terminal::MaxRows + 1, 2, 2);
	pages.Present ();
	assert (!pages.Count ());
	pages.Reset ();
	assert (!pages.CanSubmit (40, 7));
}

void Presentation ()
{
	for (auto width : { 20, 40, 80, 100, 120, 160, 200 })
		for (auto height : { 4, 6, 24, 30, 40, 50, 60 })
		{
			const auto layout = Layout::Measure (height, width, false, false, Split::Right, false, true);
			assert (layout.body.x >= 0 && layout.body.x + layout.body.width <= width);
			assert (layout.detail.y + layout.detail.height <= height);
			assert (layout.detail.x + layout.detail.width <= width);
			if (width >= 40 && height >= 6) assert (layout.body.height >= 2 && layout.body.width >= 40);
			else assert (!layout.body.height);
			const auto modal = Layout::Measure (height, width, true, false, Split::Below, false, true);
			assert (!modal.rail.width && !modal.detail.width);
		}
	MemoryTerminal output;
	Frame frame;
	auto draw = [&] (std::string_view text)
	{
		frame.Begin ({ 0, 0, 24, 80 }, false);
		frame.Write (2, 0, 2, "界!", 0);
		frame.Write (3, 0, 8, text, 0);
		frame.Write (-1, 0, 1, "X", 0);
		frame.Write (3, 80, 1, "X", 0);
		frame.Cursor (3, 1);
		frame.Commit (output);
	};
	draw ("a\033\tb");
	assert (output.records.size () == 2 && output.cleared == 1 && output.cursor == 3);
	assert (output.records[0].span.text == "界" && output.records[1].span.text == "a??b");
	draw ("a\033\tb");
	assert (output.records.size () == 2 && !output.erased);
	draw ("next");
	assert (output.records.size () == 3 && output.erased == 1);
	frame.Begin ({ 0, 0, 6, 40 }, true);
	frame.Write (1, 0, 4, "界", 0);
	frame.Commit (output);
	assert (output.records.back ().span.text == "??" && output.cleared == 2 && output.cursor < 0);
}
}

int main ()
{
	Events ();
	PreferencesAndCommands ();
	RegisteredOperations ();
	Lists ();
	ReloadReports ();
	Confirmations ();
	Presentation ();
	return 0;
}
