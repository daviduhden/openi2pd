# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: compile-free single-flight storage reply authority contract.

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

file(READ "${PROJECT_ROOT}/privsep/DataStorage.cpp" storage)
string(FIND "${storage}" "bool Operate (" begin)
string(FIND "${storage}" "DataStorageClient::DataStorageClient ()" end)
if(begin LESS 0 OR end LESS_EQUAL begin)
  message(FATAL_ERROR "Data-storage operation boundaries missing")
endif()
math(EXPR length "${end} - ${begin}")
string(SUBSTRING "${storage}" ${begin} ${length} operation)

# A valid envelope alone cannot correlate a reply: ID, worker generation,
# artifact kind and typed Error's offending operation must all match.
foreach(required IN ITEMS
    "if (!IsCorrelatedError (message, MessageType::DataStorageRequest, id))"
    "message.type != MessageType::DataStorageReply || !decoded"
    "std::get<1> (*decoded) != static_cast<uint8_t> (kind)"
    "!IsCurrentDataStorageReply (std::get<2> (*decoded), message.requestId, generation, id)"
    "MarkRestart (\"uncorrelated worker error\", false);"
    "MarkRestart (\"invalid or uncorrelated worker reply\", false);")
  string(FIND "${operation}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Data-storage reply authority missing: ${required}")
  endif()
endforeach()

# Private reads precede Operate. Check each refusal path separately.
function(require_refusal_check path needle)
  file(READ "${PROJECT_ROOT}/${path}" contents)
  string(FIND "${contents}" "${needle}" position)
  if(position LESS 0)
    message(FATAL_ERROR "Missing refusal check in ${path}: ${needle}")
  endif()
endfunction()
require_refusal_check("privsep/DataStorage.cpp"
  "if (!IsCorrelatedError (message, MessageType::ReadPrivateInput, id)) return 0;")
require_refusal_check("privsep/Supervisor.cpp"
  "if (!IsCorrelatedError (reply.message, MessageType::SpawnTorrentStorage, id))")
require_refusal_check("libi2pd_client/TorrentStorageWorker.cpp"
  "if (!IsCorrelatedError (reply.message, type, id))")

# Do not restore the old behavior of returning Busy while leaving the
# real reply queued: every later request would consume its predecessor.
string(FIND "${operation}" "auto decoded = DecodeDataStorageReply (message.payload);" reply_begin)
string(FIND "${operation}" "const auto status = static_cast<DataStorageStatus>" reply_end)
if(reply_begin LESS 0 OR reply_end LESS_EQUAL reply_begin)
  message(FATAL_ERROR "Data-storage reply validation boundaries missing")
endif()
math(EXPR reply_length "${reply_end} - ${reply_begin}")
string(SUBSTRING "${operation}" ${reply_begin} ${reply_length} reply_validation)
string(FIND "${reply_validation}" "MarkRestart (\"invalid or uncorrelated worker reply\", false);" retired)
string(FIND "${reply_validation}" "return false;" returned)
if(retired LESS 0 OR returned LESS retired)
  message(FATAL_ERROR "Invalid storage reply must retire the channel before returning")
endif()
string(FIND "${reply_validation}" "channel.Send" replay)
if(NOT replay LESS 0)
  message(FATAL_ERROR "Invalid storage reply must not replay the ambiguous operation")
endif()

# Report listing is a separate v8 request/reply family. Its client path
# must correlate the typed Error, request ID, kind and worker generation
# and retire the channel on malformed/uncorrelated replies instead of
# replaying the list.
string(FIND "${storage}" "bool ListReports (" list_begin)
string(FIND "${storage}" "bool Exchange (" list_end)
if(list_begin LESS 0 OR list_end LESS_EQUAL list_begin)
  message(FATAL_ERROR "Data-storage list operation boundary missing")
endif()
math(EXPR list_length "${list_end} - ${list_begin}")
string(SUBSTRING "${storage}" ${list_begin} ${list_length} list_operation)
foreach(required IN ITEMS
    "EncodeDataStorageListRequest (generation, kind)"
    "if (!IsCorrelatedError (message, MessageType::DataStorageListRequest, id))"
    "DecodeDataStorageListReply (message.payload)"
    "decoded->kind != kind"
    "IsCurrentDataStorageReply (decoded->generation, message.requestId, generation, id)"
    "MarkRestart (\"uncorrelated worker error\", false);"
    "MarkRestart (\"invalid or uncorrelated worker reply\", false);")
  string(FIND "${list_operation}" "${required}" list_found)
  if(list_found LESS 0)
    message(FATAL_ERROR "Data-storage list reply authority missing: ${required}")
  endif()
endforeach()
