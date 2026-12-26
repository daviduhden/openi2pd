<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/GUIX.

Documents the GNU Guix package and Shepherd service templates, preserved
identities and pending validation.
-->

# GNU Guix templates

The GNU Guix templates live under [`contrib/guix/`](../../contrib/guix):
[`openi2pd.scm`](../../contrib/guix/openi2pd.scm) contains the package
template and [`openi2pd-service.scm`](../../contrib/guix/openi2pd-service.scm)
defines a Guix System service type. They target openi2pd 4.2.0 as local
templates, not as a published Guix channel, substitute server or
upstream Guix package.

The templates are **Implemented / static**, **Pending CI compilation**
and **Pending CI tests**. No `guix build`, `guix system`, Shepherd
service start or channel publication has run for this revision. The
historical 4.1.0 release evidence in the
[4.1.0 readiness register](../release/4.1.0-readiness.md) does not
validate these templates or create a new release.

## Package template

`openi2pd.scm` defines `openi2pd-package` and exports `openi2pd`.
It uses `cmake-build-system` with explicit `-GNinja` and a `ninja`
native input, `#:tests? #f`, and a local-file source default for this
checkout with version `"4.2.0"`. Callers with a verified source archive
pass their own `source` and `version` to `openi2pd-package`; no base32
hash, origin fetcher or lockfile is invented or checked in.

The configure flags pass `WITH_LIBRARY=OFF`, `WITH_BINARY=ON`,
`WITH_UPNP=ON`, `WITH_TORRENTS=ON`, `I2PD_BUILD_TUI=ON`,
`I2PD_BUILD_TOOLS=ON`, `I2PD_INSTALL_DOCS=ON`,
`I2PD_INSTALL_CONFIG=OFF` and `-DI2PD_SERVICE_MANAGER=none`. The
package therefore installs only store paths and does not install
configuration, service units, users or `/var` state. Its declared
license is `bsd-3-clause`; the module imports the package from the
`(openi2pd)` module on the Guile load path.

A local build command, run only in a disposable Guix environment or
authorized manual CI, is:

```sh
guix build -L contrib/guix openi2pd
```

The exact load-path and package-selection spelling depends on how the
local file is installed and is unvalidated here. If the default
local-file source does not resolve on the target system, pass an
explicit verified source instead of adding a fabricated hash.

## Service type and Shepherd contract

`openi2pd-service.scm` exports `openi2pd-service-type` and
`openi2pd-configuration`. It extends `shepherd-root-service-type` with
a `shepherd-service` providing `i2pd`, requires `networking` and
`user-processes`, and declares the `i2pd` user/group through the
account service and `0700` directories through an activation
expression. The service is not enabled by installing the package; it
is used only when explicitly declared in the Guix System
`operating-system` services list.

The service runs as `i2pd:i2pd` with the foreground command
`--service --foreground`, `/etc/i2pd/i2pd.conf`,
`/etc/i2pd/tunnels.conf`, `/etc/i2pd/tunnels.conf.d`, the package's
`share/i2pd/certificates`, data directory `/var/lib/i2pd`, pidfile
`/run/i2pd/i2pd.pid` and `--log=syslog`, a private creation mask and
`LC_ALL=C`. The data, run and log directories are created with mode
`0700` for `i2pd`. Configuration files under `/etc/i2pd` remain
operator-managed; this template does not install a configuration file
or service definition into `/etc`, and it has no automatic-enable
installation hook.

The Shepherd stop action is `make-kill-destructor SIGINT` with
`#:grace-period 660`, matching the daemon's 600-second transit drain
plus a 60-second shutdown margin. GNU Shepherd signals the service
process group, so the IPC workers also receive `SIGINT` directly; the
router still performs its ordered stop, but this is not equivalent to
systemd's main-process-only `KillMode=mixed`. Use the systemd/OpenRC
definitions when a strict main-process-only stop is required. There is
no readiness protocol and no claim that a successful start means the
router joined the network.

Example operating-system declaration (not validated on a real Guix
System):

```scheme
(use-modules (openi2pd-service))

(operating-system
  ;; ... existing fields ...
  (services
   (append
    (list (service openi2pd-service-type
                   (openi2pd-configuration)))
    %base-services)))
```

Place a reviewed `i2pd.conf` and tunnel configuration under `/etc/i2pd`
(often managed by an explicit Guix `etc-service-type` entry) before
starting. Preserve the technical identifiers `i2pd`, `i2pd-tui`,
`/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`, `/var/log/i2pd`,
`/usr/share/i2pd` service data conventions and the `i2pd` account; the
alternative `/etc/openi2pd` path is not introduced. Back up keys,
netDb, torrent state and sensitive opt-in state such as
`i2pcontrol.passwd` and `sybil-analysis/` blocklist/reports privately.

## Pending evidence

Pending validation includes Guix module compilation/import, local and
verified-archive package builds, Guix System image generation and VM
boot, Shepherd service start/stop/restart, the 660-second process-group
stop caveat, activation directory ownership/mode, configuration paths,
upgrade/reconfigure behavior and a conflict check with any upstream
Guix `i2pd` package or service. No result is claimed for the current
revision.
