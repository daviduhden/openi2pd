---
name: openi2pd-packaging
description: Use when changing openi2pd packaging for Debian/Devuan/Ubuntu, Arch/Artix, Fedora/Atomic, SELinux/AppArmor, Homebrew, Gentoo, Nix/NixOS, GNU Guix, Windows contract, FreeBSD/macOS status, static packaging, reproducibility or compatibility docs, checkers and init/install layout.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd packaging and services

Debian derivative jobs resolve the local control file through apt-get
build-dep and dpkg-checkbuilddeps. Distinguish an unavailable distribution
ABI from compiler failures. Retain Lintian and required installation checks.
For Unix clients, match build profiles to package ownership and optional
dependencies. Follow `pkg.i2pd.openpgp` from `debian/control` through
`debian/build-driver.sh` before configure and after `dh_shlibdeps`.
Inspect the matching native library and development package, engine
floor and unprivileged report. See the [package matrix](references/package-matrix.md).

## Activate when

Use this skill for `debian/`, `contrib/static/`, `contrib/rpm/`,
`contrib/arch/`, `contrib/artix/`, `contrib/homebrew/`, `contrib/gentoo/`,
`contrib/nix/`, `contrib/guix/`, `contrib/docker/`,
AppArmor/SELinux policy packaging, init/service definitions (`systemd`,
`OpenRC`, `runit`, `s6`, `s6-rc`, GNU Shepherd, SysVinit, Upstart, dinit),
logrotate, desktop metadata, man-page installation, reproducibility or
compatibility matrix updates and package smoke tests.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. Preserve binary names,
configuration/data paths and persisted formats unless a separate approved
migration exists.

## Inspect first

- `debian/` and the separate `contrib/static/debian/` source; do not assume
  they share manifests. The common `debian/` tree serves Debian, Devuan and
  Ubuntu; check its compat level, maintainer scripts, `source/format` and
  `build-driver.sh`.
- `debian/rules`, `debian/control`, install/man/tmpfiles/lintian/autopkgtest
  files, `debian/NEWS`, `debian/changelog`.
- `contrib/rpm/` (`i2pd.spec`, `i2pd-git.spec`, `source.sha256`, `README.md`)
  and `contrib/static/i2pd.spec`; check the Fedora 44/45/Rawhide and Atomic
  contract before changing package split, scriptlets or paths.
- `contrib/arch/` and `contrib/artix/` (`PKGBUILD`, paired `.SRCINFO`,
  READMEs, split/init variants) plus `tools/scripts/update-packaging-metadata.pl`
  for the Pacman version/checksum/backup contract.
- `contrib/selinux/` (`openi2pd.te`, `.if`, `.fc`, `README.md`) and
  `tests/check-selinux-policy.cmake`; the compact policy package is
  `i2pd-selinux`, not `openi2pd-selinux`. Check `openi2pd_core_state_writes`
  against mandatory lock/TUI-socket writes when editing policy.
- `contrib/homebrew/Formula/openi2pd.rb`, `contrib/homebrew/README.md`,
  `tools/scripts/update-packaging-metadata.pl` and the external tap
  <https://github.com/daviduhden/homebrew-openi2pd>; keep the formula,
  release asset SHA-256 and tap copy synchronized.
- `contrib/gentoo/` (overlay layout, repo_name, metadata.xml, account
  ebuilds, versioned one-service ebuild), `contrib/nix/openi2pd.nix`,
  `contrib/nix/nixos-module.nix`, `contrib/guix/openi2pd.scm` and
  `contrib/guix/openi2pd-service.scm`; these are local unpublished templates
  with no Manifest, distinfo, lockfile or fetch hash. Read their READMEs and
  `docs/packaging/{GENTOO,NIX,GUIX}.md` before changing versions, accounts,
  service flags or stop budgets.
- `build/windows-runtime.sh`, `build/build_mingw.cmd`,
  `build/win_installer.iss` and `build/windows-manual/`; the Windows
  contract requires the compiled `openi2pd.chm`, preserves `%APPDATA%`
  edits through uninstall (`uninsneveruninstall`), stages runtime licences
  under `runtime-licenses/PACKAGES` with verified checksums, excludes
  `i2pdctl` from helper/installer payload, and performs no runtime download.
- `docs/packaging/WINDOWS.md`, `FREEBSD.md`, `NETBSD.md` and `MACOS.md`. FreeBSD,
  NetBSD and Darwin have an opt-in development path. Review `UnixPort.cmake`,
  native account and path constraints and role admission before adapting
  service files. Inspect `contrib/rc.d/i2pd-service` with both BSD
  scripts, the launchd plist and `tests/check-unix-services.cmake`. Keep
  service control under the dedicated UID. Check replacement, ambiguous
  arguments, refused role settings, timeouts and PID reuse. Never install
  these templates automatically. Keep release support separate from source selection and
  update inventory fixtures with evidence changes. The Windows, Gentoo, Nix and
  Guix pages document sensitive runtime state (`i2pcontrol.passwd`,
  `sybil-analysis/` blocklist/reports and Windows `%APPDATA%\i2pd`) for
  private backup/restore guidance.
- `contrib/i2pd.service`, `contrib/sysusers.d/`, `contrib/tmpfiles.d/`,
  `contrib/systemd/README.md` and
  `contrib/{openrc,runit,s6,s6-rc,shepherd,sysvinit,upstart,dinit}/`,
  `contrib/openbsd/` (including `port/`), `contrib/apparmor/` (router, TUI
  and container profiles), `contrib/i2pd.logrotate`,
  `contrib/openi2pd.desktop`, `man/`.
- `docs/packaging/README.md`, `DEBIAN.md`, `DEVUAN.md`, `UBUNTU.md`,
  `APPARMOR.md`, `ARCH.md`, `ARTIX.md`, `PACMAN.md`, `FEDORA.md`,
  `FEDORA-ATOMIC.md`, `SELINUX.md`, `HOMEBREW.md`, `REPRODUCIBILITY.md`,
  `COMPATIBILITY.md` and `INIT-SYSTEMS.md`; every new packaging claim needs
  matching build/test instructions and explicit pending validation status.
  Preserve `i2pd` identifiers/paths and never introduce `/etc/openi2pd`
  without a separate migration.
- `build/CMakeLists.txt` install components, sysusers/tmpfiles basenames
  (`i2pd.conf`) and `I2PD_SERVICE_MANAGER`.
- [`../../../docs/service-management.md`](../../../docs/service-management.md),
  [`../../../docs/user-guide/install.md`](../../../docs/user-guide/install.md),
  [`../../../docs/build-system.md`](../../../docs/build-system.md) and
  [`../../../docs/ci.md`](../../../docs/ci.md).

## Reference sources

- [`../../../docs/service-management.md`](../../../docs/service-management.md) —
  runtime model, identities/paths, hardening and each init backend.
- [`../../../docs/build-system.md`](../../../docs/build-system.md) — Service
  component and install selection.
- [`../../../debian/tests/smoke`](../../../debian/tests/smoke) and
  [`../../../debian/tests/control`](../../../debian/tests/control) — Debian
  package smoke expectations.
- [`../../../docs/packaging/COMPATIBILITY.md`](../../../docs/packaging/COMPATIBILITY.md)
  — required distribution/status matrix and evidence gaps.
- [`../../../docs/packaging/REPRODUCIBILITY.md`](../../../docs/packaging/REPRODUCIBILITY.md)
  — source versus binary reproducibility and pinning gaps.
- [`../../../docs/packaging/INIT-SYSTEMS.md`](../../../docs/packaging/INIT-SYSTEMS.md)
  — init-system definitions and stop/start semantics.
- [`references/package-matrix.md`](references/package-matrix.md) — package,
  service and validation map.
- [`../../../docs/design/BRAND-GUIDELINES.md#desktop-windows-and-packaging`](../../../docs/design/BRAND-GUIDELINES.md#desktop-windows-and-packaging)
  and [`../../../docs/design/ICONOGRAPHY.md#platform-mapping`](../../../docs/design/ICONOGRAPHY.md#platform-mapping)
  — desktop, Windows and packaging icon/naming rules.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. package manifests and installed file ownership;
2. each init script's start/stop/reload/user/path semantics;
3. CMake `Service` component and install destinations;
4. Debian/RPM metadata, dependencies, conffiles and tmpfiles;
5. packaging CI, lintian/autopkgtest and service validation steps.

Ask for exact paths and package names. Do not let them run `dpkg-buildpackage`,
`lintian`, service managers, Docker or package scripts.

## Parallel implementation

- Split Debian, RPM/static, and init definitions by independent files.
  `build/CMakeLists.txt` service selection is coordinator-owned; obtain review
  before integration. Do not edit `debian/rules` concurrently with another
  package workstream ([ownership](../../workflows/SUBAGENT-COORDINATION.md#coordinator--ownership)).
- One owner per service name; do not create competing definitions.
- Keep TUI packaging separate: the interactive client is not a service.
- Packaging owns install manifests/units and man-page *installation*.
  Documentation owns man-page content and `docs/` wording. Do not edit the
  same man page and its install manifest concurrently without coordination.
- Coordinate binary/path changes with `openi2pd-build` and documentation with
  `openi2pd-documentation`.

## Conventions

- Apply the [source documentation policy](../../../AGENTS.md#source-documentation-policy)
  to service signals, permissions, script inputs and cleanup contracts.

- Install exactly one service manager per package. `I2PD_SERVICE_MANAGER=none`
  installs no service; do not add competing units/scripts for the same name.
- Preserve the unprivileged service identity, `/etc/i2pd`, `/var/i2pd`,
  runtime/pid/log paths and config names unless a migration is approved.
- systemd uses `Type=exec` foreground semantics, no `sd_notify` readiness claim
  unless implemented; use native hardening and tmpfiles as documented.
- OpenRC/runit/s6/Shepherd/SysV definitions must honor foreground mode, user,
  paths and reload/stop semantics consistently.
- Debian packages split `i2pd` and `i2pd-tui`; use debhelper compat 13, explicit
  manifests, direct static sysusers/tmpfiles install (do not pass
  `--no-scripts` to `dh_installsysusers` or call `dh_installtmpfiles`), and
  standard `dh_installsystemd` snippets while preserving non-systemd SysV
  support. `debian/` serves Debian, Devuan and Ubuntu revision `4.3.1-1` in
  the published 4.3.1 release; the exact-SHA 4.3.1 campaign passed packaging,
  Debian/Devuan/Ubuntu, Arch/Artix, Fedora and AppArmor/reproducibility
  automation on `ee73c813d`. Arch/Artix stable recipes, the Linux Homebrew
  formula and `contrib/rpm/source.sha256` were updated to the verified 4.3.1
  archive digest by post-publication metadata run `53299564819` on `main`
  in `a60879e25` above `3d8f7e374`; post-publication recipe/formula/tap
  validation passed under `VALIDATION-4542` on `942358557` and tap commit
  `4337827`. The historical 4.3.0 metadata update
  `53097192859`, post-release commit `4aed8768c`, validation runs
  `53098103552`/`53098398827`/`53098420079`/`53098443070` and tap commit
  `961eda9e565704097937ad268c14cd5a29733c4d`/run `53114167482` remain dated
  evidence.
  Devuan uses SysVinit/`/etc/default/i2pd`, lacks the `systemd` package and
  uses the adapted DEP-8 `systemd | sysvinit-core` dependency; its runit
  paths are `update-service --add /etc/sv/i2pd`/`/etc/service`/`/etc/runit/runsvdir/default`,
  not `/var/service`. Preserve `dpkg-statoverride` entries, collision-safe
  `certificates.dpkg-old*` moves and nonrecursive `/etc/i2pd` purge; keep
  Ubuntu `.ddeb` and Debian `-dbgsym_*.deb` collectors, enable `universe`
  and verify dependency availability for 24.04/26.04/26.10.
- AppArmor has separate router (`usr.bin.i2pd`) and TUI (`usr.bin.i2pd-tui`)
  profiles shipped by their Debian packages and installed by CMake only
  with `I2PD_INSTALL_APPARMOR=ON` (default OFF). Use anchored `mixr`, narrow
  ancestor directory reads (`/`, `/var/`, `/var/lib/`, `/var/log/`),
  `/var/lib/i2pd/ rwk`, `abstractions/ssl_certs`, owner-scoped TUI
  `~/.i2pd` config/socket without arbitrary home import/export, and the
  container `/home/i2pd/data/ rw` plus ancestor rules; site rules go in
  `/etc/apparmor.d/local/...`, never complain/unconfined/permissive/
  dontaudit/disable. `apparmor` is optional and `apparmor_parser -Q -T` is
  syntax-only.
- Arch/Artix use `PKGBUILD` + regenerated `.SRCINFO` with real versions,
  source URLs/checksums, `pkgrel` increments (new `pkgver` resets to `1`),
  no casual epoch, `backup=()` for `/etc/i2pd`, and CMake/Ninja. The
  metadata updater validates/updates versioned `.SRCINFO` `depends`/`provides`;
  doc packages preserve LICENSE/NOTICE. Artix packages use the verified
  official `esysusers`/`etmpfiles` names and include OpenRC, runit, s6 and
  dinit (minimum 0.19) variants without mandatory systemd/libsystemd;
  `openi2pd` names conflict/provide upstream `i2pd` and each other's init
  variants. Packages must not auto-start services and must create
  accounts/directories where the init/install script owns them.
- Do not claim reproducible binary packages from source-archive
  reproducibility. Fedora sets `SOURCE_DATE_EPOCH`/build-host/clamped mtimes
  but lacks two-build evidence; Debian/Ubuntu lacks prefix maps/diffoscope;
  Arch/Artix lacks snapshot pinning; static `build-musl.sh`/container images
  use mutable repositories and `contrib/static/package.sh` only honors
  `SOURCE_DATE_EPOCH` when supplied. Pin inputs, normalize metadata and run
  two independent builds with a `diffoscope` report in CI before claiming
  it. Static packages/containers may omit AppArmor/SELinux policy (pending
  decision, not security parity).
- Keep autopkgtest bounded and non-destructive; it must not rely on a public
  I2P network or leave a running daemon.
- Keep license/copyright/provenance files intact. Do not relicense third-party
  files. `/etc/i2pd/subscriptions.txt` is a packaged sample, not the live
  subscription path (`DataDirPath`/`addressbook.subscriptions`); no
  `/etc/openi2pd` migration is introduced. Fedora Atomic/bootc guidance must
  not author `/usr/etc`, must explain the `/etc` three-way merge and
  `etc.transient`, and must clean package residue before `bootc container
  lint --fatal-warnings`.
- Do not add a TUI service, a duplicate router instance, a second automatic
  start action on install or a hidden download. Debian starts the SysV path
  once through `dh_installinit` and lets `dh_installsystemd` generate the
  standard systemd snippets; `deb-systemd-invoke` actions stay inert without
  systemd or when `policy-rc.d` denies them.
- Local Gentoo/Nix/NixOS/Guix templates stay unpublished and static until a
  host toolchain run passes. Gentoo uses EAPI 8, CMake/Ninja, `KEYWORDS=""`,
  one `I2PD_SERVICE_MANAGER` choice (OpenRC default, systemd via USE), the
  `i2pd` account/group and `!net-vpn/i2pd`; never check in a Manifest or
  ebuild checksum. Nix/Guix package expressions take caller-supplied source
  and version, own no `/etc` or `/var` paths, add no `/etc/i2pd` migration
  and carry no fetcher/hash/lockfile/base32 origin. Their service modules
  are disabled by default, preserve `i2pd.service`/`i2pd` paths, use
  foreground mode with 660-second stop budgets; the NixOS module also
  carries the canonical `OPENI2PD_RESTART=systemd-v1`, exit-status `75`,
  restart limits and compatible hardening directives, while omitting
  `PrivateDevices` and `SystemCallFilter` for the documented `/dev/log`
  and unproven allow-list reasons. The Guix Shepherd
  `make-kill-destructor` process-group signal caveat must not be equated
  with systemd `KillMode=mixed`. `scripts/packaging/check-packaging-inventory.pl`
  rejects Python, GNU make calls, network fetchers, embedded checksums and
  manifest/lockfile artifacts in these templates.

## Windows optional-client packaging status

The Windows helper/installer currently stages the router, TUI, native tools,
runtime DLLs/licenses and compiled CHM only. Optional `i2pd-mail.exe` and
`i2pd-irc.exe` source builds are statically reviewed but not yet staged;
provider DLLs (libotr/libgcrypt/GPGME/GnuPG) and licenses require a separate
reviewed packaging and manual validation change. Do not claim optional
Windows clients are bundled until that evidence exists.

## Known issues and decisions

- Packaging artwork (2027-01-01, static): install icons derived from the
  canonical `assets/branding/symbol.svg` under the established names
  (`openi2pd` desktop/hicolor ID, `openi2pd.svg`, 256 px derivative,
  `Win32/openi2pd.ico` with 16/24/32/48/64/128/256 entries and
  `contrib/artwork/open-i2pd-icon.svg` as the byte-identical legacy filename
  copy). Keep current visible product labels `OpenI2Pd`, `OpenI2Pd TUI`,
  `OpenI2Pd Manual` and `Readme`, man-page visible prose, localized
  desktop/Windows launcher strings and store metadata in exact `OpenI2Pd`;
  preserve frozen technical identities (`i2pd` binaries/units/config/state
  paths, installer directory `Open I2Pd`, AppID, `setup_open-i2pd_v...`
  artifact prefix and `SyslogIdentifier=open-i2pd`). Package names/revisions,
  file paths, desktop/AppStream/hicolor IDs, `OPENI2PD_*` variables and
  existing `OpenI2Pd` technical identifiers keep their existing spelling;
  never global-replace lowercase `openi2pd`. Historical packaging records,
  prior tags and artifacts retain original spelling. Keep the supplied
  canonical vector wordmark/logo artwork and `logo-original.png` unchanged (no
  vector-wordmark retyping in this release); terminal live-text marks and SVG
  accessible titles use `OpenI2Pd`. Do not introduce independent brand hex
  values or edit canonical artwork during packaging changes; follow
  `openi2pd-branding` and the brand/iconography docs and treat
  desktop/installer visual checks as pending manual validation.

Review the four canonical manuals in `tests/check-packaging.cmake`
separately from alias stubs. The Windows MSYS2 job needs the verified
CHM artifact. MSVC can pass independently.

- Consult [distribution history](../../audits/packaging/distribution-history.md)
  for earlier job IDs. Use the public compatibility matrix for support
  limits. Check documentation links from the installed package root,
  including split documentation packages and README-only installs.

Check installed ELF search paths before the first direct version probe.
Exercise leading, trailing and interior empty components. A successful
run on another ARM core leaves the original CPU case open.

After publication, compare the downloaded source asset with both release
checksum lists. Apply the packaging-metadata write job patch as a unit
across RPM, Homebrew and Pacman. Run the formula matrix on the new pin
before copying it into the tap. The tagged formula can still point to
the predecessor because the source digest depends on the frozen tree.

- For Homebrew verification failures, compare the PATH executable
  with the installed keg, retain image and CPU metadata and isolate
  the bounded version probe. Exit 132 alone cannot identify a faulting
  instruction or establish a CPU feature mismatch.
  Inspect both the Homebrew compiler shim and CMake flags on ARM.
  Use a fixed compilation target for baseline builds. The Homebrew
  runtime CPU detection switch requires actual runtime dispatch.
  Check installed RUNPATH for empty components when two tools edit
  the search path. A debugger repeat cannot clear the original failure.

Review every Inno Setup userappdata entry in both directions. A
non-overwriting installation still registers new files for deletion.
Preserve operator edits through uninstall with uninsneveruninstall and
check upgrade from an existing install with its prior uninstall log.

Trace the transitive MSYS2 runtime closure for every executable directory
with build/windows-runtime.sh. Copy notices with the binaries and repeat
the loader check outside the checkout with only Windows on PATH. Inspect
both MinGW architectures and the merged Inno Setup destination.

Follow [Stable releases on main](../../../AGENTS.md#stable-releases-on-main)
and the [release procedure](../openi2pd-release/SKILL.md).
Compare the header triple with the leading Debian entry, RPM sources,
OpenBSD GH_TAGNAME and Windows product resources. Keep versions on
`main` with `vX.Y.Z` tags only; never create package or version branches.
Exercise an upgrade across the original Tui package split without changing
its historical threshold. Verify each candidate archive against SHA256SUMS
after downloading it.

For Android QR library upgrades, match the ZXing Core Gradle version
to both NOTICE entries and compare the tagged upstream LICENSE with
the APK asset. For AndroidX AARs check the manifest minimum API and
the compile SDK and plugin requirements in aar-metadata.properties.

Keep the systemd restart marker and both status-75 directives together.
The daemon binds a single request to a public generation and consumes it
only after successful ordered shutdown. Test stale generation, duplicate
admission, cancellation, stop precedence and failed teardown independently
of manager startup and of the existing start-limit settings.

- shfmt spaces grouped case alternatives and can move branch indentation.
  Compare full maintained phase groups and branch actions in source contracts,
  including static/regular postinst, preinst and purge-only postrm. An early
  services assertion can hide later packaging drift; formatting does not
  justify changing runtime hooks, data preservation or service policy.


- Debian documentation can cross debhelper's compression threshold when its
  contents grow. Inspect the exact package data archive before changing an
  install manifest; DEP-8 accepts plain or .gz forms of Markdown documents.
  Keep mandatory licenses and canonical compressed changelog checks exact.
- When `debugedit` reports GNU alternate DWARF forms after `dh_dwz`, match
  the build transcript and tool versions to the split debug-symbol archives.
  Ubuntu emits `.ddeb` files, while Debian can emit `-dbgsym_*.deb`. Keep
  both spellings in the evidence collector and retain their checksums
  separately from the installable package payload.
  The native Debian rules use per-image DWZ optimization so debugedit
  does not receive GNU alternate forms. Keep split symbols for both
  packages. The CI guard checks the original transcript before artifact
  collection. Multifile deduplication can reduce package size, so
  revisit this choice if the supported debugedit handles both forms.
- Auxiliary tool pages share `man/openi2pd-tools.1`; command-named `.so`
  pages must be installed with that target in the Tools component. Keep
  Debian's explicit payload inventory aligned and inspect the exact package
  archive before attributing a missing-page warning to a manifest alone.
  Both RPM spec variants install pages independently of CMake; update their
  explicit install commands and file lists when the tool manual set changes.
  The canonical installed upstream changelog is lowercase `changelog`;
  preserve source `ChangeLog` and Debian's separate `changelog.Debian`.
- Windows distribution stages one verified `openi2pd.chm` from the
  canonical manual tree. Audit the two ZIP inputs and the Inno Setup
  `I2Pd_Manual` input together. Keep the CHM outside per-architecture
  build directories and treat a failed CHM build as a packaging failure.
  See [Windows HTML Help](../../../docs/build-system.md#windows-html-help).
  The installer preserves edited `%APPDATA%\i2pd` files with
  `uninsneveruninstall`; neither helper nor installer packages `i2pdctl`,
  and `windows-runtime.sh` stages licences plus checksums without downloads.
- Host packaging validation remains pending for Gentoo (`emerge`/`pkgcheck`),
  Nix (`nix-build`/`nixos-rebuild`), Guix (`guix build`/`guix system`),
  Windows installer upgrade/uninstall and FreeBSD/NetBSD/macOS portability. Mark
  those lanes pending or blocked; do not infer validation from the
  historical 4.1.0 matrix or from static checker success.
- Package Makefiles delegate procedural work without changing framework
  authority: Debian build flags and parallel options belong in its driver;
  the static payload helper travels with the copied `debian/` directory.
  OpenBSD sample installation receives `INSTALL_*` as actual argv, never
  command strings to eval. Check staging paths and substitution timing in
  both Makefiles and helpers; a helper is build-time source, not daemon data.
- The service checker derives the daemon option allowlist from
  `libi2pd/Config.cpp` and requires the 660 s stop budget across managers;
  OpenRC and runit log paths use `0700`/`0600` with `umask 077`. Every
  OpenBSD `@sample <absolute>` needs its `share/examples/<absolute>` mirror.
- Debian maintainer scripts are pinned by phase: preinst `install|upgrade`
  only, postinst repairs only root-owned empty dirs, postrm removes data only
  on `purge)`. Man pages belong to Runtime/Tui/Tools components.

- A lifecycle check inside `/var/lib/i2pd` (0700, owned by `i2pd`) must run
  through `sudo`; an unprivileged `test -f` reports EACCES as missing. Read
  the generated `control.tar.*` postrm before suspecting a maintainer script:
  the current scripts remove state only on purge.

- Debian `dh_compress` can compress Markdown documentation under
  `/usr/share/doc` (including nested branding files) to `.md.gz`. Keep source
  install manifests uncompressed, but make installed-package smoke checks and
  file-list assertions match the generated package path confirmed from its
  exact-run `.deb` artifact.
- Package lifecycle workflow steps should identify each remove/purge
  preservation assertion in the log. When an exact run exits after a silent
  `test`, inspect that run's generated maintainer scripts and add labeled
  diagnostics before changing package hooks.
  To verify data-directory preservation across `remove`, seed a harmless
  marker file first: dpkg can prune a package-owned empty directory after
  unlinking its last packaged child, which does not demonstrate loss of
  administrator data. Keep purge assertions destructive and explicit.

- Torrent-enabled Docker runtimes require `boost-json` and `boost-url` shared
  libraries as well as `boost-program_options`; JSON/URL are compiled
  dependencies, not automatically header-only implementations.
- Debian `i2pd`/`i2pd-tui` ownership, TUI desktop assets, systemd
  sysusers/tmpfiles and OpenBSD `/var/i2pd` vs Linux `/var/lib/i2pd` paths are
  deliberate. Preserve administrator modes/ownership on upgrade.
- `contrib/openbsd/port/` is a merge template only; RPM/static/OpenBSD package
  builds, `lintian`, `autopkgtest`, `pkg_add` and service starts are unrun.
- Upstream HTML/web assets and browser consoles are not package dependencies;
  documentation remains Markdown/BSD-3-Clause English; shipped UI locales are
  en/es/ru/zh-Hans, while package names, descriptions, man pages and paths stay
  English.
- Package validation claims require the manual packaging workflow; static file
  inspection is not package validation.
- Debian's `dh_compress` packages the upstream `ChangeLog` as `changelog.gz`
  and can compress `README.md` to `README.md.gz`; package smoke assertions must
  check the installed archive names while CMake/source manifests keep the
  original source names. The ordinary `debian/` and `contrib/static/debian/`
  postrm files are separate: if `dh_installinit` owns init cleanup, do not add
  a second manual `update-rc.d` purge call beside `#DEBHELPER#`.

- The Debian workflow's dependency install must include every package in
  `debian/control` Build-Depends, including `dh-apparmor`; otherwise
  `dpkg-buildpackage` stops at `dpkg-checkbuilddeps` before starting a build.

- systemd: `Type=exec`, `KillMode=mixed`, `KillSignal=SIGINT`,
  `TimeoutStopSec=660`, `StateDirectory`/`RuntimeDirectory`/`LogsDirectory`
  (all 0700) and `SyslogIdentifier=open-i2pd` (frozen filter tag). The main
  process must receive the stop signal; a cgroup-wide stop bypasses the worker
  drain. tmpfiles mirrors the same three directories.
- s6/s6-rc: `down-signal` `INT`, `timeout-kill` `660000`, `timeout-finish`
  `10000`, a five-second `finish` backoff, `s6-softlimit -o 8192`, no
  `notification-fd`, and identical daemon argv between the two trees.
  `tests/check-services.cmake` compares the argv and the exact-value files.
- runit: stock `runsv` has no per-service stop timeout or `down-signal` file.
  Keep `SIGTERM` (prompt ordered stop), never ship `down-signal`, and provide
  `finish` plus `log/config` (1 MiB, ten files). `chpst -o 8192` sets the
  descriptor budget.
- OpenRC: `supervise-daemon`, `respawn_period=300`, `rc_ulimit="-n 8192"`,
  checked `checkpath` calls and `retry=SIGINT/660` when `stopsig=SIGINT`.
  `supervise-daemon --signal HUP|USR1` keeps the option before the service
  name (musl does not permute arguments).
- SysV: `force-reload` is a real stop/start; `reload` is `SIGHUP` only.
  Validate the PID against `/proc/<pid>/exe` (after stripping ` (deleted)`)
  before signalling, verify that a stop actually completed after `--oknodo`,
  disable pathname expansion around `DAEMON_OPTS`, and keep minimal LSB
  `log_*` fallbacks for hosts without lsb-base.
- OpenBSD rc.d: `rc_stop_signal=INT` plus `daemon_timeout=660` makes
  `rcctl stop` reach the drain; `rc_bg=YES` has no readiness pipe, so
  `rcctl start` does not prove readiness. `daemon_class` is read-only and
  derived from the script name; set `daemon_execdir` instead.
- OpenBSD port: `@sample <absolute path>` resolves to
  `share/examples/<absolute path>`, so install `share/examples/etc/...`,
  `share/examples/var/i2pd` and `share/doc/i2pd/{LICENSE,NOTICE,
  LICENSE.i2pd-tools}`; do not ship `/var/i2pd/certificates` samples and keep
  router configuration root-owned (not writable by `_i2pd`).
- GNU Shepherd: `make-kill-destructor` signals the process group, so workers
  receive `SIGINT` too; `#:grace-period 660`, syslog output and no `#:log-file`
  (Shepherd would open it as root before `#:user`).
- A crash must stay a crash: `SIGABRT` has no handler, and an unhandled
  exception exits `1`. Do not restore the old `SIGABRT`-as-`SIGTERM` path.

- CMake owns the distribution payload: `Documentation` installs
  source `ChangeLog` as `changelog`, `LICENSE`/`NOTICE`/`README.md`,
  `LICENSE.i2pd-tools`,
  the filtered `docs/` tree and `assets/branding`; man pages are
  owned by `Runtime` (`i2pd.1`), `Tui` (`i2pd-tui.1`) and `Tools`
  (`i2pdctl.1` and the native-tool reference/aliases), not by the optional
  docs block. `I2PD_INSTALL_CONFIG=OFF`
  combined with a service manager is a configure error.
- Debian `*.install` entries are resolved in the current directory first and
  only then in `debian/tmp`; never list `docs` or `assets/branding` (the source
  tree wins and bypasses CMake filtering). List the installed
  `usr/share/doc/i2pd/...` and `usr/share/man/...` paths. `dh_missing
  --fail-missing` is the guard.
- The source manifest installs lowercase `changelog` from CMake's
  Documentation component, while debhelper compresses it in the package to
  `/usr/share/doc/i2pd/changelog.gz`. Keep `debian/i2pd.install` and the
  compile-free manifest contract on the uncompressed source path; Debian smoke
  checks must expect the installed `.gz` path.
- `i2pd-tui` carries `Breaks`/`Replaces: i2pd (<< 2.61.0-3)` for the moved
  binary. Debian loads the profile with `dh_apparmor`, installs
  `debian/i2pd.sysusers`, and uses `debian/i2pd.preinst` to move a real
  `/var/lib/i2pd/certificates` directory to `.dpkg-old` before the symlink is
  unpacked. `postinst` repairs only a root-owned, otherwise empty state/log
  directory created by that link; it never resets administrator modes.
- The AppArmor profile must allow `mixr` for the privsep worker re-exec,
  `flags=(attach_disconnected)`, `/var/log/i2pd/** rw` and
  `/{var/,}run/i2pd/*.sock rw`. `mr` is insufficient.
- OpenBSD: `WRKSRC=${WRKDIST}/build` with a separate `WRKBUILD` (`obj`),
  `-DI2PD_OPENSSL_EXPECT=LibreSSL`, a `share/examples/var/i2pd` subscriptions
  sample and a PLIST `@newuser` with login class `i2pd`. `@sample <absolute
  path>` resolves under `share/examples/<absolute path>`.
- RPM `%doc` copies by basename; install `tools/LICENSE` as
  `LICENSE.i2pd-tools` and `tools/README.md` as `README.i2pd-tools` instead of
  listing both under `%doc`. The release spec must list every installed
  desktop/icon path in `%files`.
- Modern Fedora specs use `%global _vpath_srcdir build` and plain `%cmake`
  (Fedora already supplies `-S`/`-B`), `%cmake_build`, `%cmake_install`,
  `%ctest`, `%autosetup`, `%license` and `%config(noreplace)`. Do not pass
  `-S build -B %{_vpath_builddir}` to `%cmake`. Keep Fedora's hardening
  policy in its distribution flags. The opt-in header on main preserves
  stronger `_FORTIFY_SOURCE` settings. Check the actual release sources
  before using that option in a package.
  Source verification runs `sha256sum -c` from `%{_sourcedir}` before
  `%autosetup`; the tracked `source.sha256` pins the published release
  asset, while pre-release CI supplies a temporary manifest for a
  deterministic current-commit archive. Never edit the tracked checksum to
  match a generated tree archive.
- RPM subpackages are `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux` and
  `i2pd-doc`; `i2pd-git` mirrors them with `i2pd-git-*`. Do not add libs/
  devel (internal static archives, `WITH_LIBRARY=OFF`) or snark (integrated
  daemon engine). Do not package `/var` directories or the `/var` certificate
  symlink; ship sysusers.d/tmpfiles.d files and rely on
  `StateDirectory`/`RuntimeDirectory`/`LogsDirectory` plus tmpfiles. Do not
  create users in `%pre`, install TUI assets in the daemon, or give the
  daemon a TUI/Perl runtime dependency.
- SELinux policy source lives in `contrib/selinux` and is built in the RPM
  with the Fedora `selinux-policy-devel` Makefile. Domains are
  `openi2pd_t`, the real Linux worker domains and `openi2pd_tui_t`; the file
  type for log directories/files is `openi2pd_log_file_t`, not the worker
  domain `openi2pd_log_t`. Worker transitions are selected in
  `privsep/Worker.cpp` through `/proc/self/attr/exec` only when the current
  type is `openi2pd_*`, with `nnp_transition` for the service's
  `NoNewPrivileges`. Network roles have no persistent-write rules and storage
  roles no external-network rules.
  Port types are per service (`openi2pd_http_port_t`, `_socks_`, `_sam_`,
  `_bob_`, `_i2cp_`, `_i2pcontrol_`, `_sam_udp_`) plus `openi2pd_port_t`
  for configured transport ports; custom configuration uses
  `semanage fcontext`/`restorecon` and `semanage port`, never `chcon`.
  Never add permissive domains, unconfined types, `dontaudit` hiding or
  unreviewed `audit2allow` output. Core legacy network+state writes remain.
- The systemd unit now also sets `ProtectKernelLogs=yes`,
  `MemoryDenyWriteExecute=yes` and
  `RestrictAddressFamilies=AF_UNIX AF_INET AF_INET6 AF_NETLINK`; it keeps
  `PrivateDevices` and `SystemCallFilter` unset until live service evidence
  exists. Preserve `KillMode=mixed`, `KillSignal=SIGINT`,
  `TimeoutStopSec=660`, `NoNewPrivileges=yes`, empty
  `CapabilityBoundingSet=`, the `OPENI2PD_RESTART`/status-75 contract and
  the frozen `SyslogIdentifier=open-i2pd`.
- The Homebrew formula is Linux-only (`depends_on :linux`). The opt-in
  Darwin CMake path has no published macOS bottles. Formula
  updates use `tools/scripts/update-packaging-metadata.pl` and the tap copy;
  keep `post_install_steps` non-recursive for existing `var` data, preserve
  config when absent, keep persistent paths outside the Cellar and never
  add Java/Python or a GNU Make dependency. Bottles require manual
  validation before publication; source builds remain supported.
- Project documentation declares BSD-3-Clause; no standalone CC notice file is
  installed. The static Debian package keeps only the certificate
  compatibility link, not the removed config/tunnel links.

- Service/unit and maintainer scripts state the operational contract in
  concise comments: signals/stop budget, identity, sandbox paths, cleanup,
  upgrade/purge safety and platform limits. Follow
  [`docs/source-documentation.md`](../../../docs/source-documentation.md) and
  never claim readiness or validation the unit cannot provide.


- `PKG-029` records that `debian/i2pd.tmpfiles` re-applies 0700 on every boot,
  conflicting with the postinst promise that administrator directory modes
  survive an upgrade. The Debian package avoids an upgrade-time tmpfiles
  helper invocation while boot-time `systemd-tmpfiles` still reapplies it;
  Arch/Artix pacman tmpfiles hooks may likewise reset administrator log-dir
  mode on reinstall/upgrade, so the Arch helper validates pre/post state
  separately instead of claiming unconditional preservation. Do not describe
  modes as preserved across boot until this is reconciled and tested.

- Historical packaging runs (`51415543404` metadata success,
  `51415543679` Homebrew seven style offenses, `51415543068` Fedora
  `pkgconfig(systemd)`/SELinux `portcon`/Mock timeout exit 137/Atomic VM
  missing KVM, `51415564251` service-contract SELinux checker CMake regex,
  `51415562961` Agent Skills Perl inventory) are recorded in `.agents/audits/ci.md`
  and `.agents/audits/build-regressions/BUILD-REGRESSIONS.md`. The default manual transport on
  `79cf34a95` (2026-12-24) subsequently passed: Arch/Artix all ten rows
  `51612639313`, Fedora 44/45/Rawhide plus Mock/SELinux compile
  `51612645099`, Packaging `51612650351`, Debian derivatives including
  Devuan/Ubuntu `51612707008`, Homebrew x86_64/arm64 `51614061005`,
  AppArmor/reproducibility `51612724948`, metadata `51612719187` and
  Agent Knowledge `51612656071`. Opt-in VM/bootc/UI/piuparts/clean-chroot
  lanes, booted service starts, enforcing security, package publication
  and non-Debian binary reproducibility remain pending; do not count an
  older run or a sibling success as validation beyond its exact scope.
- The stable v4.1.0 release source archive predates `contrib/selinux` and
  `docs/packaging/SELINUX.md`. Keep the published checksum unchanged and do
  not silently drop `i2pd-selinux`: the spec `%prep` fails clearly on that
  archive while pre-release CI builds a deterministic current-commit source
  archive with a temporary checksum manifest. Homebrew validation checks the
  tap copy with `--tap-formula` and rejects noncanonical `etc/openi2pd`,
  `share/openi2pd` and `var/lib/openi2pd` paths. Packaging inventory/CI
  changes are guarded by `packaging-inventory.t`, `update-packaging-metadata.t`,
  `check-workflows.pl`, `check-doc-links.pl` and `check-doc-nav.pl`.
- Devuan Daedalus 5 (Debian 12 base) has g++-12 and Boost 1.74 without
  compiled `libboost-json-dev`/`libboost-url-dev`, below the C++23/Boost
  floors; Excalibur 6 (Debian 13 base, mandatory merged `/usr`) lists
  debhelper 13.24.2, `dh-sequence-installsysusers`, `init-system-helpers`
  1.68, `systemd-standalone-sysusers` 257, `opensysusers` 0.7.3,
  `dh-apparmor` 4.1, OpenRC 0.56 and runit 2.2.0. Devuan has no `systemd`
  binary package; the common DEP-8 control uses `systemd | sysvinit-core`,
  `debian/rules` installs the static sysusers/tmpfiles policy directly
  instead of generating a systemd helper snippet, and the non-root SysV
  tmpfs `/run/i2pd` limitation remains open pending validation.
- `contrib/sysusers.d/i2pd.conf` and `contrib/tmpfiles.d/i2pd.conf` install
  as `i2pd.conf`; Fedora/RPM `%tmpfiles_create i2pd.conf`, file lists,
  static bundled license expression and docs use that basename with no `/var`
  SELinux ghost entries. The Fedora specs package systemd macros,
  desktop-file validation, Perl interpreter, `%{?_isa}`/hicolor icon theme,
  co-owned docdirs, SELinux `Requires(postun)` tooling, `%config` README and
  `--no-tests=error`; the prebuilt static RPM is still not Fedora
  policy-compliance evidence and its bundled SPDX/notices remain pending.
- SELinux `openi2pd_core_state_writes=false` previously removed mandatory
  lock/TUI-socket writes; the policy keeps those always-on authorities
  outside the tunable statically, and enforcing validation is still required
  before claiming write denial.
- Container runtime creates a dedicated `i2pd` group/account, private `0700`
  `/home/i2pd/data`, root-owned read-only image config and `umask 077`
  entrypoint chdir; OpenBSD PLIST keeps `subscriptions.txt` root-owned
  read-only with `_i2pd` `0700` state authority. Neither has runtime
  validation; no container warning or OpenBSD `pkg_add` success is implied.


- The Debian remove/purge regression must seed `netDb/.ci-remove-preservation`
  and verify it before and after `remove`; a root-level unowned marker in the
  package-owned state directory does not represent router state and can be
  pruned with the empty directory. Purge still removes the whole tree.

- Packaging checkers must be syntax-checked before dispatch: Perl `/x`
  regexes ignore literal spaces (use `\s+` or `[ ]`), `\@`/`@` and `#`
  interpolation/comment traps apply, and CMake regexes lack non-capturing
  groups. Debian smoke and workflow package-list checks must ignore
  `dpkg-query` directory entries (`/etc/`, `/etc/apparmor.d/`) while allowing
  only the exact TUI AppArmor profile. The packaging inventory checker permits
  only the exact Fedora `policycoreutils-python-utils` dependency token as a
  package name, and `prepare-source-archive.sh` avoids a gzip pipe broken by
  early reader exit. Arch update tests must match the full `sha256sums=('...')`
  assignment and keep literal spaces in `.SRCINFO` assertions out of `/x`
  patterns.
- Official Ubuntu container images ship `/etc/dpkg/dpkg.cfg.d/excludes`, which
  suppresses `/usr/share/doc` and `/usr/share/man` extraction while dpkg still
  records the files as owned. Remove that disposable-container exclusion list
  before installing packages so installed-payload verification sees the real
  payload. Newer Ubuntu `dpkg-deb` defaults to zstd members, which older
  lintian versions (Ubuntu 26.10) report as `malformed-deb-archive`; keep
  `override_dh_builddeb` passing `-Zxz` to `dh_builddeb`. Homebrew's new
  third-party-tap trust requirement needs `brew trust daviduhden/openi2pd`
  before style/audit/install in manual formula validation. Homebrew's
  `service do` block evaluates in `Homebrew::Service`, which delegates only
  `opt_prefix`/`opt_bin`/`etc`/`var` and not `opt_share`; use
  `opt_prefix/share/i2pd/certificates` there. Linux Homebrew core now provides
  zlib through `zlib-ng-compat` (Boost also depends on it); declaring plain
  `zlib` makes `brew linkage --test` report an indirect-dependency mismatch.
  Packaged trust anchors are nested under `certificates/reseed` and
  `certificates/family`; validate them recursively, not with `maxdepth 1`.
- Fedora 44/45/Rawhide provides `pkgconfig(systemd)` from the `systemd`
  package, not `systemd-devel`; keep both BuildRequires for
  `%{?selinux_requires}` and headers. The SELinux policy compiler rejects
  `typeattribute` (and therefore `logging_send_syslog_msg`) inside
  `tunable_policy`; use explicit AF_UNIX syslog socket allows or
  non-attribute interfaces inside the tunable. A pending older Fedora
  workflow occupies the workflow concurrency group, so final validation
  waits for that run even when it is hung on Mock.
- Artix init packages depend on the split `openi2pd` package built in the
  same container run. The build helper passes `makepkg --nodeps` (and keeps
  explicit build-package installation, `.SRCINFO` comparison, namcap and
  combined `pacman -U` runtime checks) so an init recipe does not fail just
  because the base package is not yet in the pacman database.
- Debian `dpkg-genbuildinfo` records the actual wall-clock `Build-Date`, so
  two clean builds cannot produce identical `.buildinfo` (and `.changes`
  embeds the buildinfo checksum) even when every `.deb`, `.ddeb`, `.dsc`
  and source tarball is byte-identical. The reproducibility comparator
  excludes those metadata files and compares actual package artifacts.
- Fedora's default crypto policy sets `rh-allow-sha1-signatures = no`.
  Legacy DSA-SHA1 interoperability fixtures in `%check` fail unless the
  provider allows SHA-1 signing; the RPM specs export a temporary
  `OPENSSL_CONF` that includes `/etc/ssl/openssl.cnf` and overrides
  `[evp_properties] rh-allow-sha1-signatures = yes` for CTest only. Keep
  the `%ctest` line itself unchanged for static contracts and do not change
  the package's runtime crypto policy; document the runtime opt-in.
- Official Arch and Artix container images set pacman `NoExtract` rules for
  `/usr/share/doc`, `/usr/share/man` and `/usr/share/info`. Package
  validation must verify those paths through `pacman -Ql`/`pacman -Qlp`
  ownership while still checking extracted binaries, configuration,
  certificates, sysusers/tmpfiles and service assets on disk. Use portable
  POSIX ERE for shell-shebang detection (GNU grep rejects `(?:...)` and
  warns `? at start of expression`, silently skipping `sh -n`); keep s6
  `execlineb` scripts out of `sh -n`.
- Fedora rpmlint flags the unowned runtime `/var/log/i2pd` logrotate
  target, deprecated `%{_sourcedir}` in `%prep`, and technical words in
  summaries/descriptions; rpmlint 2.8 marks those spellings as errors while
  rawhide 2.10 downgrades them to warnings and reports any now-unused filter
  as `E: unused-rpmlintrc-filter`. Derive the source directory from
  `%{SOURCE0}` (`cd "$(dirname "%{SOURCE0}")"`), keep `i2pd.rpmlintrc` for
  only the intentional runtime logrotate path, avoid technical spellings in
  summaries/descriptions instead of filtering them, and do not feed a large
  text variable as a grep filename operand (use a here-string). Give the
  concurrent Fedora 44/45/Rawhide RPM and Mock jobs generous timeouts
  (3.5-hour container/5-hour job); Fedora LTO and Mock builds exceeded 75/100
  minutes under contention while sibling runs succeeded. Arch/Artix rows
  build and test the base package, then a dotted-pkgrel upgrade package;
  skipping the repeated test build (`--nocheck` plus a rendered
  `BUILD_TESTING=OFF`) reduces the second LTO compile while preserving the
  installed payload. The container budget is 4.5 hours (5-hour job) because
  Arch systemd rows were slower than Artix rows and otherwise hit exit 124
  near the end of the upgrade build while sibling rows completed.
  `tests/check-services.cmake` also pins required status phrases in
  `docs/packaging/INIT-SYSTEMS.md` (including `Implemented / static`,
  `Pending CI compilation`, `Pending CI tests` and lower-case `pending`);
  update validation prose without removing those contract tokens or adding
  the forbidden `validated by CI`/`live validation passed` phrases.
  Apply `BUILD_TESTING=OFF` only to recipes that actually contain
  `-DBUILD_TESTING=ON` (init-only PKGBUILDs have no build step), retry
  transient Arch/Artix mirror failures in bounded `pacman_install` loops,
  and drain chained `io_context` posts in tests with a bounded poll loop
  (`tests/io-context-drain.h`) because Arch Boost.Asio 1.92 does not finish
  `AsyncClose`→`Close`→`Terminate` in one `poll()` call.

- December 2026 audit fixes: Arch/Artix TUI split depends on
  `hicolor-icon-theme`, recipes declare `options=('!debug')` and map build
  prefixes to a stable `/usr/src/openi2pd`; `arch-build-test.sh` fails on
  namcap `E:`, excessive warnings, package-set drift, or embedded temporary
  paths and has `--self-test`. Debian metadata uses a standalone Apache-2.0
  DEP-5 paragraph, no obsolete `Testsuite: autopkgtest`, top-changelog
  maintainer identity matching, aligned Boost 1.81 floors, and deterministic
  policy-rc.d/NEWS upgrade fixtures. Internal parity tables stay outside the Documentation component.
  Homebrew evidence from `51614061005` built the published v4.1.0 archive, not
  current-tree source; Lintian/namcap/rpmlint external notices remain classified
  separately.

## Do not

- Do not compile, build a package, run `lintian`, `autopkgtest`, `systemctl`,
  `rcctl`, `runit`, `s6`, Docker, project scripts, validators or compiler
  `-fsyntax-only` locally. Prepare compile-free structural checks for
  manual-only CI and use only static source inspection and read-only Git
  checks locally.
- Do not change binary/config/data paths without a migration and
  compatibility test.
- Do not weaken service hardening, sandbox paths, user separation or file
  permissions.
- Do not claim package/service validation from a manifest inspection.
- Keep every workflow, including the compile-free `agent-maintenance.yml`
  gate, manual-only (`workflow_dispatch`; `workflow_call` only in dedicated
  reusable workflows invoked manually). Use `openi2pd-ci` for workflow trigger policy
  and validation.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- Keep `services-static`, `packaging-static`, `tests/check-services.cmake` and
  `tests/check-packaging.cmake` coherent. The packaging workflow's
  `service-install-matrix` job configures each manager (including dinit) and
  installs only the `Service` component, asserting the documented paths, the
  absence of `notification-fd`, and rejection of only the Upstart sample.
- Prepare/retain the packaging workflows: Debian binary packages, lintian,
  autopkgtest (`apparmor_parser -Q -T` for both profiles,
  `desktop-file-validate`, docs/man and split assertions), Debian derivatives
  (Ubuntu 24.04/26.04/26.10, Devuan autopkgtest request, universe assertion,
  optional upgrade lanes), Arch/Artix stable+git recipes with generated
  `.SRCINFO` comparison, RPM/static checks, pinned bootc/TCG lanes and each
  service-manager smoke where runnable. Run
  `scripts/packaging/check-packaging-inventory.pl`,
  `tools/tests/packaging-inventory.t`, `update-packaging-metadata.pl --check`,
  `check-doc-links.pl`, `check-doc-nav.pl`, `check-workflows.pl` and the
  packaging checkers in the manual static jobs; keep dynamic lanes pending
  until a manual run passes, and record exact historical run failures/fixes
  in `.agents/audits/ci.md`/`.agents/audits/build-regressions/BUILD-REGRESSIONS.md` without inventing outcomes.
  No AUR, COPR, PPA, Arch/Artix/Fedora repository or bottle publication is
  allowed without explicit authorization in the active prompt for that
  specific publication; authorization does not carry over.
- Check `systemd-analyze verify`, start/stop/restart/status/reload, pidfile,
  tmpfiles, user/group and no-duplicate-daemon behavior.
- Verify package contents with `dpkg -L`/manifest inspection and that
  `i2pd-tui` installs no service or `/etc` policy.
- Record the exact [CI policy](../../workflows/CI-POLICY.md#tracking-states) tracking state and state which validations were
  not run; package/service results remain pending until the manual job passes.

- Alpine no longer publishes a `miniupnpc-static` package. `miniupnpc-dev`
  already contains `/usr/lib/libminiupnpc.a`, which the `WITH_STATIC` finder
  selects; do not re-add a separate static subpackage.
- Inside a quoted CMake argument, `[`/`]` are literal. Escaping them as `\[`
  is an invalid escape and makes the assertion search for different text;
  only `\"`, `\$` and `\\` need escaping for this kind of contract.

- The documentation install rule must include `PATTERN "*.txt"` alongside the
  Markdown/image patterns so `docs/assets/branding/terminal/*.txt` are installed;
  otherwise `openi2pd-doc` ships an empty directory and namcap's zero-warning
  budget fails the Arch/Artix package jobs.
- Namcap 3.6 run as root resolves `#!/usr/bin/env perl` through `/usr/sbin`
  (a symlink to `/usr/bin` on Arch) and reports `perl` as uninstalled/not
  needed (FS#66430); invoke `/usr/bin/namcap` with `PATH=/usr/bin:/bin`.
  Namcap cannot see Artix pacman hook or data-only split package
  relationships, so classify only exact package-scoped `esysusers`/`etmpfiles`
  warnings for the base recipes and the `openi2pd`/manager dependency warnings
  for `openi2pd-tui`/`openi2pd-git-tui` and the init packages; keep all other
  warnings against the strict budget, declare `bash` for runit `/bin/sh`
  scripts, and test accepted, wrong-package and unknown-warning rejection in
  `--self-test`.
- `tools/test-perl-install.cmake` installs `Tools`; when
  `I2PD_INSTALL_DOCS=ON` the shared `LICENSE.i2pd-tools` belongs to
  `Documentation`, so the test must install that component too before checking
  attribution. Never install two components that both own the same destination
  from separate rules.
- CI artifact uploads must stay inside `GITHUB_WORKSPACE`; `upload-artifact`
  v4 skips absolute paths such as `/tmp/static-file`.
- Linux static-musl, Docker/OCI, Homebrew and Guix CMake invocations must
  explicitly pass `-DWITH_HARDENING=ON`; checks in `check-packaging.cmake`
  pin all four. Distribution/static scripts must not silently drop project
  fortification/PIE/RELRO defaults.
- IRC examples keep destination identities separate: ILITA uses
  `irc-keys.dat` on local port `6668`, Irc2P uses `irc-irc2p-keys.dat` on
  `6669` in desktop and Android assets; packaging/Android checkers reject
  shared key files or colliding ports.
- SysVinit `prepare_directory` validates an existing directory's owner
  (`$I2PD_USER`), group (`$I2PD_GROUP`) and exact `0700`/`700` mode instead
  of accepting it; keep `debian/i2pd.init` (symlink) identical. SELinux
  guide installation examples must match the published package version
  (4.3.1), not obsolete earlier RPM examples.
- `check_irc_example` in `tests/check-packaging.cmake` must parse the
  commented example format (optional leading whitespace and one optional `#`
  per line before `[section]`/keys), reject duplicate keys/sections and
  reused identity files, and keep positive/negative fixtures. The Windows
  MSYS2 staging step resolves `ldd`/`cygpath`/`realpath` paths, stages the
  canonical `/clang64/bin` closure, verifies copies and checks PE imports;
  `check-ci-runtime-contracts.cmake` pins `CREATE_UNICODE_ENVIRONMENT` and
  the minimal environment/CWD for both CreateProcess variants. Keep
  `2b9d7aec32d0` present/adapted in the upstream ledger (Streaming saved
  packets bounded to 64 per stream).
- Debian Lintian overrides are scoped by binary package: an
  `i2pd-tui:` tag belongs in `debian/i2pd-tui.lintian-overrides`, not the
  daemon's `i2pd.lintian-overrides`. `debugedit` may report unknown DWARF
  forms during `dh_strip`; classify the command's exit and later package
  diagnostics before treating that message as the failure cause.

## Tracking

Use `BUILD`/`DEPS` or packaging-specific IDs and the native-service/packaging
increment rows. Record package names, service manager, paths, tests and the
exact CI/host lane. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Package and service matrix](references/package-matrix.md)
- [Service management](../../../docs/service-management.md)
- [Build system](../../../docs/build-system.md)
- [Global policy](../../../AGENTS.md)

Generate package checksums after staging and record the exact run and
source revision. Run static build and packaging containers by their
resolved image IDs and retain registry digests. A failure-time upload
contains evidence, so check the workflow result before treating an
artifact as a release candidate.

Check invoke-rc.d flags against the generated Pre-Depends field in the
same control archive. The debhelper substitution can be empty even
when the generated maintainer scripts pass --skip-systemd-native.
The static musl package installs the same systemd/init integration and
therefore also needs `init-system-helpers (>= 1.54~)` in `Pre-Depends`,
pinned by `tests/check-packaging.cmake` alongside the main package.

When checking a static ELF with `file`, accept both `statically linked`
and `static-pie linked`; pin both spellings in the workflow and the
packaging checker so a non-PIE build is not rejected.

`contrib/static/debian/copyright-bundled` is appended to the static
package's DEP-5 `debian/copyright`; it must keep the required `Files`,
`Copyright`, combined `License` and matching stand-alone license stanza
and list every bundled component. The static RPM branch/spec remains a
maintained but unvalidated path outside the current manual packaging job
and is not a published release artifact unless a dedicated CI lane is
added and evidence recorded.

Static package metadata keeps optional runtime integrations declared:
`contrib/static/debian/control` recommends `ca-certificates, logrotate`,
while `contrib/static/i2pd.spec` requires `logrotate` and recommends
`ca-certificates`. Keep `tests/check-packaging.cmake` assertions aligned and
do not present package-build or install validation as current runtime
evidence.
