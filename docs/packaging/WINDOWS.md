<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/WINDOWS.

Documents the Windows ZIP and Inno Setup packaging contract, compiled
HTML Help provenance, runtime DLL/license staging, %APPDATA% preservation,
upgrade/uninstall checklist and pending validation.
-->

# Windows packaging contract

The Windows packaging path is **Implemented / static**, **Pending CI compilation**
and **Pending CI tests** for the current revision. It
consists of the CMake/Ninja build, the runtime staging helper
[`build/windows-runtime.sh`](../../build/windows-runtime.sh), the
manual release helper [`build/build_mingw.cmd`](../../build/build_mingw.cmd),
the compiled HTML Help target under
[`build/windows-manual/`](../../build/windows-manual/CMakeLists.txt)
and the Inno Setup script [`build/win_installer.iss`](../../build/win_installer.iss).
The historical 4.1.0 Windows release artifacts and the
[4.1.0 readiness register](../release/4.1.0-readiness.md) are separate
release evidence; they do not validate the current tree or the
installer/upgrade checklist below. No current-worktree installer,
upgrade, uninstall, service-start or AppContainer runtime result is
claimed.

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
  verifies its final `SHA256SUMS`. Do not invoke it as a local agent
  action; only an authorized manual Windows lane or release operator
  may build packages.

Windows packaging does not include a browser console or web assets.
The runtime starts `i2pd.exe` directly or under the Windows service
adapter; no installer service registration or automatic start is part
of the current installer contract, and service behavior under a
different account remains a separate validation item. See
[Building on Windows](../devs/building/windows.md) and
[TUI on Windows](../TUI-WINDOWS.md).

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
adds the Start menu **openi2pd Manual** shortcut; uninstall removes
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

Use this checklist only for authorized manual validation or operator
upgrade; the current revision has not run it:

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
   Confirm the installer preserves edited `%APPDATA%\i2pd` files and
   merges only missing samples, keeps the Start menu manual shortcut
   and leaves unrelated application-directory files intact.
5. Verify `i2pd.exe --version`, `i2pd-tui.exe --version`, the manual's
   Start menu shortcut and CHM contents, runtime DLL resolution, the
   existing router identity, configured clients/tunnels and storage
   access. Check that no Perl runtime or `i2pdctl` requirement was
   introduced into the release ZIP/installer.
6. Uninstall through Windows Apps/Inno Setup and verify that the
   installed binaries, CHM and Start menu entries are removed while
   `%APPDATA%\i2pd` configuration and state remain. Remove userappdata
   only manually after keeping a private backup and confirming no
   process uses it. On a failed upgrade, stop the new process, restore
   the private snapshot and previous package; do not delete the
   operator data directory automatically.

## Pending validation and future installer lane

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
