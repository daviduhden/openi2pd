<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Themes and layout

Try `:theme light` or `:theme dark` while viewing familiar data.
Check a selected row, the status line and any warning text. Use
`:theme` without a name to open the chooser, or press `F2` and select
**Color theme**. Save with `:write`. To try one setting at launch, use
`i2pd-tui --theme contrast`.

| Theme | What changes |
|---|---|
| `auto` | Selects light or dark colors using the terminal background hint. The fallback is dark with explicit colors. |
| `dark` | Uses the dark palette with an explicit background |
| `light` | Uses the light palette with an explicit background |
| `contrast` | Emphasizes light and dark contrast, bold text and reverse video, avoiding dim text |
| `mono` | Uses terminal attributes such as bold, underline and reverse video without color pairs |
| `terminal` | Uses the terminal's default colors and basic eight-color roles where supported |
| `compact` | Uses automatic colors and suppresses the navigation rail even on wide screens |

A nonempty `NO_COLOR` environment variable disables color regardless
of the theme. The automatic choice uses the final background index in
a valid `COLORFGBG` hint. For example, `15;0` indicates a dark background.
Without a useful hint, set a specific theme. Exact hues and emphasis
depend on the [terminal](terminal-compatibility.md).

On Unix, ncursesw can use direct color, 256, 16 or 8 colors or
monochrome. The console chooses according to the terminal description
and available color pairs. Windows assumes a 256-color palette once
virtual terminal output is available. If a host displays indistinct
colors, try `:theme mono` and check the [text cues](accessibility.md#text-cues).

## Fit the available space

The view list appears on the left when the window is at least 100
columns by 16 rows and space is available. It uses longer labels at
120 columns. Use `--compact` or `:set compact` to hide it while keeping
your chosen color theme. To bring it back, choose a theme other than
`compact`, set `:set nocompact` and expand the window. A maximized
panel or an open form may also hide the list.

Use `:set noborders` for fewer separators, `:split` to request Details
below, `:vsplit` for the right side and `:zoom` to expand the focused
panel. The console uses the available space to choose the final
arrangement. On a narrow, short display it can show just one panel
at a time. Use `F6` to switch focus and `:close` to restore one table.

## Dashboard groups

The Status table includes network and warning information plus optional
groups. Use `i2pd-tui --dashboard=RBT` to show router, bandwidth and
tunnel groups in that order. From Status use `:arrange` or default
`D` and replace the existing order. In the default editor, Delete
clears the field before you type. Press Enter to apply the arrangement
and use `:write` to save it.

| Letter | Group |
|---|---|
| `R` | Router identity, version, uptime and capabilities |
| `B` | Bandwidth, totals, transit traffic, limit and charts |
| `P` | Peer and connection counts, routers, floodfills, LeaseSets and reseeding |
| `T` | Tunnel counts, transit policy, build success and queues |
| `L` | Log level, drops and available storage or logging worker indicators |
| `C` | Local clock |

Use each uppercase letter at most once. Omit a group to hide it.
Enter `0` to restore `RBPTLC`. An empty or invalid order is rejected.
These choices affect display only.

With the bandwidth group visible and sufficient height, use `:interval`
or default `G` on Status to cycle available traffic and delay charts.
Check the interval and units before comparing values. Longer periods
depend on the router's [traffic archive](../../tui-ipc.md#long-term-traffic-charts).
Use `:set nomotion` to hide the default live chart. Other selected
intervals can still appear and the table continues to refresh.
