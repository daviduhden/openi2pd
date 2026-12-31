<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: REBRANDING.

Documents project documentation.

-->

# openi2pd identity and inherited-brand audit

Project identity used for this fork: **openi2pd**. The official geometric
node/tunnel mark and palette are defined in `assets/branding/`; technical
identifiers remain unchanged for compatibility and provenance.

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
| Visual identity | i2pd/PurpleI2P app icon, docs logo, favicon, screenshots | **Replaced with the supplied openi2pd mark** |
| Service description | `C++ daemon ...` | **Renamed** to `openi2pd router`; the temporary `open-i2pd.service` alias was removed because no packaged upgrade path owned it |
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
- App label and visible identity use `openi2pd`; the in-app UI ships en/es/ru/zh-CN. Fastlane metadata mirrors the same four locales (`en-US`, `es-ES`, `ru-RU`, `zh-CN`); translations stay subject to editorial review before store publication.
- App-specific data directory `i2pd` → `open-i2pd`.
- The native interface uses app-specific storage and selected document grants.
- Official openi2pd symbol, adaptive icon and splash resources are generated
  from `assets/branding/`; old placeholder and pre-API-29 launcher artwork was
  removed.
- Use the existing signing identity for updates. Changing the application ID
  creates a separate installation. Back up accessible data before removing
  any previous application. Do not assume another app can read its files.

### Desktop/daemon/TUI/tools

- Visible TUI, Windows metadata, `--version` output, Windows error titles, the
  UPnP forwarding display name and the HTTP proxy information page use
  `openi2pd`; the `i2pd` executable and technical identifiers remain unchanged.
- Systemd unit description updated while the historical `i2pd.service`
  filename remains for package upgrades. A temporary `open-i2pd.service`
  alias was later removed because no package installed or migrated it.
- AppArmor/OpenRC/Upstart/Dinit descriptions updated where they contained
  product branding; paths to the `i2pd` binary remain technical.
- Official symbol/icon resources are generated from `assets/branding/`; Windows
  ICO, desktop icon and documentation favicon/logo replaced.
- Tool executable names (`routerinfo`, `keygen`, etc.) remain; they are CLI
  interfaces, not i2pd branding.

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
   `openi2pd router` description; no `open-i2pd.service` alias is installed.

## 5. Check distribution assets

Compare derived icons and the documentation mirror against the
[branding sources](branding/assets.md). Review launcher masks, splash
screens, Start menu shortcuts and notification icons on their target
platforms. A file dimension check cannot establish visual quality.

## Legacy `open-i2pd` spelling

`open-i2pd` appears only in frozen technical identifiers: the syslog identity,
the Android data-directory name and log tag, the retained Windows installer
directory and setup artifact naming (`Open I2Pd`, `setup_open-i2pd_v...`), and
the legacy packaging artwork filename. They are not the product name and must
not be used in new user-facing text, logos or package descriptions. Renaming
the data directory or installer identity requires a migration and is not part
of a documentation change.
