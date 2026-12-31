<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd iconography checklist.
-->
# Iconography checklist

Use with `SKILL.md`. The normative reference is
`docs/design/ICONOGRAPHY.md`.

## Families

| Family | Files | Grid/notes |
|---|---|---|
| Symbol/lockups | `symbol*.svg`, `logo-*.svg`, `wordmark.svg` | Brand identity; not action icons |
| Small/distribution | `icon-small.svg` (64×64 compact symbol), `icon-distribution.svg` | Small identity and package/store inputs |
| App family | `icons/app/openi2pd-{router,tui,cli,torrents,mail,irc}.svg` | 64×64 shared navy plate; optional badges additive |
| Scalable UI | `icons/scalable/*.svg` | 24×24 viewBox, 2-unit margin, consistent stroke/fill |
| Monochrome | `icons/monochrome/*.svg` | Tintable single-ink/status shapes |
| Platform derivatives | `Win32/openi2pd.ico`, `contrib/artwork/*`, docs favicon, Android vectors | Generated from canonical masters |

## Required checks

- `<svg>` has `viewBox` and path/shape geometry; no `<image>`, `data:image`,
  `<text>`, `@font-face`, `font-family`, `<script>` or remote `xlink:href`.
- Brand fills use canonical palette values; monochrome uses approved tint or
  currentColor strategy; no gradients/shadows/glows.
- Sizes: 16/20/24/32/48 px action use; 48 dp Android touch target; 24 CSS px
  minimum pointer target; ICO 16/24/32/48/64/128/256 px; favicon 16/32/48/64.
- Platform mapping: Android adaptive safe zone/monochrome layer/notification/
  tile/shortcuts/toolbar/About; Windows shell/installer/shortcuts; Linux
  hicolor and desktop `Icon=openi2pd`; MkDocs light sidebar logo/contrast;
  TUI text roles, no bitmap; FreeDOS ASCII-only.
- Accessibility: localized accessible names all four locales; decorative
  icons marked decorative; 3:1 meaningful icon/focus contrast; no color-only
  state; large text/font scaling; RTL/long translations.
- Status icons pair with text/shape cues: connected/success, disconnected/
  error, warning/degraded, tunnel/network, download/upload, verified/
  encrypted/unverified, focus/selection, disabled.
- Optional mail/IRC badges: additive, shared palette, no unpublished release
  claim, executable names remain `i2pd-mail`/`i2pd-irc`.
