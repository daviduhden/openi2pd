# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: compile-free upload admission and cancellation contracts.

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()
file(READ "${PROJECT_ROOT}/libi2pd_client/Torrents.cpp" source)
file(READ "${PROJECT_ROOT}/libi2pd_client/Torrents.h" header)

foreach(required IN ITEMS
    "class UploadLoadLedger final"
    "MaxGlobalLoads = MAX_TOTAL_PEERS * MAX_NUM_PIECES"
    "MaxGlobalBytes = MAX_PIECE_LENGTH"
    "std::shared_ptr<BudgetState> m_Budget;"
    "std::atomic<bool> cancelled { false };"
    "UploadLoadLedger m_UploadLoads;")
  string(FIND "${header}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Missing upload reservation contract: ${required}")
  endif()
endforeach()

string(FIND "${source}" "void PeerConnection::HandleRequestMsg (" begin)
string(FIND "${source}" "bool PeerConnection::SendRequestedBlock (" end)
if(begin LESS 0 OR end LESS_EQUAL begin)
  message(FATAL_ERROR "Upload admission/pump boundaries missing")
endif()
math(EXPR length "${end} - ${begin}")
string(SUBSTRING "${source}" ${begin} ${length} upload)
foreach(required IN ITEMS
    "if (m_IsRemoteChoked)"
    "m_IncomingRequestsQueue.size () + m_UploadLoads.Size () + m_NumPieces >= MAX_INCOMING_REQUESTS_QUEUE_SIZE"
    "m_NumPieces + m_UploadLoads.Size () < MAX_NUM_PIECES"
    "!m_Torrent->GetPiece (index).GetUploadEpoch (offset, length)"
    "requestedPiece.GetUploadEpoch (requestOffset, requestLength)"
    "SendRequestedBlock (request, *epoch)"
    "m_UploadLoads.Acquire (request, *epoch, requestedPiece.GetSize ())"
    "const std::weak_ptr<PeerConnection> weakPeer = weak_from_this ();"
    "const std::weak_ptr<TorrentsTunnel> weakTunnel = tunnel;"
    "piece.ReadVerifiedBlock ("
    "m_UploadLoads.Release (ticket)"
    "GetBlockEpoch () == ticket->epoch"
    "torrent->InvalidatePiece (index, ticket->epoch)"
    "m_UploadDispatchFailed.store (true, std::memory_order_release)")
  string(FIND "${upload}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Missing bounded upload contract: ${required}")
  endif()
endforeach()
foreach(forbidden IN ITEMS "[this" "s = shared_from_this ()" "piece.Load (" "piece.SetIsLoading (")
  string(FIND "${upload}" "${forbidden}" found)
  if(NOT found LESS 0)
    message(FATAL_ERROR "Unsafe upload disk path restored: ${forbidden}")
  endif()
endforeach()

# Only service completion may invalidate shared torrent state. The disk
# stage verifies private scratch and posts the result back to the owner.
string(FIND "${upload}" "boost::asio::post (tunnel->GetService ()," completion)
string(FIND "${upload}" "torrent->InvalidatePiece (index, ticket->epoch)" invalidation)
if(completion LESS 0 OR invalidation LESS completion)
  message(FATAL_ERROR "Upload failure must be applied on the service thread")
endif()

foreach(required IN ITEMS
    "else if (!m_UploadLoads.Cancel (cancelled))"
    "m_UploadLoads.Close ();"
    "m_Closed = true;"
    "pieceBytes > MaxGlobalBytes - budget->outstandingUploadBytes"
    "m_Budget->outstandingUploadBytes -= bytes;"
    "m_IsVerified = SHA1 (m_Data.get (), m_Size, digest) &&"
    "if (!SHA1 (m_Info.data (), len, m_InfoHash.data ()))")
  string(FIND "${source}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Upload cancellation/hash contract missing: ${required}")
  endif()
endforeach()

# The shared geometry check also serves rechecks and disk writes.
# Neither caller can stand in for admission on the upload path.
function(require_upload_steps first next_method)
  string(FIND "${source}" "${first}" start)
  string(FIND "${source}" "${next_method}" stop)
  if(start LESS 0 OR stop LESS_EQUAL start)
    message(FATAL_ERROR "Missing upload method boundaries for ${first}")
  endif()
  math(EXPR extent "${stop} - ${start}")
  string(SUBSTRING "${source}" ${start} ${extent} method)
  set(previous -1)
  # Read individual arguments to preserve C++ statement terminators.
  math(EXPR last "${ARGC} - 1")
  foreach(index RANGE 2 ${last})
    set(step "${ARGV${index}}")
    string(FIND "${method}" "${step}" position)
    if(position LESS_EQUAL previous)
      message(FATAL_ERROR "Missing or out-of-order upload step in ${first}: ${step}")
    endif()
    set(previous ${position})
  endforeach()
endfunction()

require_upload_steps("bool Piece::CoversPayload (" "bool Piece::VerifyPendingPayload ("
  "size_t covered = 0;"
  "for (const auto & fragment : fragments)"
  "if (!fragment.file || !fragment.fragmentSize || fragment.fragmentOffset != covered"
  "|| fragment.fragmentSize > m_Size - covered || fragment.fileOffset > fragment.file->GetFileLength ()"
  "|| fragment.fragmentSize > fragment.file->GetFileLength () - fragment.fileOffset)"
  "return false;"
  "covered += fragment.fragmentSize;"
  "return covered && covered == m_Size;")

require_upload_steps("void Piece::Complete (" "bool Piece::VerifyHash ("
  "++m_BlockEpoch;"
  "DeleteDataBufferLocked ();")
require_upload_steps("bool Piece::CopyBlock (" "bool Piece::ReadVerifiedBlock ("
  "std::lock_guard<std::mutex> l (m_Mutex);"
  "if (epoch && *epoch != m_BlockEpoch) return false;"
  "out.assign (m_Data.get () + offset,")
require_upload_steps("bool PeerConnection::SendRequestedBlock (" "void PeerConnection::SendRequestMsg ("
  "piece.CopyBlock (offset, len, block, epoch)"
  "SendPieceMsg (index, offset, block.data (), block.size ());")

# Authenticate scratch before publishing any returned or cached bytes.
require_upload_steps("bool Piece::ReadVerifiedBlock (" "void Piece::NewDataBufferLocked ("
  "if (!CoversPayload (fragments)) return false;"
  "if (CopyBlock (offset, len, out, epoch)) return true;"
  "auto scratch = std::make_unique<uint8_t[]> (m_Size);"
  "|| !fragment.file->Load ("
  "if (!SHA1 (scratch.get (), m_Size, digest.data ()) || digest != expected) return false;"
  "out.assign (scratch.get () + offset, scratch.get () + offset + len);"
  "m_Data = std::move (scratch);"
  "m_IsVerified = true;")

string(FIND "${source}" "const auto resetSending = i2p::modern::ScopeExit ([&piece] { piece.SetIsSending (false); });" unwind)
if(unwind LESS 0)
  message(FATAL_ERROR "Cached upload sending state must unwind on allocation/write failure")
endif()
