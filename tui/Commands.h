/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: shared console commands. Command names are stable ASCII.
 * Labels are lookup keys in the built-in catalogs. No interpreter, path,
 * daemon verb or arbitrary argument can be obtained from a key binding.
 */
#ifndef OPENI2PD_TUI_COMMANDS_H
#define OPENI2PD_TUI_COMMANDS_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace i2p::tui::ui
{
using namespace std::string_view_literals;

enum class Profile { Default, Vi, Emacs };
enum class Mode { Navigation, Visual, VisualLine, Mark };
enum class View { Status, Peers, Tunnels, Torrents, NetDb, Logs, Services, Help, Destinations, Config, Connections };
inline constexpr std::array ViewIds { "dashboard"sv, "peers"sv, "tunnels"sv, "torrents"sv, "netdb"sv, "logs"sv,
	"services"sv, "help"sv, "addressbook"sv, "settings"sv, "connections"sv };
inline constexpr std::array ProfileIds { "default"sv, "vi"sv, "emacs"sv };
inline constexpr std::array Themes { "auto"sv, "dark"sv, "light"sv, "contrast"sv, "mono"sv, "terminal"sv, "compact"sv };
inline constexpr std::array Languages { "en"sv, "es"sv, "ru"sv, "zh-Hans"sv };

inline std::optional<Profile> ParseProfile (std::string_view id)
{
	for (size_t i = 0; i < ProfileIds.size (); ++i)
		if (ProfileIds[i] == id) return static_cast<Profile> (i);
	return std::nullopt;
}

enum class Action
{
	Ignore, Legacy, Pending, Invalid, Cancel, Quit, Refresh, Help, Palette, CommandLine, Preferences,
	Up, Down, First, Last, Top, Middle, Bottom, PageUp, PageDown, HalfUp, HalfDown, PanLeft, PanRight,
	LineStart, LineEnd, Center, AlignTop, AlignBottom, Next, Previous, Activate, Edit, Back, Forward,
	Visual, Lines, Mark, Exchange, Toggle, Copy, Search, Reverse, FindNext, FindPrevious, FindCurrent, Filter, Clear, Sort,
	Focus, ClosePanel, Maximize, SplitRight, SplitBelow, Bookmark, Recall, Bindings, DescribeKey, DescribeCommand,
	Dashboard, Peers, Tunnels, Torrents, NetDb, RouterInfo, Logs, Services, Destinations, Config, Connections,
	Save, SaveQuit, Reload, Export, Restore, SwitchProfile, Theme, Mouse, Numbers, Set, Language, Privacy, Messages,
	About,
	AddMagnet, AddFile, Create, Start, Pause, Verify, Reannounce, Files, TorrentPeers, Trackers, Comments,
	Properties, Limits, Catalog, Priority, Rate, Remove, RemoveFiles, CreateTunnel, EditNetwork, LogPause, Wizard,
	EditDashboard, EditRates, EditShare, TestV4, TestV6, Reseed, Online, Transit, ReloadTunnels, Restart, Drain,
	Stop, StopNow, ShowArt, ShowQueues, ShowHistory, SuggestRates, CancelShutdown,
	Pools, SetRuntimeService, RetireService, EnableService, DisableService, StartGroup, StopGroup, RestartGroup,
	AddAddress, RemoveAddress, FindAddress, AddressConflicts, ImportHosts, ExportHosts, Subscribe, Unsubscribe,
	BlockAddress, UnblockAddress, InspectTrust, SwitchDirectory, ImportReseed, ExportReseed, Ban, Unban,
	Events, LogFilter, LogLevel, Diagnostics, Reopen, ServerFilter, CreateAdvanced, AddTracker, DropTracker,
	Fetch, Inbox, Idle, StartMarked, StopMarked, ClearMarked, Comment, Moderate, RestoreComment, Ordered, ExportMagnet,
	ReloadHttpAccounts, ReloadSamAccounts, ReloadBlocklist, SybilRun, SybilRunAll, CancelReseed,
	HttpAgent, HttpAgentMain, HttpGzip, HttpGzipMain, ServiceCertificate,
	TorrentSort, TorrentSortReverse, ClearTransfers, PreviousTransferService, NextTransferService,
	PreviousTransferPage, NextTransferPage, MarkTransfer, ToggleTransfer, StartAllTransfers,
	StopAllTransfers, ReannounceAllTransfers, CloseTransferDetails, FetchCancel, CreateCancel,
	EditTracker, WebSeeds, CommentsToggle, CommentText, CommentRatings, HistoryToggle, HistoryClear,
	MetainfoComment, MetainfoCreatedBy, ShowServiceIdentity, CheckServiceOffline, MarkService,
	ClearServiceGroup, PreviousServicePage, NextServicePage, CycleDirectoryFilter,
	CycleSignatureFilter, CycleEncryptionFilter, PreviousDirectoryPage, NextDirectoryPage,
	ToggleAccessList, ImportAccess, RevokeAccess, SetFamily, SaveFamily, ReviewAddresses,
	AddressAlternatives, ClearLogFilter, ClearEvents
};

enum class Scope
{
	Local, Connected, List, Torrent, Transfer, Service, Log, Router, Directory, Address, Detail,
	RouterOrDirectory, RouterOrServices, RouterOrConnections
};
enum class Argument { Absent, OptionalProfile, OptionalTheme, Locale, Option, Topic, Letter, Command, Text };

struct Command
{
	Action action;
	std::string_view id;
	std::string_view alias;
	std::string_view description;
	Scope scope = Scope::Local;
	Argument argument = Argument::Absent;
	// Compatibility shortcut consumed by the existing typed view
	// action. A user binding can never supply an arbitrary command.
	int shortcut = 0;

	constexpr bool Available (View view, bool connected, bool transfer, bool detail) const
	{
		switch (scope)
		{
		case Scope::Local: return true;
		case Scope::Connected: return connected;
		case Scope::List: return view == View::Torrents && !detail && connected;
		case Scope::Torrent: return view == View::Torrents && connected;
		case Scope::Transfer: return view == View::Torrents && connected && transfer;
		case Scope::Service: return view == View::Services && connected;
		case Scope::Log: return view == View::Logs;
		case Scope::Router: return view == View::Status && connected;
		case Scope::Directory: return view == View::NetDb && connected;
		case Scope::Address: return view == View::Destinations && connected;
		case Scope::Detail: return view == View::Torrents && detail && transfer && connected;
		case Scope::RouterOrDirectory:
			return (view == View::Status || view == View::NetDb) && connected;
		case Scope::RouterOrServices:
			return (view == View::Status || view == View::Services) && connected;
		case Scope::RouterOrConnections:
			return (view == View::Status || view == View::Connections) && connected;
		}
		return false;
	}
};

// Trust and lease-access panels own their keys. Directory operations,
// including a shared reseed shortcut, must not fall through while either
// panel is open, and panel-only actions are unavailable in the directory.
inline constexpr bool AllowedInNetDbPanel (Action action, bool trust)
{
	if (trust)
		return action == Action::InspectTrust || action == Action::ToggleAccessList
			|| action == Action::ImportAccess || action == Action::RevokeAccess
			|| action == Action::SetFamily || action == Action::SaveFamily;
	return action == Action::Reseed || action == Action::InspectTrust
		|| (action != Action::ToggleAccessList && action != Action::ImportAccess
			&& action != Action::RevokeAccess && action != Action::SetFamily
			&& action != Action::SaveFamily);
}

// Resolve the long M-x name and the shorter colon spelling to one action.
// The receiving view still checks selection identity, tickets and revisions.
inline constexpr auto Registry = std::to_array<Command> ({
	{ Action::Dashboard, "open-dashboard", "dashboard", "Router overview" },
	{ Action::Peers, "open-peer-list", "peers", "Peers" },
	{ Action::Tunnels, "open-tunnel-list", "tunnels", "Tunnels" },
	{ Action::NetDb, "open-network-database", "netdb", "NetDb" },
	{ Action::RouterInfo, "open-router-information", "routerinfo", "Router information" },
	{ Action::Services, "open-service-manager", "services", "Services" },
	{ Action::Destinations, "open-address-book", "addressbook", "Address book" },
	{ Action::Torrents, "open-torrent-manager", "torrents", "Torrents" },
	{ Action::Logs, "open-log-viewer", "logs", "Logs" },
	{ Action::Config, "open-configuration", "settings", "Router settings" },
	{ Action::Connections, "open-connections", "connections", "Connections" },
	{ Action::Preferences, "open-preferences", "preferences", "Console preferences" },
	{ Action::Help, "open-help", "help", "Help", Scope::Local, Argument::Topic },
	{ Action::Bindings, "describe-bindings", "bindings", "Keyboard shortcuts" },
	{ Action::DescribeKey, "describe-key", "key", "Describe the next key" },
	{ Action::DescribeCommand, "describe-command", "describe", "Command reference", Scope::Local, Argument::Command },
	{ Action::Wizard, "open-quick-start", "welcome", "Getting started" },
	{ Action::About, "show-about", "about", "About openi2pd" },
	{ Action::Refresh, "refresh-current-view", "refresh", "Refresh view", Scope::Local, Argument::Absent, 'r' },
	{ Action::Palette, "switch-view", "palette", "Command palette" },
	{ Action::CommandLine, "execute-command", "", "Enter a command" },
	{ Action::Back, "previous-location", "back", "Previous location" },
	{ Action::Forward, "next-location", "forward", "Next location" },
	{ Action::Bookmark, "set-bookmark", "mark", "Save bookmark", Scope::Local, Argument::Letter },
	{ Action::Recall, "jump-to-bookmark", "jump", "Go to bookmark", Scope::Local, Argument::Letter },
	{ Action::Focus, "next-panel", "focus", "Switch panel" },
	{ Action::SplitRight, "split-vertically", "vsplit", "Details on the right" },
	{ Action::SplitBelow, "split-horizontally", "split", "Details below" },
	{ Action::Maximize, "maximize-panel", "zoom", "Expand or restore panel" },
	{ Action::ClosePanel, "close-panel", "close", "Close details" },
	{ Action::Search, "search-forward", "search", "Search forward", Scope::Local, Argument::Text },
	{ Action::Reverse, "search-backward", "reverse", "Search backward", Scope::Local, Argument::Text },
	{ Action::FindNext, "next-match", "next", "Next match" },
	{ Action::FindPrevious, "previous-match", "previous", "Previous match" },
	{ Action::FindCurrent, "search-selection", "find", "Find selected text" },
	{ Action::Filter, "filter-view", "filter", "Filter rows", Scope::Local, Argument::Text },
	{ Action::Clear, "clear-filter", "clear", "Clear filter" },
	{ Action::Sort, "sort-view", "sort", "Sort rows" },
	{ Action::LogPause, "toggle-log-follow", "follow", "Pause or follow logs", Scope::Log },
	{ Action::Messages, "show-messages", "messages", "Recent notices" },
	{ Action::SwitchProfile, "switch-keymap", "keymap", "Keyboard profile", Scope::Local, Argument::OptionalProfile },
	{ Action::Theme, "switch-theme", "theme", "Color theme", Scope::Local, Argument::OptionalTheme },
	{ Action::Language, "switch-language", "language", "Interface language", Scope::Local, Argument::Locale },
	{ Action::Mouse, "toggle-mouse", "mouse", "Mouse input" },
	{ Action::Privacy, "toggle-privacy", "privacy", "Privacy screen" },
	{ Action::Numbers, "toggle-line-numbers", "numbers", "Row numbers" },
	{ Action::Set, "set-option", "set", "Change a console option", Scope::Local, Argument::Option },
	{ Action::Save, "save-configuration", "write", "Save console preferences" },
	{ Action::Reload, "reload-configuration", "reload", "Reload console preferences" },
	{ Action::Export, "export-profile", "export", "Export keyboard profile" },
	{ Action::Restore, "reset-bindings", "defaults", "Restore default shortcuts" },
	{ Action::SaveQuit, "save-and-quit", "wq", "Save preferences and exit" },
	{ Action::Quit, "quit-interface", "quit", "Exit the console" },
	{ Action::CreateTunnel, "manage-tunnel", "tunnel", "Create or edit a tunnel", Scope::Service },
	{ Action::EditNetwork, "edit-network", "network", "Network settings", Scope::Connected },
	{ Action::AddMagnet, "torrent-add", "torrent add", "Add magnet link", Scope::List, Argument::Absent, 'a' },
	{ Action::AddFile, "torrent-open", "torrent open", "Open torrent file", Scope::List, Argument::Absent, 'A' },
	{ Action::Create, "torrent-create", "torrent create", "Create torrent", Scope::List, Argument::Absent, 'n' },
	{ Action::Start, "torrent-start", "torrent start", "Start or resume transfer", Scope::Transfer },
	{ Action::Pause, "torrent-pause", "torrent pause", "Pause transfer", Scope::Transfer },
	{ Action::Verify, "torrent-verify", "torrent verify", "Check pieces", Scope::Transfer },
	{ Action::Reannounce, "torrent-reannounce", "torrent reannounce", "Reannounce to trackers", Scope::Transfer },
	{ Action::Files, "torrent-files", "torrent files", "Torrent files", Scope::Transfer },
	{ Action::TorrentPeers, "torrent-peers", "torrent peers", "Torrent peers", Scope::Transfer },
	{ Action::Trackers, "torrent-trackers", "torrent trackers", "Torrent trackers", Scope::Transfer },
	{ Action::Comments, "torrent-comments", "torrent comments", "Torrent comments", Scope::Transfer },
	{ Action::Properties, "torrent-properties", "torrent properties", "Torrent details", Scope::Transfer },
	{ Action::Limits, "torrent-limits", "torrent limits", "Transfer limits", Scope::Torrent },
	{ Action::Catalog, "torrent-catalog", "torrent catalog", "Tracker catalog", Scope::Torrent },
	{ Action::Priority, "torrent-priority", "torrent priority", "File priority", Scope::Detail,
		Argument::Absent, 'f' },
	{ Action::Rate, "torrent-rate", "torrent rate", "Rate a comment", Scope::Detail, Argument::Absent, 'j' },
	{ Action::Remove, "torrent-remove", "torrent remove", "Remove transfer and keep files", Scope::Transfer },
	{ Action::RemoveFiles, "torrent-delete-files", "torrent delete-files", "Remove transfer and data", Scope::Transfer },
	{ Action::EditDashboard, "arrange-dashboard", "arrange", "Choose dashboard sections", Scope::Router, Argument::Absent, 'D' },
	{ Action::EditRates, "set-bandwidth", "bandwidth", "Bandwidth", Scope::Router, Argument::Absent, 'b' },
	{ Action::EditShare, "set-share", "share", "Share percentage", Scope::Router, Argument::Absent, '%' },
	{ Action::TestV4, "test-ipv4", "test4", "Check IPv4 connectivity", Scope::Router, Argument::Absent, 'p' },
	{ Action::TestV6, "test-ipv6", "test6", "Check IPv6 connectivity", Scope::Router, Argument::Absent, 'P' },
	{ Action::Reseed, "request-reseed", "reseed", "Reseed", Scope::RouterOrDirectory, Argument::Absent, 'e' },
	{ Action::Online, "change-online-state", "online", "Change connectivity", Scope::Router, Argument::Absent, 'o' },
	{ Action::Transit, "change-transit", "transit", "Transit tunnels", Scope::RouterOrConnections,
		Argument::Absent, 't' },
	{ Action::ReloadTunnels, "reload-tunnels", "reload-tunnels", "Reload tunnels", Scope::RouterOrServices,
		Argument::Absent, 'H' },
	{ Action::Restart, "restart-router", "restart", "Review router restart", Scope::Router, Argument::Absent, 'x' },
	{ Action::Drain, "restart-router-now", "restart-now", "Review immediate restart", Scope::Router, Argument::Absent, 'X' },
	{ Action::Stop, "stop-router", "shutdown", "Review graceful shutdown", Scope::Router, Argument::Absent, 's' },
	{ Action::StopNow, "stop-router-now", "shutdown-now", "Review immediate shutdown", Scope::Router, Argument::Absent, 'S' },
	{ Action::CancelShutdown, "cancel-router-shutdown", "cancel-shutdown", "Cancel shutdown", Scope::Router, Argument::Absent, 'c' },
	{ Action::ShowArt, "show-public-identity", "identity", "Public identity", Scope::Router, Argument::Absent, 'i' },
	{ Action::ShowQueues, "show-queues", "queues", "Show queues", Scope::Router, Argument::Absent, 'J' },
	{ Action::ShowHistory, "change-chart-interval", "interval", "Chart interval", Scope::Router, Argument::Absent, 'G' },
	{ Action::SuggestRates, "suggest-bandwidth", "suggest", "Suggest rates from line speeds", Scope::Router, Argument::Absent, 'W' },
	{ Action::Pools, "open-pools", "pools", "Tunnel pools", Scope::Service, Argument::Absent, 'P' },
	{ Action::SetRuntimeService, "edit-runtime-service", "service", "Client services", Scope::Service, Argument::Absent, 'k' },
	{ Action::RetireService, "retire-service", "retire", "Retire managed service", Scope::Service, Argument::Absent, 'd' },
	{ Action::EnableService, "start-service", "start", "Start service", Scope::Service, Argument::Absent, 's' },
	{ Action::DisableService, "stop-service", "stop", "Stop service", Scope::Service, Argument::Absent, 'x' },
	{ Action::StartGroup, "start-service-group", "start-group", "Start selected services", Scope::Service, Argument::Absent, '+' },
	{ Action::StopGroup, "stop-service-group", "stop-group", "Stop selected services", Scope::Service, Argument::Absent, '-' },
	{ Action::RestartGroup, "restart-service-group", "restart-group", "Restart active services", Scope::Service, Argument::Absent, 'R' },
	{ Action::AddAddress, "add-address", "add-name", "Add an address", Scope::Address, Argument::Absent, 'a' },
	{ Action::RemoveAddress, "remove-address", "remove-name", "Remove an address", Scope::Address, Argument::Absent, 'd' },
	{ Action::FindAddress, "find-address", "find-name", "Search all address books", Scope::Address, Argument::Absent, '/' },
	{ Action::AddressConflicts, "review-conflicts", "conflicts", "Review name conflicts", Scope::Address, Argument::Absent, 'c' },
	{ Action::ImportHosts, "import-hosts", "import-hosts", "Import hosts", Scope::Address, Argument::Absent, 'I' },
	{ Action::ExportHosts, "export-hosts", "export-hosts", "Export hosts", Scope::Address, Argument::Absent, 'E' },
	{ Action::Subscribe, "add-subscription", "subscribe", "Add subscription", Scope::Address, Argument::Absent, 's' },
	{ Action::Unsubscribe, "remove-subscription", "unsubscribe", "Remove subscription", Scope::Address, Argument::Absent, 'x' },
	{ Action::BlockAddress, "block-name", "block", "Block an address", Scope::Address, Argument::Absent, 'b' },
	{ Action::UnblockAddress, "unblock-name", "unblock", "Unblock an address", Scope::Address, Argument::Absent, 'u' },
	{ Action::InspectTrust, "open-trust-store", "trust", "Certificates", Scope::Directory, Argument::Absent, 't' },
	{ Action::SwitchDirectory, "switch-directory", "leases", "Routers and LeaseSets", Scope::Directory, Argument::Absent, 'n' },
	{ Action::ImportReseed, "import-reseed", "import-reseed", "Reseed from a local file", Scope::Directory, Argument::Absent, 'i' },
	{ Action::ExportReseed, "export-reseed", "export-reseed", "Export cached routers", Scope::Directory, Argument::Absent, 'Z' },
	{ Action::Ban, "ban-peer", "ban", "Ban a peer", Scope::Directory, Argument::Absent, 'b' },
	{ Action::Unban, "unban-peer", "unban", "Unban a peer", Scope::Directory, Argument::Absent, 'u' },
	{ Action::ReloadHttpAccounts, "reload-http-accounts", "reload-http", "Reload HTTP accounts? [y/N] ",
		Scope::Router, Argument::Absent, 'U' },
	{ Action::ReloadSamAccounts, "reload-sam-accounts", "reload-sam", "Reload SAM accounts? [y/N] ",
		Scope::Router, Argument::Absent, 'K' },
	{ Action::ReloadBlocklist, "reload-blocklist", "reload-blocklist", "Reload operator blocklist? [y/N] ",
		Scope::Router, Argument::Absent, 'L' },
	{ Action::SybilRun, "run-sybil-analysis", "sybil", "Sybil analysis", Scope::Directory, Argument::Absent, 'y' },
	{ Action::SybilRunAll, "run-sybil-analysis-all", "sybil-all",
		"Run Sybil analysis including all routers? [y/N] ", Scope::Directory, Argument::Absent, 'Y' },
	{ Action::CancelReseed, "cancel-reseed", "reseed-cancel", "X cancel reseed", Scope::Directory,
		Argument::Absent, 'X' },
	{ Action::HttpAgent, "http-user-agent", "http-agent", "u User-Agent, U main proxy", Scope::Service,
		Argument::Absent, 'u' },
	{ Action::HttpAgentMain, "http-user-agent-main", "http-agent-main", "u User-Agent, U main proxy",
		Scope::Service, Argument::Absent, 'U' },
	{ Action::HttpGzip, "http-gzip", "http-compression", "g HTTP gzip, G main proxy", Scope::Service,
		Argument::Absent, 'g' },
	{ Action::HttpGzipMain, "http-gzip-main", "http-compression-main", "g HTTP gzip, G main proxy",
		Scope::Service, Argument::Absent, 'G' },
	{ Action::ServiceCertificate, "service-certificate", "certificate", "Certificates", Scope::Service,
		Argument::Absent, 'c' },
	{ Action::ShowServiceIdentity, "show-service-identity", "service-identity",
		"Service address and identity art", Scope::Service, Argument::Absent, 'p' },
	{ Action::CheckServiceOffline, "check-service-offline", "service-offline", "Check offline signature",
		Scope::Service, Argument::Absent, 'o' },
	{ Action::MarkService, "mark-service", "service-mark", "Mark service for batch", Scope::Service,
		Argument::Absent, 'b' },
	{ Action::ClearServiceGroup, "clear-service-marks", "service-unmark", "Clear service batch selection",
		Scope::Service, Argument::Absent, 'B' },
	{ Action::PreviousServicePage, "previous-service-page", "service-previous-page", "Previous service page",
		Scope::Service, Argument::Absent, '[' },
	{ Action::NextServicePage, "next-service-page", "service-next-page", "Next service page", Scope::Service,
		Argument::Absent, ']' },
	{ Action::CycleDirectoryFilter, "cycle-directory-filter", "netdb-filter", "Cycle directory filter",
		Scope::Directory, Argument::Absent, 'f' },
	{ Action::CycleSignatureFilter, "cycle-signature-filter", "netdb-signature", "Filter router signatures",
		Scope::Directory, Argument::Absent, ',' },
	{ Action::CycleEncryptionFilter, "cycle-encryption-filter", "netdb-encryption", "Filter router encryption",
		Scope::Directory, Argument::Absent, '.' },
	{ Action::PreviousDirectoryPage, "previous-directory-page", "netdb-previous-page",
		"Previous directory page", Scope::Directory, Argument::Absent, '[' },
	{ Action::NextDirectoryPage, "next-directory-page", "netdb-next-page", "Next directory page",
		Scope::Directory, Argument::Absent, ']' },
	{ Action::ToggleAccessList, "toggle-lease-access", "access-list", "Lease access list", Scope::Directory,
		Argument::Absent, 'K' },
	{ Action::ImportAccess, "import-lease-access", "access-import", "Import private lease access",
		Scope::Directory, Argument::Absent, 'I' },
	{ Action::RevokeAccess, "revoke-lease-access", "access-revoke", "Revoke selected lease access",
		Scope::Directory, Argument::Absent, 'X' },
	{ Action::SetFamily, "set-family", "family", "Set family membership for this run", Scope::Directory,
		Argument::Absent, 'J' },
	{ Action::SaveFamily, "save-family", "family-save", "Save family membership choice", Scope::Directory,
		Argument::Absent, 'Y' },
	{ Action::ReviewAddresses, "review-address-changes", "address-review", "Review pending address changes",
		Scope::Address, Argument::Absent, 'p' },
	{ Action::AddressAlternatives, "show-address-alternatives", "address-alternatives",
		"Check name alternatives", Scope::Address, Argument::Absent, 'j' },
	{ Action::Events, "open-event-log", "events", "Router events", Scope::Log, Argument::Absent, 'e' },
	{ Action::ClearEvents, "hide-events", "events-clear", "Hide events through current cursor", Scope::Log,
		Argument::Absent, 'x' },
	{ Action::LogFilter, "filter-messages", "log-filter", "Filter log messages", Scope::Log, Argument::Absent, '/' },
	{ Action::ClearLogFilter, "clear-log-filter", "log-clear", "Clear log filter", Scope::Log, Argument::Absent, 'c' },
	{ Action::LogLevel, "cycle-log-level", "level", "Change local severity", Scope::Log, Argument::Absent, 'l' },
	{ Action::Diagnostics, "timed-diagnostics", "diagnostics", "Timed diagnostics", Scope::Log, Argument::Absent, 'D' },
	{ Action::Reopen, "reopen-log", "reopen", "Reopen log", Scope::Log, Argument::Absent, 'O' },
	{ Action::ServerFilter, "torrent-filter", "torrent filter", "Filter all transfers", Scope::List, Argument::Absent, '/' },
	{ Action::CreateAdvanced, "torrent-create-advanced", "torrent advanced", "Advanced torrent creation", Scope::List, Argument::Absent, 'N' },
	{ Action::AddTracker, "torrent-add-tracker", "torrent add-tracker", "Add tracker", Scope::List, Argument::Absent, 't' },
	{ Action::DropTracker, "torrent-remove-tracker", "torrent remove-tracker", "Remove tracker", Scope::List, Argument::Absent, 'T' },
	{ Action::Fetch, "torrent-fetch", "torrent fetch", "Fetch metainfo over I2P", Scope::Torrent, Argument::Absent, 'w' },
	{ Action::Inbox, "torrent-inbox", "torrent inbox", "Transfer inbox", Scope::Torrent, Argument::Absent, 'u' },
	{ Action::Idle, "torrent-idle", "torrent idle", "Idle tunnel policy", Scope::Torrent, Argument::Absent, 'B' },
	{ Action::StartMarked, "torrent-start-selected", "torrent start-selected", "Start selected transfers", Scope::List, Argument::Absent, '+' },
	{ Action::StopMarked, "torrent-stop-selected", "torrent stop-selected", "Stop selected transfers", Scope::List, Argument::Absent, '-' },
	{ Action::ClearMarked, "torrent-clear-selection", "torrent unmark", "Clear transfer selection", Scope::List, Argument::Absent, 'M' },
	{ Action::TorrentSort, "sort-transfers", "torrent sort", "Change transfer sort column", Scope::List,
		Argument::Absent, 's' },
	{ Action::TorrentSortReverse, "reverse-transfer-sort", "torrent reverse-sort", "Reverse transfer sort order",
		Scope::List, Argument::Absent, 'S' },
	{ Action::ClearTransfers, "clear-transfers", "torrent clear", "Clear transfer filter and marks", Scope::List,
		Argument::Absent, 'c' },
	{ Action::PreviousTransferService, "previous-transfer-service", "torrent previous-service",
		"Previous torrent service", Scope::List, Argument::Absent, '[' },
	{ Action::NextTransferService, "next-transfer-service", "torrent next-service", "Next torrent service",
		Scope::List, Argument::Absent, ']' },
	{ Action::PreviousTransferPage, "previous-transfer-page", "torrent previous-page", "Previous transfer page",
		Scope::List, Argument::Absent, ',' },
	{ Action::NextTransferPage, "next-transfer-page", "torrent next-page", "Next transfer page", Scope::List,
		Argument::Absent, '.' },
	{ Action::MarkTransfer, "mark-transfer", "torrent mark", "Mark or unmark selected transfer", Scope::List,
		Argument::Absent, 'm' },
	{ Action::ToggleTransfer, "toggle-transfer", "torrent toggle", "Pause or resume selected transfer",
		Scope::List, Argument::Absent, 'p' },
	{ Action::StartAllTransfers, "start-all-transfers", "torrent start-all", "Start all transfers in service",
		Scope::List, Argument::Absent, 'x' },
	{ Action::StopAllTransfers, "stop-all-transfers", "torrent stop-all", "Stop all transfers in service",
		Scope::List, Argument::Absent, 'z' },
	{ Action::ReannounceAllTransfers, "reannounce-all-transfers", "torrent reannounce-all",
		"Reannounce all transfers in service", Scope::List, Argument::Absent, 18 },
	{ Action::FetchCancel, "cancel-torrent-fetch", "torrent fetch-cancel", "Cancel metainfo fetch", Scope::Torrent,
		Argument::Absent, 'W' },
	{ Action::CreateCancel, "cancel-torrent-create", "torrent create-cancel", "Cancel torrent creation",
		Scope::Torrent, Argument::Absent, 'K' },
	{ Action::CloseTransferDetails, "close-transfer-details", "torrent close", "Return to transfer list",
		Scope::Detail, Argument::Absent, 'q' },
	{ Action::EditTracker, "edit-transfer-tracker", "torrent edit-tracker", "Edit tracker slot", Scope::Detail,
		Argument::Absent, 't' },
	{ Action::WebSeeds, "review-web-seeds", "torrent web-seeds", "Review I2P web seeds", Scope::Detail,
		Argument::Absent, 'g' },
	{ Action::CommentsToggle, "toggle-torrent-comments", "torrent comments-toggle", "Enable or disable comments",
		Scope::Detail, Argument::Absent, 'c' },
	{ Action::CommentText, "toggle-comment-text", "torrent comment-text", "Toggle comment text display",
		Scope::Detail, Argument::Absent, 'o' },
	{ Action::CommentRatings, "toggle-comment-ratings", "torrent comment-ratings",
		"Toggle comment rating display", Scope::Detail, Argument::Absent, 'O' },
	{ Action::HistoryToggle, "toggle-transfer-history", "torrent history", "Toggle local transfer history",
		Scope::Detail, Argument::Absent, 'J' },
	{ Action::HistoryClear, "clear-transfer-history", "torrent clear-history", "Clear local transfer history",
		Scope::Detail, Argument::Absent, 'Y' },
	{ Action::MetainfoComment, "edit-metainfo-comment", "torrent meta-comment", "Edit metainfo comment",
		Scope::Detail, Argument::Absent, 'e' },
	{ Action::MetainfoCreatedBy, "edit-metainfo-created-by", "torrent created-by", "Edit metainfo created-by",
		Scope::Detail, Argument::Absent, 'E' },
	{ Action::Comment, "torrent-comment", "torrent comment", "Post comment", Scope::Detail, Argument::Absent, 'C' },
	{ Action::Moderate, "torrent-hide-comment", "torrent hide", "Hide comment", Scope::Detail, Argument::Absent, 'H' },
	{ Action::RestoreComment, "torrent-show-comment", "torrent unhide", "Restore comment", Scope::Detail, Argument::Absent, 'U' },
	{ Action::Ordered, "torrent-change-order", "torrent sequential", "Sequential download", Scope::Detail, Argument::Absent, 'I' },
	{ Action::ExportMagnet, "torrent-export-magnet", "torrent magnet", "Export magnet", Scope::Detail, Argument::Absent, 'M' },
	{ Action::Up, "move-up", "", "Move up" },
	{ Action::Down, "move-down", "", "Move down" },
	{ Action::Top, "visible-top", "", "First visible row" },
	{ Action::Middle, "visible-middle", "", "Middle visible row" },
	{ Action::Bottom, "visible-bottom", "", "Last visible row" },
	{ Action::LineStart, "line-start", "", "Start of row" },
	{ Action::LineEnd, "line-end", "", "End of row" },
	{ Action::PanLeft, "pan-left", "", "Scroll left" },
	{ Action::PanRight, "pan-right", "", "Scroll right" },
	{ Action::HalfUp, "half-page-up", "", "Half a page up" },
	{ Action::HalfDown, "half-page-down", "", "Half a page down" },
	{ Action::Center, "recenter", "", "Center selected row" },
	{ Action::AlignTop, "align-top", "", "Move selected row to the top" },
	{ Action::AlignBottom, "align-bottom", "", "Move selected row to the bottom" },
	{ Action::Visual, "select-text", "", "Select text" },
	{ Action::Lines, "select-rows", "", "Select rows" },
	{ Action::Mark, "set-mark", "", "Set mark" },
	{ Action::Exchange, "exchange-point-and-mark", "", "Swap selection ends" },
	{ Action::First, "move-first", "", "First row" },
	{ Action::Last, "move-last", "", "Last row" },
	{ Action::Next, "next-view", "", "Next view" },
	{ Action::Previous, "previous-view", "", "Previous view" },
	{ Action::PageDown, "page-down", "", "Page down" },
	{ Action::PageUp, "page-up", "", "Page up" },
	{ Action::Toggle, "toggle-selection", "", "Select row" },
	{ Action::Copy, "copy-selection", "copy", "Copy to console register" },
	{ Action::Activate, "open-details", "", "Open details" },
	{ Action::Edit, "edit-selection", "", "Edit selected item" },
	{ Action::Cancel, "cancel", "", "Cancel" }
});

inline constexpr const Command * Lookup (std::string_view name)
{
	if (name.empty ()) return nullptr;
	if (name == "w") name = "write";
	if (name == "q") name = "quit";
	if (name == "torrent resume" || name == "torrent-resume") name = "torrent-start";
	if (name == "open-torrents") name = "open-torrent-manager";
	for (const auto & command : Registry)
		if (command.id == name || command.alias == name) return &command;
	return nullptr;
}

inline constexpr const Command * Lookup (Action action)
{
	for (const auto & command : Registry)
		if (command.action == action) return &command;
	return nullptr;
}

struct Intent
{
	Action action = Action::Ignore;
	int count = 1;
	int key = 0;
	std::string argument { };
	bool counted = false;
};

inline constexpr std::array Options { "number"sv, "relativenumber"sv, "ignorecase"sv, "mouse"sv, "hints"sv,
	"mode"sv, "compact"sv, "motion"sv, "borders"sv, "ascii"sv, "palette"sv, "privacy"sv };

inline constexpr bool ValidArgument (Argument type, std::string_view arg)
{
	auto contains = [arg] (const auto & values) { return std::ranges::find (values, arg) != values.end (); };
	switch (type)
	{
	case Argument::Absent: return arg.empty ();
	case Argument::OptionalProfile: return arg.empty () || contains (ProfileIds);
	case Argument::OptionalTheme: return arg.empty () || contains (Themes);
	case Argument::Locale: return arg.empty () || contains (Languages);
	case Argument::Topic: return arg.empty () || arg == "keybindings" || contains (ProfileIds);
	case Argument::Letter: return arg.size () == 1 && arg.front () >= 'a' && arg.front () <= 'z';
	case Argument::Option:
		if (arg.size () >= 2 && arg[0] == 'n' && arg[1] == 'o')
			arg.remove_prefix (2);
		return std::ranges::find (Options, arg) != Options.end ();
	case Argument::Command: return arg.empty () || Lookup (arg);
	case Argument::Text: return arg.size () <= 160;
	}
	return false;
}

// Tokenization has no expansion, escapes, pipelines, comments or variables.
// Quotes group a single literal argument containing spaces.
inline std::optional<Intent> ParseCommand (std::string_view input)
{
	if (input.empty () || input.size () > 256 || input.find ('!') != input.npos
		|| std::ranges::any_of (input, [] (unsigned char c) { return c < 32 || c == 127; }))
		return std::nullopt;
	std::string_view name, value;
	while (!input.empty ())
	{
		const auto first = input.find_first_not_of (' ');
		if (first == input.npos) break;
		input.remove_prefix (first);
		const char quote = input.front () == '"' || input.front () == '\'' ? input.front () : 0;
		if (quote) input.remove_prefix (1);
		const auto end = input.find (quote ? quote : ' ');
		if (quote && end == input.npos) return std::nullopt;
		const auto word = input.substr (0, end);
		if (word.empty () || (!quote && word.find_first_of ("\"'") != word.npos)) return std::nullopt;
		if (name.empty ()) name = word;
		else if (value.empty ()) value = word;
		else return std::nullopt;
		if (end == input.npos) break;
		input.remove_prefix (end + (quote ? 1 : 0));
		if (quote && !input.empty () && input.front () != ' ') return std::nullopt;
	}
	const Command * command = nullptr;
	if (name == "torrent" && !value.empty ())
	{
		command = Lookup ("torrent " + std::string (value));
		value = { };
	}
	else command = Lookup (name);
	if (!command || !ValidArgument (command->argument, value)) return std::nullopt;
	return Intent { command->action, 1, 0, std::string (value) };
}

// Store canonical identifiers only. No path, token, prompt or free-form
// argument is retained. The register is discarded when the client exits.
class CommandHistory
{
public:
	void Add (Action action)
	{
		const auto * item = Lookup (action);
		if (!item || item->argument == Argument::Text || action == Action::DescribeCommand) return;
		std::erase (m_Recent, item);
		m_Recent.push_front (item);
		if (m_Recent.size () > 16) m_Recent.pop_back ();
	}
	const std::deque<const Command *> & Items () const { return m_Recent; }
	void Clear () { m_Recent.clear (); }

	// Rank exact and prefix matches ahead of substrings and subsequences.
	// Retain the source order for ties so completion never jumps by chance.
	template <typename Translate>
	std::vector<const Command *> Matches (std::string_view text, Translate translate) const
	{
		std::vector<const Command *> matches;
		if (text.empty ()) matches.assign (m_Recent.begin (), m_Recent.end ());
		std::array<std::vector<const Command *>, 4> ranks;
		for (const auto & cmd : Registry)
		{
			if (text.empty () && std::ranges::find (matches, &cmd) != matches.end ()) continue;
			int rank = std::min (Score (text, cmd.id), Score (text, cmd.alias));
			rank = std::min (rank, Score (text, translate (cmd.description)));
			if (rank < 4) ranks[rank].push_back (&cmd);
		}
		for (const auto & group : ranks) matches.insert (matches.end (), group.begin (), group.end ());
		return matches;
	}

private:
	static int Score (std::string_view text, std::string_view value)
	{
		if (value.empty ()) return 4;
		if (text.empty () || text == value) return 0;
		if (value.starts_with (text)) return 1;
		if (value.find (text) != value.npos) return 2;
		// Subsequence matching is limited to ASCII command identifiers.
		auto fold = [] (char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : static_cast<int> (c); };
		size_t pos = 0;
		for (char ch : value)
			if (pos < text.size () && static_cast<unsigned char> (ch) < 128 && fold (text[pos]) == fold (ch)) ++pos;
		return pos == text.size () ? 3 : 4;
	}
	std::deque<const Command *> m_Recent;
};
}
#endif
