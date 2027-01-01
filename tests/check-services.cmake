# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: check services.
#
# Compile-free source contract for the init-system service files and the
# service-management documentation. The checks describe supervision,
# stop and restart semantics; they never start a service, inspect a live
# process or call an external binary.
#

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

function(read_required path out_var)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "Missing canonical service file: ${path}")
  endif()
  file(READ "${path}" contents)
  set(${out_var} "${contents}" PARENT_SCOPE)
endfunction()

function(require_text text needle description)
  string(FIND "${text}" "${needle}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${description}: missing '${needle}'")
  endif()
endfunction()

function(forbid_text text needle description)
  string(FIND "${text}" "${needle}" position)
  if(NOT position EQUAL -1)
    message(FATAL_ERROR "${description}: forbidden '${needle}'")
  endif()
endfunction()

function(require_any text description)
  foreach(needle IN LISTS ARGN)
    string(FIND "${text}" "${needle}" position)
    if(NOT position EQUAL -1)
      return()
    endif()
  endforeach()
  message(FATAL_ERROR "${description}: none of '${ARGN}' found")
endfunction()

# Exact-value files (down-signal, timeout-kill, type, ...) must contain
# one line and nothing else. A comment or a longer word must not satisfy
# them.
function(require_exact_value path expected description)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "${description}: missing file ${path}")
  endif()
  file(STRINGS "${path}" lines)
  list(LENGTH lines count)
  if(NOT count EQUAL 1)
    message(FATAL_ERROR "${description}: expected exactly one line, got ${count}")
  endif()
  list(GET lines 0 value)
  string(STRIP "${value}" value)
  if(NOT value STREQUAL expected)
    message(FATAL_ERROR "${description}: expected '${expected}', got '${value}'")
  endif()
endfunction()

function(require_single_line text token description)
  string(FIND "${text}" "${token}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${description}: missing '${token}'")
  endif()
  string(REGEX MATCHALL "${token}" matches "${text}")
  list(LENGTH matches count)
  if(NOT count EQUAL 1)
    message(FATAL_ERROR "${description}: '${token}' must appear once, found ${count}")
  endif()
endfunction()

# Compare the daemon argv between the plain s6 and s6-rc definitions.
# Comments and line continuations are normalised so the two trees cannot
# drift apart.
function(daemon_argv text out_var)
  string(REGEX REPLACE ".*/usr/bin/i2pd" "/usr/bin/i2pd" tail "${text}")
  string(REGEX REPLACE "[ \t\r\n]+" " " tail "${tail}")
  string(REPLACE "\\ " " " tail "${tail}")
  string(STRIP "${tail}" tail)
  set(${out_var} "${tail}" PARENT_SCOPE)
endfunction()

set(systemd_unit "${PROJECT_ROOT}/contrib/i2pd.service")
set(debian_systemd "${PROJECT_ROOT}/debian/i2pd.service")
set(systemd_sysusers "${PROJECT_ROOT}/contrib/sysusers.d/i2pd.conf")
set(systemd_tmpfiles "${PROJECT_ROOT}/contrib/tmpfiles.d/i2pd.conf")
set(debian_tmpfiles "${PROJECT_ROOT}/debian/i2pd.tmpfiles")
set(sysvinit_script "${PROJECT_ROOT}/contrib/sysvinit/i2pd")
set(debian_sysvinit "${PROJECT_ROOT}/debian/i2pd.init")
set(openrc_script "${PROJECT_ROOT}/contrib/openrc/i2pd.openrc")
set(openrc_conf "${PROJECT_ROOT}/contrib/openrc/conf.d/i2pd")
set(runit_run "${PROJECT_ROOT}/contrib/runit/i2pd/run")
set(runit_finish "${PROJECT_ROOT}/contrib/runit/i2pd/finish")
set(runit_log_run "${PROJECT_ROOT}/contrib/runit/i2pd/log/run")
set(runit_log_config "${PROJECT_ROOT}/contrib/runit/i2pd/log/config")
set(s6_run "${PROJECT_ROOT}/contrib/s6/i2pd/run")
set(s6_finish "${PROJECT_ROOT}/contrib/s6/i2pd/finish")
set(s6_down_signal "${PROJECT_ROOT}/contrib/s6/i2pd/down-signal")
set(s6_timeout_kill "${PROJECT_ROOT}/contrib/s6/i2pd/timeout-kill")
set(s6_timeout_finish "${PROJECT_ROOT}/contrib/s6/i2pd/timeout-finish")
set(s6rc_type "${PROJECT_ROOT}/contrib/s6-rc/source/i2pd/type")
set(s6rc_run "${PROJECT_ROOT}/contrib/s6-rc/source/i2pd/run")
set(s6rc_finish "${PROJECT_ROOT}/contrib/s6-rc/source/i2pd/finish")
set(s6rc_deps "${PROJECT_ROOT}/contrib/s6-rc/source/i2pd/dependencies.d")
set(s6rc_down_signal "${PROJECT_ROOT}/contrib/s6-rc/source/i2pd/down-signal")
set(s6rc_timeout_kill "${PROJECT_ROOT}/contrib/s6-rc/source/i2pd/timeout-kill")
set(s6rc_timeout_finish "${PROJECT_ROOT}/contrib/s6-rc/source/i2pd/timeout-finish")
set(shepherd_script "${PROJECT_ROOT}/contrib/shepherd/i2pd.scm")
set(shepherd_readme "${PROJECT_ROOT}/contrib/shepherd/README.md")
set(upstart_job "${PROJECT_ROOT}/contrib/upstart/i2pd.upstart")
set(dinit_service "${PROJECT_ROOT}/contrib/dinit/i2pd")
set(dinit_readme "${PROJECT_ROOT}/contrib/dinit/README.md")
set(openrc_readme "${PROJECT_ROOT}/contrib/openrc/README.md")
set(runit_readme "${PROJECT_ROOT}/contrib/runit/README.md")
set(s6_readme "${PROJECT_ROOT}/contrib/s6/README.md")
set(s6rc_readme "${PROJECT_ROOT}/contrib/s6-rc/README.md")
set(sysvinit_readme "${PROJECT_ROOT}/contrib/sysvinit/README.md")
set(openbsd_rc "${PROJECT_ROOT}/contrib/openbsd/i2pd.rc")
set(openbsd_login "${PROJECT_ROOT}/contrib/openbsd/i2pd.login")
set(openbsd_conf "${PROJECT_ROOT}/contrib/openbsd/i2pd.conf")
set(openbsd_port_make "${PROJECT_ROOT}/contrib/openbsd/port/Makefile")
set(openbsd_port_install "${PROJECT_ROOT}/contrib/openbsd/port/install-examples.sh")
set(openbsd_plist "${PROJECT_ROOT}/contrib/openbsd/port/PLIST")
set(openbsd_descr "${PROJECT_ROOT}/contrib/openbsd/port/pkg/DESCR")
set(service_doc "${PROJECT_ROOT}/docs/service-management.md")
set(init_systems_doc "${PROJECT_ROOT}/docs/packaging/INIT-SYSTEMS.md")
set(top_cmake "${PROJECT_ROOT}/build/CMakeLists.txt")
set(systemd_readme "${PROJECT_ROOT}/contrib/systemd/README.md")
set(nix_module "${PROJECT_ROOT}/contrib/nix/nixos-module.nix")
set(guix_service "${PROJECT_ROOT}/contrib/guix/openi2pd-service.scm")

read_required("${systemd_unit}" systemd_text)
read_required("${debian_systemd}" debian_systemd_text)
read_required("${systemd_sysusers}" systemd_sysusers_text)
read_required("${systemd_tmpfiles}" systemd_tmpfiles_text)
read_required("${debian_tmpfiles}" debian_tmpfiles_text)
read_required("${sysvinit_script}" sysvinit_text)
read_required("${debian_sysvinit}" debian_sysvinit_text)
read_required("${openrc_script}" openrc_text)
read_required("${openrc_conf}" openrc_conf_text)
read_required("${runit_run}" runit_run_text)
read_required("${runit_finish}" runit_finish_text)
read_required("${runit_log_run}" runit_log_text)
read_required("${runit_log_config}" runit_log_config_text)
read_required("${s6_run}" s6_run_text)
read_required("${s6_finish}" s6_finish_text)
read_required("${s6rc_type}" s6rc_type_text)
read_required("${s6rc_run}" s6rc_run_text)
read_required("${s6rc_finish}" s6rc_finish_text)
read_required("${shepherd_script}" shepherd_text)
read_required("${shepherd_readme}" shepherd_readme_text)
read_required("${upstart_job}" upstart_text)
read_required("${dinit_service}" dinit_text)
read_required("${dinit_readme}" dinit_readme_text)
read_required("${openrc_readme}" openrc_readme_text)
read_required("${runit_readme}" runit_readme_text)
read_required("${s6_readme}" s6_readme_text)
read_required("${s6rc_readme}" s6rc_readme_text)
read_required("${sysvinit_readme}" sysvinit_readme_text)
read_required("${openbsd_rc}" openbsd_rc_text)
read_required("${openbsd_login}" openbsd_login_text)
read_required("${openbsd_conf}" openbsd_conf_text)
read_required("${openbsd_port_make}" openbsd_port_make_text)
read_required("${openbsd_port_install}" openbsd_port_install_text)
read_required("${openbsd_plist}" openbsd_plist_text)
read_required("${openbsd_descr}" openbsd_descr_text)
read_required("${service_doc}" service_doc_text)
read_required("${init_systems_doc}" init_systems_doc_text)
read_required("${top_cmake}" top_cmake_text)
read_required("${systemd_readme}" systemd_readme_text)
read_required("${nix_module}" nix_module_text)
read_required("${guix_service}" guix_service_text)

# No service file may request the removed self-daemonising mode, claim
# notification readiness or assert full privilege separation. Those
# properties stay with the supervisor/service manager and the native IPC
# workers.
foreach(service_name IN ITEMS
    "systemd unit" "sysvinit script" "OpenRC script" "OpenRC conf.d"
    "runit run" "runit finish" "runit log/run" "s6 run" "s6 finish"
    "s6-rc type" "s6-rc run" "s6-rc finish" "shepherd script" "upstart job"
    "dinit service" "openbsd rc.d")
  if(service_name STREQUAL "systemd unit")
    set(service_text "${systemd_text}")
  elseif(service_name STREQUAL "sysvinit script")
    set(service_text "${sysvinit_text}")
  elseif(service_name STREQUAL "OpenRC script")
    set(service_text "${openrc_text}")
  elseif(service_name STREQUAL "OpenRC conf.d")
    set(service_text "${openrc_conf_text}")
  elseif(service_name STREQUAL "runit run")
    set(service_text "${runit_run_text}")
  elseif(service_name STREQUAL "runit finish")
    set(service_text "${runit_finish_text}")
  elseif(service_name STREQUAL "runit log/run")
    set(service_text "${runit_log_text}")
  elseif(service_name STREQUAL "s6 run")
    set(service_text "${s6_run_text}")
  elseif(service_name STREQUAL "s6 finish")
    set(service_text "${s6_finish_text}")
  elseif(service_name STREQUAL "s6-rc type")
    set(service_text "${s6rc_type_text}")
  elseif(service_name STREQUAL "s6-rc run")
    set(service_text "${s6rc_run_text}")
  elseif(service_name STREQUAL "s6-rc finish")
    set(service_text "${s6rc_finish_text}")
  elseif(service_name STREQUAL "upstart job")
    set(service_text "${upstart_text}")
  elseif(service_name STREQUAL "dinit service")
    set(service_text "${dinit_text}")
  elseif(service_name STREQUAL "openbsd rc.d")
    set(service_text "${openbsd_rc_text}")
  else()
    set(service_text "${shepherd_text}")
  endif()
  foreach(forbidden IN ITEMS
      "i2pd-mail"
      "i2pd-irc"
      "--daemon"
      "sd_notify"
      "NOTIFY_SOCKET"
      "Type=notify"
      "READY=1"
      "notification-fd"
      "full privilege separation"
      "fully privilege-separated"
      "complete privilege separation")
    forbid_text("${service_text}" "${forbidden}" "${service_name}")
  endforeach()
endforeach()

# systemd: foreground Type=exec with journal-backed output, a bounded
# stop window and a strict but writable sandbox. Directory ownership is
# delegated to State/Runtime/LogsDirectory so the unit does not depend
# on tmpfiles order.
foreach(required IN ITEMS
    "Type=exec"
    "ExecStart="
    "ExecReload=/bin/kill -HUP $MAINPID"
    "Documentation=man:i2pd(1)"
    "Wants=network-online.target"
    "After=network-online.target"
    "User=i2pd"
    "Group=i2pd"
    "StateDirectory=i2pd"
    "StateDirectoryMode=0700"
    "RuntimeDirectory=i2pd"
    "RuntimeDirectoryMode=0700"
    "LogsDirectory=i2pd"
    "LogsDirectoryMode=0700"
    "WorkingDirectory=/var/lib/i2pd"
    "UMask=0077"
    "NoNewPrivileges=yes"
    "ProtectKernelLogs=yes"
    "MemoryDenyWriteExecute=yes"
    "RestrictAddressFamilies=AF_UNIX AF_INET AF_INET6 AF_NETLINK"
    "ProtectSystem=strict"
    "ReadWritePaths=/var/lib/i2pd /run/i2pd"
    "ProtectHome=yes"
    "PrivateTmp=yes"
    "RestrictNamespaces=yes"
    "CapabilityBoundingSet="
    "Environment=OPENI2PD_RESTART=systemd-v1"
    "SuccessExitStatus=75"
    "RestartForceExitStatus=75"
    "Restart=on-failure"
    "RestartSec=5s"
    "StartLimitIntervalSec=300"
    "StartLimitBurst=5"
    "LimitNOFILE=8192"
    "StandardOutput=journal"
    "StandardError=journal"
    "SyslogIdentifier=open-i2pd"
    "KillSignal=SIGINT"
    "KillMode=mixed"
    "TimeoutStopSec=660"
    "SendSIGKILL=yes"
    "WantedBy=multi-user.target"
    "--service"
    "--foreground"
    "--pidfile=/run/i2pd/i2pd.pid"
    "--log=stdout")
  require_text("${systemd_text}" "${required}" "systemd unit")
endforeach()
require_single_line("${systemd_text}" "Type=exec" "systemd unit")
require_single_line("${systemd_text}" "ExecStart=" "systemd unit")
require_single_line("${systemd_text}" "CapabilityBoundingSet=" "systemd unit")
foreach(forbidden IN ITEMS "Type=forking" "Type=notify" "Type=simple" "Alias="
    "KillMode=control-group" "KillMode=process"
    "PrivateDevices=yes" "SystemCallFilter=" "ConfigurationDirectory=openi2pd")
  forbid_text("${systemd_text}" "${forbidden}" "systemd unit")
endforeach()
# The comments explain why these directives are deliberately omitted, so
# reject any assignment form with optional whitespace rather than only
# the canonical spelling above.
foreach(pattern IN ITEMS
    "PrivateDevices[ \t]*=[ \t]*yes"
    "SystemCallFilter[ \t]*="
    "ConfigurationDirectory[ \t]*=[ \t]*openi2pd")
  string(REGEX MATCH "${pattern}" forbidden_match "${systemd_text}")
  if(NOT forbidden_match STREQUAL "")
    message(FATAL_ERROR
      "systemd unit matches forbidden directive pattern '${pattern}': "
      "'${forbidden_match}'")
  endif()
endforeach()
foreach(required IN ITEMS
    "contrib/i2pd.service"
    "i2pd.service"
    "ReadWritePaths"
    "ExecStart="
    "--log=stdout"
    "privsep.log"
    "RestrictAddressFamilies"
    "AF_NETLINK"
    "SELinux"
    "i2pd-selinux"
    "docs/packaging/SELINUX.md")
  require_text("${systemd_readme_text}" "${required}" "systemd README")
endforeach()
require_text("${systemd_sysusers_text}" "u i2pd" "systemd sysusers")
require_text("${systemd_sysusers_text}" "/usr/sbin/nologin" "systemd sysusers")
foreach(directory IN ITEMS "/var/lib/i2pd" "/run/i2pd" "/var/log/i2pd")
  require_text("${systemd_tmpfiles_text}" "${directory}" "systemd tmpfiles")
endforeach()
require_text("${debian_tmpfiles_text}" "/var/lib/i2pd 0700 i2pd i2pd" "Debian tmpfiles")
# The packaged unit and the Debian copy must not drift.
if(NOT systemd_text STREQUAL debian_systemd_text)
  message(FATAL_ERROR "debian/i2pd.service differs from contrib/i2pd.service")
endif()

# SysV: LSB metadata, start-stop-daemon privilege dropping, an
# identity-checked pidfile, a verified stop and a real force-reload. The
# script must expose the full action set expected by policy tooling.
# Service control requires root because /run/i2pd is created on each root
# start; non-root start/stop/reload calls are refused.
foreach(required IN ITEMS
    "### BEGIN INIT INFO"
    "### END INIT INFO"
    "# Provides:          i2pd"
    "# Required-Start:    $local_fs $remote_fs $network"
    "# Should-Start:      $syslog"
    "# Default-Start:     2 3 4 5"
    "# Default-Stop:      0 1 6"
    "start-stop-daemon"
    "--background"
    "--chuid"
    "--oknodo"
    "--retry=INT/660/KILL/5"
    "umask 0077"
    [=[while [ "${1%/}" != "$1" ]]=]
    [=[[ ! -L "$1" ] || return 1]=]
    [=[if [ -d "$1" ]; then]=]
    [=[_dir_uid=$(stat -c '%u' -- "$1" 2>/dev/null) || return 1]=]
    [=[_dir_gid=$(stat -c '%g' -- "$1" 2>/dev/null) || return 1]=]
    [=[_dir_mode=$(stat -c '%a' -- "$1" 2>/dev/null) || return 1]=]
    [=[[ "$_dir_uid" = "$(id -u "$I2PD_USER" 2>/dev/null)" ] || return 1]=]
    [=[[ "$_dir_gid" = "$(id -g "$I2PD_GROUP" 2>/dev/null)" ] || return 1]=]
    [=[case "$_dir_mode" in]=]
    "700|0700)"
    [=[*) return 1 ;;]=]
    [=[prepare_directory "$_log_dir" || return 1]=]
    [=[--log=file --logfile="$I2PD_LOGFILE"]=]
    "ulimit -n"
    "pid_matches_daemon"
    "/proc/$_pid/exe"
    "set -f"
    "set +f"
    "log_daemon_msg()"
    "log_success_msg()"
    "shellcheck disable=SC2317,SC2329"
    "force-reload)"
    "status)"
    "--foreground"
    "--service"
    "--pidfile=\"$I2PD_PIDFILE\""
    "Only root can start $NAME"
    "Only root can stop $NAME"
    "Only root can reload $NAME")
  require_text("${sysvinit_text}" "${required}" "sysvinit script")
endforeach()
forbid_text("${sysvinit_text}" "Only root or \$I2PD_USER can start"
  "sysvinit script must reject non-root control explicitly")
forbid_text("${sysvinit_text}" [=[[ ! -d "$1" ] || return 0]=]
  "sysvinit must validate an existing private directory instead of trusting it")
foreach(token IN ITEMS "install_owned_file" "install -m 0600" [=[/dev/null "$I2PD_LOGFILE"]=])
  forbid_text("${sysvinit_text}" "${token}"
    "the daemon must open its own log after the SysV privilege drop")
endforeach()
foreach(action IN ITEMS "start)" "stop)" "restart)" "status)" "reload)")
  require_text("${sysvinit_text}" "${action}" "sysvinit script")
endforeach()
require_text("${sysvinit_text}" "1 | true | yes) I2PD_ENABLED=yes ;;" "sysvinit script")
require_text("${sysvinit_text}" [=['' | *[!0-9]* | 0*) return 1 ;;]=]
  "sysvinit read_pid must reject zero and non-canonical PID strings")
require_text("${sysvinit_text}" [=[_daemon_real=$(readlink -f "$DAEMON" 2>/dev/null) || return 1]=]
  "sysvinit executable resolution must fail closed")
forbid_text("${sysvinit_text}" [=[_daemon_real=$(readlink -f "$DAEMON" 2>/dev/null) || return 0]=]
  "sysvinit must not accept an unresolved daemon path")
require_text("${sysvinit_text}" "0) log_action_msg" "sysvinit script")
require_text("${sysvinit_text}" "1) log_failure_msg" "sysvinit script")
require_text("${sysvinit_text}" "3) log_action_msg" "sysvinit script")
foreach(required IN ITEMS "require root" "Devuan" "SysVinit")
  require_text("${sysvinit_readme_text}" "${required}" "sysvinit README")
endforeach()
if(NOT sysvinit_text STREQUAL debian_sysvinit_text)
  message(FATAL_ERROR "debian/i2pd.init differs from contrib/sysvinit/i2pd")
endif()

# OpenRC: supervise-daemon with privilege dropping, a checked directory
# setup, a parsed retry grammar and a respawn budget matching systemd.
foreach(required IN ITEMS
    "openrc-run"
    "supervise-daemon"
    "command_user=\"\${I2PD_USER}:\${I2PD_GROUP}\""
    "directory=\"\${I2PD_DATADIR}\""
    "respawn_delay=5"
    "respawn_max=5"
    "respawn_period=300"
    "rc_ulimit:=-n 8192"
    "retry:=SIGINT/660"
    "retry:=SIGTERM/660"
    "stopsig:=SIGTERM"
    "unset stopsig"
    "umask=0077"
    "required_files=\"\${I2PD_CONF} \${I2PD_TUNCONF}\""
    "required_dirs=\"\${I2PD_TUNNELSDIR}\""
    "checkpath -d -m 0700"
    "output_log="
    "error_log="
    "need localmount"
    "use net"
    "use logger"
    "supervise-daemon \"\${RC_SVCNAME}\" --signal HUP"
    "supervise-daemon \"\${RC_SVCNAME}\" --signal USR1"
    "--foreground"
    "--service")
  require_text("${openrc_text}" "${required}" "OpenRC script")
endforeach()
foreach(forbidden IN ITEMS
    "supervise-daemon --signal HUP"
    "supervise-daemon --signal USR1")
  forbid_text("${openrc_text}" "${forbidden}" "OpenRC script option order")
endforeach()
# OpenRC's supervise_start warns when retry and stopsig are both set, so
# the runscript must remove stopsig after deriving retry.
require_text("${openrc_text}" "unset stopsig" "OpenRC stopsig handling")
forbid_text("${openrc_text}" "SIGTERM/30" "OpenRC default stop budget")
forbid_text("${openrc_text}" "SIGINT/30" "OpenRC stop budget")
foreach(required IN ITEMS "stopsig" "retry" "unsets" "Artix" "Devuan")
  require_text("${openrc_readme_text}" "${required}" "OpenRC README")
endforeach()
# Keep file logging and captured stdout private without a privileged
# file operation inside the service-owned directory.
foreach(required IN ITEMS
    [=[while [ "${1%/}" != "$1" ]]=]
    [=[if [ -L "$1" ] ||]=]
    [=[checkpath -d -m 0700 -o "${I2PD_USER}:${I2PD_GROUP}" "$1"]=]
    [=[prepare_directory "${I2PD_LOGDIR%/}" || return 1]=]
    [=[if [ "${I2PD_LOG}" = stdout ] && ! check_capture_file]=]
    [=[if [ -L "${I2PD_LOGFILE}" ]]=]
    [=[[ -f "${I2PD_LOGFILE}" ] || return 1]=]
    [=[stat -c '%u:%a:%h' "${I2PD_LOGFILE}"]=]
    [=["${capture_uid}:600:1"]=])
  require_text("${openrc_text}" "${required}" "OpenRC log path policy")
endforeach()
forbid_text("${openrc_text}" "checkpath -f"
  "OpenRC must leave log creation to the unprivileged writer")
foreach(forbidden IN ITEMS "0750" "0640")
  forbid_text("${openrc_text}" "${forbidden}" "OpenRC log path policy")
  forbid_text("${openrc_conf_text}" "${forbidden}" "OpenRC conf.d log path policy")
endforeach()
foreach(forbidden IN ITEMS "command_background=true")
  forbid_text("${openrc_text}" "${forbidden}" "OpenRC script")
endforeach()
foreach(required IN ITEMS "I2PD_USER=" "I2PD_DATADIR=" "I2PD_PIDFILE="
    "I2PD_LOG=" "stopsig")
  require_text("${openrc_conf_text}" "${required}" "OpenRC conf.d")
endforeach()

# runit: a foreground chpst service with a bounded descriptor limit, an
# account and configuration precondition, a backoff finish script and an
# svlogd policy.
foreach(required IN ITEMS
    "#!/bin/sh"
    "set -eu"
    "umask 077"
    "id -u i2pd"
    "/usr/bin/chpst -u i2pd:i2pd /usr/bin/test -r /etc/i2pd/i2pd.conf"
    "/usr/bin/chpst -u i2pd:i2pd /usr/bin/test -r /etc/i2pd/tunnels.conf"
    "/usr/bin/chpst -u i2pd:i2pd /usr/bin/test -d /etc/i2pd/tunnels.conf.d"
    "/usr/bin/chpst -u i2pd:i2pd /usr/bin/test -r /etc/i2pd/tunnels.conf.d"
    "/usr/bin/chpst -u i2pd:i2pd /usr/bin/test -x /etc/i2pd/tunnels.conf.d"
    "if [ -L /run/i2pd ] || [ -L /var/lib/i2pd ]"
    "cd /var/lib/i2pd"
    "/usr/bin/install -d -m 0700"
    "exec 2>&1"
    "/usr/bin/chpst -o 8192 -u i2pd:i2pd"
    "--foreground"
    "--service"
    "--pidfile=/run/i2pd/i2pd.pid"
    "--log=stdout")
  require_text("${runit_run_text}" "${required}" "runit run")
endforeach()
require_text("${runit_finish_text}" "/bin/sleep 5" "runit finish")
require_text("${runit_finish_text}" "0:0)" "runit finish clean-exit branch")
forbid_text("${runit_finish_text}" "rm " "runit finish")
require_text("${runit_log_text}" "svlogd -tt" "runit log/run")
require_text("${runit_log_text}" "chpst" "runit log/run")
require_text("${runit_log_text}" "/var/log/i2pd/config" "runit log/run policy path")
require_text("${runit_log_text}" "if [ -L /var/log/i2pd ]" "runit log directory guard")
require_text("${runit_log_text}"
  "/usr/bin/chpst -u i2pd:i2pd /usr/bin/install -m 0600 -T --"
  "runit must copy the policy as the logger account")
forbid_text("${runit_log_text}" "install -m 0600 -o" "runit policy must not need root")
read_required("${PROJECT_ROOT}/contrib/i2pd.logrotate" logrotate_text)
require_text("${logrotate_text}" "\n    su i2pd i2pd\n" "rotate logs as the service account")
require_text("${logrotate_text}" "\n    copytruncate\n" "preserve the worker log descriptor")
# The logger runs with the same 0700/0600 policy as every other manager,
# so `current` and rotated files are never group- or world-readable.
require_text("${runit_log_text}" "umask 077" "runit log/run")
require_text("${runit_log_text}" "/usr/bin/install -d -m 0700 -o i2pd -g i2pd /var/log/i2pd"
  "runit log/run")
foreach(forbidden IN ITEMS "umask 027" "-m 0750" "-m 0640")
  forbid_text("${runit_log_text}" "${forbidden}" "runit log/run log policy")
endforeach()
require_text("${runit_log_config_text}" "s1000000" "runit log config")
require_text("${runit_log_config_text}" "n10" "runit log config")
# Stock runsv has no per-service stop timeout or down-signal file.
# Adding one would imply a KILL window the supervisor does not
# implement.
if(EXISTS "${PROJECT_ROOT}/contrib/runit/i2pd/down-signal")
  message(FATAL_ERROR "runit run has no down-signal support; do not ship one")
endif()
foreach(required IN ITEMS
    "/var/log/i2pd/config" "/etc/runit/sv" "/etc/sv" "update-service"
    "/run/runit/service" "clean exit")
  require_text("${runit_readme_text}" "${required}" "runit README")
endforeach()

# s6: execline run script with a descriptor limit, s6-setuidgid and the
# same stop/restart limits as the other managers. A finish script
# provides backoff.
foreach(required IN ITEMS
    "execlineb"
    "cd /var/lib/i2pd"
    "umask 0077"
    "s6-softlimit -o 8192"
    "s6-setuidgid i2pd"
    "--foreground"
    "--service"
    "--pidfile=/run/i2pd/i2pd.pid"
    "--log=syslog")
  require_text("${s6_run_text}" "${required}" "s6 run")
endforeach()
foreach(script IN ITEMS s6_run_text s6rc_run_text)
  foreach(directory IN ITEMS /run/i2pd /var/lib/i2pd)
    require_text("${${script}}" "if { /usr/bin/test ! -L ${directory} }"
      "${script} must refuse linked directories")
    require_text("${${script}}"
      "if { /usr/bin/install -d -m 0700 -o i2pd -g i2pd ${directory} }"
      "${script} must abort if directory setup fails")
  endforeach()
  forbid_text("${${script}}" "foreground { /usr/bin/install"
    "execline foreground ignores the install exit status")
endforeach()
require_text("${s6_finish_text}" "/bin/sleep 5" "s6 finish")
require_exact_value("${s6_down_signal}" "INT" "s6 down-signal")
require_exact_value("${s6_timeout_kill}" "660000" "s6 timeout-kill")
require_exact_value("${s6_timeout_finish}" "10000" "s6 timeout-finish")
if(EXISTS "${PROJECT_ROOT}/contrib/s6/i2pd/notification-fd")
  message(FATAL_ERROR "s6 service must not claim a readiness notification")
endif()

# s6-rc: one longrun, an optional local base dependency marker, identical stop
# and argv semantics, and the same backoff. The base marker is installed only
# with I2PD_S6RC_BASE_DEPENDENCY=ON because s6-rc databases such as Artix's
# need not define a 'base' bundle.
require_exact_value("${s6rc_type}" "longrun" "s6-rc type")
require_text("${s6rc_run_text}" "--foreground" "s6-rc run")
require_text("${s6rc_run_text}" "cd /var/lib/i2pd" "s6-rc run")
require_text("${s6rc_run_text}" "s6-softlimit -o 8192" "s6-rc run")
require_text("${s6rc_finish_text}" "/bin/sleep 5" "s6-rc finish")
require_exact_value("${s6rc_down_signal}" "INT" "s6-rc down-signal")
require_exact_value("${s6rc_timeout_kill}" "660000" "s6-rc timeout-kill")
require_exact_value("${s6rc_timeout_finish}" "10000" "s6-rc timeout-finish")
if(NOT IS_DIRECTORY "${s6rc_deps}")
  message(FATAL_ERROR "s6-rc service has no dependencies.d directory: ${s6rc_deps}")
endif()
file(GLOB s6rc_dependency_files "${s6rc_deps}/*")
list(LENGTH s6rc_dependency_files s6rc_dependency_count)
if(NOT s6rc_dependency_count EQUAL 1)
  message(FATAL_ERROR
    "s6-rc source must ship only the optional 'base' marker, found ${s6rc_dependency_count}")
endif()
if(NOT EXISTS "${s6rc_deps}/base")
  message(FATAL_ERROR "s6-rc optional dependency marker must be named 'base'")
endif()
file(SIZE "${s6rc_deps}/base" s6rc_base_size)
if(NOT s6rc_base_size EQUAL 0)
  message(FATAL_ERROR "s6-rc dependency marker 'base' must be empty")
endif()
require_text("${top_cmake_text}" "option(I2PD_S6RC_BASE_DEPENDENCY"
  "top-level CMake s6-rc base option")
require_text("${top_cmake_text}" "if(I2PD_S6RC_BASE_DEPENDENCY)"
  "top-level CMake s6-rc base option gate")
foreach(required IN ITEMS
    "I2PD_S6RC_BASE_DEPENDENCY=OFF" "/etc/s6/sv" "/var/lib/i2pd" "base")
  require_text("${s6rc_readme_text}" "${required}" "s6-rc README")
endforeach()
foreach(required IN ITEMS "/etc/s6/sv" "I2PD_SERVICE_DIR" "/var/lib/i2pd")
  require_text("${s6_readme_text}" "${required}" "s6 README")
endforeach()
daemon_argv("${s6_run_text}" s6_argv)
daemon_argv("${s6rc_run_text}" s6rc_argv)
if(NOT s6_argv STREQUAL s6rc_argv)
  message(FATAL_ERROR
    "s6 and s6-rc daemon argv differ:\n  s6:    ${s6_argv}\n  s6-rc: ${s6rc_argv}")
endif()

# Upstart: foreground main process, restricted credentials, explicit
# console capture, private umask and a SIGINT stop with the same bounded
# escalation. It remains an uninstalled sample, not a selectable manager.
foreach(required IN ITEMS
    "Sample only"
    "I2PD_SERVICE_MANAGER does not offer Upstart"
    "description \"OpenI2Pd router\""
    "start on runlevel [2345]"
    "stop on runlevel [016]"
    "console log"
    "respawn"
    "respawn limit 5 60"
    "setuid i2pd"
    "setgid i2pd"
    "chdir /var/lib/i2pd"
    "umask 0077"
    "limit nofile 8192 8192"
    "kill signal INT"
    "kill timeout 660"
    "--foreground"
    "--service"
    "--pidfile=/var/lib/i2pd/i2pd.pid"
    "--log=syslog")
  require_text("${upstart_text}" "${required}" "upstart job")
endforeach()
forbid_text("${top_cmake_text}" "upstart"
  "top-level CMake must not offer the uninstalled Upstart sample")

# dinit: selectable foreground process supervision, a restricted account,
# a private captured log file, main-process-only signals and the same
# SIGINT/660-second stop policy. The CMake install path is
# ${CMAKE_INSTALL_SYSCONFDIR}/dinit.d/i2pd (normally /etc/dinit.d/i2pd).
foreach(required IN ITEMS
    "Minimum dinit: 0.19"
    "type = process"
    "run-as = i2pd"
    "working-dir = /var/lib/i2pd"
    "log-type = file"
    "logfile = /var/log/i2pd/i2pd.log"
    "logfile-uid = i2pd"
    "logfile-gid = i2pd"
    "logfile-permissions = 0600"
    "restart = on-failure"
    "smooth-recovery = true"
    "restart-delay = 5"
    "restart-limit-count = 5"
    "restart-limit-interval = 300"
    "term-signal = INT"
    "stop-timeout = 660"
    "options: signal-process-only"
    "rlimit-nofile = 8192"
    "depends-on = local.target"
    "after = network.target"
    "before = login.target"
    "--foreground"
    "--service"
    "--pidfile=/run/i2pd/i2pd.pid"
    "--log=stdout")
  require_text("${dinit_text}" "${required}" "dinit service")
endforeach()
foreach(forbidden IN ITEMS "Sample only" "after = ntpd")
  forbid_text("${dinit_text}" "${forbidden}" "dinit service")
endforeach()
foreach(required IN ITEMS
    "/etc/dinit.d/i2pd" "dinitctl enable" "dinitctl start" "dinitctl signal HUP"
    "dinit 0.19" "signal-process-only" "no per-service umask"
    "/var/lib/i2pd" "/run/i2pd" "/var/log/i2pd" "local.target"
    "dinitctl stop" "no readiness protocol" "full privilege separation")
  require_text("${dinit_readme_text}" "${required}" "dinit README")
endforeach()
require_text("${top_cmake_text}" "\${CMAKE_INSTALL_SYSCONFDIR}/dinit.d"
  "top-level CMake dinit default directory")
require_text("${top_cmake_text}" "I2PD_SERVICE_MANAGER STREQUAL \"dinit\""
  "top-level CMake dinit selection")

# OpenBSD: rc.subr foreground/background semantics, the login class,
# packaged paths and a stop signal that reaches the daemon's drain. The
# port's SUBST must preserve these variables in the rendered rc.d file.
foreach(required IN ITEMS
    "daemon=\"\${TRUEPREFIX}/bin/i2pd\""
    "daemon_user=\"_i2pd\""
    "daemon_execdir=\"\${LOCALSTATEDIR}/i2pd\""
    "pidfile=\"\${LOCALSTATEDIR}/i2pd/i2pd.pid\""
    "pexp=\"\${TRUEPREFIX}/bin/i2pd\""
    "rc_bg=YES"
    "rc_stop_signal=INT"
    "daemon_logger="
    "daemon_timeout=660"
    ". /etc/rc.d/rc.subr"
    "rc_cmd \"$1\""
    "--foreground"
    "--service"
    "--datadir=\${LOCALSTATEDIR}/i2pd"
    "--pidfile=\${pidfile}"
    "tunnels.conf.d"
    "share/i2pd/certificates"
    "--log=syslog")
  require_text("${openbsd_rc_text}" "${required}" "openbsd rc.d")
endforeach()
require_text("${openbsd_login_text}" "openfiles-cur=8192" "openbsd login class")
require_text("${openbsd_login_text}" "umask=0077" "openbsd login class")
require_text("${openbsd_conf_text}" "tunnelsdir = /etc/i2pd/tunnels.conf.d" "openbsd config")
require_text("${openbsd_conf_text}" "certsdir = /usr/local/share/i2pd/certificates" "openbsd config")
require_text("${openbsd_conf_text}" "log = syslog" "openbsd config")

# OpenBSD port template: one service authority, @sample trees that
# actually resolve, a private state directory and the mandatory notices.
require_text("${openbsd_port_make_text}" "-DI2PD_SERVICE_MANAGER=none" "OpenBSD port")
require_text("${openbsd_port_make_text}" "-DI2PD_INSTALL_DOCS=OFF" "OpenBSD port")
# The declarative port delegates installation. Check both the call site
# and the helper: searching joined text could hide a missing delegation.
foreach(phase IN ITEMS dirs data script)
  require_text("${openbsd_port_make_text}" "install-examples.sh\" ${phase}"
    "OpenBSD port installation delegation")
endforeach()
require_text("${openbsd_port_install_text}" "share/examples/etc/i2pd" "OpenBSD port samples")
require_text("${openbsd_port_install_text}" "share/examples/var/i2pd" "OpenBSD port state sample")
require_text("${openbsd_port_install_text}" "share/doc/i2pd/NOTICE" "OpenBSD port notice")
foreach(required IN ITEMS "@sample \${LOCALSTATEDIR}/i2pd/" "@mode 0700"
    "share/examples/etc/i2pd/i2pd.conf" "share/examples/var/i2pd"
    "share/doc/i2pd/NOTICE" "share/doc/i2pd/LICENSE.i2pd-tools")
  require_text("${openbsd_plist_text}" "${required}" "OpenBSD PLIST")
endforeach()
foreach(forbidden IN ITEMS "@sample \${LOCALSTATEDIR}/i2pd/certificates/"
    "share/examples/i2pd/")
  forbid_text("${openbsd_plist_text}" "${forbidden}" "OpenBSD PLIST")
endforeach()
forbid_text("${openbsd_plist_text}"
  "@mode 0640\n@owner _i2pd\n@group _i2pd\nshare/examples/etc/i2pd/i2pd.conf"
  "OpenBSD PLIST")
require_text("${openbsd_plist_text}" "@newuser _i2pd:838:838:i2pd:0:0:i2pd"
  "OpenBSD PLIST login class")
require_text("${openbsd_plist_text}" "share/examples/var/i2pd/subscriptions.txt"
  "OpenBSD PLIST subscriptions sample")
forbid_text("${openbsd_descr_text}" "native tools" "OpenBSD DESCR")

# Shepherd: Guile constructors, a restricted account and directory, an
# explicit process-group note, a 660-second grace period and no shell
# readiness loop.
foreach(required IN ITEMS
    "(use-modules (shepherd service))"
    "(service"
    "'(i2pd)"
    "make-forkexec-constructor"
    "#:file-creation-mask #o077"
    "make-kill-destructor SIGINT"
    "#:grace-period 660"
    "#:user \"i2pd\""
    "#:group \"i2pd\""
    "#:directory \"/var/lib/i2pd\""
    "#:environment-variables"
    "HOME=/var/lib/i2pd"
    "PATH=/usr/bin:/bin"
    "LC_ALL=C"
    "#:respawn? #t"
    "#:respawn-delay 5"
    "#:respawn-limit '(5 . 300)"
    "#:requirement '()"
    "#:documentation \"OpenI2Pd anonymity network router\""
    "register-services"
    "process group"
    "--foreground"
    "--service"
    "--pidfile=/var/lib/i2pd/i2pd.pid"
    "--log=syslog")
  require_text("${shepherd_text}" "${required}" "shepherd script")
endforeach()
foreach(forbidden IN ITEMS "while " "until " "sleep ")
  forbid_text("${shepherd_text}" "${forbidden}" "shepherd script")
endforeach()
foreach(required IN ITEMS
    "#:file-creation-mask #o077" "#:respawn-limit" "five respawns within 300"
    "/var/lib/i2pd/i2pd.pid" "0.10.5")
  require_text("${shepherd_readme_text}" "${required}" "shepherd README")
endforeach()

# NixOS module: services.openi2pd is disabled by default and preserves the
# i2pd.service unit name, the i2pd account/group and the canonical stop
# contract. The package itself owns no /etc or /var paths.
foreach(required IN ITEMS
    "options.services.openi2pd = {"
    "enable = lib.mkEnableOption \"the OpenI2Pd I2P router\""
    "config = lib.mkIf cfg.enable"
    "systemd.services.i2pd = {"
    "description = \"OpenI2Pd I2P router\""
    "description = \"OpenI2Pd router\""
    "wantedBy = [ \"multi-user.target\" ]"
    "users.groups.i2pd = { };"
    "users.users.i2pd = {"
    "isSystemUser = true;"
    "group = \"i2pd\";"
    "home = \"/var/lib/i2pd\";"
    "Type = \"exec\";"
    "User = \"i2pd\";"
    "Group = \"i2pd\";"
    "WorkingDirectory = \"/var/lib/i2pd\";"
    "StateDirectory = \"i2pd\";"
    "StateDirectoryMode = \"0700\";"
    "RuntimeDirectory = \"i2pd\";"
    "RuntimeDirectoryMode = \"0700\";"
    "LogsDirectory = \"i2pd\";"
    "LogsDirectoryMode = \"0700\";"
    "UMask = \"0077\";"
    "--conf=/etc/i2pd/i2pd.conf"
    "--tunconf=/etc/i2pd/tunnels.conf"
    "--tunnelsdir=/etc/i2pd/tunnels.conf.d"
    "--certsdir=\${cfg.package}/share/i2pd/certificates"
    "--datadir=/var/lib/i2pd"
    "--pidfile=/run/i2pd/i2pd.pid"
    "--service"
    "--foreground"
    "--log=stdout"
    "KillSignal = \"SIGINT\";"
    "KillMode = \"mixed\";"
    "TimeoutStopSec = 660;"
    "SendSIGKILL = true;"
    "SuccessExitStatus = [ 75 ];"
    "RestartForceExitStatus = [ 75 ];"
    "Restart = \"on-failure\";"
    "RestartSec = 5;"
    "startLimitIntervalSec = 300;"
    "startLimitBurst = 5;"
    "environment.OPENI2PD_RESTART = \"systemd-v1\";"
    "LimitNOFILE = 8192;"
    "NoNewPrivileges = true;"
    "ProtectKernelLogs = true;"
    "MemoryDenyWriteExecute = true;"
    "RestrictAddressFamilies = [ \"AF_UNIX\" \"AF_INET\" \"AF_INET6\" \"AF_NETLINK\" ];"
    "ProtectSystem = \"strict\";"
    "ProtectControlGroups = true;"
    "ProtectKernelModules = true;"
    "ProtectKernelTunables = true;"
    "ProtectClock = true;"
    "ProtectHostname = true;"
    "RestrictNamespaces = true;"
    "RestrictRealtime = true;"
    "RestrictSUIDSGID = true;"
    "LockPersonality = true;"
    "SystemCallArchitectures = \"native\";"
    "CapabilityBoundingSet = \"\";"
    "ReadWritePaths = [ \"/var/lib/i2pd\" \"/run/i2pd\" ];"
    "SyslogIdentifier = \"open-i2pd\";")
  require_text("${nix_module_text}" "${required}" "NixOS module")
endforeach()
foreach(forbidden IN ITEMS
    "--daemon" "sd_notify" "NOTIFY_SOCKET" "Type = \"notify\""
    "READY=1" "systemctl enable" "PrivateDevices = true" "SystemCallFilter")
  forbid_text("${nix_module_text}" "${forbidden}" "NixOS module")
endforeach()

# GNU Guix service type: the Shepherd service preserves i2pd identity and
# paths, creates 0700 runtime directories, and uses SIGINT/660. Shepherd
# signals the process group, which is documented as a caveat rather than
# equated with systemd's main-process-only KillMode=mixed.
foreach(required IN ITEMS
    "shepherd-root-service-type"
    "service-type"
    "shepherd-service"
    "openi2pd-service-type"
    "openi2pd-configuration"
    "(provision '(i2pd))"
    "user-account"
    "user-group"
    "(name \"i2pd\")"
    "(group \"i2pd\")"
    "activation-service-type"
    "/etc/i2pd/i2pd.conf"
    "/etc/i2pd/tunnels.conf"
    "/etc/i2pd/tunnels.conf.d"
    "/var/lib/i2pd"
    "/run/i2pd"
    "/var/log/i2pd"
    "share/i2pd/certificates"
    "#:user \"i2pd\""
    "#:group \"i2pd\""
    "--service"
    "--foreground"
    "--log=syslog"
    "make-kill-destructor SIGINT"
    "#:grace-period 660"
    "#o700"
    "documentation \"Run the OpenI2Pd I2P router in the foreground.\""
    "(comment \"OpenI2Pd router\")"
    "description \"Run the OpenI2Pd I2P router as the i2pd service account.\"")
  require_text("${guix_service_text}" "${required}" "GNU Guix service")
endforeach()
foreach(forbidden IN ITEMS
    "--daemon" "sd_notify" "NOTIFY_SOCKET" "Type=notify"
    "READY=1" "systemctl enable" "register-services")
  forbid_text("${guix_service_text}" "${forbidden}" "GNU Guix service")
endforeach()
require_text("${init_systems_doc_text}" "Gentoo Linux" "init systems documentation")
require_text("${init_systems_doc_text}" "Nix / NixOS" "init systems documentation")
require_text("${init_systems_doc_text}" "GNU Guix" "init systems documentation")
require_text("${init_systems_doc_text}" "Windows" "init systems documentation")
require_text("${init_systems_doc_text}" "FreeBSD" "init systems documentation")
require_text("${init_systems_doc_text}" "macOS" "init systems documentation")

# Cross-manager parity: every Linux definition uses the foreground flag
# and the /run/i2pd pidfile. GNU Shepherd and the unselected Upstart
# sample have no root pre-start directory hook, so they use the explicit
# /var/lib/i2pd/i2pd.pid exception. No definition claims readiness.
foreach(manager IN ITEMS
    systemd sysvinit openrc runit s6 s6-rc dinit shepherd upstart)
  if(manager STREQUAL "systemd")
    set(manager_text "${systemd_text}")
  elseif(manager STREQUAL "sysvinit")
    set(manager_text "${sysvinit_text}")
  elseif(manager STREQUAL "openrc")
    set(manager_text "${openrc_text}")
  elseif(manager STREQUAL "runit")
    set(manager_text "${runit_run_text}")
  elseif(manager STREQUAL "s6")
    set(manager_text "${s6_run_text}")
  elseif(manager STREQUAL "s6-rc")
    set(manager_text "${s6rc_run_text}")
  elseif(manager STREQUAL "dinit")
    set(manager_text "${dinit_text}")
  elseif(manager STREQUAL "shepherd")
    set(manager_text "${shepherd_text}")
  else()
    set(manager_text "${upstart_text}")
  endif()
  if(manager STREQUAL "shepherd" OR manager STREQUAL "upstart")
    require_text("${manager_text}" "--pidfile=/var/lib/i2pd/i2pd.pid"
      "${manager} data-directory pidfile exception")
  else()
    require_any("${manager_text}" "${manager} pidfile"
      "/run/i2pd/i2pd.pid" "I2PD_RUNDIR:=/run/i2pd")
  endif()
  require_text("${manager_text}" "--foreground" "${manager} foreground")
  require_text("${manager_text}" "/etc/i2pd/i2pd.conf"
    "${manager} configuration path")
  require_text("${manager_text}" "/usr/share/i2pd/certificates"
    "${manager} certificate path")
endforeach()

# Every daemon option that a service definition passes must exist in the
# daemon's own option table. A typo such as --tunneldir would otherwise
# fail only when a manager actually starts the router. Flags consumed by
# start-stop-daemon/supervise-daemon are supervisor options, not daemon
# options, and are listed separately.
read_required("${PROJECT_ROOT}/libi2pd/Config.cpp" daemon_config_text)
string(REGEX MATCHALL "[(][ \t\r\n]*\"[A-Za-z0-9_.]+\"[ \t\r\n]*,"
  daemon_option_entries "${daemon_config_text}")
set(daemon_options)
foreach(entry IN LISTS daemon_option_entries)
  string(REGEX REPLACE ".*\"([A-Za-z0-9_.]+)\".*" "\\1" option_name "${entry}")
  list(APPEND daemon_options "${option_name}")
endforeach()
list(REMOVE_DUPLICATES daemon_options)
if(NOT daemon_options)
  message(FATAL_ERROR "no daemon options were found in libi2pd/Config.cpp")
endif()
set(supervisor_options start stop background quiet oknodo chuid chdir exec
    test signal retry)

# Compare one definition's command-line options with the daemon table.
# list(FIND) is used instead of IN_LIST so the check does not depend on
# the CMP0057 policy in script mode.
function(require_known_daemon_options definition_name definition_text)
  string(REGEX MATCHALL "--[A-Za-z0-9_]+([.][A-Za-z0-9_]+)*" passed_options
    "${definition_text}")
  foreach(token IN LISTS passed_options)
    string(REGEX REPLACE "^--" "" option_name "${token}")
    list(FIND supervisor_options "${option_name}" supervisor_index)
    if(NOT supervisor_index EQUAL -1)
      continue()
    endif()
    list(FIND daemon_options "${option_name}" daemon_index)
    if(daemon_index EQUAL -1)
      message(FATAL_ERROR
        "${definition_name} passes '--${option_name}', which is not an "
        "option in libi2pd/Config.cpp")
    endif()
  endforeach()
endfunction()

require_known_daemon_options("systemd unit" "${systemd_text}")
require_known_daemon_options("sysvinit script" "${sysvinit_text}")
require_known_daemon_options("OpenRC script" "${openrc_text}")
require_known_daemon_options("runit run" "${runit_run_text}")
require_known_daemon_options("s6 run" "${s6_run_text}")
require_known_daemon_options("s6-rc run" "${s6rc_run_text}")
require_known_daemon_options("shepherd script" "${shepherd_text}")
require_known_daemon_options("upstart job" "${upstart_text}")
require_known_daemon_options("dinit service" "${dinit_text}")
require_known_daemon_options("openbsd rc.d" "${openbsd_rc_text}")

# Cross-manager stop budget. The daemon drains transit tunnels for at
# most 600 s and then runs its ordered stop inside a 60 s margin, so
# every definition that owns a configurable window must request the same
# 660 s / 660000 ms. A single manager with a shorter window would cut an
# ordered stop in the middle of a state flush.
read_required("${s6_timeout_kill}" s6_timeout_kill_text)
read_required("${s6rc_timeout_kill}" s6rc_timeout_kill_text)

function(extract_stop_budget definition_name text pattern out_var)
  string(REGEX MATCH "${pattern}" matched "${text}")
  if(matched STREQUAL "")
    message(FATAL_ERROR
      "${definition_name}: stop budget pattern '${pattern}' did not match")
  endif()
  string(REGEX REPLACE "${pattern}" "\\1" value "${matched}")
  set(${out_var} "${value}" PARENT_SCOPE)
endfunction()

extract_stop_budget("systemd unit" "${systemd_text}"
  "TimeoutStopSec=([0-9]+)" systemd_stop_seconds)
extract_stop_budget("sysvinit script" "${sysvinit_text}"
  "retry=INT/([0-9]+)/KILL/5" sysvinit_stop_seconds)
extract_stop_budget("OpenRC script" "${openrc_text}"
  "SIGINT/([0-9]+)" openrc_stop_seconds)
extract_stop_budget("OpenRC default script" "${openrc_text}"
  "SIGTERM/([0-9]+)" openrc_default_stop_seconds)
if(NOT openrc_default_stop_seconds EQUAL 660)
  message(FATAL_ERROR "OpenRC default stop budget must be 660 seconds")
endif()
extract_stop_budget("shepherd script" "${shepherd_text}"
  "grace-period ([0-9]+)" shepherd_stop_seconds)
extract_stop_budget("openbsd rc.d" "${openbsd_rc_text}"
  "daemon_timeout=([0-9]+)" openbsd_stop_seconds)
extract_stop_budget("upstart job" "${upstart_text}"
  "kill timeout ([0-9]+)" upstart_stop_seconds)
extract_stop_budget("dinit service" "${dinit_text}"
  "stop-timeout = ([0-9]+)" dinit_stop_seconds)
extract_stop_budget("s6 timeout-kill" "${s6_timeout_kill_text}"
  "([0-9]+)" s6_stop_milliseconds)
extract_stop_budget("s6-rc timeout-kill" "${s6rc_timeout_kill_text}"
  "([0-9]+)" s6rc_stop_milliseconds)
math(EXPR s6_stop_seconds "${s6_stop_milliseconds} / 1000")
math(EXPR s6rc_stop_seconds "${s6rc_stop_milliseconds} / 1000")

foreach(budget IN ITEMS
    "systemd unit=${systemd_stop_seconds}"
    "sysvinit script=${sysvinit_stop_seconds}"
    "OpenRC script=${openrc_stop_seconds}"
    "shepherd script=${shepherd_stop_seconds}"
    "openbsd rc.d=${openbsd_stop_seconds}"
    "upstart job=${upstart_stop_seconds}"
    "dinit service=${dinit_stop_seconds}"
    "s6=${s6_stop_seconds}"
    "s6-rc=${s6rc_stop_seconds}")
  string(REGEX REPLACE ".*=([0-9]+)$" "\\1" budget_seconds "${budget}")
  if(NOT budget_seconds EQUAL 660)
    message(FATAL_ERROR
      "${budget} must use the same 660-second stop budget as every other "
      "definition (600 s transit drain plus a 60 s shutdown margin)")
  endif()
endforeach()

# The contrib and Debian tmpfiles policies describe the same three
# directories; both files state that they must stay in step, and a drift
# would give one path two modes depending on the installation path.
function(extract_tmpfiles_entries text out_var)
  set(entries)
  string(REGEX MATCHALL "d /[^ \t\r\n]+ [0-7]+ [^ \t\r\n]+ [^ \t\r\n]+"
    entries "${text}")
  if(entries)
    list(SORT entries)
  endif()
  set(${out_var} "${entries}" PARENT_SCOPE)
endfunction()

extract_tmpfiles_entries("${systemd_tmpfiles_text}" contrib_tmpfiles_entries)
extract_tmpfiles_entries("${debian_tmpfiles_text}" debian_tmpfiles_entries)
list(LENGTH contrib_tmpfiles_entries contrib_tmpfiles_count)
if(NOT contrib_tmpfiles_count EQUAL 3)
  message(FATAL_ERROR
    "tmpfiles policy must declare exactly the three service directories, "
    "found ${contrib_tmpfiles_count}")
endif()
if(NOT "${contrib_tmpfiles_entries}" STREQUAL "${debian_tmpfiles_entries}")
  message(FATAL_ERROR
    "contrib/tmpfiles.d/i2pd.conf and debian/i2pd.tmpfiles differ:\n"
    "  contrib: ${contrib_tmpfiles_entries}\n"
    "  debian:  ${debian_tmpfiles_entries}")
endif()
foreach(entry IN LISTS contrib_tmpfiles_entries)
  if(NOT entry MATCHES " 0700 ")
    message(FATAL_ERROR
      "tmpfiles entry '${entry}' must use the private 0700 directory mode")
  endif()
endforeach()

# Documentation: the manager matrix, the exit-code contract and the
# per-manager caveats are part of the service contract, not optional
# prose. Init-system layout/validation details live in INIT-SYSTEMS.md
# and must stay linked from service-management.md.
foreach(required IN ITEMS
    "systemd" "GNU Shepherd" "OpenRC" "runit" "s6 and s6-rc" "SysVinit"
    "OpenBSD" "dinit" "Upstart"
    "KillMode=mixed" "rc_stop_signal=INT" "SIGTERM" "SIGINT"
    "660" "600 s" "no readiness" "open-i2pd" "<datadir>/i2pd.pid"
    "There is no readiness protocol" "runit has no per-service stop timeout"
    "process group" "exit code" "SIGHUP" "SIGUSR1" "SIGABRT"
    "ProtectKernelLogs=yes" "MemoryDenyWriteExecute=yes"
    "RestrictAddressFamilies=AF_UNIX AF_INET AF_INET6 AF_NETLINK"
    "PrivateDevices" "SystemCallFilter" "ReadWritePaths"
    "privsep.user" "i2pd-selinux" "docs/packaging/SELINUX.md"
    "contrib/systemd/README.md"
    "packaging/INIT-SYSTEMS.md" "dinitctl"
    "I2PD_SERVICE_MANAGER" "I2PD_INSTALL_SYSUSERS"
    "I2PD_S6RC_BASE_DEPENDENCY" "unset" "stopsig" "update-service")
  require_text("${service_doc_text}" "${required}" "service-management documentation")
endforeach()
foreach(forbidden IN ITEMS "dinit samples" "Legacy Upstart and dinit"
    "dinit (sample)" "4.0.0 final-candidate Packaging")
  forbid_text("${service_doc_text}" "${forbidden}" "service-management documentation")
endforeach()

foreach(required IN ITEMS
    "service-management.md" "Implemented / static" "Pending CI compilation"
    "Pending CI tests" "Debian" "Devuan" "Ubuntu" "Fedora" "Arch Linux"
    "Artix Linux" "Homebrew" "OpenBSD" "dinit" "Upstart"
    "/etc/dinit.d/i2pd" "/etc/runit/sv" "/etc/s6/sv" "/etc/sv/i2pd"
    "update-service" "I2PD_SERVICE_DIR" "I2PD_SERVICE_MANAGER"
    "I2PD_S6RC_BASE_DEPENDENCY=OFF" "I2PD_INSTALL_SYSUSERS"
    "I2PD_INSTALL_TMPFILES" "dinit 0.19" "signal-process-only"
    "rc_stop_signal=INT" "660" "no readiness protocol"
    "OpenBSD validation" "pending" "4.1.0 readiness")
  require_text("${init_systems_doc_text}" "${required}" "init systems documentation")
endforeach()
foreach(forbidden IN ITEMS "dinit samples are retained" "dinit (sample)"
    "validated by CI" "live validation passed")
  forbid_text("${init_systems_doc_text}" "${forbidden}" "init systems documentation")
endforeach()

message(STATUS "services-static: OK")
