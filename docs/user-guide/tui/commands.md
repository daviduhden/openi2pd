<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Command reference

Press `:` in navigation, type a command and press Enter. In Emacs,
`M-x` opens the same field. Short aliases and full command names work
in all profiles. For example, `:logs` and `M-x open-log-viewer` both
open Logs. Keep the command names in English when changing the interface
language.

## Find a command

- Press `F12` to open the palette. Type part of a name, alias or
  translated description. Use Up, Down or the page keys to choose a
  result. Press Enter to invoke it. A leading `-` marks an unavailable
  item. The note below the results can show the full name, arguments,
  shortcut and an IPC indicator.
- Press Tab or Shift-Tab to cycle completions. A space after `keymap`,
  `theme`, `language` or `set` lets you complete a value. In the
  empty colon field, Up and Down recall recent command names.
- Press `7` in the default profile or `\ 7` in any profile to open
  the Help view. Use `F3` to search by alias, full name or translated
  description. Enter on a command opens its reference.
  Use `:describe` to browse without running an action. Enter fills in
  the selected name for inspection. Try `:describe torrent-pause`.
  Use `:key` and then a key sequence to identify a registered binding.
  Some original view keys have no separate command entry.
- Press `Ctrl-g` to cancel. A partial match alone cannot run a command.
  Type the exact command or deliberately select a suggestion. Choosing
  a suggestion that requires an argument fills in its name first.

## Syntax

A command line accepts up to 256 bytes after the opening colon. Use
one name and at most one argument. Use straight single or double quotes
for one literal argument containing spaces. For example, type
`:filter "connection failed"`. Search and filter accept up to 160 UTF-8
bytes. Without an argument they open an editor.

The two words in `:torrent files` form a single alias. To look it up as
an argument use `:describe "torrent files"` or `:describe torrent-files`.
Commands have no shell expansion, pipelines, escaping or general file
access. An exclamation mark is rejected, including in quotes. Do not
paste command lines. Use the specific input field for a filename,
address or other value.

## Views and discovery

| Command | Full name | Opens |
|---|---|---|
| `:dashboard` | `open-dashboard` | Status |
| `:peers` | `open-peer-list` | Known peers |
| `:tunnels` | `open-tunnel-list` | Router paths |
| `:netdb` | `open-network-database` | Router and LeaseSet directories |
| `:routerinfo` | `open-router-information` | Identity, version, capabilities and network summary |
| `:services` | `open-service-manager` | Configured and runtime services |
| `:addressbook` | `open-address-book` | Destinations and address books |
| `:torrents` | `open-torrent-manager` | Transfer list or current transfer view. `open-torrents` also works. |
| `:logs` | `open-log-viewer` | Logs and events |
| `:settings` | `open-configuration` | Router Config |
| `:connections` | `open-connections` | Active sessions |
| `:preferences` | `open-preferences` | Local console settings |
| `:welcome` | `open-quick-start` | Getting started menu |
| `:about` | `show-about` | openi2pd identity, version, license and project information |
| `:help` | `open-help` | Contextual shortcuts. Optional topic is `keybindings`, `default`, `vi` or `emacs`. |
| `:bindings` | `describe-bindings` | Effective shortcuts for the active context |
| `:key` | `describe-key` | Description of the next registered shortcut |
| `:describe` | `describe-command` | Searchable reference, optionally scoped to a command name |
| `:palette` | `switch-view` | Command palette |
| `:execute-command` | `execute-command` | Command field |
| `:messages` | `show-messages` | Recent console notices |

This catalog belongs to the router console. Optional `i2pd-mail` and
`i2pd-irc` clients are separate executables with their own command languages
and do not add `:mail`, `:irc` or `:otr` actions to `i2pd-tui`.

## Movement, selections and panels

| Commands | Full names in the same order |
|---|---|
| `:refresh` | `refresh-current-view` |
| `:back`, `:forward` | `previous-location`, `next-location` |
| `:mark a`, `:jump a` | `set-bookmark`, `jump-to-bookmark` with one lowercase letter |
| `:focus`, `:vsplit`, `:split` | `next-panel`, `split-vertically`, `split-horizontally` |
| `:zoom`, `:close` | `maximize-panel`, `close-panel` |
| `:search`, `:reverse`, `:filter` | `search-forward`, `search-backward`, `filter-view` with optional text |
| `:next`, `:previous`, `:find` | `next-match`, `previous-match`, `search-selection` |
| `:clear`, `:sort` | `clear-filter`, `sort-view` |
| `:copy` | `copy-selection` to the [local register](accessibility.md#copy-and-history) |

The following commands use only their full names. Type them after `:`
or assign them in a [keybinding](customization.md#custom-shortcuts).

| Task | Names |
|---|---|
| Switch views or transfer tabs | `next-view`, `previous-view` |
| Select rows | `move-up`, `move-down`, `move-first`, `move-last` |
| Select within the visible page | `visible-top`, `visible-middle`, `visible-bottom` |
| Move by pages | `page-up`, `page-down`, `half-page-up`, `half-page-down` |
| Shift row text | `pan-left`, `pan-right`, `line-start`, `line-end` |
| Align the selected row | `recenter`, `align-top`, `align-bottom` |
| Begin or adjust a range | `select-text`, `select-rows`, `set-mark`, `exchange-point-and-mark` |
| Act on a row or cancel | `toggle-selection`, `open-details`, `edit-selection`, `cancel` |

`:next` goes to a search hit. Use `:next-view` to change views.
`:mark a` saves a bookmark. Use `:set-mark` to start a region.
See [navigation](navigation.md) for focus, row identity and paging.

## Console settings and exit

| Command | Full name | Effect |
|---|---|---|
| `:keymap vi` | `switch-keymap` | Choose `default`, `vi` or `emacs` |
| `:theme mono` | `switch-theme` | Choose a [theme](themes.md) |
| `:language es` | `switch-language` | Choose `en`, `es`, `ru` or `zh-Hans` and leave ASCII display |
| `:mouse`, `:numbers` | `toggle-mouse`, `toggle-line-numbers` | Toggle mouse input or ordinary row numbers |
| `:privacy` | `toggle-privacy` | Hide the screen now. Press `F11` or `Ctrl-g` to return. |
| `:set number` | `set-option` | Enable an [option](customization.md#options). Use `:set nonumber` to disable it. |
| `:write`, `:w` | `save-configuration` | Save console preferences and custom bindings |
| `:reload` | `reload-configuration` | Reload the private console file |
| `:export` | `export-profile` | Create the keyboard export file |
| `:defaults` | `reset-bindings` | Confirm clearing custom bindings across profiles |
| `:wq` | `save-and-quit` | Save console preferences and exit on success |
| `:quit`, `:q` | `quit-interface` | Request exit from the client, including from transfer details |

`:keymap`, `:theme` and `:language` without arguments open the
corresponding preference. `:reload` concerns the console alone.
Use `:reload-tunnels` from Status or Services to review a router tunnel
reload.

## Router actions

Open the indicated view first. Many actions require a connection and
an eligible selection. The daemon checks the actual operation and can
refuse it. Some actions issue a request immediately. Review the
[per-view controls](default-keybindings.md) before invoking one.

| View | Commands | Full names in the same order |
|---|---|---|
| Any connected view | `:network` | `edit-network` opens the network plan on Status |
| Status | `:arrange`, `:interval`, `:queues` | `arrange-dashboard`, `change-chart-interval`, `show-queues` |
| Status | `:identity`, `:test4`, `:test6` | `show-public-identity`, `test-ipv4`, `test-ipv6` |
| Status | `:bandwidth`, `:share`, `:suggest` | `set-bandwidth`, `set-share`, `suggest-bandwidth` |
| Status | `:online` | `change-online-state` |
| Status or NetDb | `:reseed` | `request-reseed` (unavailable in the trust and lease-access panels) |
| Status or Connections | `:transit` | `change-transit` |
| Status or Services | `:reload-tunnels` | `reload-tunnels` |
| Status | `:reload-http`, `:reload-sam`, `:reload-blocklist` | `reload-http-accounts`, `reload-sam-accounts`, `reload-blocklist` |
| Status | `:restart`, `:restart-now` | `restart-router`, `restart-router-now` |
| Status | `:shutdown`, `:shutdown-now`, `:cancel-shutdown` | `stop-router`, `stop-router-now`, `cancel-router-shutdown` |
| Services | `:tunnel`, `:service`, `:retire` | `manage-tunnel`, `edit-runtime-service`, `retire-service` |
| Services | `:pools`, `:start`, `:stop` | `open-pools`, `start-service`, `stop-service` |
| Services | `:start-group`, `:stop-group`, `:restart-group` | `start-service-group`, `stop-service-group`, `restart-service-group` |
| Services | `:service-identity`, `:service-offline` | `show-service-identity`, `check-service-offline` |
| Services | `:service-mark`, `:service-unmark` | `mark-service`, `clear-service-marks` |
| Services | `:service-previous-page`, `:service-next-page` | `previous-service-page`, `next-service-page` |
| Services | `:http-agent`, `:http-agent-main`, `:http-compression`, `:http-compression-main` | `http-user-agent`, `http-user-agent-main`, `http-gzip`, `http-gzip-main` |
| Services | `:certificate` | `service-certificate` |
| NetDb | `:trust`, `:leases` | `open-trust-store`, `switch-directory` |
| NetDb | `:netdb-filter`, `:netdb-signature`, `:netdb-encryption` | `cycle-directory-filter`, `cycle-signature-filter`, `cycle-encryption-filter` |
| NetDb | `:netdb-previous-page`, `:netdb-next-page` | `previous-directory-page`, `next-directory-page` |
| NetDb | `:access-list`, `:access-import`, `:access-revoke` | `toggle-lease-access`, `import-lease-access`, `revoke-lease-access` |
| NetDb | `:family`, `:family-save` | `set-family`, `save-family` |
| NetDb | `:import-reseed`, `:export-reseed`, `:reseed-cancel` | `import-reseed`, `export-reseed`, `cancel-reseed` |
| NetDb | `:sybil`, `:sybil-all` | `run-sybil-analysis`, `run-sybil-analysis-all` |
| NetDb | `:ban`, `:unban` | `ban-peer`, `unban-peer` |
| Destinations | `:add-name`, `:remove-name`, `:find-name` | `add-address`, `remove-address`, `find-address` |
| Destinations | `:conflicts`, `:import-hosts`, `:export-hosts` | `review-conflicts`, `import-hosts`, `export-hosts` |
| Destinations | `:subscribe`, `:unsubscribe` | `add-subscription`, `remove-subscription` |
| Destinations | `:block`, `:unblock` | `block-name`, `unblock-name` |
| Destinations | `:address-review`, `:address-alternatives` | `review-address-changes`, `show-address-alternatives` |
| Logs | `:follow`, `:events`, `:events-clear`, `:log-filter`, `:log-clear` | `toggle-log-follow`, `open-event-log`, `hide-events`, `filter-messages`, `clear-log-filter` |
| Logs | `:level`, `:diagnostics`, `:reopen` | `cycle-log-level` (local display), `timed-diagnostics`, `reopen-log` |

The lease-access list, import/revoke and family commands are available only
in their NetDb panels; signature and encryption filters apply only to the
router directory. Directory actions do not fall through while a panel is
open.

## Transfer commands

Open `:torrents` and select a service with `[` or `]`. Wait for a current
list. In the table below, prefix each short form with `:torrent `.
For example, `:torrent files` opens the Files tab of the selected
transfer. Use the long form `:torrent-files` for the same action.

| Context | Short forms after `torrent` | Full names in the same order |
|---|---|---|
| List | `add`, `open`, `filter` | `torrent-add`, `torrent-open`, `torrent-filter` |
| List | `create`, `advanced` | `torrent-create`, `torrent-create-advanced` |
| List | `sort`, `reverse-sort`, `clear` | `sort-transfers`, `reverse-transfer-sort`, `clear-transfers` |
| List | `previous-service`, `next-service` | `previous-transfer-service`, `next-transfer-service` |
| List | `previous-page`, `next-page` | `previous-transfer-page`, `next-transfer-page` |
| List | `mark`, `toggle` | `mark-transfer`, `toggle-transfer` |
| List | `start-all`, `stop-all`, `reannounce-all` | `start-all-transfers`, `stop-all-transfers`, `reannounce-all-transfers` |
| Public transfer in list | `add-tracker`, `remove-tracker` | `torrent-add-tracker`, `torrent-remove-tracker` |
| Marked list | `start-selected`, `stop-selected`, `unmark` | `torrent-start-selected`, `torrent-stop-selected`, `torrent-clear-selection` |
| Session | `limits`, `catalog`, `idle` | `torrent-limits`, `torrent-catalog`, `torrent-idle` |
| Session | `fetch`, `inbox`, `fetch-cancel`, `create-cancel` | `torrent-fetch`, `torrent-inbox`, `cancel-torrent-fetch`, `cancel-torrent-create` |
| Selection | `start`, `pause`, `verify`, `reannounce` | `torrent-start`, `torrent-pause`, `torrent-verify`, `torrent-reannounce` |
| Selection | `properties`, `files`, `peers` | `torrent-properties`, `torrent-files`, `torrent-peers` |
| Selection | `trackers`, `comments` | `torrent-trackers`, `torrent-comments` |
| Selection | `remove`, `delete-files` | `torrent-remove` keeps local data. `torrent-delete-files` also requests its deletion. |
| Details | `close`, `sequential` | `close-transfer-details`, `torrent-change-order` |
| Details | `edit-tracker`, `web-seeds` | `edit-transfer-tracker`, `review-web-seeds` |
| Details | `history`, `clear-history` | `toggle-transfer-history`, `clear-transfer-history` |
| Details | `meta-comment`, `created-by` | `edit-metainfo-comment`, `edit-metainfo-created-by` |
| Files | `priority` | `torrent-priority` |
| Public trackers | `magnet` | `torrent-export-magnet` |
| Comments | `comments-toggle`, `comment-text`, `comment-ratings` | `toggle-torrent-comments`, `toggle-comment-text`, `toggle-comment-ratings` |
| Comments | `comment`, `rate`, `hide`, `unhide` | `torrent-comment`, `torrent-rate`, `torrent-hide-comment`, `torrent-show-comment` |

`:torrent resume` and `:torrent-resume` are aliases for `:torrent-start`.
Use the prompted field for an operand. For example, type `:torrent add`,
press Enter, then supply the magnet in the field. The command names and
shortcuts mirror the [default keybindings](default-keybindings.md) but still
check the current view, selection, connection and revision. Refer to the
[torrent guide](../../torrent/tui.md) for service and privacy restrictions.
