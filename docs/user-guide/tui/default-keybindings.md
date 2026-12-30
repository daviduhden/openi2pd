<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Default keybindings

These keys apply in navigation with the built-in `default` profile.
To try them without saved remaps, start
`i2pd-tui --keymap default --no-preferences`. Check the current view
before pressing a letter. For instance, `s` starts a service, changes
the transfer sort column or requests a router shutdown, depending on
the view. Forms, menus and review panels have their own controls.

In any navigation profile, **backslash followed by a key** requests
the original view shortcut. For example, `\ D` means backslash then
uppercase D. Use this prefix in [Vi](vi-mode.md) and [Emacs](emacs-mode.md)
or when a key is already assigned. A preceding backslash never supplies
a confirmation.

## Shared controls

| Key | Action |
|---|---|
| `F1`, default `?` | Show effective bindings for this view and profile |
| `F2` | Open [console preferences](customization.md) |
| `F3`, default `/` | Search the loaded table |
| `F4` | Edit the selected item or open its context |
| `F5`, default `r` | Request fresh data or retry a connection |
| `F6` | Open Details or switch panel focus |
| `F9` | Open the router's Config view |
| `F10` | Request exit from the client |
| `F11` | Hide or reveal the [privacy screen](accessibility.md#privacy-screen) |
| `F12`, `Ctrl-p` | Open the command palette when enabled. Emacs uses `Ctrl-p` for Up. |
| `:` | Enter a [command](commands.md) |
| Left, Right | Previous or next view, or transfer detail tab |
| Shift-Tab, Tab | Previous or next view or detail tab. Vi assigns Tab to forward history. |
| Up, Down, Page Up, Page Down | Move by a row or a screenful |
| Home, End | First or last row |
| Enter | Open the selected item, related view or field |
| Space | Mark or unmark a row or selected region |
| Esc, `Ctrl-g` | Cancel a sequence, selection or overlay. In default navigation, return from Details focus, zoom, transfer details or trust, then go back in history. |
| `q`, `Q` | Quit the console. Lowercase `q` in transfer details returns to the list. |

`Ctrl-c` normally requests exit in navigation. It can cancel an active
field or dialog instead. Use `Ctrl-g` to cancel deliberately. The
[view map](../terminal-interface.md#find-a-view) gives the direct keys.
Press `7` for the searchable Help view. Use `F3` to find a name or
description and Enter to inspect a command without invoking it.
The original view-specific `/` shortcuts require `\ /` because bare
`/` now starts a table search.

## Status, Peers, Connections and Tunnels

| On Status (`1`) | Action |
|---|---|
| `D` | Edit [dashboard groups](themes.md#dashboard-groups) |
| `G`, `J` | Cycle the bandwidth interval or toggle queue statistics |
| `i` | Show public identity art as a visual aid. Check the actual identifier separately. |
| `p`, `P` | Request an IPv4 or IPv6 connectivity test |
| `e` or `E` | Review a network reseed |
| `o` or `O` | Confirm taking transports offline or bringing them online |
| `t` or `T` | Confirm a change to transit tunnel acceptance |
| `b` or `B`, `%` | Set a bandwidth class (`K L M N O P X`) or share (0 to 100 percent) |
| `w`, `W` | Edit the network plan or obtain a recommendation from line speeds. Review the preview before applying. |
| `H` | Preview a tunnel reload in Services. Review the changes, then use `a` to request confirmation. |
| `U`, `K`, `L` | Request an HTTP account, SAM account or operator blocklist reload |
| `s`, `c` or `C` | Request a graceful shutdown, or cancel a pending drain |
| `S` | Request an immediate stop. It interrupts sessions and requires typing `SHUTDOWN`. |
| `x`, `X` | Review a [supervised restart](../../service-management.md#restart-from-the-tui) after draining or immediately. The immediate option requires typing `RESTART`. |

Peers (`2`) shows known peers. Connections (`0`) shows established
transport sessions and also accepts `t` or `T` for transit. Tunnels (`3`)
shows the router's paths. For configured client and server tunnels,
open Services. Use `F6` to inspect long identifiers in these tables.

## NetDb

| On NetDb (`5`) | Action |
|---|---|
| `n` or `N` | Switch between router records and LeaseSets |
| `[`, `]` | Previous or next directory page |
| `f` | Cycle the directory filter |
| `,`, `.` | Cycle signature or encryption filters in the router directory |
| `e` or `E`, `X` | Request a network reseed or cancel an eligible request before import |
| `i` or `I`, `Z` | Review importing signed `i2preseed.su3` from the daemon data directory or exporting `i2preseed.zip` in the client's working directory |
| `b` or `B`, `u` or `U` | Ban a router hash until restart or unban it |
| `y`, `Y` | Review running Sybil analysis with the usual scope or all routers |
| `t` or `T` | Open or close the trust panel |

In trust, `[` and `]` page through certificates. Use `J` for
[family membership](../family.md) this run or `Y` for the saved choice
at next startup. Joining a family publicly links the router to its
members. `K` toggles the lease-access list. There, `[` and `]` choose an
entry, `I` requests import for this run and `X` requests revocation
of the selected entry. Exit trust before using directory actions.

## Logs

| On Logs (`6`) | Action |
|---|---|
| `\ /`, `c` or `C` | Edit or clear the local message filter |
| `l` | Cycle the local display threshold |
| `L` | Immediately cycle the daemon's log level through `none`, `critical`, `error`, `warn`, `info` and `debug` |
| `O` | Ask the daemon to reopen its log |
| `D` | Edit timed diagnostics by component, level and duration. Zero seconds clears a window. |
| `e`, then `x` in events | Toggle the events view. In that view, hide events through the current cursor locally. |

Use `:follow` to pause or resume scrolling. Press End in the log
table to see the last row and resume following. For a preview before
changing the daemon's logging level, edit `loglevel` in Config.

## Services

| On Services (`v`) | Action |
|---|---|
| `[`, `]` | Previous or next group of configured tunnels |
| `s` or `S`, `x` or `X` | Review starting or stopping a controllable tunnel. Stopping closes its connections. |
| `b`, `B` | Mark one controllable service or clear the group |
| `+`, `-`, `R` | Review starting, stopping or restarting a marked group |
| `m`, `d` | Create or edit a managed service by name, or review retiring one |
| `k` or `K` | Request a runtime state for `sam`, `bob`, `i2cp` or `i2pcontrol` |
| `H` | Preview tunnel configuration changes |
| `P` | Open tunnel pools. Use brackets to page, `r` to refresh, Enter to edit an eligible row and Esc to close. |
| `p`, `o` | Show a public service address and identity art, or check an offline signature |
| `c` | Inspect listener certificates or backend TLS status. Where offered, `r` previews listener certificate renewal. |
| `u`, `U` | Review the HTTP User-Agent profile on the selected HTTP proxy or the main proxy |
| `g`, `G` | Review HTTP gzip on the selected service or main proxy |

Use Up and Down to review a service group. At the final entry on a
review page, `a` opens a confirmation in the development console. Check
every name, endpoint and state with Page Down, then confirm or cancel.
Check the results before continuing. Esc in the confirmation returns
to the list. Esc in the list clears the group. It cannot undo completed
pages. See [tunnels](../tunnels.md) and [services](../services.md)
for configuration requirements.

## Destinations and Config

| On Destinations (`8`) | Action |
|---|---|
| `\ /` | Search books by prefix. Tab changes the source in the prompt. |
| `a` or `A`, `d` or `D` | Add a name and full destination or remove a name |
| `b` or `B`, `u` or `U` | Block or unblock a name or wildcard for subscription updates |
| `s` or `S`, `x` or `X` | Add or remove a subscription URL |
| `p`, `j`, `c` or `C` | Review pending changes, alternatives for a name or conflicts |
| `I`, `E` | Preview a local hosts file import or a public export. Check the source, scope and filename. |

In Config (`9`), press Enter, `e` or `E` to edit a live setting.
Follow the [review procedure](navigation.md#review-a-live-router-setting).
`F2` changes the console's own preferences.

## Torrents

| On the transfer list (`4`) | Action |
|---|---|
| `[`, `]` | Change torrent service |
| `,`, `.` | Previous or next page |
| `\ /`, `c` or `C` | Filter across pages by name or hash, or clear that filter and transfer marks |
| `s`, `S` | Change sort column or reverse direction |
| `a`, `A` | Add a magnet or v1 hash, or supply a local metainfo path readable by the daemon |
| `n`, `N`, `K` | Create a torrent, use advanced creation options or cancel creation |
| `t`, `T` | Add or remove a tracker on a paused public torrent with metadata |
| `p` or `P`, `R`, `V` | Pause or resume, reannounce, or recheck a paused complete transfer |
| `m`, `M` | Toggle one transfer mark or clear all transfer marks |
| `+`, `-` | Review starting or stopping up to 16 marked transfers |
| `x` or `X`, `z` or `Z`, `Ctrl-r` | Immediately request starting, stopping or reannouncing the entire session |
| `d`, `D` | Remove the transfer and keep its files, or delete its data too |
| `Ctrl-x`, `Ctrl-d` | Remove all transfers in this service and keep files, or delete their data too |

**Session actions cover every page.** Inspect the service name first.
Clear both local and service filters and marks before a session action.
If you intended to act on a subset, use the marked group instead.
Check the session, transfer ID and full infohash before removing a
single transfer. Deleting data requires typing `YES`. Scroll group results with Up and
Down, then close with Enter or Esc.

From the list or transfer details, `w` requests an I2P metainfo fetch
or reviews a ready fetch, `W` cancels it, `u` opens the inbox, `k` opens
the tracker catalog, `L` opens session limits and `B` reviews idle policy.

Press Enter on a transfer and switch tabs with Left or Right.
Use `[` and `]` to page through a collection. Press `q` to return.

| In transfer details | Action |
|---|---|
| `I`, `J`, `Y` | Review sequential download, local history or clearing enabled history |
| `g` | Review available I2P web seeds on a public transfer |
| `e`, `E` | Edit the metainfo comment or created-by field while paused |
| Files, `f` or Enter | Edit file priority. Use Space to mark files for a group edit. |
| Trackers, `t`, `M` | Edit a public tracker slot or preview a magnet with selected eligible sources |
| Comments, `c`, `C`, `j` | Set exchange on or off, add a comment or edit your rating |
| Comments, `o`, `O`, `H`, `U` | Toggle text or rating display, or hide or restore a local comment by ID |

See [using torrents](../torrents.md) and the [torrent console](../../torrent/tui.md)
for input formats, privacy restrictions and file priorities.
