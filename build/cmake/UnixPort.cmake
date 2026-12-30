# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Check linked userland facilities separately from the kernel controls
# installed by each worker. No target programs run during these probes.

include(CheckCXXSourceCompiles)
include(CMakePushCheckState)

function(i2pd_check_unix_port)
  if(APPLE AND WITH_STATIC)
    message(FATAL_ERROR "Darwin requires a dynamically linked system runtime")
  endif()
  cmake_push_check_state(RESET)
  set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
  set(CMAKE_REQUIRED_INCLUDES "${PROJECT_ROOT}/libi2pd")
  # Include the production headers. Recheck after a sysroot or SDK
  # change even if the configuration already has an earlier answer.
  unset(I2PD_PORT_HAS_UNIX_PEER CACHE)
  check_cxx_source_compiles([=[
    #include <sys/types.h>
    #include <sys/socket.h>
    #include <fcntl.h>
    #include <unistd.h>
    #include "I2PEndian.h"
    #include "UnixPeer.h"
    static_assert(i2p::ipc::HasUnixPeerCredentials);
    int main(int argc, char **) {
      auto peer = i2p::ipc::UnixPeerCredentials(argc);
      auto value = htobe32(static_cast<uint32_t>(argc));
      return !peer || issetugid() || be32toh(value) != static_cast<uint32_t>(argc)
          || fcntl(argc, F_DUPFD_CLOEXEC, 3) < 0;
    }
  ]=] I2PD_PORT_HAS_UNIX_PEER)
  if(NOT I2PD_PORT_HAS_UNIX_PEER)
    message(FATAL_ERROR "Required Unix peer identity, endian or descriptor operations unavailable")
  endif()

  if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    unset(I2PD_PORT_HAS_CAPSICUM CACHE)
    check_cxx_source_compiles([=[
      #include <sys/types.h>
      #include <sys/capsicum.h>
      #include <sys/procctl.h>
      #include <sys/socket.h>
      #include <sys/un.h>
      #include <fcntl.h>
      #include <stdlib.h>
      #include <unistd.h>
      int main(int argc, char **argv) {
        cap_rights_t rights, actual;
        cap_rights_init(&rights, CAP_EVENT);
        cap_rights_set(&rights, CAP_RECV, CAP_SEND);
        cap_rights_set(&rights, CAP_FSTATAT, CAP_WRITE, CAP_FSYNC, CAP_LINKAT_SOURCE,
            CAP_LINKAT_TARGET, CAP_RENAMEAT_SOURCE, CAP_RENAMEAT_TARGET, CAP_MKDIRAT,
            CAP_CREATE, CAP_UNLINKAT);
        static_assert(O_PATH != 0 && O_EXEC != 0);
        static_assert(MSG_EOR != 0 && MSG_CMSG_CLOEXEC != 0 && SOCK_SEQPACKET != 0);
        static_assert(CMSG_SPACE(SOCKCRED2SIZE(CMGROUP_MAX)) + CMSG_SPACE(sizeof(int)) <= 256);
        unsigned mode = 0;
        uint32_t mask = 0;
        int flags = PROC_NO_NEW_PRIVS_ENABLE;
        int tracing = PROC_TRACE_CTL_DISABLE_EXEC;
        uid_t ruid, euid, suid;
        gid_t rgid, egid, sgid;
        char *empty[] = {nullptr};
        struct sockcred2 credentials{};
        arc4random_buf(&mode, sizeof(mode));
        closefrom(argc);
        return cap_enter() || cap_getmode(&mode)
            || cap_rights_limit(argc, &rights) || cap_rights_get(argc, &actual)
            || !cap_rights_contains(&actual, &rights)
            || cap_ioctls_limit(argc, nullptr, 0) || cap_ioctls_get(argc, nullptr, 0)
            || cap_fcntls_limit(argc, 0) || cap_fcntls_get(argc, &mask)
            || procctl(P_PID, 0, PROC_NO_NEW_PRIVS_CTL, &flags)
            || procctl(P_PID, 0, PROC_NO_NEW_PRIVS_STATUS, &flags)
            || procctl(P_PID, 0, PROC_TRACE_CTL, &tracing)
            || procctl(P_PID, 0, PROC_TRACE_STATUS, &tracing)
            || getresuid(&ruid, &euid, &suid) || getresgid(&rgid, &egid, &sgid)
            || fexecve(argc, argv, empty)
            || setsockopt(argc, SOL_LOCAL, LOCAL_CREDS_PERSISTENT, &flags, sizeof(flags))
            || credentials.sc_version == SCM_CREDS2;
      }
    ]=] I2PD_PORT_HAS_CAPSICUM)
    if(NOT I2PD_PORT_HAS_CAPSICUM)
      message(FATAL_ERROR "FreeBSD requires Capsicum, procctl and persistent local credentials")
    endif()
  endif()
  cmake_pop_check_state()
endfunction()

# FindCurses can return a library with a compatible basename but no
# ncurses header or wide-character entry points in the selected prefix.
function(i2pd_check_port_terminal output)
  cmake_push_check_state(RESET)
  set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
  set(CMAKE_REQUIRED_INCLUDES ${CURSES_INCLUDE_DIRS})
  set(CMAKE_REQUIRED_LIBRARIES ${CURSES_LIBRARIES})
  unset(I2PD_PORT_HAS_WIDE_NCURSES CACHE)
  check_cxx_source_compiles([=[
    #include <cwchar>
    #include <ncurses.h>
    #ifndef NCURSES_VERSION
    #error ncurses is required
    #endif
    int main() {
      wint_t value{};
      cchar_t cell{};
      return wadd_wch(stdscr, &cell) == ERR || wget_wch(stdscr, &value) == ERR;
    }
  ]=] I2PD_PORT_HAS_WIDE_NCURSES)
  set(${output} "${I2PD_PORT_HAS_WIDE_NCURSES}" PARENT_SCOPE)
  cmake_pop_check_state()
endfunction()
