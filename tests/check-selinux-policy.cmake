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
set(CREDENTIALS_HEADER "${PROJECT_ROOT}/privsep/Credentials.h")
set(CREDENTIALS_CPP "${PROJECT_ROOT}/privsep/Credentials.cpp")
set(CREDENTIALS_TEST "${PROJECT_ROOT}/tests/test-privsep-credentials.cpp")
set(CHECK_SCRIPT "${CMAKE_CURRENT_LIST_FILE}")
set(RPM_SPEC "${PROJECT_ROOT}/contrib/rpm/i2pd.spec")
set(RPM_GIT_SPEC "${PROJECT_ROOT}/contrib/rpm/i2pd-git.spec")
set(RPM_BUILD_HELPER "${PROJECT_ROOT}/contrib/ci/fedora-rpm-build.sh")
set(FEDORA_VM_HELPER "${PROJECT_ROOT}/contrib/ci/fedora-vm-test.sh")
set(FEDORA_ATOMIC_HELPER
  "${PROJECT_ROOT}/contrib/ci/fedora-atomic-vm-test.sh")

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
  # Literal counting, not a regular expression: the needle can contain
  # regex metacharacters such as "(*roleId". string(FIND) has no start
  # offset, so count via a replace-length difference.
  string(LENGTH "${needle}" needle_length)
  if(needle_length EQUAL 0)
    message(FATAL_ERROR "${label}: empty literal needle")
  endif()
  string(LENGTH "${content}" content_length)
  string(REPLACE "${needle}" "" stripped "${content}")
  string(LENGTH "${stripped}" stripped_length)
  math(EXPR count "(${content_length} - ${stripped_length}) / ${needle_length}")
  if(count LESS minimum)
    message(FATAL_ERROR
      "${label}: expected at least ${minimum} literal occurrence(s) of '${needle}', found ${count}")
  endif()
endfunction()

foreach(path IN ITEMS
    "${POLICY_TE}" "${POLICY_IF}" "${POLICY_FC}"
    "${POLICY_README}" "${WORKER_CPP}" "${CREDENTIALS_HEADER}"
    "${CREDENTIALS_CPP}" "${CREDENTIALS_TEST}" "${CHECK_SCRIPT}"
    "${RPM_SPEC}" "${RPM_GIT_SPEC}" "${RPM_BUILD_HELPER}"
    "${FEDORA_VM_HELPER}" "${FEDORA_ATOMIC_HELPER}")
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
file(READ "${CREDENTIALS_HEADER}" credentials_header)
file(READ "${CREDENTIALS_CPP}" credentials)
file(READ "${CREDENTIALS_TEST}" credentials_test)
file(READ "${CHECK_SCRIPT}" self_text)
file(READ "${RPM_SPEC}" rpm_spec)
file(READ "${RPM_GIT_SPEC}" rpm_git_spec)
file(READ "${RPM_BUILD_HELPER}" rpm_build)
file(READ "${FEDORA_VM_HELPER}" fedora_vm)
file(READ "${FEDORA_ATOMIC_HELPER}" fedora_atomic)

string(REPLACE "\n" " " te_norm "${te}")
string(REPLACE "\t" " " te_norm "${te_norm}")
string(REGEX REPLACE " +" " " te_norm "${te_norm}")

string(REPLACE "\n" " " if_norm "${ifile}")
string(REPLACE "\t" " " if_norm "${if_norm}")
string(REGEX REPLACE " +" " " if_norm "${if_norm}")

string(REPLACE "\n" " " worker_norm "${worker}")
string(REPLACE "\t" " " worker_norm "${worker_norm}")
string(REGEX REPLACE " +" " " worker_norm "${worker_norm}")

string(REPLACE "\n" " " credentials_norm "${credentials}")
string(REPLACE "\t" " " credentials_norm "${credentials_norm}")
string(REGEX REPLACE " +" " " credentials_norm "${credentials_norm}")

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
    "type openi2pd_lock_t;"
    "files_type(openi2pd_lock_t)"
    "type openi2pd_pid_t;"
    "files_pid_file(openi2pd_pid_t)"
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

# Loadable policy modules reject base-policy port label statements.
# Default labels use the RPM scriptlet below; port types stay.
require_absent("${te}" "portcon"
  "openi2pd.te loadable-module port label statement")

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
require_contains("${te_norm}" "logging_dgram_send(openi2pd_log_t)"
  "openi2pd.te log syslog")
require_absent("${te_norm}" "logging_send_syslog_msg"
  "openi2pd.te syslog tunable must not assign a typeattribute")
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
require_contains("${te_norm}"
  "allow openi2pd_t openi2pd_var_lib_t:dir { add_name write remove_name }"
  "openi2pd.te mandatory core data-directory entries")
require_contains("${te_norm}"
  "allow openi2pd_t openi2pd_var_run_t:dir { add_name write remove_name }"
  "openi2pd.te mandatory runtime-directory entries")
require_contains("${te_norm}"
  "filetrans_pattern( openi2pd_t, openi2pd_var_lib_t, openi2pd_lock_t, file, \"i2pd.lock\" )"
  "openi2pd.te lock file transition")
require_contains("${te_norm}"
  "create_files_pattern(openi2pd_t, openi2pd_var_lib_t, openi2pd_lock_t)"
  "openi2pd.te lock file creation")
require_contains("${te_norm}"
  "rw_files_pattern(openi2pd_t, openi2pd_var_lib_t, openi2pd_lock_t)"
  "openi2pd.te lock file read/write")
require_contains("${te_norm}"
  "filetrans_pattern( openi2pd_t, openi2pd_var_lib_t, openi2pd_pid_t, file, \"i2pd.pid\" )"
  "openi2pd.te pid file transition")
require_contains("${te_norm}"
  "create_files_pattern(openi2pd_t, openi2pd_var_lib_t, openi2pd_pid_t)"
  "openi2pd.te pid file creation")
require_contains("${te_norm}"
  "rw_files_pattern(openi2pd_t, openi2pd_var_lib_t, openi2pd_pid_t)"
  "openi2pd.te pid file read/write")
require_contains("${te_norm}"
  "delete_files_pattern(openi2pd_t, openi2pd_var_lib_t, openi2pd_pid_t)"
  "openi2pd.te pid file removal")
require_contains("${te_norm}"
  "allow openi2pd_t openi2pd_pid_t:file setattr"
  "openi2pd.te pid file mode restriction")
require_contains("${te_norm}"
  "filetrans_pattern( openi2pd_t, openi2pd_var_run_t, openi2pd_tui_sock_t, sock_file, \"i2pd-tui.sock\" )"
  "openi2pd.te runtime TUI socket transition")

string(FIND "${te}"
  "allow openi2pd_t openi2pd_var_lib_t:dir { add_name write remove_name };"
  mandatory_dir_position)
string(FIND "${te}"
  "create_files_pattern(openi2pd_t, openi2pd_var_lib_t, openi2pd_lock_t)"
  mandatory_lock_position)
string(FIND "${te}"
  "create_files_pattern(openi2pd_t, openi2pd_var_lib_t, openi2pd_pid_t)"
  mandatory_pid_position)
string(FIND "${te}" [=[tunable_policy(`openi2pd_core_state_writes',]=]
  core_state_tunable_position)
if(mandatory_dir_position EQUAL -1 OR mandatory_lock_position EQUAL -1 OR
    mandatory_pid_position EQUAL -1 OR core_state_tunable_position EQUAL -1)
  message(FATAL_ERROR
    "openi2pd.te mandatory lock/pid/TUI-socket authority anchors are missing")
endif()
if(mandatory_dir_position GREATER_EQUAL core_state_tunable_position OR
    mandatory_lock_position GREATER_EQUAL core_state_tunable_position OR
    mandatory_pid_position GREATER_EQUAL core_state_tunable_position)
  message(FATAL_ERROR
    "openi2pd.te mandatory lock/pid/TUI-socket authority must stay outside openi2pd_core_state_writes")
endif()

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
require_contains("${te}" "no distinct /proc/*/attr file"
  "openi2pd.te proc attr residual comment")
require_contains("${te}" "proc_security_t is not the per-process attr"
  "openi2pd.te proc attr residual type distinction")
require_contains("${te}" "latent torrent-storage-supervisor role"
  "openi2pd.te latent torrent supervisor comment")
require_absent("${te_norm}" "openi2pd_torrent_storage_t self:process { fork"
  "openi2pd.te latent torrent supervisor fork")
require_absent("${te_norm}" "openi2pd_torrent_storage_t self:unix_stream_socket"
  "openi2pd.te latent torrent supervisor socket")

# Core configuration, certificates, state and networking direction.
require_contains("${te_norm}" "auth_use_nsswitch(openi2pd_t)"
  "openi2pd.te core NSS lookups")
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
require_contains("${te_norm}"
  "allow openi2pd_t kerberos_port_t:tcp_socket { name_bind name_connect send_msg recv_msg }"
  "openi2pd.te default HTTP proxy base port")
require_contains("${te_norm}"
  "allow openi2pd_t jboss_management_port_t:tcp_socket { name_bind name_connect send_msg recv_msg }"
  "openi2pd.te default SOCKS proxy base port")

# SELinux capability checks are least privilege: the core receives only
# setuid/setgid/setpcap for the documented root-core credential drop and
# net_bind_service inside the unreserved-port boolean. No worker or TUI
# domain and no other capability is allowed.
require_contains("${te_norm}"
  "allow openi2pd_t self:capability { setuid setgid setpcap }"
  "openi2pd.te core credential-drop capabilities")
require_contains("${te_norm}" "allow openi2pd_t self:capability net_bind_service"
  "openi2pd.te core unreserved-port capability")
require_count("${te}" "self:capability" 2
  "openi2pd.te least-privilege capability rules")
string(FIND "${te}" [=[tunable_policy(`openi2pd_bind_unreserved_ports',]=]
  core_unreserved_tunable_position)
string(FIND "${te}" "allow openi2pd_t self:capability net_bind_service;"
  core_net_bind_position)
string(FIND "${te}" [=[tunable_policy(`openi2pd_bind_privileged_ports',]=]
  core_privileged_tunable_position)
if(core_unreserved_tunable_position EQUAL -1 OR
    core_net_bind_position EQUAL -1 OR
    core_privileged_tunable_position EQUAL -1)
  message(FATAL_ERROR
    "openi2pd.te core net_bind_service/unreserved boolean anchors are missing")
endif()
if(core_net_bind_position LESS core_unreserved_tunable_position OR
    core_net_bind_position GREATER core_privileged_tunable_position)
  message(FATAL_ERROR
    "openi2pd.te core net_bind_service must stay inside openi2pd_bind_unreserved_ports")
endif()
require_absent("${te}" "all_capability_perms" "openi2pd.te broad capability set")
require_absent("${te}" "net_raw" "openi2pd.te raw capability")
require_absent("${te}" "sys_admin" "openi2pd.te namespace/admin capability")
require_absent("${te}" "capability2" "openi2pd.te capability2 rule")
foreach(no_capability_domain IN ITEMS
    openi2pd_supervisor_t
    openi2pd_log_t
    openi2pd_router_storage_t
    openi2pd_data_storage_t
    openi2pd_torrent_storage_t
    openi2pd_network_t
    openi2pd_signer_t
    openi2pd_reseed_verifier_t
    openi2pd_tui_t)
  require_absent("${te_norm}" "${no_capability_domain} self:capability"
    "openi2pd.te unnecessary domain capability")
endforeach()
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
require_contains("${te_norm}"
  "allow openi2pd_log_t openi2pd_log_file_t:dir { getattr search add_name write }"
  "openi2pd.te log directory")
require_contains("${te_norm}"
  "allow openi2pd_log_t openi2pd_log_file_t:file { getattr open create setattr write append }"
  "openi2pd.te log file")
require_absent("${te_norm}"
  "openi2pd_log_t openi2pd_log_file_t:dir { getattr search open read lock ioctl write add_name }"
  "openi2pd.te log directory read or broad permissions")
require_absent("${te_norm}"
  "openi2pd_log_t openi2pd_log_file_t:file { getattr open create setattr read write append lock ioctl }"
  "openi2pd.te log file read or broad permissions")
require_absent("${te_norm}"
  "allow openi2pd_log_t openi2pd_log_file_t:file { getattr open create setattr read"
  "openi2pd.te log file content read")
require_absent("${te_norm}"
  "openi2pd_log_t openi2pd_log_file_t:dir { getattr search open read"
  "openi2pd.te log directory listing/read")
require_contains("${te_norm}" "miscfiles_read_localization(openi2pd_log_t)"
  "openi2pd.te log localtime")
require_contains("${te_norm}" "logging_dgram_send(openi2pd_log_t)"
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
    "/var/lib/i2pd/i2pd.lock -- gen_context(system_u:object_r:openi2pd_lock_t,s0)"
    "/var/lib/i2pd/i2pd.pid -- gen_context(system_u:object_r:openi2pd_pid_t,s0)"
    "/var/lib/i2pd/i2pd-tui.sock -s gen_context(system_u:object_r:openi2pd_tui_sock_t,s0)"
    "/var/lib/i2pd(/.*)? gen_context(system_u:object_r:openi2pd_var_lib_t,s0)"
    "/run/i2pd/i2pd-tui.sock -s gen_context(system_u:object_r:openi2pd_tui_sock_t,s0)"
    "/run/i2pd(/.*)? gen_context(system_u:object_r:openi2pd_var_run_t,s0)"
    "/var/log/i2pd(/.*)? gen_context(system_u:object_r:openi2pd_log_file_t,s0)")
  require_contains("${fc}" "${fc_contract}" "openi2pd.fc")
endforeach()
require_absent("${fc}" "/var/lib/i2pd/certificates" "openi2pd.fc symlink label")

# RPM SELinux subpackage and Atomic-safe integration: no /var ghost
# payload, the systemd package provides pkgconfig(systemd) for
# %{?selinux_requires} and systemd-devel supplies headers, default port
# labels use an idempotent semanage scriptlet guarded for absent tools
# or disabled SELinux.
foreach(spec_text IN ITEMS "${rpm_spec}" "${rpm_git_spec}")
  require_contains("${spec_text}" "%{?selinux_requires}"
    "RPM spec SELinux requires macro")
  require_contains("${spec_text}" "BuildRequires: pkgconfig(systemd)"
    "RPM spec pkgconfig(systemd) provider")
  require_contains("${spec_text}" "BuildRequires: systemd-devel"
    "RPM spec systemd development headers")
  require_contains("${spec_text}" "BuildRequires: policycoreutils"
    "RPM spec SELinux policy build tools")
  require_contains("${spec_text}" "BuildRequires: desktop-file-utils"
    "RPM spec desktop validation tool")
  require_contains("${spec_text}" "%{_sysusersdir}/i2pd.conf"
    "RPM spec sysusers filename")
  require_contains("${spec_text}" "%{_tmpfilesdir}/i2pd.conf"
    "RPM spec tmpfiles filename")
  require_contains("${spec_text}" "%tmpfiles_create i2pd.conf"
    "RPM spec tmpfiles scriptlet")
  require_contains("${spec_text}" "Requires(post): systemd"
    "RPM spec systemd scriptlet dependency")
  require_contains("${spec_text}" "Requires(preun): systemd"
    "RPM spec systemd scriptlet dependency")
  require_contains("${spec_text}" "Requires(postun): systemd"
    "RPM spec systemd scriptlet dependency")
  require_contains("${spec_text}"
    "%ctest --output-on-failure --no-tests=error --timeout 300 -L unit"
    "RPM spec CTest invocation")
  require_contains("${spec_text}"
    "desktop-file-validate %{buildroot}%{_datadir}/applications/openi2pd.desktop"
    "RPM spec desktop validation")
  require_contains("${spec_text}" "Requires: perl-interpreter"
    "RPM tools Perl interpreter dependency")
  require_contains("${spec_text}" "Requires: hicolor-icon-theme"
    "RPM TUI icon dependency")
  require_contains("${spec_text}" "Requires(post): selinux-policy-%{selinuxtype}"
    "RPM SELinux scriptlet policy dependency")
  require_contains("${spec_text}" "%config(noreplace) %{_sysconfdir}/i2pd/tunnels.conf.d/README"
    "RPM tunnel README config marker")
  require_absent("${spec_text}" "%ghost"
    "RPM spec must not own ghost payload paths")
  require_absent("${spec_text}" "%{_sharedstatedir}/selinux"
    "RPM spec must not own the SELinux store path")
  require_contains("${spec_text}" "selinuxenabled 2>/dev/null"
    "RPM SELinux port scriptlet guard")
  require_contains("${spec_text}" "command -v semanage"
    "RPM SELinux port scriptlet semanage guard")
  foreach(port_entry IN ITEMS
      "tcp 4444 openi2pd_http_port_t"
      "tcp 4447 openi2pd_socks_port_t"
      "tcp 7656 openi2pd_sam_port_t"
      "udp 7655 openi2pd_sam_udp_port_t"
      "tcp 2827 openi2pd_bob_port_t"
      "tcp 7654 openi2pd_i2cp_port_t"
      "tcp 7650 openi2pd_i2pcontrol_port_t")
    require_contains("${spec_text}" "openi2pd_label_port ${port_entry}"
      "RPM SELinux default port label")
    require_contains("${spec_text}" "openi2pd_unlabel_port ${port_entry}"
      "RPM SELinux default port removal")
  endforeach()
endforeach()

require_contains("${rpm_build}" "systemd-devel"
  "Fedora build helper systemd development headers")
require_contains("${rpm_build}" "systemd-rpm-macros systemd systemd-devel"
  "Fedora build helper installs systemd pkgconfig provider and headers")
require_contains("${rpm_build}" [=[/var | /var/*)]=]
  "Fedora build helper rejects all /var payload paths")
require_absent("${rpm_build}" "createrepo_c"
  "Fedora build helper unused package")
require_absent("${rpm_build}" "chrpath"
  "Fedora build helper unused package")
require_contains("${rpm_build}" "openi2pd_http_port_t"
  "Fedora build helper SELinux scriptlet check")
require_contains("${fedora_vm}" "host-diagnostics.txt"
  "Fedora VM helper host diagnostics")
require_contains("${fedora_vm}" "openi2pd_lock_t"
  "Fedora VM helper lock label validation")
require_contains("${fedora_vm}" "openi2pd_http_port_t"
  "Fedora VM helper port label validation")
require_contains("${fedora_atomic}"
  "/usr/libexec/openi2pd/openi2pd-bootc-validate.sh"
  "Atomic VM helper lint-safe validation path")
require_absent("${fedora_atomic}" "/usr/local/sbin/openi2pd"
  "Atomic VM helper must not install under /usr/local")
require_contains("${fedora_atomic}" "/run/dnf"
  "Atomic VM helper build residue cleanup")
require_contains("${fedora_atomic}" "/var/log/dnf5.log*"
  "Atomic VM helper build residue cleanup")
require_contains("${fedora_atomic}" "service-disabled"
  "Atomic VM helper default service state check")
require_contains("${fedora_atomic}" "rpm-verify"
  "Atomic VM helper RPM verification check")
require_contains("${fedora_atomic}" "host-diagnostics.txt"
  "Atomic VM helper host diagnostics")

# Policy interfaces.
foreach(interface_contract IN ITEMS
    "interface(\`openi2pd_domtrans'"
    "interface(\`openi2pd_domtrans_tui'"
    "interface(\`openi2pd_read_conf'"
    "interface(\`openi2pd_read_certs'"
    "interface(\`openi2pd_connect_tui'"
    [=[files_search_var_lib($1)]=]
    [=[files_search_pids($1)]=]
    "stream_connect_pattern("
    "openi2pd_tui_exec_t")
  require_contains("${ifile}" "${interface_contract}" "openi2pd.if")
endforeach()
require_absent("${ifile}" "openi2pd_var_lib_t:file" "openi2pd.if TUI key access")
require_contains("${ifile}" [=[domtrans_pattern($1, openi2pd_tui_exec_t, openi2pd_tui_t)]=]
  "openi2pd.if TUI transition")
require_contains("${ifile}" [=[allow $1 openi2pd_var_run_t:dir search_dir_perms;]=]
  "openi2pd.if runtime TUI socket traversal")
require_count("${ifile}" "stream_connect_pattern(" 2
  "openi2pd.if TUI socket locations")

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
require_contains("${worker}" "enum class SELinuxExecState"
  "Worker.cpp SELinux tri-state")
require_contains("${worker}" "SELinuxExecState::DisabledNotConfined"
  "Worker.cpp SELinux disabled/unconfined state")
require_contains("${worker}" "SELinuxExecState::Prepared"
  "Worker.cpp SELinux prepared state")
require_contains("${worker}" "SELinuxExecState::Error"
  "Worker.cpp SELinux error state")
require_contains("${worker}"
  "SELINUX_POLICY_ENFORCE_PATH = \"/sys/fs/selinux/enforce\""
  "Worker.cpp SELinux policy filesystem probe")
require_contains("${worker}" "SELinuxPolicyFilesystemPresent"
  "Worker.cpp SELinux disabled detection")
require_contains("${worker}" "return errno != ENOENT && errno != ENOTDIR;"
  "Worker.cpp SELinux probe fails closed on denial")
require_contains("${worker}" "const int openError = errno;"
  "Worker.cpp SELinux open errno capture")
require_contains("${worker}"
  "if ((openError == ENOENT || openError == ENOTDIR) && !SELinuxPolicyFilesystemPresent ()) return result;"
  "Worker.cpp SELinux open failure checks policy filesystem")
require_absent("${worker}" "if (errno == ENOENT || errno == ENOTDIR) return result;"
  "Worker.cpp SELinux unchecked open failure no-op")
require_contains("${worker}" "currentType.rfind (\"openi2pd_\", 0) != 0"
  "Worker.cpp confined type guard")
require_contains("${worker}" "SELinux worker role has no domain mapping"
  "Worker.cpp unmapped role refusal")
require_contains("${worker}" "if (selinuxContext.state == SELinuxExecState::Error)"
  "Worker.cpp pre-fork error refusal")
require_count("${worker}" "if (selinuxContext.state == SELinuxExecState::Error)" 2
  "Worker.cpp pre-fork error refusal on both spawn paths")
require_contains("${worker}" "worker SELinux transition failed: "
  "Worker.cpp non-secret SELinux diagnostic")
require_contains("${worker}"
  "ApplySELinuxExecContext (const SELinuxExecContext & prepared) noexcept"
  "Worker.cpp prepared context apply")
require_contains("${worker}"
  "if (prepared.state == SELinuxExecState::Error) return false;"
  "Worker.cpp child error fail closed")
require_contains("${worker}"
  "if (prepared.state == SELinuxExecState::DisabledNotConfined) return true;"
  "Worker.cpp disabled/unconfined no-op")
require_contains("${worker}"
  "if (!ApplySELinuxExecContext (selinuxContext)) _exit (127);"
  "Worker.cpp fail closed")
require_contains("${worker}"
  "[[maybe_unused]] const SELinuxExecContext & selinuxContext"
  "Worker.cpp child context parameter")
require_contains("${worker_norm}" "ApplySELinuxExecContext (selinuxContext)"
  "Worker.cpp child apply")
require_contains("${worker}" "PrepareSELinuxExecContext" "Worker.cpp prepared context")
require_count("${worker}" "PrepareSELinuxExecContext" 3 "Worker.cpp prepared context")
string(REPLACE "ExecWorkerChild ( *roleId" "ExecWorkerChild (*roleId" worker_calls "${worker_norm}")
require_count("${worker_calls}" "ExecWorkerChild (*roleId" 2 "Worker.cpp spawn paths")
require_contains("${worker}" "if (credentials.uid == 0 || credentials.gid == 0)"
  "Worker.cpp spawn refuses uid or gid 0")
require_count("${worker}" "if (credentials.uid == 0 || credentials.gid == 0)" 2
  "Worker.cpp spawn refuses uid or gid 0 on both paths")
foreach(forbidden_selinux IN ITEMS
    "if (fd < 0) return { };"
    "if (!target) return { };"
    "currentType.rfind (\"openi2pd_\", 0) != 0 || currentType == target"
    "[[maybe_unused]] std::string_view selinuxContext")
  require_absent("${worker}" "${forbidden_selinux}"
    "Worker.cpp SELinux fail-open pattern")
endforeach()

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

# Supplementary groups: primary-group duplication is accepted, foreign
# groups and unconfigured identities fail closed, and the forked child
# inspects the list with bounded stack storage only.
foreach(credentials_contract IN ITEMS
    "MAX_INSPECTED_SUPPLEMENTARY_GROUPS = 64"
    "SupplementaryGroupsMatchPrimary (gid_t primaryGid) noexcept"
    "if (primaryGid == 0) return false;"
    "const int count = ::getgroups (0, nullptr);"
    "if (count == 0) return true;"
    "if (count < 0 || count > MAX_INSPECTED_SUPPLEMENTARY_GROUPS) return false;"
    "if (groups[index] != primaryGid) return false;"
    "if (!credentials.configured)"
    "return SupplementaryGroupsMatchPrimary (static_cast<gid_t> (::getegid ()));"
    "SupplementaryGroupsMatchPrimary (static_cast<gid_t> (credentials.gid))"
    "if (!SupplementaryGroupsMatchPrimary (static_cast<gid_t> (credentials.gid))) return false;")
  require_contains("${credentials_norm}" "${credentials_contract}"
    "Credentials.cpp supplementary groups")
endforeach()
require_contains("${credentials_norm}"
  "if (resolvedUid == 0) return i2p::unexpected (std::string (\"privsep.user must not be the superuser\"));"
  "Credentials.cpp uid 0 refusal")
require_contains("${credentials_norm}" "if (resolvedGid == 0)"
  "Credentials.cpp primary gid 0 refusal")
require_contains("${credentials}" "privsep.user primary group must not be the superuser group"
  "Credentials.cpp primary gid 0 diagnostic")
require_contains("${credentials_norm}" "if (resolvedGidExplicit == 0)"
  "Credentials.cpp explicit gid 0 refusal")
require_contains("${credentials}" "privsep.group must not be the superuser group"
  "Credentials.cpp explicit gid 0 diagnostic")
require_contains("${credentials_norm}"
  "if (credentials.uid == 0 || credentials.gid == 0) return false;"
  "Credentials.cpp drop refuses uid or gid 0")
require_contains("${credentials_header}" "WorkerCredentials GetWorkerCredentials ();"
  "Credentials.h value-returning snapshot")
require_absent("${credentials_header}" "const WorkerCredentials & GetWorkerCredentials"
  "Credentials.h reference-returning snapshot")
require_absent("${credentials}" "thread_local WorkerCredentials snapshot"
  "Credentials.cpp thread-local overwritten snapshot")
require_count("${credentials}" "WorkerCredentials GetWorkerCredentials ()" 2
  "Credentials.cpp POSIX and Windows value-returning snapshot")
require_absent("${credentials}" "if (!credentials.configured) return true;"
  "Credentials.cpp unconfigured foreign group fail-open")
require_absent("${credentials}" "::getgroups (0, nullptr) != 0"
  "Credentials.cpp empty-only supplementary check")
foreach(credentials_test_contract IN ITEMS
    "SupplementaryGroupsAllowed"
    "CheckPreDroppedSupplementary"
    "CheckUnconfiguredSupplementary"
    "currentSupplementaryAllowed"
    "mixedGroups"
    "rootGroupName"
    "zeroGroupConfigured"
    "zeroGroupUnconfigured"
    "retainedReference"
    "heldSnapshot")
  require_contains("${credentials_test}" "${credentials_test_contract}"
    "test-privsep-credentials.cpp supplementary group regression")
endforeach()
require_absent("${credentials_test}" "CheckCredentialDrop (*target, true, true);"
  "test-privsep-credentials.cpp old root-group seed signature")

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
    "openi2pd_torrent_t"
    "openi2pd_lock_t"
    "openi2pd_var_run_t"
    "semanage port -a"
    "loadable policy module"
    "ATOMIC_VM_ALLOW_TCG"
    "proc_t"
    "proc_security_t"
    "no distinct `/proc/*/attr` file type"
    "openi2pd_pid_t"
    "auth_use_nsswitch"
    "files_search_pids"
    "Landlock"
    "type-level"
    "primary-group-only supplementary"
    "least-privilege core capability rules"
    "gid 0 rejection"
    "value-snapshot credential reads"
    "net_bind_service"
    "setpcap"
    "latent"
    "torrent-storage-supervisor"
    "kerberos_port_t"
    "jboss_management_port_t")
  require_contains("${readme}" "${doc_contract}" "README.md")
endforeach()
require_absent("${readme}" "setenforce 0" "README.md permissive advice")
require_contains("${self_text}" "openi2pd_log_file_t" "check-selinux-policy.cmake")
require_contains("${self_text}" "openi2pd_pid_t" "check-selinux-policy.cmake")
