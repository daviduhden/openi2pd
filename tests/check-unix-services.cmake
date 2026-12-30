# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Source contracts only. Never invoke a service manager, evaluate shell
# input or inspect live accounts, files outside the tree or processes.

cmake_minimum_required(VERSION 3.24)
if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

function(require_text source token)
  string(FIND "${${source}}" "${token}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${source} is missing '${token}'")
  endif()
endfunction()

function(read_shell path out)
  file(READ "${PROJECT_ROOT}/${path}" script)
  require_text(script "#!/bin/sh\n")
  string(REGEX REPLACE "(^|\n)[ \t]*#[^\n]*" "" script "${script}")
  string(REGEX REPLACE "\n[ \t]*" "\n" script "${script}")
  string(REPLACE "\\\n" "" script "${script}")
  string(REGEX REPLACE "\n+" "\n" script "${script}")
  string(STRIP "${script}" script)
  set(${out} "${script}" PARENT_SCOPE)
endfunction()

file(READ "${PROJECT_ROOT}/build/CMakeLists.txt" build)
if(NOT build MATCHES "option[(]I2PD_EXPERIMENTAL_UNIX [^\n]* OFF[)]"
    OR build MATCHES "contrib/(freebsd|netbsd|macos|rc[.]d)/")
  message(FATAL_ERROR "Experimental services must remain outside the install graph")
endif()
require_text(build [=[set(I2PD_SERVICE_MANAGER "none" CACHE STRING]=])
require_text(build [=[if(I2PD_UNIX_PORT AND NOT I2PD_SERVICE_MANAGER STREQUAL "none")
  message(FATAL_ERROR]=])

# Keep the root entry points small. Compare every command after removing
# whole-line comments and joining their fixed command continuations.
function(check_rc system prefix variable dependency extras)
  set(path "contrib/${system}/i2pd.rc")
  file(READ "${PROJECT_ROOT}/${path}" raw)
  require_text(raw "# PROVIDE: i2pd\n# REQUIRE: ${dependency}\n# KEYWORD: shutdown\n")
  read_shell("${path}" rc)
  set(expected [=[. /etc/rc.subr
name=i2pd
rcvar=@variable@
load_rc_config "$name"
: "${@variable@:=NO}"
i2pd_action() {
/usr/sbin/chroot -u i2pd -g i2pd -G i2pd / /usr/bin/env -i PATH=/bin:/usr/bin HOME=/var/db/i2pd /bin/sh @prefix@/libexec/i2pd-service "$1"
}
extra_commands="@extras@"
start_cmd="i2pd_action start"
stop_cmd="i2pd_action stop"
restart_cmd="i2pd_action restart"
status_cmd="i2pd_action status"
reload_cmd="i2pd_action reload"
case "$1" in
force*) err 1 "i2pd does not support forced service actions" ;;
esac
run_rc_command "$1"]=])
  foreach(key IN ITEMS prefix variable extras)
    string(REPLACE "@${key}@" "${${key}}" expected "${expected}")
  endforeach()
  if(NOT rc STREQUAL expected)
    message(FATAL_ERROR "${path} changed the privileged service actions")
  endif()
endfunction()
check_rc(freebsd /usr/local i2pd_enable LOGIN "reload")
check_rc(netbsd /usr/pkg i2pd DAEMON "status reload")

read_shell("contrib/rc.d/i2pd-service" helper)
file(READ "${PROJECT_ROOT}/libi2pd/TunnelConfigInput.h" limits)
require_text(limits "MAX_TUNNEL_CONFIG_FILES = 256;")
require_text(limits "MAX_TUNNEL_CONFIG_BYTES = 4 * 1024 * 1024;")
require_text(helper [=[state=/var/db/i2pd
case "$host" in]=])
require_text(helper [=[daemon=$prefix/bin/i2pd
config=$prefix/etc/i2pd
certs=$prefix/share/i2pd/certificates]=])
require_text(helper [=[check_config_file() {
attributes=$(/usr/bin/stat -f '%u:%g:%Op:%l:%z' "$1" 2>/dev/null) ||
fail "cannot inspect a configuration file"
[ "${attributes%:*}" = "0:$gid:100640:1" ] &&
[ -r "$1" ] || fail]=])
require_text(helper [=[check_tunnel_file() {
check_config_file "$1"
file_bytes=${attributes##*:}
case "$file_bytes" in
'' | *[!0-9]* | ????????*) fail "invalid or excessive tunnel file size" ;;
esac
[ "$file_bytes" -le "$remaining_bytes" ] || fail "tunnel input exceeds 4 MiB"
remaining_bytes=$((remaining_bytes - file_bytes))
}]=])
require_text(helper [=[check_config() {
fragments=$config/tunnels.conf.d
for directory in "$config" "$fragments"; do
[ "$(/usr/bin/stat -f '%u:%g:%Op' "$directory")" = "0:$gid:40750" ] &&
[ -r "$directory" ] && [ -x "$directory" ] ||
fail]=])
require_text(helper [=[check_config_file "$config/i2pd.conf"
remaining_bytes=4194304
check_tunnel_file "$config/tunnels.conf"
count=0
for fragment in "$fragments"/* "$fragments"/.*; do
case "$fragment" in
*.conf) ;;
*) continue ;;
esac
count=$((count + 1))
[ "$count" -le 255 ] || fail "too many tunnel fragments"
check_tunnel_file "$fragment"
done
}]=])
require_text(helper [=[check_start() {
check_config
[ "$(/usr/bin/stat -f '%u:%g:%Op' "$state")" = "$uid:$gid:40700" ] &&
[ -r "$state" ] && [ -w "$state" ] && [ -x "$state" ] ||]=])
require_text(helper [=[[ "$uid" -gt 0 ] && [ "$gid" -gt 0 ] &&
[ "$(/usr/bin/id -u)" = "$uid" ] &&
[ "$(/usr/bin/id -ru)" = "$uid" ] &&
[ "$(/usr/bin/id -g)" = "$gid" ] &&
[ "$(/usr/bin/id -rg)" = "$gid" ] &&
[ "$(/usr/bin/id -gn)" = i2pd ] || fail]=])
require_text(helper [=[if [ "$host" = Darwin ]; then
check_start
exec "$@"
fi]=])
require_text(helper [=[remaining=660
while kill -0 "$pid" 2>/dev/null; do
[ "$remaining" -gt 0 ] || fail]=])
require_text(helper [=[remaining=$((remaining - 1))
done
find_router
[ -z "$pid" ] || fail]=])
string(REPLACE "\n" " " actions "${helper}")
foreach(token IN ITEMS
    "FreeBSD) prefix=/usr/local pgrep=/bin/pgrep"
    "NetBSD) prefix=/usr/pkg pgrep=/usr/bin/pgrep"
    [=[Darwin) [ "$action" = run ] || fail]=]
    "prefix=/opt/i2pd state=/private/var/db/i2pd"
    "uid=$(/usr/bin/id -u i2pd) || fail" "gid=$(/usr/bin/id -g i2pd) || fail"
    [=[[ "$(/usr/bin/id -G)" = "$gid" ] || fail]=]
    [=[0:100755 ] && [ -x "$daemon" ] || fail]=]
    [=[0:40755 ] && [ -r "$certs" ] && [ -x "$certs" ] || fail]=]
    [=[pattern=$(printf '%s\n' "$*" | /usr/bin/sed 's/[.]/[.]/g') || fail]=]
    [=[pid=$("$pgrep" -f -x -U "$uid" -u "$uid" -G "$gid" "$pattern") || { [ "$?" -eq 1 ] || fail]=]
    [=['' | 0* | 1 | *[!0-9]*) fail]=]
    [=[target=$pid find_router [ "$pid" = "$target" ] || fail]=]
    [=[check_start cd "$state" || fail]=]
    [=["$@" </dev/null >/dev/null 2>&1 & child=$!]=]
    [=[find_router [ "$pid" = "$child" ] || fail]=]
    [=[confirm_router kill -INT "$pid" || fail]=]
    [=[restart) check_start stop_router start_router "$@"]=]
    [=[reload) check_config confirm_router kill -HUP "$pid" || fail]=])
  require_text(actions "${token}")
endforeach()
if(actions MATCHES "--(daemon|privsep)|OPENI2PD_RESTART|kill -(KILL|9)|[ /](pkill|killall|chown|chmod|rm|eval) ")
  message(FATAL_ERROR "Unexpected service override, escalation or state manipulation")
endif()

# The argv also supplies the BSD process selector. Check the exact order
# and the real daemon option registrations, including dotted names.
string(CONCAT argv
  [=[set -- "$daemon" --foreground --service --datadir="$state" ]=]
  [=[--conf="$config/i2pd.conf" --tunconf="$config/tunnels.conf" ]=]
  [=[--tunnelsdir="$config/tunnels.conf.d" --certsdir="$certs" ]=]
  [=[--pidfile="$state/i2pd.pid" --tui.socket="$state/i2pd-tui.sock" ]=]
  [=[--log=file --logfile="$state/i2pd.log"]=])
require_text(helper [=[umask 077 || fail "cannot set private file mask"
ulimit -c 0 || fail "cannot disable core dumps"
set -- "$daemon" --foreground --service]=])
require_text(helper "${argv}\nif [ \"$host\" = Darwin ]")
file(READ "${PROJECT_ROOT}/libi2pd/Config.cpp" config)
string(REGEX MATCHALL "--[A-Za-z0-9_.]+" options "${argv}")
foreach(option IN LISTS options)
  string(SUBSTRING "${option}" 2 -1 name)
  string(REPLACE "." "[.]" name "${name}")
  if(NOT config MATCHES "[(][ \t\n]*\"${name}\"[ \t\n]*,")
    message(FATAL_ERROR "Unknown daemon option ${option}")
  endif()
endforeach()

# Compare the whole job dictionary to catch duplicate identity keys,
# extra triggers, argument injection and privileged log redirection.
file(READ "${PROJECT_ROOT}/contrib/macos/dev.uhden.i2pd.plist" launchd)
string(REGEX REPLACE "<!--[^>]*-->" "" launchd "${launchd}")
string(REGEX REPLACE ">[ \t\n]+<" "><" launchd "${launchd}")
string(REGEX MATCH "<plist.*</plist>" job "${launchd}")
string(CONCAT expected
  [=[<plist version="1.0"><dict>]=]
  "<key>Label</key><string>dev.uhden.i2pd</string>"
  "<key>Disabled</key><true/><key>RunAtLoad</key><false/><key>KeepAlive</key><false/>"
  "<key>UserName</key><string>i2pd</string><key>GroupName</key><string>i2pd</string>"
  "<key>WorkingDirectory</key><string>/private/var/db/i2pd</string>"
  "<key>Umask</key><integer>63</integer>"
  "<key>HardResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>"
  "<key>SoftResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>"
  "<key>ExitTimeOut</key><integer>660</integer>"
  "<key>ProgramArguments</key><array><string>/bin/sh</string>"
  "<string>/opt/i2pd/libexec/i2pd-service</string><string>run</string></array>"
  "</dict></plist>")
if(NOT job STREQUAL expected)
  message(FATAL_ERROR "Unexpected launchd service definition")
endif()
