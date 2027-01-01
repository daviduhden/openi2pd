<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: README.

Documents project documentation.

-->

# OpenI2Pd packaging artwork

These files are derived from the canonical masters in `assets/branding/` and
must not be edited by hand. `open-i2pd-icon.svg` remains the byte-identical
legacy alias of `assets/branding/symbol.svg`; its accessible title uses
`OpenI2Pd` while all vector path geometry and technical filenames stay
unchanged.

| File | Source | Installed by CMake | Purpose |
|---|---|---|---|
| `open-i2pd-icon.svg` | `assets/branding/symbol.svg` | No | Legacy packaging filename kept for older recipes; not installed |
| `openi2pd-256.png` | `assets/branding/symbol.svg` | Yes, as `share/icons/hicolor/256x256/apps/openi2pd.png` | 256×256 hicolor raster fallback icon |

The canonical `assets/branding/symbol.svg` master is the scalable source:
CMake installs it directly as
`${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps/openi2pd.svg` for the
Tui component. `contrib/artwork/openi2pd-256.png` is the raster fallback
installed as `openi2pd.png`, and `contrib/artwork/open-i2pd-icon.svg` is a
byte-identical legacy filename kept for older packaging recipes and is
not installed by CMake. The desktop launcher and AppStream metadata use
the stock icon name `openi2pd` as a technical identifier; visible labels use
the official display name `OpenI2Pd`.

Regenerate with:

```sh
rsvg-convert -w 256 -h 256 assets/branding/symbol.svg \
  -o contrib/artwork/openi2pd-256.png
cp assets/branding/symbol.svg contrib/artwork/open-i2pd-icon.svg
```

The Windows icon `Win32/openi2pd.ico` is generated from the same symbol at
16, 24, 32, 48, 64, 128 and 256 pixels without a broad temporary glob:

```sh
icon_tmp=$(mktemp -d "${TMPDIR:-/tmp}/openi2pd-ico.XXXXXX")
trap 'rm -rf "$icon_tmp"' EXIT
for s in 16 24 32 48 64 128 256; do
  rsvg-convert -w "$s" -h "$s" assets/branding/symbol.svg \
    -o "$icon_tmp/openi2pd-$s.png"
done
magick \
  "$icon_tmp/openi2pd-16.png" \
  "$icon_tmp/openi2pd-24.png" \
  "$icon_tmp/openi2pd-32.png" \
  "$icon_tmp/openi2pd-48.png" \
  "$icon_tmp/openi2pd-64.png" \
  "$icon_tmp/openi2pd-128.png" \
  "$icon_tmp/openi2pd-256.png" \
  Win32/openi2pd.ico
```

`assets/branding/colors.md` is the color source of truth. The original
supplied reference `assets/branding/logo-original.png` is never modified.
