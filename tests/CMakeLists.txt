# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: CMakeLists.txt.
#
# Registers the C++ tests plus interoperability, Android and static
# source-contract checks as CTest targets. Every dynamic test links
# tests/log-support.cpp and keeps assertions enabled even in Release;
# labels group targets for CTest selection and sanitizer campaigns.
# Platform-only and opt-in checks are registered only when their host,
# dependency, sanitizer or external reference is present.
#

include("${PROJECT_ROOT}/build/cmake/TestAssertions.cmake")

# Sanitizer and fuzz builds execute the same tests with much heavier
# instrumentation; keep a single, explicit budget instead of relying on
# the CTest default (1500 s) or an inert `ctest --timeout` override.
set(I2PD_TEST_TIMEOUT 120)
if(WITH_ADDRSANITIZER OR WITH_THREADSANITIZER OR WITH_UNDEFSANITIZER OR WITH_LEAKSANITIZER)
  set(I2PD_TEST_TIMEOUT 300)
endif()

include("${PROJECT_ROOT}/build/cmake/SanitizerReports.cmake")

# Keep assertions enabled on the test executable even in Release.
# The linked production archives retain their own build flags.
function(i2pd_add_test name)
  add_executable(${name} "${name}.cpp")
  # Every C++ test echoes the product's own diagnostics to stderr as
  # they happen (tests/log-support.cpp). Without it a failing assert
  # would abort with the records still only in the administrative ring,
  # which is invisible to CTest. Fuzz targets skip this unit on purpose.
  target_sources(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/log-support.cpp")
  target_compile_features(${name} PRIVATE cxx_std_23)
  if(name MATCHES "^test-privsep-(protocol|log|authorization|capabilities|supervisor|linux-ipc|linux-sandbox|openbsd-policy|openbsd-imsg|windows-ipc|windows-isolation|windows-supervisor)$")
    # Link the single IPC archive instead of recompiling the same
    # production translation units in every test. Platform libraries
    # (OpenBSD util, Windows advapi32/bcrypt) stay on the archive's
    # interface.
    if(TARGET i2pd_privsep)
      target_link_libraries(${name} PRIVATE i2pd_privsep)
    endif()
  endif()
  if(name MATCHES "^test-tui-(terminal|line-editor|workspace|console|navigation|snapshot-channel|preference-store)$")
    # Presentation tests share the production model with a memory sink.
    # Only the storage test needs the platform-specific file adapter.
    target_include_directories(${name} PRIVATE "${PROJECT_ROOT}/tui")
    if(name STREQUAL "test-tui-preference-store")
      target_sources(${name} PRIVATE "${PROJECT_ROOT}/tui/PreferenceStore.cpp")
      if(WIN32)
        target_link_libraries(${name} PRIVATE advapi32)
      endif()
    elseif(name STREQUAL "test-tui-snapshot-channel")
      target_link_libraries(${name} PRIVATE Threads::Threads)
    endif()
  elseif(name STREQUAL "test-tui-pty")
    # The fixture launches this build's client against a nonexistent
    # private endpoint. It never uses a system installation or daemon.
    add_dependencies(${name} i2pd-tui)
    target_link_libraries(${name} PRIVATE Threads::Threads)
    if(WIN32)
      target_link_libraries(${name} PRIVATE advapi32 shell32)
    endif()
  elseif(name STREQUAL "test-tui-pipe-name")
    # The pipe-name helper is portable; keep the test runnable on Unix
    # as well as Windows.
    target_sources(${name} PRIVATE "${PROJECT_ROOT}/tui/TuiWin32Ipc.cpp")
    target_include_directories(${name} PRIVATE "${PROJECT_ROOT}/tui")
  elseif(name STREQUAL "test-tui-win32-pipe")
    # Exercises the Win32 named-pipe and DACL primitives used by the
    # Windows TUI transport. It does not validate a running console or
    # kernel ACLs across user accounts.
    target_link_libraries(${name} PRIVATE advapi32)
  elseif(name STREQUAL "test-tui-ipc-regression")
    # The real local transport and shared dispatch are not part of
    # libi2pd.
    target_sources(${name} PRIVATE
      "${PROJECT_ROOT}/daemon/TuiServer.cpp"
      "${PROJECT_ROOT}/daemon/TuiServerCommon.cpp"
      "${PROJECT_ROOT}/applications/PrivateStorage.cpp"
      "${PROJECT_ROOT}/applications/RouteGuard.cpp"
      "${PROJECT_ROOT}/tui/TuiClient.cpp")
    target_include_directories(${name} PRIVATE
      "${PROJECT_ROOT}/daemon"
      "${PROJECT_ROOT}/tui")
  elseif(name STREQUAL "test-tui-live-config" OR name STREQUAL "test-runtime-services")
    # Shared typed CONFIG/runtime-service dispatch is daemon-owned.
    target_sources(${name} PRIVATE "${PROJECT_ROOT}/daemon/TuiServerCommon.cpp")
    target_include_directories(${name} PRIVATE "${PROJECT_ROOT}/daemon")
  elseif(name STREQUAL "test-sybil-integration")
    # Sybil persistence/config integration seams are daemon-owned.
    target_sources(${name} PRIVATE
      "${PROJECT_ROOT}/daemon/SybilAdapter.cpp"
      "${PROJECT_ROOT}/daemon/SybilService.cpp")
    target_include_directories(${name} PRIVATE "${PROJECT_ROOT}/daemon")
  endif()
  target_include_directories(${name} PRIVATE "${PROJECT_ROOT}" "${PROJECT_ROOT}/tools")
  target_link_libraries(${name} PRIVATE libi2pd libi2pdclient libi2pdlang i2pd_warnings)
  i2pd_enable_test_assertions(${name})
  i2pd_enable_sanitizers(${name})
  if(name STREQUAL "test-tui-pty")
    add_test(NAME ${name} COMMAND ${name} "$<TARGET_FILE:i2pd-tui>")
    set_tests_properties(${name} PROPERTIES
      SKIP_RETURN_CODE 77
      TIMEOUT ${I2PD_TEST_TIMEOUT})
    set_property(TEST ${name} APPEND PROPERTY LABELS "integration;platform")
  else()
    add_test(NAME ${name} COMMAND ${name})
  endif()
  set_tests_properties(${name} PROPERTIES TIMEOUT ${I2PD_TEST_TIMEOUT})
  set_property(TEST ${name} PROPERTY FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}")
endfunction()

# The BitTorrent client can be compiled out. Keep its engine tests in a
# separate list so WITH_TORRENTS=OFF neither compiles their translation
# units nor hides them as disabled tests at run time.
set(I2PD_TORRENT_TESTS
  test-torrents-admission
  test-torrent-grant
  test-torrent-bencode
  test-torrents-comments
  test-torrents-creator
  test-torrent-payload-storage
  test-torrents-state
  test-torrents-priorities
  test-torrents-rpc
  test-torrents-magnet
  test-torrents-engine-interop
  test-torrents-dht-interop
  test-torrents-security
  test-torrents-verify-parity
  test-torrents-tracker-schedule
  test-torrents-tracker-dispatch
  test-torrents-scheduler
  test-torrents-requests
  test-torrents-dht-protocol
  test-torrents-pex
  test-torrents-concurrency
)

set(I2PD_TESTS
  test-release-assertions
  test-log-diagnostic-sink
  test-http-merge_chunked
  test-http-req
  test-http-res
  test-http-url
  test-http-url_decode
  test-i2ptunnel-http
  test-i2ptunnel-server-http
  test-i2ptunnel-stop
  test-i2ptunnel-filter
  test-i2ptunnel-targets
  test-tunnel-destination-cache
  test-tunnel-config-input
  test-destination-leaseset-session
  test-destination-negative-cache
  test-i2p-service-readiness
  test-deadline-mutex
  test-child-stop-budget
  test-base-64
  test-win32-shutdown-deadline
  test-gost
  test-gost-sig
  test-aeadchacha20poly1305
  test-blind-cache
  test-blinding
  test-elligator
  test-eddsa
  test-command-line-policy
  test-siphash
  test-aes
  test-tui-protocol
  test-tui-live-config
  test-sybil-analysis
  test-sybil-persistence
  test-sybil-integration
  test-identicon-render
  test-tui-terminal
  test-tui-line-editor
  test-tui-workspace
  test-tui-console
  test-tui-navigation
  test-tui-snapshot-channel
  test-tui-preference-store
  test-tui-pipe-name
  test-routerinfo-firewall
  test-su3-bounds
  test-ntcp2-session-confirmed-payload
  test-ntcp2-netid-signal
  test-ntcp2-failstate
  test-ntcp2-handshake-bounds
  test-datagram-options
  test-datagram-dispatch
  test-datagram-version-dispatch
  test-sam-datagram-framing
  test-sam-control-framing
  test-sam-subsessions
  test-streaming-buffer
  test-streaming-throttle
  test-streaming-limitaction
  test-streaming-accept-timeout
  test-streaming-accept-race
  test-stream-creation-sync
  test-udp-ack-lifecycle
  test-streaming-recently-closed
  test-streaming-overlimit-reset
  test-streaming-sendstate
  test-streaming-packet-ownership
  test-streaming-destination-packets
  test-streaming-registration
  test-ratchet-tag-publication
  test-ratchet-key-transaction
  test-log-lifecycle
  test-blinding-b33-strict
  test-crypto-audit-bounds
  test-signed-data-bounds
  test-x25519-rfc7748
  test-reseed-zip-bounds
  test-reseed-outdated-bundle
  test-reseed-lifecycle
  test-reseed-redaction
  test-reseed-netid-url
  test-ssu2-routerinfo-bounds
  test-routerinfo-java213-parsing
  test-routerinfo-rsa-reject
  test-routerinfo-update-transaction
  test-routercontext-update-race
  test-routercontext-service-lifecycle
  test-routercontext-static-keys
  test-routercontext-port-range
  test-router-profile-race
  test-router-profile-storage
  test-profile-static-lifetime
  test-netdb-stop-admission
  test-netdb-clove-origin
  test-netdb-router-admission
  test-netdb-persistence
  test-datagram-receiver-lifecycle
  test-android-daemon-lifecycle
  test-daemon-init-rollback
  test-tunnel-dsm-policy
  test-tunnelconfig-ownership
  test-transport-connector
  test-modern
  test-address-format
  test-util-copy-string
  test-rng-seed
  test-runnableservice-lifecycle
  test-i18n-format
  test-i18n-locale
  test-atomic-shared-ptr
  test-socks-address
  test-socks-resolve
  test-kad-dht
  test-addressbook
  test-addressbook-admin
  test-addressbook-case
  test-addressbook-merge
  test-addressbook-actions
  test-addressbook-cache
  test-addressbook-persistence
  test-addressbook-idn
  test-addressbook-subscription-cadence
  test-addressbook-subscription-tls
  test-addressbook-subscription-redirects
  test-blocklist-parse
  test-blocklist-enforce
  test-ssu2-address-negotiation
  test-ssu2-fragment-ordering
  test-ssu2-session-fragment-bounds
  test-ssu2-control-plane
  test-ssu2-preauth
  test-ssu2-payload-blocks
  test-ssu2-holepunch-whitelist
  test-ssu2-peertest-policy
  test-ssu2-admission
  test-ssu2-proxy-lifecycle
  test-ssu2-socket-lifecycle
  test-ssu2-receive-lifecycle
  test-crypto-wire-validation
  test-crypto-x25519-noise-elligator-mlkem-audit
  test-openssl-capabilities
  test-eciesx25519-ratchet-session
  test-eciesx25519-ratchet-tagsets
  test-signature-identity-hardening
  test-rsa-identity
  test-blinding-b33-hardening
  test-blinding-secret
  test-gost-hash-streaming
  test-leaseset-netdb-2.13-freshness
  test-leaseset2-java213-regression
  test-leaseset2-multikey-negotiation-2026
  test-leaseset2-enc-types
  test-leaseset-encrypted-freshness
  test-netdb-lookup-wire-bounds
  test-netdb-dsrm-correlation
  test-netdb-store-lookup-hardening
  test-protocol-bounds
  test-http-proxy-limits
  test-proxy-auth
  test-i2cp-session-lifecycle
  test-i2cp-delivery-status
  test-i2cp-routing-session-key
  test-i2cp-b33-lookup
  test-i2cp-blinding-info
  test-clientcontext-registry
  test-sam-stream-lifecycle
  test-tunnelpool-zero-hop
  test-tunnel-build-records
  test-tunnel-peer-selector-lifetime
  test-tunnelpool-build-backoff
  test-tunnelpool-test-timing
  test-tunnelpool-reuse-policy
  test-transit-tunnel-build-replay
  test-tunnel-endpoint-fragments
  test-tunnels-inbound-queue
  test-i2np-dispatch-policy
  test-i2np-database-bounds
  test-garlic-clove-policy
  test-tunnelpool-detach-race
  test-artifact-storage
  test-privsep-capabilities
  test-privsep-supervisor
  test-privsep-authorization
  test-tunnels-restart
  test-secure-bytes
  test-timestamp-offset
  test-ntp-timesync-lifecycle
  test-i2pcontrol-json
  test-i2pcontrol-parity
  test-i2pcontrol-socket
  test-i2pcontrol-credential
  test-runtime-services
  test-bob-command
  test-upnp-mapping
  test-transports-prestart-send
)

if(TARGET i2pd-tui)
  list(APPEND I2PD_TESTS test-tui-pty)
endif()

if(WITH_TORRENTS)
  list(APPEND I2PD_TESTS ${I2PD_TORRENT_TESTS} test-boost-linkage)
endif()

if(UNIX)
  # Portable Unix IPC/protocol tests. Platform-specific
  # sandbox/transport tests are registered only below; the source files
  # also contain stubs, but the Linux sandbox test includes
  # <linux/capability.h> before its guard and must never be added to an
  # OpenBSD build.
  list(APPEND I2PD_TESTS
    test-privsep-protocol
    test-privsep-credentials
    test-datastorage-protocol
    test-unix-peer
    test-unix-interfaces
    test-tunnel-storage-scan
    test-tui-ipc-regression)
  # The worker-identity fixture's positive control starts a log
  # worker. Development ports exercise their own role allowlist.
  if(I2PD_UNIX_PORT)
    list(APPEND I2PD_TESTS test-unix-port-policy)
  else()
    list(APPEND I2PD_TESTS test-privsep-log test-privsep-worker-identity)
  endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
  list(APPEND I2PD_TESTS test-freebsd-capsicum)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  list(APPEND I2PD_TESTS
    test-torrent-storage-worker
    test-torrent-storage-lifecycle
    test-router-storage
    test-datastorage-worker
    test-datastorage-client
    test-privsep-linux-ipc
    test-privsep-linux-sandbox)
  if(WITH_TORRENTS)
    list(APPEND I2PD_TESTS test-torrents-dht-persistence)
  endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "OpenBSD")
  list(APPEND I2PD_TESTS
    test-privsep-openbsd-policy
    test-privsep-openbsd-imsg
    test-router-storage
    test-torrent-storage-openbsd)
endif()

if(WIN32)
  # Windows-only transport primitives. The test is compiled but no live
  # console, service account or cross-user ACL check is performed.
  list(APPEND I2PD_TESTS test-tui-win32-pipe test-privsep-windows-ipc test-privsep-windows-isolation
    test-privsep-windows-supervisor test-win32-com-contracts)
endif()

# Scripted mail exchanges require no server or terminal.
if(TARGET i2pd_application_support)
  list(APPEND I2PD_TESTS test-application-platform)
endif()
if(TARGET i2pd-mail)
  list(APPEND I2PD_TESTS test-mail test-mail-imap test-mail-pgp-mime)
  if(UNIX AND NOT ANDROID)
    list(APPEND I2PD_TESTS test-mail-workspace)
  endif()
  if(TARGET i2pd_mail_gpgme AND UNIX AND NOT ANDROID)
    list(APPEND I2PD_TESTS test-mail-pgp-worker test-mail-openpgp)
  endif()
endif()
if(TARGET i2pd_irc)
  list(APPEND I2PD_TESTS test-irc-protocol test-irc-session test-irc-isolated)
  if((UNIX OR WIN32) AND NOT ANDROID)
    list(APPEND I2PD_TESTS test-irc-tunnel)
  endif()
  if(TARGET i2pd-irc)
    list(APPEND I2PD_TESTS test-irc-workspace)
  endif()
  if(TARGET i2pd_otr_provider AND UNIX AND NOT ANDROID)
    list(APPEND I2PD_TESTS test-irc-otr)
  endif()
endif()

# Labeling is mostly name-driven so a new regression joins the broad
# groups without a per-test entry. Explicit blocks in this loop add
# cross-cutting security/memory/platform labels or correct a name that
# does not imply its area. `unit` still covers every C++ test,
# including privileged IPC and storage suites.
foreach(test IN LISTS I2PD_TESTS)
  i2pd_add_test(${test})
  if(test STREQUAL "test-su3-bounds")
    # Only public certificate bytes are copied into the reload fixture.
    target_compile_definitions(${test} PRIVATE
      I2PD_TEST_RESEED_CERT="${PROJECT_ROOT}/contrib/certificates/reseed/orignal_at_mail.i2p.crt"
      I2PD_TEST_RESEED_TIDEPEERS_CERT="${PROJECT_ROOT}/contrib/certificates/reseed/operator_at_tidepeers.org.crt"
      I2PD_TEST_RESEED_CREATIVECOWPAT_CERT="${PROJECT_ROOT}/contrib/certificates/reseed/creativecowpat_at_mail.i2p.crt")
  endif()
  if(test STREQUAL "test-boost-linkage")
    set_property(TEST ${test} APPEND PROPERTY LABELS "ci;torrent")
  endif()
  if(test STREQUAL "test-torrent-storage-worker" OR test STREQUAL "test-torrent-storage-openbsd" OR test STREQUAL "test-torrent-storage-lifecycle" OR test STREQUAL "test-torrents-dht-persistence" OR test STREQUAL "test-router-storage"
      OR test STREQUAL "test-privsep-worker-identity" OR test STREQUAL "test-datastorage-protocol"
      OR test STREQUAL "test-datastorage-worker" OR test STREQUAL "test-datastorage-client"
      OR test STREQUAL "test-freebsd-capsicum" OR test STREQUAL "test-unix-port-policy"
      OR test STREQUAL "test-privsep-openbsd-policy" OR test STREQUAL "test-privsep-credentials"
      OR test STREQUAL "test-privsep-windows-isolation" OR test STREQUAL "test-privsep-windows-supervisor")
    if(TARGET i2pd_privsep)
      target_link_libraries(${test} PRIVATE i2pd_privsep)
    endif()
    set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77)
    set_property(TEST ${test} APPEND PROPERTY LABELS "ipc;security;platform")
  endif()
  if(test STREQUAL "test-unix-peer")
    set_property(TEST ${test} APPEND PROPERTY LABELS "ipc;security;platform")
  endif()
  if(test STREQUAL "test-unix-interfaces")
    set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77)
    set_property(TEST ${test} APPEND PROPERTY LABELS "memory;platform")
  endif()
  if(test STREQUAL "test-tunnel-storage-scan" OR test STREQUAL "test-tunnel-config-input")
    set_tests_properties(${test} PROPERTIES TIMEOUT 20)
    set_property(TEST ${test} APPEND PROPERTY LABELS "security;memory;platform")
  endif()
  if(test STREQUAL "test-artifact-storage" OR test STREQUAL "test-privsep-capabilities" OR test STREQUAL "test-privsep-supervisor"
      OR test STREQUAL "test-privsep-authorization")
    set_property(TEST ${test} APPEND PROPERTY LABELS "ipc;security;memory")
  endif()
  if(test STREQUAL "test-privsep-linux-sandbox")
    set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77)
    set_property(TEST ${test} APPEND PROPERTY LABELS "ipc;security;platform")
  endif()
  if(test STREQUAL "test-application-platform")
    target_link_libraries(${test} PRIVATE i2pd_application_support)
    set_property(TEST ${test} APPEND PROPERTY LABELS "ci;platform;security;tui")
  endif()
  if(test STREQUAL "test-mail" OR test MATCHES "^test-mail-")
    target_link_libraries(${test} PRIVATE i2pd_application_ipc Threads::Threads)
    set_property(TEST ${test} APPEND PROPERTY LABELS "ci;mail;security;tui")
    if(test STREQUAL "test-mail-workspace" AND TARGET i2pd_mail_api)
      target_link_libraries(${test} PRIVATE i2pd_mail_api)
    endif()
    if(test STREQUAL "test-mail-pgp-worker" OR test STREQUAL "test-mail-openpgp")
      target_link_libraries(${test} PRIVATE i2pd_mail_worker)
      set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 150)
      set_property(TEST ${test} APPEND PROPERTY LABELS "ipc;platform")
    endif()
    if(test STREQUAL "test-mail-openpgp")
      target_link_libraries(${test} PRIVATE i2pd_mail_gpgme i2pd_gpgme_provider)
    endif()
  endif()
  if(test MATCHES "^test-irc-")
    if(test STREQUAL "test-irc-workspace")
      target_sources(${test} PRIVATE "${PROJECT_ROOT}/irc/Runtime.cpp")
      target_link_libraries(${test} PRIVATE i2pd_application_ipc Threads::Threads)
    endif()
    target_include_directories(${test} PRIVATE "${PROJECT_ROOT}")
    target_link_libraries(${test} PRIVATE i2pd_irc)
    set_property(TEST ${test} APPEND PROPERTY LABELS "ci;irc;security")
  endif()
  set_property(TEST ${test} APPEND PROPERTY LABELS unit)
  if(test STREQUAL "test-command-line-policy")
    set_property(TEST ${test} APPEND PROPERTY LABELS "ci;security")
  endif()
  if(test STREQUAL "test-signed-data-bounds")
    set_property(TEST ${test} APPEND PROPERTY LABELS "ci;memory;security")
  endif()
  if(test STREQUAL "test-rsa-identity")
    set_property(TEST ${test} APPEND PROPERTY LABELS "i2p;memory;security")
  endif()
  if(test STREQUAL "test-udp-ack-lifecycle")
    set_property(TEST ${test} APPEND PROPERTY LABELS "memory;security")
  endif()
  if(test STREQUAL "test-sybil-integration")
    set_property(TEST ${test} APPEND PROPERTY LABELS "i2p;security;memory")
  endif()
  if(test STREQUAL "test-android-daemon-lifecycle")
    set_property(TEST ${test} APPEND PROPERTY LABELS "android;security")
  endif()
  if(test STREQUAL "test-daemon-init-rollback")
    set_property(TEST ${test} APPEND PROPERTY LABELS "android;security;memory")
  endif()
  if(test STREQUAL "test-i2pcontrol-socket")
    # Root jobs fork a child that drops credentials.
    set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)
    set_property(TEST ${test} APPEND PROPERTY LABELS "ipc;security")
  endif()
  if(test STREQUAL "test-router-profile-race")
    set_property(TEST ${test} APPEND PROPERTY LABELS i2p)
  endif()
  if(test STREQUAL "test-profile-static-lifetime")
    set_property(TEST ${test} APPEND PROPERTY LABELS "i2p;memory;security")
  endif()
  if(test STREQUAL "test-stream-creation-sync")
    set_property(TEST ${test} APPEND PROPERTY LABELS i2p)
  endif()
  if(test STREQUAL "test-datagram-receiver-lifecycle")
    set_property(TEST ${test} APPEND PROPERTY LABELS "i2p;security;memory")
  endif()
  if(test STREQUAL "test-netdb-stop-admission")
    set_property(TEST ${test} APPEND PROPERTY LABELS "i2p;security;memory")
  endif()
  if(test STREQUAL "test-router-profile-storage")
    set_property(TEST ${test} APPEND PROPERTY LABELS "i2p;security;memory")
  endif()
  if(test MATCHES "^test-torrent")
    set_property(TEST ${test} APPEND PROPERTY LABELS torrent)
  endif()
  if(test MATCHES "privsep|tui-ipc|tui-pipe|tui-win32")
    set_property(TEST ${test} APPEND PROPERTY LABELS ipc)
  endif()
  if(test MATCHES "^test-tui")
    set_property(TEST ${test} APPEND PROPERTY LABELS tui)
  endif()
  if(test STREQUAL "test-routercontext-port-range")
    set_property(TEST ${test} APPEND PROPERTY LABELS security)
  endif()
  if(test STREQUAL "test-i2ptunnel-http"
      OR test STREQUAL "test-i2ptunnel-server-http"
      OR test STREQUAL "test-addressbook-admin"
      OR test STREQUAL "test-addressbook-case"
      OR test STREQUAL "test-addressbook-merge"
      OR test STREQUAL "test-addressbook-actions"
      OR test STREQUAL "test-addressbook-cache"
      OR test STREQUAL "test-addressbook-persistence"
      OR test STREQUAL "test-addressbook-idn"
      OR test STREQUAL "test-addressbook-subscription-cadence"
      OR test STREQUAL "test-addressbook-subscription-tls"
      OR test STREQUAL "test-addressbook-subscription-redirects"
      OR test STREQUAL "test-socks-resolve"
      OR test STREQUAL "test-i2ptunnel-stop"
      OR test STREQUAL "test-i2ptunnel-filter"
      OR test STREQUAL "test-i2ptunnel-targets"
      OR test STREQUAL "test-streaming-limitaction"
      OR test STREQUAL "test-reseed-outdated-bundle"
      OR test STREQUAL "test-reseed-lifecycle"
      OR test STREQUAL "test-reseed-redaction"
      OR test STREQUAL "test-reseed-netid-url"
      OR test STREQUAL "test-i2pcontrol-json"
      OR test STREQUAL "test-i2pcontrol-parity"
      OR test STREQUAL "test-i2pcontrol-credential"
      OR test STREQUAL "test-secure-bytes"
      OR test STREQUAL "test-blinding-secret"
      OR test STREQUAL "test-blind-cache"
      OR test STREQUAL "test-i2pcontrol-socket"
      OR test STREQUAL "test-bob-command"
      OR test STREQUAL "test-upnp-mapping"
      OR test STREQUAL "test-blocklist-parse"
      OR test STREQUAL "test-blocklist-enforce"
      OR test STREQUAL "test-tunnelconfig-ownership"
      OR test STREQUAL "test-runnableservice-lifecycle"
      OR test STREQUAL "test-address-format"
      OR test STREQUAL "test-util-copy-string"
      OR test STREQUAL "test-rng-seed"
      OR test STREQUAL "test-i18n-format"
      OR test STREQUAL "test-socks-address"
      OR test STREQUAL "test-openssl-capabilities"
      OR test STREQUAL "test-http-proxy-limits"
      OR test STREQUAL "test-proxy-auth"
      OR test STREQUAL "test-tunnel-build-records"
      OR test STREQUAL "test-tunnel-peer-selector-lifetime"
      OR test STREQUAL "test-tunnelpool-build-backoff"
      OR test STREQUAL "test-tunnelpool-test-timing"
      OR test STREQUAL "test-tunnelpool-reuse-policy"
      OR test STREQUAL "test-transit-tunnel-build-replay"
      OR test STREQUAL "test-tunnel-endpoint-fragments"
      OR test STREQUAL "test-tunnels-inbound-queue"
      OR test STREQUAL "test-i2np-dispatch-policy"
      OR test STREQUAL "test-garlic-clove-policy"
      OR test STREQUAL "test-netdb-clove-origin"
      OR test STREQUAL "test-netdb-router-admission"
      OR test STREQUAL "test-netdb-persistence"
      OR test STREQUAL "test-leaseset-encrypted-freshness"
      OR test STREQUAL "test-ntcp2-failstate"
      OR test STREQUAL "test-ntcp2-netid-signal"
      OR test STREQUAL "test-ssu2-holepunch-whitelist"
      OR test STREQUAL "test-ssu2-admission"
      OR test STREQUAL "test-datagram-dispatch"
      OR test STREQUAL "test-datagram-version-dispatch"
      OR test STREQUAL "test-streaming-accept-timeout"
      OR test STREQUAL "test-streaming-accept-race"
      OR test STREQUAL "test-stream-creation-sync"
      OR test STREQUAL "test-streaming-recently-closed"
      OR test STREQUAL "test-streaming-overlimit-reset"
      OR test STREQUAL "test-streaming-sendstate"
      OR test STREQUAL "test-streaming-packet-ownership"
      OR test STREQUAL "test-streaming-destination-packets"
      OR test STREQUAL "test-streaming-registration"
      OR test STREQUAL "test-ratchet-tag-publication"
      OR test STREQUAL "test-ratchet-key-transaction"
      OR test STREQUAL "test-torrents-admission"
      OR test STREQUAL "test-torrents-rpc"
      OR test STREQUAL "test-torrent-grant"
      OR test STREQUAL "test-torrents-engine-interop"
      OR test STREQUAL "test-torrents-state"
      OR test STREQUAL "test-sam-stream-lifecycle"
      OR test STREQUAL "test-i2cp-b33-lookup"
      OR test STREQUAL "test-i2cp-blinding-info"
      OR test STREQUAL "test-i2cp-delivery-status")
    set_property(TEST ${test} APPEND PROPERTY LABELS "security;memory")
  endif()
  if(test STREQUAL "test-ssu2-socket-lifecycle")
    set_property(TEST ${test} APPEND PROPERTY LABELS "concurrency;security;memory")
  endif()
  # Broad name-pattern labels are additive; a target may carry several.
  # The explicit blocks that follow refine or add labels where a name
  # alone would misclassify the contract.
  if(test MATCHES "crypto|aead|aes|siphash|eddsa|elligator|blinding|su3|reseed|gost|signature|ecies|openssl|http-proxy-limits|protocol-bounds|routerinfo|ssu2|ntcp2|netdb|leaseset|torrents-security|torrents-verify-parity|i2cp-routing-session|sam-control|race|concurrency|sandbox|policy|imsg")
    set_property(TEST ${test} APPEND PROPERTY LABELS security)
  endif()
  if(test MATCHES "bounds|audit|hardening|security|verify-parity|race|concurrency|lifecycle|sandbox|policy")
    set_property(TEST ${test} APPEND PROPERTY LABELS memory)
  endif()
  if(test MATCHES "^test-(http|base-64|gost|aead|blinding|elligator|eddsa|siphash|aes|crypto|ecies|signature|su3|reseed|openssl|ntcp2|ssu2|protocol|netdb|leaseset|routerinfo|routercontext|kad|addressbook|datagram|streaming|timestamp|ntp|i2cp|i2ptunnel|sam|clientcontext|log|tunnel|transport)")
    set_property(TEST ${test} APPEND PROPERTY LABELS i2p)
  endif()
  if(test MATCHES "leaseset|routerinfo-java213|blocklist|blind-cache|torrents-(engine-interop|dht-interop|comments|magnet|creator|verify-parity|tracker-schedule)")
    set_property(TEST ${test} APPEND PROPERTY LABELS interop)
  endif()
  if(test MATCHES "privsep-(linux|openbsd)|tui-win32|privsep-windows|win32-com-contracts")
    set_property(TEST ${test} APPEND PROPERTY LABELS platform)
  endif()
  if(test STREQUAL "test-win32-com-contracts")
    set_property(TEST ${test} APPEND PROPERTY LABELS "security;memory")
  endif()
  if(test MATCHES "routerinfo-firewall")
    set_property(TEST ${test} APPEND PROPERTY LABELS tools)
  endif()
  # Explain the few exceptions to the broad regex labels above.
  if(test STREQUAL "test-child-stop-budget" AND UNIX AND TARGET i2pd_privsep)
    target_link_libraries(${test} PRIVATE i2pd_privsep)
  endif()
  if(test STREQUAL "test-deadline-mutex" OR test STREQUAL "test-child-stop-budget")
    set_property(TEST ${test} APPEND PROPERTY LABELS "ipc;security;memory;concurrency")
  endif()
  if(test STREQUAL "test-i2p-service-readiness" OR test STREQUAL "test-clientcontext-registry")
    set_property(TEST ${test} APPEND PROPERTY LABELS "i2p;security;memory;concurrency")
  endif()
  if(test STREQUAL "test-tunnel-destination-cache")
    set_property(TEST ${test} APPEND PROPERTY LABELS security)
  endif()
  if(test STREQUAL "test-privsep-log" OR test STREQUAL "test-privsep-protocol"
      OR test STREQUAL "test-privsep-linux-ipc" OR test STREQUAL "test-tui-ipc-regression"
      OR test STREQUAL "test-tui-pipe-name")
    set_property(TEST ${test} APPEND PROPERTY LABELS security)
  endif()
  if(test STREQUAL "test-torrents-dht-protocol" OR test STREQUAL "test-torrents-pex"
      OR test STREQUAL "test-torrents-scheduler" OR test STREQUAL "test-torrents-requests"
      OR test STREQUAL "test-torrents-tracker-dispatch"
      OR test STREQUAL "test-tunnels-restart" OR test STREQUAL "test-transit-tunnel-build-replay")
    set_property(TEST ${test} APPEND PROPERTY LABELS "security;memory")
  endif()
  if(test STREQUAL "test-modern")
    set_property(TEST ${test} APPEND PROPERTY LABELS i2p)
  endif()
  if(test STREQUAL "test-x25519-rfc7748")
    set_property(TEST ${test} APPEND PROPERTY LABELS "i2p;security")
  endif()
  if(test STREQUAL "test-ssu2-payload-blocks" OR test STREQUAL "test-i2np-database-bounds")
    set_property(TEST ${test} APPEND PROPERTY LABELS "i2p;security;memory")
  endif()
  if(test STREQUAL "test-i18n-locale" OR test STREQUAL "test-i18n-format"
      OR test MATCHES "^test-tui-(terminal|line-editor|workspace|navigation)$")
    set_property(TEST ${test} APPEND PROPERTY LABELS "docs;i18n;unicode")
  endif()
  if(test MATCHES "^test-tui-(terminal|line-editor|workspace|console|navigation|pty|preference-store|snapshot-channel)$")
    set_property(TEST ${test} APPEND PROPERTY LABELS "tui;security")
  endif()
  if(test STREQUAL "test-tui-snapshot-channel")
    set_property(TEST ${test} APPEND PROPERTY LABELS "ipc;concurrency")
    set_tests_properties(${test} PROPERTIES TIMEOUT 20)
  endif()

  # A privileged/forked subsystem test must not overlap another test
  # that changes the same process-global sandbox or storage state.
  if(test MATCHES "^(test-(privsep-(linux-sandbox|openbsd-policy|credentials|worker-identity|log)|datastorage-(client|worker|protocol)|router-storage|torrent-storage-(worker|lifecycle|openbsd)|freebsd-capsicum))$")
    set_tests_properties(${test} PROPERTIES RUN_SERIAL TRUE)
  endif()
  # These tests still use fixed /tmp names; serialize their shared slot
  # until every test is converted to a per-pid temporary directory.
  if(test STREQUAL "test-i2ptunnel-filter" OR test STREQUAL "test-reseed-outdated-bundle"
      OR test STREQUAL "test-reseed-zip-bounds" OR test STREQUAL "test-privsep-linux-sandbox"
      OR test STREQUAL "test-privsep-openbsd-policy")
    set_tests_properties(${test} PROPERTIES RESOURCE_LOCK openi2pd-fixed-tmp)
  endif()
endforeach()

# Check both accept and reject paths without interpreting host binaries.
# The Linux jobs inspect actual linked files separately.
add_test(NAME elf-hardening-policy
  COMMAND "${CMAKE_COMMAND}" -DSELF_TEST=ON -P "${CMAKE_CURRENT_SOURCE_DIR}/check-elf-hardening.cmake")
set_tests_properties(elf-hardening-policy PROPERTIES LABELS "ci;security" TIMEOUT 30)

# Initialize the provider cache in a separate process. The default
# process-wide snapshot is immutable once published.
if(I2PD_OPENSSL_KIND STREQUAL "OpenSSL" AND TARGET test-openssl-capabilities)
  add_test(NAME test-openssl-capabilities-restricted
    COMMAND test-openssl-capabilities --restricted-provider)
  set_tests_properties(test-openssl-capabilities-restricted PROPERTIES
    TIMEOUT ${I2PD_TEST_TIMEOUT}
    FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}"
    LABELS "unit;i2p;security")
endif()

# Compile-free source contracts below read checked-in files with CMake
# script mode. They never configure, compile, run a project binary or
# start a service; each test name identifies the contract it pins.
# build-system-static is the broad build-policy checker.
add_test(NAME build-system-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-build-system.cmake")
set_tests_properties(build-system-static PROPERTIES
  LABELS "ci;static"
  TIMEOUT 60)

add_test(NAME snark-interop-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-snark-interop.cmake")
set_tests_properties(snark-interop-static PROPERTIES LABELS "ci;static;interop" TIMEOUT 30)

# Control-plane, proxy-handshake and cross-thread lifetime contracts.
# Reads source text only; never invokes a compiler, socket or project
# binary.
add_test(NAME addressbook-rearm-lifetime-static
  COMMAND "${CMAKE_COMMAND}"
    "-DSOURCE_DIR=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-addressbook-rearm-lifetime.cmake")
set_tests_properties(addressbook-rearm-lifetime-static PROPERTIES
  LABELS "static;security;memory" TIMEOUT 30)

add_test(NAME control-log-privacy-static
  COMMAND "${CMAKE_COMMAND}" "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-control-log-privacy.cmake")
set_tests_properties(control-log-privacy-static PROPERTIES
  LABELS "ci;static;security" TIMEOUT 30)

add_test(NAME control-security-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-control-security.cmake")
set_tests_properties(control-security-static PROPERTIES
  LABELS "ci;static;security;memory"
  TIMEOUT 30)

# Windows COM/tray lifecycle source contract; reads only checked-in
# source text and includes negative mutation fixtures.
add_test(NAME win32-com-contracts-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-win32-com-contracts.cmake")
set_tests_properties(win32-com-contracts-static PROPERTIES
  LABELS "ci;static;security;platform"
  TIMEOUT 30)

add_test(NAME timer-cancellation-contract
  COMMAND "${CMAKE_COMMAND}" "-DPROJECT_ROOT=${PROJECT_ROOT}"
    "-DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/test-timer-cancellation-contract.cmake")
set_tests_properties(timer-cancellation-contract PROPERTIES
  LABELS "ci;static;security" TIMEOUT 60)

if(TARGET test-command-line-policy)
  add_test(NAME command-line-policy-rejections
    COMMAND "${CMAKE_COMMAND}"
      "-DTEST_BINARY=$<TARGET_FILE:test-command-line-policy>"
      "-DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/check-command-line-policy.cmake")
  set_tests_properties(command-line-policy-rejections PROPERTIES
    LABELS "ci;security" TIMEOUT 180)
endif()

# Compile-free modern-language policy/availability check. It reads
# AGENTS.md, CMake, Gradle, documentation and the modernization seam
# headers only.
add_test(NAME language-modernization-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-language-modernization.cmake")
set_tests_properties(language-modernization-static PROPERTIES
  LABELS "ci;docs;static"
  TIMEOUT 30)

# Legal/notice and upstream-pin contracts, compile-free.
add_test(NAME legal-metadata-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-legal-metadata.cmake")
set_tests_properties(legal-metadata-static PROPERTIES
  LABELS "ci;docs;static"
  TIMEOUT 30)

add_test(NAME upstream-pins-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-upstream-pins.cmake")
set_tests_properties(upstream-pins-static PROPERTIES
  LABELS "ci;docs;static"
  TIMEOUT 30)

# Compile-free GitHub security integration contract. It reads only the
# policy, issue config, Dependabot/workflow metadata and ignore files.
add_test(NAME security-integration-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-security-integration.cmake")
set_tests_properties(security-integration-static PROPERTIES
  LABELS "ci;security;docs;static"
  TIMEOUT 30)

# Tool inventory and documentation/packaging parity, without compiling
# or running any tool.
add_test(NAME tools-inventory-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-tools-inventory.cmake")
set_tests_properties(tools-inventory-static PROPERTIES
  LABELS "ci;tools;docs;static"
  TIMEOUT 30)

# Static init-system service contract check. It reads the canonical
# service sources and never invokes a shell, service manager or
# compiler.
add_test(NAME services-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-services.cmake")
set_tests_properties(services-static PROPERTIES
  LABELS "ci;services;static"
  TIMEOUT 60)

add_test(NAME unix-services-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-unix-services.cmake")
set_tests_properties(unix-services-static PROPERTIES
  LABELS "ci;packaging;services;static"
  TIMEOUT 30)

# Compile-free packaging/install-contract check. It reads the POSIX
# Makefile, RPM/Docker/static packaging files and CMake install rules
# only.
add_test(NAME packaging-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-packaging.cmake")
set_tests_properties(packaging-static PROPERTIES
  LABELS "ci;packaging;install;static"
  TIMEOUT 30)

# Compile-free SELinux policy contract. It reads the policy sources,
# worker transition code, service unit, RPM integration and README only.
add_test(NAME selinux-policy-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-selinux-policy.cmake")
set_tests_properties(selinux-policy-static PROPERTIES
  LABELS "ci;packaging;security;static"
  TIMEOUT 60)

# Static Agent Skills contract check. It reads the skill frontmatter,
# references and required sections; it does not execute a skill or a
# workflow.
add_test(NAME agent-skills-static
  COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check-agent-skills.cmake")
set_tests_properties(agent-skills-static PROPERTIES
  LABELS "ci;docs;static"
  TIMEOUT 60)

# Shell-level checks that only need the built router binary. The driver
# runs the executable directly with a bounded wait and reports its exit
# status plus captured output: a bare `add_test(... i2pd --version)`
# cannot distinguish a healthy quiet windowed build from a child that is
# blocked on a modal dialog, which is how this test timed out on the
# Windows GUI-subsystem router. The exit status stays authoritative.
if(TARGET i2pd)
  add_test(NAME i2pd-version
    COMMAND "${CMAKE_COMMAND}"
      "-DBINARY=$<TARGET_FILE:i2pd>"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/check-binary-version.cmake")
  set_tests_properties(i2pd-version PROPERTIES
    LABELS "ci;binary;smoke"
    TIMEOUT 30)
  add_test(NAME i2pd-command-line-policy
    COMMAND "${CMAKE_COMMAND}" "-DBINARY=$<TARGET_FILE:i2pd>"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/check-binary-command-line-policy.cmake")
  set_tests_properties(i2pd-command-line-policy PROPERTIES
    LABELS "ci;binary;security" TIMEOUT 120)
endif()

# Interoperability fixtures and documentation/provenance checks. These
# are static and never clone or execute the Java reference.
find_package(Perl)
if(NOT PERL_EXECUTABLE)
  if(I2PD_REQUIRE_PERL)
    message(FATAL_ERROR "I2PD_REQUIRE_PERL=ON but no Perl interpreter was found")
  endif()
  message(STATUS "Perl not found: static interop/documentation checks are not registered")
endif()
if(PERL_EXECUTABLE)
  add_test(NAME perl-android-javadoc-regex
    COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/android-javadoc-regex.t")
  set_tests_properties(perl-android-javadoc-regex PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;android;docs;perl"
    TIMEOUT 60)

  # Compile-free native/Android translation contract. The interpreter
  # comes from the configure step instead of a run-time `find_program`,
  # so the catalog check cannot be skipped by a ctest PATH difference.
  add_test(NAME i18n-static
    COMMAND "${CMAKE_COMMAND}"
      "-DPROJECT_ROOT=${PROJECT_ROOT}"
      "-DPERL_EXECUTABLE=${PERL_EXECUTABLE}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/check-i18n.cmake")
  set_tests_properties(i18n-static PROPERTIES
    LABELS "ci;docs;static"
    TIMEOUT 60)

  add_test(NAME i18n-catalog-fixtures
    COMMAND "${PERL_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/i18n-catalog-fixtures.t")
  set_tests_properties(i18n-catalog-fixtures PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;docs;perl;static"
    TIMEOUT 60)

  add_test(NAME workflow-static
    COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/tools/scripts/check-workflows.pl")
  set_tests_properties(workflow-static PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;static;workflow"
    TIMEOUT 30)

  add_test(NAME interop-static
    COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/interop/check-vectors.pl")
  set_tests_properties(interop-static PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;interop;static"
    TIMEOUT 60)

  add_test(NAME perl-doc-links
    COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/tools/scripts/check-doc-links.pl" docs)
  set_tests_properties(perl-doc-links PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;docs;perl;static"
    TIMEOUT 60)

  add_test(NAME docs-nav-static
    COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/tools/scripts/check-doc-nav.pl" "${PROJECT_ROOT}")
  set_tests_properties(docs-nav-static PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;docs;perl;static"
    TIMEOUT 60)

  # Android static policy tests are compile-free and can run on every
  # host with Perl. Gradle/APK/Lint/device execution remains in the
  # Android job.
  add_test(NAME android-locale-policy
    COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/android/tools/check-android-locales.pl")
  set_tests_properties(android-locale-policy PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;android;perl;static"
    TIMEOUT 60)

  add_test(NAME android-vector-geometry
    COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/android/tools/compact-vector-paths.pl")
  set_tests_properties(android-vector-geometry PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;android;perl;static" TIMEOUT 60)

  add_test(NAME android-javadoc-static
    COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/android/tools/check-android-javadoc.pl"
      --root "${PROJECT_ROOT}/android")
  set_tests_properties(android-javadoc-static PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;android;perl;static"
    TIMEOUT 60)

  add_test(NAME doxygen-static
    COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/tools/scripts/check-doxygen-params.pl"
      --root "${PROJECT_ROOT}")
  set_tests_properties(doxygen-static PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;docs;perl;static"
    TIMEOUT 60)

  add_test(NAME android-jni-symbols-static
    COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/android/tools/check-android-jni-symbols.pl"
      --root "${PROJECT_ROOT}")
  set_tests_properties(android-jni-symbols-static PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;android;perl;static"
    TIMEOUT 60)
  add_test(NAME android-irc-jni-symbols-static
    COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/android/tools/check-android-jni-symbols.pl"
      --irc --root "${PROJECT_ROOT}")
  set_tests_properties(android-irc-jni-symbols-static PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;android;perl;static"
    TIMEOUT 60)
endif()

if(UNIX)
  find_program(SH_EXECUTABLE sh)
  if(SH_EXECUTABLE AND EXISTS "${PROJECT_ROOT}/android/tools/java25-probe/check-config.sh")
    add_test(NAME android-config-static
      COMMAND "${SH_EXECUTABLE}" "${PROJECT_ROOT}/android/tools/java25-probe/check-config.sh")
    set_tests_properties(android-config-static PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      LABELS "ci;android;static"
      TIMEOUT 30)
  endif()
endif()

# Pure parser differential harness for the checked-in Java-derived
# vectors. It links production parsers and needs no Java runtime.
add_executable(interop-vector-peer interop/vector-peer.cpp)
target_compile_features(interop-vector-peer PRIVATE cxx_std_23)
target_link_libraries(interop-vector-peer PRIVATE libi2pd libi2pdclient libi2pdlang i2pd_warnings)
i2pd_enable_test_assertions(interop-vector-peer)
i2pd_enable_sanitizers(interop-vector-peer)
if(PERL_EXECUTABLE)
  add_test(NAME interop-vectors
    COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/interop/check-vectors.pl"
      --binary "$<TARGET_FILE:interop-vector-peer>")
  set_tests_properties(interop-vectors PROPERTIES
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;interop;vectors"
    TIMEOUT 120
    FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}")
endif()

# Current comparison target and historical fixture provenance are
# separate read-only external checkouts. Do not apply old source-line
# citations to a newer release merely by changing its reference pin.
set(I2PD_INTEROP_REFERENCE "" CACHE PATH "Read-only I2P Java 2.14.1 comparison checkout")
option(I2PD_INTEROP_HYBRID "Run the manual Linux Java Noise exchange" OFF)
option(I2PD_INTEROP_IDENTITY "Compare signed public destinations against Java" OFF)
option(I2PD_INTEROP_SU3 "Verify Java ECDSA SU3 reseed fixtures on Linux" OFF)
if(I2PD_INTEROP_HYBRID OR I2PD_INTEROP_SU3 OR I2PD_INTEROP_IDENTITY)
  if(NOT I2PD_INTEROP_REFERENCE OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "Java exchanges require Linux and the external Java reference")
  endif()
  find_package(Java 17 REQUIRED COMPONENTS Runtime Development)
endif()
if(I2PD_INTEROP_HYBRID)
  set(peer_classes "${CMAKE_CURRENT_BINARY_DIR}/hybrid-classes")
  set(peer_source "${CMAKE_CURRENT_SOURCE_DIR}/interop/HybridExchange.java")
  set(java_paths "${I2PD_INTEROP_REFERENCE}/core/java/src:${I2PD_INTEROP_REFERENCE}/router/java/src")
  add_custom_target(hybrid-java
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${peer_classes}"
    COMMAND "${Java_JAVAC_EXECUTABLE}" -proc:none -encoding UTF-8
      -sourcepath "${java_paths}" -d "${peer_classes}" "${peer_source}"
      "${CMAKE_CURRENT_SOURCE_DIR}/interop/NTCP2Record.java"
      "${CMAKE_CURRENT_SOURCE_DIR}/interop/SSU2Record.java"
      "${CMAKE_CURRENT_SOURCE_DIR}/interop/RatchetRecord.java"
    VERBATIM)
  add_executable(hybrid-peer interop/hybrid-peer.cpp)
  target_compile_features(hybrid-peer PRIVATE cxx_std_23)
  target_link_libraries(hybrid-peer PRIVATE libi2pd libi2pdlang i2pd_warnings)
  i2pd_enable_test_assertions(hybrid-peer)
  i2pd_enable_sanitizers(hybrid-peer)
  add_dependencies(hybrid-peer hybrid-java)
  add_test(NAME interop-hybrid
    COMMAND "${Java_JAVA_EXECUTABLE}" "-Di2p.dir.config=${CMAKE_CURRENT_BINARY_DIR}/java-profile"
      -cp "${peer_classes}" HybridExchange "$<TARGET_FILE:hybrid-peer>")
  set_tests_properties(interop-hybrid PROPERTIES LABELS "interop;security" TIMEOUT 120
    DEPENDS interop-reference FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}")
endif()
if(I2PD_INTEROP_IDENTITY)
  set(identity_classes "${CMAKE_CURRENT_BINARY_DIR}/identity-classes")
  add_custom_target(identity-java
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${identity_classes}"
    COMMAND "${Java_JAVAC_EXECUTABLE}" -proc:none -encoding UTF-8
      -sourcepath "${I2PD_INTEROP_REFERENCE}/core/java/src" -d "${identity_classes}"
      "${CMAKE_CURRENT_SOURCE_DIR}/interop/IdentityExchange.java"
    VERBATIM)
  add_executable(identity-peer interop/identity-peer.cpp)
  target_compile_features(identity-peer PRIVATE cxx_std_23)
  target_link_libraries(identity-peer PRIVATE libi2pd libi2pdlang i2pd_warnings)
  i2pd_enable_test_assertions(identity-peer)
  i2pd_enable_sanitizers(identity-peer)
  add_dependencies(identity-peer identity-java)
  add_test(NAME interop-identity
    COMMAND "${Java_JAVA_EXECUTABLE}" -cp "${identity_classes}"
      IdentityExchange "$<TARGET_FILE:identity-peer>")
  set_tests_properties(interop-identity PROPERTIES
    LABELS "interop;security" TIMEOUT 120 DEPENDS interop-reference
    FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}")
endif()
if(I2PD_INTEROP_SU3)
  set(su3_classes "${CMAKE_CURRENT_BINARY_DIR}/su3-classes")
  add_custom_target(su3-java
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${su3_classes}"
    COMMAND "${Java_JAVAC_EXECUTABLE}" -proc:none -encoding UTF-8
      -sourcepath "${I2PD_INTEROP_REFERENCE}/core/java/src" -d "${su3_classes}"
      "${CMAKE_CURRENT_SOURCE_DIR}/interop/Su3Exchange.java"
    VERBATIM)
  add_executable(su3-peer interop/su3-peer.cpp)
  target_compile_features(su3-peer PRIVATE cxx_std_23)
  target_link_libraries(su3-peer PRIVATE libi2pd libi2pdlang i2pd_warnings)
  i2pd_enable_test_assertions(su3-peer)
  i2pd_enable_sanitizers(su3-peer)
  add_dependencies(su3-peer su3-java)
  # Each JVM owns a private temporary profile. No shared trust root.
  set(su3_code 0)
  foreach(curve IN ITEMS P256 P384 P521)
    math(EXPR su3_code "${su3_code} + 1")
    add_test(NAME interop-su3-${curve}
      COMMAND "${Java_JAVA_EXECUTABLE}" -cp "${su3_classes}"
        Su3Exchange "$<TARGET_FILE:su3-peer>" "${su3_code}")
    set_tests_properties(interop-su3-${curve} PROPERTIES
      LABELS "interop;security;reseed" TIMEOUT 120 DEPENDS interop-reference
      FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}")
  endforeach()
endif()
if(I2PD_INTEROP_REFERENCE)
  add_test(NAME interop-reference
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/interop/check-reference.sh")
  set_tests_properties(interop-reference PROPERTIES
    ENVIRONMENT "I2P_JAVA_REFERENCE=${I2PD_INTEROP_REFERENCE}"
    WORKING_DIRECTORY "${PROJECT_ROOT}"
    LABELS "ci;interop;reference"
    TIMEOUT 60)

endif()

set(I2PD_INTEROP_FIXTURE_REFERENCE "" CACHE PATH "Read-only I2P Java 2.13.0 fixture provenance checkout")
if(I2PD_INTEROP_FIXTURE_REFERENCE)
  if(PERL_EXECUTABLE)
    add_test(NAME interop-reference-vectors
      COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/interop/check-vectors.pl"
        --reference "${I2PD_INTEROP_FIXTURE_REFERENCE}" --require-reference
        --binary "$<TARGET_FILE:interop-vector-peer>")
    set_tests_properties(interop-reference-vectors PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      LABELS "ci;interop;reference;vectors"
      TIMEOUT 120
      FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}")
  endif()
endif()

# Optional libFuzzer targets. They are not built by default; when
# enabled, one-input smoke entries are registered under the fuzz label
# while the manual workflow runs each target with a corpus and a
# wall-clock budget.
if(WITH_FUZZERS)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "WITH_FUZZERS requires Clang")
  endif()
  foreach(fuzzer
      fuzz-tui-protocol fuzz-http-parser fuzz-protocol-bounds fuzz-log-record
      fuzz-privsep-protocol fuzz-torrents-parsers fuzz-torrents-krpc
      fuzz-torrents-extensions fuzz-base-blinding fuzz-signature-der
      fuzz-i2np-policy fuzz-i2np-database fuzz-ntcp2-blocks fuzz-sam-control
      fuzz-i2cp-message)
    add_executable(${fuzzer} "fuzz/${fuzzer}.cpp" "fuzz-initialize.cpp")
    target_compile_features(${fuzzer} PRIVATE cxx_std_23)
    # Some fuzzers include privsep/, daemon/ and other project-root
    # headers.
    target_include_directories(${fuzzer} PRIVATE "${PROJECT_ROOT}")
    target_link_libraries(${fuzzer} PRIVATE libi2pd libi2pdclient libi2pdlang i2pd_warnings)
    target_compile_options(${fuzzer} PRIVATE
      -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all
      -fno-omit-frame-pointer)
    i2pd_enable_test_assertions(${fuzzer})
    target_link_options(${fuzzer} PRIVATE -fsanitize=fuzzer,address,undefined)
    # Optional, non-default CTest smoke entry. The manual Fuzzing
    # workflow runs each target for a bounded wall-clock budget with a
    # corpus; this one-input check makes `ctest -L fuzz` useful without
    # making fuzzing part of the normal test build. Keep the smoke pass
    # reproducible from a clean clone. The seed directory is checked in;
    # the per-target artifact directory keeps crash files attributable.
    # A 64 KiB cap leaves the documented larger parser guards reachable
    # without unbounded growth.
    set(_fuzz_max_len 65536)
    if(fuzzer MATCHES "signature")
      set(_fuzz_max_len 1024)
    elseif(fuzzer MATCHES "^(fuzz-(http|tui|sam|i2cp|privsep))")
      set(_fuzz_max_len 16384)
    endif()
    set(_fuzz_corpus "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus/${fuzzer}")
    set(_fuzz_artifacts "${CMAKE_CURRENT_BINARY_DIR}/fuzz-artifacts/${fuzzer}")
    file(MAKE_DIRECTORY "${_fuzz_artifacts}")
    if(EXISTS "${_fuzz_corpus}")
      add_test(NAME fuzz-smoke-${fuzzer}
        COMMAND ${fuzzer} -runs=1 -timeout=25 -max_len=${_fuzz_max_len}
          -artifact_prefix=${_fuzz_artifacts}/ "${_fuzz_corpus}")
    else()
      add_test(NAME fuzz-smoke-${fuzzer}
        COMMAND ${fuzzer} -runs=1 -timeout=25 -max_len=${_fuzz_max_len}
          -artifact_prefix=${_fuzz_artifacts}/)
    endif()
    set_property(TEST fuzz-smoke-${fuzzer} PROPERTY FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}")
    set_tests_properties(fuzz-smoke-${fuzzer} PROPERTIES
      WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
      LABELS "fuzz;smoke"
      TIMEOUT 30)
  endforeach()
endif()
