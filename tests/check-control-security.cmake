# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: compile-free control, proxy and lifetime security contracts.
#
# This script reads production, Android and test source text in place;
# it never configures, compiles, links, runs a binary or opens a
# socket. Each section pins a load-bearing source shape (lock or
# publication order, a forbidden secret/log operand, an admitted size
# or a required lifetime pattern) that a refactor must preserve.
# Passing proves only that the checked text still matches; behavior,
# timing, sanitizer and platform evidence come from manual CI.
#
# When a checked implementation changes shape, update the contract and
# its negative/mutation check together rather than deleting the guard.
# Some sections include synthetic positive and negative operands to
# keep the matcher itself honest.

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

file(READ "${PROJECT_ROOT}/libi2pd_client/BOB.cpp" bob)
file(READ "${PROJECT_ROOT}/daemon/I2PControl.cpp" control)
file(READ "${PROJECT_ROOT}/daemon/I2PControl.h" control_header)
file(READ "${PROJECT_ROOT}/daemon/I2PControlCredential.h" i2pcontrol_credential)
file(READ "${PROJECT_ROOT}/daemon/I2PControlCertificate.h" i2pcontrol_certificate)
file(READ "${PROJECT_ROOT}/daemon/UnixDaemon.cpp" unix_daemon)

if(bob MATCHES "setkeys[^\n]*operand")
  message(FATAL_ERROR "BOB setkeys must never log or format its secret operand")
endif()
foreach(required IN ITEMS
    "weak_ptr<BOBI2PInboundTunnel>"
    "weak_ptr<BOBI2POutboundTunnel>"
    "weak_ptr<BOBCommandSession>"
    "weakReceiver"
    "weakStreaming"
    "weakSession"
    "m_Stopped"
    "m_AdmissionMutex"
    "m_Receivers")
  string(FIND "${bob}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing BOB lifetime contract: ${required}")
  endif()
endforeach()

if(control MATCHES "New password=")
  message(FATAL_ERROR "I2PControl must not log administrative password values")
endif()
if(control MATCHES "boost::asio::read[ ]*\\(")
  message(FATAL_ERROR "I2PControl request reads must remain asynchronous")
endif()
foreach(required IN ITEMS
    "ArmControlDeadline"
    "transfer_exactly (4)"
    "async_read_until"
    "I2P_CONTROL_MAX_CONNECTIONS"
    "I2P_CONTROL_MAX_TOKENS"
    "WritePEMAtomically"
    "if (i2p::data::RequiresArtifactStorage ())"
    "BootstrapI2PControlCredential"
    "ChangeI2PControlPassword"
    "LoadDelegatedI2PControlCredential"
    "LoadI2PControlCredentialFile"
    "AtomicWritePrivate"
    "m_Connections"
    "refuses a non-loopback listener with the default password")
  string(FIND "${control}${control_header}${i2pcontrol_credential}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing I2PControl security contract: ${required}")
  endif()
endforeach()

# I2PControl TLS leaves are provisioned input and are never replaced.
foreach(required IN ITEMS
    "ResolveI2PControlCertificate"
    "I2PControlCertificateProvisionMessage"
    "I2PControlCertificateParseStatus::InvalidPem"
    "I2PControlCertificateParseStatus::Mismatched"
    "DelegatedReadOnly"
    "InstallI2PControlCertificatePair")
  string(FIND "${i2pcontrol_certificate}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing I2PControl certificate policy contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ResolveI2PControlCertificate"
    "WritePEMAtomically"
    "AtomicCreatePrivate"
    "I2PControlCertificateProvisionMessage"
    "InstallI2PControlCertificatePair"
    "if (i2p::data::RequiresArtifactStorage ())")
  string(FIND "${control}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing I2PControl certificate publication contract: ${required}")
  endif()
endforeach()
set(tls_replacement_pattern "AtomicWritePrivate")
set(tls_replacement_example "i2p::fs::AtomicWritePrivate (crtPath, pem)")
if(NOT tls_replacement_example MATCHES "${tls_replacement_pattern}")
  message(FATAL_ERROR "I2PControl TLS replacement guard missed a synthetic operand")
endif()
if("${control}${i2pcontrol_certificate}" MATCHES "${tls_replacement_pattern}")
  message(FATAL_ERROR "I2PControl TLS leaves must use create-only AtomicCreatePrivate, not AtomicWritePrivate")
endif()
set(certificate_path_log_pattern "LogPathLabel")
set(certificate_path_log_example "LogPrint (eLogError, i2p::fs::LogPathLabel (crtPath))")
if(NOT certificate_path_log_example MATCHES "${certificate_path_log_pattern}")
  message(FATAL_ERROR "I2PControl certificate path-log guard missed a synthetic operand")
endif()
if("${control}${i2pcontrol_certificate}" MATCHES "${certificate_path_log_pattern}")
  message(FATAL_ERROR "I2PControl certificate diagnostics must not use LogPathLabel")
endif()
set(certificate_operand_log_pattern "LogPrint[^;]*(i2pcp_crt|i2pcp_key|crt_path|key_path)")
set(certificate_operand_log_example "LogPrint (eLogError, \"bad path\", crt_path)")
if(NOT certificate_operand_log_example MATCHES "${certificate_operand_log_pattern}")
  message(FATAL_ERROR "I2PControl certificate operand-log guard missed a synthetic operand")
endif()
if("${control}${i2pcontrol_certificate}" MATCHES "${certificate_operand_log_pattern}")
  message(FATAL_ERROR "I2PControl certificate diagnostics must not log path operands")
endif()
string(FIND "${i2pcontrol_certificate}" "if (delegatedStorage) return fail (Status::DelegatedReadOnly);" delegated_position)
if(delegated_position EQUAL -1)
  message(FATAL_ERROR "Delegated I2PControl TLS credentials must remain read-only")
endif()
string(FIND "${control}" "if (i2p::data::RequiresArtifactStorage ())" artifact_position)
if(artifact_position EQUAL -1)
  message(FATAL_ERROR "I2PControl TLS creation must refuse delegated artifact storage")
endif()

foreach(required IN ITEMS
    "const bool canCreate = bothAbsent && !(privsepEnabled && delegatedArtifacts);"
    "const char * permissions = canCreate ? \"rwc\" : \"r\";"
    "if (!path.empty () && !allow (path, permissions)) return abortStart ();"
    "!leafPresent (certificatePath) && !leafPresent (keyPath)")
  string(FIND "${unix_daemon}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing OpenBSD I2PControl unveil contract: ${required}")
  endif()
endforeach()
set(unconditional_tls_rwc_pattern "allow \\((certificatePath|keyPath), \"rwc\"\\)")
set(unconditional_tls_rwc_example "allow (certificatePath, \"rwc\")")
if(NOT unconditional_tls_rwc_example MATCHES "${unconditional_tls_rwc_pattern}")
  message(FATAL_ERROR "OpenBSD I2PControl unveil guard missed a synthetic operand")
endif()
if(unix_daemon MATCHES "${unconditional_tls_rwc_pattern}")
  message(FATAL_ERROR "OpenBSD I2PControl TLS leaves must not be unconditionally unveiled rwc")
endif()

file(READ "${PROJECT_ROOT}/libi2pd/Streaming.cpp" streaming)
file(READ "${PROJECT_ROOT}/libi2pd/Streaming.h" streaming_header)
file(READ "${PROJECT_ROOT}/libi2pd/Destination.cpp" destination)
file(READ "${PROJECT_ROOT}/libi2pd/Destination.h" destination_header)
file(READ "${PROJECT_ROOT}/libi2pd/RouterInfo.h" router_info_header)
file(READ "${PROJECT_ROOT}/libi2pd/SSU2.cpp" ssu2)
file(READ "${PROJECT_ROOT}/libi2pd/SSU2Session.cpp" ssu2_session)
file(READ "${PROJECT_ROOT}/libi2pd/SSU2Session.h" ssu2_session_header)
file(READ "${PROJECT_ROOT}/libi2pd/SSU2OutOfSession.h" ssu2_out_of_session_header)
file(READ "${PROJECT_ROOT}/libi2pd/SSU2OutOfSession.cpp" ssu2_out_of_session)
file(READ "${PROJECT_ROOT}/libi2pd/NTCP2.h" ntcp2_header)
file(READ "${PROJECT_ROOT}/libi2pd/NTCP2.cpp" ntcp2_source)
file(READ "${PROJECT_ROOT}/libi2pd/ECIESX25519AEADRatchetSession.h" ratchet_header)
file(READ "${PROJECT_ROOT}/libi2pd/ECIESX25519AEADRatchetSession.cpp" ratchet_source)
file(READ "${PROJECT_ROOT}/libi2pd/Garlic.h" garlic_header)
file(READ "${PROJECT_ROOT}/libi2pd/Crypto.h" crypto_header)
file(READ "${PROJECT_ROOT}/libi2pd/Crypto.cpp" crypto_source)
file(READ "${PROJECT_ROOT}/libi2pd/Ed25519.cpp" ed25519_source)
file(READ "${PROJECT_ROOT}/libi2pd/PostQuantum.h" pq_header)
file(READ "${PROJECT_ROOT}/libi2pd/PostQuantum.cpp" pq_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/Torrents.h" torrents_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/Torrents.cpp" torrents)
file(READ "${PROJECT_ROOT}/libi2pd/NetDb.cpp" netdb_source)
file(READ "${PROJECT_ROOT}/libi2pd/NetDb.hpp" netdb_header)
file(READ "${PROJECT_ROOT}/libi2pd/I2NPProtocol.h" i2np_header)
file(READ "${PROJECT_ROOT}/libi2pd/Profiling.h" profiling_header)
file(READ "${PROJECT_ROOT}/libi2pd/LeaseSet.cpp" leaseset_source)
file(READ "${PROJECT_ROOT}/libi2pd/Blocklist.h" blocklist_header)
file(READ "${PROJECT_ROOT}/libi2pd/Blocklist.cpp" blocklist_source)
file(READ "${PROJECT_ROOT}/libi2pd/TuiProtocol.h" tui_protocol)
file(READ "${PROJECT_ROOT}/daemon/TuiServerCommon.cpp" tui_server_common)
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsTunnel.h" torrents_tunnel_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsTunnel.cpp" torrents_tunnel)
file(READ "${PROJECT_ROOT}/libi2pd_client/SOCKS.cpp" socks)
file(READ "${PROJECT_ROOT}/libi2pd_client/HTTPProxy.cpp" http_proxy)
file(READ "${PROJECT_ROOT}/libi2pd_client/I2PService.h" service_header)
file(READ "${PROJECT_ROOT}/android/app/src/main/cpp/i2pd_android.cpp" android_jni)

# Streams keep their destination alive and Stop() runs on the
# destination's io_context, so SAM teardown cannot free a
# StreamingDestination under a pending timer/handler (ASan/TSan exercise
# the resulting code paths).
foreach(required IN ITEMS
    "m_LocalDestinationOwner"
    "m_AcceptorMutex"
    "running_in_this_thread ()"
    "StopInternal ("
    "std::weak_ptr<Stream> weak = weak_from_this ()")
  string(FIND "${streaming_header}${streaming}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing streaming lifetime contract: ${required}")
  endif()
endforeach()

# The NACK count is written into a one-byte wire field, but accumulation
# must not wrap before the 256 guard or the saved-packet cap is
# bypassed.
foreach(required IN ITEMS
    "size_t numNacks = 0"
    "if (missing < 0 || missing >= 256)"
    "if (seqn < nextSeqn || seqn - nextSeqn >= 256 - static_cast<int64_t> (numNacks))"
    "return m_LastReceivedSequenceNumber == 0 && m_SequenceNumber == 1 && m_SavedPackets.empty ()"
    "&& m_SentPackets.size () == 1 && !m_SentPackets.front ()->GetSeqn () && m_SentPackets.front ()->IsSYN ();"
    "if (m_IsIncoming && IsInitialSynPending () && m_NumResendAttempts > 0"
    "if (IsInitialSynPending ())"
    "static_cast<uint8_t> (numNacks)")
  string(FIND "${streaming}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Streaming NACK bound contract: ${required}")
  endif()
endforeach()

# SAM creates/removes per-port streaming destinations from its control
# thread.
foreach(required IN ITEMS
    "m_StreamingDestinationsMutex"
    "GetDefaultStreamingDestination")
  string(FIND "${destination_header}${destination}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing streaming-destination registry contract: ${required}")
  endif()
endforeach()

# SSU2 snapshots introducers instead of iterating a vector the netDb
# thread prunes. The header owns the mutex and the snapshot accessor.
foreach(required IN ITEMS
    "GetIntroducers () const"
    "mutable std::mutex mutex"
    "address->ssu->GetIntroducers ()"
    "SSU2_MAX_OUT_OF_SEQUENCE_FRAGMENTS"
    "outOfSequenceBytes")
  string(FIND "${router_info_header}${ssu2}${ssu2_session}${ssu2_session_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing introducer-snapshot contract: ${required}")
  endif()
endforeach()

# A TorrentFile handle is shared by the disk worker and the torrent
# service.
foreach(required IN ITEMS
    "OpenLocked"
    "CloseLocked"
    "Locked (bool create)"
    "std::lock_guard<std::mutex> lock (m_Mutex)")
  string(FIND "${torrents_header}${torrents}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing TorrentFile serialization contract: ${required}")
  endif()
endforeach()

# Peer-wire state changes are gated on the block actually being applied,
# the datagram-tracker default port is applied without rewriting the
# stored URL, and a failed part-file/directory creation publishes a
# filesystem error from the disk worker. BEP 3 cancel must stay a
# queued-request removal with the fork's Fast Extension reject gate
# (upstream replies unconditionally).
foreach(required IN ITEMS
    "bool BlockReceived (const uint8_t * block, size_t len, size_t offset)"
    "if (active == m_OutgoingRequests.end ()) return;"
    "if (expectedEpoch && *expectedEpoch != m_BlockEpoch) return false;"
    "applied = piece.BlockReceived (buf + 8, len, offset, lease.epoch, shared)"
    "if (applied && shared) m_Torrent->CancelSiblingRequests (*this, lease);"
    "eTorrentErrorFilesystem"
    "std::atomic<TorrentError> m_Error"
    "void TorrentComplete ();"
    "current->SetError (eTorrentErrorNoError)"
    "HandleCancelMsg"
    "if (m_IsFast) SendRejectRequestMsg")
  string(FIND "${torrents_header}${torrents}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing torrent peer-wire/storage contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "DATAGRAM_TRACKER_DEFAULT_PORT"
    "reqURL.port ? reqURL.port : DATAGRAM_TRACKER_DEFAULT_PORT"
    "SetError (eTorrentErrorFilesystem)"
    "it->TorrentComplete ();"
    "self->InitTorrentFiles (torrent);"
    "torrent->GetError () != eTorrentErrorNoError")
  string(FIND "${torrents_tunnel_header}${torrents_tunnel}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing torrent tracker/storage contract: ${required}")
  endif()
endforeach()

# The operator blocklist is one immutable snapshot published atomically;
# the runtime ban set is separate, bounded and in-memory only.
# Subscription merges may never re-point an already-known name.
foreach(required IN ITEMS
    "class OperatorBlocklistSnapshot"
    "std::shared_ptr<const OperatorBlocklistSnapshot>"
    "LoadOperatorBlocklist ()"
    "IsOperatorBlockedAddress"
    "IsOperatorBlockedRouter"
    "AddRuntimeRouterBan"
    "RemoveRuntimeRouterBan"
    "GetRuntimeRouterBans"
    "OPERATOR_BLOCKLIST_MAX_RUNTIME_BANS")
  string(FIND "${blocklist_header}${blocklist_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing operator blocklist contract: ${required}")
  endif()
endforeach()
# Address-book merge precedence and subscription administration.
file(READ "${PROJECT_ROOT}/libi2pd_client/AddressBook.h" addressbook_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/AddressBook.cpp" addressbook_source)
foreach(required IN ITEMS
    "GetSubscriptions (size_t max) const"
    "AddSubscription (std::string_view url, std::string & error)"
    "RemoveSubscription (std::string_view url, std::string & error)"
    "GetMergeConflicts () const"
    "IsValidSubscriptionURL")
  string(FIND "${addressbook_header}${addressbook_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing address-book subscription/merge contract: ${required}")
  endif()
endforeach()

# Tracker announces keep whole-torrent progress separate from the
# selection-based local completion state, and honour Java scheduling
# floors.
foreach(required IN ITEMS
    "MIN_TRACKER_ANNOUNCE_INTERVAL"
    "MAX_TRACKER_FAILURE_BACKOFF"
    "struct AnnounceProgress"
    "GetAnnounceProgress () const")
  string(FIND "${torrents_header}${torrents}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing tracker progress/scheduling contract: ${required}")
  endif()
endforeach()

# Administrative verbs stay a closed typed set; no generic option/path
# writer.
foreach(required IN ITEMS
    "ADDRESSBOOK-SUBSCRIPTIONS"
    "BLOCKLIST"
    "NETDB-BAN"
    "NETDB-UNBAN"
    "ADDRESS-SUB-ADD"
    "ADDRESS-SUB-REMOVE"
    "MAX_SUBSCRIPTION_URL_LENGTH")
  string(FIND "${tui_protocol}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing TUI administrative verb contract: ${required}")
  endif()
endforeach()

# SSU2/ NTCP2 transport hardening: pre-authentication block whitelists,
# PeerTest address provenance, ACK-0 completion, admission caps and the
# NTCP2 AEAD-failure drain are load-bearing wire/security contracts.
foreach(required IN ITEMS
    "IsHolePunchPayloadBlockAllowed"
    "eSSU2SessionStateHolePunch"
    "AllowSSU2PeerTestTarget"
    "AllowPeerTestExternalAddressUpdate"
    "SetCharlieEndpoint"
    "IsSSU2AckCoveringPacketZero"
    "IsSSU2RouterInfoFragmentAcceptable"
    "IsSSU2OutOfSessionVersionAccepted"
    "SSU2_MAX_INBOUND_SESSIONS"
    "SSU2_MAX_PEER_TEST_SESSIONS"
    "SSU2_MAX_OUT_OF_SEQUENCE_BYTES"
    "m_AddressMutex")
  string(FIND "${ssu2}${ssu2_session}${ssu2_session_header}${ssu2_out_of_session}${ssu2_out_of_session_header}"
    "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing SSU2 transport hardening contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "NTCP2FailureDrain"
    "NTCP2GetMaxHandshakePadding"
    "NTCP2IsValidHandshakePadding"
    "NTCP2_AEAD_FAILURE_DRAIN_MAX_SIZE"
    "eNTCP2IntraFrameReadTimeout"
    "NTCP2_ROUTER_INFO_MAX_FLOOD_SIZE")
  string(FIND "${ntcp2_header}${ntcp2_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing NTCP2 hardening contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "HasForeignNetId")
  string(FIND "${router_info_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing RouterInfo netId contract: ${required}")
  endif()
endforeach()

# Ratchet split promotion, NSR payload whitelist, tagset-exhaustion
# restart, fail-closed X25519 generation, Ed25519 secret cleansing and
# PQ downgrade resistance are load-bearing cryptographic contracts.
foreach(required IN ITEMS
    "m_PendingReplyTagsets"
    "MarkFirstTagConsumed"
    "ValidateNewSessionReplyPayload"
    "m_SendTagsetExhausted"
    "ECIESX25519_MAX_INBOUND_TAGS"
    "ECIESX25519_MIN_CONSUMED_TAGS_BEFORE_NEXT_KEY = 128"
    "ECIESX25519_PREVIOUS_TAGSET_EXPIRATION_TIMEOUT = 30"
    "m_NextInboundTagset"
    "HandleFirstInboundTag"
    "ExpireAfter")
  string(FIND "${ratchet_header}${ratchet_source}${garlic_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing ratchet security contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "bool GenerateKeys ()"
    "HasPrivateKey"
    "X25519Keys (const X25519Keys &) = delete")
  string(FIND "${crypto_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing X25519 ownership/generation contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "using SecretBN = std::unique_ptr<BIGNUM, decltype (&BN_clear_free)>;"
    "SecretBN r (nullptr, BN_clear_free);"
    "BN_clear_free (alpha)")
  string(FIND "${ed25519_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Ed25519 secret-cleansing contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "bool InitNoiseIKStateMLKEM"
    "bool InitNoiseXKStateMLKEM1")
  string(FIND "${pq_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing fallible ML-KEM initialiser contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ParseLeaseSetEncryptionTypes")
  string(FIND "${destination_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing leaseSetEncType contract: ${required}")
  endif()
endforeach()

# netDb/LeaseSet continuation: garlic origin, flood admission, bounded
# netDb admission, identity-bound persistence, non-creating profile
# selection and MetaLeaseSet canonicalisation are load-bearing security
# contracts.
foreach(required IN ITEMS
    "IsDatabaseLookupDispatchAllowed"
    "IsDatabaseLookupTypeAllowed"
    "CanQueueDatabaseLookup"
    "NeedsNetDbPeer"
    "GetNetDbPeer"
    "directPeer.reset ()"
    "IsAllowedCloveMessageType"
    "fromTunnel")
  string(FIND "${i2np_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing garlic-origin contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "GetDatabaseStoreOrigin"
    "FloodRouterInfoConditional"
    "NETDB_MAX_QUEUED_MESSAGES"
    "NETDB_MAX_ROUTER_INFOS"
    "ClassifyRouterInfoFile"
    "PutIfBelow")
  string(FIND "${netdb_header}${netdb_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing netDb admission/persistence contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "GetRouterProfileIfExists"
    "GetProfileIfExists")
  string(FIND "${profiling_header}${router_info_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing non-creating profile contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "if (expiration != latestEntry)"
    "numRevocations")
  string(FIND "${leaseset_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing MetaLeaseSet canonicalisation contract: ${required}")
  endif()
endforeach()

# SOCKS/HTTP handshakes are bounded and replies are serialized.
foreach(required IN ITEMS
    "m_DeferredAuthInput"
    "SOCKS_HANDSHAKE_TIMEOUT"
    "m_HandshakeTimer.cancel (")
  string(FIND "${socks}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing SOCKS handshake contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "HTTP_PROXY_HEADER_TIMEOUT"
    "m_HeaderTimer.cancel ("
    "ArmHeaderDeadline")
  string(FIND "${http_proxy}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing HTTP handshake contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "GetNumHandlers () const"
    "MAX_ACCEPTED_HANDLERS" "GetNumHandlers () >= MAX_ACCEPTED_HANDLERS")
  string(FIND "${service_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing acceptor admission contract: ${required}")
  endif()
endforeach()

# JNI local-frame failure must not leave a pending exception.
foreach(required IN ITEMS
    "failed = true"
    "env->ExceptionClear (")
  string(FIND "${android_jni}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing JNI local-frame contract: ${required}")
  endif()
endforeach()

# I2PControl Stop must not join its own io_context thread.
foreach(required IN ITEMS
    "running_in_this_thread ()"
    "AcceptLocalControlPeer (newSocket->next_layer ())"
    "m_LocalListener.reset ();"
    "retired.swap (m_Connections->entries);"
    "onServiceThread")
  string(FIND "${control}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing I2PControl peer or lifetime contract: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/libi2pd/FS.cpp" filesystem)
foreach(required IN ITEMS
    "BuildPrivateFileSecurity"
    "GetSecurityDescriptorOwner (descriptor, &owner, &defaulted)"
    "privateWrite && !IsPrivateLeaseInput (file)"
    "SE_DACL_PROTECTED"
    "FILE_FLAG_OPEN_REPARSE_POINT"
    "fchmod (fd, S_IRUSR | S_IWUSR)")
  string(FIND "${filesystem}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing private atomic-file contract: ${required}")
  endif()
endforeach()

# Tunnel build / I2NP / garlic hardening: the record table is planned
# before any write, a reused path passes the same admission rules as
# fresh selection, a transit build request is replay-filtered, the
# dispatcher applies the Java expiration/duplicate window and a clove
# payload is bounded.
file(READ "${PROJECT_ROOT}/libi2pd/Tunnel.cpp" tunnel)
file(READ "${PROJECT_ROOT}/libi2pd/TunnelPool.cpp" tunnel_pool)
file(READ "${PROJECT_ROOT}/libi2pd/TunnelConfig.cpp" tunnel_config)
file(READ "${PROJECT_ROOT}/libi2pd/TunnelBase.h" tunnel_base)
file(READ "${PROJECT_ROOT}/libi2pd/TransitTunnel.cpp" transit_tunnel)
file(READ "${PROJECT_ROOT}/libi2pd/I2NPProtocol.cpp" i2np_protocol)
file(READ "${PROJECT_ROOT}/libi2pd/I2NPProtocol.h" i2np_protocol_header)
file(READ "${PROJECT_ROOT}/libi2pd/Garlic.cpp" garlic)
file(READ "${PROJECT_ROOT}/libi2pd/Destination.h" destination_header_garlic)

foreach(required IN ITEMS
    "PlanTunnelBuildRecords (numHops"
    "num != sentRecords"
    "TUNNEL_MESSAGE_QUEUE_MAX_SIZE")
  string(FIND "${tunnel}${tunnel_base}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing tunnel build record contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "IsRouterUsableForTunnel"
    "CanReuseTunnelPeers"
    "TunnelPeerSelectorHandle::TrySelectPeers")
  string(FIND "${tunnel_pool}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing tunnel pool admission/lifetime contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "IsRecordIndexValid (numRecords)"
    "OPENSSL_cleanse (sharedSecret"
    "memset (record, 0, SHORT_TUNNEL_BUILD_RECORD_SIZE)")
  string(FIND "${tunnel_config}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing fail-closed build record contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "m_BuildReplayFilter.CheckAndStore"
    "IsExactTunnelBuildMessageSize (len, num, true)"
    "TUNNEL_BUILD_REPLY_EXPIRATION_MS")
  string(FIND "${transit_tunnel}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing transit build replay/size contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "IsI2NPDispatchExpired (*msg, now)"
    "g_RouterDuplicateFilter.CheckAndInsert")
  string(FIND "${i2np_protocol}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing I2NP dispatch admission contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "I2NP_DISPATCH_MAX_AGE"
    "I2NPDuplicateFilter"
    "IsAllowedCloveMessageType (uint8_t typeID, bool fromTunnel)")
  string(FIND "${i2np_protocol_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing I2NP dispatch policy declaration: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "IsValidCloveCount (numCloves)"
    "m_CloveReplayFilter.CheckAndInsert"
    "GetThreadLocalHKDFContext")
  string(FIND "${garlic}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing garlic clove/session contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MAX_INCOMING_GARLIC_QUEUE"
    "IsValidDataMessageLength")
  string(FIND "${destination_header_garlic}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing garlic queue/length contract: ${required}")
  endif()
endforeach()

# SAM / I2CP / streaming / datagram client-service hardening: client
# secrets are never logged, the SAM control plane is bounded and an idle
# session socket is left open (Java disables SO_TIMEOUT after HELLO),
# b33 names resolve, the BlindingInfo auth material reaches the
# encrypted-LeaseSet request, the datagram framing is selected per send
# and a rejected SYN is answered.
file(READ "${PROJECT_ROOT}/libi2pd_client/SAM.h" sam_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/SAM.cpp" sam_source)
file(READ "${PROJECT_ROOT}/daemon/I2PControlHandlers.cpp" admin_handlers)
if(admin_handlers MATCHES "remote_endpoint" OR
   NOT admin_handlers MATCHES "socket->GetConnectedPeer" OR
   NOT sam_source MATCHES "newSocket->m_ConnectedPeer = ep" OR
   NOT sam_source MATCHES "socket->m_ConnectedPeer = ep")
  message(FATAL_ERROR "SAM administration must read peer snapshots for both connection directions")
endif()
file(READ "${PROJECT_ROOT}/libi2pd/Streaming.h" streaming_header)
file(READ "${PROJECT_ROOT}/libi2pd/Streaming.cpp" streaming_source)
file(READ "${PROJECT_ROOT}/libi2pd/Datagram.h" datagram_header)
file(READ "${PROJECT_ROOT}/libi2pd/Datagram.cpp" datagram_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/AddressBook.cpp" addressbook_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/I2CP.cpp" i2cp_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/I2CP.h" i2cp_header)
file(READ "${PROJECT_ROOT}/libi2pd/Destination.h" destination_header_leaseset)
file(READ "${PROJECT_ROOT}/libi2pd/Destination.cpp" destination_source_leaseset)

foreach(required IN ITEMS
    "SAM_MAX_CONTROL_CONNECTIONS"
    "SAM_CONTROL_HELLO_TIMEOUT"
    "SAM_CONTROL_PARTIAL_TIMEOUT"
    "SAMStyleListenProtocol"
    "ResolveSAMSessionListenPort"
    "SAM_STREAM_STATUS_ALREADY_ACCEPTING")
  string(FIND "${sam_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing SAM control/session contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "RearmQueuedAccept"
    "ReleaseControlConnection"
    "ArmControlDeadline")
  string(FIND "${sam_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing SAM teardown/admission contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "weak_ptr<i2p::datagram::DatagramDestination> weakDatagram"
    "auto datagram = weakDatagram.lock ()")
  string(FIND "${sam_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing weak SAM datagram callback ownership: ${required}")
  endif()
endforeach()
string(FIND "${sam_source}" "SAM: Bridge bound to TCP endpoint" sam_bound_log)
if(sam_bound_log EQUAL -1)
  message(FATAL_ERROR "Missing SAM actual bound TCP endpoint log")
endif()
# The SESSION CREATE line carries private keys and the HELLO line may
# carry USER/PASSWORD: neither may ever be passed to a log call.
string(REGEX MATCH "LogPrint[^\n]*\"SAM: Session create: \"[^\n]*buf" sam_secret_log "${sam_source}")
if(sam_secret_log)
  message(FATAL_ERROR "SAM logs the SESSION CREATE operand (private keys)")
endif()
string(REGEX MATCH "LogPrint[^\n]*\"SAM: Handshake [^\n]*line" sam_hello_log "${sam_source}")
if(sam_hello_log)
  message(FATAL_ERROR "SAM logs the HELLO line (credentials)")
endif()
string(REGEX MATCH "SAM: Datagram send: \"[^\n]*payload" sam_payload_log "${sam_source}")
if(sam_payload_log)
  message(FATAL_ERROR "SAM logs a datagram payload")
endif()

# Rejected inputs are still untrusted, including the first command token
# and fields whose expected schema is numeric. Inspect multiline sinks.
function(forbid_operand_logs relative operands)
  file(READ "${PROJECT_ROOT}/${relative}" source)
  if(ARGC GREATER 2)
    string(FIND "${source}" "${ARGV2}" first)
    string(FIND "${source}" "${ARGV3}" last)
    if(first LESS 0 OR last LESS first)
      message(FATAL_ERROR "Cannot locate operand-log boundary in ${relative}")
    endif()
    math(EXPR length "${last} - ${first}")
    string(SUBSTRING "${source}" ${first} ${length} source)
  endif()
  string(REGEX MATCHALL "LogPrint[ \t\r\n]*\\([^;]*\\);" sinks "${source}")
  foreach(sink IN LISTS sinks)
    # Length metadata is allowed; it never copies the operand bytes.
    string(REGEX REPLACE
      "(msg|buf|line|word|name|destination|header)\\.(size|length)[ \t]*\\([ \t]*\\)"
      "safe_numeric_length" inspected "${sink}")
    if(inspected MATCHES ",[ \t\r\n]*(${operands})([^A-Za-z0-9_]|$)")
      message(FATAL_ERROR "Untrusted operand reaches a log in ${relative}")
    endif()
  endforeach()
endfunction()
forbid_operand_logs("libi2pd_client/I2PService.cpp" "dest")
forbid_operand_logs("libi2pd_client/SAM.cpp"
  "buf|line|word|name|msg|destination|header|params|options")
forbid_operand_logs("libi2pd_client/BOB.cpp"
  "command|operand|m_Nickname|receiver->buffer")
forbid_operand_logs("libi2pd_client/TorrentsRPC.cpp" "method")
forbid_operand_logs("libi2pd_client/TorrentsDHT.cpp" "query")
forbid_operand_logs("libi2pd_client/TorrentsTunnel.cpp" "error"
  "void TorrentsTunnel::HandleErrorResponse"
  "void TorrentsTunnel::ConnectToDatagramTracker")
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsTunnel.cpp" tracker_source)
string(FIND "${tracker_source}" "if (auto current = torrent.lock ())" retained_tracker)
if(retained_tracker EQUAL -1)
  message(FATAL_ERROR "Tracker error dispatch must retain its weak announce owner")
endif()

foreach(required IN ITEMS
    "MAX_RECENTLY_CLOSED_STREAMS"
    "AcceptorToken"
    "RemoveAcceptor"
    "SyncAcceptState")
  string(FIND "${streaming_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing streaming accept/replay contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "RememberRecentlyClosed"
    "RejectSynWithReset"
    "SendResetOnce")
  string(FIND "${streaming_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing streaming rejection contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "eDatagramDefault"
    "IsTypedDatagramProtocol"
    "SetReceiver (const Receiver & receiver, uint16_t port = 0, uint8_t protocol = 0)")
  string(FIND "${datagram_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing datagram dispatch contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MakeReceiverKey"
    "ResolveDatagramVersion")
  string(FIND "${datagram_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing datagram protocol/version contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    ".b33.i2p"
    "B33_LABEL_MAX_LENGTH")
  string(FIND "${addressbook_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing b33 resolution contract: ${required}")
  endif()
endforeach()

# Timer receiver names and arbitrary operands are checked globally.
include("${PROJECT_ROOT}/tests/check-timer-cancellation.cmake")
foreach(required IN ITEMS
    "GetI2CPBlindingAuthSecret"
    "GetI2CPHostReplyResultForAuth"
    "RequestDestinationWithEncryptedLeaseSet"
    "destination->PrepareBlindedLookup (blinded)"
    "lookup, complete")
  string(FIND "${i2cp_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing I2CP blinding-info contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "I2CP_MAX_CONNECTIONS_LIMIT"
    "eI2CPHostReplyDecryptionFailure"
    "FindI2CPBlindingInfoByBlindedKey")
  string(FIND "${i2cp_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing I2CP admission/HostReply contract: ${required}")
  endif()
endforeach()

# The encrypted-LeaseSet request must carry the per-destination
# client-auth material instead of silently falling back to an
# unauthenticated lookup.
foreach(required IN ITEMS
    "RequestDestinationWithEncryptedLeaseSet"
    "authSecret")
  string(FIND "${destination_header_leaseset}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing encrypted-LeaseSet auth declaration: ${required}")
  endif()
endforeach()
string(FIND "${destination_source_leaseset}" "request->authSecret" auth_secret_use)
if(auth_secret_use EQUAL -1)
  message(FATAL_ERROR "Encrypted-LeaseSet decryption ignores the BlindingInfo auth material")
endif()

# Application-facing services: proxy output must never reflect a hostile
# Host or a configured outproxy credential, only http(s) is proxied,
# responses are sanitized, the I2PControl local socket is private, NTP
# replies are validated and agreed, reseed is cancellable and never
# deletes peers from a bundle, the address book writes atomically, and
# the new administrative verbs stay typed.
file(READ "${PROJECT_ROOT}/libi2pd_client/HTTPProxy.h" http_proxy_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/HTTPProxy.cpp" http_proxy_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/SOCKS.h" socks_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/I2PTunnelAccessFilter.h" access_filter_header)
file(READ "${PROJECT_ROOT}/libi2pd/Streaming.h" streaming_admission_header)
file(READ "${PROJECT_ROOT}/libi2pd/Reseed.h" reseed_header)
file(READ "${PROJECT_ROOT}/libi2pd/Reseed.cpp" reseed_source)
file(READ "${PROJECT_ROOT}/libi2pd/NetDb.hpp" netdb_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/AddressBook.h" addressbook_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/AddressBook.cpp" addressbook_source2)
file(READ "${PROJECT_ROOT}/daemon/I2PControl.h" i2pcontrol_header)
file(READ "${PROJECT_ROOT}/daemon/I2PControlHandlers.h" i2pcontrol_handlers_header)
file(READ "${PROJECT_ROOT}/daemon/UPnP.h" upnp_header)
file(READ "${PROJECT_ROOT}/libi2pd/Timestamp.cpp" timestamp_source)
file(READ "${PROJECT_ROOT}/libi2pd/TuiProtocol.h" tui_protocol_header)

foreach(required IN ITEMS
    "EscapeHTML"
    "ClassifyRequestTarget"
    "StripHopByHopHeaders"
    "ProxyDigestAuth"
    "HTTP_PROXY_UPSTREAM_TIMEOUT")
  string(FIND "${http_proxy_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing proxy hardening contract: ${required}")
  endif()
endforeach()
string(FIND "${http_proxy_source}" "req.AddHeader (\"Connection\"" connection_header_position)
if(connection_header_position EQUAL -1)
  message(FATAL_ERROR "Missing proxy Connection header contract")
endif()
string(REGEX MATCH "m_ProxyURL[^\n]*to_string[^\n]*(page|response|WriteResponse)" http_proxy_url_leak "${http_proxy_source}")
if(http_proxy_url_leak)
  message(FATAL_ERROR "HTTP proxy echoes its configured outproxy URL to a client")
endif()

foreach(required IN ITEMS
    "SocksResolveCache"
    "SOCKS5UdpAssociateReply"
    "SocksFakeIPv4Address")
  string(FIND "${socks_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing SOCKS resolve/reply contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "FilterDefinition"
    "TunnelAccessFilter"
    "ParseFilterTarget")
  string(FIND "${access_filter_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing server-tunnel access filter contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "StreamAdmission"
    "AdmissionPredicate"
    "SetAdmissionPredicate")
  string(FIND "${streaming_admission_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing streaming pre-accept admission contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "ReseedState"
    "ReseedPhase"
    "RedactReseedProxyForLog")
  string(FIND "${reseed_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing reseed state/redaction contract: ${required}")
  endif()
endforeach()
string(FIND "${reseed_source}" "ResetRemoteRouterInfos" reseed_reset)
if(NOT reseed_reset EQUAL -1)
  message(FATAL_ERROR "Reseed still deletes remote RouterInfos from a downloaded bundle")
endif()
foreach(required IN ITEMS
    "RequestReseed"
    "GetReseedState")
  string(FIND "${netdb_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing non-blocking reseed contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "AddressAddResult"
    "AddAddressChecked"
    "NegativeAddressCache")
  string(FIND "${addressbook_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing address-book contract: ${required}")
  endif()
endforeach()
string(REGEX MATCH "std::ofstream[^:]" addressbook_ofstream "${addressbook_source2}")
if(addressbook_ofstream)
  message(FATAL_ERROR "Address book still writes through a non-atomic ofstream")
endif()
foreach(required IN ITEMS "i2p::data::WriteArtifact (" "StorageArtifact::AddressIdentity"
    "StorageArtifact::AddressBookState" "StorageArtifact::AddressEtag"
    "StorageArtifact::Subscriptions" "i2p::data::RemoveArtifact ("
    "if (!m_HostsFile.empty () && DelegatedStorage ())")
  string(FIND "${addressbook_source2}" "${required}" addressbook_atomic)
  if(addressbook_atomic EQUAL -1)
    message(FATAL_ERROR "Missing address book atomic delegation: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "RestrictSocketPath"
    "IsSameUserPeer"
    "HAS_PEER_CREDENTIALS")
  string(FIND "${i2pcontrol_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing I2PControl local-socket contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "AppendQuoted"
    "I2P_CONTROL_ERROR_INVALID_PASSWORD")
  string(FIND "${i2pcontrol_handlers_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing I2PControl JSON/error contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "FormatUPnPLeaseDuration"
    "IsSameHostIGD")
  string(FIND "${upnp_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing UPnP mapping contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "NTP_MAX_ROOT_FIXED_ABS"
    "NTPOffsetAgreement")
  string(FIND "${timestamp_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing NTP reply validation contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "AdminTunnelStart"
    "AdminAddressReplace"
    "TUNNEL-START")
  string(FIND "${tui_protocol_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing typed administrative verb: ${required}")
  endif()
endforeach()

# Privilege-separation invariants: a worker role is bound to a
# spawn-time identity, the data-storage worker owns hash-named artifacts
# with no network capability, the core never falls back to a local write
# when delegation is enabled, and the capability matrix forbids a role
# with both external network and persistent-write authority.
file(READ "${PROJECT_ROOT}/privsep/Capabilities.h" privsep_capabilities)
file(READ "${PROJECT_ROOT}/privsep/Worker.cpp" privsep_worker_source)
file(READ "${PROJECT_ROOT}/privsep/RunWorker.cpp" privsep_runworker_source)
file(READ "${PROJECT_ROOT}/privsep/DataStorage.h" datastorage_header)
file(READ "${PROJECT_ROOT}/privsep/DataStorage.cpp" datastorage_source)
file(READ "${PROJECT_ROOT}/libi2pd/PersistentStorage.h" persistent_storage_header)
file(READ "${PROJECT_ROOT}/libi2pd/PersistentStorage.cpp" persistent_storage_source)
file(READ "${PROJECT_ROOT}/privsep/LogWorker.cpp" privsep_log_source)
file(READ "${PROJECT_ROOT}/privsep/LogWorker.h" privsep_log_header)
file(READ "${PROJECT_ROOT}/privsep/Supervisor.h" privsep_supervisor_header)

foreach(required IN ITEMS
    "ExternalNetwork"
    "PersistentWrite"
    "IsRoleCapabilitySafe"
    "ValidateCapabilityMatrix"
    "CORE_TARGET_CAPABILITIES"
    "CORE_LEGACY_CAPABILITIES")
  string(FIND "${privsep_capabilities}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing capability contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "CreateWorkerHello"
    "ReadWorkerHello"
    "InstallWorkerHelloFd")
  string(FIND "${privsep_worker_source}${privsep_runworker_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing spawn-bound worker identity contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "IsCanonicalArtifactName"
    "AcceptsArtifactTarget"
    "DataStorageClient")
  string(FIND "${datastorage_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing data-storage contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "StorageClientRestart"
    "IsCurrentDataStorageReply"
    "ArtifactRelativePath")
  string(FIND "${datastorage_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing data-storage worker contract: ${required}")
  endif()
endforeach()
# The storage worker must never gain external-network capability.
string(REGEX MATCH "AF_INET|SOCK_STREAM|::connect[ \t\r\n]*\\(" datastorage_network "${datastorage_source}")
if(datastorage_network)
  message(FATAL_ERROR "Data-storage worker references an external-network primitive")
endif()

foreach(required IN ITEMS
    "StorageArtifact"
    "WriteArtifact"
    "RemoveArtifact"
    "IsDirectArtifactFallbackAllowed"
    "AreArtifactWritesDelegated")
  string(FIND "${persistent_storage_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing artifact delegation contract: ${required}")
  endif()
endforeach()
string(REGEX MATCH "installed[^\n]*fallback|fallback[^\n]*installed" persistent_storage_fallback "${persistent_storage_source}")
if(persistent_storage_fallback)
  message(FATAL_ERROR "Artifact storage still falls back to a local write after a worker failure")
endif()

foreach(required IN ITEMS
    "RedactLogSecrets"
    "SanitizeLogText"
    "isolated log worker requires syslog or a file path")
  string(FIND "${privsep_log_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing log hardening contract: ${required}")
  endif()
endforeach()
# Worker standard descriptors are pinned to /dev/null; a stdout log sink
# would silently discard every record.
string(REGEX MATCH "std::cout" log_worker_stdout "${privsep_log_source}")
if(log_worker_stdout)
  message(FATAL_ERROR "Isolated log worker must not use a stdout sink")
endif()
foreach(required IN ITEMS
    "MAX_LOG_SINK_BYTES"
    "FitsLogSinkBudget")
  string(FIND "${privsep_log_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing log sink bound contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "SupervisorStatus"
    "LogWorkerRestartBudget"
    "ClassifySupervisorReply")
  string(FIND "${privsep_supervisor_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing supervisor lifecycle contract: ${required}")
  endif()
endforeach()

# IPC consolidation: one message registry is the only
# role/limit/version/ descriptor authority, a serving endpoint answers
# attributable frame faults instead of dropping the connection, the
# descriptor policy is enforced, and a worker cannot be killed by an
# idle Windows pipe.
file(READ "${PROJECT_ROOT}/privsep/Protocol.h" protocol_header)
file(READ "${PROJECT_ROOT}/privsep/Channel.h" channel_header)
file(READ "${PROJECT_ROOT}/privsep/Channel.cpp" channel_source)
file(READ "${PROJECT_ROOT}/privsep/WindowsIpc.cpp" windows_ipc_source)
file(READ "${PROJECT_ROOT}/privsep/LogWorker.cpp" log_worker_source)

foreach(required IN ITEMS
    "struct MessageSpec"
    "kMessageSpecs"
    "ValidateMessageRegistry"
    "AllowsOperation"
    "DescriptorPolicyFor"
    "DescriptorPresenceAllowed"
    "IsRequestType"
    "IsReplyType"
    "InspectFrame"
    "IsRecoverableFrameFault"
    "EncodeCancel"
    "DecodeCancel")
  string(FIND "${protocol_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing IPC registry contract: ${required}")
  endif()
endforeach()

# The hand-written role switch must not return.
string(REGEX MATCH "switch \\(role\\)[^}]*case EndpointRole::Supervisor" legacy_allowlist "${protocol_header}")
if(legacy_allowlist)
  message(FATAL_ERROR "The per-role allowlist is duplicated instead of derived from the registry")
endif()

foreach(required IN ITEMS
    "EnforcementPolicy"
    "MAX_PROTOCOL_VIOLATIONS"
    "RejectFrame")
  string(FIND "${channel_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing endpoint enforcement contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ValidateRegistryDescriptor"
    "IsRecoverableFrameFault"
    "InspectFrame")
  string(FIND "${channel_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing channel enforcement implementation: ${required}")
  endif()
endforeach()

# An idle receive timeout must not close the Windows pipe.
string(REGEX MATCH "ERROR_TIMEOUT\\)[^;]*Close \\(\\)" windows_timeout_close "${windows_ipc_source}")
if(windows_timeout_close)
  message(FATAL_ERROR "Windows receive closes the pipe on a receive timeout")
endif()
foreach(required IN ITEMS
    "IsRecoverableFrameFault"
    "MAX_WINDOWS_PROTOCOL_VIOLATIONS"
    "AllowsOperation (EndpointRole::Log" )
  string(FIND "${windows_ipc_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Windows IPC parity contract: ${required}")
  endif()
endforeach()

# A pre-opened log descriptor must be bound to the configured path.
foreach(required IN ITEMS
    "ValidateLogDescriptorIdentity"
    "duplicate log configuration"
    "SetEnforcementPolicy")
  string(FIND "${log_worker_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing log capability contract: ${required}")
  endif()
endforeach()

# OpenBSD supervised start: credentials, pre-opened descriptors, the
# frozen executable, startup/runtime pledge consistency and the
# credential gate.
file(READ "${PROJECT_ROOT}/privsep/Credentials.h" credentials_header)
file(READ "${PROJECT_ROOT}/privsep/Credentials.cpp" credentials_source)
file(READ "${PROJECT_ROOT}/privsep/Worker.cpp" worker_source)
file(READ "${PROJECT_ROOT}/privsep/OpenBSDSandbox.cpp" openbsd_sandbox_source)
file(READ "${PROJECT_ROOT}/privsep/OpenBSDSandbox.h" openbsd_sandbox_header)
file(READ "${PROJECT_ROOT}/privsep/Supervisor.cpp" supervisor_source)
file(READ "${PROJECT_ROOT}/daemon/Daemon.cpp" daemon_source)
file(READ "${PROJECT_ROOT}/daemon/UnixDaemon.cpp" unixdaemon_source)

foreach(required IN ITEMS
    "ResolveWorkerCredentials"
    "DropWorkerCredentialsInChild"
    "WorkerUid"
    "IsAllowedParentUid")
  string(FIND "${credentials_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing worker credential contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "setgroups (0, nullptr)"
    "setgid"
    "setuid"
    "getgroups (0, nullptr)")
  string(FIND "${credentials_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing credential-drop verification: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "SetExecutablePath"
    "PinStandardDescriptors"
    "WORKER_HELLO_SIZE"
    "DropWorkerCredentialsInChild")
  string(FIND "${worker_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing supervised spawn contract: ${required}")
  endif()
endforeach()
# The executable must never be resolved through PATH again.
string(REGEX MATCH "getenv[^\\n]*PATH|/proc/self/exe" worker_path_lookup "${worker_source}")
if(worker_path_lookup)
  message(FATAL_ERROR "Worker executable resolution still trusts PATH or /proc")
endif()

foreach(required IN ITEMS
    "OPENBSD_PLEDGE_EXECPROMISES"
    "IsPledgePromiseSubset"
    "ParseOpenBSDPledgeFile"
    "OpenBSDPledgePhase"
    "OpenBSDRequiredRuntimePromises"
    "ValidateOpenBSDRuntimePromises"
    "runtime pledge selection is missing required promise"
    "pledge policy file selects no promises"
    "log worker requires syslog or a log file path")
  string(FIND "${openbsd_sandbox_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing OpenBSD pledge-window contract: ${required}")
  endif()
endforeach()
# No execpromises string may ever be supplied. No policy names "exec",
# so a pledged process cannot reach a new image; the only accepted second
# argument is the compile-time null constant declared in the header.
string(REGEX MATCH "pledge \\([^,]+,[ \t\r\n]*\"" openbsd_execpromises "${openbsd_sandbox_source}")
if(openbsd_execpromises)
  message(FATAL_ERROR "A pledge call passes an execpromises literal")
endif()
string(FIND "${openbsd_sandbox_header}" "OPENBSD_PLEDGE_EXECPROMISES = nullptr" openbsd_execpromises_null)
if(openbsd_execpromises_null EQUAL -1)
  message(FATAL_ERROR "The execpromises constant is no longer a null pointer")
endif()

foreach(required IN ITEMS
    "ForbidProcessCreation"
    "reserveWorker"
    "IsAllowedParentUid")
  string(FIND "${supervisor_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing supervisor start contract: ${required}")
  endif()
endforeach()

string(FIND "${daemon_source}" "if (!PreparePrivsepIdentity (workerIdentity))" admission)
string(FIND "${daemon_source}" "if (!directoryLock->Acquire ())" locked)
string(FIND "${daemon_source}" "if (!i2p::fs::Init ())" initialized)
string(FIND "${daemon_source}" "i2p::privsep::SetWorkerCredentials (workerIdentity)" published)
if(admission LESS 0 OR NOT admission LESS locked OR NOT locked LESS initialized OR NOT initialized LESS published)
  message(FATAL_ERROR "Admit roles before filesystem changes and publish credentials only after ownership")
endif()

foreach(required IN ITEMS
    "PreparePrivsepIdentity"
    "ResolveWorkerCredentials"
    "worker isolation requires an unprivileged identity")
  string(FIND "${daemon_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing credential/root gate: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ForbidProcessCreation ()"
    "IsPledgePromiseSubset"
    "ValidateOpenBSDRuntimePromises"
    "openbsd.pledge_file:")
  string(FIND "${unixdaemon_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing runtime pledge gate: ${required}")
  endif()
endforeach()
if(unixdaemon_source MATCHES "promises\\.push_back \\(promise\\)")
  message(FATAL_ERROR "openbsd.pledge_file must narrow the runtime set, not append to the baseline")
endif()
foreach(required IN ITEMS
    "Daemon: privsep.log requires log = file or log = syslog"
    "i2p::privsep::IsProcessCreationForbidden ()"
    "d->privsepCanRestart = !(openbsdPledge || openbsdUnveil);")
  string(FIND "${daemon_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing daemon sandbox/logging contract: ${required}")
  endif()
endforeach()

# Linux backend hardening: explicit per-frame peer expectation
# (SO_PEERCRED is stale after a credential drop), capability teardown
# while still privileged, seccomp connection/exec/process denial,
# Landlock EXECUTE handling, early pre-config lockdown and role/root
# pairing.
file(READ "${PROJECT_ROOT}/privsep/Channel.h" channel_header_linux)
file(READ "${PROJECT_ROOT}/privsep/Channel.cpp" channel_source_linux)
file(READ "${PROJECT_ROOT}/privsep/Worker.cpp" worker_source_linux)
file(READ "${PROJECT_ROOT}/privsep/LinuxSandbox.cpp" linux_sandbox_source)
file(READ "${PROJECT_ROOT}/privsep/LinuxSandbox.h" linux_sandbox_header)

foreach(required IN ITEMS
    "PeerExpectation"
    "ExpectPeer"
    "MatchesPeerExpectation"
    "allowRoot")
  string(FIND "${channel_header_linux}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Linux peer-expectation contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MatchesPeerExpectation"
    "SCM_CREDENTIALS do not match the expected peer"
    "adopted channel has a pending record")
  string(FIND "${channel_source_linux}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Linux channel hardening: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "PrepareCapabilitiesBeforeCredentialDrop"
    "ClearCapabilitiesAfterCredentialDrop"
    "WorkerRoleTakesInheritedRoot"
    "frozenStatus.st_ino"
    "SYS_unshare")
  string(FIND "${worker_source_linux}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Linux spawn hardening: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "PrepareCapabilitiesBeforeCredentialDrop"
    "ClearCapabilitiesAfterCredentialDrop"
    "ApplyLinuxIpcLockdown"
    "VerifyWorkerPrivileges")
  string(FIND "${linux_sandbox_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Linux sandbox helper: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "LANDLOCK_ACCESS_FS_EXECUTE"
    "SYS_connect"
    "SYS_bind"
    "SYS_execve"
    "SYS_clone"
    "restrictFilesystemReads = true"
    "g_SeccompInstalled")
  string(FIND "${linux_sandbox_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Linux confinement contract: ${required}")
  endif()
endforeach()

# Storage must install the socket boundary before parsing its
# configuration.
file(READ "${PROJECT_ROOT}/privsep/DataStorage.cpp" datastorage_source_linux)
string(FIND "${datastorage_source_linux}" "ApplyLinuxIpcLockdown (GetLinuxSandboxProfile (WorkerClass::Storage))" datastorage_early)
if(datastorage_early EQUAL -1)
  message(FATAL_ERROR "Data storage parses the configure frame before the Linux socket lockdown")
endif()

# Windows backend: the shared WorkerHello spawn proof, accept-time
# identity binding, AppContainer role authority, per-role IPC, Job
# Object/supervisor lifecycle, service drain and the no-raw-ALPC rule.
file(READ "${PROJECT_ROOT}/privsep/WindowsIpc.cpp" windows_ipc_source)
file(READ "${PROJECT_ROOT}/privsep/WindowsIpc.h" windows_ipc_header)
file(READ "${PROJECT_ROOT}/privsep/WindowsIsolation.h" windows_isolation_header)
file(READ "${PROJECT_ROOT}/privsep/WindowsSupervisor.h" windows_supervisor_header)
file(READ "${PROJECT_ROOT}/Win32/Win32Service.cpp" windows_service_source)

foreach(required IN ITEMS
    "WorkerHello"
    "ReceiveWorkerHelloClaim"
    "ImpersonateNamedPipeClient"
    "OpenThreadToken (GetCurrentThread (), TOKEN_QUERY, TRUE, &token)"
    "ERROR_ACCESS_DENIED) output = openNull (GENERIC_READ)"
    "InheritedWorkerStandardHandlesAreSafeSink"
    "if (GetConsoleMode (handle, &mode)) return false;"
    "SetSecurityInfo ("
    "LABEL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, sacl)"
    "SetSecurityInfo(pipe low label):"
    "HasLowIntegrityMandatoryLabel (readSacl)"
    "pipe low-integrity label readback failed"
    "privileges.erase (std::remove_if"
    "AdjustTokenPrivileges(SeChangeNotifyPrivilege)"
    "worker token SeChangeNotifyPrivilege is not enabled"
    "TokenIsAppContainer"
    "PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES"
    "DuplicateHandle"
    "WindowsRouterStorage::Serve"
    "MessageType::WindowsRouterWrite"
    "TerminateJobObject"
    "IsAbsoluteWindowsExecutablePath"
    "WindowsWorkerRoleHasBackend"
    "lowPrivilegeAppContainer != container->LowPrivilege ()")
  string(FIND "${windows_ipc_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Windows IPC hardening: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/privsep/WindowsIsolation.cpp" windows_isolation_source)
foreach(required IN ITEMS
    "AppContainer grant path is a reparse point"
    "FILE_ATTRIBUTE_REPARSE_POINT")
  string(FIND "${windows_isolation_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Windows isolation hardening: ${required}")
  endif()
endforeach()
string(FIND "${windows_ipc_source}" "GrantAppContainerPath" broad_grant)
if(NOT broad_grant EQUAL -1)
  message(FATAL_ERROR "Windows worker spawn must not grant an AppContainer the entire data directory")
endif()
foreach(required IN ITEMS
    "SetRole"
    "SpawnWindowsWorker"
    "AcceptBound"
    "WindowsAppContainer")
  string(FIND "${windows_ipc_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Windows channel/identity contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "GetWindowsRoleIsolation"
    "CreateWindowsAppContainer"
    "GrantAppContainerPath"
    "WindowsAppContainer")
  string(FIND "${windows_isolation_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Windows isolation contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "WindowsWorkerSupervisor"
    "LogWorkerRestartBudget"
    "SupervisorStatus")
  string(FIND "${windows_supervisor_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Windows supervisor contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "WINDOWS_SERVICE_STOP_WAIT_HINT_MS"
    "Daemon.stop")
  string(FIND "${windows_service_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Windows service drain contract: ${required}")
  endif()
endforeach()
# No undocumented ALPC/ntdll port API may enter the internal IPC.
string(REGEX MATCH "NtCreatePort|NtConnectPort|NtRequestWaitReplyPort|RtlCreateBoundaryDescriptor|RPC Control"
	windows_alpc "${windows_ipc_source}${windows_ipc_header}")
if(windows_alpc)
  message(FATAL_ERROR "Windows IPC references a raw ALPC/ntdll port API")
endif()

# Android daemon lifecycle/process-role hardening: exactly one
# irreversible process-role claim per process, a lock-free
# start-cancellation token that a start observes while it owns the
# native guard, a NewString boundary that never receives a null jchar
# pointer, cleared JNI exceptions on the string/array failure paths, and
# SAF destructors that never attach a thread or push a local frame.
file(READ "${PROJECT_ROOT}/android/app/src/main/cpp/DaemonAndroid.h" android_daemon_header)
file(READ "${PROJECT_ROOT}/android/app/src/main/cpp/DaemonAndroid.cpp" android_daemon_source)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/DaemonWrapper.java" android_daemon_wrapper)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/I2PD_JNI.java" android_jni_java)

foreach(required IN ITEMS
    "enum class ProcessRole : int"
    "ClaimProcessRole (ProcessRole role) noexcept"
    "PROCESS_ROLE_CONFLICT = \"process-role-conflict\""
    "START_CANCELED_RESULT = \"start-canceled\""
    "void RequestStartCancel () noexcept;")
  string(FIND "${android_daemon_header}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Android process-role/cancel contract: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "std::atomic<bool> startCancelRequested { false }"
    "startCancelRequested.store (false, std::memory_order_release)"
    "IsStartCancelRequested ()"
    "START_CANCELED_RESULT")
  string(FIND "${android_daemon_source}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing native start-cancellation contract: ${required}")
  endif()
endforeach()

# The daemon start must require the router role, the SAF bridge
# installation must require it as well, and the broker sandbox must
# claim the broker role before installing anything. A conflict never
# starts a router.
string(REGEX MATCH
  "Java_dev_uhden_i2pd_router_I2PD_1JNI_startDaemon[^}]*HasProcessRole \\(i2p::android::ProcessRole::Router\\)[^}]*i2p::android::start \\(\\)"
  android_start_role "${android_jni}")
if(android_start_role STREQUAL "")
  message(FATAL_ERROR "startDaemon does not require the router process role before starting")
endif()
string(REGEX MATCH
  "Java_dev_uhden_i2pd_router_I2PD_1JNI_installSafStorageBridge[^}]*HasProcessRole \\(i2p::android::ProcessRole::Router\\)"
  android_bridge_role "${android_jni}")
if(android_bridge_role STREQUAL "")
  message(FATAL_ERROR "SAF bridge installation does not require the router process role")
endif()
string(REGEX MATCH
  "Java_dev_uhden_i2pd_router_I2PD_1JNI_restrictSafStorageProcess[^}]*ClaimProcessRole \\(i2p::android::ProcessRole::StorageBroker\\)"
  android_broker_role "${android_jni}")
if(android_broker_role STREQUAL "")
  message(FATAL_ERROR "restrictSafStorageProcess does not claim the storage-broker role")
endif()
string(FIND "${android_jni}" "i2p::android::CurrentProcessRole () != i2p::android::ProcessRole::Router"
  android_saf_role_gate)
if(android_saf_role_gate EQUAL -1)
  message(FATAL_ERROR "SAF document callbacks are not gated on the router process role")
endif()

# A zero-length NewString must never receive a null jchar pointer.
string(REGEX MATCH "NewString \\([^)]*nullptr" android_null_newstring "${android_jni}")
if(NOT android_null_newstring STREQUAL "")
  message(FATAL_ERROR "NewString receives a null-capable jchar pointer")
endif()
string(FIND "${android_jni}" "utf16.empty () ? &kEmptyUtf16 : utf16.data ()" android_empty_utf16)
if(android_empty_utf16 EQUAL -1)
  message(FATAL_ERROR "The empty UTF-16 NewString case lost its stable element")
endif()
# The VM-owned UTF-16 buffer is released through an RAII owner on every
# path, and a GetStringChars failure clears the pending exception before
# returning.
string(FIND "${android_jni}" "ScopedJStringChars chars (env, text);" android_string_raii)
if(android_string_raii EQUAL -1)
  message(FATAL_ERROR "Utf8FromJavaString does not use the RAII UTF-16 owner")
endif()
string(REGEX MATCH "if \\(!chars\\)[^{]*\\{[^}]*ExceptionClear" android_string_clear
  "${android_jni}")
if(android_string_clear STREQUAL "")
  message(FATAL_ERROR "Utf8FromJavaString returns a fallback with a pending JNI exception")
endif()

# requestStop sets one atomic and must never wait for the native-call
# guard.
string(REGEX MATCH "Java_dev_uhden_i2pd_router_I2PD_1JNI_requestStopNative[^}]*NativeCallGuard"
  android_requeststop_guard "${android_jni}")
if(NOT android_requeststop_guard STREQUAL "")
  message(FATAL_ERROR "requestStop takes the native-call guard, so it cannot cancel a start")
endif()

# Java publishes the stop token before taking any monitor, and maps the
# distinct native cancellation result to the stopped state.
string(FIND "${android_daemon_wrapper}" "public synchronized void stopDaemon" android_stop_synchronized)
if(NOT android_stop_synchronized EQUAL -1)
  message(FATAL_ERROR "DaemonWrapper.stopDaemon is monitor-synchronized behind the native start")
endif()
string(FIND "${android_daemon_wrapper}" "stopRequested.set(true);" android_stop_token)
string(FIND "${android_daemon_wrapper}" "synchronized (stopLock)" android_stop_lock)
if(android_stop_token EQUAL -1)
  message(FATAL_ERROR "DaemonWrapper.stopDaemon does not publish its stop token")
endif()
if(android_stop_lock EQUAL -1)
  message(FATAL_ERROR "DaemonWrapper.stopDaemon does not serialise concurrent stop calls")
endif()
if(android_stop_lock LESS android_stop_token)
  message(FATAL_ERROR "DaemonWrapper.stopDaemon publishes its stop token after taking a monitor")
endif()
foreach(required IN ITEMS
    "I2PD_JNI.requestStop()"
    "I2PD_JNI.claimRouterProcessRole()"
    "I2PD_JNI.START_CANCELED")
  string(FIND "${android_daemon_wrapper}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Android start/stop ordering contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "\"start-canceled\""
    "claimRouterProcessRole"
    "PROCESS_ROLE_CONFLICT")
  string(FIND "${android_jni_java}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Missing Java process-role/cancel contract: ${required}")
  endif()
endforeach()

# No SAF destructor may attach a thread, push a local frame or delete a
# JNI global reference: the bridge is a deliberate process-lifetime
# object and a payload falls back to an explicit detach on the attached
# JNI thread.
string(FIND "${android_jni}" "~SafBridge () = default;" android_bridge_destructor)
if(android_bridge_destructor EQUAL -1)
  message(FATAL_ERROR "SafBridge is not a process-lifetime object with a trivial destructor")
endif()
string(REGEX MATCH "~SafBridge \\(\\)[^{]*\\{[^}]*DeleteGlobalRef" android_bridge_dtor_jni "${android_jni}")
if(NOT android_bridge_dtor_jni STREQUAL "")
  message(FATAL_ERROR "The SafBridge destructor releases a JNI global reference")
endif()
string(REGEX MATCH "~SafPayload \\(\\) override[^{]*\\{[^}]*SafEnv" android_payload_dtor_jni "${android_jni}")
if(NOT android_payload_dtor_jni STREQUAL "")
  message(FATAL_ERROR "The SafPayload destructor enters a JNI scope")
endif()
string(REGEX MATCH "~SafPayload \\(\\) override[^{]*\\{[^}]*ReleaseWithoutAttach \\(\\);[^}]*\\}" android_payload_dtor
  "${android_jni}")
if(android_payload_dtor STREQUAL "")
  message(FATAL_ERROR "The SafPayload destructor is not delegated to the no-attach release path")
endif()
string(REGEX MATCHALL "AttachCurrentThread" android_attach_calls "${android_jni}")
list(LENGTH android_attach_calls android_attach_count)
if(NOT android_attach_count EQUAL 2)
  message(FATAL_ERROR "JNI thread attachment must remain limited to the SAF and SU3 verifier call scopes")
endif()
string(REGEX MATCHALL "DetachCurrentThread" android_detach_calls "${android_jni}")
list(LENGTH android_detach_calls android_detach_count)
if(NOT android_detach_count EQUAL 2)
  message(FATAL_ERROR "JNI thread detach must pair with the approved attachment scopes")
endif()
foreach(required IN ITEMS
    "class AndroidReseedVerifier final : public i2p::data::ReseedVerifier"
    "struct SafEnv"
    "if (detached && m_VM->AttachCurrentThread (&env, nullptr) != JNI_OK) return { };"
    "if (detached) m_VM->DetachCurrentThread ();"
    "attached = vm->AttachCurrentThread (&env, nullptr) == JNI_OK;"
    "if (attached) vm->DetachCurrentThread ();")
  string(FIND "${android_jni}" "${required}" android_scope_position)
  if(android_scope_position EQUAL -1)
    message(FATAL_ERROR "Missing approved JNI attachment scope or pairing: ${required}")
  endif()
endforeach()
string(FIND "${android_jni}" "DetachSafPayloads ();" android_detach_call)
if(android_detach_call EQUAL -1)
  message(FATAL_ERROR "The daemon stop path does not detach SAF payloads")
endif()

# Android SAF broker protocol v5 and the durable router run intent.
# These are compile-free guards for contracts whose real compilation
# happens in the manual Android job; they catch an accidental
# protocol/state downgrade in the Linux static lane first.
file(READ "${PROJECT_ROOT}/android/app/src/main/aidl/dev/uhden/i2pd/router/ITorrentSafStorage.aidl"
  android_saf_aidl)
file(READ "${PROJECT_ROOT}/android/app/src/main/aidl/dev/uhden/i2pd/router/ITorrentSafControl.aidl"
  android_saf_control)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafStorageService.java"
  android_saf_broker)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/RouterRunState.java"
  android_run_state)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/RouterService.java"
  android_router_service)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/AddressBookFragment.java"
  android_address_book)
file(READ "${PROJECT_ROOT}/android/app/src/main/AndroidManifest.xml" android_manifest)

foreach(required IN ITEMS
    "const int API_VERSION = 5;"
    "String[] scanInbox(String tree, long operation);"
    "byte[] readInbox(long token, int index, int offset, long operation);"
    "void closeInbox(long token);"
    "long handshake();"
    "ITorrentSafControl openControl(long generation);"
    "long prepareExport(String uri, long length, long operation);"
    "long openExport(long token, long operation);"
    "long beginCreation(String source, boolean tree, int pieceLength, boolean privateTorrent,"
    "in String[] trackers, in int[] trackerTiers, String comment, String createdBy,"
    "in String[] webSeeds, long operation);"
    "long[] creationStatus(long token, long operation);"
    "byte[] readCreation(long token, int offset, int count, long operation);"
    "boolean finishCreation(long token, long operation);"
    "boolean cancelCreation(long token, long operation);")
  string(FIND "${android_saf_aidl}" "${required}" android_saf_contract)
  if(android_saf_contract EQUAL -1)
    message(FATAL_ERROR "SAF AIDL v5 contract is missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MAX_CREATION_JOBS = 2"
    "MAX_CREATION_RESULT = 8 * 1024 * 1024"
    "CREATION_DEADLINE_MS = 30 * 60 * 1000L"
    "CREATION_STALL_CANCEL_MS = 30_000"
    "CREATION_STALL_FENCE_MS = 60_000"
    "CREATION_STALL_CHECK_MS = 5_000"
    "CREATION_TERMINAL_TTL_MS = 120_000"
    "activeControl != current.control"
    "creations.cancelForControl"
    "creations.owned(")
  string(FIND "${android_saf_broker}" "${required}" android_saf_creation)
  if(android_saf_creation EQUAL -1)
    message(FATAL_ERROR "SAF creation job contract is missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS "oneway interface ITorrentSafControl"
    "void cancel(long operation);" "void retire(long generation);")
  string(FIND "${android_saf_control}" "${required}" android_saf_contract)
  if(android_saf_contract EQUAL -1)
    message(FATAL_ERROR "SAF control endpoint contract is missing: ${required}")
  endif()
endforeach()
if(android_saf_aidl MATCHES "void[ \t]+(cancel|retire)\\(")
  message(FATAL_ERROR "SAF asynchronous control must require an acquired endpoint")
endif()
# A descriptor may only be mentioned in a comment, never in a
# declaration.
string(REGEX MATCH "\n[ \t]*[^/ \t][^\n]*ParcelFileDescriptor" android_saf_fd_export
  "${android_saf_aidl}\n${android_saf_control}")
if(NOT android_saf_fd_export STREQUAL "")
  message(FATAL_ERROR "The SAF AIDL must never export a file descriptor")
endif()
string(FIND "${android_saf_broker}" "new Caller(uid, Binder.getCallingPid())" android_saf_owner)
if(android_saf_owner EQUAL -1)
  message(FATAL_ERROR "The SAF broker does not bind capabilities to (uid, pid)")
endif()
foreach(required IN ITEMS "activeControl != this"
    "Binder.getCallingUid() != owner.uid()"
    "current.control != this"
    "control.owner.equals(owner)"
    "identity.claimRetirement(generation)")
  string(FIND "${android_saf_broker}" "${required}" android_saf_binding)
  if(android_saf_binding EQUAL -1)
    message(FATAL_ERROR "SAF control authority is missing: ${required}")
  endif()
endforeach()
string(FIND "${android_saf_broker}" "CANCEL_DEADLINE_MS" android_saf_cancel_stage)
string(FIND "${android_saf_broker}" "KILL_DEADLINE_MS" android_saf_kill_stage)
if(android_saf_cancel_stage EQUAL -1 OR android_saf_kill_stage EQUAL -1)
  message(FATAL_ERROR "The SAF broker lost its two-stage operation watchdog")
endif()
string(FIND "${android_saf_broker}" "Process.killProcess" android_saf_kill)
if(android_saf_kill EQUAL -1)
  message(FATAL_ERROR "The SAF broker no longer fences a stuck provider by process death")
endif()

foreach(required IN ITEMS
    "run_phase"
    "graceful_deadline_epoch_ms"
    "run_generation"
    "should_run")
  string(FIND "${android_run_state}" "${required}" android_run_key)
  if(android_run_key EQUAL -1)
    message(FATAL_ERROR "RouterRunState is missing its persisted key: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "reconcilePersistedRunState"
    "pendingDrainResumeMillis"
    "onTaskRemoved"
    "removeCallbacksAndMessages(null)")
  string(FIND "${android_router_service}" "${required}" android_run_service)
  if(android_run_service EQUAL -1)
    message(FATAL_ERROR "RouterService is missing its lifecycle contract: ${required}")
  endif()
endforeach()
string(REGEX MATCH "android:name=\"[^\"]*RouterService\"[^>]*android:stopWithTask=\"false\""
  android_router_stop_with_task "${android_manifest}")
if(android_router_stop_with_task STREQUAL "")
  message(FATAL_ERROR "RouterService must declare android:stopWithTask=\"false\"")
endif()

# Address-book subscription mutations share the view's single-flight gate,
# and the retained Android log list is bounded before it is published.
foreach(required IN ITEMS
    "private void submitSubscription(String url, boolean add)"
    "if (blocked() || status == null)"
    "busy = true;"
    "model.subscriptionCommand(url, add, outcome ->"
    "submitSubscription(url, false)")
  string(FIND "${android_address_book}" "${required}" android_address_contract)
  if(android_address_contract EQUAL -1)
    message(FATAL_ERROR "Address-book subscription single-flight contract is missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MAX_LOG_ENTRIES = 1000"
    "current.size() > MAX_LOG_ENTRIES"
    "current.subList(current.size() - MAX_LOG_ENTRIES, current.size())")
  string(FIND "${android_router_service}" "${required}" android_log_bound)
  if(android_log_bound EQUAL -1)
    message(FATAL_ERROR "RouterService retained-log bound is missing: ${required}")
  endif()
endforeach()

# Native TUI/daemon separation and console-lifecycle contracts. These
# are compile-free text pins for behavior that otherwise needs a
# terminal/runner.
file(READ "${PROJECT_ROOT}/tui/main.cpp" tui_main)
file(READ "${PROJECT_ROOT}/tui/TerminalWin32.cpp" tui_terminal_win32)
file(READ "${PROJECT_ROOT}/tui/TerminalUnix.cpp" tui_terminal_unix)
file(READ "${PROJECT_ROOT}/daemon/Daemon.cpp" daemon_main)
file(READ "${PROJECT_ROOT}/daemon/TuiServer.cpp" tui_server_unix)
file(READ "${PROJECT_ROOT}/daemon/TuiServerCommon.cpp" tui_server_common)

# A waiter delayed across restart must not consume or discard a new
# command's result, even if its old slot has been reused.
foreach(required IN ITEMS
    "queue.nextSequence == UINT64_MAX"
    "const auto sequence = ++queue.nextSequence;"
    "selected->sequence = sequence;"
    "return slot.sequence != sequence || slot.state == QueueSlotState::Done"
    "if (slot.sequence != sequence) return unavailable;")
  string(FIND "${tui_server_common}" "${required}" admin_guard)
  if(admin_guard LESS 0)
    message(FATAL_ERROR "Missing administrative slot identity guard: ${required}")
  endif()
endforeach()
string(FIND "${tui_server_common}" "queue.nextSequence = 0" admin_reset)
string(FIND "${tui_server_common}" "queue.executorThread = std::thread" admin_launch)
string(FIND "${tui_server_common}" "queue.running = true;" admin_publish)
if(admin_reset GREATER_EQUAL 0 OR admin_launch LESS 0 OR admin_publish LESS_EQUAL admin_launch)
  message(FATAL_ERROR "Administrative queue reused an ID or published before thread creation")
endif()
foreach(required IN ITEMS
    "\"security.platform\""
    "\"security.isolation\""
    "\"security.core.network\""
    "\"security.core.persistent_write\""
    "\"security.worker.log\""
    "\"security.worker.artifacts\""
    "\"security.worker.router_storage\""
    "\"security.worker.signer\""
    "\"security.worker.reseed\""
    "\"security.worker.network_udp\""
    "\"security.worker.network_tcp\"")
  string(FIND "${tui_server_common}" "${required}" tui_security_status)
  if(tui_security_status EQUAL -1)
    message(FATAL_ERROR "TUI STATE must expose effective isolation status: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "securityPlatform = \"FreeDOS\""
    "defined(__DJGPP__)"
    "i2p::config::GetOption (\"privsep.network\", delegateUDP)"
    "i2p::config::GetOption (\"privsep.ntcp2\", delegateTCP)"
    "const bool networkUDPWorker = delegateUDP;"
    "const bool networkTCPWorker = delegateTCP;")
  string(FIND "${tui_server_common}" "${required}" tui_security_platform)
  if(tui_security_platform EQUAL -1)
    message(FATAL_ERROR "TUI STATE isolation markers must follow platform/delegation policy: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "show (i2p::i18n::tr (\"Platform\")"
    "show (i2p::i18n::tr (\"Isolation\")"
    "show (i2p::i18n::tr (\"Active workers\")"
    "show (i2p::i18n::tr (\"Core network and writes\")")
  string(FIND "${tui_main}" "${required}" tui_security_display)
  if(tui_security_display EQUAL -1)
    message(FATAL_ERROR "TUI Status must display effective isolation status: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "i2p::i18n::tr (\"log\")"
    "i2p::i18n::tr (\"artifacts\")"
    "i2p::i18n::tr (\"router-storage\")"
    "i2p::i18n::tr (\"signer\")"
    "i2p::i18n::tr (\"reseed\")"
    "i2p::i18n::tr (\"network-udp\")"
    "i2p::i18n::tr (\"network-tcp\")")
  string(FIND "${tui_main}" "${required}" tui_security_worker_label)
  if(tui_security_worker_label EQUAL -1)
    message(FATAL_ERROR "TUI Status must translate worker role labels: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/tui/ConsoleReport.h" tui_console_report)
foreach(required IN ITEMS
    "security.platform"
    "security.isolation"
    "security.core.network"
    "security.core.persistent_write"
    "security.worker.log"
    "security.worker.artifacts"
    "security.worker.router_storage"
    "security.worker.signer"
    "security.worker.reseed"
    "security.worker.network_udp"
    "security.worker.network_tcp"
    "\"FreeDOS\"")
  string(FIND "${tui_console_report}" "${required}" tui_security_report)
  if(tui_security_report EQUAL -1)
    message(FATAL_ERROR "CLI isolation report must expose ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/tui/TuiClient.cpp" tui_client_unix)
foreach(endpoint IN ITEMS tui_server_unix tui_client_unix)
  foreach(guard IN ITEMS
      "flags < 0 || fcntl (fd, F_SETFD, flags | FD_CLOEXEC) != 0"
      "statusFlags < 0 || fcntl (fd, F_SETFL, statusFlags | O_NONBLOCK) != 0")
    string(FIND "${${endpoint}}" "${guard}" guard_position)
    if(guard_position EQUAL -1)
      message(FATAL_ERROR "${endpoint} must check socket flags before use")
    endif()
  endforeach()
endforeach()
string(FIND "${tui_server_unix}" "clientFlags < 0 || fcntl (client, F_SETFD, clientFlags | FD_CLOEXEC) != 0" accepted_guard)
if(accepted_guard EQUAL -1)
  message(FATAL_ERROR "TUI must reject an unprotected accepted socket")
endif()
file(READ "${PROJECT_ROOT}/libi2pd/UnixPeer.h" unix_peer)
foreach(endpoint IN ITEMS tui_server_unix tui_client_unix i2pcontrol_header)
  string(FIND "${${endpoint}}" "i2p::ipc::SameUnixUser (" size_guard)
  if(size_guard EQUAL -1)
    message(FATAL_ERROR "${endpoint} must require the same Unix user")
  endif()
endforeach()
foreach(level IN ITEMS "SOL_SOCKET, SO_PEERCRED" "SOL_LOCAL, LOCAL_PEEREID")
  string(FIND "${unix_peer}" "${level}, &peer, &length) != 0 || length != sizeof (peer)" size_guard)
  if(size_guard LESS 0)
    message(FATAL_ERROR "Reject incomplete Unix peer credentials for ${level}")
  endif()
endforeach()
string(FIND "${unix_peer}" "getpeereid (fd, &peer.uid, &peer.gid) != 0" bsd_guard)
string(FIND "${channel_source}" "i2p::ipc::UnixPeerCredentials (m_Fd)" channel_guard)
string(FIND "${bob}" "length != sizeof (credentials)" bob_guard)
if(channel_guard LESS 0 OR bsd_guard LESS 0 OR bob_guard LESS 0)
  message(FATAL_ERROR "IPC and BOB must reject incomplete peer credentials")
endif()
file(READ "${PROJECT_ROOT}/daemon/TuiServerWin32.cpp" tui_server_win32)
foreach(required IN ITEMS
    "DecodeUtf8"
    "SanitizeText"
    "m_StateLoaded"
    "m_DestinationsAux"
    "HandleConsoleEvent"
    "case 'q':")
  string(FIND "${tui_main}" "${required}" tui_contract)
  if(tui_contract EQUAL -1)
    message(FATAL_ERROR "TUI is missing its navigation/Unicode/console contract: ${required}")
  endif()
endforeach()
string(FIND "${daemon_main}" "std::cout << unit" daemon_stdout_leak)
if(NOT daemon_stdout_leak EQUAL -1)
  message(FATAL_ERROR "Daemon init writes a stray character to stdout")
endif()
string(FIND "${tui_server_unix}" "minutes (30)" tui_server_duration)
if(tui_server_duration EQUAL -1)
  message(FATAL_ERROR "Unix TUI server connection budget is not the documented 30 minutes")
endif()
string(FIND "${tui_server_win32}" "minutes (30)" tui_server_win32_duration)
if(tui_server_win32_duration EQUAL -1)
  message(FATAL_ERROR "Windows TUI server connection budget is not the documented 30 minutes")
endif()
string(FIND "${tui_terminal_win32}" "VK_CANCEL" tui_win32_cancel)
if(tui_win32_cancel EQUAL -1)
  message(FATAL_ERROR "Windows terminal does not map VK_CANCEL to the stop path")
endif()
file(READ "${PROJECT_ROOT}/tui/TerminalText.h" tui_terminal_text)
file(READ "${PROJECT_ROOT}/tui/Presentation.h" tui_presentation)
foreach(source IN ITEMS tui_terminal_unix tui_terminal_win32 tui_presentation)
  string(FIND "${${source}}" "text::DisplayUnit (text, offset)" shared_unit)
  if(shared_unit EQUAL -1)
    message(FATAL_ERROR "${source} must measure and paint the same sanitized Unicode grapheme clusters")
  endif()
endforeach()
string(FIND "${tui_main}" "terminal::text::NextGrapheme (text, offset)" main_cluster)
if(main_cluster EQUAL -1)
  message(FATAL_ERROR "tui_main must measure and paint the same sanitized Unicode grapheme clusters")
endif()
foreach(required IN ITEMS "unit.codePoint = DisplayCodePoint (unit.codePoint)"
    "unit.length == 1 && unit.codePoint == REPLACEMENT_CHARACTER"
    "const int width = ::wcwidth" "if (width < 0)" "unit.codePoint = '?'")
  string(FIND "${tui_terminal_text}" "${required}" tui_display_guard)
  if(tui_display_guard EQUAL -1)
    message(FATAL_ERROR "Terminal must replace controls, malformed bytes and unprintable text: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS "NextGrapheme" "IsRegionalIndicator" "IsEmojiModifier")
  string(FIND "${tui_terminal_text}" "${required}" tui_grapheme_guard)
  if(tui_grapheme_guard EQUAL -1)
    message(FATAL_ERROR "Terminal text must group emoji and flag grapheme clusters: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/tui/Theme.h" tui_theme)
if(tui_theme MATCHES "ncurses[.]h")
  message(FATAL_ERROR "tui/Theme.h must stay backend-neutral and include Terminal.h")
endif()
foreach(required IN ITEMS "#include \"Terminal.h\"" "ThemeRole::Focus" "ThemeRole::Selection")
  string(FIND "${tui_theme}" "${required}" tui_theme_guard)
  if(tui_theme_guard EQUAL -1)
    message(FATAL_ERROR "Theme semantic role contract is missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/tui/Preferences.h" tui_preferences)
foreach(required IN ITEMS "welcomeSeen" "welcome-seen")
  string(FIND "${tui_preferences}" "${required}" tui_preferences_guard)
  if(tui_preferences_guard EQUAL -1)
    message(FATAL_ERROR "TUI first-run marker is missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/tui/Commands.h" tui_commands)
foreach(required IN ITEMS "Action::ReloadBlocklist" "Action::ServiceCertificate" "Action::SybilRun")
  string(FIND "${tui_commands}" "${required}" tui_commands_guard)
  if(tui_commands_guard EQUAL -1)
    message(FATAL_ERROR "TUI action registry is missing: ${required}")
  endif()
endforeach()

# Provider failure must not register or transmit lookup reply material.
foreach(required IN ITEMS
    "RAND_bytes (replyKey, sizeof (replyKey)) != 1"
    "RAND_bytes ((uint8_t *)&replyTag, sizeof (replyTag)) != 1"
    "RAND_bytes (reinterpret_cast<uint8_t *> (&token), sizeof (token)) != 1 || !IsFreshPublishToken (token)"
    "token != 0 && std::ranges::find (m_RecentPublishTokens, token) == m_RecentPublishTokens.end ()"
    "OPENSSL_cleanse (replyKey, sizeof (replyKey))"
    "OPENSSL_cleanse (&replyTag, sizeof (replyTag))"
    "if (!AddECIESx25519Key (replyKey, replyTag, request->run)) return false;")
  string(FIND "${destination}" "${required}" destination_rng_guard)
  if(destination_rng_guard EQUAL -1)
    message(FATAL_ERROR "Destination randomness failure guard missing: ${required}")
  endif()
endforeach()

# Failed token generation must not publish or cache uninitialized bytes.
foreach(token_method IN ITEMS GetIncomingToken NewIncomingToken)
  if(token_method STREQUAL "GetIncomingToken")
    set(token_begin "uint64_t SSU2Server::GetIncomingToken (")
    set(token_end "std::pair<uint64_t, uint32_t> SSU2Server::NewIncomingToken (")
    set(token_failure "return 0;")
  else()
    set(token_begin "std::pair<uint64_t, uint32_t> SSU2Server::NewIncomingToken (")
    set(token_end "std::vector<std::shared_ptr<SSU2Session>> SSU2Server::FindIntroducers (")
    set(token_failure "return { 0, 0 };")
  endif()
  string(FIND "${ssu2}" "${token_begin}" token_start)
  string(FIND "${ssu2}" "${token_end}" token_finish)
  if(token_start EQUAL -1 OR token_finish LESS token_start)
    message(FATAL_ERROR "Missing SSU2 token method boundary: ${token_method}")
  endif()
  math(EXPR token_length "${token_finish} - ${token_start}")
  string(SUBSTRING "${ssu2}" ${token_start} ${token_length} token_source)
  string(FIND "${token_source}"
    "if (RAND_bytes ((uint8_t *)&token, sizeof (token)) != 1)" token_guard)
  string(FIND "${token_source}" "${token_failure}" token_fail_return)
  string(FIND "${token_source}" "m_IncomingTokens.try_emplace" token_cache)
  if(token_guard EQUAL -1 OR token_fail_return LESS token_guard
      OR token_cache LESS token_fail_return)
    message(FATAL_ERROR "SSU2 token RNG failure must precede cache insertion: ${token_method}")
  endif()
endforeach()
# SessionCreated uses milliseconds. Only a nonzero token whose
# second-based expiry exceeds the safety margin may reach the wire.
string(FIND "${ssu2_session_header}"
  "return nowMs / 1000 + SSU2_TOKEN_EXPIRATION_THRESHOLD < expires;" reconnect_expiry)
string(FIND "${ssu2_session}" "bool SSU2Session::SendSessionCreated (" reconnect_begin)
string(FIND "${ssu2_session}" "bool SSU2Session::ProcessSessionCreated (" reconnect_end)
if(reconnect_expiry EQUAL -1 OR reconnect_begin EQUAL -1 OR reconnect_end LESS reconnect_begin)
  message(FATAL_ERROR "Missing SSU2 reconnect expiry check or SessionCreated boundary")
endif()
math(EXPR reconnect_length "${reconnect_end} - ${reconnect_begin}")
string(SUBSTRING "${ssu2_session}" ${reconnect_begin} ${reconnect_length} reconnect_source)
set(reconnect_previous -1)
foreach(required IN ITEMS
    "auto ts = i2p::util::GetMillisecondsSinceEpoch ()"
    "m_Server.NewIncomingToken (m_RemoteEndpoint)"
    "if (token.first && SSU2Capacity::FreshReconnect (ts, token.second))"
    "payload[payloadSize] = eSSU2BlkNewToken"
    "htobe32buf (payload + payloadSize + 3, token.second - SSU2_TOKEN_EXPIRATION_THRESHOLD)"
    "memcpy (payload + payloadSize + 7, &token.first, 8)")
  string(FIND "${reconnect_source}" "${required}" reconnect_position)
  if(reconnect_position LESS_EQUAL reconnect_previous)
    message(FATAL_ERROR "Missing or out-of-order SSU2 reconnect guard: ${required}")
  endif()
  set(reconnect_previous ${reconnect_position})
endforeach()
foreach(required IN ITEMS
    "if (!token || token != m_Server.GetIncomingToken (m_RemoteEndpoint))"
    "if (!token) return;"
    "if (code == eSSU2RelayResponseCodeAccept && !incomingToken) return;")
  string(FIND "${ssu2_session}" "${required}" token_consumer_guard)
  if(token_consumer_guard EQUAL -1)
    message(FATAL_ERROR "Missing SSU2 token failure consumer: ${required}")
  endif()
endforeach()

# SAF grant/status delivery must recheck the service epoch on the main lane.
string(FIND "${android_router_service}" "public void readTorrentStorageStatus(" saf_status_begin)
string(FIND "${android_router_service}" "public void importTorrent(" saf_status_end)
if(saf_status_begin EQUAL -1 OR saf_status_end LESS saf_status_begin)
  message(FATAL_ERROR "Missing SAF grant/status callback region")
endif()
math(EXPR saf_status_length "${saf_status_end} - ${saf_status_begin}")
string(SUBSTRING "${android_router_service}" ${saf_status_begin} ${saf_status_length} saf_status_region)
string(REGEX MATCHALL "final long requestOwnerEpoch = ownerEpoch" saf_status_epochs "${saf_status_region}")
list(LENGTH saf_status_epochs saf_status_epoch_count)
string(REGEX MATCHALL "TorrentSafCallbackPublisher.post\\(requestOwnerEpoch," saf_status_posts "${saf_status_region}")
list(LENGTH saf_status_posts saf_status_post_count)
if(NOT saf_status_epoch_count EQUAL 2 OR NOT saf_status_post_count EQUAL 6)
  message(FATAL_ERROR "SAF grant/status completions must use delivery-time epoch fencing")
endif()

file(READ "${PROJECT_ROOT}/tests/test-eddsa.cpp" eddsa_fixture)
foreach(required IN ITEMS "std::array<uint8_t, 64> Sha512" "const auto digest = Sha512")
  string(FIND "${eddsa_fixture}" "${required}" eddsa_digest_contract)
  if(eddsa_digest_contract EQUAL -1)
    message(FATAL_ERROR "EdDSA reference digest must own all 64 output bytes")
  endif()
endforeach()

# Event-loop input must not switch to a blocking read after available().
foreach(async_input_path IN ITEMS libi2pd/NTCP2.cpp libi2pd_client/I2PTunnel.cpp)
  file(READ "${PROJECT_ROOT}/${async_input_path}" async_input_source)
  if(async_input_source MATCHES "boost::asio::read[ \t\r\n]*\\(")
    message(FATAL_ERROR "Blocking read reintroduced in ${async_input_path}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd/NTCP2.cpp" ntcp2_async_input)
string(FIND "${ntcp2_async_input}" "ScheduleFrameReadDeadline ();" ntcp2_body_deadline)
if(ntcp2_body_deadline EQUAL -1)
  message(FATAL_ERROR "NTCP2 asynchronous body read requires its deadline")
endif()
file(READ "${PROJECT_ROOT}/libi2pd_client/I2PTunnel.cpp" tunnel_async_input)
string(FIND "${tunnel_async_input}" "m_Stream->Send (nullptr, 0);" tunnel_empty_syn)
if(tunnel_empty_syn EQUAL -1)
  message(FATAL_ERROR "Tunnel setup must initiate the stream without blocking for payload")
endif()

file(READ "${PROJECT_ROOT}/libi2pd_client/I2PService.h" socket_pipe_source)
foreach(required IN ITEMS "~SocketsPipe () { CloseSockets (); }" "void CloseSockets () noexcept"
    "m_up->close (ignored);" "m_down->close (ignored);")
  string(FIND "${socket_pipe_source}" "${required}" pipe_cleanup_contract)
  if(pipe_cleanup_contract EQUAL -1)
    message(FATAL_ERROR "SocketsPipe destructor-safe resource cleanup missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd_client/SOCKS.cpp" socks_destructor_source)
string(FIND "${socks_destructor_source}" "if (auto self = weak_from_this ().lock ()) Done (std::move (self));" socks_weak_done)
if(socks_weak_done EQUAL -1)
  message(FATAL_ERROR "SOCKS destructor teardown must not acquire an expired shared owner")
endif()

# Provider work must reject queue saturation, never fall back to the UI.
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafTaskExecutor.java"
  saf_executor_source)
foreach(required IN ITEMS "MAX_QUEUED_TASKS = 16" "new ThreadPoolExecutor(1, 1, 0L"
    "new ArrayBlockingQueue<>(MAX_QUEUED_TASKS)" "new ThreadPoolExecutor.AbortPolicy()")
  string(FIND "${saf_executor_source}" "${required}" saf_executor_bound)
  if(saf_executor_bound EQUAL -1)
    message(FATAL_ERROR "SAF task admission contract missing: ${required}")
  endif()
endforeach()
if(saf_executor_source MATCHES "CallerRunsPolicy")
  message(FATAL_ERROR "SAF provider work must never execute on the submitting UI thread")
endif()
string(FIND "${android_router_service}"
  "private final ExecutorService safWorker = TorrentSafTaskExecutor.create();" saf_executor_factory)
if(saf_executor_factory EQUAL -1)
  message(FATAL_ERROR "RouterService must use the bounded SAF task executor")
endif()

# Metainfo remains byte-preserving, while RPC presentation must be valid text.
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsRPC.cpp" torrent_rpc_meta_source)
foreach(required IN ITEMS
    "MetainfoTextValue (torrent->GetMetaComment (), 1024)"
    "MetainfoTextValue (torrent->GetCreatedBy (), 255)"
    "IsValidTorrentMetaText (text, maxBytes)")
  string(FIND "${torrent_rpc_meta_source}" "${required}" rpc_meta_contract)
  if(rpc_meta_contract EQUAL -1)
    message(FATAL_ERROR "Torrent RPC metainfo ownership/text contract missing: ${required}")
  endif()
endforeach()

# Provider/scalar failures must not publish a partial randomized signature.
file(READ "${PROJECT_ROOT}/libi2pd/Ed25519.cpp" red_dsa_source)
string(FIND "${red_dsa_source}" "bool Ed25519::SignRedDSA" red_dsa_begin)
string(FIND "${red_dsa_source}" "EDDSAPoint Ed25519::Sum" red_dsa_end)
if(red_dsa_begin EQUAL -1 OR red_dsa_end LESS red_dsa_begin)
  message(FATAL_ERROR "Missing RedDSA signing boundary")
endif()
math(EXPR red_dsa_length "${red_dsa_end} - ${red_dsa_begin}")
string(SUBSTRING "${red_dsa_source}" ${red_dsa_begin} ${red_dsa_length} red_dsa_body)
foreach(required IN ITEMS "ScopeExit cleanup" "BN_clear_free" "RAND_bytes (T, sizeof (T)) != 1"
    "EVP_DigestInit_ex" "EVP_DigestUpdate" "EVP_DigestFinal_ex" "dl != sizeof (digest)"
    "BN_mod (" "BN_mod_mul (" "BN_mod_add ("
    "memset (signature, 0, EDDSA25519_SIGNATURE_LENGTH)" "complete = true")
  string(FIND "${red_dsa_body}" "${required}" red_dsa_failure_guard)
  if(red_dsa_failure_guard EQUAL -1)
    message(FATAL_ERROR "RedDSA fail-closed/cleanup contract missing: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/DaemonWrapper.java" restart_wrapper)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/DeferredRestart.java" restart_continuation)
foreach(required IN ITEMS "deferredRestart.cancel();" "deferredRestart.ready();"
    "catch (RuntimeException | Error failure)" "finishStart(failed, false);")
  string(FIND "${restart_wrapper}" "${required}" restart_failure_guard)
  if(restart_failure_guard EQUAL -1)
    message(FATAL_ERROR "Deferred Android restart contract missing: ${required}")
  endif()
endforeach()
if(restart_wrapper MATCHES "Thread[.]sleep" OR restart_wrapper MATCHES "public boolean restartDaemon\\(\\)")
  message(FATAL_ERROR "Android restart must use completion rather than busy waiting")
endif()
foreach(required IN ITEMS "pending != ticket" "ticket.completed"
    "catch (RejectedExecutionException rejected)")
  string(FIND "${restart_continuation}" "${required}" restart_ticket_guard)
  if(restart_ticket_guard EQUAL -1)
    message(FATAL_ERROR "Android restart ticket fence missing: ${required}")
  endif()
endforeach()

# Unix startup abort must reap storage workers installed during init too.
file(READ "${PROJECT_ROOT}/daemon/Daemon.cpp" daemon_abort_source)
string(FIND "${daemon_abort_source}" "void Daemon_Singleton::StopPrivsepWorkers" daemon_abort_begin)
string(FIND "${daemon_abort_source}" "bool Daemon_Singleton::StartPrivsepLogWorker" daemon_abort_end)
if(daemon_abort_begin EQUAL -1 OR daemon_abort_end LESS daemon_abort_begin)
  message(FATAL_ERROR "Missing daemon startup worker rollback boundary")
endif()
math(EXPR daemon_abort_length "${daemon_abort_end} - ${daemon_abort_begin}")
string(SUBSTRING "${daemon_abort_source}" ${daemon_abort_begin} ${daemon_abort_length} daemon_abort_body)
foreach(required IN ITEMS "ClearArtifactStorage ();" "d->dataStorage->Stop ();" "d->dataStorage.reset ();"
    "InstallRouterPersistenceWriter" "d->routerStorage->Stop ();" "d->routerStorage.reset ();")
  string(FIND "${daemon_abort_body}" "${required}" daemon_abort_contract)
  if(daemon_abort_contract EQUAL -1)
    message(FATAL_ERROR "Startup rollback storage authority missing: ${required}")
  endif()
endforeach()
string(FIND "${daemon_abort_body}" "ClearArtifactStorage ();" daemon_artifact_revoke)
string(FIND "${daemon_abort_body}" "d->dataStorage->Stop ();" daemon_artifact_stop)
if(daemon_artifact_revoke GREATER daemon_artifact_stop)
  message(FATAL_ERROR "Revoke artifact callbacks before stopping the worker")
endif()

# A failed trust reload must not retain anchors from an earlier pass.
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsTunnel.cpp" recovery_source)
foreach(required IN ITEMS "bool recoveryPolicyComplete = false;"
    "if (recoveryPolicyComplete && !self->m_TorrentsDir.empty ()"
    "if (!record.metainfo || !record.settings || torrent->IsRemoved ()) return;"
    "record.owner.lock () != torrent"
    "state.stopped = fallbackStopped;"
    "MAX_STARTUP_ENTRIES = 256, MAX_STARTUP_VISITS = 4096"
    "MAX_STARTUP_BYTES = 64 * 1024 * 1024")
  string(FIND "${recovery_source}" "${required}" recovery_contract)
  if(recovery_contract EQUAL -1)
    message(FATAL_ERROR "Magnet recovery authority missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd_client/SAM.cpp" sam_creation_source)
string(FIND "${sam_creation_source}" "SAMSessionCreateResult SAMBridge::CreateSession (" sam_creation_start)
if(sam_creation_start EQUAL -1)
  message(FATAL_ERROR "SAM creation must return typed registration failures")
endif()
string(SUBSTRING "${sam_creation_source}" ${sam_creation_start} -1 sam_creation_body)
string(FIND "${sam_creation_body}" "if (!ret.second) return i2p::unexpected (SAMSessionCreateError::DuplicateId);" sam_duplicate)
string(FIND "${sam_creation_body}" "localDestination->Acquire ();" sam_acquire)
if(sam_duplicate EQUAL -1 OR sam_acquire EQUAL -1 OR sam_duplicate GREATER sam_acquire)
  message(FATAL_ERROR "SAM must reject duplicate registration before transferring destination ownership")
endif()
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/TorrentDocumentReader.java" document_reader)
string(FIND "${document_reader}" "checkCancellation(canceled);" reader_first_cancel)
string(FIND "${document_reader}" "int length = input.read" reader_input)
string(REGEX MATCH "int length = input.read[^;]+;[\n\r ]+checkCancellation\\(canceled\\);" reader_cancel_boundary "${document_reader}")
if(reader_first_cancel EQUAL -1 OR reader_first_cancel GREATER reader_input
    OR NOT reader_cancel_boundary OR document_reader MATCHES "Thread.interrupted\\(")
  message(FATAL_ERROR "SAF import must check cancellation around reads without clearing interruption")
endif()
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafStorage.java" grant_source)
string(REGEX MATCH
  "catch [(]android[.]os[.]RemoteException [|] RuntimeException broken[)] [{][^}]*[}]"
  saf_handshake_failure "${grant_source}")
if(NOT saf_handshake_failure MATCHES
    "IBinder binder = session[.]remote[.]asBinder[(][)];[ \t\r\n]+if [(]binder[.]isBinderAlive[(][)][)][ \t\r\n]+retire[(]session[)];[ \t\r\n]+else[ \t\r\n]+brokerDied[(]session[.]generation, binder[)];")
  message(FATAL_ERROR "A failed SAF handshake must retire a live Binder and release only an observed dead generation")
endif()
string(REGEX MATCH
  "if [(]!ensureBroker[(]session[)][)][^{]*[{][^}]*[}][ \t\r\n]+return Outcome[.]of[(]action[.]run[(]session[)]"
  saf_payload_admission "${grant_source}")
if(NOT saf_payload_admission MATCHES "synchronized [(]lock[)]"
    OR NOT saf_payload_admission MATCHES "generation != session[.]generation [|][|] remote != session[.]remote"
    OR NOT saf_payload_admission MATCHES "Thread[.]currentThread[(][)][.]isInterrupted[(][)]"
    OR NOT saf_payload_admission MATCHES "deadline - android[.]os[.]SystemClock[.]elapsedRealtime[(][)] <= 0")
  message(FATAL_ERROR "SAF payload admission must recheck the binding and deadline after authentication")
endif()
string(REGEX MATCH
  "catch [(]InterruptedException interrupted[)] [{][^}]*future[.]cancel[(]true[)];[^}]*[}]"
  saf_payload_interrupt "${grant_source}")
if(NOT saf_payload_interrupt MATCHES
    "future[.]cancel[(]true[)];[^}]*Thread[.]currentThread[(][)][.]interrupt[(][)];[^}]*cancelOperation[(]session[)];[^}]*Failure[.]UNAVAILABLE")
  message(FATAL_ERROR "Interrupted SAF payload callers must retain interruption and request advisory remote cancellation")
endif()
foreach(required IN ITEMS "mutex.isHeldByCurrentThread() || !mutex.tryLock()"
    "mappingAuthority.run(() -> selectGrantLocked(app, key, tree, active))"
    "mappingAuthority.run(() -> detachGrantLocked(app, key))"
    "int modes = Intent.FLAG_GRANT_READ_URI_PERMISSION"
    "| Intent.FLAG_GRANT_WRITE_URI_PERMISSION;")
  string(FIND "${grant_source}" "${required}" grant_contract)
  if(grant_contract EQUAL -1)
    message(FATAL_ERROR "SAF grant retirement authority missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd/Family.cpp" family_source)
if(family_source MATCHES "numCertificates\\+\\+")
  message(FATAL_ERROR "Family loader must count inserted identities, not files")
endif()
file(READ "${PROJECT_ROOT}/libi2pd/Reseed.cpp" reseed_source)
string(FIND "${reseed_source}" "size_t Reseeder::LoadCertificates ()" reseed_reload)
if(reseed_reload EQUAL -1)
  message(FATAL_ERROR "Reseed reload must report usable signer identities")
endif()
string(SUBSTRING "${reseed_source}" ${reseed_reload} -1 reseed_reload_body)
string(FIND "${reseed_reload_body}" "m_SigningKeys.clear ();" reseed_revoke)
string(FIND "${reseed_reload_body}" "std::filesystem::directory_iterator dir" reseed_read)
if(reseed_revoke EQUAL -1 OR reseed_read EQUAL -1 OR reseed_revoke GREATER reseed_read)
  message(FATAL_ERROR "Revoke old reseed anchors before directory access")
endif()
foreach(required IN ITEMS "LoadCertificate (pem, loaded);"
    "if (!collect (first, true) || !collect (second, false) || first != second) return 0;"
    "m_Revocations.swap (lists);" "m_SigningKeys.swap (loaded);"
    "X509_CRL_get0_by_serial" "X509_CRL_get0_nextUpdate" "m_Revocations.clear ();"
    "return m_SigningKeys.size ();")
  string(FIND "${reseed_reload_body}" "${required}" reseed_contract)
  if(reseed_contract EQUAL -1)
    message(FATAL_ERROR "Reseed staged trust reload missing: ${required}")
  endif()
endforeach()

# SSU2 encryption results must gate transmission, and every frame must be
# bounded before a stack buffer is sized from it.
file(READ "${PROJECT_ROOT}/libi2pd/SSU2OutOfSession.cpp" ssu2_oos_source)
foreach(required IN ITEMS "if (!i2p::crypto::AEADChaCha20Poly1305 ("
    "SSU2: PeerTest payload encryption failed" "SSU2: HolePunch payload encryption failed"
    "sizeof (payload)")
  string(FIND "${ssu2_oos_source}" "${required}" ssu2_oos_contract)
  if(ssu2_oos_contract EQUAL -1)
    message(FATAL_ERROR "SSU2 out-of-session encryption must fail closed: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd/SSU2Session.cpp" ssu2_session_source)
foreach(required IN ITEMS "SSU2: TokenRequest payload encryption failed"
    "SSU2: Retry payload encryption failed" "sizeof (payload)")
  string(FIND "${ssu2_session_source}" "${required}" ssu2_session_contract)
  if(ssu2_session_contract EQUAL -1)
    message(FATAL_ERROR "SSU2 session encryption must fail closed: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd/SSU2.cpp" ssu2_source)
foreach(required IN ITEMS "if (len > SSU2_MAX_PACKET_SIZE)" "SSU2: Oversized packet")
  string(FIND "${ssu2_source}" "${required}" ssu2_bound_contract)
  if(ssu2_bound_contract EQUAL -1)
    message(FATAL_ERROR "SSU2 must reject an oversized frame before parsing: ${required}")
  endif()
endforeach()

# Base HandleAddress only validates observations; RouterContext mutation
# is owned by SSU2PeerTestSession's corroborated override.
string(FIND "${ssu2_session_source}" "void SSU2Session::HandleAddress (" address_begin)
string(FIND "${ssu2_session_source}" "void SSU2Session::HandleFirstFragment (" address_end)
if(address_begin LESS 0 OR address_end LESS_EQUAL address_begin)
  message(FATAL_ERROR "Missing SSU2Session::HandleAddress boundary")
endif()
math(EXPR address_length "${address_end} - ${address_begin}")
string(SUBSTRING "${ssu2_session_source}" ${address_begin} ${address_length} base_address_body)
foreach(required IN ITEMS "m_AddressReceived = true;" "ignored outside PeerTest")
  string(FIND "${base_address_body}" "${required}" address_contract)
  if(address_contract EQUAL -1)
    message(FATAL_ERROR "SSU2 base Address observation contract missing: ${required}")
  endif()
endforeach()
foreach(forbidden IN ITEMS "PublishSSU2Address (ep.port" "UpdateAddress (ep.address"
    "eSSU2SessionStatePeerTest")
  string(FIND "${base_address_body}" "${forbidden}" address_forbidden)
  if(address_forbidden GREATER -1)
    message(FATAL_ERROR "SSU2 base HandleAddress must not contain unreachable PeerTest mutation: ${forbidden}")
  endif()
endforeach()
foreach(required IN ITEMS "void SSU2PeerTestSession::HandleAddress (" "m_OurEndpoint = ep;"
    "void SSU2PeerTestSession::ApplyOurEndpoint (")
  string(FIND "${ssu2_oos_source}" "${required}" peertest_address_contract)
  if(peertest_address_contract EQUAL -1)
    message(FATAL_ERROR "SSU2 PeerTest address observation owner missing: ${required}")
  endif()
endforeach()
string(FIND "${ssu2_session_source}" "session->SetStatusChanged ();" status_changed)
if(status_changed LESS 0)
  message(FATAL_ERROR "Missing SSU2 PeerTest status-change branch")
endif()
string(SUBSTRING "${ssu2_session_source}" ${status_changed} 420 status_changed_body)
if(NOT status_changed_body MATCHES "if \\(v4\\)"
    OR NOT status_changed_body MATCHES "m_Server\\.RescheduleIntroducersUpdateTimer"
    OR status_changed_body MATCHES "m_Address->IsV4")
  message(FATAL_ERROR "SSU2 PeerTest introducer reschedule must use the null-safe family predicate")
endif()

# X25519 is mandatory for every transport; a capability row without a
# real key-generation probe is a false claim.
file(READ "${PROJECT_ROOT}/libi2pd/Crypto.cpp" crypto_source)
foreach(required IN ITEMS "bool FetchX25519 ()" "capabilities.x25519 = FetchX25519 ();"
    "|| !capabilities.x25519")
  string(FIND "${crypto_source}" "${required}" crypto_x25519_contract)
  if(crypto_x25519_contract EQUAL -1)
    message(FATAL_ERROR "X25519 capability probe missing: ${required}")
  endif()
endforeach()

# Stopped datagram sessions must release queued I2NP messages.
file(READ "${PROJECT_ROOT}/libi2pd/Datagram.cpp" datagram_source)
foreach(required IN ITEMS "void DatagramSession::Stop ()" "m_SendQueue.clear ();")
  string(FIND "${datagram_source}" "${required}" datagram_stop_contract)
  if(datagram_stop_contract EQUAL -1)
    message(FATAL_ERROR "Stopped datagram session must clear its send queue: ${required}")
  endif()
endforeach()

# Routine resume persistence is throttled while explicit transitions remain
# immediate; swarm availability is a clamped union, never a local claim.
file(READ "${PROJECT_ROOT}/libi2pd_client/Torrents.cpp" torrents_source)
foreach(required IN ITEMS "void Torrent::UpdateTorrentResumeFile"
    "current->UpdateTorrentResumeFile ();"
    "std::vector<uint8_t> Torrent::CreateAvailableBitfield () const"
    "bool Torrent::InvalidateFilePieces")
  string(FIND "${torrents_source}" "${required}" torrents_contract)
  if(torrents_contract EQUAL -1)
    message(FATAL_ERROR "Torrent persistence/availability contract missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd_client/Torrents.h" torrents_header_source)
foreach(required IN ITEMS "inline void MergeAvailableBitfield" "available[index >> 3]")
  string(FIND "${torrents_header_source}" "${required}" torrents_header_contract)
  if(torrents_header_contract EQUAL -1)
    message(FATAL_ERROR "Torrent availability merge contract missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/tui/main.cpp" tui_main_source)
foreach(required IN ITEMS "TorrentRunState ClassifyTorrentStatus (std::string_view status)"
    "{ \"queued-verify\", TorrentRunState::Queued }" "case TorrentRunState::Unknown:")
  string(FIND "${tui_main_source}" "${required}" tui_status_contract)
  if(tui_status_contract EQUAL -1)
    message(FATAL_ERROR "TUI torrent status must use the closed token classifier: ${required}")
  endif()
endforeach()

# OpenBSD pledge policies must never grant exec or error. The names are
# absent from the promise table and rejected by the builder, parser and
# applier; the supervisor only promotes pre-created workers.
file(READ "${PROJECT_ROOT}/privsep/OpenBSDSandbox.cpp" openbsd_policy_source)
foreach(required IN ITEMS
    "constexpr std::string_view FORBIDDEN_PLEDGE_PROMISES[] = { \"exec\", \"error\" };"
    "if (IsForbiddenPledgePromiseName (token))"
    "storage broker role is disabled: it requires the forbidden exec promise")
  string(FIND "${openbsd_policy_source}" "${required}" openbsd_forbidden_contract)
  if(openbsd_forbidden_contract EQUAL -1)
    message(FATAL_ERROR "OpenBSD pledge must reject exec/error: ${required}")
  endif()
endforeach()
if(openbsd_policy_source MATCHES "AppendPromise \\(policy\\.pledge, \"(exec|error)\"\\)")
  message(FATAL_ERROR "OpenBSD policy builder must never append exec or error")
endif()
if(openbsd_policy_source MATCHES "add \\(\"(exec|error)\"\\)")
  message(FATAL_ERROR "OpenBSD pledge window must never add exec or error")
endif()
file(READ "${PROJECT_ROOT}/privsep/Supervisor.cpp" openbsd_supervisor_source)
if(openbsd_supervisor_source MATCHES "AppendPromise \\(policy\\.pledge, \"(exec|error)\"")
  message(FATAL_ERROR "OpenBSD supervisor must never append exec or error")
endif()
foreach(required IN ITEMS "reserveWorker" "ForbidProcessCreation ();"
    "pre-created log reserve exhausted"
    "std::this_thread::sleep_for (*delay);"
    "isolated log worker requires syslog or a file path")
  string(FIND "${openbsd_supervisor_source}" "${required}" supervisor_reserve_contract)
  if(supervisor_reserve_contract EQUAL -1)
    message(FATAL_ERROR "OpenBSD supervisor must use a pre-created reserve: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/daemon/UnixDaemon.cpp" openbsd_daemon_source)
foreach(required IN ITEMS "BuildOpenBSDPledgePromises (i2p::privsep::OpenBSDPledgePhase::Startup"
    "Daemon: first pledge:" "Daemon: runtime pledge:")
  string(FIND "${openbsd_daemon_source}" "${required}" openbsd_daemon_contract)
  if(openbsd_daemon_contract EQUAL -1)
    message(FATAL_ERROR "OpenBSD first/runtime pledge missing: ${required}")
  endif()
endforeach()
if(openbsd_daemon_source MATCHES "execWorkers|credentialDrop")
  message(FATAL_ERROR "OpenBSD core must not request exec or credential-drop pledges")
endif()
string(FIND "${openbsd_daemon_source}" "if (usePledge || useUnveil)" openbsd_barrier_condition)
string(FIND "${openbsd_daemon_source}" "i2p::privsep::ForbidProcessCreation ();" openbsd_barrier_call)
if(openbsd_barrier_condition EQUAL -1 OR openbsd_barrier_call LESS openbsd_barrier_condition)
  message(FATAL_ERROR "OpenBSD process-creation barrier must track the active runtime sandbox")
endif()

# Both core pledge phases use the same pinned null execpromises value.
foreach(required IN ITEMS
    "pledge (startupPromises.c_str (), i2p::privsep::OPENBSD_PLEDGE_EXECPROMISES)"
    "pledge (pledgePromises.c_str (), i2p::privsep::OPENBSD_PLEDGE_EXECPROMISES)")
  string(FIND "${openbsd_daemon_source}" "${required}" core_pledge_contract)
  if(core_pledge_contract EQUAL -1)
    message(FATAL_ERROR "Core pledge must pin null execpromises: ${required}")
  endif()
endforeach()

# Promotion must not erase a successor's per-address handshake slot.
string(FIND "${ntcp2_source}" "bool NTCP2Server::AddNTCP2Session" ntcp2_add_begin)
string(FIND "${ntcp2_source}" "void NTCP2Server::RemoveNTCP2Session" ntcp2_add_end)
math(EXPR ntcp2_add_length "${ntcp2_add_end} - ${ntcp2_add_begin}")
string(SUBSTRING "${ntcp2_source}" ${ntcp2_add_begin} ${ntcp2_add_length} ntcp2_add_source)
if(NOT ntcp2_add_source MATCHES "pending->second == session"
    OR ntcp2_add_source MATCHES "m_PendingIncomingSessions.erase \\(session->")
  message(FATAL_ERROR "NTCP2 promotion must release only its own pending slot")
endif()

# Reuse this registered source-contract lane for completion ownership.
include("${PROJECT_ROOT}/tests/check-torrent-completion-lifetime.cmake")

# Retiring a transient document grant must share mapping authority.
foreach(required IN ITEMS "acquireTemporaryGrant" "releaseTemporaryGrant"
    "new MappingAuthority(temporaryGrants::drain)"
    "temporaryGrants.acquire" "temporaryGrants.retire"
    "temporaryGrants.deferRelease")
  string(FIND "${grant_source}" "${required}" transient_grant_contract)
  if(transient_grant_contract EQUAL -1)
    message(FATAL_ERROR "SAF transient grant authority missing: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafGrantLeases.java" lease_source)
foreach(required IN ITEMS "MAX_LEASES = 32" "MAX_URI_LENGTH = 8192"
    "token.owner == this" "compareAndSet(false, true)"
    "int missing = requested & ~retained.getAsInt();"
    "entry.ownedModes |= missing" "entry.ownedModes |= modes"
    "!entry.mapped.getAsBoolean()" "entry.release.accept(entry.ownedModes)")
  string(FIND "${lease_source}" "${required}" lease_contract)
  if(lease_contract LESS 0)
    message(FATAL_ERROR "SAF lease authority missing: ${required}")
  endif()
endforeach()

include("${PROJECT_ROOT}/tests/check-datastorage-reply-authority.cmake")

file(READ "${PROJECT_ROOT}/libi2pd/util.cpp" runnable_source)
file(READ "${PROJECT_ROOT}/libi2pd/util.h" runnable_header)
foreach(required IN ITEMS "m_RunWork.emplace (m_Service.get_executor ());"
    "m_RunWork.reset ();" "m_Service.run ();\n\t\t\t\tbreak;")
  string(FIND "${runnable_source}" "${required}" runnable_contract)
  if(runnable_contract LESS 0)
    message(FATAL_ERROR "RunnableService idle/drain authority missing: ${required}")
  endif()
endforeach()
if(NOT runnable_header MATCHES "std::optional<WorkGuard> m_RunWork")
  message(FATAL_ERROR "RunnableService must own its per-run work guard")
endif()

include("${PROJECT_ROOT}/tests/check-ntp-executor-lifecycle.cmake")

string(REGEX MATCHALL "TorrentSafStorage[.]acquireTemporaryGrant[(]" lease_permanent_acquisitions "${android_router_service}")
string(REGEX MATCHALL "TorrentSafStorage[.]acquireTransientGrant[(]" lease_transient_acquisitions "${android_router_service}")
list(LENGTH lease_permanent_acquisitions lease_permanent_count)
list(LENGTH lease_transient_acquisitions lease_transient_count)
math(EXPR lease_acquisition_count "${lease_permanent_count} + ${lease_transient_count}")
if(NOT lease_acquisition_count EQUAL 3)
  message(FATAL_ERROR "SAF import/create/export must all use temporary or transient grant leases")
endif()
string(REGEX MATCHALL "TorrentSafStorage[.]releaseTemporaryGrant[(]" lease_releases "${android_router_service}")
list(LENGTH lease_releases lease_release_count)
if(NOT lease_release_count EQUAL 3)
  message(FATAL_ERROR "SAF import/create/export must all release temporary grant leases")
endif()
string(FIND "${grant_source}" "acquireTransientGrant" transient_acquire_contract)
if(transient_acquire_contract EQUAL -1)
  message(FATAL_ERROR "SAF transient grant import acquisition is missing")
endif()

# Handler admission generations, executor-serialized teardown and the
# Android router-process/SAF ownership boundaries are compile-free
# contracts for concurrent lifecycle fixes.
file(READ "${PROJECT_ROOT}/libi2pd_client/I2PService.cpp" service_source)
foreach(required IN ITEMS
    "m_HandlerGeneration"
    "bool AddHandler (std::shared_ptr<I2PServiceHandler> conn, uint64_t generation);"
    "GetAdmissionGeneration")
  string(FIND "${service_header}" "${required}" service_generation_contract)
  if(service_generation_contract EQUAL -1)
    message(FATAL_ERROR "I2PService handler generation contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "conn->SetAdmissionGeneration (m_HandlerGeneration);"
    "service.stopped () || service.get_executor ().running_in_this_thread ()"
    "!destination->IsExecutorRunning ()"
    "boost::asio::post (service,"
    "future.wait_for (std::chrono::seconds (STOP_ON_SERVICE_TIMEOUT))")
  string(FIND "${service_source}" "${required}" service_teardown_contract)
  if(service_teardown_contract EQUAL -1)
    message(FATAL_ERROR "I2PService handler teardown contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "AddHandler (connection, GetAdmissionGeneration ())"
    "AddHandler (forwarder, GetAdmissionGeneration ())")
  string(FIND "${http_proxy}\n${socks}" "${required}" handover_generation_contract)
  if(handover_generation_contract EQUAL -1)
    message(FATAL_ERROR "HTTP/SOCKS handover must pass the admission generation: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/libi2pd/RouterContext.cpp" router_context_source)
file(READ "${PROJECT_ROOT}/libi2pd/RouterInfo.cpp" router_info_source)
foreach(required IN ITEMS
    "CloneAddresses ()"
    "InstallAddresses (std::move (addresses));"
    "PublishNTCP2AddressSnapshotLocked"
    "ClearSSU2Introducers")
  string(FIND "${router_context_source}" "${required}" router_cow_contract)
  if(router_cow_contract EQUAL -1)
    message(FATAL_ERROR "RouterContext copy-on-write contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "m_Service.stop ();"
    "m_Thread->join ();"
    "while (m_Service.poll () > 0)")
  string(FIND "${control}" "${required}" control_stop_contract)
  if(control_stop_contract EQUAL -1)
    message(FATAL_ERROR "I2PControl stop ordering contract missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/RouterControlEndpoint.java"
  android_control_endpoint)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/SetupPolicy.java"
  android_setup_policy)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/MainActivity.java"
  android_main_activity)
foreach(required IN ITEMS
    "case SETUP -> service.readSetupState(result);"
    "mayReplaceControl(activeOwner, owner)"
    "prepareExportGrant(exports, token, owner, text, length, documentId,"
    "observedDocumentId(uri, signal,")
  string(FIND "${android_control_endpoint}\n${android_saf_broker}"
    "${required}" android_new_contract)
  if(android_new_contract EQUAL -1)
    message(FATAL_ERROR "Android control/SAF lifecycle contract missing: ${required}")
  endif()
endforeach()
if(android_setup_policy MATCHES "\"router_state\""
    OR android_main_activity MATCHES "\"router_state\"")
  message(FATAL_ERROR "UI process must not read or write authoritative router_state")
endif()
string(FIND "${android_setup_policy}" "existingRunState" android_setup_contract)
if(android_setup_contract EQUAL -1)
  message(FATAL_ERROR "SetupPolicy must accept the router-process setup decision")
endif()

# Replacing a completed StopCompletion while holding its own mutex destroys
# a locked std::mutex and leaves the unlock touching freed memory. Keep the
# retired owner alive until after the lock scope, then destroy it unlocked.
string(FIND "${torrents_tunnel}" "bool TorrentsTunnel::ClaimStopCompletion" claim_begin)
string(FIND "${torrents_tunnel}" "TorrentsTunnel::WaitForStopCompletion" claim_end)
if(claim_begin EQUAL -1 OR claim_end EQUAL -1 OR claim_end LESS claim_begin)
  message(FATAL_ERROR "Missing TorrentsTunnel::ClaimStopCompletion contract")
endif()
string(SUBSTRING "${torrents_tunnel}" ${claim_begin} ${claim_end} claim_body)
string(FIND "${claim_body}" "std::shared_ptr<StopCompletion> retired;" retired_position)
string(FIND "${claim_body}" "retired = std::move (m_StopCompletion);" move_position)
string(FIND "${claim_body}" "completionLock (m_StopCompletion->mutex)" lock_position)
if(retired_position EQUAL -1 OR move_position EQUAL -1 OR lock_position EQUAL -1
    OR retired_position GREATER lock_position OR move_position LESS lock_position)
  message(FATAL_ERROR "ClaimStopCompletion must declare the retired owner before taking its mutex")
endif()
string(SUBSTRING "${claim_body}" ${move_position} -1 after_move)
string(FIND "${after_move}" "m_StopCompletion = std::make_shared<StopCompletion> ();"
  replacement_position)
if(replacement_position EQUAL -1)
  message(FATAL_ERROR "ClaimStopCompletion must replace the retired handshake after moving it out")
endif()

# Storage and SSU2 callback retirement use shared ownership so an object
# containing a mutex is not destroyed while another path holds or waits on
# its lock. Keep the snapshot/retired-local shapes explicit.
foreach(required IN ITEMS
    "std::shared_ptr<AddressBookStorage> m_Storage;"
    "retiredStorage = std::move (m_Storage);"
    "storage = m_Storage;")
  string(FIND "${addressbook_header}\n${addressbook_source}" "${required}" addressbook_storage_contract)
  if(addressbook_storage_contract EQUAL -1)
    message(FATAL_ERROR "AddressBook storage lifetime contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "retired = std::exchange (m_OnEstablished, nullptr);"
    "retired = std::exchange (m_OnEstablished, std::move (e));")
  string(FIND "${ssu2_session}\n${ssu2_session_header}" "${required}" ssu2_callback_contract)
  if(ssu2_callback_contract EQUAL -1)
    message(FATAL_ERROR "SSU2 on-established retirement contract missing: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/libi2pd/SecureBytes.h" secure_bytes)
file(READ "${PROJECT_ROOT}/libi2pd/Identity.h" identity_header)
file(READ "${PROJECT_ROOT}/libi2pd/CryptoKey.h" crypto_key_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/I2PTunnelHTTP.h" i2ptunnel_http_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/I2PTunnel.cpp" i2ptunnel_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/AddressBook.cpp" addressbook_source_new)
file(READ "${PROJECT_ROOT}/privsep/Protocol.h" privsep_protocol)
file(READ "${PROJECT_ROOT}/libi2pd/PersistentStorage.h" persistent_storage_header)
foreach(required IN ITEMS
    "OPENSSL_cleanse (m_Data.get (), m_Capacity)"
    "WipeAndRelease")
  string(FIND "${secure_bytes}" "${required}" secure_bytes_contract)
  if(secure_bytes_contract EQUAL -1)
    message(FATAL_ERROR "SecureBytes capacity-wipe contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "SecureBytes m_SigningPrivateKey"
    "SecureBytes m_OfflineSignature"
    "SecureBytes m_Buf")
  string(FIND "${identity_header}" "${required}" identity_secret_contract)
  if(identity_secret_contract EQUAL -1)
    message(FATAL_ERROR "Identity secure-key ownership contract missing: ${required}")
  endif()
endforeach()
string(FIND "${crypto_key_header}" "i2p::SecureBytes priv" local_key_contract)
if(local_key_contract EQUAL -1)
  message(FATAL_ERROR "LocalEncryptionKey must own its private scalar in SecureBytes")
endif()
string(FIND "${destination_header}" "SecureBytes m_LeaseSetSecret" lease_secret_contract)
if(lease_secret_contract EQUAL -1)
  message(FATAL_ERROR "Destination lease-set secret must use SecureBytes")
endif()
foreach(required IN ITEMS
    "StreamingAccessPolicy"
    "ParseStreamingAccessPolicy"
    "ConfigureStreamingGlobalBlacklist")
  string(FIND "${streaming_header}" "${required}" streaming_access_contract)
  if(streaming_access_contract EQUAL -1)
    message(FATAL_ERROR "Streaming access-policy contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ApplyStreamingAdmissionOptions"
    "ParseStreamingAccessPolicy")
  string(FIND "${destination}" "${required}" destination_access_contract)
  if(destination_access_contract EQUAL -1)
    message(FATAL_ERROR "Destination streaming admission contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ResetRejectionAction ()"
    "StreamRejectionReason")
  string(FIND "${i2ptunnel_source}\n${streaming_header}" "${required}" i2ptunnel_streaming_contract)
  if(i2ptunnel_streaming_contract EQUAL -1)
    message(FATAL_ERROR "Server-tunnel streaming policy integration missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "I2PHTTPServerSession"
    "HeaderOutput ()"
    "Trailing ()"
    "RequestKeepAliveEligible")
  string(FIND "${i2ptunnel_http_header}" "${required}" http_keepalive_contract)
  if(http_keepalive_contract EQUAL -1)
    message(FATAL_ERROR "HTTP server keep-alive state machine contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MAX_SUBSCRIPTION_REDIRECTS = 5"
    "ResolveSubscriptionRedirect"
    "CreateSubscriptionTLSContext")
  string(FIND "${addressbook_header}\n${addressbook_source_new}" "${required}" subscription_tls_contract)
  if(subscription_tls_contract EQUAL -1)
    message(FATAL_ERROR "Subscription TLS/redirect contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "SSL_CTX_set_min_proto_version"
    "SSL_set_tlsext_host_name"
    "subscription TLS trust anchor is invalid")
  string(FIND "${addressbook_source_new}" "${required}" subscription_tls_source_contract)
  if(subscription_tls_source_contract EQUAL -1)
    message(FATAL_ERROR "Subscription TLS source contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "PROTOCOL_VERSION = 8"
    "RouterStorageReadRequest = 46"
    "RouterStorageReadReply = 47"
    "DataStorageListRequest = 48"
    "DataStorageListReply = 49"
    "MAX_PRIVATE_INPUT_SELECTOR_SIZE = 96"
    "MAX_PRIVATE_INPUT_REQUEST_SIZE"
    "MAX_PRIVATE_INPUT_REPLY_SIZE"
    "MAX_DATA_STORAGE_LIST_ENTRIES = 1024"
    "EncodeReadPrivateInput"
    "DecodeReadPrivateInput"
    "EncodeDataStorageListRequest"
    "DecodeDataStorageListRequest"
    "EncodeDataStorageListReply"
    "DecodeDataStorageListReply")
  string(FIND "${privsep_protocol}" "${required}" router_read_contract)
  if(router_read_contract EQUAL -1)
    message(FATAL_ERROR "Router storage read/Protocol v8 contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "StorageArtifact::I2PControlCredential"
    "I2P_CONTROL_CREDENTIAL_LEAF"
    "I2P_CONTROL_CREDENTIAL_ABSENT"
    "SybilBlocklist = 15"
    "SybilReport = 16"
    "SYBIL_STORAGE_DIR"
    "SYBIL_STORAGE_BLOCKLIST_LEAF"
    "SYBIL_STORAGE_BLOCKLIST_MAX = 1024 * 1024"
    "SYBIL_STORAGE_BLOCKLIST_ABSENT = \"SYB0\""
    "SYBIL_STORAGE_REPORT_MAX = 1024 * 1024"
    "SYBIL_STORAGE_REPORT_LIST_LIMIT = 1024"
    "SYBIL_STORAGE_REPORT_SCAN_LIMIT = 4096"
    "MAX_PRIVATE_INPUT_LIMIT = 1024 * 1024"
    "ArtifactLister"
    "ListSybilReports"
    "ParseSybilStorageReportEpoch"
    "FormatSybilStorageReportName")
  string(FIND "${persistent_storage_header}" "${required}" credential_artifact_contract)
  if(credential_artifact_contract EQUAL -1)
    message(FATAL_ERROR "Persistent storage v8/Sybil artifact contract missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd/PrivateInput.h" private_input_header)
file(READ "${PROJECT_ROOT}/privsep/DataStorage.h" data_storage_header)
file(READ "${PROJECT_ROOT}/privsep/DataStorage.cpp" data_storage_source)
foreach(required IN ITEMS
    "SplitPrivateInputName"
    "OpenPrivateInputDirectory"
    "MAX_PRIVATE_INPUT_LIMIT")
  string(FIND "${private_input_header}" "${required}" private_input_contract)
  if(private_input_contract EQUAL -1)
    message(FATAL_ERROR "Private input nested-path/max-limit contract missing: ${required}")
  endif()
endforeach()
# PrivateInput owns direct leaf reads. Require independent evidence
# for each platform and reject a stored absence marker in both modes.
string(REGEX REPLACE "\n[ \t]+" "\n" sybil_direct "${private_input_header}")
string(REGEX REPLACE "\n[ \t]+" "\n" sybil_worker "${data_storage_source}")
foreach(condition IN ITEMS
    "sybilBlocklist && GetLastError () == ERROR_FILE_NOT_FOUND"
    "file < 0 && errno == ENOENT && sybilBlocklist")
  string(FIND "${sybil_direct}"
    "if (${condition})\nreturn consume (i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT)"
    sybil_absent_leaf)
  string(FIND "${sybil_direct}"
    "if (${condition}) return consume (i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT)"
    sybil_absent_inline)
  if(sybil_absent_leaf EQUAL -1 AND sybil_absent_inline EQUAL -1)
    message(FATAL_ERROR "Direct Sybil absence contract missing: ${condition}")
  endif()
endforeach()
foreach(required IN ITEMS
    "sybilBlocklist && used == i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT.size ()"
    "i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT.begin ()))\ninvalid ()")
  string(FIND "${sybil_direct}" "${required}" sybil_marker_guard)
  if(sybil_marker_guard EQUAL -1)
    message(FATAL_ERROR "Direct Sybil marker rejection missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ListReports"
    "ListSybilReports")
  string(FIND "${data_storage_header}\n${persistent_storage_header}" "${required}" data_storage_list_contract)
  if(data_storage_list_contract EQUAL -1)
    message(FATAL_ERROR "Data storage list contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "!decodedRead || decodedRead->generation != generation"
    "DataStorageListRequest"
    "DataStorageListReply"
    "ListSybilReportsInDirectory"
    "equalsAbsent (i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT))\nreturn false"
    "ArtifactSubdirectory"
    "ParseSybilStorageReportEpoch")
  string(FIND "${sybil_worker}" "${required}" data_storage_source_list_contract)
  if(data_storage_source_list_contract EQUAL -1)
    message(FATAL_ERROR "Data storage list/artifact source contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "DirectListSybilReports"
    "OpenDirectChildDirectory"
    "ListSybilReports (std::vector<uint64_t> & epochs, bool & truncated)")
  string(FIND "${persistent_storage_source}" "${required}" persistent_storage_list_source_contract)
  if(persistent_storage_list_source_contract EQUAL -1)
    message(FATAL_ERROR "Direct Sybil storage/list contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "TRACKER_HTTP_CONNECT_TIMEOUT = 45"
    "DATAGRAM_TRACKER_MAX_WAIT = 60 * 1000"
    "DatagramTrackerResendTimeout"
    "TrackerHttpPhase")
  string(FIND "${torrents_tunnel_header}" "${required}" tracker_deadline_contract)
  if(tracker_deadline_contract EQUAL -1)
    message(FATAL_ERROR "Tracker deadline contract missing: ${required}")
  endif()
endforeach()
string(FIND "${torrents_header}" "MAX_PEER_METADATA_SIZE = MAX_NUM_TORRENT_PIECES * 20 * 5 / 4"
  peer_metadata_contract)
if(peer_metadata_contract EQUAL -1)
  message(FATAL_ERROR "BEP 9 peer metadata ceiling must match Java 2.14.1")
endif()
foreach(required IN ITEMS
    "BuildTorrentInitPlan"
    "CommitTorrentInitPlan"
    "SetTorrentInitCapacity")
  string(FIND "${torrents_tunnel_header}\n${torrents_tunnel}" "${required}" torrent_init_contract)
  if(torrent_init_contract EQUAL -1)
    message(FATAL_ERROR "Torrent init disk/service split contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "CONFIG-PREVIEW"
    "CONFIG-APPLY"
    "ParseConfigValue")
  string(FIND "${tui_protocol}\n${tui_server_common}" "${required}" live_config_contract)
  if(live_config_contract EQUAL -1)
    message(FATAL_ERROR "Live-config preview/apply contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "PrepareConfigApply"
    "ConfigApplyOutcome::Noop"
    "ParseConfigValue")
  string(FIND "${tui_server_common}" "${required}" live_config_apply_contract)
  if(live_config_apply_contract EQUAL -1)
    message(FATAL_ERROR "Live-config apply contract missing: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/libi2pd/SybilAnalysis.h" sybil_header)
file(READ "${PROJECT_ROOT}/libi2pd/SybilAnalysis.cpp" sybil_source)
file(READ "${PROJECT_ROOT}/daemon/SybilService.h" sybil_service_header)
file(READ "${PROJECT_ROOT}/daemon/SybilService.cpp" sybil_service_source)
file(READ "${PROJECT_ROOT}/libi2pd/DestinationNegativeCache.h" negative_cache_header)
file(READ "${PROJECT_ROOT}/libi2pd/DestinationNegativeCache.cpp" negative_cache_source)
file(READ "${PROJECT_ROOT}/libi2pd/Identicon.h" identicon_header)
file(READ "${PROJECT_ROOT}/libi2pd/Identicon.cpp" identicon_source)
foreach(required IN ITEMS
    "SYBIL_MAX_ROUTERS = 4000"
    "SYBIL_MAX_REPORT_ENTRIES = 256"
    "SYBIL_MAX_REASONS_PER_ROUTER = 16"
    "SYBIL_MIN_BLOCK_POINTS = 12.01"
    "VerifiedKnownKey")
  string(FIND "${sybil_header}" "${required}" sybil_contract)
  if(sybil_contract EQUAL -1)
    message(FATAL_ERROR "Sybil analysis bound/status contract missing: ${required}")
  endif()
endforeach()
string(REGEX MATCH "<a[ >]|href=|script" sybil_html "${sybil_source}")
if(sybil_html)
  message(FATAL_ERROR "Sybil analysis reasons must stay plain text without HTML anchors")
endif()
foreach(required IN ITEMS
    "std::jthread m_Thread"
    "RequestRun"
    "ComputeInitialDelayMs"
    "SybilService::ComputeScheduledDelayMs"
    "return ComputeScheduledDelayMs (config, uptimeMs, nowMs)"
    "latestPersistedReportMs"
    "persistReports"
    "loadBlocklist"
    "persistBlocklist"
    "m_PersistReport"
    "m_PersistBlocklist"
    "IsStopped"
    "Sybil: Report persistence failed"
    "Sybil: Blocklist persistence failed"
    "m_Stopped")
  string(FIND "${sybil_service_header}\n${sybil_service_source}" "${required}" sybil_service_contract)
  if(sybil_service_contract EQUAL -1)
    message(FATAL_ERROR "Sybil service lifecycle contract missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd/Config.cpp" sybil_config_source)
foreach(required IN ITEMS
    "sybil.persistreports"
    "sybil.retentionhours"
    "sybil.loadblocklist"
    "sybil.persistblocklist")
  string(FIND "${sybil_config_source}" "${required}" sybil_config_contract)
  if(sybil_config_contract EQUAL -1)
    message(FATAL_ERROR "Sybil persistence config option missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MAX_TRANSIENT_ENTRIES = 256"
    "MAX_BAD_DESTINATIONS = 128"
    "CLEANUP_WINDOW_MS = 2 * 60 * 1000"
    "RecordBadDestination")
  string(FIND "${negative_cache_header}" "${required}" negative_cache_contract)
  if(negative_cache_contract EQUAL -1)
    message(FATAL_ERROR "Destination negative-cache bound contract missing: ${required}")
  endif()
endforeach()
string(REGEX MATCH "ofstream|filesystem|fopen|socket[(]" negative_cache_io "${negative_cache_source}")
if(negative_cache_io)
  message(FATAL_ERROR "Destination negative cache must stay memory-only")
endif()
foreach(required IN ITEMS
    "m_NegativeCache"
    "IsSuppressed (dest, nowMono)"
    "RecordBadDestination")
  string(FIND "${destination_header_leaseset}\n${destination_source_leaseset}" "${required}" negative_cache_integration)
  if(negative_cache_integration EQUAL -1)
    message(FATAL_ERROR "Destination negative-cache integration missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "SERVICE-SET"
    "SYBIL-RUN"
    "SYBIL"
    "ParseAdminServiceId")
  string(FIND "${tui_protocol}" "${required}" runtime_service_protocol)
  if(runtime_service_protocol EQUAL -1)
    message(FATAL_ERROR "Runtime-service/Sybil protocol contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "runtime.service"
    "SetSybilProviders"
    "BuildSybil")
  string(FIND "${tui_server_common}" "${required}" runtime_service_status)
  if(runtime_service_status EQUAL -1)
    message(FATAL_ERROR "Runtime-service/Sybil status contract missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/RuntimeAdminPolicy.java" android_runtime_policy)
foreach(required IN ITEMS
    "runtime-services"
    "service-set"
    "sybil-run"
    "SubmitServiceSet"
    "RuntimeServicesPage"
    "SybilPage")
  string(FIND "${android_jni}" "${required}" android_runtime_jni_contract)
  if(android_runtime_jni_contract EQUAL -1)
    message(FATAL_ERROR "Android runtime/Sybil JNI contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "validServiceSet"
    "validSybilLimit"
    "parseRuntimeServices"
    "parseSybil"
    "MAX_SYBIL_ROWS = 8"
    "SYBIL_MAX_REASONS = 16")
  string(FIND "${android_runtime_policy}" "${required}" android_runtime_policy_contract)
  if(android_runtime_policy_contract EQUAL -1)
    message(FATAL_ERROR "Android runtime/Sybil policy contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "The MIT License"
    "OpenBSD: key.c"
    "IDENTICON_MAX_SVG_BYTES = 16 * 1024"
    "RANDOMART_MAX_OUTPUT_BYTES = 4096")
  string(FIND "${identicon_header}\n${identicon_source}" "${required}" identicon_contract)
  if(identicon_contract EQUAL -1)
    message(FATAL_ERROR "Renderer provenance/bound contract missing: ${required}")
  endif()
endforeach()
string(REGEX MATCH "<script|<foreignObject|href=|xlink:" identicon_active "${identicon_source}")
if(identicon_active)
  message(FATAL_ERROR "Identicon renderer must not emit active SVG content")
endif()

file(READ "${PROJECT_ROOT}/libi2pd/TuiProtocol.h" identity_art_protocol)
file(READ "${PROJECT_ROOT}/daemon/TuiServerCommon.cpp" identity_art_daemon)
file(READ "${PROJECT_ROOT}/tui/main.cpp" identity_art_tui)
foreach(required IN ITEMS
    "IDENTITY-ART"
    "IDENTITY_ART_LINE_COUNT = 11"
    "IDENTITY_ART_LINE_COLUMNS = 19"
    "IDENTITY_ART_MAX_RENDERED_BYTES = 4096"
    "IDENTITY_ART_MAX_RESPONSE_BYTES = 8 * 1024"
    "IdentityArtSubject"
    "IsPublicIdentityArtServiceKind"
    "EncodeIdentityArtPayload"
    "ParseIdentityArtPayload"
    "IdentityArtFits"
    "art.subject"
    "art.line.")
  string(FIND "${identity_art_protocol}" "${required}" identity_art_protocol_contract)
  if(identity_art_protocol_contract EQUAL -1)
    message(FATAL_ERROR "Identity-art TUI protocol contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ResolveIdentityArtRouterHash"
    "ResolveIdentityArtServiceHash"
    "BuildIdentityArt"
    "RenderRandomArt"
    "\"SHA\", 256, false, { }"
    "IsPublicIdentityArtServiceKind"
    "RequestType::IdentityArt")
  string(FIND "${identity_art_daemon}" "${required}" identity_art_daemon_contract)
  if(identity_art_daemon_contract EQUAL -1)
    message(FATAL_ERROR "Identity-art daemon contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "LoadIdentityArt"
    "DrawIdentityArt"
    "IDENTITY-ART router"
    "IDENTITY-ART service "
    "Visual aid only, not identity proof"
    "IdentityArtDisplayLine"
    "IdentityArtFits")
  string(FIND "${identity_art_tui}" "${required}" identity_art_tui_contract)
  if(identity_art_tui_contract EQUAL -1)
    message(FATAL_ERROR "Identity-art TUI presentation contract missing: ${required}")
  endif()
endforeach()
string(REGEX MATCH "RenderIdenticonSvg|<svg|android\\.webkit\\.WebView|new[ \t\r\n]+WebView" identity_art_active "${identity_art_daemon}\n${identity_art_tui}")
if(identity_art_active)
  message(FATAL_ERROR "Identity-art terminal path must not render active SVG/HTML")
endif()
foreach(required IN ITEMS
    "IDENTITY-ICON"
    "IDENTITY_ICON_SIZE = 128"
    "IDENTITY_ICON_PATCH_COUNT = 9"
    "IdentityIconResponse"
    "EncodeIdentityIconPayload"
    "ParseIdentityIconPayload")
  string(FIND "${identity_art_protocol}" "${required}" identity_icon_protocol_contract)
  if(identity_icon_protocol_contract EQUAL -1)
    message(FATAL_ERROR "Identity-icon TUI protocol contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "BuildIdentityIcon"
    "JavaArraysHashCode"
    "DescribeIdenticon"
    "DescribeIdenticonPatch"
    "RequestType::IdentityIcon"
    "identity icon unavailable")
  string(FIND "${identity_art_daemon}" "${required}" identity_icon_daemon_contract)
  if(identity_icon_daemon_contract EQUAL -1)
    message(FATAL_ERROR "Identity-icon daemon contract missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/android/app/src/main/cpp/i2pd_android.cpp" identity_art_android_jni)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/IdenticonView.java" identity_icon_view)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/RuntimeAdminFragment.java" identity_art_android_fragment)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/RuntimeAdminPolicy.java" identity_art_android_policy)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/RouterControlOp.java" identity_art_android_op)
foreach(required IN ITEMS
    "case Type::IdentityArt:"
    "case Type::IdentityIcon:")
  string(FIND "${identity_art_android_jni}" "${required}" identity_icon_jni_contract)
  if(identity_icon_jni_contract EQUAL -1)
    message(FATAL_ERROR "Android identity visual JNI admission missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "IDENTITY-(ART|ICON) router"
    "IDENTITY-(ART|ICON) service [0-9a-f]{32}")
  string(FIND "${identity_art_android_op}" "${required}" identity_icon_op_contract)
  if(identity_icon_op_contract EQUAL -1)
    message(FATAL_ERROR "Android identity visual allowlist missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "record IdentityArt"
    "record IdentityIcon"
    "record IdentityIconPatch"
    "static IdentityArt identityArt(String raw)"
    "static IdentityIcon identityIcon(String raw)")
  string(FIND "${identity_art_android_policy}" "${required}" identity_icon_policy_contract)
  if(identity_icon_policy_contract EQUAL -1)
    message(FATAL_ERROR "Android identity visual parser missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "IDENTITY-ICON service "
    "IDENTITY-ART service "
    "IdenticonView"
    "setHorizontallyScrolling(true)"
    "identity_art_trust_note")
  string(FIND "${identity_art_android_fragment}" "${required}" identity_icon_fragment_contract)
  if(identity_icon_fragment_contract EQUAL -1)
    message(FATAL_ERROR "Android identity visual UI contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "Canvas"
    "Path"
    "onDraw")
  string(FIND "${identity_icon_view}" "${required}" identity_icon_view_contract)
  if(identity_icon_view_contract EQUAL -1)
    message(FATAL_ERROR "Android Identicon Canvas view contract missing: ${required}")
  endif()
endforeach()
string(REGEX MATCH "android\\.webkit\\.WebView|new[ \t\r\n]+WebView|RenderIdenticonSvg|<svg" identity_icon_active "${identity_icon_view}\n${identity_art_android_fragment}")
if(identity_icon_active)
  message(FATAL_ERROR "Android identity visuals must not use WebView/SVG/HTML")
endif()
# Matcher self-check: prose mentions are allowed, real code forms fail.
string(REGEX MATCH "android\\.webkit\\.WebView|new[ \t\r\n]+WebView" identity_icon_prose "No embedded browser is used")
if(identity_icon_prose)
  message(FATAL_ERROR "Identity visual matcher must ignore prose comments")
endif()
string(REGEX MATCH "android\\.webkit\\.WebView|new[ \t\r\n]+WebView" identity_icon_import "import android.webkit.WebView;")
string(REGEX MATCH "android\\.webkit\\.WebView|new[ \t\r\n]+WebView" identity_icon_ctor "final View v = new WebView (context);")
if(NOT identity_icon_import OR NOT identity_icon_ctor)
  message(FATAL_ERROR "Identity visual matcher must reject real WebView code")
endif()
string(REGEX MATCH "RenderIdenticonSvg|<svg" identity_icon_svg_probe "<svg viewBox='0 0 1 1'>")
if(NOT identity_icon_svg_probe)
  message(FATAL_ERROR "Identity visual matcher must reject active SVG")
endif()
foreach(resource IN ITEMS
    "android/app/src/main/res/values/strings.xml"
    "android/app/src/main/res/values-es/strings.xml"
    "android/app/src/main/res/values-ru/strings.xml"
    "android/app/src/main/res/values-zh-rCN/strings.xml")
  file(READ "${PROJECT_ROOT}/${resource}" identity_art_strings)
  foreach(required IN ITEMS
      "identity_icon_title"
      "identity_icon_unavailable"
      "identity_icon_accessibility"
      "identity_art_title"
      "identity_art_hint"
      "identity_art_unavailable"
      "identity_art_accessibility"
      "identity_art_trust_note")
    string(FIND "${identity_art_strings}" "${required}" identity_art_string_contract)
    if(identity_art_string_contract EQUAL -1)
      message(FATAL_ERROR "Android identity visual string missing in ${resource}: ${required}")
    endif()
  endforeach()
endforeach()

file(READ "${PROJECT_ROOT}/libi2pd/TuiProtocol.h" torrent_create_protocol)
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsCreator.cpp" torrent_creator_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsTunnel.cpp" torrent_tunnel_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/Torrents.h" torrents_header_create)
file(READ "${PROJECT_ROOT}/libi2pd_client/Torrents.cpp" torrents_source_create)
foreach(required IN ITEMS
    "TORRENT-CREATE-V2"
    "TORRENT-CREATE-V3"
    "MAX_TORRENT_CREATE_PIECE_LENGTH = 64ULL * 1024 * 1024"
    "MAX_TORRENT_CREATE_COMMENT_BYTES = 1024"
    "MAX_TORRENT_CREATE_CREATED_BY_BYTES = 255"
    "MAX_TORRENT_CREATE_WEB_SEEDS = 32"
    "MAX_TORRENT_CREATE_WEB_SEED_LENGTH = 2048"
    "DecodeMetainfoHex"
    "invalid creation metadata"
    "invalid creation web seeds"
    "createWebSeeds")
  string(FIND "${torrent_create_protocol}" "${required}" torrent_create_contract)
  if(torrent_create_contract EQUAL -1)
    message(FATAL_ERROR "Torrent creation metadata protocol contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "invalid creation comment"
    "invalid creation created-by"
    "invalid creation date"
    "invalid creation web seeds"
    "metadata.creationDate = options.creationDate"
    "metadata.comment = options.comment"
    "metadata.webSeeds = options.webSeeds"
    "IsValidTorrentCreationWebSeeds")
  string(FIND "${torrent_creator_source}" "${required}" torrent_creator_contract)
  if(torrent_creator_contract EQUAL -1)
    message(FATAL_ERROR "Torrent creation metadata validation missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "invalid creation comment"
    "invalid creation created-by"
    "invalid creation web seeds"
    "GetSecondsSinceEpoch"
    "options.creationDate = creationDate"
    "options.comment = command.createComment"
    "options.webSeeds = command.createWebSeeds")
  string(FIND "${torrent_tunnel_source}" "${required}" torrent_admission_contract)
  if(torrent_admission_contract EQUAL -1)
    message(FATAL_ERROR "Torrent creation admission contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "GetCreationDate"
    "m_CreationDate"
    "else if (key == \"creation date\")"
    "IsValidTorrentCreationWebSeeds"
    "MAX_TORRENT_WEB_SEEDS = 32"
    "MAX_TORRENT_WEB_SEED_LENGTH = 2048"
    "MAX_TORRENT_TOP_LEVEL_EXTRA_BYTES = 16 * 1024"
    "url-list")
  string(FIND "${torrents_header_create}\n${torrents_source_create}" "${required}" torrent_date_contract)
  if(torrent_date_contract EQUAL -1)
    message(FATAL_ERROR "Torrent creation metadata contract missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/daemon/TuiServerCommon.cpp" torrent_create_daemon)
file(READ "${PROJECT_ROOT}/tui/main.cpp" torrent_create_tui)
foreach(required IN ITEMS
    "command.createWebSeeds = request->createWebSeeds"
    "RequestType::TorrentCreateV3")
  string(FIND "${torrent_create_daemon}" "${required}" torrent_create_daemon_contract)
  if(torrent_create_daemon_contract EQUAL -1)
    message(FATAL_ERROR "Torrent creation daemon propagation missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "TORRENT-CREATE-V3"
    "0 public 0 - - 0 "
    "webSeedCount webSeedURL")
  string(FIND "${torrent_create_tui}" "${required}" torrent_create_tui_contract)
  if(torrent_create_tui_contract EQUAL -1)
    message(FATAL_ERROR "Torrent creation TUI V3 contract missing: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/libi2pd/BlindCache.h" blind_cache_header)
file(READ "${PROJECT_ROOT}/libi2pd/BlindCache.cpp" blind_cache_source)
foreach(required IN ITEMS
    "MAX_ENTRIES = 64"
    "SecureBytes secret"
    "SecureBytes authKey"
    "secretRequired = false"
    "PERSISTED_MAX_FILE_SIZE = 64 * 1024"
    "PERSISTED_MAX_LINE_LENGTH = 2048"
    "SerializePersisted"
    "LoadPersisted"
    "StateRevision"
    "GetBySigningKey"
    "GetByDestinationHash"
    "GetByBlindedStoreHash"
    "Rollover")
  string(FIND "${blind_cache_header}" "${required}" blind_cache_contract)
  if(blind_cache_contract EQUAL -1)
    message(FATAL_ERROR "Blind cache bound/API contract missing: ${required}")
  endif()
endforeach()
string(REGEX MATCH "ofstream|fopen|socket[(]|LogPrint" blind_cache_io "${blind_cache_source}")
if(blind_cache_io)
  message(FATAL_ERROR "Blind cache codec must perform no file I/O and never log operands")
endif()
file(READ "${PROJECT_ROOT}/libi2pd/NetDb.cpp" blind_cache_netdb_validation)
foreach(required IN ITEMS
    "entry.secretRequired"
    "key->RequiresSecret () != entry.secretRequired")
  string(FIND "${blind_cache_netdb_validation}" "${required}" blind_cache_netdb_validation_contract)
  if(blind_cache_netdb_validation_contract EQUAL -1)
    message(FATAL_ERROR "Blind cache fail-closed validation missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd_client/I2CP.cpp" blind_cache_i2cp_conversion)
foreach(required IN ITEMS
    "converted.hasSecret = entry.secretRequired"
    "ValidateI2CPBlindingInfoForStorage"
    "update.blindedSigType = info.blindType")
  string(FIND "${blind_cache_i2cp_conversion}" "${required}" blind_cache_i2cp_conversion_contract)
  if(blind_cache_i2cp_conversion_contract EQUAL -1)
    message(FATAL_ERROR "Blind cache I2CP marker/type contract missing: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/libi2pd_client/I2CP.h" i2cp_lease_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/I2CP.cpp" i2cp_lease_source)
foreach(required IN ITEMS
    "I2CP_MAX_LEASE_FAILS = 5"
    "I2CP_LEASESET_RETRY_DELAY = 1"
    "I2CP_LEASESET_RETRY_MAX_DELAY = 30"
    "I2CP_LEASESET_REFRESH_MARGIN_MS = 2 * 60 * 1000"
    "m_PendingLeaseSetRequest"
    "ParseLeaseSetLeases"
    "AreSameRequestedLeases"
    "ApplyLeaseSetRequestFudge"
    "GetLeaseSetRetryDelay"
    "ClearLeaseSetRequestState")
  string(FIND "${i2cp_lease_header}" "${required}" i2cp_lease_contract)
  if(i2cp_lease_contract EQUAL -1)
    message(FATAL_ERROR "I2CP LeaseSet request receipt contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MAX_FUDGE = 2 * 1000"
    "SCALE_DIVISOR = (10 * 60 * 1000) / MAX_FUDGE"
    "m_LeaseSetRequestStopped"
    "GetActiveLeaseSetRequestGeneration"
    "m_LeaseSetRequestStopped = false"
    "LeaseSet creation failed after "
    "I2CP_MAX_LEASE_FAILS"
    )
  string(FIND "${i2cp_lease_source}" "${required}" i2cp_lease_source_contract)
  if(i2cp_lease_source_contract EQUAL -1)
    message(FATAL_ERROR "I2CP LeaseSet request source contract missing: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/libi2pd/NetDb.cpp" sybil_netdb_wiring)
file(READ "${PROJECT_ROOT}/libi2pd/Blocklist.h" sybil_blocklist_header)
file(READ "${PROJECT_ROOT}/libi2pd/Blocklist.cpp" sybil_blocklist_source)
file(READ "${PROJECT_ROOT}/libi2pd/Profiling.h" sybil_profile_header)
file(READ "${PROJECT_ROOT}/libi2pd/SybilAnalysis.h" sybil_analysis_header)
file(READ "${PROJECT_ROOT}/daemon/SybilAdapter.cpp" sybil_adapter_source)
foreach(required IN ITEMS
    "OPERATOR_BLOCKLIST_MAX_SYBIL_IPV4_BANS = 1024"
    "OPERATOR_BLOCKLIST_MAX_SYBIL_IPV6_BANS = 256"
    "IsBlockedAddress"
    "AddSybilAddressBan"
    "HasSybilAddressBans"
    "IsSybilAddressBanEligible")
  string(FIND "${sybil_blocklist_header}" "${required}" sybil_blocklist_contract)
  if(sybil_blocklist_contract EQUAL -1)
    message(FATAL_ERROR "Sybil address ban contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "PEER_PROFILE_FIRST_HEARD_AT_MS"
    "firstheardatms"
    "PEER_PROFILE_LOOKUP_BUCKET_MS"
    "SybilSnapshot"
    "RecordLookupSuccess"
    "RecordLookupFailure")
  string(FIND "${sybil_profile_header}" "${required}" sybil_profile_contract)
  if(sybil_profile_contract EQUAL -1)
    message(FATAL_ERROR "Sybil profile fact contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "SYBIL_POINTS_NEW = 4.0"
    "SYBIL_PROFILE_NEW_AGE_MS"
    "firstHeardAtMs"
    "lookupFailures"
    "lookupEvents"
    "reasonPoints"
    "SanitizeSybilReason")
  string(FIND "${sybil_analysis_header}" "${required}" sybil_analysis_contract)
  if(sybil_analysis_contract EQUAL -1)
    message(FATAL_ERROR "Sybil profile scoring contract missing: ${required}")
  endif()
endforeach()
file(READ "${PROJECT_ROOT}/libi2pd/SybilPersistence.h" sybil_persistence_header)
file(READ "${PROJECT_ROOT}/libi2pd/SybilPersistence.cpp" sybil_persistence_source)
if(sybil_persistence_source MATCHES "[.]to_string[ \t]*[(]")
  message(FATAL_ERROR "Use FormatAddress for Sybil keys to avoid the Asio strcat path on OpenBSD")
endif()
foreach(required IN ITEMS
    "SYBIL_PERSIST_MAX_REPORT_COMPRESSED_BYTES"
    "SYBIL_PERSIST_MAX_REPORT_UNCOMPRESSED_BYTES"
    "SYBIL_PERSIST_MAX_REPORT_ENTRIES = 4096"
    "SYBIL_PERSIST_MAX_GZIP_MEMBERS = 1024"
    "SYBIL_PERSIST_MAX_BLOCKLIST_BYTES"
    "SYBIL_PERSIST_LOAD_GRACE_MS"
    "SYBIL_RETENTION_MIN_MS"
    "FormatSybilReportFileName"
    "ParseSybilReportFileName"
    "SybilGzipCompress"
    "SybilGzipDecompress"
    "SerializeSybilReport"
    "ParseSybilReport"
    "ParseSybilBlocklist"
    "FormatSybilBlocklist"
    "MergeSybilBlocklist"
    "PlanSybilReportRetention"
    "HostnameSkipped")
  string(FIND "${sybil_persistence_header}" "${required}" sybil_persistence_contract)
  if(sybil_persistence_contract EQUAL -1)
    message(FATAL_ERROR "Sybil persistence codec contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "deflateInit2"
    "inflateInit2"
    "make_address"
    "&#x25;")
  string(FIND "${sybil_persistence_source}" "${required}" sybil_persistence_source_contract)
  if(sybil_persistence_source_contract EQUAL -1)
    message(FATAL_ERROR "Sybil persistence source contract missing: ${required}")
  endif()
endforeach()
string(REGEX MATCH "ofstream|fopen|socket[(]|LogPrint|getaddrinfo|res_query" sybil_persistence_io "${sybil_persistence_source}")
if(sybil_persistence_io)
  message(FATAL_ERROR "Sybil persistence codec must stay pure and never log or resolve names")
endif()
file(READ "${PROJECT_ROOT}/libi2pd/SybilAnalysis.cpp" sybil_analysis_source)
foreach(required IN ITEMS
    "SanitizeSybilReason"
    "reasonPoints.push_back")
  string(FIND "${sybil_analysis_source}" "${required}" sybil_analysis_source_contract)
  if(sybil_analysis_source_contract EQUAL -1)
    message(FATAL_ERROR "Sybil reason-points/sanitization contract missing: ${required}")
  endif()
endforeach()
# Only join a wrapped first argument for the calls checked below. Keep
# the callee, argument order and artifact kind in the same comparison.
function(normalize_control_calls source output)
  string(REGEX REPLACE "(WriteArtifact|ShouldAnswerCachedRouterInfo) [(]\r?\n[ \t]+"
    "\\1 (" normalized "${source}")
  set(${output} "${normalized}" PARENT_SCOPE)
endfunction()

normalize_control_calls("WriteArtifact (\n  kind)\nShouldAnswerCachedRouterInfo (\r\n\tfirst, second)" wrapped_calls)
if(NOT wrapped_calls STREQUAL "WriteArtifact (kind)\nShouldAnswerCachedRouterInfo (first, second)")
  message(FATAL_ERROR "Control call normalization changed arguments or missed a line break")
endif()
normalize_control_calls("WriteArtifact (\n  other, i2p::data::StorageArtifact::SybilBlocklist)\nShouldAnswerCachedRouterInfo (\n  isSelf, answerAllQueries)" wrong_calls)
if(wrong_calls MATCHES "WriteArtifact [(]i2p::data::StorageArtifact::SybilBlocklist"
    OR wrong_calls MATCHES "ShouldAnswerCachedRouterInfo [(]answerAllQueries, isSelf")
  message(FATAL_ERROR "Control call normalization accepted misplaced arguments")
endif()
normalize_control_calls("${sybil_adapter_source}" sybil_adapter_calls)
foreach(required IN ITEMS
    "GetRouterProfileIfExists"
    "IsSybilAddressBanEligible"
    "AddSybilAddressBan"
    "timed address ban"
    "LoadPersistedSybilBlocklist"
    "ApplySybilBlocklistRecords"
    "BuildMergedSybilBlocklistDocument"
    "PersistSybilBlocklistAdditions"
    "PersistSybilReport"
    "GetLatestPersistedSybilReportMs"
    "SYBIL_STORAGE_BLOCKLIST_ABSENT"
    "WriteArtifact (i2p::data::StorageArtifact::SybilBlocklist"
    "WriteArtifact (i2p::data::StorageArtifact::SybilReport"
    "ListSybilReports"
    "RemoveArtifact")
  string(FIND "${sybil_adapter_calls}" "${required}" sybil_adapter_contract)
  if(sybil_adapter_contract EQUAL -1)
    message(FATAL_ERROR "Sybil adapter blocking/persistence contract missing: ${required}")
  endif()
endforeach()
string(REGEX MATCH "getaddrinfo|res_query|resolver|ofstream|fopen|AtomicWrite" sybil_adapter_forbidden "${sybil_adapter_source}")
if(sybil_adapter_forbidden)
  message(FATAL_ERROR "Sybil adapter must use artifact capabilities without DNS or direct file I/O")
endif()
file(READ "${PROJECT_ROOT}/daemon/Daemon.cpp" sybil_daemon_wiring)
foreach(required IN ITEMS
    "client->ListReports (epochs, truncated)"
    "LoadPersistedSybilBlocklist (sybilNowMs)"
    "GetLatestPersistedSybilReportMs ()"
    "PersistSybilReport (report"
    "PersistSybilBlocklistAdditions")
  string(FIND "${sybil_daemon_wiring}" "${required}" sybil_daemon_contract)
  if(sybil_daemon_contract EQUAL -1)
    message(FATAL_ERROR "Daemon Sybil persistence wiring missing: ${required}")
  endif()
endforeach()
foreach(path IN ITEMS
    "libi2pd/Transports.cpp" "libi2pd/NTCP2.cpp" "libi2pd/SSU2.cpp"
    "libi2pd/SSU2OutOfSession.cpp" "libi2pd/SSU2Session.cpp")
  file(READ "${PROJECT_ROOT}/${path}" sybil_address_wiring)
  string(FIND "${sybil_address_wiring}" "IsBlockedAddress" sybil_address_wired)
  if(sybil_address_wired EQUAL -1)
    message(FATAL_ERROR "Combined Sybil address predicate not wired in ${path}")
  endif()
endforeach()
foreach(required IN ITEMS
    "HasSybilAddressBans"
    "IsSybilAddressBanned")
  string(FIND "${sybil_netdb_wiring}" "${required}" sybil_netdb_address_wired)
  if(sybil_netdb_address_wired EQUAL -1)
    message(FATAL_ERROR "NetDb Sybil address policy missing: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/libi2pd/LeaseSet.h" lease_receipt_header)
file(READ "${PROJECT_ROOT}/libi2pd/NetDb.hpp" lease_receipt_netdb_header)
file(READ "${PROJECT_ROOT}/libi2pd/NetDb.cpp" lease_receipt_netdb_source)
file(READ "${PROJECT_ROOT}/libi2pd/Destination.h" lease_receipt_destination_header)
file(READ "${PROJECT_ROOT}/libi2pd/Destination.cpp" lease_receipt_destination_source)
foreach(required IN ITEMS
    "struct LeaseSetReceipt"
    "receivedAsPublished = false"
    "receivedAsReply = false"
    "MergeLeaseSetReceipt"
    "MakeLeaseSetDatabaseStoreReceipt"
    "IsLeaseSetPublished")
  string(FIND "${lease_receipt_header}" "${required}" lease_receipt_header_contract)
  if(lease_receipt_header_contract EQUAL -1)
    message(FATAL_ERROR "LeaseSet receipt contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "struct LeaseSetCacheEntry"
    "bool locallyDecrypted = false"
    "*leaseSet != candidate"
    "MergeLeaseSetReceipt (receipt, incoming)"
    "FindAnswerableLeaseSetForLookup"
    "GetLeaseSetReceipt"
    "GetNumPublishedLeaseSets"
    "ShouldAnswerCachedRouterInfo"
    "LeaseSetReceipt")
  string(FIND "${lease_receipt_netdb_header}" "${required}" lease_receipt_netdb_header_contract)
  if(lease_receipt_netdb_header_contract EQUAL -1)
    message(FATAL_ERROR "NetDb LeaseSet receipt API missing: ${required}")
  endif()
endforeach()
normalize_control_calls("${lease_receipt_netdb_source}" lease_receipt_netdb_calls)
foreach(required IN ITEMS
    "it->second.MergeReceipt (*leaseSet, effectiveReceipt)"
    "FindAnswerableLeaseSetForLookup (ident, nowMs)"
    "ShouldAnswerCachedRouterInfo (answerAllQueries, isSelf"
    "stored->second.receipt.receivedAsReply"
    "InstallLeaseSetLocked (innerKey, decryptedInner, LeaseSetReceipt { }, now, true)"
    "MakeLeaseSetDatabaseStoreReceipt (false)")
  string(FIND "${lease_receipt_netdb_calls}" "${required}" lease_receipt_netdb_source_contract)
  if(lease_receipt_netdb_source_contract EQUAL -1)
    message(FATAL_ERROR "NetDb LeaseSet receipt source contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MAX_REMOTE_LEASESETS = 750"
    "struct RemoteLeaseSetEntry"
    "GetRemoteLeaseSetReceipt"
    "TrimRemoteLeaseSetsLocked")
  string(FIND "${lease_receipt_destination_header}" "${required}" lease_receipt_destination_header_contract)
  if(lease_receipt_destination_header_contract EQUAL -1)
    message(FATAL_ERROR "Client LeaseSet receipt cache contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MergeRemoteLeaseSetReceiptLocked"
    "IsRemoteLeaseSetNewer"
    "TrimRemoteLeaseSetsLocked ()"
    "MakeLeaseSetDatabaseStoreReceipt (matchedPending, false)")
  string(FIND "${lease_receipt_destination_source}" "${required}" lease_receipt_destination_source_contract)
  if(lease_receipt_destination_source_contract EQUAL -1)
    message(FATAL_ERROR "Client LeaseSet receipt source contract missing: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/libi2pd_client/AddressBook.h" address_conflict_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/AddressBook.cpp" address_conflict_source)
file(READ "${PROJECT_ROOT}/libi2pd/PersistentStorage.h" address_conflict_storage)
file(READ "${PROJECT_ROOT}/libi2pd/TuiProtocol.h" address_conflict_protocol)
file(READ "${PROJECT_ROOT}/daemon/Daemon.cpp" address_conflict_daemon)
file(READ "${PROJECT_ROOT}/daemon/TuiServerCommon.cpp" address_conflict_server)
file(READ "${PROJECT_ROOT}/tui/main.cpp" address_conflict_tui)
foreach(required IN ITEMS
    "MAX_MERGE_CONFLICTS = 200"
    "MAX_MERGE_CONFLICTS_PER_NAME = 8"
    "MAX_MERGE_CONFLICT_SOURCE_LENGTH = 255"
    "GetConflicts"
    "ResolveConflict")
  string(FIND "${address_conflict_header}" "${required}" address_conflict_contract)
  if(address_conflict_contract EQUAL -1)
    message(FATAL_ERROR "Address-book conflict contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "openi2pd-merge-conflicts-v1"
    "merge-conflicts.txt"
    "AddAddressCheckedLocked")
  string(FIND "${address_conflict_source}\n${address_conflict_storage}" "${required}" address_conflict_persistence)
  if(address_conflict_persistence EQUAL -1)
    message(FATAL_ERROR "Address-book conflict persistence contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ADDRESS-CONFLICTS"
    "ADDRESS-CONFLICT-ADOPT"
    "ADDRESS-CONFLICT-KEEP"
    "AddressHostName"
    "MAX_ADDRESS_CONFLICT_RECORDS_PER_REQUEST = 200")
  string(FIND "${address_conflict_protocol}" "${required}" address_conflict_protocol_contract)
  if(address_conflict_protocol_contract EQUAL -1)
    message(FATAL_ERROR "Address-book conflict protocol contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "BuildAddressConflicts"
    "AdminAddressConflict"
    "AddressConflict")
  string(FIND "${address_conflict_server}" "${required}" address_conflict_server_contract)
  if(address_conflict_server_contract EQUAL -1)
    message(FATAL_ERROR "Address-book conflict server dispatch missing: ${required}")
  endif()
endforeach()
string(FIND "${address_conflict_daemon}" "AdminCommandKind::AddressConflict" address_conflict_daemon_contract)
if(address_conflict_daemon_contract EQUAL -1)
  message(FATAL_ERROR "Address-book conflict daemon execution missing")
endif()
foreach(required IN ITEMS
    "ConflictReview"
    "ConfirmConflict"
    "ADDRESS-CONFLICTS 200"
    "ADMIN ADDRESS-CONFLICT-")
  string(FIND "${address_conflict_tui}" "${required}" address_conflict_tui_contract)
  if(address_conflict_tui_contract EQUAL -1)
    message(FATAL_ERROR "Address-book conflict TUI contract missing: ${required}")
  endif()
endforeach()

file(READ "${PROJECT_ROOT}/android/app/src/main/cpp/i2pd_android.cpp" address_conflict_android_jni)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/RouterControlOp.java" address_conflict_android_op)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/RuntimeAdminPolicy.java" address_conflict_android_policy)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/AddressBookFragment.java" address_conflict_android_fragment)
foreach(required IN ITEMS
    "case Type::AddressConflicts:"
    "case Type::AdminAddressConflict:"
    "if (!parsed->pageRevision) return NewStringChecked (env, \"\");")
  string(FIND "${address_conflict_android_jni}" "${required}" address_conflict_android_jni_contract)
  if(address_conflict_android_jni_contract EQUAL -1)
    message(FATAL_ERROR "Android address-conflict JNI contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "\"ADDRESS-CONFLICTS\""
    "\"ADDRESS-CONFLICTS 200\""
    "conflictRequest(line)"
    "RuntimeAdminPolicy.validAddressConflictCommand(line, true)"
    "RuntimeAdminPolicy.validAddressConflictCommand(line, false)"
    "\"ADMIN ADDRESS-CONFLICT-ADOPT \""
    "\"ADMIN ADDRESS-CONFLICT-KEEP \""
    "start = 29"
    "start = 28"
    "MAX_ADDRESS_CONFLICTS")
  string(FIND "${address_conflict_android_op}" "${required}" address_conflict_android_op_contract)
  if(address_conflict_android_op_contract EQUAL -1)
    message(FATAL_ERROR "Android address-conflict operation allowlist missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MAX_ADDRESS_CONFLICTS = 200"
    "MAX_ADDRESS_CONFLICT_RESPONSE = 256 * 1024"
    "record AddressConflict"
    "record AddressConflictPage"
    "addressConflicts(String raw)"
    "conflictCommand(String revision, String name, String offered, boolean adopt)"
    "validAddressConflictCommand(String line, boolean adopt)"
    "conflictRow(String value, java.util.Set<String> keys)"
    "unescapeField(String value)"
    "addressHostName(String value)"
    "addressLabel(String value)")
  string(FIND "${address_conflict_android_policy}" "${required}" address_conflict_android_policy_contract)
  if(address_conflict_android_policy_contract EQUAL -1)
    message(FATAL_ERROR "Android address-conflict parser contract missing: ${required}")
  endif()
endforeach()
string(REGEX REPLACE "showConflictActions[(]\n[ \t]+" "showConflictActions("
  address_conflict_android_fragment "${address_conflict_android_fragment}")
foreach(required IN ITEMS
    "loadConflicts()"
    "showConflictList(RuntimeAdminPolicy.AddressConflictPage page)"
    "showConflictActions(UiDialogEpoch.Token token"
    "confirmConflict(UiDialogEpoch.Token token"
    "submitConflict(UiDialogEpoch.Token token"
    "ADDRESS-CONFLICTS 200"
    "RuntimeAdminPolicy.conflictCommand("
    "address_book_conflict_failed")
  string(FIND "${address_conflict_android_fragment}" "${required}" address_conflict_android_fragment_contract)
  if(address_conflict_android_fragment_contract EQUAL -1)
    message(FATAL_ERROR "Android address-conflict UI contract missing: ${required}")
  endif()
endforeach()
foreach(resource IN ITEMS
    "android/app/src/main/res/values/strings.xml"
    "android/app/src/main/res/values-es/strings.xml"
    "android/app/src/main/res/values-ru/strings.xml"
    "android/app/src/main/res/values-zh-rCN/strings.xml")
  file(READ "${PROJECT_ROOT}/${resource}" address_conflict_android_strings)
  foreach(required IN ITEMS
      "address_book_conflicts"
      "address_book_conflicts_loading"
      "address_book_conflicts_empty"
      "address_book_conflicts_truncated"
      "address_book_conflict_actions"
      "address_book_conflict_row"
      "address_book_conflict_details"
      "address_book_conflict_none"
      "address_book_conflict_unknown_source"
      "address_book_conflict_adopt"
      "address_book_conflict_keep"
      "address_book_conflict_adopt_confirm"
      "address_book_conflict_keep_confirm"
      "address_book_conflict_adopted"
      "address_book_conflict_kept"
      "address_book_conflict_failed")
    string(FIND "${address_conflict_android_strings}" "${required}" address_conflict_android_string_contract)
    if(address_conflict_android_string_contract EQUAL -1)
      message(FATAL_ERROR "Android address-conflict string missing in ${resource}: ${required}")
    endif()
  endforeach()
endforeach()

file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/TorrentControl.java" android_torrent_create)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/TorrentSafCreator.java" android_saf_create)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/TorrentsFragment.java" android_torrents_fragment)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/RouterService.java" android_router_service)
file(READ "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router/I2PD_JNI.java" android_jni_java)
file(READ "${PROJECT_ROOT}/android/app/src/main/cpp/dev_uhden_i2pd_router_I2PD_JNI.h" android_jni_header)
file(READ "${PROJECT_ROOT}/android/app/src/main/cpp/i2pd_android.cpp" android_jni_source)
foreach(required IN ITEMS
    "createV2("
    "createV3("
    "MAX_CREATE_COMMENT_BYTES = 1024"
    "MAX_CREATE_CREATED_BY_BYTES = 255"
    "MAX_CREATE_WEB_SEEDS = 32"
    "MAX_CREATE_WEB_SEED_LENGTH = 2048"
    "SAF_METADATA_PREFIX"
    "SAF_METADATA_PREFIX_V2"
    "SAF_METADATA_PREFIX_V3"
    "!openi2pd-saf-meta-v2:"
    "!openi2pd-saf-meta-v3:"
    "validMetadataBytes"
    "creationWebSeed("
    "parseCreationWebSeeds("
    "validateCreationWebSeeds("
    "parseCreationTrackerTiers("
    "validateTrackerTiers("
    "trackerTierIndexes("
    "TORRENT-CREATE-")
  string(FIND "${android_torrent_create}" "${required}" android_torrent_contract)
  if(android_torrent_contract EQUAL -1)
    message(FATAL_ERROR "Android creation metadata contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "buildTorrentMetadataTiered"
    "ProviderGate"
    "requireRegularSeekable"
    "validateCreation("
    "creationMetadata.comment"
    "creationMetadata.webSeeds = std::move (seedUrls)"
    "IsValidTorrentMetaText"
    "IsValidTorrentCreationWebSeeds"
    "validateCreationWebSeeds"
    "webSeedBytes")
  string(FIND "${android_saf_create}\n${android_jni_source}" "${required}" android_saf_contract)
  if(android_saf_contract EQUAL -1)
    message(FATAL_ERROR "Android SAF creation metadata contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "case i2p::tui::RequestType::TorrentCreateV3:"
    "jobjectArray webSeeds")
  string(FIND "${android_jni_source}" "${required}" android_jni_source_contract)
  if(android_jni_source_contract EQUAL -1)
    message(FATAL_ERROR "Android JNI V3/web-seed contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "byte[] comment, byte[] createdBy, byte[][] webSeeds"
    "jbyteArray, jbyteArray, jobjectArray"
    "jbyteArray comment, jbyteArray createdBy, jobjectArray webSeeds"
    "buildTorrentMetadataTiered"
    "jintArray")
  string(FIND "${android_jni_java}\n${android_jni_header}\n${android_jni_source}\n${android_saf_create}" "${required}" android_jni_contract)
  if(android_jni_contract EQUAL -1)
    message(FATAL_ERROR "Android JNI creation metadata signature missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "webSeedLayout"
    "bindPrivateWebSeedState("
    "parseCreationWebSeeds("
    "validateCreationWebSeeds("
    "parseCreationTrackerTiers("
    "CREATE_PIECE_BYTES"
    "createV3("
    "safCreationArguments(")
  string(FIND "${android_torrents_fragment}" "${required}" android_torrents_fragment_contract)
  if(android_torrents_fragment_contract EQUAL -1)
    message(FATAL_ERROR "Android creation web-seed UI contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "options.webSeeds()"
    "String[] webSeeds"
    "TorrentSafStorage.createTorrent"
    "TorrentSafStorage.Creation"
    "trackerTiers()")
  string(FIND "${android_router_service}" "${required}" android_router_service_contract)
  if(android_router_service_contract EQUAL -1)
    message(FATAL_ERROR "Android SAF web-seed propagation missing: ${required}")
  endif()
endforeach()
foreach(resource IN ITEMS
    "android/app/src/main/res/values/strings.xml"
    "android/app/src/main/res/values-es/strings.xml"
    "android/app/src/main/res/values-ru/strings.xml"
    "android/app/src/main/res/values-zh-rCN/strings.xml")
  file(READ "${PROJECT_ROOT}/${resource}" android_creation_strings)
  foreach(required IN ITEMS
      "torrent_create_comment_invalid"
      "torrent_create_created_by_invalid"
      "torrent_create_metadata_hint"
      "torrent_create_web_seeds_hint"
      "torrent_create_web_seed_invalid"
      "torrent_create_web_seeds_private")
    string(FIND "${android_creation_strings}" "${required}" android_creation_string_contract)
    if(android_creation_string_contract EQUAL -1)
      message(FATAL_ERROR "Android creation metadata string missing in ${resource}: ${required}")
    endif()
  endforeach()
endforeach()

file(READ "${PROJECT_ROOT}/libi2pd/NetDb.hpp" blind_cache_netdb_header)
file(READ "${PROJECT_ROOT}/libi2pd/NetDb.cpp" blind_cache_netdb_source)
file(READ "${PROJECT_ROOT}/libi2pd/Destination.cpp" blind_cache_destination_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/I2CP.cpp" blind_cache_i2cp_source)
foreach(required IN ITEMS
    "BlindCache m_BlindCache"
    "SyncBlindingCache"
    "AddBlindingInfo"
    "FindBlindingInfoBySigningKey"
    "FindBlindingInfoByDestinationHash"
    "FindBlindingInfoByBlindedStoreHash"
    "BuildBlindingKeyFromCache"
    "DecryptLeaseSet2FromCache")
  string(FIND "${blind_cache_netdb_header}" "${required}" blind_cache_netdb_contract)
  if(blind_cache_netdb_contract EQUAL -1)
    message(FATAL_ERROR "Blind-cache NetDb integration contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "SetBlindedDestination"
    "DecryptLeaseSet2FromCache"
    "m_BlindCache.Rollover")
  string(FIND "${blind_cache_netdb_source}" "${required}" blind_cache_netdb_source_contract)
  if(blind_cache_netdb_source_contract EQUAL -1)
    message(FATAL_ERROR "Blind-cache NetDb implementation contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "FindBlindingInfoByDestinationHash"
    "DecryptLeaseSet2FromCache"
    "SetBlindedDestination")
  string(FIND "${blind_cache_destination_source}" "${required}" blind_cache_destination_contract)
  if(blind_cache_destination_contract EQUAL -1)
    message(FATAL_ERROR "Blind-cache Destination integration contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "netdb.AddBlindingInfo"
    "FindBlindingInfoBySigningKey"
    "FindBlindingInfoByDestinationHash")
  string(FIND "${blind_cache_i2cp_source}" "${required}" blind_cache_i2cp_contract)
  if(blind_cache_i2cp_contract EQUAL -1)
    message(FATAL_ERROR "Blind-cache I2CP integration contract missing: ${required}")
  endif()
endforeach()

# December 26 continuation contracts: private blind-cache artifact and
# lifecycle, ratchet/SSU2/netDb/I2CP/torrent/mail/Windows/Android slices.
file(READ "${PROJECT_ROOT}/libi2pd/PersistentStorage.h" dec26_persistent_header)
file(READ "${PROJECT_ROOT}/libi2pd/PersistentStorage.cpp" dec26_persistent_source)
file(READ "${PROJECT_ROOT}/privsep/DataStorage.cpp" dec26_datastorage_source)
file(READ "${PROJECT_ROOT}/libi2pd/BlindCache.h" dec26_blindcache_header)
file(READ "${PROJECT_ROOT}/libi2pd/BlindCache.cpp" dec26_blindcache_source)
file(READ "${PROJECT_ROOT}/libi2pd/NetDb.hpp" dec26_netdb_header)
file(READ "${PROJECT_ROOT}/libi2pd/NetDb.cpp" dec26_netdb_source)
file(READ "${PROJECT_ROOT}/libi2pd/SSU2.h" dec26_ssu2_header)
file(READ "${PROJECT_ROOT}/libi2pd/SSU2.cpp" dec26_ssu2_source)
file(READ "${PROJECT_ROOT}/libi2pd/SSU2Session.cpp" dec26_ssu2_session_source)
file(READ "${PROJECT_ROOT}/libi2pd/ECIESX25519AEADRatchetSession.h" dec26_ratchet_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/I2CP.cpp" dec26_i2cp_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/I2CP.h" dec26_i2cp_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/ClientContext.cpp" dec26_client_context)
file(READ "${PROJECT_ROOT}/libi2pd_client/Torrents.cpp" dec26_torrents_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsTunnel.cpp" dec26_torrents_tunnel)
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsBudget.h" dec26_torrents_budget)
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsTrackerPolicy.h" dec26_tracker_policy)
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsPeerPipeline.h" dec26_torrents_pipeline)
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsDHT.h" dec26_torrents_dht_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/TorrentsDHT.cpp" dec26_torrents_dht_source)
file(READ "${PROJECT_ROOT}/mail/Mail.h" dec26_mail_header)
file(READ "${PROJECT_ROOT}/mail/Mime.h" dec26_mime_header)
file(READ "${PROJECT_ROOT}/privsep/Capabilities.h" dec26_capabilities)
file(READ "${PROJECT_ROOT}/privsep/WindowsSupervisor.h" dec26_windows_supervisor_header)
file(READ "${PROJECT_ROOT}/privsep/WindowsSupervisor.cpp" dec26_windows_supervisor_source)
file(READ "${PROJECT_ROOT}/daemon/Daemon.cpp" dec26_daemon_source)
file(READ "${PROJECT_ROOT}/android/app/src/main/cpp/DaemonAndroid.h" dec26_android_header)
file(READ "${PROJECT_ROOT}/android/app/src/main/cpp/i2pd_android.cpp" dec26_android_source)

foreach(required IN ITEMS
    "BlindCacheFile = 17"
    "router.blindcache.dat"
    "BLC0"
    "return { 24, BLIND_CACHE_STORAGE_MAX };"
    "ReadBlindCacheStorage")
  string(FIND "${dec26_persistent_header}" "${required}" dec26_persistent_contract)
  if(dec26_persistent_contract EQUAL -1)
    message(FATAL_ERROR "Blind-cache artifact header contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ReadBlindCacheStorage"
    "BLIND_CACHE_STORAGE_ABSENT"
    "AtomicWritePrivate")
  string(FIND "${dec26_persistent_source}" "${required}" dec26_persistent_source_contract)
  if(dec26_persistent_source_contract EQUAL -1)
    message(FATAL_ERROR "Blind-cache artifact source contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "BlindCacheFile"
    "BLIND_CACHE_STORAGE_LEAF"
    "BLIND_CACHE_STORAGE_ABSENT")
  string(FIND "${dec26_datastorage_source}" "${required}" dec26_datastorage_contract)
  if(dec26_datastorage_contract EQUAL -1)
    message(FATAL_ERROR "Blind-cache data-storage contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "BlindCachePersistedSnapshot"
    "CapturePersistedSnapshot"
    "SerializePersisted (const BlindCachePersistedSnapshot"
    "revision = 0")
  string(FIND "${dec26_blindcache_header}" "${required}" dec26_blindcache_header_contract)
  if(dec26_blindcache_header_contract EQUAL -1)
    message(FATAL_ERROR "Blind-cache codec header contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "BlindCache::CapturePersistedSnapshot () const"
    "(entry.secretRequired && entry.secret.empty ())"
    "counts.revision = m_StateRevision;")
  string(FIND "${dec26_blindcache_source}" "${required}" dec26_blindcache_source_contract)
  if(dec26_blindcache_source_contract EQUAL -1)
    message(FATAL_ERROR "Blind-cache codec source contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "StartBlindingCachePersistence ();"
    "PersistBlindingCacheIfDirty ();"
    "StopBlindingCachePersistence ();"
    "CapturePersistedSnapshot ()"
    "StorageArtifact::BlindCacheFile"
    "m_BlindCacheWriteSuppressed = true;")
  string(FIND "${dec26_netdb_source}" "${required}" dec26_netdb_blind_contract)
  if(dec26_netdb_blind_contract EQUAL -1)
    message(FATAL_ERROR "Blind-cache NetDb lifecycle contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MAX_NUM_PENDING_LEASESET_LOOKUPS = 4096"
    "BeginPendingLeaseSetLookup"
    "CompletePendingLeaseSetLookup"
    "CancelPendingLeaseSetLookup"
    "ExpirePendingLeaseSetLookups")
  string(FIND "${dec26_netdb_header}" "${required}" dec26_pending_contract)
  if(dec26_pending_contract EQUAL -1)
    message(FATAL_ERROR "NetDb pending LeaseSet contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "PendingLeaseSetLookupClaim claim;"
    "claim.generation ? MakeLeaseSetDatabaseStoreReceipt (true)"
    "LeaseSetStoreOutcome::Duplicate"
    "RestorePendingLeaseSetLookup (ident, claim);")
  string(FIND "${dec26_netdb_source}" "${required}" dec26_pending_source_contract)
  if(dec26_pending_source_contract EQUAL -1)
    message(FATAL_ERROR "NetDb LeaseSet outcome contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "structurallyValid = result.outcome != LeaseSetStoreOutcome::Rejected;"
    "if (!structurallyValid) return;"
    "sendAcknowledgement ();")
  string(FIND "${dec26_netdb_source}" "${required}" dec26_store_ack_contract)
  if(dec26_store_ack_contract EQUAL -1)
    message(FATAL_ERROR "NetDb DatabaseStore acknowledgement contract missing: ${required}")
  endif()
endforeach()
string(REGEX REPLACE ",\n[ \t]+" ", " cached_ri_declaration "${dec26_netdb_header}")
foreach(required IN ITEMS
    "ShouldAnswerCachedRouterInfo (bool floodfillEnabled, bool isSelf, bool requestedFloodfill, uint64_t timestampMs")
  string(FIND "${cached_ri_declaration}" "${required}" dec26_cached_ri_contract)
  if(dec26_cached_ri_contract EQUAL -1)
    message(FATAL_ERROR "cached RouterInfo gate contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "SSU2_FIREWALL_PING_CUTOFF_MS = SSU2_FIREWALL_PING_WINDOW_MS / 2"
    "IsSSU2FirewallPingSlice"
    "ShouldCollapseSSU2IPv4FirewallPing"
    "ShouldPingSSU2FirewallSession")
  string(FIND "${dec26_ssu2_header}" "${required}" dec26_ssu2_header_contract)
  if(dec26_ssu2_header_contract EQUAL -1)
    message(FATAL_ERROR "SSU2 firewall keepalive policy contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "HandleFirewallKeepAliveTimer"
    "m_FirewallKeepAliveTimer.cancel ();"
    "session->SendFirewallPing (nowMs)")
  string(FIND "${dec26_ssu2_source}" "${required}" dec26_ssu2_source_contract)
  if(dec26_ssu2_source_contract EQUAL -1)
    message(FATAL_ERROR "SSU2 firewall keepalive source contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "bool SSU2Session::SendFirewallPing (uint64_t nowMs)"
    "IsSSU2FirewallPingPayload"
    "if (sent && recordActivity) UpdateNumSentBytes (plaintextLen + 32);")
  string(FIND "${dec26_ssu2_session_source}" "${required}" dec26_ssu2_session_contract)
  if(dec26_ssu2_session_contract EQUAL -1)
    message(FATAL_ERROR "SSU2 firewall ping activity contract missing: ${required}")
  endif()
endforeach()
if(NOT dec26_ratchet_header MATCHES "m_NextInboundTagsetReceiveTime")
  message(FATAL_ERROR "pending inbound NEXT_KEY timestamp contract missing")
endif()
foreach(required IN ITEMS
    "I2CP_REQUEST_LEASESET_MESSAGE = 21"
    "CompareI2CPClientVersion"
    "I2CPClientSupportsVariableLeaseSet")
  string(FIND "${dec26_i2cp_header}" "${required}" dec26_i2cp_header_contract)
  if(dec26_i2cp_header_contract EQUAL -1)
    message(FATAL_ERROR "I2CP legacy LeaseSet header contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "const bool variable = owner->SupportsVariableLeaseSet ();"
    "I2CP_REQUEST_VARIABLE_LEASESET_MESSAGE : I2CP_REQUEST_LEASESET_MESSAGE")
  string(FIND "${dec26_i2cp_source}" "${required}" dec26_i2cp_source_contract)
  if(dec26_i2cp_source_contract EQUAL -1)
    message(FATAL_ERROR "I2CP legacy LeaseSet source contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "\"torrentdownloadkib\""
    "\"torrentuploadkib\""
    "\"peerdownloadkib\""
    "\"peeruploadkib\"")
  string(FIND "${dec26_client_context}" "${required}" dec26_layered_config_contract)
  if(dec26_layered_config_contract EQUAL -1)
    message(FATAL_ERROR "layered torrent option contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "TryChargeTorrentBudgets"
    "ResetLayeredBudgets")
  string(FIND "${dec26_torrents_source}" "${required}" dec26_layered_source_contract)
  if(dec26_layered_source_contract EQUAL -1)
    message(FATAL_ERROR "layered torrent budget source contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "TryChargeTorrentBudgets"
    "m_ConfiguredLayeredLimits")
  string(FIND "${dec26_torrents_tunnel}" "${required}" dec26_layered_tunnel_contract)
  if(dec26_layered_tunnel_contract EQUAL -1)
    message(FATAL_ERROR "layered torrent tunnel contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "class LayeredTransferBudget"
    "TryChargeTorrentBudgets"
    "TORRENT_BUDGET_BLOCK_SIZE")
  string(FIND "${dec26_torrents_budget}" "${required}" dec26_layered_budget_contract)
  if(dec26_layered_budget_contract EQUAL -1)
    message(FATAL_ERROR "layered torrent budget helper contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ParseTrackerPolicy"
    "ParseOpenTrackers"
    "class TrackerTierPolicy"
    "AdvanceIfExhausted"
    "MarkUsed")
  string(FIND "${dec26_tracker_policy}" "${required}" dec26_tracker_policy_contract)
  if(dec26_tracker_policy_contract EQUAL -1)
    message(FATAL_ERROR "ordered tracker policy contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "\"trackerpolicy\""
    "\"opentrackers\"")
  string(FIND "${dec26_client_context}" "${required}" dec26_tracker_config_contract)
  if(dec26_tracker_config_contract EQUAL -1)
    message(FATAL_ERROR "tracker policy option contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "BuildOrderedTrackerTiers"
    "AdmitTrackerPeersToDHT"
    "MAX_DHT_TRACKER_ADMIT_PEERS"
    "NoteTrackerFailure")
  string(FIND "${dec26_torrents_tunnel}" "${required}" dec26_tracker_tunnel_contract)
  if(dec26_tracker_tunnel_contract EQUAL -1)
    message(FATAL_ERROR "tracker policy/DHT tunnel contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "MAX_DHT_TRACKER_ADMIT_PEERS = 36"
    "AdmitTrackerPeers"
    "AdmitTrackerPeerHashes")
  string(FIND "${dec26_torrents_dht_header}" "${required}" dec26_tracker_dht_header_contract)
  if(dec26_tracker_dht_header_contract EQUAL -1)
    message(FATAL_ERROR "tracker-to-DHT header contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "TorrentsDHT::AdmitTrackerPeers"
    "CanPublish (torrent)"
    "IsConnectedToPeer")
  string(FIND "${dec26_torrents_dht_source}" "${required}" dec26_tracker_dht_source_contract)
  if(dec26_tracker_dht_source_contract EQUAL -1)
    message(FATAL_ERROR "tracker-to-DHT source contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "class PeerRequestPipeline"
    "AbsoluteMaximum = 24"
    "OnRequestOpportunity"
    "ScaleDiv10"
    "Backoff ()")
  string(FIND "${dec26_torrents_pipeline}" "${required}" dec26_pipeline_header_contract)
  if(dec26_pipeline_header_contract EQUAL -1)
    message(FATAL_ERROR "AIMD request pipeline header contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "AdvanceRequestPipeline"
    "RequestNextBlocksInternal"
    "m_RequestPipeline.SetMaximum"
    "m_RequestPipeline.Backoff ()")
  string(FIND "${dec26_torrents_source}" "${required}" dec26_pipeline_source_contract)
  if(dec26_pipeline_source_contract EQUAL -1)
    message(FATAL_ERROR "AIMD request pipeline source contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "class Pop3Session"
    "MailboxList ListMailbox"
    "m_Channel.Send (\"TOP \""
    "FetchHeaders")
  string(FIND "${dec26_mail_header}" "${required}" dec26_mail_contract)
  if(dec26_mail_contract EQUAL -1)
    message(FATAL_ERROR "POP3 listing/header contract missing: ${required}")
  endif()
endforeach()
if(dec26_mail_header MATCHES "Send \\(\"DELE")
  message(FATAL_ERROR "POP3 session must never send DELE")
endif()
foreach(required IN ITEMS
    "detail::MediaType"
    "detail::Trim"
    "struct Attachment")
  string(FIND "${dec26_mime_header}" "${required}" dec26_mime_contract)
  if(dec26_mime_contract EQUAL -1)
    message(FATAL_ERROR "bounded MIME metadata contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ProcessRole::Admin"
    "ADMIN_CAPABILITIES"
    "Capability::FdPassSend")
  string(FIND "${dec26_capabilities}" "${required}" dec26_capability_contract)
  if(dec26_capability_contract EQUAL -1)
    message(FATAL_ERROR "capability matrix contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "StartMonitor ()"
    "IsMonitorRunning")
  string(FIND "${dec26_windows_supervisor_header}" "${required}" dec26_monitor_header_contract)
  if(dec26_monitor_header_contract EQUAL -1)
    message(FATAL_ERROR "Windows monitor header contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "m_Monitor.request_stop ();"
    "m_Monitor.join ();")
  string(FIND "${dec26_windows_supervisor_source}" "${required}" dec26_monitor_source_contract)
  if(dec26_monitor_source_contract EQUAL -1)
    message(FATAL_ERROR "Windows monitor join contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "worker->StartMonitor ()"
    "sink->StartMonitor ()")
  string(FIND "${dec26_daemon_source}" "${required}" dec26_monitor_wiring_contract)
  if(dec26_monitor_wiring_contract EQUAL -1)
    message(FATAL_ERROR "daemon Windows monitor wiring missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "worker executable path must not contain a quote"
    "IsLocalWindowsPipeName (m_Config.pipeName)"
    "IsSafeWindowsCommandLineToken (m_Config.pipeName)")
  string(FIND "${dec26_windows_supervisor_source}" "${required}" dec26_windows_validation_contract)
  if(dec26_windows_validation_contract EQUAL -1)
    message(FATAL_ERROR "Windows supervisor preflight validation missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ProcessRoleAllows"
    "IsKnownProcessRole")
  string(FIND "${dec26_android_header}" "${required}" dec26_android_role_contract)
  if(dec26_android_role_contract EQUAL -1)
    message(FATAL_ERROR "Android role predicate contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "AdmitProcessRole"
    "AdmitMetadataProcessRole"
    "InstallAndroidProcessSandbox"
    "static const bool sandboxed = InstallAndroidProcessSandbox ();")
  string(FIND "${dec26_android_source}" "${required}" dec26_android_source_contract)
  if(dec26_android_source_contract EQUAL -1)
    message(FATAL_ERROR "Android JNI/SU3 role contract missing: ${required}")
  endif()
endforeach()
string(REGEX MATCHALL
  "AdmitProcessRole \\(env, i2p::android::ProcessRole::Router\\)"
  dec26_android_router_guards "${dec26_android_source}")
list(LENGTH dec26_android_router_guards dec26_android_router_guard_count)
if(dec26_android_router_guard_count LESS 40)
  message(FATAL_ERROR "Android router JNI role guard coverage regressed")
endif()

include("${PROJECT_ROOT}/tests/check-log-start-publication.cmake")
include("${PROJECT_ROOT}/tests/check-ntcp2-initial-deadline.cmake")

include("${PROJECT_ROOT}/tests/check-saf-creation-budget.cmake")

include("${PROJECT_ROOT}/tests/check-torrent-upload-loads.cmake")

include("${PROJECT_ROOT}/tests/check-ratchet-pending-ownership.cmake")
include("${PROJECT_ROOT}/tests/check-registration-diagnostics.cmake")
include("${PROJECT_ROOT}/tests/check-torrent-upload-slots.cmake")
include("${PROJECT_ROOT}/tests/check-android-dialog-authority.cmake")
include("${PROJECT_ROOT}/tests/check-ci-runtime-contracts.cmake")

# A private result follows the credential registration that opened it.
# Check both cached routes and existing sessions after a key rotation.
require_runtime_source("libi2pd/Destination.cpp"
  "entry->authorization != record.m_BlindingAuthorization")
require_runtime_source("libi2pd/Destination.cpp" "entry->authorization != m_Authorization")
require_runtime_source("libi2pd/Destination.cpp" "lookup.Resolve (*this, request->authSecret.view (), entry)")
require_runtime_source("libi2pd_client/I2CP.cpp" "FindSendLeaseSet (remoteIdentHash, lookup, secret)")
require_runtime_source("libi2pd/LeaseSetRefresh.h" "owner.IsLeaseSetAuthorized (*candidate)")
require_runtime_source("libi2pd/LeaseSetRefresh.h" "!owner.IsLeaseSetAuthorized (*previous)")
foreach(consumer IN ITEMS "libi2pd/Streaming.cpp" "libi2pd/Datagram.cpp")
  require_runtime_source("${consumer}" "CanUsePeerLeaseSet (")
  require_runtime_source("${consumer}" "IsLeaseSetAuthorized (*m_RemoteLeaseSet)")
endforeach()
require_runtime_source("tests/test-destination-leaseset-session.cpp" "CheckGrantLifetime (*owner, remoteKeys)")
require_runtime_source("tests/test-leaseset-encrypted-freshness.cpp" "TestBlindedCredentialRotation ();")
require_runtime_source("tests/test-i2cp-session-lifecycle.cpp" "Access::OpenPrivateReply (")
require_runtime_source("tests/test-i2cp-session-lifecycle.cpp" "!Access::AcceptsPrivateReply (*primary, *answer)")

# A shared RouterInfo snapshot has a producer-supplied initialized
# length. A different length cannot authorize reading or saving a prefix.
require_runtime_order("libi2pd/RouterInfo.cpp"
  "RouterInfo::RouterInfo (std::shared_ptr<Buffer> && buf, size_t len)"
  "RouterInfo::RouterInfo (const uint8_t * buf, size_t len)"
  "len != buf->GetBufferLen ()" "m_Buffer = std::move (buf)" "ReadFromBuffer (true)")
require_runtime_source("tests/test-routerinfo-update-transaction.cpp"
  "assert (snapshot->GetBufferLen () == first.size ());")

require_runtime_source("daemon/Daemon.cpp" "RequestsIsolatedStorage (i2p::fs::ReadTunnelConfigInputs (")
require_runtime_source("libi2pd/FS.cpp" "ReadRegularFile<RegularInput::TunnelConfig>")
require_runtime_source("libi2pd/FS.cpp" "ReadRegularFile<RegularInput::RouterKey>")
require_runtime_source("libi2pd/FS.cpp" "ReadRegularFile<RegularInput::Cache>")
require_runtime_order("libi2pd_client/ClientContext.cpp"
  "bool ClientContext::ReadTunnels (bool reload" "void ClientContext::ApplyTunnelSections ("
  "ReadTunnelConfigInputs (tunConf, tunDir)" "ParseTunnelSections (file.bytes, mode, sections, remaining)"
  "ExpandTunnelFilter (section.second, list, inputs.remaining)" "if (preview) return true"
  "ApplyTunnelSections (snapshot[i]" "if (!m_ApplyFailure) RemoveAbsentTunnels ()")
require_runtime_source("libi2pd_client/TunnelConfigParser.h" "if (mode == TunnelParseMode::Reload) throw;")
require_runtime_source("tests/test-tunnel-config-input.cpp" "TestRecovery ();")
require_runtime_source("libi2pd/TunnelConfigInput.h" "ParseTunnelStorageOption")
require_runtime_source("libi2pd_client/TunnelConfigParser.h" "IsolatedTorrentStorage")
require_runtime_source("libi2pd_client/TunnelConfigParser.h" "FitsTunnelSectionBudget")
require_runtime_source("tests/test-tunnel-config-input.cpp" "TestFilterBudget (")
require_runtime_source("tests/test-tunnel-config-input.cpp" "TestSectionLimit (")
require_runtime_source("tests/test-tunnel-config-input.cpp" "TestStoragePolicy (")
require_runtime_source("libi2pd/TunnelConfigInput.h" "MAX_TUNNEL_KEY_BYTES")
require_runtime_source("libi2pd/FS.cpp" "ReadRegularFile<RegularInput::TunnelKey>")
require_runtime_source("libi2pd_client/ClientContext.cpp" "ReadTunnelKeyInput (fullPath)")
require_runtime_source("libi2pd_client/ClientContext.cpp" "AtomicCreatePrivate (fullPath, bytes.as_string_view ())")
require_runtime_source("libi2pd_client/ClientContext.cpp" "ReadTunnelBoolean (section.second, TORRENTS_TUNNEL_RPC_AUTH, false)")
require_runtime_source("libi2pd_client/ClientContext.cpp" "m_DisabledTorrents.push_back")
require_runtime_order("libi2pd_client/ClientContext.cpp"
  "m_TorrentsTunnels.try_emplace (torrentIdentity)" "m_TorrentsTunnels.at (torrentIdentity) = torrentsTunnel"
  "torrentsTunnel->Start ();" "if (!torrentsTunnel->IsRunning ()) continue;")
require_runtime_source("tests/test-tunnel-config-input.cpp" "TestTunnelKeyInput (")
require_runtime_source("tests/test-tunnel-config-input.cpp" "TestDisabledTorrent (")
require_runtime_source("tests/test-tunnel-config-input.cpp" "TestTorrentIdentity ();")
require_runtime_source("tests/test-tunnel-config-input.cpp" "TunnelInventoryTestAccess::CheckTorrentRPC (root);")
require_runtime_source("tests/test-tunnel-config-input.cpp" "TunnelInventoryTestAccess::CheckRefusedTorrent (true);")
require_runtime_source("tests/test-tunnel-config-input.cpp" "TunnelInventoryTestAccess::CheckRefusedTorrent (false);")
require_runtime_source("libi2pd_client/ClientContext.cpp" "PrepareTorrentsRPCServer (section.second, torrentsTunnel, auth)")
require_runtime_source("libi2pd_client/ClientContext.cpp" "rpcServers.swap (m_TorrentsRPCServers)")
require_runtime_source("privsep/DataStorage.cpp" "AcceptsDataStorageConfiguration (frame.message, nextGeneration, id)")
require_runtime_source("tests/test-tunnel-storage-scan.cpp" "keyRejected (input)")
require_runtime_source("libi2pd/SecureBytes.h" "~ScopedByteCleanse () noexcept")
require_runtime_source("libi2pd/NTCP2.cpp" "keys.AgreeWithFreshContext (pub, shared)")
require_runtime_source("libi2pd/SSU2Session.cpp" "staticKeys.AgreeWithFreshContext (headerX + 16, sharedSecret)")
require_runtime_source("libi2pd/SSU2Session.cpp" "staticKeys.AgreeWithFreshContext (Y, sharedSecret)")
require_runtime_source("libi2pd/RouterContext.cpp" "if (!m_Bytes.empty () && m_File != file) return false;")
require_runtime_source("libi2pd/RouterContext.cpp" "OPENSSL_cleanse (m_NTCP2Keys.get (), sizeof (NTCP2PrivateKeys))")
require_runtime_source("libi2pd/RouterContext.cpp" "OPENSSL_cleanse (m_SSU2Keys.get (), sizeof (SSU2PrivateKeys))")
require_runtime_source("tests/test-routercontext-update-race.cpp" "CheckFixedKeyWrites ();")
require_runtime_source("tests/test-routercontext-static-keys.cpp" "CheckReload (const RouterContext & source)")
require_runtime_source("libi2pd/RouterContext.cpp" "ScopedByteCleanse secret (sharedSecret)")
require_runtime_source("libi2pd/RouterContext.cpp" "if (typeID == eI2NPGarlic)")
require_runtime_source("tests/test-routercontext-static-keys.cpp" "CheckHandshake (*ssu2[i], peer)")
require_runtime_source("tests/test-secure-bytes.cpp" "TestScopedByteCleanse ();")

# One SCM thread owns startup, status publication and teardown. An IPC
# or health stop also wakes an otherwise idle desktop.
require_runtime_source("Win32/Win32Service.cpp" "m_Control.Next (Daemon.running.load (std::memory_order_acquire))")
require_runtime_order("Win32/Win32Service.cpp" "void I2PService::Start (" "DWORD I2PService::Monitor ()"
  "OnStart (argc, argv)" "failure = Monitor ()" "SetServiceStatus (SERVICE_STOP_PENDING"
  "else OnStop ();" "m_Result.store (failure" "SetServiceStatus (SERVICE_STOPPED, failure)")
require_runtime_source("Win32/Win32App.cpp" "MsgWaitForMultipleObjectsEx (0, nullptr, 250, QS_ALLINPUT, MWMO_INPUTAVAILABLE)")
require_runtime_source("tests/test-win32-shutdown-deadline.cpp" "TestServiceControl ();")
require_runtime_order("daemon/i2pd.cpp" "if (!Daemon.init (argc, argv))" "Daemon.run ();"
  "if (Daemon.CompletedService ()) return EXIT_SUCCESS;" "if (!Daemon.start ())")

# SAM callbacks cross executors. Check each owner and delivery path
# in its own function so an unrelated weak capture cannot satisfy it.
require_runtime_order("libi2pd_client/SAM.cpp"
  "void SAMBridge::Stop ()" "void SAMBridge::Accept ()"
  "m_Stopping.store (true)" "m_Callbacks->Revoke ()" "CloseSessions ()" "StopIOService ()")
require_runtime_order("libi2pd_client/SAM.cpp"
  "void SAMBridge::HandleAccept (" "SAMSessionCreateResult SAMBridge::CreateSession ("
  "TryAddControlConnection ()" "socket->MarkControlConnectionCounted (m_ControlConnections)"
  "socket->m_ConnectedPeer = ep" "AddSocket (socket)" "socket->ReceiveHandshake ()")
require_runtime_source("libi2pd_client/SAM.h" "inline constexpr size_t SAM_MAX_PENDING_FORWARDS = 64;")
require_runtime_source("libi2pd_client/SAM.h" "if (count) count->fetch_sub (1);")
require_runtime_order("libi2pd_client/SAM.cpp"
  "void PostStream (" "static std::shared_ptr<SAMSocket> LockOnService ("
  "if (forward && stream)" "if (count >= SAM_MAX_PENDING_FORWARDS) return CloseStream (stream)"
  "m_PendingForwards->compare_exchange_weak (count, count + 1)" "pending.count = m_PendingForwards"
  "!Enqueue (stream," "pending = std::move (pending)" "handler (*socket, incoming, std::move (pending))")
require_runtime_order("libi2pd_client/SAM.cpp"
  "void SAMSocket::HandleI2PForwardOnService (" "auto SAMSocket::MakeDatagramReceiver ("
  "newSocket->m_Stream = stream" "m_Owner.AddSocket (newSocket)" "newSocket->ArmForwardDeadline ()"
  "newSocket->GetSocket ().async_connect (ep," "pending = std::move (pending)" "newSocket->m_Timer.expiry () <="
  "newSocket->FinishForwardOperation (generation)" "auto forwarder = weakSelf.lock ()"
  "listener->GetAcceptorToken () != forwarder->m_ForwardAcceptorToken"
  "listener->GetOwner ()->GetStreamingDestination (forwarder->m_ListenPort) != listener"
  "std::lock_guard lock (newSocket->m_IDMutex)" "newSocket->m_ConnectedPeer = ep"
  "newSocket->QueueI2PData (" "newSocket->Receive ()" "newSocket->I2PReceive ()")
require_runtime_order("libi2pd_client/SAM.cpp"
  "auto SAMSocket::MakeDatagramReceiver (" "SAMSocket::MakeRawDatagramReceiver ("
  "weakSession = std::weak_ptr (session)" "len > i2p::datagram::MAX_DATAGRAM_SIZE"
  "if (count >= SAM_MAX_DATAGRAM_POSTS) return" "posts->compare_exchange_weak (count, count + 1)"
  "posts->fetch_sub (1)" "payload.assign (buf, buf + len)" "gate->PostSocket (weak,"
  "auto original = weakSession.lock ()" "original->closed.load ()"
  "socket.m_Owner.FindSession (original->Name, socket.m_Principal.load ()) != original"
  "std::invoke (handler, socket, original->Name")
require_runtime_order("libi2pd_client/SAM.cpp"
  "void SAMSocket::I2PReceive ()" "void SAMSocket::WriteI2PData ("
  "m_I2PReadDeferred = !m_WriteQueue.empty ()" "if (m_I2PReadDeferred) return"
  "std::make_shared<uint8_t[]> (SAM_STREAM_BUFFER_SIZE)" "auto data = m_StreamReadBuffer"
  "gate = m_Owner.m_Callbacks, weak = weak_from_this (), expected, data" "gate->PostSocket (weak,"
  "expected.lock () != socket.m_Stream" "socket.HandleI2PReceiveOnService (std::move (data), ec, length)"
  "m_Stream->AsyncReceive (boost::asio::buffer (data.get (), SAM_STREAM_BUFFER_SIZE)"
  "m_Stream->AsyncReadSome (data.get (), SAM_STREAM_BUFFER_SIZE")

# A delayed lookup or a stalled executor cannot release CONNECT data
# before a verified peer SYN and completion of the visible STATUS.
require_runtime_order("libi2pd_client/SAM.cpp"
  "void SAMSocket::ProcessStreamConnect (" "void SAMSocket::Connect ("
  "m_Owner.FindSession (id, m_Principal.load ())" "session->Type != SAMSessionType::eSAMSessionTypeStream"
  "m_IsSilent = SAMIsParamTrue" "memmove (m_Buffer, payload, rem)" "m_BufferOffset = rem"
  "ScheduleConnectCheck (*m_ConnectDeadline)"
  "MakeConnectCallback (session, localDest->BindDestinationReply (addr->identHash))"
  "MakeConnectCallback (session, localDest->BindBlindedReply (lookup, !secret.empty ()))")
require_runtime_order("libi2pd_client/SAM.cpp"
  "SAMSocket::LookupCallback SAMSocket::MakeConnectCallback (" "void SAMSocket::ProcessStreamAccept ("
  "weakSession = std::weak_ptr (session)" "gate->PostSocket (weak,"
  "if (!socket.m_ConnectDeadline || socket.m_Stream) return"
  "std::chrono::steady_clock::now () >= *socket.m_ConnectDeadline"
  "return socket.HandleStreamConnectTimer ({ })" "auto original = weakSession.lock ()"
  "socket.m_Owner.FindSession (original->Name, socket.m_Principal.load ()) != original"
  "socket.Connect (std::move (leaseSet), std::move (original))")
require_runtime_order("libi2pd_client/SAM.cpp"
  "void SAMSocket::Connect (" "void SAMSocket::AbortPendingConnect ()"
  "streamingDest->CreateNewOutgoingStream (remote, m_ConnectToPort)"
  "m_Stream->Send (nullptr, 0)" "ScheduleConnectCheck (")
string(FIND "${sam_source}" "void SAMSocket::Connect (" sam_connect_begin)
string(FIND "${sam_source}" "void SAMSocket::AbortPendingConnect ()" sam_connect_end)
if(sam_connect_begin LESS 0 OR sam_connect_end LESS_EQUAL sam_connect_begin)
  message(FATAL_ERROR "Cannot locate SAM CONNECT setup")
endif()
math(EXPR sam_connect_span "${sam_connect_end} - ${sam_connect_begin}")
string(SUBSTRING "${sam_source}" ${sam_connect_begin} ${sam_connect_span} sam_connect_body)
if(sam_connect_body MATCHES "SendStreamData|AsyncSend|m_Buffer")
  message(FATAL_ERROR "SAM must retain pipelined CONNECT bytes until establishment")
endif()
require_runtime_order("libi2pd_client/SAM.cpp"
  "void SAMSocket::AbortPendingConnect ()" "void SAMSocket::ScheduleConnectCheck ("
  "OPENSSL_cleanse (m_Buffer," "if (!m_ConnectDeadline) return" "m_ConnectDeadline.reset ()" "m_Timer.cancel ()"
  "std::exchange (m_Stream, nullptr)" "boost::asio::post (stream->GetService ()"
  "weak = std::weak_ptr (stream)" "active->Terminate ()")
require_runtime_order("libi2pd_client/SAM.cpp"
  "void SAMSocket::HandleStreamConnectTimer (" "SAMSocket::LookupCallback SAMSocket::MakeConnectCallback ("
  "!m_ConnectDeadline" "if (now >= *m_ConnectDeadline)" "AbortPendingConnect ()"
  "SendMessageReply (SAM_STREAM_STATUS_TIMEOUT, true)" "m_Stream->IsEstablished ()"
  "SendMessageReply (SAM_STREAM_STATUS_OK, false)" "if (m_IsSilent) I2PReceive ()")
require_runtime_order("libi2pd_client/SAM.cpp"
  "void SAMSocket::ContinueProcessing ()" "void SAMSocket::ProcessBufferedCommands ()"
  "if (m_BufferOffset)" "std::exchange (m_BufferOffset, size_t { 0 })"
  "SendStreamData (reinterpret_cast<const uint8_t *> (m_Buffer), length)"
  "OPENSSL_cleanse (m_Buffer, length)" "Receive ()")
require_runtime_order("libi2pd/Streaming.cpp"
  "void Stream::ProcessPacket (" "bool Stream::ProcessOptions ("
  "if (!ProcessOptions (flags, packet))" "Terminate ()" "if (!m_SendStreamID && packet->IsSYN ())"
  "SetSendStreamID (packet->GetReceiveStreamID ())" "packet->offset = packet->GetPayload ()")
require_runtime_order("libi2pd/Streaming.cpp"
  "bool Stream::ProcessOptions (" "void Stream::ApplyDelayRequest ("
  "auto restore = i2p::modern::ScopeExit (" "memset (field, 0, signatureLen)"
  "verified = transientVerifier" "if (!verified)" "return false" "if (!verified)" "return false"
  "m_TransientVerifier = std::move (transientVerifier)" "m_RemoteIdentity.Store (remoteIdentity)")
require_runtime_source("tests/test-streaming-destination-packets.cpp" "TestAuthenticatedOptions (destination, ownerKeys)")
foreach(leak IN ITEMS
    "\"Destination: Malformed i2cp.leaseSetEncType entry \", token"
    "\"Destination: Unable to parse parameters for destination: \", ex.what ()")
  string(FIND "${destination_source_leaseset}" "${leak}" leak_position)
  if(NOT leak_position EQUAL -1)
    message(FATAL_ERROR "Destination parameter diagnostics must exclude untrusted input")
  endif()
endforeach()

# An ACCEPT waiter belongs to one concrete listener, even if a port
# is detached and reused between admission, delivery and rearming.
require_runtime_order("libi2pd_client/SAM.cpp"
  "void SAMSocket::ProcessStreamAccept (" "void SAMSocket::ProcessStreamForward ("
  "ArmQueuedAcceptOnService (session, listenPort)" "m_ArmedAcceptorDestination = streamDest"
  "!session->HasQueuedAcceptOnPort (listenPort)" "streamDest->AcceptOnce (MakeStreamAcceptor (session))"
  "m_ArmedAcceptorToken = token" "session->EnqueueAccept (shared_from_this ()"
  "m_SocketType = SAMSocketType::eSAMSocketTypeAcceptor" "SendMessageReply (SAM_STREAM_STATUS_OK, false)")
require_runtime_order("libi2pd_client/SAM.cpp"
  "SAMSocket::MakeStreamAcceptor (" "bool SAMSocket::ArmAcceptorOnService ("
  "gate->PostStream (weak, stream, forward.has_value ()," "auto original = weakSession.lock ()"
  "socket.m_Owner.FindSession (original->Name, socket.m_Principal.load ()) != original"
  "listener.get () != &incoming->GetLocalDestination ()"
  "local->GetStreamingDestination (socket.m_ListenPort) != listener" "socket.Terminate ("
  "listener->GetAcceptorToken () != socket.m_ForwardAcceptorToken"
  "socket.HandleI2PForwardOnService (incoming, *forward, std::move (pending))" "socket.HandleI2PAcceptOnService (incoming)")
require_runtime_order("libi2pd_client/SAM.cpp"
  "bool SAMSocket::ArmAcceptorOnService (" "void SAMSocket::RearmQueuedAccept ("
  "auto streamDest = socket->m_ArmedAcceptorDestination.lock ()"
  "localDest->GetStreamingDestination (socket->m_ListenPort) != streamDest"
  "streamDest->AcceptOnce (socket->MakeStreamAcceptor (session))" "if (!token) return false"
  "socket->m_ArmedAcceptorToken = token" "session->TakeNextAcceptOnPort (listenPort, busy)"
  "ArmAcceptorOnService (session, next)" "next->Terminate (nullptr)")
require_runtime_order("libi2pd/Destination.cpp"
  "ClientDestination::RemoveStreamingDestination (" "ClientDestination::CreateDatagramDestination ("
  "if (!port || !expected) return nullptr" "lock (m_StreamingDestinationsMutex)"
  "it->second != expected" "ret->Retire ()" "m_StreamingDestinationsByPorts.erase (it)")
require_runtime_order("libi2pd/Streaming.cpp"
  "void StreamingDestination::StopInternal ()" "void StreamingDestination::SaveIncomingPacket ("
  "++m_RunGeneration" "ResetAcceptor ()" "pending.swap (m_PendingIncomingStreams)"
  "m_SavedPackets.clear ()" "retired.swap (m_Streams)" "m_LastStream = nullptr"
  "for (auto & entry : retired) entry.second->Terminate (false)")
require_runtime_order("libi2pd/Streaming.cpp"
  "bool Stream::RejectWithReset (" "void Stream::AbortWithReset ()"
  "m_Status.store (eStreamStatusReset)" "HandleNextPacket (packet)" "return SendResetOnce ()")
require_runtime_source("libi2pd/Streaming.h"
  "return status == eStreamStatusNew || status == eStreamStatusOpen || status == eStreamStatusClosing;")
require_runtime_source("libi2pd/Streaming.cpp"
  "void Stream::HandleSendTimer (const boost::system::error_code & ecode)\n\t{\n\t\tif (!ecode && CanRunSendTimers ())")
require_runtime_source("libi2pd/Streaming.cpp"
  "void Stream::HandleResendTimer (const boost::system::error_code & ecode, uint64_t generation)\n\t{\n\t\tif (ecode || generation != m_ResendGeneration || !CanRunSendTimers () || m_SentPackets.empty ()) return;")
require_runtime_source("libi2pd/Streaming.cpp"
  "void Stream::HandleAckSendTimer (const boost::system::error_code & ecode, uint64_t generation)\n\t{\n\t\tif (generation != m_AckGeneration || !CanRunSendTimers () || !m_IsAckSendScheduled) return;\n\t\tm_IsAckSendScheduled = false;\n\t\tif (ecode) return;")
foreach(timer IN ITEMS Resend AckSend)
  require_runtime_source("libi2pd/Streaming.cpp"
    "if (auto self = weak.lock ()) self->Handle${timer}Timer (ec, generation);")
endforeach()
require_runtime_source("tests/CMakeLists.txt" "test-streaming-sendstate")
require_runtime_source("tests/test-streaming-sendstate.cpp" "TestTerminalCompletions (f);")
require_runtime_source("tests/test-streaming-sendstate.cpp" "Access::CheckLateTimers (*stream);")
require_runtime_source("tests/CMakeLists.txt" "test-sam-stream-lifecycle")
require_runtime_source("tests/test-sam-stream-lifecycle.cpp" "TestSAMPendingAccept ();")
require_runtime_source("tests/test-sam-stream-lifecycle.cpp" "TestSAMAcceptorRefresh ();")
require_runtime_source("tests/test-sam-stream-lifecycle.cpp" "TestSAMCallbackShutdown ();")
require_runtime_source("tests/test-sam-stream-lifecycle.cpp"
  "assert (handoffs.back ()->GetStatus () == eStreamStatusTerminated);")
require_runtime_source("tests/test-sam-stream-lifecycle.cpp"
  "return child->GetConnectedPeer () == target && !pending->load ();")
require_runtime_source("tests/test-sam-stream-lifecycle.cpp"
  "assert (Access::PendingConnectBytes (*socket) == (silent ? 0 : connectPrefix.size ()));")
require_runtime_source("tests/test-sam-stream-lifecycle.cpp"
  "assert (replacement->GetAcceptorToken () == successor && replacement->IsAcceptorSet () == busy);")

# I2PTunnel/proxy ownership and isolation contracts.
file(READ "${PROJECT_ROOT}/libi2pd/Streaming.h" i2ptunnel_streaming_header)
file(READ "${PROJECT_ROOT}/libi2pd_client/I2PTunnel.cpp" i2ptunnel_core_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/SAM.cpp" i2ptunnel_sam_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/SOCKS.cpp" i2ptunnel_socks_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/HTTPProxy.cpp" i2ptunnel_http_source)
file(READ "${PROJECT_ROOT}/libi2pd_client/ClientContext.cpp" i2ptunnel_context_source)
foreach(required IN ITEMS
    "SetAcceptorWithToken"
    "SetAcceptorWithPolicy"
    "SetAcceptorPolicy"
    "m_AcceptorPolicyOwned"
    "RemoveAcceptor (AcceptorToken token, bool clearOwnerPolicy)")
  string(FIND "${i2ptunnel_streaming_header}" "${required}" i2ptunnel_position)
  if(i2ptunnel_position EQUAL -1)
    message(FATAL_ERROR "Missing streaming acceptor ownership contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "RemoveAcceptor (installation.token, true)"
    "SetAcceptorWithPolicy"
    "BuildAdmissionPolicy")
  string(FIND "${i2ptunnel_core_source}" "${required}" i2ptunnel_position)
  if(i2ptunnel_position EQUAL -1)
    message(FATAL_ERROR "Missing I2PTunnel acceptor ownership contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "m_ForwardAcceptorDestination"
    "m_ArmedAcceptorDestination")
  string(FIND "${i2ptunnel_sam_source}" "${required}" i2ptunnel_position)
  if(i2ptunnel_position EQUAL -1)
    message(FATAL_ERROR "Missing SAM acceptor ownership contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "HandleUpstreamSuccessWritten"
    "CompleteUpstreamHandover"
    "SocksIpMapping::Lookup")
  string(FIND "${i2ptunnel_socks_source}" "${required}" i2ptunnel_position)
  if(i2ptunnel_position EQUAL -1)
    message(FATAL_ERROR "Missing SOCKS asynchronous/ipmapping contract: ${required}")
  endif()
endforeach()
string(FIND "${i2ptunnel_socks_source}" "m_sock->send (response);" socks_sync_send)
string(FIND "${i2ptunnel_socks_source}" "SOCKSHandler::SocksUpstreamSuccess (" socks_begin)
string(FIND "${i2ptunnel_socks_source}" "SOCKSHandler::HandleUpstreamSuccessWritten (" socks_end)
if(socks_begin LESS 0 OR socks_end LESS_EQUAL socks_begin)
  message(FATAL_ERROR "Cannot locate SOCKS success write")
endif()
math(EXPR socks_span "${socks_end} - ${socks_begin}")
string(SUBSTRING "${i2ptunnel_socks_source}" ${socks_begin} ${socks_span} socks_success)
string(FIND "${socks_success}" "m_HandshakeTimer.expiry ()" socks_expiry)
string(FIND "${socks_success}" "boost::asio::async_write" socks_write)
if(socks_success MATCHES "ArmHandshakeDeadline|expires_after|expires_at" OR
   socks_expiry LESS 0 OR socks_write LESS_EQUAL socks_expiry)
  message(FATAL_ERROR "SOCKS success write must respect the original handshake deadline")
endif()
if(NOT socks_sync_send EQUAL -1)
  message(FATAL_ERROR "SOCKS upstream success must not use synchronous send")
endif()
foreach(required IN ITEMS
    "ConfigureGlobalAuth"
    "ProxyAuthScope::Global")
  string(FIND "${i2ptunnel_http_source}" "${required}" i2ptunnel_position)
  if(i2ptunnel_position EQUAL -1)
    message(FATAL_ERROR "Missing HTTP proxy auth scope contract: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "NormalizeTunnelSectionType"
    "ProxyAuthScope::Section"
    "SetIpMappings"
    "ptree::path_type"
    "auth.failuredelay")
  string(FIND "${i2ptunnel_context_source}" "${required}" i2ptunnel_position)
  if(i2ptunnel_position EQUAL -1)
    message(FATAL_ERROR "Missing I2PTunnel config/alias contract: ${required}")
  endif()
endforeach()
