<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd design token and mapping checklist.
-->
# Design token and mapping checklist

Use with `SKILL.md`. `assets/branding/colors.md` is the numeric source;
`docs/design/DESIGN-SYSTEM.md` is the role and scale specification.

## Core and semantic roles

- Core accents: teal `#00B2B4`, blue `#078DE4`, navy `#162737`, white
  `#FFFFFF`. Teal/blue are not normal text on white.
- Light/dark roles: primary/on-primary/primary-container,
  secondary/on-secondary/secondary-container, tertiary roles, background,
  surface, on-background/on-surface, surface-variant/on-surface-variant,
  outline/outline-variant, selected, focus, disabled, error/warning/success,
  surface containers, launcher background and chart roles.
- Contrast target: WCAG 2.2 AA (4.5:1 normal text, 3:1 large text, UI,
  meaningful graphics and focus). Record calculated pairs; never invent a
  ratio.

## Scales

| Class | Reference |
|---|---|
| Spacing | token scale 0, 4, 8, 12, 16, 20, 24, 32, 40, 48, 64 logical px/dp; whole terminal cells |
| Radii | 0/4, 8, 12, 16, 24, pill (9999), circle (50%) |
| Borders | 1 px hairline/default; 2 px strong/focus; solid default/focus, dashed disabled |
| Elevation | 0 flat docs/TUI; levels 1–4 card/dropdown/dialog/toast via tonal/native shadow; never on brand mark |
| Motion | instant 0, fast 100, standard 200, emphasized 300, slow 500 ms; standard/decelerate/accelerate cubic-beziers; reduced motion disables non-essential transitions |
| Type roles | display 32/700, headline 26/600, title 20/600, body 15/400, label 13/600, caption 12/400, mono 13/400 px |
| Icon grid | 24×24 viewBox, 2 px stroke round caps/joins, sizes 16/20/24/32/48/64 px |
| App icons | 64×64 viewBox; derivative sizes 24/32/48/64/128/256/512 px |
| Touch target | 48 dp Android; 24 CSS px minimum pointer target; focus ring 2 px offset 2 px |

## Platform mappings

| Consumer | Mapping source | Static check target |
|---|---|---|
| Docs CSS | `docs/stylesheets/brand.css` `--oi-*` variables, light/dark media query | Every `--oi-*: #hex` must exist in `colors.md`; no external fonts/scripts |
| Android | `values/colors.xml`, `values-night/colors.xml`, theme attrs and vector tints | Palette literals and vector fills must be canonical |
| TUI | `tui/Theme.h` semantic roles | No raw `COLOR_*` in views; `FromHex(0x...)` values canonical |
| HTTP info page | `libi2pd_client/HTTPProxy.cpp` | Inline color literals canonical |
| Packaging/Windows | Desktop entry, `contrib/artwork/`, `Win32/openi2pd.ico`, installer labels | Frozen identities, ico sizes, localized shortcut strings |

## Pending manual checks

- Docs light/dark contrast, navy sidebar logo/plate, focus ring.
- Android system/light/dark/OLED/high-contrast/dynamic color, large font,
  RTL and TalkBack labels.
- TUI auto/dark/light/contrast/mono/terminal/compact, `NO_COLOR`,
  8/16/256/truecolor, monochrome text cues and resize.
- Packaging desktop/link icons and Windows shell/installer shortcuts.
