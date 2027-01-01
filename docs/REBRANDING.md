<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: REBRANDING.

Documents project documentation.

-->

# OpenI2Pd identity and inherited-brand audit

The official product display name used for this fork is **OpenI2Pd**
(`O-p-e-n-I-2-P-d`; capital `O`, lowercase `pen`, capital `I`, digit `2`,
capital `P`, lowercase `d`; no space or hyphen). Use exact `OpenI2Pd` in
current human-readable prose, UI, documentation, desktop/Windows/Store
metadata and live terminal text. The official geometric node/tunnel mark and
palette are defined in `assets/branding/`; technical identifiers remain
unchanged for compatibility and provenance. The supplied canonical vector
wordmark/logo artwork (including its lowercase path letterforms) and
`logo-original.png` retain their existing geometry and bytes in this
maintenance release; do not retype or redesign them. Historical records,
release notes, changelogs and prior audit text keep their original spelling.

This audit separates brand identity from technical identifiers required for
protocol interoperability, binary compatibility, persisted data and legal
provenance.

## 1. Inventory and classification

| Category | Examples | Decision |
|---|---|---|
| Copyright / license | Holders consolidated in `LICENSE`, `NOTICE`, `debian/copyright` and provenance; project documentation uses BSD-3-Clause | **Preserved** for derived material; source files use the short `LICENSE` reference |
| Upstream provenance | GitHub URLs, i2pd-docs/tools commit pins, upstream manual links | **Preserved** (traceability/sync) |
| I2P protocol identifiers | `i2p`, NTCP2, SSU2, netDb, LeaseSet, router hashes, crypto type names | **Unchanged** (wire compatibility) |
| C++/ABI identifiers | `libi2pd`, `libi2pdclient`, `i2p::...` namespaces, installed headers | **Retained** for ABI/source compatibility |
| Executable | `i2pd` | Service definitions, monitoring and scripts use this command. |
| Config/data paths | `i2pd.conf`, `~/.i2pd`, `/var/lib/i2pd`, `i2pd.log`, `i2pd-tui.sock` | Keep existing state accessible across upgrades. |
| Android application identity | `dev.uhden.i2pd` | The Java and AIDL namespace is `dev.uhden.i2pd.router`. |
| Visual identity | i2pd/PurpleI2P app icon, docs logo, favicon, current fork-owned screenshots and brand assets | **Replaced with the supplied OpenI2Pd mark for fork-owned assets; inherited upstream tutorial media is retained where documented below and is not presented as current OpenI2Pd UI** |
| Service description | `C++ daemon ...` | **Renamed** to `OpenI2Pd router`; the temporary `open-i2pd.service` alias was removed because no packaged upgrade path owned it |
| Marketing/support links | Personal PPA/COPR/F-Droid/donation links | **Removed**; distribution/source links retained |
| Upstream release links | Release artifacts of PurpleI2P | **Replaced** by fork/source guidance where user-facing |

## 2. Applied changes

### Android

- Java and AIDL use `dev.uhden.i2pd.router`. The installation ID
  remains `dev.uhden.i2pd`. Keep previously issued Intent actions and
  extra keys stable across the source package change.
- Java package directory and all imports/manifest entries updated.
- JNI header and exported function symbols updated to
  `Java_dev_uhden_i2pd_router_I2PD_1JNI_*`.
- App label and visible identity use `OpenI2Pd`; the in-app UI ships en/es/ru/zh-CN. Fastlane metadata mirrors the same four locales (`en-US`, `es-ES`, `ru-RU`, `zh-CN`) and uses `OpenI2Pd` as the visible title; translations stay subject to editorial review before store publication.
- App-specific data directory `i2pd` → `open-i2pd` remains a frozen technical path; the application ID remains `dev.uhden.i2pd`.
- The native interface uses app-specific storage and selected document grants.
- Official OpenI2Pd symbol, adaptive icon and splash resources are generated
  from `assets/branding/`; old placeholder and pre-API-29 launcher artwork was
  removed. Existing `OpenI2Pd` Android style/theme resource identifiers remain unchanged.
- Use the existing signing identity for updates. Changing the application ID
  creates a separate installation. Back up accessible data before removing
  any previous application. Do not assume another app can read its files.

### Desktop/daemon/TUI/tools

- Visible TUI, man/CLI/About live text, desktop `Name`/`Comment` labels,
  Windows installer labels/hints and PE metadata, `--version` output, Windows
  error titles, the UPnP forwarding display name and the HTTP proxy
  information page use `OpenI2Pd`; the `i2pd`/`i2pd-tui` executables,
  `openi2pd` icon/desktop IDs, `Open I2Pd` installer directory,
  `setup_open-i2pd_v...` artifact prefix and other technical identifiers
  remain unchanged.
- Systemd unit description uses `OpenI2Pd router` while the historical
  `i2pd.service` filename remains for package upgrades. A temporary
  `open-i2pd.service` alias was later removed because no package installed or
  migrated it.
- AppArmor/OpenRC/Upstart/Dinit descriptions updated where they contained
  product branding to use `OpenI2Pd`; paths to the `i2pd` binary remain
  technical.
- Official symbol/icon resources are generated from `assets/branding/`; Windows
  ICO, desktop icon and documentation favicon/logo replaced. The expanded
  identity pack adds explicit light/dark/monochrome/high-contrast variants,
  icon families, palette/design-token exports, GitHub banner/social-preview
  sources and optional terminal text marks (visible text uses `OpenI2Pd`);
  their documentation mirror lives under `docs/assets/branding/`. The
  supplied vector wordmark/logo geometry and `logo-original.png` bytes remain
  unchanged; only live text, localized labels and SVG accessible titles use
  the `OpenI2Pd` display name.
- Tool executable names (`routerinfo`, `keygen`, etc.) remain; they are CLI
  interfaces, not i2pd branding.

### Inherited tutorial media and screenshots

Not all historical screenshots were replaced. The fork inherits upstream
tutorial media files under `docs/tutorials/media/` and leaves those upstream
files untouched for provenance:

- `docs/tutorials/media/xmpp-2.png` is an old i2pd web-console screenshot with
  legacy PurpleI2P/i2pd branding. It is no longer embedded in
  [`docs/tutorials/xmpp.md`](tutorials/xmpp.md); the tutorial now describes
  obtaining the destination address in text (`keyinfo -d prosody.dat` or the
  `i2pd-tui` Destinations (Address book) view). The deleted HTTP admin console
  must not be presented as a current OpenI2Pd interface.
- `docs/tutorials/media/http-1.png` and the remaining `xmpp-3.png` through
  `xmpp-5.png` files are inherited upstream tutorial figures (browser or
  client configuration screens). `xmpp-3.png` also contains generic example
  account/domain labels from upstream (including an `admin` example name and a
  sample b32 domain) and must not be read as OpenI2Pd defaults or credentials.
  They are retained as upstream media, not as OpenI2Pd product screenshots,
  and must be replaced only with sanitized, current material when an approved
  update supplies it.
- Do not invent replacement screenshots, embed credentials, identities, local
  paths or private data, or silently rewrite upstream files. New screenshots
  of OpenI2Pd must use the official visual identity and follow the
  [brand guidelines](design/BRAND-GUIDELINES.md).

## New brand provenance decisions

- The supplied reference `assets/branding/logo-original.png` remains
  byte-unchanged; its C2PA/generative-origin metadata is disclosed and the
  pinned SHA-256 is preserved in `docs/branding/assets.md`. No exclusive
  human-authorship claim is made for that supplied raster.
- The canonical SVG masters are normalized/reconstructed vector geometry from
  that reference. They are not upstream i2pd artwork and are distributed
  under the project's BSD-3-Clause terms unless a separate written license is
  provided; `LICENSE`, `NOTICE` and third-party notices remain authoritative.
  The supplied wordmark/logo path geometry retains its existing lowercase
  letterforms; the `OpenI2Pd` display name is applied to live text, visible
  labels and SVG accessible titles without redesigning or retyping that art.
- `assets/branding/colors.md` remains the numeric palette source, with
  `colors/palette.json`, `colors/palette.css` and `design-tokens.json` as
  machine-readable exports. The `docs/assets/branding/` tree is a
  byte-identical documentation mirror, synchronized with
  `tools/scripts/sync-branding-assets.sh` in authorized environments.
- The expanded identity pack documents explicit light/dark/monochrome,
  high-contrast, dynamic/OLED, Android Material 3 Expressive, TUI/terminal
  fallback (including `NO_COLOR` and 8/16/256/truecolor), optional application,
  packaging, screenshot and social-preview rules in `docs/design/` and
  `docs/branding/`.
- ReactOS and FreeDOS remain non-validated experimental boundaries with no
  brand release artwork; a future FreeDOS client is ASCII-only with no
  validated visual adaptation.

## 3. External services

- Removed: personal PPA/COPR/F-Droid installation instructions, donation/XMR
  address, upstream team list, personal author links.
- Retained: I2P reseed URLs, certificates, address-book subscriptions, I2P
  specification/spec URLs and upstream project provenance. These are
  connectivity/technical or legal references, not fork branding.
- No reseed endpoint was replaced with an invented one.

## 4. Incompatible changes

1. Android application ID change: no in-place upgrade from the upstream
   package. A new installation is required unless a migration build is
   provided.
2. Android package/namespace change: external intents or automation that
   targeted `org.purplei2p.i2pd` components will not resolve.
3. Android app-specific data path changes to `open-i2pd`; old data is not read
   automatically.
4. The systemd unit keeps the `i2pd.service` filename and updated
   `OpenI2Pd router` description; no `open-i2pd.service` alias is installed.

## 5. Check distribution assets

Compare derived icons and the documentation mirror against the
[branding sources](branding/assets.md), the
[brand guidelines](design/BRAND-GUIDELINES.md) and
[iconography](design/ICONOGRAPHY.md). Review launcher masks, splash screens,
Start menu shortcuts, notification/tile icons, documentation logo contrast on
the navy sidebar, theme/OLED/high-contrast variants, terminal monochrome and
limited-color modes, store metadata and social-preview crops on their target
platforms. A file dimension check cannot establish visual quality, runtime
rendering or store acceptance.

## Legacy `open-i2pd` spelling

`open-i2pd` appears only in frozen technical identifiers: the syslog identity,
the Android data-directory name and log tag, the retained Windows installer
directory and setup artifact naming (`Open I2Pd`, `setup_open-i2pd_v...`), and
the legacy packaging artwork filename. They are not the product name and must
not be used in new user-facing text, logos or package descriptions. Renaming
the data directory or installer identity requires a migration and is not part
of a documentation change.

Lowercase `openi2pd` likewise remains a frozen technical identifier for
executables, package/artifact/workflow names, filenames, paths, URLs, icon and
desktop IDs and palette/token keys, while existing technical identifiers such
as `PROJECT_NAME=OpenI2Pd`, `OpenI2PdAndroid`, `ThemeOverlay.OpenI2Pd.*` and
`Widget.OpenI2Pd.*` retain their spelling. None of these overrides the current
`OpenI2Pd` display-name rule for human-readable text. Historical prose,
release notes, changelogs, prior tags/artifacts and audit/provenance records
keep their original spelling and are not rewritten by this policy.
