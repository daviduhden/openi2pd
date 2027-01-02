<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/WINDOWS.

Documents the Windows ZIP and Inno Setup packaging contract, compiled
HTML Help provenance, runtime DLL/license staging, %APPDATA% preservation,
upgrade/uninstall checklist and pending validation.
-->

# Windows packaging contract

**Source review only.** Build and runtime tests are pending for this
revision. Windows packaging combines a CMake/Ninja build, the runtime
staging helper
[`build/windows-runtime.sh`](https://github.com/daviduhden/openi2pd/blob/main/build/windows-runtime.sh), the
manual release helper [`build/build_mingw.cmd`](https://github.com/daviduhden/openi2pd/blob/main/build/build_mingw.cmd),
the compiled HTML Help target under
[`build/windows-manual/`](https://github.com/daviduhden/openi2pd/blob/main/build/windows-manual/CMakeLists.txt)
and the Inno Setup script [`build/win_installer.iss`](https://github.com/daviduhden/openi2pd/blob/main/build/win_installer.iss).
The 4.3.1 Windows ZIP and the
[Windows build record](../releases/4.3.1.md#release-evidence) are the current
release evidence; automated MSVC/MSYS2 build and manual/install checks passed
on `ee73c813d`, while the historical 4.3.0 record remains in the
[4.3.0 release evidence](../releases/4.3.0.md#release-evidence). Manual
PE-resource inspection, installer, upgrade/uninstall, service-start and
AppContainer runtime checks remain pending and are not claimed.

## Architecture and toolchain

- Maintained release target: Windows 10 or newer, `x86_64` (64-bit).
  The source and helper still contain an `x86` build path, but x86 is
  not a maintained release artifact unless a manual lane builds and
  verifies it.
- The maintained build entry point is CMake with Ninja and C++23:
  MSVC 19.35+ or MSYS2/Clang64 (the manual workflow lane). CMake
  installs `i2pd.exe`, `i2pd-tui.exe`, the native tools and `i2pdctl`
  into the runtime `bin` directory when `I2PD_BUILD_TOOLS=ON`.
- `i2pd-tui.exe` is the Windows console/TUI client over a local named
  pipe. It is not a service and does not require ncurses, a network
  port or the router's Win32 service host.
- The release ZIP/installer is produced by the manual
  `build_mingw.cmd` path. It builds the compiled manual once, builds
  the native 32-bit and 64-bit trees, stages runtime DLLs and licences,
  creates per-architecture ZIPs and compiles the Inno Setup installer.
  It refuses existing outputs, does not delete or pull the worktree and
  verifies its final `SHA256SUMS`. Use a clean staging directory.

Windows packaging does not include a browser console or web assets.
The runtime starts `i2pd.exe` directly or under the Windows service
adapter; no installer service registration or automatic start is part
of the current installer contract, and service behavior under a
different account remains a separate validation item. Optional native
`i2pd-mail.exe`/`i2pd-irc.exe` clients can be built from source with
`I2PD_BUILD_MAIL=ON`/`I2PD_BUILD_IRC=ON`; they are statically reviewed and
are not yet staged by this helper or installer (their provider DLLs,
licences and payload require a separate packaging validation). The installer
source registers conditional Start menu entries for those executables when
present. See
[Building on Windows](../devs/building/windows.md) and
[TUI on Windows](../TUI-WINDOWS.md).

## Start menu and desktop languages

The installer keeps the same Start menu filenames across languages
and translates their descriptions. An upgrade can update an existing
shortcut even if the installer language changes.

| Shortcut | Purpose |
|---|---|
| **OpenI2Pd** | Start the router with the current user's configuration. |
| **OpenI2Pd TUI** | Connect to the running router through the user's local named pipe. |
| **OpenI2Pd Mail** | Open `i2pd-mail.exe` when the optional client is installed. |
| **OpenI2Pd IRC** | Open `i2pd-irc.exe` when the optional client is installed. |
| **OpenI2Pd Manual** | Open the installed English manual in Windows HTML Help. |
| **Readme** | Open the installed project overview. |

The TUI, Mail and IRC entries use `createonlyiffileexists`, so an optional
client shortcut appears only when its executable is present. For a service or
a custom data directory, launch `i2pd-tui.exe` from a terminal with the
[matching endpoint options](../TUI-WINDOWS.md). The shortcut supplies no
options and grants no extra pipe access.

When a Windows resource compiler is available, the build attaches English
(United States) `VERSIONINFO` resources derived from `libi2pd/version.h`
through `Win32/Resource.rc2` for the router and `Win32/ResourceTui.rc2`,
`Win32/ResourceMail.rc2` and `Win32/ResourceIrc.rc2` for `i2pd-tui.exe`,
`i2pd-mail.exe` and `i2pd-irc.exe`. All currently embed the interim
`Win32/openi2pd.ico`
derived from `assets/branding/symbol.svg`. Distinct per-application
`Win32/openi2pd-{tui,mail,irc}.ico` files are pending generation from the
canonical application SVGs under `assets/branding/icons/app/` in authorized
tooling; when a distinct file exists, the matching `I2PD_APP_ICON_*` macro
selects it in the resource script and the installer installs and prefers it.
Until then, each client's shortcut falls back to the `i2pd.exe` icon (the
router and Setup keep using `Win32/openi2pd.ico`). The visible product name is
`OpenI2Pd` while the installer directory `Open I2Pd`, AppID and
`setup_open-i2pd_v...` artifact prefix remain frozen upgrade identities.
Follow the
[brand guidelines](../design/BRAND-GUIDELINES.md) and
[iconography](../design/ICONOGRAPHY.md#platform-mapping) when revising
installer or desktop artwork.

On a fresh installation, Setup checks the Windows display language and
[falls back to English](https://jrsoftware.org/inno-setup/documentation/topic_languagessection.htm)
when no translation matches. Traditional Chinese does not select
Simplified Chinese. On upgrades, the
[previous installer language](https://jrsoftware.org/inno-setup/documentation/topic_setup_usepreviouslanguage.htm)
can be selected by default.
The script uses [UTF-8 without a byte order mark](https://jrsoftware.org/files/is6-whatsnew.htm).
Inno Setup 6.3 and newer include each additional language whose
message file exists in the compiler's `Languages` directory. Earlier
6.x compilers build an English installer. Check the compiler selected
by `ISCC` and record the versions and provenance of its
[language files](https://jrsoftware.org/inno-setup/translations).
The helper does not download them.

| Language | Setup identifier | Compiler message file |
|---|---|---|
| English | `en` | `Default.isl` |
| Spanish | `es` | `Languages\Spanish.isl` |
| Russian | `ru` | `Languages\Russian.isl` |
| Simplified Chinese | `zhHans` | `Languages\ChineseSimplified.isl` |

The installer language controls Setup and the shortcut descriptions,
including the Mail and IRC hints when those optional executables are present.
The desktop router uses its `lang` setting for the notification area,
status window and prompts. The router preserves the caller's console
code pages. Windows supplies standard dialog button labels. The
terminal client has its own
[language preferences](../user-guide/tui/customization.md).

The desktop router sends a generic error notification without diagnostic
details. Delivery requires a running desktop message loop and Windows
can suppress the notification. A startup failure may occur before the
window can display anything. Check the local log privately.
The Windows service (`i2pdService`) starts without the desktop window,
tray icon or notification callback. The installer does not register it.

Choose **Shut down gracefully** to stop accepting new transit tunnels
and wait for existing ones to drain. The desktop checks once a second
and requests shutdown after ten minutes even if tunnels remain.
**Cancel graceful shutdown** restores the transit setting in effect
when the countdown started. **Exit now** skips this wait.

Windows logoff or shutdown first sends the session query, which the desktop
router allows. A committed session end requests an immediate stop, closes the
owner window and relies on the entry point's single ordered daemon stop to
drain and flush state once; a canceled query or duplicate notification does
not trigger another close. The `DesktopSessionEnd` contract is covered
statically by `test-win32-shutdown-deadline`; desktop logoff/shutdown runtime
validation remains pending.

## Compiled manual (`openi2pd.chm`) requirement

`openi2pd.chm` is a required distribution input, not optional
documentation. The standalone target:

```powershell
cmake -S build/windows-manual -B build-output/manual-build -G Ninja
cmake --build build-output/manual-build --target windows-manual
```

generates `windows-manual/openi2pd.chm` from the canonical `man/`
source inventory and the product version in `libi2pd/version.h`. It
uses CMake, Perl, mandoc, Microsoft HTML Help Workshop (`hhc.exe`) and
7-Zip; the builder obtains the version from the header and verifies the
complete manual inventory, including aliases and cross-references. The
manual Windows workflow provisions mandoc from Cygwin's signed package
repository, verifies the pinned Workshop archive digest before
extracting the compiler files, checks the compiled archive entry count,
and verifies the installed `Documentation` component copy matches the
compiled CHM by digest. Review the workflow's evidence and
`runtime-licenses/PACKAGES`; do not substitute a locally built or
unverified CHM.

`build_mingw.cmd` generates the CHM before staging and passes its
absolute path as `/dI2Pd_Manual` to `ISCC.exe`. `win_installer.iss`
fails to compile unless `I2Pd_Manual`, `I2Pd_TextVer` and `I2Pd_Ver`
are all defined. Inno Setup installs the CHM next to `i2pd.exe` and
adds the Start menu **OpenI2Pd Manual** shortcut; uninstall removes
the installed manual and shortcut. The CHM can contain compiler
metadata, so identical topic inputs do not by themselves prove
byte-identical CHM files. See
[Windows HTML Help](../build-system.md#windows-html-help) for the
source topic rules and Windows 10/11 walkthrough.

## Runtime DLLs, licenses and absence of Perl in the release helper

`build/windows-runtime.sh` walks every staged executable, resolves its
runtime DLL closure with MSYS2 `ldd.exe`, independently checks PE import
tables, rejects stale or symlinked DLLs and DLLs outside approved loader
roots, copies the required runtime DLLs into the staging directory and
copies their package licence files into `runtime-licenses/<package>/`.
It writes `runtime-licenses/PACKAGES` and a digest manifest at
`runtime-licenses/SHA256SUMS`, verifies the copied bytes and must be
run for each architecture after staging. The Inno Setup script installs
the architecture DLLs and its `runtime-licenses` subtree; `LICENSE`,
`NOTICE` and `tools/LICENSE` (renamed `LICENSE.i2pd-tools` under
`tools`) are installed with the application.

The Windows release helper does not package `i2pdctl` and does not
bundle or require a Perl runtime. Native tools (`*.exe`) and their
licences are staged; the Perl `i2pdctl` client remains available from a
CMake install and needs a separate Perl interpreter if used on Windows.
Never add a Perl runtime or packaged Perl dependency to the release
ZIP/installer without a separate reviewed packaging decision. Runtime
DLLs are supplied only from the selected build/toolchain closure; no
dependency or network fetch is performed by the installed product or
by `build_mingw.cmd`.

## `%APPDATA%` configuration preservation

The daemon's Windows user state defaults to `%APPDATA%\i2pd` (the
`userappdata` Inno Setup constant). The installer seeds only missing
operator files and marks every userappdata entry with
`onlyifdoesntexist uninsneveruninstall`:

- `%APPDATA%\i2pd\i2pd.conf`
- `%APPDATA%\i2pd\subscriptions.txt`
- `%APPDATA%\i2pd\tunnels.conf`
- `%APPDATA%\i2pd\certificates\` sample trust anchors
- `%APPDATA%\i2pd\tunnels.d\` sample tunnel fragments

`Readme.txt` in the application directory is seeded only if absent;
application binaries and the installed CHM are removed by uninstall. Inno Setup never recursively deletes `{app}` or
`{userappdata}\i2pd`; preserve unrelated operator files in the
selected installation directory and never replace an existing
configuration file during upgrade. The `certificates` and `tunnels.d`
trees are copied recursively only when absent. A pre-existing user
configuration must be verified after upgrade, not overwritten by a
fresh installer run.

Runtime state under `%APPDATA%\i2pd` is private operator data. It
includes router/destination keys, netDb, peer profiles, torrent
metadata/settings/resume data and, when the corresponding opt-in
features are enabled, the hashed I2PControl credential
`i2pcontrol.passwd` and Sybil artifacts under
`sybil-analysis\blocklist-sybil.txt` and
`sybil-analysis\results\sybil-<epoch>.txt.gz`. Back up the entire
configured data directory privately; never log, publish or attach these
files to an issue or CI artifact.

## Upgrade and uninstall checklist

Use a disposable Windows installation to rehearse an upgrade.

1. Stop transfers and the router cleanly; wait for workers to finish.
   Stop any manually configured Windows service or running `i2pd.exe`
   and `i2pd-tui.exe`. Keep one writer for the data directory.
2. Back up `%APPDATA%\i2pd` (or the configured `--datadir`) privately,
   preserving ownership and ACLs. Include keys, netDb, torrent state,
   tunnel configuration, the zero-length `i2pd.lock` when present,
   `i2pcontrol.passwd` and `sybil-analysis/` if present.
3. Record the current installed version (`i2pd --version`), installer
   source, CHM digest and `runtime-licenses/PACKAGES` inventory. Run
   `build/windows-runtime.sh` and verify both architecture staging
   trees before building ZIP/installer; verify `SHA256SUMS` and the
   compiled manual path. Use a fresh packaging checkout and never
   reuse stale DLLs or an old CHM.
4. Install or extract the new package over the existing installation.
   Confirm the installer preserves edited `%APPDATA%\i2pd` files, merges
   only missing samples and leaves unrelated application-directory
   files intact. Repeat the installer upgrade in another language.
   Verify each shortcut appears once with the expected description,
   target and icon. The ZIP does not create shortcuts.
5. Verify `i2pd.exe --version`, `i2pd-tui.exe --version`, the manual's
   Start menu shortcut and CHM contents, runtime DLL resolution, the
   existing router identity, configured clients/tunnels and storage
   access. Inspect each executable's PE `VERSIONINFO` and icon resource, and
   confirm the installer shortcut icon fallback both with and without the
   optional per-application ICO files. Check that no Perl runtime or
   `i2pdctl` requirement was introduced into the release ZIP/installer.
6. Uninstall through Windows Apps/Inno Setup and verify that the
   installed binaries, CHM and Start menu entries are removed while
   `%APPDATA%\i2pd` configuration and state remain. Remove userappdata
   only manually after keeping a private backup and confirming no
   process uses it. On a failed upgrade, stop the new process, restore
   the private snapshot and previous package; do not delete the
   operator data directory automatically.

## Pending validation and future installer lane

Include an English-only compiler configuration and one with all four
language files in the installer rehearsal. Verify the default language
on a fresh installation with an unsupported Windows display language
and with Traditional Chinese. On Windows 10 and 11, check the
desktop build in all four router languages with keyboard navigation,
display scaling and high contrast. Resize the status window, restart
Explorer and try the tray actions. Verify that a failed tunnel reload
does not report success. Use a disposable configuration to confirm
that a rejected `close` value stays private and that canceling the
close prompt keeps the router running. Try canceling a graceful
shutdown with transit previously enabled and disabled. Check for late
timer messages after cancellation.

Verify that starting a second desktop instance leaves the first one
running. Force a component startup failure before the desktop message
loop starts and check that its window, notification icon and COM
subscription are released. Repeat under the service account and check
that no desktop resources are created. The error callback must never
block on a dialog or expose endpoint, path or exception text in a
notification.

The current manual Windows workflow covers the compiled manual and the
MSYS2/Clang64 build/stage path plus the MSVC test selection. It does not
build or execute the Inno Setup installer, run an install/upgrade/
uninstall cycle, verify `%APPDATA%` preservation on a real desktop, or
perform Windows service/AppContainer runtime validation. A future
opt-in installer validation lane should be manual-only, build from a
pinned revision, verify both architecture runtime closures and the CHM
digest, exercise clean install and upgrade from an existing install
with its prior uninstall log, check configuration survives uninstall,
inspect Start menu/CHM removal and validate the approved signing
identity. Until such a lane passes on the published revision, installer
and upgrade behavior remain **Pending CI** and no Windows packaging
support claim beyond the historical release artifact is made.
