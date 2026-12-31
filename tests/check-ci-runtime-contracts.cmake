# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Compile-free guards for runtime fixes and their regression wiring.
#
# Source text cannot prove a lifetime, lock or error path at run time;
# these checks keep the specific ordering, ownership, admission and
# diagnostic shapes that behavioral tests in manual CI exercise.
# Several blocks also read tests/CMakeLists.txt and test sources to pin
# regression registration, so deleting a test is caught here too. The
# checks are lexical and intentionally conservative: a legitimate
# refactor updates the contract together with the source and test.
# No checker configures, compiles or runs a project binary.

function(require_runtime_source path needle)
  file(READ "${PROJECT_ROOT}/${path}" source)
  string(FIND "${source}" "${needle}" position)
  if(position EQUAL -1)
    # Fail the script but collect independent contract errors too.
    message(SEND_ERROR "Missing runtime contract in ${path}: ${needle}")
  endif()
endfunction()

require_runtime_source("libi2pd/Destination.cpp"
  "streamRequestComplete.wait (l, [&done] { return done; });")
require_runtime_source("libi2pd/Destination.cpp"
  "GetService ().get_executor ().running_in_this_thread ()")
file(READ "${PROJECT_ROOT}/libi2pd/Destination.cpp" destination_sync)
if(destination_sync MATCHES "volatile bool done")
  message(FATAL_ERROR "Volatile cannot synchronize stream completion")
endif()
require_runtime_source("libi2pd_client/AddressBook.h"
  "std::atomic<bool> m_IsLoaded;")
require_runtime_source("libi2pd/Reseed.cpp"
  "cv.wait_for (lock, token, delay, [] { return false; });")
require_runtime_source("tests/CMakeLists.txt" "test-stream-creation-sync")
require_runtime_source("tests/test-stream-creation-sync.cpp"
  "destination->CreateStream (blinded)")
require_runtime_source("tests/test-stream-creation-sync.cpp"
  "destination->CreateStream (remote)")
require_runtime_source("libi2pd/Destination.cpp"
  "dest, port, wait.get_token ()")
require_runtime_source("libi2pd/Destination.cpp"
  "if (m_LeaseSetRequests.size () >= MAX_DESTINATION_LOOKUPS)")
require_runtime_source("tests/test-destination-leaseset-session.cpp"
  "LeaseSetLookupTestAccess::CheckLookupInterests (*owner);")
require_runtime_source("tests/test-leaseset-encrypted-freshness.cpp"
  "CancelDestinationRequestWithEncryptedLeaseSet (restricted);")

require_runtime_source("libi2pd_client/TorrentsDHT.cpp"
  "if (RAND_bytes (m_NodeID.data () + 6, static_cast<int> (m_NodeID.size () - 6)) != 1)")
require_runtime_source("libi2pd_client/TorrentsDHT.cpp"
  "if (!IsInitialized ()) return;")
require_runtime_source("libi2pd_client/TorrentsTunnel.cpp"
  "if (candidate->IsInitialized ()) m_DHT = std::move (candidate);")

require_runtime_source("privsep/WindowsSupervisor.cpp"
  "WaitForSingleObject (m_Worker->process.Native (), 0)")
require_runtime_source("privsep/WindowsSupervisor.cpp"
  "GetExitCodeProcess (m_Worker->process.Native (), &exitCode)")
require_runtime_source("tests/test-tui-protocol.cpp"
  "std::fflush (stderr);")

file(READ "${PROJECT_ROOT}/privsep/WindowsIpc.cpp" windows_runtime_source)
if(windows_runtime_source MATCHES "WindowsChannel candidate \\(m_Pipe"
    OR windows_runtime_source MATCHES "candidate[.]Release \\(\\)")
  message(FATAL_ERROR "Accepted channels must not share listener ownership")
endif()
require_runtime_source("privsep/WindowsIpc.cpp"
  "WindowsChannel candidate (candidatePipe, true);")
require_runtime_source("privsep/WindowsIpc.cpp"
  "channel.ReceiveUntil (deadline)")
require_runtime_source("privsep/WindowsIpc.cpp"
  "std::min (deadline, DeadlineAfter (WORKER_HELLO_TIMEOUT_MS))")
require_runtime_source("privsep/WindowsIpc.cpp"
  "OpenThreadToken (GetCurrentThread (), TOKEN_QUERY, TRUE, &token)")
require_runtime_source("privsep/WindowsIpc.cpp"
  "GetLastError () == ERROR_ACCESS_DENIED) output = openNull (GENERIC_READ)")
require_runtime_source("privsep/WindowsIpc.cpp"
  "if (input == INVALID_HANDLE_VALUE) return InheritedWorkerStandardHandlesAreSafeSink ();")
require_runtime_source("privsep/WindowsIpc.cpp"
  "if (GetFileType (handle) != FILE_TYPE_CHAR) return false;")
require_runtime_source("privsep/WindowsIpc.cpp"
  "if (GetConsoleMode (handle, &mode)) return false;")
require_runtime_source("privsep/WindowsIpc.cpp"
  "SetSecurityInfo (")
require_runtime_source("privsep/WindowsIpc.cpp"
  "LABEL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, sacl)")
require_runtime_source("privsep/WindowsIpc.cpp"
  "SetSecurityInfo(pipe low label):")
require_runtime_source("privsep/WindowsIpc.cpp"
  "pipe low-integrity label readback failed")
require_runtime_source("privsep/WindowsIpc.cpp"
  "CreateFile(worker pipe) error ")
require_runtime_source("privsep/WindowsIpc.cpp"
  "privileges.erase (std::remove_if")
require_runtime_source("privsep/WindowsIpc.cpp"
  "AdjustTokenPrivileges(SeChangeNotifyPrivilege)")
require_runtime_source("privsep/WindowsIpc.cpp"
  "worker token SeChangeNotifyPrivilege is not enabled")
require_runtime_source("tests/test-privsep-windows-ipc.cpp"
  "assert (changeNotifyFound);")
require_runtime_source("tests/test-privsep-windows-ipc.cpp"
  "Sleep (500);\n\t\t\tSendHello (channel, WindowsWorkerRole::Storage, nonce, 7);")
require_runtime_source("privsep/WindowsIpc.cpp"
  "WaitForConnectionUntil (deadline)")
require_runtime_source("privsep/WindowsIpc.cpp"
  "overlapped.hEvent, RemainingDeadlineMs (deadline)")
require_runtime_source("privsep/WindowsIpc.cpp"
  "return TerminateAndWaitUntil (deadline);")
require_runtime_source("privsep/WindowsSupervisor.cpp"
  "m_Channel->SendUntil ({ MessageType::Shutdown, 0, { } }, sendDeadline)")
require_runtime_source("privsep/WindowsSupervisor.cpp"
  "m_Worker->StopUntil (deadline)")
require_runtime_source("tests/test-privsep-windows-ipc.cpp"
  "auto expired = accepted->ReceiveUntil (")
require_runtime_source("tests/test-privsep-windows-ipc.cpp"
  "accepted->ReceiveUntil ((WindowsDeadline::max)())")
require_runtime_source("tests/test-privsep-windows-ipc.cpp"
  "TestMalformedHelloRearmsListener ()")

# Cancellation must reap overlapped I/O even when the event wait fails.
require_runtime_source("privsep/WindowsIpc.cpp"
  "const DWORD waitError = wait == WAIT_FAILED ? GetLastError () : ERROR_SUCCESS;")
require_runtime_source("privsep/WindowsIpc.cpp"
  "GetOverlappedResult (pipe, &overlapped, &transferred, TRUE)")
require_runtime_source("tests/test-router-storage.cpp" "#include \"FS.h\"")
require_runtime_source("tests/test-log-lifecycle.cpp" "#ifndef NOMINMAX")
require_runtime_source("tools/CMakeLists.txt" "find_package(Git 2.28 REQUIRED)")
require_runtime_source("libi2pd/Ed25519.cpp"
  "r.reset (ok ? DecodeBN<64> (digest) : nullptr);")
file(READ "${PROJECT_ROOT}/libi2pd/Ed25519.cpp" eddsa_nonce_source)
if(eddsa_nonce_source MATCHES "DecodeBN<32> \\(digest\\)")
  message(FATAL_ERROR "EdDSA nonce must use the entire SHA-512 output")
endif()
require_runtime_source("tests/test-eddsa.cpp"
  "assert (memcmp (output, sig, sizeof (output)) == 0);")
require_runtime_source("tests/test-torrent-bencode.cpp"
  "TestDictionaryValuesRequired ()")
require_runtime_source("libi2pd_client/TorrentsDHT.h"
  "std::mutex persistenceMutex;")
require_runtime_source("libi2pd_client/TorrentsDHT.cpp"
  "auto nextState = std::make_shared<DHTServiceState> ();")
require_runtime_source("tests/test-torrents-dht-protocol.cpp"
  "TestPersistenceGeneration ()")

# Fixture authority must cover deferred completion and final teardown.
require_runtime_source("tests/test-streaming-sendstate.cpp"
  "std::shared_ptr<SendResult> result")
require_runtime_source("tests/test-streaming-sendstate.cpp"
  "assert (pending.expired ());")
require_runtime_source("tests/test-i2ptunnel-stop.cpp"
  "assert (released.expired ());")
require_runtime_source("tests/test-i2ptunnel-targets.cpp"
  "assert (released.expired ());")
require_runtime_source("tests/test-torrents-security.cpp"
  "auto diskWork = boost::asio::make_work_guard (diskService);")
require_runtime_source("tests/test-privsep-linux-ipc.cpp"
  ".requireGid = true, .configured = true")
require_runtime_source("tests/test-privsep-linux-ipc.cpp"
  "assert (!pair->second.MatchesPeerExpectation (uid, gid + 1, 0));")

# Profile state and recycler authority must survive cross-TU teardown.
require_runtime_source("libi2pd/Profiling.cpp"
  "static ProfilingRuntime runtime;")
foreach(producer NetDb.cpp Transports.cpp Tunnel.cpp RouterContext.cpp)
  require_runtime_source("libi2pd/${producer}" "PrepareProfilesRuntime ();")
endforeach()
require_runtime_source("libi2pd/NetDb.hpp"
  "return m_RouterProfilesPool->AcquireSharedMt ();")
require_runtime_source("libi2pd/util.h"
  "std::shared_ptr<State> m_State;")
require_runtime_source("libi2pd/util.h"
  "MemoryPool<T>::ReleaseState (*state, value);")
require_runtime_source("tests/test-daemon-init-rollback.cpp"
  "CheckPoolOutlivesPoolOwner ();")
require_runtime_source("tests/CMakeLists.txt" "test-profile-static-lifetime")
file(READ "${PROJECT_ROOT}/libi2pd/Transports.cpp" transport_redaction)
if(transport_redaction MATCHES "LogPrint[^;]*(ntcp2proxy|ssu2proxy)")
  message(FATAL_ERROR "Proxy configuration operands must never enter logs")
endif()
foreach(url_source libi2pd/Reseed.cpp libi2pd_client/AddressBook.cpp
    libi2pd_client/HTTPProxy.cpp)
  file(READ "${PROJECT_ROOT}/${url_source}" url_logging)
  if(url_logging MATCHES "LogPrint[^;]*(m_Link|m_OutproxyUrl)")
    message(FATAL_ERROR "Credential-bearing source URL in log: ${url_source}")
  endif()
  if(url_source STREQUAL "libi2pd/Reseed.cpp"
      AND url_logging MATCHES "LogPrint[^;]*,[ \t\r\n]*(address|url)[ \t\r\n]*[),]")
    message(FATAL_ERROR "Raw reseed source operand in log")
  endif()
endforeach()

# Registry tests derive unknown types from the authoritative boundary.
require_runtime_source("tests/test-privsep-linux-ipc.cpp"
  "static_cast<uint16_t> (MAX_MESSAGE_TYPE + 1)")
require_runtime_source("tests/test-privsep-linux-ipc.cpp"
  "assert (!IsKnownMessageType (type));")
file(READ "${PROJECT_ROOT}/tests/test-privsep-linux-ipc.cpp" ipc_fixture)
if(ipc_fixture MATCHES "BuildHeader \\(7,")
  message(FATAL_ERROR "Registered IPC type 7 is not an unknown-type fixture")
endif()
require_runtime_source("tests/test-torrent-bencode.cpp" "TestKnownFieldTypes ()")
require_runtime_source("libi2pd_client/Torrents.cpp"
  "if (!l || announce.size () > MAX_TRACKER_ANNOUNCE_LENGTH)")

# Provider failure never publishes clock-derived seeds or peer IDs.
require_runtime_source("libi2pd/util.cpp" "return detail::RequireRandomSeed")
require_runtime_source("libi2pd/util.h"
  "throw std::runtime_error (\"CSPRNG seed unavailable\");")
file(READ "${PROJECT_ROOT}/libi2pd/util.cpp" seed_source)
string(FIND "${seed_source}" "uint_fast32_t GetRngSeed ()" seed_start)
string(FIND "${seed_source}" "\n\tnamespace net" seed_end)
if(seed_start LESS 0 OR seed_end LESS seed_start)
  message(FATAL_ERROR "Cannot inspect provider seed boundary")
endif()
math(EXPR seed_length "${seed_end} - ${seed_start}")
string(SUBSTRING "${seed_source}" ${seed_start} ${seed_length} seed_body)
if(seed_body MATCHES "GetMonotonic|GetMillisecondsSinceEpoch|std::chrono")
  message(FATAL_ERROR "Provider seed generation must not fall back to clocks")
endif()
require_runtime_source("tests/test-rng-seed.cpp" "assert (zero == 0 && calls == 1);")
require_runtime_source("tests/test-rng-seed.cpp" "assert (seeds.size () > 1);")
require_runtime_source("tests/test-torrents-verify-parity.cpp" "TestPeerIDProviderFailure ()")
require_runtime_source("libi2pd_client/Torrents.cpp"
  "if (!m_Torrent || !m_Stream || !m_Torrent->HasPeerID ()) return;")
require_runtime_source("libi2pd_client/Torrents.h"
  "m_Error.store (HasPeerID () ? error : eTorrentErrorRandomSource, std::memory_order_release);")
require_runtime_source("libi2pd_client/TorrentsTunnel.cpp"
  "if (!torrent || !torrent->HasPeerID () || !IsTorrentTracker (trackerID, *torrent)) return false;")

# Reject bare calls; conditional continuations need semantic review.
if(POLICY CMP0009)
  cmake_policy(SET CMP0009 NEW)
endif()
file(GLOB_RECURSE provider_sources
  "${PROJECT_ROOT}/libi2pd/*.cpp" "${PROJECT_ROOT}/libi2pd/*.h"
  "${PROJECT_ROOT}/libi2pd/*.hpp" "${PROJECT_ROOT}/libi2pd_client/*.cpp"
  "${PROJECT_ROOT}/libi2pd_client/*.h")
foreach(provider_path IN LISTS provider_sources)
  file(READ "${provider_path}" provider_text)
  if(provider_text MATCHES "(^|\n)[ \t]*RAND_(priv_)?bytes[ \t]*\\([^;\n]*\\)[ \t]*;")
    message(FATAL_ERROR "Unchecked provider statement: ${provider_path}")
  endif()
endforeach()
require_runtime_source("libi2pd/Random.h" "OPENSSL_cleanse (bytes.data (), bytes.size ());")
require_runtime_source("libi2pd/Random.h" "return detail::RandomBelowWith (bound, [] { return RandomUInt32 (); });")
require_runtime_source("libi2pd/TunnelPool.cpp" "auto retireUnsentTest = i2p::modern::ScopeExit")
require_runtime_source("libi2pd/TunnelPool.cpp" "OPENSSL_cleanse (key, sizeof (key));")
require_runtime_source("libi2pd/Tunnel.cpp" "auto abortBuild = i2p::modern::ScopeExit")
require_runtime_source("libi2pd/Tunnel.cpp" "retired = std::move (entry->second);")
require_runtime_source("libi2pd/TunnelConfig.cpp" "m_Hops.push_back (std::move (hop));")
require_runtime_source("libi2pd/NetDb.cpp" "if (!randomIdent.Randomize ())")
require_runtime_source("libi2pd/RouterContext.cpp"
  "OPENSSL_cleanse (keys.get (), sizeof (NTCP2PrivateKeys));")
require_runtime_source("libi2pd/RouterContext.cpp"
  "OPENSSL_cleanse (keys.get (), sizeof (SSU2PrivateKeys));")
require_runtime_source("libi2pd/SSU2Session.cpp"
  "auto discardIncompleteHandshake = i2p::modern::ScopeExit")
require_runtime_source("libi2pd/SSU2Session.cpp"
  "discardIncompleteHandshake.dismiss ();")
file(READ "${PROJECT_ROOT}/libi2pd/RouterContext.cpp" router_randomness)
if(router_randomness MATCHES "LogPrint[^;]*replyToken")
  message(FATAL_ERROR "Router publication tokens must not enter logs")
endif()

function(require_runtime_region path begin end token)
  file(READ "${PROJECT_ROOT}/${path}" region_source)
  string(FIND "${region_source}" "${begin}" begin_at)
  string(FIND "${region_source}" "${end}" end_at)
  if(begin_at LESS 0 OR end_at LESS begin_at)
    message(FATAL_ERROR "Cannot inspect runtime region in ${path}")
  endif()
  math(EXPR region_size "${end_at} - ${begin_at}")
  string(SUBSTRING "${region_source}" ${begin_at} ${region_size} region)
  string(FIND "${region}" "${token}" token_at)
  if(token_at LESS 0)
    message(FATAL_ERROR "Missing bounded runtime region contract in ${path}")
  endif()
endfunction()
require_runtime_region("libi2pd/SSU2Session.cpp"
  "bool SSU2Session::SendSessionRequest (uint64_t token)"
  "bool SSU2Session::ProcessSessionRequest (Header & header"
  "m_SentHandshakePacket.reset ();\n\t\tauto discardIncompleteHandshake")
require_runtime_region("libi2pd/SSU2Session.cpp"
  "bool SSU2Session::SendSessionCreated (const uint8_t * X)"
  "bool SSU2Session::ProcessSessionCreated (uint8_t * buf"
  "m_SentHandshakePacket.reset ();\n\t\tauto discardIncompleteHandshake")
require_runtime_source("libi2pd/SSU2Session.cpp"
  "// Retire the previous attempt only after Retry validation.")
require_runtime_source("libi2pd/Tunnel.cpp"
  "std::shared_ptr<Tunnel> retired;\n\t\t\t{\n\t\t\t\tstd::lock_guard<std::mutex> lock (m_PendingTunnelsMutex);")
require_runtime_source("libi2pd/Tag.h" "[[nodiscard]] bool Randomize ()")
require_runtime_source("libi2pd/Tag.h"
  "if (RAND_bytes (m_Buf, sz) == 1) return true;\n\t\t\tOPENSSL_cleanse (m_Buf, sz);")
require_runtime_source("tests/test-torrents-verify-parity.cpp" "TestExtendedHandshakeFieldTypes ()")
require_runtime_source("tests/test-torrents-verify-parity.cpp" "TestTrackerKnownFieldTypes ()")
require_runtime_source("tests/test-torrents-security.cpp"
  "entry.as_object ().at (\"error\").as_int64 () == (populated ? 3 : 0)")

# Source order guards supplement the behavioral regressions in manual CI.
require_runtime_source(".github/workflows/build-windows.yml"
  "msys_perl=$(cygpath -m /usr/bin/perl.exe)")
require_runtime_source(".github/workflows/build-windows.yml"
  [=[-DPERL_EXECUTABLE="$msys_perl"]=])
require_runtime_source(".github/workflows/build-windows.yml"
  "msys_git=$(cygpath -m /usr/bin/git.exe)")
require_runtime_source(".github/workflows/build-windows.yml"
  [=[-DGIT_EXECUTABLE="$msys_git"]=])
require_runtime_source(".github/workflows/build-windows.yml"
  "MSYS: winsymlinks:nativestrict")
require_runtime_source("tests/agent_knowledge_validator/test_validator.t"
  "my $observed = -l $link ? readlink($link) : undef;")
require_runtime_source(".github/workflows/build-windows.yml"
  "build-output/startup-images")
require_runtime_source("tools/CMakeLists.txt"
  [=[COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/i2pdctl.t"]=])
file(READ "${PROJECT_ROOT}/tools/CMakeLists.txt" perl_test_graph)
if(perl_test_graph MATCHES "PROVE_EXECUTABLE")
  message(FATAL_ERROR "TAP test must not select an unrelated prove interpreter")
endif()
require_runtime_source("tests/test-privsep-worker-identity.cpp"
  "SkipCapability (\"worker identity requires a non-root runner\")")
require_runtime_source("tests/test-privsep-credentials.cpp"
  "SkipCapability (\"worker credentials require a non-root runner\")")
require_runtime_source("tests/test-torrent-storage-openbsd.cpp"
  "assert (i2p::privsep::AvailableTorrentStorageSlots () == 0);")
function(require_runtime_order path begin end)
  file(READ "${PROJECT_ROOT}/${path}" source)
  string(FIND "${source}" "${begin}" first)
  string(FIND "${source}" "${end}" last)
  if(first LESS 0 OR last LESS first)
    message(SEND_ERROR "Cannot bound ordered runtime contract: ${path} (${begin})")
    return()
  endif()
  math(EXPR length "${last} - ${first}")
  string(SUBSTRING "${source}" ${first} ${length} remaining)
  foreach(token IN LISTS ARGN)
    string(FIND "${remaining}" "${token}" position)
    if(position LESS 0)
      message(SEND_ERROR "Runtime ordering broken in ${path}: ${token}")
      return()
    endif()
    string(LENGTH "${token}" token_length)
    math(EXPR next "${position} + ${token_length}")
    string(SUBSTRING "${remaining}" ${next} -1 remaining)
  endforeach()
endfunction()

require_runtime_order("privsep/WindowsIpc.cpp"
  "WindowsServer::AcceptBoundInternal (" "WindowsChannel::~WindowsChannel ()"
  "ReceiveWorkerHelloClaim (candidate, helloDeadline, claim, rejection)"
  "QueryPipeClient (candidate.Native (), fatal)"
  "MatchesWorkerHello (claim, role, *nonce, helloError)"
  "lastRejection = rejection" "timeoutMessage ()")

require_runtime_source("libi2pd/NTCP2.cpp"
  "IsEstablished () && !RetiredByBan () && NeedsNetDbPeer (nextMsg->GetTypeID ())")
require_runtime_source("libi2pd/NTCP2.cpp" "nextMsg->directPeer = GetRemoteIdentity ()")
require_runtime_source("libi2pd/SSU2Session.cpp"
  "IsEstablished () && !RetiredByBan () && NeedsNetDbPeer (msg->GetTypeID ())")
require_runtime_source("libi2pd/SSU2Session.cpp" "msg->directPeer = GetRemoteIdentity ()")
require_runtime_source("libi2pd/Transports.cpp" "HasNetDbSessionLocked")
require_runtime_source("libi2pd/NetDb.cpp" "GetNetDbPeer ()")
require_runtime_source("daemon/TuiServerCommon.cpp" "if (result.uncertain) AppendField (payload, \"command.unknown\", true)")
require_runtime_source("libi2pd/I2NPProtocol.cpp"
  "CanQueueDatabaseLookup (*msg, i2p::context.IsFloodfill (), i2p::context.IsHidden ())")
require_runtime_source("tests/test-i2np-dispatch-policy.cpp" "TestLookupRoleAndGeometry ();")

require_runtime_order("libi2pd_client/TorrentsTunnel.cpp"
  "void TorrentsTunnel::InitTorrentFiles ("
  "void TorrentsTunnel::LoadTorrentAdminState ("
  "boost::asio::post (GetService (),"
  "tunnel->FindTorrent (hash) != torrent"
  "RequestLocalVerificationForExistingFiles (presentFiles)"
  "ApplyBitfield (*resumeBitfield)"
  "if (verify) tunnel->ScheduleLocalVerification (torrent)")

require_runtime_order("privsep/Channel.cpp"
  "if (received == 0)" "if (++emptyRecords > 8)"
  "if (receivedFd >= 0)" "peer closed the channel"
  "missing SCM_CREDENTIALS on an empty record")
require_runtime_source("tests/test-privsep-linux-ipc.cpp"
  "afterLast.error ().find (\"closed\")")
require_runtime_source("tests/test-privsep-linux-ipc.cpp"
  "unauthenticated.error ().find (\"expected peer\")")
require_runtime_order("libi2pd/SSU2Session.cpp"
  "bool SSU2Session::ProcessRetry (" "static bool ValidateHolePunchBlocks"
  "AEADChaCha20Poly1305 (" "HasDateTimeFirstBlock ("
  "ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenReceived"
  "if (versionChanged)"
  "HandlePayload (payload" "if (m_IsInvalidMessage)"
  "if (m_ReceivedTermination)" "if (!token)"
  "m_SentHandshakePacket.reset ();" "if (!SendSessionRequest (token))")
require_runtime_source("tools/keygen.cpp" "catch (const std::exception &)")
require_runtime_order("tools/keygen.cpp" "int main (" "const auto & keys"
  "CreateRandomKeys (type)" "catch (const std::exception &)" "return 2;")
require_runtime_source("tools/test-tools-regressions.cmake"
  "foreach(signature RSA-2048-SHA256 RSA-3072-SHA384 RSA-4096-SHA512 4 5 6)")
require_runtime_source("tests/test-torrents-tracker-schedule.cpp"
  "torrent.GetTrackerError (6) == \"malformed response\"")
require_runtime_source("libi2pd_client/Torrents.cpp"
  "if (!len || hashes.size () % i2p::data::IdentHash::len != 0) return 0;")
require_runtime_order("libi2pd_client/Torrents.cpp"
  "void Torrent::HandleDatagramTrackerResponse (" "void Torrent::SetTrackerError ("
  "if ((!hashes && hashesLen) || hashesLen % i2p::data::IdentHash::len != 0)"
  "ReportTrackerFailure (trackerID, \"malformed response\")"
  "CheckTrackerStatsSize (trackerID)" "peers.clear ();")
require_runtime_source("tests/test-torrents-verify-parity.cpp" "TestCompactTrackerFraming ()")
require_runtime_order("privsep/Channel.cpp"
  "Channel::ReceiveWithFd (int timeoutMs)" "Channel::Credentials () const"
  "SCM_CREDENTIALS do not match the expected peer"
  "auto message = Decode (record);" "RejectFrame (offending,")

# Framing refusals and worker semantic refusals share one channel-owned
# violation budget; no serving loop may keep a private duplicate counter.
require_runtime_source("privsep/Channel.h" "bool ChargeProtocolViolation ();")
require_runtime_source("privsep/Channel.cpp" "bool Channel::ChargeProtocolViolation ()")
require_runtime_source("tests/test-privsep-protocol.cpp" "CheckUnifiedProtocolViolationBudget ();")
foreach(worker_source IN ITEMS
    privsep/RouterStorage.cpp privsep/TorrentStorage.cpp
    privsep/DataStorage.cpp privsep/LogWorker.cpp
    privsep/Supervisor.cpp privsep/Network.cpp privsep/Stream.cpp)
  require_runtime_source("${worker_source}" "ChargeProtocolViolation ()")
  file(READ "${PROJECT_ROOT}/${worker_source}" worker_violation_source)
  string(FIND "${worker_violation_source}" "MAX_PROTOCOL_VIOLATIONS" worker_violation_found)
  if(NOT worker_violation_found EQUAL -1)
    message(FATAL_ERROR "Serving loop keeps a private violation budget: ${worker_source}")
  endif()
endforeach()
require_runtime_source("privsep/Channel.cpp"
  "return infinite ? capped : std::min (deadline, capped);")
require_runtime_source("privsep/Channel.cpp"
  "message.error ().text, refusalDeadline ()))\n\t\t\t\t\t\tcontinue;")
require_runtime_source("privsep/Channel.cpp"
  "descriptorFault, refusalDeadline ()))")
require_runtime_source("privsep/Channel.cpp"
  "}, -1, false, deadline)")
require_runtime_order("privsep/Channel.cpp"
  "Channel::SendWithFdUntil (" "bool Channel::RejectFrame ("
  "PollTimeout (infinite, deadline)" "::sendmsg (")
file(READ "${PROJECT_ROOT}/privsep/Channel.cpp" channel_deadline_source)
if(channel_deadline_source MATCHES "refusalTimeout")
  message(FATAL_ERROR "Nested refusal sends must retain absolute deadlines")
endif()
string(FIND "${channel_deadline_source}" "Channel::SendWithFdUntil (" absolute_send_begin)
string(FIND "${channel_deadline_source}" "bool Channel::RejectFrame (" absolute_send_end)
math(EXPR absolute_send_length "${absolute_send_end} - ${absolute_send_begin}")
string(SUBSTRING "${channel_deadline_source}" ${absolute_send_begin}
  ${absolute_send_length} absolute_send_source)
if(absolute_send_source MATCHES "MakeDeadline|timeoutMs")
  message(FATAL_ERROR "Absolute channel sends must not rebase their deadline")
endif()
require_runtime_source("tests/test-privsep-linux-ipc.cpp" "TestAuthenticateBeforeRefusal ()")
require_runtime_source("tests/test-privsep-linux-ipc.cpp" "TestRefusalSharesReceiveDeadline ()")
require_runtime_source("libi2pd/TunnelPool.cpp" "entry->second.authority == authority")
require_runtime_source("libi2pd/TunnelPool.cpp" "m_Tests.emplace (msgID, test).second")
require_runtime_order("libi2pd/TunnelPool.cpp"
  "void TunnelPool::HandleTunnelTestDrop (" "void TunnelPool::ManageTunnels ("
  "RetireTunnelTest (msgID, authority)" "if (!retired || !retired->outbound) return;"
  "retired->outbound->SetState (eTunnelStateFailed);")
require_runtime_source("tests/test-tunnelpool-test-timing.cpp" "TestStaleDropCannotRetireReplacement ()")

# Reject signed negative bit indices before conversion or buffer access.
require_runtime_order("libi2pd/Tag.h"
  "uint8_t GetBit (int i) const" "private:"
  "if (i < 0) return 0;" "const size_t pos = static_cast<size_t> (i) / 8;"
  "if (pos >= sz) return 0;" "return m_Buf[pos] &")
require_runtime_source("tests/test-kad-dht.cpp" "TestTagBitBounds ();")
require_runtime_source("tests/test-kad-dht.cpp"
  "hash.GetBit (std::numeric_limits<int>::min ())")

# Exercise both capability-selected and explicit mutex shared ownership.
require_runtime_source("tests/CMakeLists.txt" "test-atomic-shared-ptr")
require_runtime_source("tests/test-atomic-shared-ptr.cpp"
  "i2p::util::AtomicSharedPtr<T, false>")
require_runtime_source("tests/test-atomic-shared-ptr.cpp"
  "TestStoreReleasesOutsideLock<Storage> ()")
require_runtime_source("tests/test-atomic-shared-ptr.cpp"
  "TestFailedCompareExchangeReleasesOutsideLock<Storage> ()")
require_runtime_source(".github/workflows/build-windows.yml"
  "build-msvc/tests/Release/test-atomic-shared-ptr.exe")
include("${PROJECT_ROOT}/tests/read-msvc-test-pattern.cmake")
file(READ "${PROJECT_ROOT}/.github/workflows/build-windows.yml" msvc_filter_workflow)
read_msvc_test_pattern("${msvc_filter_workflow}" runtime_msvc_filter runtime_filter_error)
if(runtime_filter_error)
  message(FATAL_ERROR "Runtime MSVC coverage: ${runtime_filter_error}")
endif()
require_runtime_source(".github/workflows/build-windows.yml"
  "build-msvc/tests/Release/test-kad-dht.exe")

require_runtime_order("privsep/WindowsIpc.cpp"
  "WindowsChannel::ReceiveUntil (WindowsDeadline deadline)" "WindowsChannel::Peer () const"
  "const auto offending = static_cast<MessageType> (inspection.rawType);"
  "std::min (deadline, DeadlineAfter (250))"
  "EncodeError (decoded->type, ErrorCode::NotAuthorized, refusal)"
  "std::min (deadline, DeadlineAfter (250))")
require_runtime_source("privsep/WindowsSupervisor.cpp"
  "m_Worker->WaitUntil (gracefulDeadline)")
require_runtime_source("privsep/WindowsIpc.cpp"
  "WindowsWorkerProcess::WaitUntil (WindowsDeadline deadline) const")
require_runtime_order("libi2pd/Tag.h"
  "std::string ToBase64 (size_t length = sz) const"
  "std::string ToBase32 (size_t length = sz) const"
  "if (length > sz) throw std::length_error"
  "ByteStreamToBase64 (m_Buf, length)")
require_runtime_order("libi2pd/Tag.h"
  "std::string ToBase32 (size_t length = sz) const"
  "size_t FromBase32 (std::string_view s)"
  "if (length > sz) throw std::length_error"
  "ByteStreamToBase32 (m_Buf, length)")
require_runtime_source("tests/test-kad-dht.cpp" "TestTagEncodingBounds ();")

# A conservative writable threshold must not suppress the first send.
require_runtime_order("privsep/Channel.cpp"
  "bool waitForSpace = false;" "bool Channel::RejectFrame"
  "if (waitForSpace)" "::poll (&pfd" "::sendmsg (m_Fd"
  "if (error == EAGAIN || error == EWOULDBLOCK)"
  "waitForSpace = true;")
require_runtime_order("privsep/OpenBSDImsg.cpp"
  "ImsgChannel::Send (const Message & message" "ImsgChannel::Receive (int timeoutMs)"
  "const auto deadline = MakeDeadline (timeoutMs)"
  "if (attempted && !infinite && DeadlineExpired (deadline))"
  "const int result = imsgbuf_write (m_Buffer)"
  "if (imsgbuf_queuelen (m_Buffer) == 0) return { }"
  "if (!infinite && DeadlineExpired (deadline))"
  "::poll (&pfd, 1, PollTimeout (infinite, deadline))")
require_runtime_order("privsep/OpenBSDImsg.cpp"
  "ImsgChannel::AdoptValidated (int fd" "ImsgChannel::Send (const Message & message"
  "::getpeereid (fd" "MSG_PEEK | MSG_DONTWAIT"
  "if (pending >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK))"
  "auto channel = Adopt (fd)"
  "channel->SetEnforcementPolicy (EnforcementPolicy::Endpoint)"
  "return channel")
require_runtime_source("tests/test-privsep-openbsd-imsg.cpp" "TestIdleHandoff ();")
require_runtime_source("tests/test-privsep-openbsd-imsg.cpp" "TestBlockedSend (50);")
require_runtime_source("tests/test-privsep-openbsd-imsg.cpp" "TestDisconnectedSend ();")
require_runtime_order("privsep/OpenBSDImsg.cpp"
  "ImsgChannel::Receive (int timeoutMs)" "ImsgChannel::Credentials () const"
  "auto retire = i2p::modern::ScopeExit" "imsg_get_fd (&message)"
  "imsg_get_type (&message) != 0" "imsg_get_id (&message) != decoded->requestId"
  "ValidateRegistryDescriptor (decoded->type" "closeReceived.dismiss ()" "retire.dismiss ()")
require_runtime_source("tests/test-privsep-openbsd-imsg.cpp" "TestRejectedEnvelope (0, 30);")
require_runtime_source("tests/test-privsep-openbsd-imsg.cpp" "TestFragmentedEof ();")
require_runtime_source("tests/test-privsep-linux-ipc.cpp"
  "MessageType::LogRecord, 1000, resumedPayload }, 0)")
require_runtime_source("tests/test-privsep-linux-ipc.cpp"
  "assert (immediate.error () == \"send timeout\");")
require_runtime_source("tests/test-privsep-openbsd-imsg.cpp"
  "MessageType::Ping, 9, { } }, -1, 0)")

# Copied acceptors must reject a destroyed or restarted torrent owner.
require_runtime_order("libi2pd_client/TorrentsTunnel.cpp"
  "void TorrentsTunnel::Stop ()" "void TorrentsTunnel::StopOnService ()"
  "RevokeInboundAccepts ();" "if (m_Stopping.load")
require_runtime_order("libi2pd_client/TorrentsTunnel.cpp"
  "void TorrentsTunnel::RevokeInboundAccepts ()"
  "void TorrentsTunnel::Accept ()"
  "m_InboundAcceptStopped = true;"
  "if (m_InboundAcceptStopped) return { };"
  "return [owner, generation]" "auto self = owner.lock ();"
  "admission (generation->mutex);" "!generation->active"
  "self->AddHandler (connection);" "connection->ReceiveHandshake ();")
require_runtime_source("libi2pd_client/TorrentsTunnel.h"
  "bool m_InboundAcceptStopped = true;")
require_runtime_source("tests/test-torrents-security.cpp"
  "RUN_TEST (TestInboundAcceptAuthority);")
require_runtime_source("tests/test-torrents-security.cpp"
  "assert (released.expired ());")

# One broker deadline covers admission, output and stale-reply waits.
require_runtime_order("privsep/Worker.cpp"
  "void ChildProcess::Stop (int timeoutMs)" "static i2p::expected<ChildProcess"
  "const ChildStopBudget budget" "SendUntil (shutdown, budget.send)"
  "WaitForExitUntil (budget.graceful)" "WaitForExitUntil (budget.terminate)"
  "WaitForExitUntil (budget.reap)")
require_runtime_source("privsep/Worker.h"
  "const int polled = ::poll (&pfd, 1, waitMs);")
require_runtime_order("privsep/Worker.cpp"
  "std::optional<WorkerHelloRecord> ReadWorkerHello" "constexpr size_t MAX_EXECUTABLE_PATH_SIZE"
  "const auto deadline =" "statusFlags | O_NONBLOCK"
  "while (done < buffer.size ())"
  "std::chrono::steady_clock::now () >= deadline" "::read (fd,")
require_runtime_source("tests/CMakeLists.txt" "test-child-stop-budget")
require_runtime_source("tests/test-privsep-log.cpp"
  "const auto sent = filler.Send (queued, 0);")
require_runtime_order("privsep/LogWorker.cpp"
  "LogSink::WaitForPong (" "LogSink::ConfigureChannel ("
  "channel.ReceiveUntil (deadline)" "std::chrono::steady_clock::now () >= deadline"
  "message.requestId == expected")
require_runtime_order("privsep/LogWorker.cpp"
  "LogSink::ConfigureChannel (" "LogSink::Configure (bool useSyslog"
  "auto encoded = EncodeLogConfig (useSyslog, path, tag)"
  "if (!encoded)" "const auto deadline =" "if (passFile)" "OpenLogFile (path)"
  "channel.SendWithFdUntil (message, fd, deadline)" "channel.SendUntil (message, deadline)"
  "channel.SendUntil (Message { MessageType::Ping, pingId, { } }, deadline)"
  "WaitForPong (channel, pingId, deadline)")
require_runtime_source("tests/test-privsep-log.cpp"
  "IsCorrelatedError (**refusal, MessageType::ConfigureLog, 3)")
require_runtime_order("privsep/LogWorker.cpp"
  "LogSink::Write (uint8_t level" "LogSink::DroppedCount () const"
  "if (!m_Configured)" "PrepareRecordText (text)"
  "EncodeLogRecord (" "channel->SendUntil (message, deadline)"
  "channel->ReceiveUntil (deadline)" "std::chrono::steady_clock::now () < deadline")
require_runtime_source("tests/test-privsep-log.cpp" "TestLogWireRedaction ();")
require_runtime_order("privsep/WindowsSupervisor.cpp"
  "WindowsWorkerSupervisor::WriteLog (" "WindowsWorkerSupervisor::Send ("
  "SanitizeLogText (RedactLogSecrets (text))" "MessageType::LogRecord"
  "MessageType::Ping" "ConfirmsLog (**reply, barrier)")
require_runtime_order("daemon/Daemon.cpp"
  "bool Daemon_Singleton::init (" "bool Daemon_Singleton::start ("
  "if (!i2p::log::Logger ().TrySendTo (logfile))" "Daemon: Cannot open private log file" "return false")
require_runtime_order("privsep/Supervisor.cpp"
  "bool ReadLogConfig (" "DeadlineMutex storageSupervisorMutex"
  "const auto configureBy =" "channel.ReceiveWithFdUntil (configureBy)"
  "std::chrono::steady_clock::now () >= configureBy" "DecodeLogConfig (message.payload)")
require_runtime_source("privsep/Supervisor.cpp"
  "duplicate ? ErrorCode::BadField : ErrorCode::NotAuthorized")
require_runtime_source("privsep/Supervisor.cpp"
  "!record || !IsValidLogLevel (std::get<0> (*record))")
require_runtime_source("privsep/LogWorker.cpp" "channel.ReceiveWithFdUntil (configureBy)")
require_runtime_source("tests/test-privsep-log.cpp"
  "lstat (target.c_str (), &info) == -1 && errno == ENOENT")
require_runtime_source("privsep/Supervisor.cpp"
  "DeadlineMutex storageSupervisorMutex;")
require_runtime_source("privsep/DeadlineMutex.h"
  "m_Changed.wait_until (lock, deadline,")
require_runtime_source("tests/CMakeLists.txt" "test-deadline-mutex")
require_runtime_source("tests/test-deadline-mutex.cpp"
  "TestMutualExclusion ();")
require_runtime_source("libi2pd_client/I2PService.cpp"
  "try\n\t\t\t{\n\t\t\t\tprevious->timer.cancel ();\n\t\t\t}")
require_runtime_order("daemon/UnixDaemon.cpp"
  "bool DaemonUnix::start ()" "bool DaemonUnix::stop ()"
  "PrepareTorrentStorageSupervisor (root.string (), error)"
  "if (usePledge || useUnveil)" "ForbidProcessCreation ();"
  "pledge (startupPromises.c_str ()")
require_runtime_source("daemon/UnixDaemon.cpp"
  "ValidateOpenBSDRuntimePromises (*selected, runtimeWindow)")
require_runtime_source("tests/test-privsep-openbsd-policy.cpp"
  "OpenBSDRequiredRuntimePromises (runtimeWindow)")
require_runtime_source("tests/test-privsep-openbsd-policy.cpp"
  "ValidateOpenBSDRuntimePromises (")
require_runtime_source("tests/test-privsep-openbsd-policy.cpp"
  "assert (!check (\"\", runtimeAllowed, OpenBSDPledgePhase::Runtime).has_value ());")
require_runtime_source("tests/test-privsep-openbsd-policy.cpp"
  "assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Log, logConfig).has_value ());")
require_runtime_source("daemon/Daemon.cpp"
  "Daemon: privsep.log requires log = file or log = syslog")
require_runtime_order("daemon/Daemon.cpp"
  "void Daemon_Singleton::RunPrivsepLogSupervisor ()"
  "log records are dropped (no local fallback)"
  "if (!d->privsepCanRestart || i2p::privsep::IsProcessCreationForbidden ())")
require_runtime_order("privsep/Supervisor.cpp"
  "Promote the already-configured reserve"
  "return protocolFailed ? 1 : 0;"
  "status.NoteRestarting (LOG_WORKER, generation + 1, budget.Restarts (), \"log worker exited\");"
  "std::this_thread::sleep_for (*delay);"
  "worker = std::move (reserveWorker);"
  "++generation;"
  "status.NoteReady (LOG_WORKER, generation, budget.Restarts ());"
  "budget.NoteReady (std::chrono::steady_clock::now ());")
require_runtime_order("privsep/Supervisor.cpp"
  "bool PrepareTorrentStorageSupervisor (" "SpawnSupervisedTorrentStorage (int rootFd"
  "IsProcessCreationForbidden ()" "SpawnDetachedWorkerWithRoot (\"torrent-storage-inherited\", directory.fd)"
  "MessageType::ConfigureTorrentStorageSupervised" "MessageType::TorrentStorageReply" "storageSlots.push_back")
require_runtime_order("privsep/Supervisor.cpp"
  "SpawnSupervisedTorrentStorage (int rootFd" "auto & reply = *selected;"
  "!IsProcessCreationForbidden ()" "requested.st_dev != slot.device"
  "requested.st_ino != slot.inode" "std::move (slot.channel)" "MessageType::Ping" "MessageType::Pong")
require_runtime_order("privsep/Supervisor.cpp"
  "SpawnSupervisedTorrentStorage (int rootFd" "auto & reply = *selected;"
  "const auto deadline =" "lock.try_lock_until (deadline)"
  "channel.SendUntil (" "std::chrono::steady_clock::now () >= deadline"
  "channel.ReceiveWithFdUntil (deadline)")
require_runtime_source("tests/test-privsep-linux-ipc.cpp"
  "TestTransactionDeadline ();")
require_runtime_source("libi2pd_client/I2PService.cpp"
  "if (generation->wait != wait) return;")
require_runtime_source("libi2pd_client/I2PService.cpp"
  "selected.swap (generation->callbacks);")
require_runtime_source("tests/CMakeLists.txt" "test-i2p-service-readiness")
require_runtime_source("libi2pd_client/I2PService.cpp"
  "if (ec || !m_Running.load () || !wait || m_IdleWait != wait) return;")
require_runtime_source("libi2pd_client/I2PService.cpp"
  "m_IdleCheckTimer->async_wait (\n\t\t\t[owner, wait]")
require_runtime_source("libi2pd_client/I2PService.cpp"
  "return now > latest ? Timer::time_point::max () : now + delay;")
require_runtime_source("libi2pd/Garlic.h" "std::atomic<bool> m_IsIdling;")
require_runtime_source("tests/test-i2p-service-readiness.cpp"
  "TestIdleWaitRevocationAndRestart ();")
require_runtime_source("tests/test-i2p-service-readiness.cpp"
  "TestIdleTimerDoesNotRetainOwnerOrDestination ();")
require_runtime_source("tests/test-i2p-service-readiness.cpp"
  "TestIdleDeadlineSaturation ();")
require_runtime_source("tests/test-i2p-service-readiness.cpp"
  "TestFreshActivityRearmsIdleAuthority ();")
require_runtime_order("libi2pd_client/I2PService.cpp"
  "void I2PService::UpdateLastActivityTime ()" "void I2PService::Resume ("
  "std::lock_guard idle (m_IdleMutex);"
  "m_LastActivityTime = i2p::util::GetMonotonicMilliseconds ();"
  "resume = m_LocalDestination->IsIdling ();"
  "m_LocalDestination->SetExclusiveDemand (i2p::tunnel::PoolDemand::Active)"
  "ScheduleIdleCheckTimerLocked ();" "if (resume) Resume (generation);")
require_runtime_source("tests/test-i2p-service-readiness.cpp"
  "TestExclusiveIdlePhases ();")
require_runtime_source("tests/test-i2p-service-readiness.cpp"
  "TestSharedDestinationRestoresDemand ();")
require_runtime_source("tests/test-i2p-service-readiness.cpp"
  "TestDestinationIdleStateAcrossThreads ();")
require_runtime_source("tests/CMakeLists.txt" "test-tunnel-destination-cache")
require_runtime_source("tests/CMakeLists.txt" "test-destination-leaseset-session")
# Expiry must unlink the selected entry from both indexes while
# the caller still owns its LeaseSet and holds the cache lock.
require_runtime_order("libi2pd/Destination.cpp"
  "void LeaseSetDestination::EraseRemoteLeaseSetLocked ("
  "void LeaseSetDestination::InstallRemoteLeaseSetLocked ("
  "auto it = m_RemoteLeaseSets.find (ident)"
  "if (it == m_RemoteLeaseSets.end ()) return"
  "m_RemoteLeaseSetOrder.erase (std::make_pair (it->second.sequence, ident))"
  "m_RemoteLeaseSets.erase (it)")
require_runtime_order("libi2pd/Destination.cpp"
  "LeaseSetDestination::FindLeaseSet (" "LeaseSetDestination::GetLeaseSet ()"
  "std::shared_ptr<i2p::data::LeaseSet> remoteLS"
  "lock (m_RemoteLeaseSetsMutex)" "auto it = m_RemoteLeaseSets.find (ident)"
  "remoteLS = it->second.leaseSet" "expired = remoteLS->IsExpired ()"
  "if (expired) EraseRemoteLeaseSetLocked (ident)"
  "\n\t\t}\n\t\tif (expired)" "return nullptr"
  "refresh && remoteLS->ExpiresSoon ()" "!NeedsBlindedRefresh (remoteLS.get (), ident)"
  "remoteLS->GetIdentity () && remoteLS->GetIdentHash () == ident"
  "RequestDestination (ident)")
require_runtime_order("libi2pd/Destination.cpp"
  "bool LeaseSetDestination::SendLeaseSetRequest (" "bool LeaseSetDestination::IsCurrentLeaseSetAttempt ("
  "const auto attempt = ++request->attempt;" "std::weak_ptr<LeaseSetRequest> weakRequest = request;"
  "msg->onDrop = [weak, dest, weakRequest, attempt]"
  "IsCurrentLeaseSetAttempt (dest, current, attempt)" "SendNextLeaseSetRequest (dest, current);"
  "request->requestTimeoutTimer.async_wait (" "[weak, dest, weakRequest, attempt]"
  "IsCurrentLeaseSetAttempt (dest, current, attempt)" "HandleRequestTimeoutTimer (ecode, dest);")
require_runtime_order("libi2pd/Destination.cpp"
  "bool LeaseSetDestination::IsCurrentLeaseSetAttempt (" "void LeaseSetDestination::HandleRequestTimeoutTimer ("
  "m_LeaseSetRequests.find (dest);" "request->run && request->run == ReplyKeyGeneration ()"
  "it->second == request && request->attempt == attempt;")
require_runtime_order("libi2pd/Destination.cpp"
  "const uint8_t storeType =" "auto makeLeaseSet ="
  "NETDB_STORE_TYPE_LEASESET && from" "return;" "switch (storeType)")

# Alphabet views carry their bounds through every shard initializer.
require_runtime_source("libi2pd/Base.h"
  "std::span<const char, 32> GetBase32SubstitutionTable ()")
require_runtime_source("libi2pd/Base.h"
  "std::span<const char, 64> GetBase64SubstitutionTable ()")
require_runtime_source("libi2pd/FS.cpp"
  "bool HashedStorage::Init (std::span<const char> chars)")
require_runtime_source("tests/test-base-64.cpp"
  "decltype (GetBase32SubstitutionTable ())::extent == 32")

# Initial discovery cannot race persistence or reenter twice.
require_runtime_order("libi2pd_client/TorrentsTunnel.cpp"
  "bool TorrentsTunnel::DispatchInitialDiscovery ("
  "void TorrentsTunnel::DiscoverAddedTorrent ("
  "if (!CanDiscoverTorrent (torrent, true)) return false;"
  "state->second.initialDiscoveryPending = false;"
  "if (trackers) trackers ();"
  "!torrent->IsPrivate () && dht")
require_runtime_source("libi2pd_client/TorrentsTunnel.cpp"
  "status.initialDiscoveryOwner.lock () == torrent")
require_runtime_source("libi2pd_client/TorrentsTunnel.cpp"
  "&& !torrent->IsLocalVerificationRequested ()")
require_runtime_source("tests/test-torrents-security.cpp"
  "RUN_TEST (TestMagnetDiscoveryWaitsForDurability);")
require_runtime_source("tests/test-torrents-security.cpp"
  "RUN_TEST (TestInitialDiscoveryAuthority);")

# Correlation keys can be reused while successful callbacks
# remain queued.
foreach(needle IN ITEMS
    "[weakSelf, req, torrent, key, authority, event]"
    "[weakSelf, httpStream, torrent, req, key, authority]"
    "[weakSelf, httpStream, torrent, buf, parser, key, authority]"
    "[weakSelf, key, authority]"
    "if (!wasInFlight) return;")
  require_runtime_source("libi2pd_client/TorrentsTunnel.cpp" "${needle}")
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsTunnel.cpp" tracker_callbacks)
foreach(needle IN ITEMS "m_TrackerRequests.Contains (key)"
    "m_TrackerRequests.Find (key)" "m_TrackerRequests.Release (key)")
  string(FIND "${tracker_callbacks}" "${needle}" stale_tracker_key)
  if(NOT stale_tracker_key EQUAL -1)
    message(FATAL_ERROR "Tracker callbacks must match admission authority: ${needle}")
  endif()
endforeach()
require_runtime_source("tests/test-torrents-tracker-dispatch.cpp"
  "TestInflightAuthorityAfterReuse ();")

# Loader and authenticated lifecycle failures differ from
# runner capability limits.
file(READ "${PROJECT_ROOT}/tests/test-privsep-windows-supervisor.cpp" worker_fixture)
string(FIND "${worker_fixture}" "int TestLiveWorker ()" live_begin)
string(FIND "${worker_fixture}" "void TestServiceDrainContract ()" live_end)
if(live_begin LESS 0 OR live_end LESS_EQUAL live_begin)
  message(FATAL_ERROR "Missing live-worker outcome review boundary")
endif()
math(EXPR live_length "${live_end} - ${live_begin}")
string(SUBSTRING "${worker_fixture}" ${live_begin} ${live_length} live_body)
if(live_body MATCHES "return 77|assert *\\(|RequireSnapshot")
  message(FATAL_ERROR "Live-worker failures must drain cleanup and fail, not skip")
endif()
require_runtime_source("tests/test-privsep-windows-supervisor.cpp"
  "ClassifyJobAssignment (0xc0000142u, true) == FixtureOutcome::Failed")
# A capability denial cannot mask failure of either live worker.
require_runtime_order("tests/test-privsep-windows-supervisor.cpp"
  "const auto killOnClose = TestJobObjectKillOnClose ();" "if (outcome == 77)"
  "const auto terminate = TestTerminateJobObject ()"
  "const int live = TestLiveWorker ()"
  "const int liveMonitor = TestLiveMonitorWorker ()"
  "const int liveOutcome = live == 0 && liveMonitor == 0 ? 0 : 1"
  "const int outcome = FixtureExitCode (killOnClose, terminate, liveOutcome)")

# Compatibility derivation cannot authorize an unrelated supplied key.
require_runtime_source("libi2pd/Signature.cpp"
  "if (CRYPTO_memcmp (m_PublicKeyEncoded, signingPublicKey,")
require_runtime_source("libi2pd/Signature.cpp"
  "if (fallback->IsValid ()) m_Fallback = std::move (fallback);")
require_runtime_source("libi2pd/Identity.cpp"
  "if (signer->IsValid ())\n\t\t\t\tm_Signer = std::move (signer);")
require_runtime_source("libi2pd/Signature.h"
  "{ return GetPkey () != nullptr; }")
require_runtime_source("tests/test-signature-identity-hardening.cpp"
  "TestEddsaFallbackPairValidation ();")
require_runtime_source(".github/workflows/build-windows.yml"
  "test-eddsa test-signature-identity-hardening")
require_runtime_source(".github/workflows/build-windows.yml"
  "|eddsa|signature-identity-hardening|")

# Outbound run admission must also work without inbound registration.
foreach(needle IN ITEMS "StartPeerDials ();"
    "= [owner, generation, torrent, peer, origin, dial]"
    "pending->second.torrent.lock () != torrent"
    "self->FindTorrent (torrent->GetInfoHash ()) == torrent")
  require_runtime_source("libi2pd_client/TorrentsTunnel.cpp" "${needle}")
endforeach()
# Callable construction is fallible after dial admission. Keep rollback
# armed through construction, then return the completed owned callable.
require_runtime_order("libi2pd_client/TorrentsTunnel.cpp"
  "TorrentsTunnel::CreatePeerDialCompletion (" "size_t TorrentsTunnel::ConnectToPeers ("
  "dialPublication (m_InboundAcceptMutex)" "dialAdmission (generation->mutex)"
  "m_PendingDials.emplace (" "if (!inserted) return { };"
  "auto rollback =" "m_PendingDials.erase (position);"
  "i2p::client::StreamRequestComplete complete"
  "= [owner, generation, torrent, peer, origin, dial]"
  "rollback.dismiss ();" "return complete;")
require_runtime_source("tests/test-torrents-security.cpp"
  "RUN_TEST (TestPeerDialAuthority);")
string(FIND "${tracker_callbacks}" "[this, torrent, peer, origin, dial]" raw_dial)
if(NOT raw_dial EQUAL -1)
  message(FATAL_ERROR "Peer dial completion must retain explicit owner authority")
endif()

# The complete signing hierarchy must express its inherited contracts.
file(READ "${PROJECT_ROOT}/libi2pd/Signature.h" signature_contracts)
if(signature_contracts MATCHES
    "(void Sign|bool Verify|void SetPublicKey|size_t GetPublicKeyLen|size_t GetSignatureLen) [(][^)]*[)]( const)?[ \t\r\n]*[;{]")
  message(FATAL_ERROR "Signature overrides must be annotated in every backend")
endif()
require_runtime_source("tests/test-signature-identity-hardening.cpp"
  "BN_bin2bn (encoded.data (), encodedSize, nullptr)")
require_runtime_source("tests/test-routerinfo-rsa-reject.cpp"
  "constexpr int RSA_BYTES = RSA_BITS / 8;")
require_runtime_source("tests/test-routerinfo-rsa-reject.cpp"
  "BN_bin2bn (key.modulus.data (), RSA_BYTES, nullptr)")
require_runtime_source("libi2pd/Signature.h"
  "static constexpr int componentLen = static_cast<int> (keyLen / 2);")

# Encoding and normalization failures must revoke signing readiness.
require_runtime_source("libi2pd/Ed25519.h"
  "[[nodiscard]] bool EncodePublicKey (")
require_runtime_source("libi2pd/Signature.cpp"
  "if (!GetEd25519 ()->EncodePublicKey (")
require_runtime_source("libi2pd/Signature.h"
  "if (!signer.IsValid ())")
require_runtime_source("libi2pd/Identity.cpp"
  "std::make_unique<i2p::crypto::RedDSA25519Signer> (priv)")
require_runtime_order("libi2pd/Ed25519.cpp"
  "if (!ctx || !p.x || !p.y) return { };" "BN_mod_inverse (normalized.y")
require_runtime_source("tests/test-eddsa.cpp"
  "assert (!ed25519->EncodePublicKey (identity, encoded, nullptr));")

# Exceptions after handle or transaction admission retire authority.
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentStorageWorker.cpp" storage_exception_source)
function(require_storage_unwind_guard begin end)
  string(FIND "${storage_exception_source}" "${begin}" start)
  if(start LESS 0)
    message(FATAL_ERROR "Missing storage exception review boundary: ${begin}")
  endif()
  string(SUBSTRING "${storage_exception_source}" ${start} -1 tail)
  string(FIND "${tail}" "${end}" finish)
  if(finish LESS 0)
    message(FATAL_ERROR "Missing storage exception review boundary: ${end}")
  endif()
  string(SUBSTRING "${tail}" 0 ${finish} body)
  if(NOT body MATCHES "const (Impl::)?ExceptionRetirement retireOnException")
    message(FATAL_ERROR "Missing storage exception retirement guard: ${begin}")
  endif()
endfunction()
require_storage_unwind_guard("bool Exchange (" "#else")
require_storage_unwind_guard("uint32_t TorrentStorageWorker::Register ("
  "bool TorrentStorageWorker::Read (")
require_storage_unwind_guard("bool TorrentStorageWorker::ReadMetadata ("
  "bool TorrentStorageWorker::ReplaceMetadata (")
require_storage_unwind_guard("bool TorrentStorageWorker::ReplaceMetadata ("
  "bool TorrentStorageWorker::RemoveMetadata (")
require_runtime_order("libi2pd_client/TorrentStorageWorker.cpp"
  "process.ChannelFd ().Close ();" "try\n\t\t{\n\t\t\tprocess.Stop (100);\n\t\t}")
require_runtime_source("libi2pd_client/TorrentStorageWorker.cpp"
  "if (std::uncaught_exceptions () > exceptions)")

# Startup owns a directory capability before path conversion and IPC.
require_storage_unwind_guard("bool TorrentStorageWorker::Start ("
  "uint32_t TorrentStorageWorker::Register (")
require_runtime_order("libi2pd_client/TorrentStorageWorker.cpp"
  "storage worker already running" "const Impl::ExceptionRetirement retireOnException")
require_runtime_order("libi2pd_client/TorrentStorageWorker.cpp"
  "const Impl::ExceptionRetirement retireOnException" "const RootDescriptor rootFd (")
require_runtime_source("libi2pd_client/TorrentStorageWorker.cpp"
  "~RootDescriptor () noexcept\n\t\t{\n\t\t\tif (fd >= 0) ::close (fd);\n\t\t}")
require_runtime_source("libi2pd_client/TorrentStorageWorker.cpp"
  "RootDescriptor (const RootDescriptor &) = delete;")
require_runtime_source("libi2pd_client/TorrentStorageWorker.cpp"
  "RootDescriptor & operator= (const RootDescriptor &) = delete;")
require_runtime_source("libi2pd_client/TorrentStorageWorker.cpp"
  "SpawnSupervisedTorrentStorage (rootFd.fd, absolute.string ())")
require_runtime_source("libi2pd_client/TorrentStorageWorker.cpp"
  "MessageType::ConfigureTorrentStorage, setup.Data (), rootFd.fd, result, error")

# Decode failure must precede every use of the unavailable coordinate.
require_runtime_order("libi2pd/Ed25519.cpp"
  "if (!Bx)" "BN_mod (Bx, Bx, q, ctx)")
require_runtime_order("libi2pd/Ed25519.cpp"
  "if (!buf || !ctx) return { };" "point.y = BN_bin2bn (")
require_runtime_order("libi2pd/Ed25519.cpp"
  "if (!point.x) return { };" "BN_is_bit_set (point.x, 0)")
require_runtime_source("libi2pd/Ed25519.cpp"
  "if (!ctx || !p.x || !p.y) return false;")
require_runtime_source("libi2pd/Ed25519.cpp"
  "throw std::runtime_error (\"Ed25519 base-point recovery failed\");")
require_runtime_source("libi2pd/Ed25519.h" "EDDSAPoint copy {")
require_runtime_source("libi2pd/Ed25519.h" "*this = EDDSAPoint { };")
require_runtime_source("tests/test-eddsa.cpp"
  "ed25519->DecodePublicKey (nullptr, ctx)")
require_runtime_source("tests/test-eddsa.cpp"
  "ed25519->DecodePublicKey (pub, nullptr)")
require_runtime_source("tests/test-eddsa.cpp"
  "copied.x != original.x && copied.y != original.y")

# Invalid suite geometry cannot authorize a read or failure clear.
require_runtime_source("libi2pd/Signature.h"
  "constexpr bool IsSupportedECDSAKeyLength (int curve, size_t keyLen)")
require_runtime_source("libi2pd/Signature.cpp"
  "m_KeyLen (hash && IsSupportedECDSAKeyLength (curve, keyLen) ? keyLen : 0)")
require_runtime_source("libi2pd/Signature.cpp"
  "m_KeyLen (hash && (keyLen == 256 || keyLen == 384 || keyLen == 512) ? keyLen : 0)")
foreach(signature_path IN ITEMS "libi2pd/Signature.cpp" "libi2pd/Signature.h")
  require_runtime_source("${signature_path}"
    "if (!IsSupportedECDSAKeyLength (curve, keyLen)) return false;\n\t\tif (!signingPrivateKey || !signingPublicKey) return false;\n\t\tauto clear = [&] ()")
endforeach()
require_runtime_source("tests/test-signature-identity-hardening.cpp"
  "TestInvalidSignatureParameters ();")
require_runtime_source("tests/test-signature-identity-hardening.cpp"
  "std::numeric_limits<size_t>::max ()")

# Public final scalars can contain secret-dependent intermediate values.
require_runtime_order("libi2pd/Ed25519.cpp"
  "bool Ed25519::Sign (" "bool Ed25519::SignRedDSA ("
  "SecretBN h (nullptr, BN_clear_free);"
  "SecretBN a (nullptr, BN_clear_free);"
  "BN_mod_mul (h.get (), h.get (), a.get (),"
  "EncodeBN (h.get (), signature +")
file(READ "${PROJECT_ROOT}/libi2pd/Ed25519.cpp" eddsa_cleanup_source)
string(FIND "${eddsa_cleanup_source}" "bool Ed25519::Sign (" sign_begin)
string(FIND "${eddsa_cleanup_source}" "bool Ed25519::SignRedDSA (" sign_end)
math(EXPR sign_length "${sign_end} - ${sign_begin}")
string(SUBSTRING "${eddsa_cleanup_source}" ${sign_begin} ${sign_length} sign_body)
if(sign_body MATCHES "BN_free [(][ha][)]")
  message(FATAL_ERROR "Signing intermediates must use clear-free ownership")
endif()

# Allocate root metadata before publishing its matching capability.
foreach(storage_path IN ITEMS "privsep/RouterStorage.cpp" "privsep/DataStorage.cpp")
  require_runtime_order("${storage_path}"
    "auto rootPath = absolute.string ();" "m_Impl->rootFd = directory.Release ();")
  require_runtime_source("${storage_path}" "m_Impl->rootPath.swap (rootPath);")
endforeach()

# ACK identity is independent of packet sequence and executor retention.
require_runtime_source("libi2pd_client/UDPTunnel.cpp"
  "m_AckTimer.async_wait (MakeAckHandlerLocked ())")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "auto connection = owner.lock ();" "connection->HandleAckTimeout ();"
  "std::lock_guard lock (admission->mutex);"
  "admission->stopRequested.load ()" "admission->wait != wait")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void UDPConnection::Stop ()" "void UDPConnection::CancelAckTimer ()"
  "stopRequested.store (true)" "std::lock_guard lock (m_AckAdmission->mutex);"
  "CancelAckTimerLocked ();")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void I2PUDPClientTunnel::Start ()" "void I2PUDPClientTunnel::Stop ()"
  "m_ResolveThread.emplace ([this] () { TryResolving (); });"
  "m_PeriodicAdmission->ready.store (true, std::memory_order_release);")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void I2PUDPClientTunnel::Stop ()" "void I2PUDPClientTunnel::RecvFromLocal ()"
  "RetirePeriodicTimers ();" "m_DatagramReceiver.Reset ();" "retired.swap (m_Sessions);"
  "for (const auto & entry : retired) entry.second->Stop ();" "m_ResolveThread->join ();")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void UDPConnection::ProbeLocked (" "UDPConnection::GetDatagramSession ()"
  "ExpireUnackedDatagramsLocked (ts);" "if (m_UnackedDatagrams.empty ()) return;"
  "ScheduleAckTimerLocked (0);"
  "if (m_Destination->SendDatagram (session, nullptr, 0, LocalPort, RemotePort, &options,"
  "m_ProbeThrough = m_UnackedDatagrams.back ().first;" "AdvanceSequence ();")
require_runtime_source("tests/CMakeLists.txt" "test-udp-ack-lifecycle")
require_runtime_source("tests/test-udp-ack-lifecycle.cpp"
  "assert (released.expired ());")
require_runtime_source("tests/test-udp-ack-lifecycle.cpp"
  "connection->WaitForStopRequest ();")
require_runtime_order("tests/test-udp-ack-lifecycle.cpp"
  "dispatch.join ();" "assert (stoppedAfterAction.load ());" "stop.join ();")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void I2PUDPServerTunnel::ExpireStale (" "void I2PUDPClientTunnel::ExpireStale ("
  "retired.push_back (it->second);" "it = m_Sessions.erase (it);"
  "for (const auto & route : retired) route->Stop ();")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void I2PUDPClientTunnel::ExpireStale (" "UDPSessionPtr I2PUDPServerTunnel::ObtainUDPSession ("
  "if (m_LastSession == it->second) m_LastSession.reset ();"
  "retired.push_back (it->second);" "it = m_Sessions.erase (it);"
  "for (const auto & route : retired) route->Stop ();")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void UDPSession::Stop ()" "void UDPSession::Receive ()"
  "UDPConnection::Stop ();" "m_ReceiveStopped = true;" "IPSocket.close (ignored);")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void UDPSession::HandleReceived (" "I2PUDPServerTunnel::I2PUDPServerTunnel ("
  "std::lock_guard lock (m_ReceiveMutex);" "if (m_ReceiveStopped) return;")
file(READ "${PROJECT_ROOT}/libi2pd_client/UDPTunnel.cpp" udp_lifecycle_source)
if(udp_lifecycle_source MATCHES "GetDatagramSession [(][)] *->")
  message(FATAL_ERROR "UDP session lookup must be checked before dereference")
endif()
require_runtime_source("libi2pd_client/UDPTunnel.cpp" "if (drainEc) break;")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "I2PUDPClientTunnel::ResolveBlinded (" "void I2PUDPClientTunnel::TryResolving ()"
  "m_LocalDest->PrepareBlindedLookup (target);" "!lookup.Address ().MatchesKey (*configured)"
  "RequestDestinationWithEncryptedLeaseSet (lookup," "weak = std::weak_ptr<BlindedQuery> (request)"
  "request->Wait ()" "record->HasEncryptedOuter ()" "record->IsStoreKey (store)"
  "lookup.Address ().Covers (record->GetPublishedTimestamp ())" "lookup.IsCurrent (*m_LocalDest)"
  "identity->GetSigningKeyType () != target->GetSigType ()")
require_runtime_source("libi2pd_client/UDPTunnel.cpp" "session->BindBlindedPeer (m_BlindedPeer)")
require_runtime_source("libi2pd_client/UDPTunnel.cpp" "if (m_ResolveQuery) m_ResolveQuery->Finish (nullptr);")
require_runtime_source("tests/test-leaseset-encrypted-freshness.cpp" "replacement.BindBlindedPeer (previous)")
require_runtime_source("libi2pd_client/UDPTunnel.cpp" "(fromClient && version == i2p::datagram::eDatagramV1)")
require_runtime_source("libi2pd_client/UDPTunnel.cpp" "m_ProbeCanceled = std::move (pending);")

# Cancellation revokes authority and preserves diagnostics on unwind.
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void UDPConnection::CancelAckTimerLocked () noexcept"
  "void UDPConnection::Acked ("
  "m_AckAdmission->wait.reset ();" "m_AckTimerSeqn = 0;"
  "try\n\t\t{\n\t\t\tm_AckTimer.cancel ();\n\t\t}"
  "m_AckAdmission->cancellationError = error.code ();")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void UDPConnection::ScheduleAckTimerLocked ("
  "UDPConnection::AckHandler UDPConnection::MakeAckHandlerLocked ()"
  "try" "m_AckTimer.expires_after (" "m_AckTimer.async_wait ("
  "CancelAckTimerLocked ();" "throw;")
require_runtime_source("libi2pd_client/UDPTunnel.cpp"
  "GetAckCancellationError ().value ()")

# Registered defaults are not explicit credentials; empty operands are.
require_runtime_source("libi2pd/Config.cpp"
  "found != options.end () && !found->second.defaulted ()")
require_runtime_order("libi2pd/Config.cpp"
  "if (HasCommandLineCredential (m_Options))"
  "if (!ignoreUnknown && (m_Options.count (\"help\")"
  "std::exit (EXIT_FAILURE);")
file(READ "${PROJECT_ROOT}/libi2pd/Config.cpp" config_policy_source)
if(config_policy_source MATCHES "[.]what [(][)]"
    OR config_policy_source MATCHES "ScanRawCommandLine|ClassifyRawToken|TryPublishRawWindowsInformationalRequest")
  message(FATAL_ERROR "Config diagnostics and informational paths must share safe parsing")
endif()
file(READ "${PROJECT_ROOT}/daemon/i2pd.cpp" entry_policy_source)
string(REGEX MATCHALL "return RunWindowsEntryPoint [(][)]" entry_calls "${entry_policy_source}")
list(LENGTH entry_calls entry_count)
if(NOT entry_count EQUAL 2)
  message(FATAL_ERROR "Both Windows entries must share authoritative conversion")
endif()
require_runtime_order("daemon/i2pd.cpp" "int RunWindowsEntryPoint ()"
  "} // namespace" "WindowsCommandLine commandLine;"
  "RunI2PD (commandLine.argc (), commandLine.argv ())")
require_runtime_source("daemon/i2pd.cpp"
  "WideArguments wide (CommandLineToArgvW (GetCommandLineW (), &count), LocalFree);")
require_runtime_source("daemon/i2pd.cpp" "if (written != length)")
require_runtime_source("tests/CMakeLists.txt" "command-line-policy-rejections")
require_runtime_source("tests/CMakeLists.txt" "timer-cancellation-contract")
require_runtime_source("tests/check-command-line-policy.cmake"
  "if(NOT child_status STREQUAL \"1\")")
require_runtime_source("tests/test-command-line-policy.cpp"
  "assert (found->second.defaulted ());")
foreach(signature_secret_path IN ITEMS "libi2pd/Signature.cpp" "libi2pd/Signature.h")
  file(READ "${PROJECT_ROOT}/${signature_secret_path}" signature_secret_source)
  if(signature_secret_source MATCHES "BN_free [(](priv|privKey)[)]")
    message(FATAL_ERROR "Private signature scalars require clear-free cleanup")
  endif()
endforeach()
require_runtime_source("tests/CMakeLists.txt" "i2pd-command-line-policy")
require_runtime_order("daemon/i2pd.cpp" "int RunI2PD (" "int RunWindowsEntryPoint ()"
  "i2p::config::ParseCmdline (argc, argv);" "Daemon.init (argc, argv)")

# GOST output is transactional; RNG failure is not a degenerate draw.
require_runtime_source("libi2pd/Gost.cpp"
  "if (BN_rand_range (frame.k, q) != 1) return;")
require_runtime_source("libi2pd/Gost.cpp"
  "if (BN_is_zero (frame.k)) continue;")
require_runtime_order("libi2pd/Gost.cpp"
  "void GOSTR3410Curve::Sign (" "bool GOSTR3410Curve::Verify ("
  "BN_mod_mul (stagedS.get (), stagedR.get (), priv, q, frame.ctx) != 1"
  "BN_mod_mul (frame.tmp, frame.k, e, q, frame.ctx) != 1"
  "BN_mod_add (stagedS.get (), stagedS.get (), frame.tmp, q, frame.ctx) != 1"
  "BN_swap (r, stagedR.get ());" "BN_swap (s, stagedS.get ());")
require_runtime_order("libi2pd/Gost.cpp"
  "~SigningFrame ()" "} frame;"
  "if (k) BN_clear (k);" "if (tmp) BN_clear (tmp);"
  "BN_CTX_end (ctx);" "BN_CTX_free (ctx);")
require_runtime_source("tests/test-crypto-audit-bounds.cpp"
  "TestGostSigningRejectsInvalidInputs ();")

# Worker stdio must be transferred, not copied as parent-only values.
require_runtime_source("privsep/WindowsIpc.cpp"
  "standardAttributes.bInheritHandle = TRUE;")
require_runtime_source("privsep/WindowsIpc.cpp"
  "HANDLE standardHandles[3] { };")
require_runtime_source("privsep/WindowsIpc.cpp"
  "PROC_THREAD_ATTRIBUTE_HANDLE_LIST,\n\t\t\t\t\tattributes.standardHandles,")
require_runtime_source("privsep/WindowsIpc.cpp"
  "DWORD attributeCount = 1; // mandatory standard-handle list")
require_runtime_source("privsep/WindowsIpc.cpp"
  "created = CreateProcessW (executable.c_str (), mutableCommandLine.data (), nullptr, nullptr, TRUE,")
require_runtime_source("privsep/WindowsIpc.cpp"
  "creationFlags, environmentBlock.data (), workingDirectory.c_str (), &startup.StartupInfo,")
require_runtime_source("privsep/WindowsIpc.cpp"
  "created = CreateProcessAsUserW (token.Native (), executable.c_str (), mutableCommandLine.data (),")
require_runtime_source("privsep/WindowsIpc.cpp"
  "nullptr, nullptr, TRUE, creationFlags, environmentBlock.data (), workingDirectory.c_str (),")
require_runtime_source("privsep/WindowsIpc.cpp"
  "&processInfo);")
require_runtime_source("privsep/WindowsIpc.cpp"
  "bool BuildMinimalWorkerEnvironment (std::vector<wchar_t> & block, std::wstring & workingDirectory")
require_runtime_source("privsep/WindowsIpc.cpp"
  "const DWORD creationFlags = consoleFlag | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT")
require_runtime_source("privsep/WindowsIpc.cpp"
  "if (!BuildMinimalWorkerEnvironment (environmentBlock, workingDirectory, environmentError))")
require_runtime_source("privsep/WindowsIpc.cpp"
  "return i2p::unexpected (environmentError);")
require_runtime_source("privsep/WindowsIpc.cpp"
  "block.push_back (L'\\0');\n\t\tworkingDirectory = std::move (systemDirectory);")
require_runtime_order("privsep/WindowsIpc.cpp"
  "bool BuildMinimalWorkerEnvironment (std::vector<wchar_t> & block, std::wstring & workingDirectory"
  "// The probe changes only the fixed command grammar"
  "const std::pair<std::wstring, std::wstring> entries[] = {"
  "{ L\"SystemDrive\", windowsDirectory.substr (0, 2) },"
  "{ L\"SystemRoot\", windowsDirectory },"
  "{ L\"windir\", windowsDirectory },"
  "block.push_back (L'\\0');"
  "workingDirectory = std::move (systemDirectory);")
require_runtime_order("privsep/WindowsIpc.cpp"
  "const DWORD creationFlags = consoleFlag | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT"
  "// The list dies with this iteration"
  "CreateProcessW (" "CreateProcessAsUserW (")
file(READ "${PROJECT_ROOT}/privsep/WindowsIpc.cpp" windows_minimal_env_source)
string(FIND "${windows_minimal_env_source}"
  "bool BuildMinimalWorkerEnvironment (std::vector<wchar_t> & block, std::wstring & workingDirectory" env_begin)
string(FIND "${windows_minimal_env_source}"
  "// The probe changes only the fixed command grammar" env_end)
if(env_begin LESS 0 OR env_end LESS_EQUAL env_begin)
  message(FATAL_ERROR "Cannot inspect minimal worker environment contract")
endif()
math(EXPR env_length "${env_end} - ${env_begin}")
string(SUBSTRING "${windows_minimal_env_source}" ${env_begin} ${env_length} env_region)
if(env_region MATCHES
    "GetEnvironmentVariable|GetEnvironmentStrings|GetCurrentDirectory|CreateEnvironmentBlock|ExpandEnvironmentStrings")
  message(FATAL_ERROR "Worker environment must not inherit parent environment or current directory")
endif()
require_runtime_order("tests/test-privsep-windows-supervisor.cpp"
  "if (argument == \"--privsep-worker\")" "return RunWindowsWorker ("
  "if (!HasUsableWorkerStandardHandles ()) return 3;")
require_runtime_source("tests/test-privsep-windows-supervisor.cpp"
  "TestMinimalWorkerEnvironment ();")

# Failed EC predicates and arithmetic may not authorize a signature.
require_runtime_order("libi2pd/Gost.cpp"
  "bool GOSTR3410Curve::Verify (" "EC_POINT * GOSTR3410Curve::RecoverPublicKey ("
  "BN_is_negative (digest) || BN_is_negative (r)\n\t\t\t|| BN_is_negative (s)"
  "EC_POINT_is_on_curve (m_Group, pub, nullptr) != 1"
  "BN_mod_mul (z1, s, h, q, ctx) == 1"
  "BN_mod (x, x, q, ctx) == 1 && BN_cmp (x, r) == 0")
require_runtime_source("tests/test-crypto-audit-bounds.cpp"
  "TestGostVerificationAndRecoveryBounds ();")

# Capacity checks must not add an untrusted size before comparing.
require_runtime_source("libi2pd/TransportSession.h"
  "if (len > sz - m_Size) len = sz - m_Size;")
require_runtime_source("libi2pd/I2NPProtocol.h"
  "if (len1 > maxLen - len) len1 = maxLen - len;")
require_runtime_source("libi2pd/I2NPProtocol.h"
  "|| alignment > maxLen - len) return;")
require_runtime_source("tests/CMakeLists.txt" "test-signed-data-bounds")
require_runtime_source("tests/CMakeLists.txt" "android-vector-geometry")

# Composite storage RPCs cannot create fresh relative phase budgets.
function(reject_rebased_storage_rpc path begin_marker end_marker)
  file(READ "${PROJECT_ROOT}/${path}" source)
  string(FIND "${source}" "${begin_marker}" begin)
  if(begin LESS 0)
    message(FATAL_ERROR "Missing storage deadline region in ${path}")
  endif()
  string(SUBSTRING "${source}" ${begin} -1 tail)
  string(FIND "${tail}" "${end_marker}" end)
  if(end LESS 0)
    message(FATAL_ERROR "Missing storage deadline boundary in ${path}")
  endif()
  string(SUBSTRING "${tail}" 0 ${end} region)
  if(region MATCHES "[.](Send|SendWithFd|Receive|ReceiveWithFd)[ \t\r\n]*[(]")
    message(FATAL_ERROR "Storage RPC phases must share Until deadlines: ${path}")
  endif()
endfunction()
reject_rebased_storage_rpc("libi2pd_client/TorrentStorageWorker.cpp"
  "bool Exchange (" "#endif")
reject_rebased_storage_rpc("privsep/RouterStorage.cpp"
  "bool Exchange (MessageType" "\n};")
reject_rebased_storage_rpc("privsep/DataStorage.cpp"
  "bool Operate (" "\n};")
require_runtime_order("libi2pd_client/TorrentStorageWorker.cpp"
  "bool TorrentStorageWorker::ReadMetadata (" "bool TorrentStorageWorker::ReplaceMetadata ("
  "const auto deadline =" "const auto path = relative.generic_string ();"
  "request.Data (), -1, reply, error, deadline)"
  "read.Data (), -1, reply, error, deadline)"
  "release.Data (), -1, reply, error, deadline)")
require_runtime_order("libi2pd_client/TorrentStorageWorker.cpp"
  "bool TorrentStorageWorker::ReplaceMetadata (" "bool TorrentStorageWorker::RemoveMetadata ("
  "const auto deadline =" "std::move (payload), -1, reply, error, deadline)"
  "StorageOperation::MetadataBegin" "StorageOperation::MetadataCommit"
  "StorageOperation::MetadataAbort")
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentStorageWorker.cpp" storage_until_source)
string(REGEX MATCH "void RetireExpired [(][)] noexcept[^}]*}" retirement "${storage_until_source}")
if(NOT retirement OR retirement MATCHES "[.](Stop|Send|SendUntil)[ \t]*[(]")
  message(FATAL_ERROR "Expired storage authority must retire without a new wait")
endif()
require_runtime_source("privsep/DataStorage.cpp"
  "const auto cancelDeadline\n\t\t\t\t= std::min (deadline,")
require_runtime_source("privsep/Channel.cpp"
  "return SendWithFdUntil (message, fd, false, deadline);")

# A nonsecret probe shares containment, never authentication authority.
require_runtime_source("privsep/WindowsIpc.cpp"
  "enum class WindowsSpawnMode\n\t{\n\t\tWorker,\n\t\tStartupProbe,\n\t\tStartupProbeNoWindow\n\t};")
require_runtime_source("privsep/WindowsIpc.cpp"
  "return i2p::unexpected (\"invalid startup probe authority\");")
require_runtime_source("privsep/WindowsIpc.cpp"
  "const bool noWindowProbe = mode == WindowsSpawnMode::StartupProbeNoWindow;\n\t\t\tconst DWORD consoleFlag = noWindowProbe ? CREATE_NO_WINDOW : DETACHED_PROCESS;")
require_runtime_order("privsep/WindowsIpc.cpp"
  "SpawnWindowsWorker (" "SpawnWindowsWorkerStartupProbe ("
  "SpawnContainedWindowsProcess (WindowsSpawnMode::Worker,")
require_runtime_order("privsep/WindowsIpc.cpp"
  "SpawnWindowsWorkerStartupProbe (" "bool WindowsWorkerProcess::Wait ("
  "WindowsSpawnMode::StartupProbeNoWindow : WindowsSpawnMode::StartupProbe"
  "WindowsWorkerRole::Supervisor, { }, 0, 0, { }, nullptr,"
  "GetWindowsWorkerPolicy (WindowsWorkerRole::Supervisor)")
require_runtime_order("tests/test-privsep-windows-supervisor.cpp"
  "int DiagnoseWorkerInitialization ()" "std::string SystemErrorText ("
  "const auto deadline =" "WindowsStartupProbeConsole::WorkerDefault, deadline"
  "WindowsStartupProbeConsole::NoWindow, deadline" "return baseline;")
require_runtime_order("tests/test-privsep-windows-supervisor.cpp"
  "int main (int argc, char ** argv)" "const std::string_view argument = argv[1];"
  "--diagnose-worker-initialization" "return argc == 2 ? DiagnoseWorkerInitialization () : 2;"
  "--windows-startup-probe" "if (argc != 2) return 10;" "if (!HasUsableWorkerStandardHandles (&failure)) return failure;"
  "if (!HasMinimalWorkerEnvironment (&failure)) return failure;" "return 0;")
require_runtime_order("tests/test-privsep-windows-supervisor.cpp"
  "const std::string_view argument = argv[1];" "TestRestartLadder ();"
  "--wait-child" "argc != 3" "ReadCanonicalDecimal (argv[2], waitMs)"
  "!waitMs || waitMs > 60000" "Sleep (waitMs);" "--privsep-worker"
  "if (argc != 7) return 2;" "return RunWindowsWorker (argv[2], argv[3], argv[4], argv[5], argv[6]);")
require_runtime_source("tests/test-datastorage-client.cpp" "WEXITED | WNOHANG | WNOWAIT")
require_runtime_source("tests/test-datastorage-client.cpp"
  "assert (client.WorkerPid () == firstWorker);")
require_runtime_source("tests/test-datastorage-client.cpp"
  "assert (::waitpid (static_cast<pid_t> (retiredWorker), nullptr, WNOHANG) == -1);")
file(READ "${PROJECT_ROOT}/tests/test-datastorage-client.cpp" death_fixture)
string(REGEX MATCH "bool WaitForFailure [(][^#]*" death_observer "${death_fixture}")
if(NOT death_observer OR death_observer MATCHES "attempt < 100")
  message(FATAL_ERROR "Worker death observation must not retry mutating RPCs")
endif()
string(REGEX MATCHALL "client[.]Write [(]" death_rpc_calls "${death_observer}")
list(LENGTH death_rpc_calls death_rpc_count)
if(NOT death_rpc_count EQUAL 1)
  message(FATAL_ERROR "Worker death fixture must issue exactly one failure RPC")
endif()
require_runtime_source("libi2pd/I2NPProtocol.cpp"
  "if (len <= I2NP_MAX_SHORT_MESSAGE_SIZE - overhead)")
require_runtime_source("libi2pd/I2NPProtocol.cpp"
  "if (len <= I2NP_MAX_MEDIUM_MESSAGE_SIZE - overhead)")
require_runtime_source("libi2pd/I2NPProtocol.cpp"
  "if (len) memcpy (msg->GetBuffer (), buf, len);")

# Provider digest failure must not become cipher input or plaintext.
require_runtime_order("libi2pd/Crypto.cpp"
  "bool ECIESEncrypt (" "bool ECIESDecrypt ("
  "ok = SHA256 (keyBuf, len, shared) != nullptr;"
  "ok = ok && SHA256 (m + 33, 222, m + 1) != nullptr;"
  "if (ok) encryption.SetKey (shared);"
  "ok = ok && encryption.EncryptChecked (m, 256, iv, encrypted + 258);")
require_runtime_order("libi2pd/Crypto.cpp"
  "bool ECIESDecrypt (" "void GenerateECIESKeyPair ("
  "&& SHA256 (keyBuf, len, shared) != nullptr)"
  "decryption.SetKey (shared);"
  "if (SHA256 (m + 33, 222, hash) != nullptr"
  "&& CRYPTO_memcmp (m + 1, hash, 32) == 0)"
  "memcpy (data, m + 33, 222);")
require_runtime_source("tests/test-crypto-audit-bounds.cpp"
  "TestECIESIntegrityPublication ();")

# Weak state is correlation; owner admission must serialize actual use.
require_runtime_order("libi2pd_client/TorrentsDHT.cpp"
  "TorrentsDHT::TimerCallback TorrentsDHT::MakeTimerCallbackLocked ("
  "void TorrentsDHT::ScheduleTimerLocked ("
  "std::weak_ptr<DHTServiceState> guard = m_ServiceState;"
  "std::lock_guard admission (state->ownerMutex);"
  "|| !state->owner || state->waits[index] != wait)\n\t\t\t\treturn;"
  "state->waits[index].reset ();" "action (*state->owner, error);")
require_runtime_order("libi2pd_client/TorrentsDHT.cpp"
  "TorrentsDHT::~TorrentsDHT ()" "void TorrentsDHT::Start ()"
  "RetireServiceState ();" "m_DatagramReceiver.Reset ();"
  "std::lock_guard persistence (m_ServiceState->persistenceMutex);")
require_runtime_source("tests/test-torrents-dht-protocol.cpp"
  "TestTimerOwnerAdmission ();")

# Created children need retirement before any allocating metadata/error.
require_runtime_order("privsep/WindowsIpc.cpp"
  "if (!created) return i2p::unexpected (lastCreateError);"
  "i2p::expected<WindowsWorkerProcess, std::string> SpawnWindowsWorker ("
  "worker.process.Reset (processInfo.hProcess);"
  "worker.thread.Reset (processInfo.hThread);"
  "auto terminateUnpublished = i2p::modern::ScopeExit (\n\t\t\t[&worker] () noexcept"
  "worker.TerminateAndWait (2000, ERROR_PROCESS_ABORTED)"
  "worker.nonceHex = nonce;" "AssignProcessToJobObject ("
  "ResumeThread (worker.thread.Native ())" "terminateUnpublished.dismiss ();"
  "return worker;")

# Periodic callbacks retain shared owners before taking revocation gates.
require_runtime_order("libi2pd_client/UDPTunnel.h"
  "UDPPeriodicHandler MakeUDPPeriodicHandlerLocked (" "/* 2 minute timeout"
  "auto retained = owner.lock ();" "auto state = weakAdmission.lock ();"
  "std::lock_guard lock (state->mutex);"
  "if (state->stopRequested.load () || state->waits[index] != wait) return;"
  "state->waits[index].reset ();" "if (!error) action (*retained, error);")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void I2PUDPServerTunnel::Stop ()" "std::vector<std::shared_ptr<DatagramSessionInfo>> I2PUDPServerTunnel::GetSessions ()"
  "RetirePeriodicTimers ();" "m_DatagramReceiver.Reset ();"
  "std::lock_guard lock (m_SessionsMutex);" "retired.swap (m_Sessions);"
  "for (const auto & entry : retired) entry.second->Stop ();")
require_runtime_source("tests/test-udp-ack-lifecycle.cpp"
  "TestTunnelPeriodicAdmission ();")
require_runtime_source(".github/workflows/build-windows.yml"
  "build-msvc/tests/Release/test-udp-ack-lifecycle.exe")

require_runtime_source("libi2pd_client/UDPTunnel.h"
  "nowMs - lastMs >= static_cast<uint64_t> (intervalSeconds) * 1000")
require_runtime_source("tests/test-udp-ack-lifecycle.cpp"
  "TestKeepAliveDeadlineBounds ();")

# Gateway prepend admission precedes all in-place pointer arithmetic.
require_runtime_order("libi2pd/I2NPProtocol.cpp"
  "std::shared_ptr<I2NPMessage> CreateTunnelGatewayMsg (uint32_t tunnelID, std::shared_ptr<I2NPMessage> msg)"
  "size_t GetI2NPMessageLength ("
  "if (!msg || !msg->buf || msg->offset > msg->len || msg->len > msg->maxLen"
  "const size_t innerLength = msg->len - msg->offset;"
  "uint8_t * payload = msg->GetBuffer () - TUNNEL_GATEWAY_HEADER_SIZE;")
require_runtime_source("libi2pd/I2NPProtocol.cpp"
  "auto msg = NewI2NPMessage (len + gatewayMsgOffset);")
require_runtime_order("libi2pd/Transports.cpp"
  "std::future<std::shared_ptr<TransportSession>> Transports::SendMessages ("
  "std::shared_ptr<TransportSession> Transports::PostMessages ("
  "msgs.remove_if ([] (const auto & msg) { return !msg; });"
  "if (msgs.empty () || !m_Service) return { };"
  "return boost::asio::post (*m_Service,")
require_runtime_source("tests/test-signed-data-bounds.cpp"
  "assertGatewayLengths (maximumGateway, maxInner);")

# Failed UDP startup retires owned resources before preserving its error.
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void I2PUDPClientTunnel::StartImpl (" "void I2PUDPClientTunnel::Stop ()"
  "RecvFromLocal ();" "ScheduleStatsTimer ();" "if (checkpoint) checkpoint ();"
  "m_ResolveThread.emplace ([this] () { TryResolving (); });"
  "auto startupFailure = std::current_exception ();" "Stop ();"
  "std::rethrow_exception (startupFailure);")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void I2PUDPClientTunnel::RecvFromLocal ()" "void I2PUDPClientTunnel::HandleRecvFromLocal ("
  "if (m_LocalReceive || m_PeriodicAdmission->stopRequested.load ()) return;"
  "auto receive = std::make_shared<LocalReceive> ();"
  "boost::asio::buffer (receive->buffer), receive->endpoint"
  "auto s = owner.lock ();" "auto state = weakAdmission.lock ();"
  "std::lock_guard admission (state->mutex);"
  "if (!state->ready.load () || state->stopRequested.load () || s->m_LocalReceive != receive) return;"
  "s->m_LocalReceive.reset ();" "s->HandleRecvFromLocal (ecode, transferred, receive);")
require_runtime_source("tests/test-udp-ack-lifecycle.cpp"
  "TestFailedStartupRollback ();")
require_runtime_source("tests/test-udp-ack-lifecycle.cpp"
  "TestKeepAliveReadAuthority ();")
require_runtime_source("tests/test-udp-ack-lifecycle.cpp"
  "UDPPeriodicTestAccess::CheckPortOwnership (destination);")
require_runtime_source("tests/test-udp-ack-lifecycle.cpp"
  "UDPPeriodicTestAccess::CheckWindowAndProbes ();")
require_runtime_order("libi2pd_client/SOCKS.cpp"
  "void SOCKSHandler::StartUDPAssociation ()" "void SOCKSHandler::RecvFromUDP ()"
  "m_sock->remote_endpoint (addressError);" "m_sock->local_endpoint (addressError);"
  "std::make_shared<UDPAssociation> (peer.address (), m_port);"
  "endpoint.address (local.address ());" "datagrams->ClaimTunnelReceivers ("
  "m_Association = association;")
require_runtime_order("libi2pd_client/SOCKS.cpp"
  "void SOCKSHandler::HandleUDPReceive (" "void SOCKSHandler::HandleI2PUDPReply ("
  "association != m_Association" "association->client.Accepts (association->sender)"
  "ParseSocksUDPRequest (" "delivery.cancellation =" "m_UDPDatagrams->SendDatagramTo ("
  "association->client.Bind (sender)" "m_UDPReplies.Bind (")
require_runtime_source("tests/test-socks-resolve.cpp" "TestSocksUDPAssociation ();")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void UDPSession::HandleReceived (" "I2PUDPServerTunnel::I2PUDPServerTunnel ("
  "FromEndpoint != SendEndpoint" "IPSocket.receive_from (" "if (FromEndpoint != SendEndpoint) continue;"
  "if (!SendPacket (session, { m_Buffer, len }, replyVersion, ts, false)) break;")
require_runtime_source("libi2pd_client/UDPTunnel.cpp" "ClaimTunnelReceiversWithPeer (")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void I2PUDPClientTunnel::ForwardLocalDatagram (" "std::shared_ptr<I2PUDPClientTunnel::UDPConvo> I2PUDPClientTunnel::SelectLocal ("
  "const auto route = SelectLocal (sender, now);" "if (!route) return;"
  "if (!route->SendPacket (" "TrackLocal (route, now);"
  "forward ();" "read < i2p::datagram::DATAGRAM_SEND_QUEUE_MAX_SIZE;"
  "m_LocalSocket->receive_from (" "if (drainEc) break;" "forward ();")
require_runtime_order("libi2pd_client/UDPTunnel.cpp"
  "void I2PUDPClientTunnel::SendKeepAlive ()" "void I2PUDPClientTunnel::HandleKeepAliveTimer ("
  "route = m_LastSession;" "UDPKeepAliveDue (now, route->lastActivity, m_KeepAliveInterval)"
  "auto session = route->GetDatagramSession ();"
  "if (route->SendPacket (session, { }, m_DatagramVersion, now, true, true))")
require_runtime_source("libi2pd/Datagram.cpp"
  "if (len) signedData.insert (signedData.end (), payload, payload + len);")
require_runtime_source("libi2pd/Datagram.cpp"
  "if (!payload) payload = &emptyPayload;")
require_runtime_source("tests/test-datagram-version-dispatch.cpp"
  "TestEmptyAndMissingPayload ();")

# A stale I2CP request cannot publish keys into a later destination run.
require_runtime_order("libi2pd_client/I2CP.cpp"
  "void I2CPDestination::PublishLeaseSet (" "void I2CPDestination::CommitLeaseSetCompletion ("
  "const auto run = ReplyKeyGeneration ();" "IsCurrentLeaseSetRequestLocked (requestGeneration)"
  "leaseSet->SetExpirationTime (expiration);" "boost::asio::post (GetService ()"
  "self->CommitLeaseSetCompletion (leaseSet, requestGeneration, keys, run);")
require_runtime_order("libi2pd_client/I2CP.cpp"
  "void I2CPDestination::CommitLeaseSetCompletion (" "DecryptI2CPEncryptedLeaseSet ("
  "run != ReplyKeyGeneration ()" "!IsCurrentLeaseSetRequestLocked (requestGeneration)"
  "leaseSet->IsExpired ()" "m_EncryptionKeys.swap (replacement);"
  "retired = std::exchange (m_LeaseSet, leaseSet);" "NotifyLeaseSetChange (leaseSet);")
require_runtime_order("libi2pd_client/I2CP.cpp"
  "bool I2CPDestination::Decrypt (" "const uint8_t * I2CPDestination::GetEncryptionPublicKey ("
  "m_EncryptionKeys.find (preferredCrypto);" "if (it == m_EncryptionKeys.end ()) return false;"
  "encryptionKey->keyType == preferredCrypto" "encryptionKey->decryptor->Decrypt (encrypted, data)")
require_runtime_source("libi2pd_client/I2CP.cpp" "i2p::crypto::MatchesElGamalKeyPair (")
require_runtime_source("tests/test-i2cp-delivery-status.cpp" "TestLeaseSetPublicationAdmission ();")
require_runtime_source("tests/test-leaseset-encrypted-freshness.cpp" "TestRefreshPreservesBlindingAuthority ();")
require_runtime_source("tests/test-eciesx25519-ratchet-session.cpp" "CheckDeliveryTokenOwnership (*alice.session);")
require_runtime_order("libi2pd/ECIESX25519AEADRatchetSession.cpp"
  "ECIESX25519AEADRatchetSession::WrapSingleMessage (" "ECIESX25519AEADRatchetSession::WrapMultipleMessages ("
  "ReserveDeliveryAck (" "i2p::modern::ScopeExit rollback (" "EraseDeliveryAck (" "RollbackSessionDelivery ("
  "auto wrapped = WrapPayload (" "CommitPreparedPayload (prepared);" "rollback.dismiss ();")

# I2CP framing is admitted against the actual occupied message geometry.
require_runtime_order("libi2pd_client/I2CP.cpp"
  "bool AppendI2CPDataPayload (" "I2CPSendMessageCheck CheckI2CPSendMessage ("
  "message.offset > message.len" "message.len - message.offset != I2NP_HEADER_SIZE"
  "const size_t remaining = message.maxLen - message.len;"
  "remaining < prefix || len > remaining - prefix"
  "htobe32buf (output, static_cast<uint32_t> (len));"
  "message.len += prefix + len;")
file(READ "${PROJECT_ROOT}/libi2pd_client/I2CP.cpp" i2cp_framing_source)
string(FIND "${i2cp_framing_source}" "bool I2CPDestination::Decrypt (" i2cp_begin)
string(FIND "${i2cp_framing_source}" "const uint8_t * I2CPDestination::GetEncryptionPublicKey (" i2cp_end)
if(i2cp_begin GREATER_EQUAL 0 AND i2cp_end GREATER i2cp_begin)
  math(EXPR i2cp_span "${i2cp_end} - ${i2cp_begin}")
  string(SUBSTRING "${i2cp_framing_source}" ${i2cp_begin} ${i2cp_span} i2cp_decrypt)
  if(i2cp_decrypt MATCHES "m_EncryptionKeys[.]rbegin")
    message(FATAL_ERROR "I2CP decryption must select the exact wire key type")
  endif()
endif()
string(REGEX MATCHALL "AppendI2CPDataPayload [(][*]msg, payload, len[)]" i2cp_data_consumers "${i2cp_framing_source}")
list(LENGTH i2cp_data_consumers i2cp_data_consumer_count)
if(NOT i2cp_data_consumer_count EQUAL 2)
  message(FATAL_ERROR "Both I2CP send paths must share framing admission")
endif()

# Proxy state admits only the matching run, attempt and retry phase.
require_runtime_source("libi2pd/SSU2.h"
  "if (!state->owner || state->current != attempt || attempt->retrying != retry) return;")
require_runtime_order("libi2pd/SSU2.cpp"
  "void SSU2Server::HandleProxyMethodReply (" "void SSU2Server::SendUDPAssociateRequest ("
  "m_ProxyAuthority->current.reset ();" "RetireProxyAttempt (attempt);")
require_runtime_source("tests/test-ssu2-proxy-lifecycle.cpp"
  "TestUndrainedCallbackAfterOwner ();")
require_runtime_source("tests/test-ssu2-proxy-lifecycle.cpp"
  "TestMalformedProxyDiagnostic ();")
require_runtime_source("tests/test-ssu2-proxy-lifecycle.cpp"
  "SSU2ProxyTestAccess::CheckAssociations ();")
require_runtime_order("libi2pd/SSU2.cpp"
  "void SSU2Server::ReadUDPAssociateReply (" "void SSU2Server::ReadUDPAssociateSocket ("
  "TransferProxyBytes (attempt, 4, 0, false,"
  "ProxyHeaderSize (current->handshake[3])" "current->handshake[2] || !size"
  "TransferProxyBytes (attempt, size, 4, false," "DecodeProxyEndpoint ("
  "owner.OpenProxySocket (relay)" "owner.Receive (owner.ProxySocket (relay), relay)"
  "owner.ReadUDPAssociateSocket (current)" "current->handshakeComplete = true"
  "owner.CancelProxyHandshakeDeadline (current)")
file(READ "${PROJECT_ROOT}/libi2pd/SSU2.cpp" proxy_source)
string(FIND "${proxy_source}" "void SSU2Server::RetireProxyAttempt (" proxy_begin)
string(SUBSTRING "${proxy_source}" ${proxy_begin} -1 proxy_lifecycle_source)
if(proxy_lifecycle_source MATCHES "\\[[^]]*this" OR proxy_lifecycle_source MATCHES "boost::asio::async_(read|write) [(]")
  message(FATAL_ERROR "Proxy callbacks must not borrow raw owners or composed socket wrappers")
endif()
string(FIND "${proxy_source}" "bool SSU2Server::SetProxy (" proxy_parser_begin)
string(SUBSTRING "${proxy_source}" ${proxy_parser_begin} -1 proxy_parser_source)
if(proxy_parser_source MATCHES "LogPrint[^;]*,[ \t\r\n]*address[ \t\r\n]*[,)]")
  message(FATAL_ERROR "Rejected proxy operands must remain outside diagnostics")
endif()

# waitpid ECHILD is loss of wait authority, not exit proof. Only a real
# waitpid(pid) reap or a pidfd terminal event confirms exit.
require_runtime_source("privsep/Worker.h" "enum class ChildWaitResult")
require_runtime_source("privsep/Worker.h" "WaitForChildExitResult (")
require_runtime_source("privsep/Worker.h" "if (result < 0 && errno == ECHILD)")
require_runtime_source("privsep/Worker.h" "if (lostWaitAuthority)")
require_runtime_source("privsep/Worker.h" "if (result == pid) return ChildWaitResult::Reaped;")
require_runtime_source("privsep/Worker.h" "return ChildWaitResult::WaitAuthorityLost;")
require_runtime_source("privsep/Worker.cpp" "waitAuthorityLost = true;")
require_runtime_source("privsep/Worker.cpp"
  "if (detail::PidFdReportsExit (pidFd)) return true;")
require_runtime_source("privsep/Worker.cpp"
  "if (observation == ChildWaitResult::WaitAuthorityLost) m_WaitAuthorityLost = true;")
require_runtime_source("privsep/Worker.cpp" "if (m_WaitAuthorityLost) return;")
foreach(wait_authority_source IN ITEMS
    privsep/Worker.h privsep/Worker.cpp privsep/Supervisor.cpp)
  file(READ "${PROJECT_ROOT}/${wait_authority_source}" wait_authority_text)
  string(FIND "${wait_authority_text}"
    "result == pid || (result < 0 && errno == ECHILD)" wait_authority_legacy)
  if(NOT wait_authority_legacy EQUAL -1)
    message(FATAL_ERROR "ECHILD is treated as confirmed exit: ${wait_authority_source}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/privsep/Supervisor.cpp" supervisor_wait_source)
string(FIND "${supervisor_wait_source}" "reaped < 0 && errno == ECHILD" supervisor_wait_legacy)
if(NOT supervisor_wait_legacy EQUAL -1)
  message(FATAL_ERROR "Supervisor treats waitpid ECHILD as confirmed exit")
endif()
require_runtime_source("tests/test-privsep-log.cpp" "TestLostWaitAuthority ();")
require_runtime_source("tests/test-privsep-log.cpp" "ChildWaitResult::WaitAuthorityLost")

# Child retirement capacity exists before fork and survives owner removal.
require_runtime_order("privsep/Worker.cpp"
  "ChildProcess::~ChildProcess ()" "ChildProcess::ChildProcess (ChildProcess && other)"
  "StopWithoutNotification (2000);" "RetireUnreaped ();")
require_runtime_order("privsep/Worker.cpp"
  "ChildProcess & ChildProcess::operator= (" "void ChildProcess::ClosePidFd ()"
  "RetireUnreaped ();" "m_Admission = std::exchange (other.m_Admission, MAX_OWNED_CHILDREN);")
require_runtime_order("privsep/Worker.cpp"
  "static i2p::expected<ChildProcess, std::string> SpawnWorkerInternal ("
  "i2p::expected<ChildProcess, std::string> SpawnWorker ("
  "auto admission = ChildProcess::Reserve ();" "pid_t pid = fork ();"
  "ChildProcess::Adopt (std::move (*admission), pid, std::move (parent))")
require_runtime_source("daemon/UnixDaemon.cpp" "i2p::privsep::DrainRetiredChildren ();")
require_runtime_source("privsep/Supervisor.cpp" "DrainRetiredChildren ();")

# Request leases carry the epoch captured by the selection mutex.
require_runtime_order("libi2pd_client/Torrents.cpp"
  "std::optional<Piece::BlockRequestLease> Piece::AcquireBlockRequest ()"
  "std::optional<Piece::BlockRequestLease> Piece::AcquireBlockRequest (uint64_t epoch)"
  "std::lock_guard<std::mutex> l (m_Mutex);" "return AcquireBlockRequestLocked ();")
require_runtime_order("libi2pd_client/Torrents.cpp"
  "std::optional<Piece::BlockRequestLease> Piece::AcquireBlockRequest (uint64_t epoch)"
  "std::optional<Piece::BlockRequestLease> Piece::AcquireBlockRequestLocked ()"
  "std::lock_guard lock (m_Mutex);" "if (epoch != m_BlockEpoch) return { };"
  "return AcquireBlockRequestLocked ();")
require_runtime_order("libi2pd_client/Torrents.cpp"
  "std::optional<Piece::BlockRequestLease> Piece::AcquireBlockRequestLocked ()"
  "std::pair<size_t, size_t> Piece::GetNextBlockToRequest ()"
  "it = BlockStatus::Requested;"
  "return BlockRequestLease { offset," "m_BlockEpoch };")
require_runtime_source("tests/test-torrents-requests.cpp" "TestPartialPieceSelection ();")
require_runtime_source("tests/test-torrents-requests.cpp" "TestActivePiecePreference ();")
require_runtime_order("libi2pd_client/Torrents.cpp"
  "bool PeerConnection::RequestNextBlocks ()" "void PeerConnection::ReleaseOutgoingRequest ("
  "auto rollbackBatch = i2p::modern::ScopeExit ("
  "auto [index, offset, len, epoch] = *nextBlock;" "auto releaseSelection"
  "m_BeforeRequestAdmissionForTesting ();"
  "m_OutgoingRequests.push_back (OutgoingRequest { index, offset, len, epoch, now });"
  "releaseSelection.dismiss ();" "FillRequestMsg (buf + bufOffset, index, offset, len);"
  "rollbackBatch.dismiss ();" "WriteToStream (buf, bufOffset);")
require_runtime_source("libi2pd_client/Torrents.cpp"
  "if (!m_IsFast || !m_Torrent || !buf || len != REJECT_REQUEST_MSG_PAYLOAD_LENGTH) return;")
require_runtime_source("tests/test-torrents-requests.cpp"
  "TestSelectionEpochSurvivesInvalidation ();")
require_runtime_source("tests/test-torrents-requests.cpp"
  "TestFastCancellationAuthority ();")
require_runtime_source("tests/CMakeLists.txt" "test-torrents-requests")
require_runtime_source("tests/CMakeLists.txt" "test-ssu2-proxy-lifecycle")
require_runtime_source("android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafStorageService.java"
  "TorrentSafTransfer.exact(offset, count,")
require_runtime_source("android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafStorageService.java"
  "TorrentSafTransfer.exact(offset, bytes.length,")
require_runtime_order("privsep/Worker.h"
  "void Disown ()" "worker_pid_t Pid () const"
  "m_Channel.Close ();" "if (m_Pid > 0)" "RetireUnreaped ();"
  "return;" "ClosePidFd ();" "ReleaseAdmission ();")
require_runtime_source("tests/test-child-stop-budget.cpp"
  "TestDisownRetainsReapAuthority ();")
require_runtime_source("privsep/Worker.cpp"
  "~StackSecretWipe () { WipeBytes (m_Bytes.data (), m_Bytes.size ()); }")
include("${PROJECT_ROOT}/tests/check-worker-secret-wipe.cmake")

# Delayed Piece responses cannot retire a different wire tuple.
require_runtime_source("libi2pd_client/Torrents.cpp"
  "if (len != cancelled->length) return;")
require_runtime_source("libi2pd_client/Torrents.cpp"
  "return block.index == index && block.offset == offset && block.length == length;")
require_runtime_source("libi2pd_client/Torrents.cpp"
  "ReleaseOutgoingRequest (index, offset, len);")

# Outbound I2CP builders admit full geometry before size addition.
require_runtime_order("libi2pd_client/I2CP.cpp"
  "std::shared_ptr<i2p::stream::SendBuffer> CreateI2CPMessageFrame ("
  "I2CPSendMessageCheck CheckI2CPSendMessage ("
  "len > bodyCapacity - prefixLength" "const size_t bodyLength = prefixLength + len;"
  "std::make_shared<i2p::stream::SendBuffer>")
require_runtime_source("tests/test-i2cp-blinding-info.cpp"
  "TestOutboundFrameCapacity ();")
require_runtime_order("libi2pd/SSU2.cpp"
  "void SSU2Server::Stop ()" "void SSU2Server::SetLocalAddress ("
  "RequestTermination (eSSU2TerminationReasonRouterShutdown)" ".get ();" "RevokeProxyAuthority ();"
  "m_ReceiveService.Stop ();")
require_runtime_order("libi2pd/SSU2.cpp"
  "bool SSU2Server::OpenProxySocket (" "void SSU2Server::CloseProxySocket ("
  "std::lock_guard socketLock (m_SocketMutex);"
  "socket.open (relay->protocol (), error)" "socket.non_blocking (true, error)"
  "socket.bind (" "socket.close (ignored)" "m_ProxyRelayEndpoint = relay")
require_runtime_order("libi2pd/SSU2.cpp"
  "bool SSU2Server::SendThroughProxy (" "SSU2Server::DecodeProxyDatagram ("
  "std::lock_guard socketLock (m_SocketMutex)" "if (!m_ProxyRelayEndpoint) return false"
  "ProxySocket (m_ProxyRelayEndpoint).send_to (bufs, *m_ProxyRelayEndpoint, 0, ec)")
require_runtime_order("libi2pd/SSU2.cpp"
  "void SSU2Server::Receive (" "void SSU2Server::HandleReceivedPackets ("
  "handler.packet->relay = relay" "socket.async_receive_from ("
  "const auto relay = packet->relay" "IsCurrentProxyRelay (relay)"
  "packet->from != *relay" "packet->relay = relay" "socket.receive_from (" "packet->from == *relay")
require_runtime_order("libi2pd/SSU2.cpp"
  "SSU2Server::DecodeProxyDatagram (" "void SSU2Server::RetireProxyAttempt ("
  "!IsCurrentProxyRelay (packet.relay) || packet.from != *packet.relay"
  "packet.len > SSU2_MAX_PACKET_SIZE" "bytes[0] || bytes[1] || bytes[2]" "DecodeProxyEndpoint (")
require_runtime_source("tests/CMakeLists.txt" "test-ssu2-socket-lifecycle")
require_runtime_source("tests/test-ssu2-socket-lifecycle.cpp"
  "SSU2SocketTestAccess::CheckRelayGeneration (false);")
require_runtime_source("tests/test-ssu2-socket-lifecycle.cpp"
  "SSU2SocketTestAccess::CheckRelayGeneration (true);")
require_runtime_source("tests/test-ssu2-proxy-lifecycle.cpp"
  "assert (SSU2ProxyTestAccess::AdmissionIsHeld (server));")

# Disposable timers retire by ownership, with real cancellation controls.
require_runtime_source("tests/test-ssu2-proxy-lifecycle.cpp"
  "SSU2ProxyTestAccess::CheckTimerRetirement (server);")
require_runtime_order("libi2pd/SSU2.cpp"
  "void SSU2Server::RetireProxyAttempt (" "void SSU2Server::RevokeProxyAuthority ("
  "attempt->socket.reset ();" "attempt->deadline.reset ();" "attempt->retry.reset ();")
require_runtime_source("libi2pd/SSU2.h"
  "using PacketOwner = std::unique_ptr<Packet>;")
require_runtime_order("libi2pd/SSU2.cpp"
  "void SSU2Server::Receive (" "void SSU2Server::HandleReceivedFrom ("
  "auto handler = MakeReceiveHandler (socket);" "if (!socket.is_open ()) return;"
  "auto buffer = boost::asio::buffer (handler.packet->buf, SSU2_MAX_PACKET_SIZE);"
  "auto & endpoint = handler.packet->from;"
  "socket.async_receive_from (buffer, endpoint, std::move (handler));")
require_runtime_source("tests/test-ssu2-receive-lifecycle.cpp"
  "TestPendingReadWithoutExecutorRestart ();")
require_runtime_source("tests/test-ssu2-receive-lifecycle.cpp"
  "TestPoolBackedObjectOutlivesServer ();")
require_runtime_source("libi2pd/SSU2Session.h"
  "boost::asio::ip::udp::endpoint GetRemoteEndpoint () const")
require_runtime_source("libi2pd/SSU2Session.cpp"
  "return SendDataTo (state.endpoint, payload, payloadSize);")
require_runtime_source("tests/test-ssu2-session-fragment-bounds.cpp"
  "session->SetRemoteEndpoint ((i % 7) ? v4 : v6);")
require_runtime_source("tests/CMakeLists.txt" "test-ssu2-receive-lifecycle")

# Receiving a packet does not retire ownership before fallible batching.
require_runtime_source("libi2pd/SSU2.cpp"
  "owner->HandleReceivedFrom (error, size, std::move (packet), *socket);")
require_runtime_order("libi2pd/SSU2.cpp"
  "void SSU2Server::AppendReceivedPacket (" "void SSU2Server::InsertToReceivedPacketsQueue ("
  "batch.packets.push_back (packet.get ());" "packet.release ();")
require_runtime_order("libi2pd/SSU2.cpp"
  "void SSU2Server::InsertToReceivedPacketsQueue (ReceiveBatch & batch)"
  "void SSU2Server::HandleReceivedPacketsQueue ()"
  "std::lock_guard queueLock (m_ReceivedPacketsQueueMutex);"
  "const size_t admitted = std::min (available, batch.packets.size ());"
  "boost::asio::post (GetService (), [this] () { HandleReceivedPacketsQueue (); });"
  "m_ReceivedPacketsQueue.splice (")
require_runtime_source("tests/test-ssu2-receive-lifecycle.cpp"
  "TestBatchAdmissionExactCapacity ();")
require_runtime_source("tests/test-ssu2-receive-lifecycle.cpp"
  "TestBatchWakeFailureAndRetry ();")
require_runtime_order("libi2pd/Streaming.cpp"
  "void Stream::PushBackReceived (" "size_t Stream::Send ("
  "pending (&pieces, deletePending);"
  "std::unique_ptr<Packet> packet (m_LocalDestination.NewPacket ());"
  "pieces.emplace_back (packet.get ());" "packet.release ();"
  "m_ReceiveQueue.splice (m_ReceiveQueue.begin (), pieces);")
require_runtime_source("tests/test-streaming-sendstate.cpp"
  "TestPushBackReceivedAllocationFailures (f);")
require_runtime_source("tests/test-udp-ack-lifecycle.cpp"
  "assert (originalFailure && reached);")
require_runtime_source("tests/test-udp-ack-lifecycle.cpp"
  "startupCheckpointReached = true;")
require_runtime_source("libi2pd_client/UDPTunnel.h"
  "#if defined(__OpenBSD__)\n\tconst size_t I2P_UDP_SOCKET_BUFFER_SIZE = 2 * 1024 * 1024;")

# Exception provenance and consuming handoffs are independent boundaries.
require_runtime_source("tests/test-streaming-sendstate.cpp"
  "return injected.token == failure;")
require_runtime_source("tests/test-ssu2-receive-lifecycle.cpp"
  "return injected.token == failure;")
require_runtime_order("libi2pd/Streaming.cpp"
  "void Stream::ProcessSavedPackets ()" "void Stream::SavePacket ("
  "m_SavedPackets.erase (it);" "ProcessPacket (packet);")
require_runtime_order("libi2pd/Streaming.cpp"
  "bool Stream::SendPacket (" "void Stream::SendPackets ("
  "std::list<Packet *> prepared { packet.get () };"
  "SendPackets (prepared);" "m_SentPackets.splice (" "packet.release ();")
require_runtime_source("tests/test-streaming-packet-ownership.cpp"
  "assert (weak.expired ());")
require_runtime_source("tests/test-streaming-packet-ownership.cpp"
  "assert (!Access::HasSent (*stream));")
require_runtime_order("libi2pd/ECIESX25519AEADRatchetSession.cpp"
  "bool RatchetTagSet::GetSymmKeyImpl (" "void RatchetTagSet::DeleteSymmKey ("
  "SymmKeyCache pending;" "pending.emplace ("
  "m_ItermediateSymmKeys.reserve (" "m_ItermediateSymmKeys.merge (pending);"
  "memcpy (m_CurrentSymmKeyCK," "m_NextSymmKeyIndex = nextIndex + num;")
require_runtime_source("tests/test-ratchet-key-transaction.cpp"
  "assert (Access::Capture (candidate) == before);")
require_runtime_order("android/app/src/main/cpp/i2pd_android.cpp"
  "auto closeUncommitted =" "bool Read (uint64_t handle"
  "i2p::modern::ScopeExit (" "bridge->close, id);"
  "e.env->ExceptionClear ();" "handles.insert (" "closeUncommitted.dismiss ();")

require_runtime_order("libi2pd_client/TorrentsTunnel.cpp"
  "trackers.emplace_back (TrackerInfo { reqURL," "void TorrentsTunnel::TrackerRequestSent ("
  "auto rollback =" "trackers.pop_back ();"
  "slots.emplace_back (" "rollback.dismiss ();")
require_runtime_order("libi2pd_client/TorrentsTunnel.cpp"
  "bool TorrentsTunnel::AddCommonTrackers (" "void TorrentsTunnel::RegisterTorrentTrackers ("
  "std::lock_guard" "auto trackers = m_Trackers;" "auto slots = m_TrackerSlots;"
  "ResolveTrackerSlotLocked (announce, true, true, trackers, slots)" "if (!slot) return false;"
  "AcquireTrackerSlotReference (slots, *slot);" "m_Trackers.swap (trackers);" "m_TrackerSlots.swap (slots);")
require_runtime_order("libi2pd_client/TorrentsDHT.cpp"
  "PrivateInfoHashSet::Admission PrivateInfoHashSet::Insert ("
  "bool PrivateInfoHashSet::Erase ("
  "m_Order.push_back (infoHash);" "auto rollback ="
  "m_Hashes.insert (infoHash);" "rollback.dismiss ();"
  "if (m_Hashes.size () > MaxHashes)")
require_runtime_order("libi2pd_client/TorrentsDHT.cpp"
  "DHTTokenStore::Admission DHTTokenStore::Issue ("
  "DHTTokenStore::Validation DHTTokenStore::Validate ("
  "m_Order.push_back (entry);" "auto rollback ="
  "m_Tokens.emplace (" "m_ByNode.try_emplace ("
  "admittedNode->second.push_back (last);" "rollback.dismiss ();")
require_runtime_source("tests/test-torrents-admission.cpp"
  "assert (store.m_Order.size () == store.Size ());")

# The SAF guard contract must reject removal of its cleanup authority.
function(has_saf_admission_guard source result)
  set(remaining "${source}")
  foreach(token IN ITEMS "auto closeUncommitted =" "i2p::modern::ScopeExit ("
      "bridge->close, id);" "e.env->ExceptionClear ();"
      "handles.insert (" "closeUncommitted.dismiss ();")
    string(FIND "${remaining}" "${token}" position)
    if(position LESS 0)
      set(${result} FALSE PARENT_SCOPE)
      return()
    endif()
    string(LENGTH "${token}" token_length)
    math(EXPR next "${position} + ${token_length}")
    string(SUBSTRING "${remaining}" ${next} -1 remaining)
  endforeach()
  set(${result} TRUE PARENT_SCOPE)
endfunction()
file(READ "${PROJECT_ROOT}/android/app/src/main/cpp/i2pd_android.cpp" saf_source)
# Inspect each operation independently. A sibling's ownership check
# cannot authorize a stale or foreign process-wide document ID.
function(has_saf_handle_guard prefix result)
  string(FIND "${prefix}" "std::lock_guard guard (lock);" locked)
  string(FIND "${prefix}" "if (!handles.contains (handle)) return false;" checked)
  if(locked LESS 0 OR checked LESS locked OR prefix MATCHES "bridge->|[}]")
    set(${result} FALSE PARENT_SCOPE)
  else()
    set(${result} TRUE PARENT_SCOPE)
  endif()
endfunction()
foreach(operation IN ITEMS Read Write Close)
  string(FIND "${saf_source}" "bool ${operation} (uint64_t handle" start)
  if(start LESS 0)
    message(FATAL_ERROR "Missing SAF payload operation: ${operation}")
  endif()
  string(SUBSTRING "${saf_source}" ${start} -1 tail)
  string(FIND "${tail}" "SafEnv e (bridge->vm);" attach)
  if(attach LESS 0)
    message(FATAL_ERROR "Missing SAF JNI frame: ${operation}")
  endif()
  string(SUBSTRING "${tail}" 0 ${attach} prefix)
  has_saf_handle_guard("${prefix}" guarded)
  if(NOT guarded)
    message(FATAL_ERROR "SAF ${operation} must check ownership under lock before JNI")
  endif()
  string(REPLACE "handles.contains (handle)" "handle" mutated "${prefix}")
  has_saf_handle_guard("${mutated}" accepted)
  if(mutated STREQUAL prefix OR accepted)
    message(FATAL_ERROR "SAF ${operation} ownership mutation failed")
  endif()
endforeach()
has_saf_admission_guard("${saf_source}" saf_guard_present)
if(NOT saf_guard_present)
  message(FATAL_ERROR "SAF admission cleanup guard is absent")
endif()
foreach(token IN ITEMS "auto closeUncommitted =" "bridge->close, id);"
    "e.env->ExceptionClear ();" "closeUncommitted.dismiss ();")
  string(REPLACE "${token}" "removed_admission_guard" mutated "${saf_source}")
  if(mutated STREQUAL saf_source)
    message(FATAL_ERROR "SAF admission negative mutation did not apply")
  endif()
  has_saf_admission_guard("${mutated}" mutation_accepted)
  if(mutation_accepted)
    message(FATAL_ERROR "SAF admission guard-removal mutation was accepted")
  endif()
endforeach()

# The enclosing destination retains packet and per-entry expiry authority.
require_runtime_order("libi2pd/Streaming.cpp"
  "void StreamingDestination::DrainSavedPackets (" "void StreamingDestination::ExpireSavedPackets ("
  "auto batch = std::move (it->second);" "m_SavedPackets.erase (it);"
  "auto packet = std::move (batch->packets.front ());"
  "batch->packets.pop_front ();" "stream.HandleNextPacket (packet.release ());")
require_runtime_order("libi2pd/Streaming.cpp"
  "void StreamingDestination::SaveIncomingPacket (" "void StreamingDestination::DrainSavedPackets ("
  "auto batch = std::make_shared<SavedPacketBatch> ("
  "batch->packets.emplace_back (std::move (packet));"
  "batch->expiry.async_wait (" "expected = std::weak_ptr<SavedPacketBatch> (batch)"
  "m_SavedPackets.emplace (receiveStreamID, std::move (batch));")
require_runtime_source("libi2pd/Streaming.cpp"
  "it == m_SavedPackets.end () || it->second != batch")
require_runtime_source("libi2pd/Streaming.h"
  "std::list<std::unique_ptr<Packet>> packets;")
require_runtime_source("tests/test-streaming-destination-packets.cpp"
  "assert (old.expired ());")
require_runtime_source("tests/test-streaming-destination-packets.cpp"
  "destination.ExpireSavedPackets (id, previous, { });")

require_runtime_order("libi2pd/Garlic.cpp"
  "uint64_t GarlicDestination::AddECIESx25519SessionNextTagImpl ("
  "void GarlicDestination::AddECIESx25519Session ("
  "PrepareNextSessionTag (" "m_ECIESx25519Tags.emplace ("
  "tagset->CommitNextSessionTag (prepared);")
require_runtime_order("libi2pd/Garlic.cpp"
  "void ElGamalAESSession::TagsConfirmedImpl (" "bool ElGamalAESSession::CleanupExpiredTags ("
  "std::list<SessionTag> pending;" "pending.push_back (tag);"
  "m_SessionTags.splice (m_SessionTags.end (), pending);" "m_UnconfirmedTagsMsgs.erase (it);")
require_runtime_source("tests/test-ratchet-tag-publication.cpp"
  "Access::CheckElGamalConfirmation (after);")
require_runtime_order("libi2pd_client/TorrentsTunnel.cpp"
  "void TorrentsTunnel::RegisterTorrentTrackers (" "void TorrentsTunnel::ReleaseTorrentTrackers ("
  "acquired.reserve (MAX_NUM_TRACKERS);" "auto rollback ="
  "AcquireTrackerSlot (*slot);" "acquired.push_back (*slot);"
  "std::vector<size_t> replacement (wanted.begin (), wanted.end ());"
  "previous->second.swap (replacement);" "rollback.dismiss ();")
require_runtime_source("libi2pd_client/TorrentsTunnel.cpp"
  "if (trackersRegistered) ReleaseTorrentTrackers (torrent->GetInfoHash ());")
require_runtime_source("android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafStorage.java"
  "session.remote::revokeTree);")
require_runtime_source("android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafStorage.java"
  "session.remote::closeFile);")
require_runtime_order("android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafStorage.java"
  "public static long open(long root," "public static byte[] read("
  "run(session -> fileId(session, id) != 0, false)" "close(id);" "return id;")
require_runtime_order("android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafAdmission.java"
  "static long publish(" "\n}\n"
  "boolean committed = false;" "committed = publisher.test(capability);"
  "} finally {" "if (!committed)" "release.release(capability);")

require_runtime_order("android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafStorage.java"
  "private static long rootId(" "private static long fileId("
  "TorrentSafAdmission.acquire(" "session.remote.authorizeTree("
  "roots.get(id) != root" "root.remoteId = admitted;" "session.remote::revokeTree);")
require_runtime_order("android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafStorage.java"
  "private static long fileId(" "public static long open("
  "TorrentSafAdmission.acquire(" "session.remote.openFile("
  "files.get(id) != file" "file.remoteId = admitted;" "session.remote::closeFile);")

require_runtime_source("android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafAdmission.java"
  "return publish(operation.acquire(), publisher, release);")

# Registration refusal must complete callers without losing either index.
require_runtime_source("libi2pd/Streaming.cpp" "m_Streams.erase (position);")
require_runtime_source("libi2pd/Streaming.cpp" "it->second == stream")
require_runtime_source("libi2pd/Destination.cpp"
  "catch (const i2p::stream::StreamingDestination::RegistrationError &)")
require_runtime_source("libi2pd_client/SAM.cpp"
  "SendStreamCantReachPeer (\"Stream registration refused\");")
require_runtime_source("tests/CMakeLists.txt" "test-streaming-registration")
require_runtime_source("tests/test-streaming-registration.cpp"
  "assert (failed && admitted && callbacks == 1);")

require_runtime_source("libi2pd_client/TorrentsTunnel.cpp"
  "m_RegistryCheckpointForTesting (RegistryCheckpoint::PeerDialCompletion)")
require_runtime_source("libi2pd_client/TorrentsTunnel.cpp"
  "m_PendingDials.erase (position);")
require_runtime_source("tests/test-torrents-admission.cpp"
  "assert (dialing->m_PendingDials.empty ());")

# The caller owns admission until synchronous dispatch has returned.
require_runtime_order("libi2pd_client/TorrentsTunnel.cpp"
  "void TorrentsTunnel::DispatchPeerDial (" "void TorrentsTunnel::StartPeerDials ("
  "CreatePeerDialCompletion (torrent, peer, origin, &reservation)"
  "if (!complete) return;" "auto rollback ="
  "RetireUnsubmittedDial (reservation);" "RegistryCheckpoint::PeerDialAddress"
  "std::make_shared<i2p::client::Address> (peer)"
  "RegistryCheckpoint::PeerDialDispatch"
  "CreateStream (std::move (complete), std::move (address), TORRENT_PORT)"
  "rollback.dismiss ();")
require_runtime_source("libi2pd_client/TorrentsTunnel.cpp"
  "m_PeerDialGeneration != reservation.generation")
require_runtime_source("tests/test-torrents-admission.cpp"
  "RegistryPoint::PeerDialAddress, RegistryPoint::PeerDialDispatch")

# A timer is authority only after its wait has been registered.
require_runtime_order("libi2pd_client/I2PService.cpp"
  "void I2PService::TriggerReadyCheckTimer (" "void I2PService::HandleReadyCheckTimer ("
  "ReadyCheckpoint::WaitAllocation" "std::make_shared<ReadyWait> ()"
  "ReadyCheckpoint::WaitRegistration" "generation->timer.async_wait ("
  "generation->wait = wait;")
require_runtime_order("libi2pd_client/I2PService.cpp"
  "void I2PService::HandleReadyCheckTimer (" "StreamRequestComplete I2PService::GuardStreamCompletion ("
  "selected.reserve (pending.size ());" "selected.push_back (std::move (*it));"
  "TriggerReadyCheckTimer (generation);" "failed.swap (generation->callbacks);"
  "InvokeReadyCallback (entry.first, result);")
require_runtime_source("tests/test-i2p-service-readiness.cpp" "TestReadinessArmingFailure ();")
require_runtime_source("tests/test-i2p-service-readiness.cpp" "TestReadinessSelectionAndRearmFailure ();")

# Tracker timer setup and outer request dispatch are separate transactions.
require_runtime_order("libi2pd_client/TorrentsTunnel.cpp"
  "bool TorrentsTunnel::AcquireTrackerRequest (" "void TorrentsTunnel::ReleaseTrackerRequest ("
  "m_TrackerRequests.TryAcquire (" "const auto authority ="
  "auto rollback =" "ReleaseTrackerRequest (key, authority);"
  "ScheduleTrackerRequestDeadline (key, authority);" "rollback.dismiss ();")
require_runtime_order("libi2pd_client/TorrentsTunnel.cpp"
  "bool TorrentsTunnel::RequestTracker (" "void TorrentsTunnel::AcquireTrackerSlot ("
  "AcquireTrackerRequest (key, torrent)" "const auto authority ="
  "auto rollback =" "ReleaseTrackerRequest (key, authority);"
  "RegistryCheckpoint::TrackerParameters" "RegistryCheckpoint::TrackerDispatch"
  "CreateStream (" "rollback.dismiss ();")
require_runtime_source("tests/test-torrents-admission.cpp"
  "RegistryPoint::TrackerTimer, RegistryPoint::TrackerWait")
require_runtime_source("tests/test-torrents-admission.cpp"
  "RegistryPoint::TrackerParameters, RegistryPoint::TrackerDispatch")

# A guard in a different JNI entry cannot authorize these operands.
foreach(reload IN ITEMS "sam-reload" "block-reload" "http-reload")
  require_runtime_region("android/app/src/main/cpp/i2pd_android.cpp"
    "JNIEXPORT jstring JNICALL Java_dev_uhden_i2pd_router_I2PD_1JNI_tunnelAdmin ("
    "JNIEXPORT jstring JNICALL Java_dev_uhden_i2pd_router_I2PD_1JNI_startTunnel ("
    "verb.view () == \"${reload}\"")
endforeach()
