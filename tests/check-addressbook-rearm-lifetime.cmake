# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Pin the queued administration re-arm's revocable lifetime authority.
# Pin the separate cache timer and one-shot subscription wait as well.

if(NOT DEFINED SOURCE_DIR)
  get_filename_component(SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()
if(NOT EXISTS "${SOURCE_DIR}/libi2pd_client/AddressBook.cpp" OR
   NOT EXISTS "${SOURCE_DIR}/libi2pd_client/AddressBook.h")
  message(FATAL_ERROR
    "SOURCE_DIR must name the repository root, not the build/ CMake entry")
endif()
file(READ "${SOURCE_DIR}/libi2pd_client/AddressBook.cpp" source)
file(READ "${SOURCE_DIR}/libi2pd_client/AddressBook.h" header)

function(section begin end output)
  string(FIND "${source}" "${begin}" first)
  string(FIND "${source}" "${end}" last)
  if(first LESS 0 OR last LESS_EQUAL first)
    message(FATAL_ERROR "Missing address-book lifetime review boundary")
  endif()
  math(EXPR length "${last} - ${first}")
  string(SUBSTRING "${source}" ${first} ${length} body)
  set(${output} "${body}" PARENT_SCOPE)
endfunction()

function(require_order body first second)
  string(FIND "${body}" "${first}" before)
  string(FIND "${body}" "${second}" after)
  if(before LESS 0 OR after LESS_EQUAL before)
    message(FATAL_ERROR "Address-book authority order: ${first} / ${second}")
  endif()
endfunction()

section("void AddressBook::Start ()" "void AddressBook::StartResolvers ()" start)
section("void AddressBook::Stop ()"
  "std::shared_ptr<const Address> AddressBook::GetAddress (" stop)
section("void AddressBook::PostSubscriptionsRearm ("
  "AddressBook::UpdateWait AddressBook::NewSubscriptionWaitLocked (" post)
section("AddressBook::UpdateWait AddressBook::NewSubscriptionWaitLocked ("
  "void AddressBook::RearmSubscriptionsTimer (" subscription_wait)

foreach(body IN ITEMS start stop)
  require_order("${${body}}" "admission (m_RearmAdmission->mutex)"
    "l (m_SubscriptionsMutex)")
endforeach()
require_order("${start}" "m_ReloadAlive->store (false"
  "m_ReloadAlive = std::make_shared<std::atomic<bool>> (true)")
require_order("${start}" "m_ReloadAlive = std::make_shared"
  "m_RearmAdmission->owner = this")
require_order("${stop}" "m_RearmAdmission->owner = nullptr"
  "m_SubscriptionsUpdateTimer->cancel ()")
require_order("${stop}" "m_ReloadAlive->store (false"
  "m_SubscriptionsUpdateTimer->cancel ()")
require_order("${post}" "[admission, token, delay]"
  "lock (admission->mutex)")
require_order("${post}" "lock (admission->mutex)"
  "if (!admission->owner) return")
require_order("${post}" "if (!token->load (std::memory_order_acquire)) return"
  "admission->owner->RearmSubscriptionsTimer (delay)")
if(post MATCHES "\\[this[,\\]]" OR
   NOT header MATCHES "const std::shared_ptr<RearmAdmission> m_RearmAdmission")
  message(FATAL_ERROR "Posted re-arm must own only immutable admission state")
endif()

section("void AddressBook::ResetTimers ()"
  "void AddressBook::HandleSubscriptionsUpdateTimer (" reset)
require_order("${stop}" "m_SubscriptionWait.reset ()" "m_SubscriptionsUpdateTimer->cancel ()")
require_order("${reset}" "admission (m_RearmAdmission->mutex)" "l (m_SubscriptionsMutex)")
require_order("${reset}" "m_ReloadAlive->store (false" "m_ReloadAlive = std::move (token)")
require_order("${reset}" "m_SubscriptionWait.reset ()" "ArmSubscriptionsUpdateTimerLocked (")
require_order("${post}" "auto token = ReloadToken ()" "GetSharedLocalDestination ()")
require_order("${subscription_wait}" "[admission = m_RearmAdmission, wait = m_SubscriptionWait]"
  "lock (admission->mutex)")
require_order("${subscription_wait}" "lock (admission->mutex)" "auto * owner = admission->owner")
require_order("${subscription_wait}" "if (!owner) return" "sources (owner->m_SubscriptionsMutex)")
require_order("${subscription_wait}" "if (owner->m_SubscriptionWait != wait) return"
  "owner->m_SubscriptionWait.reset ()")
require_order("${subscription_wait}" "owner->m_SubscriptionWait.reset ()"
  "if (ec) return")
require_order("${subscription_wait}" "if (ec) return"
  "owner->HandleSubscriptionsUpdateTimer (ec)")
require_order("${subscription_wait}" "m_SubscriptionsUpdateTimer->expires_after"
  "m_SubscriptionsUpdateTimer->async_wait (NewSubscriptionWaitLocked ())")

# Do not forward cached request headers across an identity replacement.
section("const bool originalSource = redirectsFollowed == 0" "void CompleteDownload (" request)
require_order("${request}" "if (!hasIdentity || identity != addr->identHash)" "etag.clear ()")
require_order("${request}" "lastModified.clear ()" "identity = addr->identHash")
require_order("${request}" "identity = addr->identHash" "book->GetEtag (identity")

# A completion can outlive a detached worker's five-second stop wait.
# Drain that run outside the timer and source locks.
section("void CompleteDownload (" "void ReportWorkerException ()" finish)
section("void AddressBook::DownloadAdmission::Complete ("
  "bool AddressBook::StartSubscriptionDownload (" completion)
section("void AddressBook::HandleSubscriptionsUpdateTimer ("
  "void AddressBook::StartLookups ()" dispatch)
require_order("${start}" "m_DownloadAdmission = std::make_shared<DownloadAdmission> ()"
  "m_DownloadAdmission->owner = this")
require_order("${stop}" "completion = std::move (m_DownloadAdmission)" "lock (completion->mutex)")
require_order("${stop}" "lock (completion->mutex)" "completion->owner = nullptr")
require_order("${stop}" "completion->owner = nullptr" "StopSubscriptionDownload ()")
require_order("${finish}" "book = nullptr" "completion->Complete (result, nameIdentity")
require_order("${completion}" "lock (mutex)" "if (owner && owner->m_IsEnabled)")
require_order("${completion}" "if (owner && owner->m_IsEnabled)" "owner->DownloadComplete (")
if(finish MATCHES "AddressBook \\* owner|owner->DownloadComplete" OR
   dispatch MATCHES "ReapFinishedSubscriptionDownload|\\.join \\(" OR
   NOT source MATCHES "finished.load \\(std::memory_order_acquire\\)")
  message(FATAL_ERROR "Timer dispatch must not wait for a worker or leak the job's owner")
endif()
section("void AddressBook::ScheduleCacheUpdateLocked ()"
  "AddressBookSubscription::AddressBookSubscription (" cache_wait)
require_order("${start}" "cache (m_CacheAdmission->mutex)"
  "m_CacheAdmission->owner = this")
require_order("${start}" "m_CacheAdmission->generation ="
  "ScheduleCacheUpdateLocked ()")
require_order("${stop}" "cache (m_CacheAdmission->mutex)"
  "m_CacheAdmission->owner = nullptr")
require_order("${stop}" "m_CacheAdmission->owner = nullptr"
  "m_AddressCacheUpdateTimer->cancel ()")
require_order("${stop}" "m_CacheAdmission->generation.reset ()"
  "m_AddressCacheUpdateTimer.reset ()")
require_order("${stop}" "m_AddressCacheUpdateTimer.reset ()"
  "retiredStorage = std::move (m_Storage)")
require_order("${stop}" "std::shared_ptr<AddressBookStorage> retiredStorage;"
  "retiredStorage = std::move (m_Storage)")
if(NOT header MATCHES "std::shared_ptr<AddressBookStorage> m_Storage;")
  message(FATAL_ERROR
    "AddressBook storage must be shared so snapshots outlive Stop()")
endif()
require_order("${reset}" "cache (m_CacheAdmission->mutex)"
  "if (m_CacheAdmission->owner != this) return")
require_order("${reset}" "m_CacheAdmission->generation ="
  "m_AddressCacheUpdateTimer->cancel ()")
require_order("${reset}" "m_AddressCacheUpdateTimer.reset ()"
  "ScheduleCacheUpdateLocked ()")
require_order("${cache_wait}" "if (m_CacheAdmission->owner != this) return"
  "m_AddressCacheUpdateTimer->expires_after")
require_order("${cache_wait}" "admission->generation ="
  "auto generation = admission->generation")
require_order("${cache_wait}" "auto generation = admission->generation"
  "m_AddressCacheUpdateTimer->async_wait")
require_order("${cache_wait}" "[admission, generation]"
  "cache (admission->mutex)")
require_order("${cache_wait}" "cache (admission->mutex)"
  "if (!admission->owner) return")
require_order("${cache_wait}" "if (admission->generation != generation) return"
  "auto & book = *admission->owner")
require_order("${cache_wait}" "book.m_Storage->CleanUpCache ()"
  "book.ScheduleCacheUpdateLocked ()")
if(cache_wait MATCHES "\\[this[,\\]]" OR
   cache_wait MATCHES "book.ScheduleCacheUpdate \\(\\)" OR
   cache_wait MATCHES "cache \\(m_CacheAdmission->mutex\\)" OR
   NOT header MATCHES "const std::shared_ptr<CacheAdmission> m_CacheAdmission")
  message(FATAL_ERROR
    "Cache wait must retain its gate and rearm without recursive locking")
endif()

# Subscription jobs keep one bounded worker contract and receiver callbacks
# capture only shared admission/state, never a raw AddressBook or resolver.
string(FIND "${source}" "std::async" async_use)
if(NOT async_use EQUAL -1)
  message(FATAL_ERROR "Subscription downloading must not use std::async")
endif()
string(FIND "${source}" "m_Downloading" old_download)
if(NOT old_download EQUAL -1)
  message(FATAL_ERROR "Subscription download state must stay inside the bounded worker")
endif()
if(header MATCHES "m_Downloading")
  message(FATAL_ERROR "Subscription download state must stay inside the bounded worker")
endif()
foreach(required IN ITEMS
    "m_LookupAdmission->owner = nullptr"
    "g_ActiveAddressBookLookupAdmission"
    "WaitForFinished"
    "worker->thread.detach ()"
    "addr->identHash, url.EffectivePort (), token);"
    "stopSource.request_stop ();"
    "detail::AddressResolverState")
  string(FIND "${source}${header}" "${required}" found)
  if(found EQUAL -1)
    message(FATAL_ERROR "Missing address-book lifecycle contract: ${required}")
  endif()
endforeach()
string(FIND "${source}" "CancelDestinationRequest (" cancel_group)
if(NOT cancel_group EQUAL -1)
  message(FATAL_ERROR "A subscription must withdraw only its own stream waiter")
endif()
foreach(forbidden IN ITEMS
    "std::bind (&AddressBook::HandleSubscriptionsUpdateTimer, this"
    "std::bind (&AddressBook::HandleLookupResponse, this"
    "std::bind (&AddressResolver::HandleRequest, this")
  string(FIND "${source}" "${forbidden}" raw_owner)
  if(NOT raw_owner EQUAL -1)
    message(FATAL_ERROR "Address-book receiver captures raw owner: ${forbidden}")
  endif()
endforeach()
if(source MATCHES "m_LocalAddressesMutex" OR header MATCHES "m_LocalAddressesMutex")
  message(FATAL_ERROR "Resolver keeps owner fields instead of shared callback state")
endif()
if(header MATCHES "m_LocalDestination")
  message(FATAL_ERROR "Resolver keeps owner fields instead of shared callback state")
endif()
