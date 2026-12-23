# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: check-selinux-policy.
#
# Compile-free static contract for the Fedora targeted SELinux policy,
# the Worker.cpp role transition hook and the operator documentation.
# This script reads files only; it does not build or load policy.
#

cmake_minimum_required(VERSION 3.24)
cmake_policy(SET CMP0009 NEW)

if(NOT DEFINED PROJECT_ROOT OR PROJECT_ROOT STREQUAL "")
  get_filename_component(PROJECT_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

set(SELINUX_DIR "${PROJECT_ROOT}/contrib/selinux")
set(POLICY_TE "${SELINUX_DIR}/openi2pd.te")
set(POLICY_IF "${SELINUX_DIR}/openi2pd.if")
set(POLICY_FC "${SELINUX_DIR}/openi2pd.fc")
set(POLICY_README "${SELINUX_DIR}/README.md")
set(WORKER_CPP "${PROJECT_ROOT}/privsep/Worker.cpp")
set(CHECK_SCRIPT "${CMAKE_CURRENT_LIST_FILE}")

function(require_file path)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "selinux-policy-static: missing required file ${path}")
  endif()
endfunction()

function(require_contains content needle label)
  string(FIND "${content}" "${needle}" index)
  if(index EQUAL -1)
    message(FATAL_ERROR "${label}: missing required contract '${needle}'")
  endif()
endfunction()

function(require_absent content needle label)
  string(FIND "${content}" "${needle}" index)
  if(NOT index EQUAL -1)
    message(FATAL_ERROR "${label}: forbidden contract '${needle}'")
  endif()
endfunction()

function(require_count content needle minimum label)
  string(REGEX MATCHALL "${needle}" matches "${content}")
  list(LENGTH matches count)
  if(count LESS minimum)
    message(FATAL_ERROR
      "${label}: expected at least ${minimum} occurrence(s) of '${needle}', found ${count}")
  endif()
endfunction()

foreach(path IN ITEMS
    "${POLICY_TE}" "${POLICY_IF}" "${POLICY_FC}"
    "${POLICY_README}" "${WORKER_CPP}" "${CHECK_SCRIPT}")
  require_file("${path}")
  file(READ "${path}" license_text)
  require_contains("${license_text}"
    "See the LICENSE file at the top of the project tree for copyright"
    "license header ${path}")
endforeach()

file(READ "${POLICY_TE}" te)
file(READ "${POLICY_IF}" ifile)
file(READ "${POLICY_FC}" fc)
file(READ "${POLICY_README}" readme)
file(READ "${WORKER_CPP}" worker)
file(READ "${CHECK_SCRIPT}" self_text)

string(REPLACE "\n" " " te_norm "${te}")
string(REPLACE "\t" " " te_norm "${te_norm}")
string(REGEX REPLACE " +" " " te_norm "${te_norm}")

string(REPLACE "\n" " " if_norm "${ifile}")
string(REPLACE "\t" " " if_norm "${if_norm}")
string(REGEX REPLACE " +" " " if_norm "${if_norm}")

string(REPLACE "\n" " " worker_norm "${worker}")
string(REPLACE "\t" " " worker_norm "${worker_norm}")
string(REGEX REPLACE " +" " " worker_norm "${worker_norm}")

# Module identity and policy hygiene.
require_contains("${te}" "policy_module(openi2pd, 1.0.0)" "openi2pd.te")
require_absent("${te}" "permissive " "openi2pd.te")
require_absent("${te}" "permissive;" "openi2pd.te")
require_absent("${te}" "unconfined_domain(" "openi2pd.te")
require_absent("${te}" "unconfined_service_t" "openi2pd.te")
require_absent("${te}" "dontaudit" "openi2pd.te")
require_absent("${te}" "audit2allow" "openi2pd.te")
require_absent("${ifile}" "dontaudit" "openi2pd.if")

# Required domains and absence of orphan roles.
foreach(domain IN ITEMS
    openi2pd_t
    openi2pd_supervisor_t
    openi2pd_log_t
    openi2pd_router_storage_t
    openi2pd_data_storage_t
    openi2pd_torrent_storage_t
    openi2pd_network_t
    openi2pd_signer_t
    openi2pd_reseed_verifier_t
    openi2pd_tui_t)
  require_contains("${te}" "type ${domain};" "openi2pd.te domain")
endforeach()

foreach(orphan IN ITEMS
    openi2pd_torrent_storage_supervisor_t
    openi2pd_storage_broker_t
    openi2pd_router_storage_inherited_t
    openi2pd_data_storage_inherited_t
    openi2pd_torrent_storage_inherited_t
    openi2pd_snark_t)
  require_absent("${te}" "type ${orphan};" "openi2pd.te orphan domain")
endforeach()

# Required file, socket and port types.
foreach(contract IN ITEMS
    "type openi2pd_exec_t;"
    "type openi2pd_tui_exec_t;"
    "type openi2pd_conf_t;"
    "files_config_file(openi2pd_conf_t)"
    "type openi2pd_cert_t;"
    "miscfiles_cert_type(openi2pd_cert_t)"
    "type openi2pd_var_lib_t;"
    "files_type(openi2pd_var_lib_t)"
    "type openi2pd_var_run_t;"
    "files_pid_file(openi2pd_var_run_t)"
    "type openi2pd_log_file_t;"
    "logging_log_file(openi2pd_log_file_t)"
    "type openi2pd_tui_sock_t;"
    "files_type(openi2pd_tui_sock_t)"
    "type openi2pd_torrent_t;"
    "files_type(openi2pd_torrent_t)")
  require_contains("${te}" "${contract}" "openi2pd.te type")
endforeach()

require_absent("${te}" "logging_log_file(openi2pd_log_t)" "openi2pd.te log type collision")

foreach(port_contract IN ITEMS
    "type openi2pd_http_port_t;"
    "type openi2pd_socks_port_t;"
    "type openi2pd_sam_port_t;"
    "type openi2pd_sam_udp_port_t;"
    "type openi2pd_bob_port_t;"
    "type openi2pd_i2cp_port_t;"
    "type openi2pd_i2pcontrol_port_t;"
    "type openi2pd_port_t;"
    "corenet_port(openi2pd_http_port_t)"
    "corenet_port(openi2pd_socks_port_t)"
    "corenet_port(openi2pd_sam_port_t)"
    "corenet_port(openi2pd_sam_udp_port_t)"
    "corenet_port(openi2pd_bob_port_t)"
    "corenet_port(openi2pd_i2cp_port_t)"
    "corenet_port(openi2pd_i2pcontrol_port_t)"
    "corenet_port(openi2pd_port_t)")
  require_contains("${te}" "${port_contract}" "openi2pd.te port type")
endforeach()

foreach(portcon IN ITEMS
    "portcon tcp 4444 gen_context(system_u:object_r:openi2pd_http_port_t,s0)"
    "portcon tcp 4447 gen_context(system_u:object_r:openi2pd_socks_port_t,s0)"
    "portcon tcp 7656 gen_context(system_u:object_r:openi2pd_sam_port_t,s0)"
    "portcon udp 7655 gen_context(system_u:object_r:openi2pd_sam_udp_port_t,s0)"
    "portcon tcp 2827 gen_context(system_u:object_r:openi2pd_bob_port_t,s0)"
    "portcon tcp 7654 gen_context(system_u:object_r:openi2pd_i2cp_port_t,s0)"
    "portcon tcp 7650 gen_context(system_u:object_r:openi2pd_i2pcontrol_port_t,s0)")
  require_contains("${te}" "${portcon}" "openi2pd.te portcon")
endforeach()

# Booleans and defaults.
foreach(boolean IN ITEMS
    "gen_tunable(openi2pd_bind_unreserved_ports, true)"
    "gen_tunable(openi2pd_bind_privileged_ports, false)"
    "gen_tunable(openi2pd_use_syslog, false)"
    "gen_tunable(openi2pd_use_upnp, false)"
    "gen_tunable(openi2pd_core_state_writes, true)")
  require_contains("${te}" "${boolean}" "openi2pd.te boolean")
endforeach()

require_contains("${te_norm}" "tunable_policy(\`openi2pd_bind_unreserved_ports',"
  "openi2pd.te unreserved boolean")
require_contains("${te_norm}"
  "corenet_tcp_bind_all_unreserved_ports(openi2pd_t)"
  "openi2pd.te core unreserved bind")
require_contains("${te_norm}"
  "corenet_tcp_bind_all_unreserved_ports(openi2pd_network_t)"
  "openi2pd.te network unreserved bind")
require_contains("${te_norm}" "tunable_policy(\`openi2pd_use_syslog',"
  "openi2pd.te syslog boolean")
require_contains("${te_norm}" "logging_send_syslog_msg(openi2pd_log_t)"
  "openi2pd.te log syslog")
require_contains("${te_norm}" "tunable_policy(\`openi2pd_use_upnp',"
  "openi2pd.te upnp boolean")
require_contains("${te_norm}" "corenet_udp_sendrecv_ssdp_port(openi2pd_t)"
  "openi2pd.te upnp ssdp")
require_contains("${te_norm}" "tunable_policy(\`openi2pd_core_state_writes',"
  "openi2pd.te core state boolean")
require_contains("${te_norm}"
  "manage_files_pattern(openi2pd_t, openi2pd_var_lib_t, openi2pd_var_lib_t)"
  "openi2pd.te core state writes")

# Core setup, NNP transition, TUI transition and TUI isolation.
require_contains("${te_norm}" "init_daemon_domain(openi2pd_t, openi2pd_exec_t)"
  "openi2pd.te daemon transition")
require_contains("${te_norm}" "init_nnp_daemon_domain(openi2pd_t)"
  "openi2pd.te NNP daemon transition")
require_contains("${te_norm}" "role system_r types openi2pd_t;"
  "openi2pd.te core role")
require_contains("${te_norm}" "application_domain(openi2pd_tui_t, openi2pd_tui_exec_t)"
  "openi2pd.te TUI application domain")
require_contains("${te_norm}" "role unconfined_r types openi2pd_tui_t;"
  "openi2pd.te TUI role")
require_contains("${te_norm}"
  "domtrans_pattern(unconfined_t, openi2pd_tui_exec_t, openi2pd_tui_t)"
  "openi2pd.te TUI transition")
require_contains("${te_norm}" "allow openi2pd_tui_t self:unix_stream_socket"
  "openi2pd.te TUI socket creation")
require_contains("${te_norm}" "userdom_use_user_terminals(openi2pd_tui_t)"
  "openi2pd.te TUI terminals")
require_contains("${te_norm}" "openi2pd_read_conf(openi2pd_tui_t)"
  "openi2pd.te TUI config")
require_contains("${te_norm}" "openi2pd_connect_tui(openi2pd_tui_t)"
  "openi2pd.te TUI socket")

require_contains("${te_norm}"
  "filetrans_pattern( openi2pd_t, openi2pd_var_lib_t, openi2pd_tui_sock_t, sock_file, \"i2pd-tui.sock\" )"
  "openi2pd.te TUI socket file transition")
require_contains("${te_norm}"
  "allow openi2pd_t openi2pd_tui_sock_t:sock_file manage_sock_file_perms"
  "openi2pd.te TUI socket owner")

require_absent("${te_norm}" "openi2pd_tui_t self:tcp_socket" "openi2pd.te TUI network")
require_absent("${te_norm}" "openi2pd_tui_t self:udp_socket" "openi2pd.te TUI network")
require_absent("${te_norm}" "openi2pd_tui_t openi2pd_var_lib_t:file"
  "openi2pd.te TUI state read")
require_absent("${te_norm}" "openi2pd_tui_t openi2pd_var_lib_t:dir manage"
  "openi2pd.te TUI state write")
require_absent("${te_norm}" "manage_files_pattern( openi2pd_tui_t"
  "openi2pd.te TUI file write")
require_absent("${te_norm}" "read_files_pattern( openi2pd_tui_t, openi2pd_var_lib_t"
  "openi2pd.te TUI state read")
require_absent("${te_norm}" "openi2pd_tui_t openi2pd_cert_t"
  "openi2pd.te TUI certificate access")
require_absent("${te_norm}" "openi2pd_tui_t openi2pd_var_lib_t:dir list"
  "openi2pd.te TUI state listing")

# Per-role transitions from the core (and supervisor to log), with NNP.
foreach(worker IN ITEMS
    openi2pd_supervisor_t
    openi2pd_log_t
    openi2pd_router_storage_t
    openi2pd_data_storage_t
    openi2pd_torrent_storage_t
    openi2pd_network_t
    openi2pd_signer_t
    openi2pd_reseed_verifier_t)
  require_contains("${te_norm}"
    "allow openi2pd_t ${worker}:process transition"
    "openi2pd.te core transition")
  require_contains("${te_norm}"
    "allow openi2pd_t ${worker}:process2 { nnp_transition nosuid_transition }"
    "openi2pd.te core NNP transition")
endforeach()

require_contains("${te_norm}"
  "allow openi2pd_supervisor_t openi2pd_log_t:process transition"
  "openi2pd.te supervisor transition")
require_contains("${te_norm}"
  "allow openi2pd_supervisor_t openi2pd_log_t:process2 { nnp_transition nosuid_transition }"
  "openi2pd.te supervisor NNP transition")
require_contains("${te_norm}" "allow openi2pd_t self:process"
  "openi2pd.te core self process")
require_contains("${te_norm}" "setexec" "openi2pd.te core setexec")
require_contains("${te_norm}" "allow openi2pd_t proc_t:dir search_dir_perms"
  "openi2pd.te core proc traversal")
require_contains("${te_norm}" "allow openi2pd_t proc_t:lnk_file read_lnk_file_perms"
  "openi2pd.te core proc symlink")
require_contains("${te_norm}" "allow openi2pd_t proc_t:file { getattr open read write }"
  "openi2pd.te core proc attr")
require_contains("${te_norm}" "allow openi2pd_supervisor_t proc_t:dir search_dir_perms"
  "openi2pd.te supervisor proc traversal")
require_contains("${te_norm}" "allow openi2pd_supervisor_t proc_t:lnk_file read_lnk_file_perms"
  "openi2pd.te supervisor proc symlink")
require_contains("${te_norm}" "allow openi2pd_supervisor_t proc_t:file { getattr open read write }"
  "openi2pd.te supervisor proc attr")

# Core configuration, certificates, state and networking direction.
require_contains("${te_norm}" "openi2pd_read_conf(openi2pd_t)"
  "openi2pd.te core config")
require_contains("${te_norm}" "openi2pd_read_certs(openi2pd_t)"
  "openi2pd.te core certs")
require_contains("${te_norm}" "miscfiles_read_generic_certs(openi2pd_t)"
  "openi2pd.te core generic certs")
require_contains("${te_norm}" "allow openi2pd_t self:netlink_route_socket r_netlink_socket_perms"
  "openi2pd.te core netlink")
require_contains("${te_norm}" "corenet_tcp_connect_all_unreserved_ports(openi2pd_t)"
  "openi2pd.te core connect")
require_contains("${te_norm}" "corenet_tcp_connect_dns_port(openi2pd_t)"
  "openi2pd.te core DNS")
require_contains("${te_norm}" "corenet_udp_sendrecv_ntp_port(openi2pd_t)"
  "openi2pd.te core NTP")
require_contains("${te_norm}" "corenet_tcp_connect_http_port(openi2pd_t)"
  "openi2pd.te core HTTP")
require_contains("${te_norm}" "allow openi2pd_t openi2pd_http_port_t:tcp_socket"
  "openi2pd.te core HTTP port")
require_contains("${te_norm}" "allow openi2pd_t openi2pd_sam_udp_port_t:udp_socket"
  "openi2pd.te core SAM UDP port")
require_contains("${te_norm}" "allow openi2pd_t openi2pd_port_t:tcp_socket"
  "openi2pd.te core transport port")

# No capabilities are granted by default; only the privileged-port
# boolean may introduce net_bind_service through the corenet helpers.
require_absent("${te}" "self:capability" "openi2pd.te default capability")
require_absent("${te}" "capability {" "openi2pd.te default capability")
require_absent("${te}" "net_raw" "openi2pd.te raw capability")
require_contains("${te_norm}" "tunable_policy(\`openi2pd_bind_privileged_ports',"
  "openi2pd.te privileged boolean")
require_contains("${te_norm}"
  "corenet_tcp_bind_all_reserved_ports(openi2pd_t)"
  "openi2pd.te core privileged bind")
require_contains("${te_norm}"
  "corenet_tcp_bind_all_reserved_ports(openi2pd_network_t)"
  "openi2pd.te network privileged bind")

# Storage workers: delegated roots only, no TCP/UDP network.
foreach(storage IN ITEMS
    openi2pd_router_storage_t
    openi2pd_data_storage_t
    openi2pd_torrent_storage_t)
  require_contains("${te_norm}"
    "manage_dirs_pattern( ${storage}, openi2pd_var_lib_t, openi2pd_var_lib_t )"
    "openi2pd.te storage var_lib")
  require_contains("${te_norm}"
    "manage_files_pattern( ${storage}, openi2pd_var_lib_t, openi2pd_var_lib_t )"
    "openi2pd.te storage var_lib")
  require_contains("${te_norm}"
    "manage_dirs_pattern( ${storage}, openi2pd_torrent_t, openi2pd_torrent_t )"
    "openi2pd.te storage torrent root")
  require_contains("${te_norm}"
    "manage_files_pattern( ${storage}, openi2pd_torrent_t, openi2pd_torrent_t )"
    "openi2pd.te storage torrent root")
  require_contains("${te_norm}" "kernel_search_proc(${storage})"
    "openi2pd.te storage proc")
  require_contains("${te_norm}" "kernel_read_proc_symlinks(${storage})"
    "openi2pd.te storage proc")
  require_absent("${te_norm}" "${storage}:tcp_socket"
    "openi2pd.te storage network")
  require_absent("${te_norm}" "${storage}:udp_socket"
    "openi2pd.te storage network")
endforeach()

require_contains("${te_norm}"
  "allow openi2pd_signer_t openi2pd_var_lib_t:file read_inherited_file_perms"
  "openi2pd.te signer key read")
require_absent("${te_norm}" "openi2pd_signer_t openi2pd_var_lib_t:dir"
  "openi2pd.te signer path read")
require_absent("${te_norm}" "openi2pd_reseed_verifier_t openi2pd_var_lib_t"
  "openi2pd.te reseed key path")
require_absent("${te_norm}" "openi2pd_signer_t:tcp_socket"
  "openi2pd.te signer network")
require_absent("${te_norm}" "openi2pd_signer_t:udp_socket"
  "openi2pd.te signer network")
require_absent("${te_norm}" "openi2pd_reseed_verifier_t:tcp_socket"
  "openi2pd.te reseed network")
require_absent("${te_norm}" "openi2pd_reseed_verifier_t:udp_socket"
  "openi2pd.te reseed network")
require_absent("${te_norm}" "allow openi2pd_signer_t self:process fork"
  "openi2pd.te signer fork")
require_absent("${te_norm}" "allow openi2pd_reseed_verifier_t self:process fork"
  "openi2pd.te reseed fork")

# Network worker: sockets only, no persistent file or config writes.
require_contains("${te_norm}"
  "allow openi2pd_network_t self:tcp_socket create_stream_socket_perms"
  "openi2pd.te network TCP")
require_contains("${te_norm}"
  "allow openi2pd_network_t self:udp_socket create_socket_perms"
  "openi2pd.te network UDP")
require_contains("${te_norm}"
  "allow openi2pd_network_t openi2pd_port_t:tcp_socket"
  "openi2pd.te network transport port")
require_contains("${te_norm}"
  "corenet_tcp_connect_all_unreserved_ports(openi2pd_network_t)"
  "openi2pd.te network connect")

foreach(forbidden IN ITEMS
    "allow openi2pd_network_t self:file"
    "openi2pd_network_t openi2pd_var_lib_t"
    "openi2pd_network_t openi2pd_torrent_t"
    "openi2pd_network_t openi2pd_conf_t"
    "openi2pd_network_t openi2pd_cert_t"
    "manage_dirs_pattern( openi2pd_network_t"
    "manage_files_pattern( openi2pd_network_t"
    "manage_sock_files_pattern( openi2pd_network_t"
    "openi2pd_network_t openi2pd_http_port_t"
    "openi2pd_network_t openi2pd_socks_port_t"
    "openi2pd_network_t openi2pd_sam_port_t"
    "openi2pd_network_t openi2pd_sam_udp_port_t"
    "openi2pd_network_t openi2pd_bob_port_t"
    "openi2pd_network_t openi2pd_i2cp_port_t"
    "openi2pd_network_t openi2pd_i2pcontrol_port_t")
  require_absent("${te_norm}" "${forbidden}" "openi2pd.te network isolation")
endforeach()

# Log worker: no service ports, keys or network; syslog gated.
require_contains("${te_norm}" "allow openi2pd_log_t openi2pd_log_file_t:file"
  "openi2pd.te log file")
require_contains("${te_norm}" "miscfiles_read_localization(openi2pd_log_t)"
  "openi2pd.te log localtime")
require_contains("${te_norm}" "logging_send_syslog_msg(openi2pd_log_t)"
  "openi2pd.te log syslog")
require_absent("${te_norm}" "openi2pd_log_t openi2pd_var_lib_t"
  "openi2pd.te log state")
require_absent("${te_norm}" "openi2pd_log_t openi2pd_conf_t"
  "openi2pd.te log config")
require_absent("${te_norm}" "openi2pd_log_t:tcp_socket"
  "openi2pd.te log network")
require_absent("${te_norm}" "openi2pd_log_t:udp_socket"
  "openi2pd.te log network")

# Supervisor: child lifecycle and IPC only.
require_contains("${te_norm}"
  "allow openi2pd_supervisor_t self:unix_stream_socket"
  "openi2pd.te supervisor IPC")
require_absent("${te_norm}" "openi2pd_supervisor_t openi2pd_var_lib_t"
  "openi2pd.te supervisor files")
require_absent("${te_norm}" "openi2pd_supervisor_t openi2pd_conf_t"
  "openi2pd.te supervisor config")
require_absent("${te_norm}" "openi2pd_supervisor_t openi2pd_log_file_t"
  "openi2pd.te supervisor log file")
require_absent("${te_norm}" "openi2pd_supervisor_t:tcp_socket"
  "openi2pd.te supervisor network")
require_absent("${te_norm}" "openi2pd_supervisor_t:udp_socket"
  "openi2pd.te supervisor network")

# File contexts.
foreach(fc_contract IN ITEMS
    "/usr/bin/i2pd -- gen_context(system_u:object_r:openi2pd_exec_t,s0)"
    "/usr/bin/i2pd-tui -- gen_context(system_u:object_r:openi2pd_tui_exec_t,s0)"
    "/etc/i2pd(/.*)? gen_context(system_u:object_r:openi2pd_conf_t,s0)"
    "/usr/share/i2pd(/.*)? gen_context(system_u:object_r:openi2pd_cert_t,s0)"
    "/var/lib/i2pd/i2pd-tui.sock -s gen_context(system_u:object_r:openi2pd_tui_sock_t,s0)"
    "/var/lib/i2pd(/.*)? gen_context(system_u:object_r:openi2pd_var_lib_t,s0)"
    "/run/i2pd(/.*)? gen_context(system_u:object_r:openi2pd_var_run_t,s0)"
    "/var/log/i2pd(/.*)? gen_context(system_u:object_r:openi2pd_log_file_t,s0)")
  require_contains("${fc}" "${fc_contract}" "openi2pd.fc")
endforeach()
require_absent("${fc}" "/var/lib/i2pd/certificates" "openi2pd.fc symlink label")

# Policy interfaces.
foreach(interface_contract IN ITEMS
    "interface(\`openi2pd_domtrans'"
    "interface(\`openi2pd_domtrans_tui'"
    "interface(\`openi2pd_read_conf'"
    "interface(\`openi2pd_read_certs'"
    "interface(\`openi2pd_connect_tui'"
    [=[files_search_var_lib($1)]=]
    "stream_connect_pattern("
    "openi2pd_tui_exec_t")
  require_contains("${ifile}" "${interface_contract}" "openi2pd.if")
endforeach()
require_absent("${ifile}" "openi2pd_var_lib_t:file" "openi2pd.if TUI key access")
require_contains("${ifile}" [=[domtrans_pattern($1, openi2pd_tui_exec_t, openi2pd_tui_t)]=]
  "openi2pd.if TUI transition")

# Worker.cpp transition hook.
require_contains("${worker}" "#if defined(__linux__)" "Worker.cpp Linux guard")
require_contains("${worker}" "SELINUX_CURRENT_PATH = \"/proc/self/attr/current\""
  "Worker.cpp current path")
require_contains("${worker}" "SELINUX_EXEC_PATH = \"/proc/self/attr/exec\""
  "Worker.cpp exec path")
require_contains("${worker}"
  "::open (SELINUX_CURRENT_PATH, O_RDONLY | O_CLOEXEC)"
  "Worker.cpp current open")
require_contains("${worker}"
  "::open (SELINUX_EXEC_PATH, O_WRONLY | O_CLOEXEC)"
  "Worker.cpp exec open")
require_contains("${worker}"
  "currentType.rfind (\"openi2pd_\", 0) != 0 || currentType == target"
  "Worker.cpp confined type guard")
require_contains("${worker}"
  "if (!ApplySELinuxExecContext (selinuxContext)) _exit (127);"
  "Worker.cpp fail closed")
require_contains("${worker}" "[[maybe_unused]] std::string_view selinuxContext"
  "Worker.cpp child context parameter")
require_contains("${worker_norm}" "ApplySELinuxExecContext (selinuxContext)"
  "Worker.cpp child apply")
require_contains("${worker}" "PrepareSELinuxExecContext" "Worker.cpp prepared context")
require_count("${worker}" "PrepareSELinuxExecContext" 3 "Worker.cpp prepared context")
require_count("${worker}" "ExecWorkerChild (*roleId" 2 "Worker.cpp spawn paths")

foreach(role_map IN ITEMS
    "case WorkerRole::Supervisor: return \"openi2pd_supervisor_t\";"
    "case WorkerRole::Log: return \"openi2pd_log_t\";"
    "case WorkerRole::RouterStorageInherited: return \"openi2pd_router_storage_t\";"
    "case WorkerRole::DataStorageInherited: return \"openi2pd_data_storage_t\";"
    "case WorkerRole::TorrentStorageSupervisor: return \"openi2pd_torrent_storage_t\";"
    "case WorkerRole::Network: return \"openi2pd_network_t\";"
    "case WorkerRole::RouterSigner: return \"openi2pd_signer_t\";"
    "case WorkerRole::ReseedVerifier: return \"openi2pd_reseed_verifier_t\";")
  require_contains("${worker_norm}" "${role_map}" "Worker.cpp role map")
endforeach()

require_contains("${worker}" "case WorkerRole::RouterStorage:" "Worker.cpp role map")
require_contains("${worker}" "case WorkerRole::DataStorage:" "Worker.cpp role map")
require_contains("${worker}" "case WorkerRole::TorrentStorage:" "Worker.cpp role map")
require_contains("${worker}" "case WorkerRole::TorrentStorageInherited:" "Worker.cpp role map")

# Operator documentation contracts.
foreach(doc_contract IN ITEMS
    "Scope and limitations"
    "openi2pd_log_file_t"
    "privilege separation"
    "no_new_privs"
    "semanage fcontext"
    "restorecon"
    "Never use `chcon`"
    "semanage port"
    "setsebool -P"
    "getenforce"
    "Enforcing"
    "ausearch"
    "dontaudit"
    "audit2allow"
    "logrotate"
    "Atomic"
    "rpm-ostree"
    "container"
    "/usr/share/selinux/devel/Makefile"
    "openi2pd_tui_sock_t"
    "openi2pd_torrent_t")
  require_contains("${readme}" "${doc_contract}" "README.md")
endforeach()
require_absent("${readme}" "setenforce 0" "README.md permissive advice")
require_contains("${self_text}" "openi2pd_log_file_t" "check-selinux-policy.cmake")
