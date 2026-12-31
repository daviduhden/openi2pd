/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TuiServerCommon.
 *
 * Implements the shared TUI dispatcher: parses and validates each
 * request line, rejects oversized responses and builds snapshots of
 * router, transport, tunnel, NetDb, destination, log, configuration and
 * torrent state. Exceptions become internal-error frames so a failed
 * snapshot cannot unwind the IPC thread.
 *
 */

#include "TuiServerCommon.h"
#include "LogText.h"
#if defined(__OpenBSD__) && !defined(I2PD_NO_PRIVSEP) && !defined(NO_TORRENTS)
#include "../privsep/Supervisor.h"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "AddressBook.h"
#include "Blocklist.h"
#include "Profiling.h"
#include "AddressFormat.h"
#include "Random.h"
#include "ClientContext.h"
#include "Config.h"
#include "Expected.h"
#include "Identicon.h"
#include "I2PService.h"
#include "I2PTunnel.h"
#include "Log.h"
#include "NetDb.hpp"
#include "LeaseAccess.h"
#include "RouterContext.h"
#include "PersistentStorage.h"
#include "RouterInfo.h"
#include "Timestamp.h"
#include "TorrentsControl.h"
#include "Transports.h"
#include "Tunnel.h"
#include "UDPTunnel.h"
#include "TuiProtocol.h"
#include "OperationalMetrics.h"
#include "ReseedExport.h"
#include "NetworkPlanStore.h"
#include "version.h"

namespace i2p
{
namespace tui
{
	// The protocol parser and the address book validate the same URL
	// bound; a change in one without the other would let the IPC side
	// accept a value the book then rejects (or vice versa).
	static_assert (i2p::tui::MAX_SUBSCRIPTION_URL_LENGTH == i2p::client::MAX_SUBSCRIPTION_URL_LENGTH,
		"TUI and address-book subscription URL bounds must match");
	static_assert (i2p::tui::MAX_ADDRESS_CONFLICT_RECORDS_PER_REQUEST == i2p::client::MAX_MERGE_CONFLICTS,
		"TUI and address-book conflict page bounds must match");
	static_assert (i2p::util::ClockDiagnostics::MaxOffsetMs == i2p::tui::CLOCK_MAX_OFFSET_MS,
		"TUI and clock offset bounds must match");
	static_assert (i2p::util::ClockDiagnostics::MaxConsensusAgeSeconds == i2p::tui::CLOCK_MAX_CONSENSUS_AGE_SECONDS,
		"TUI and clock consensus bounds must match");
	static_assert (i2p::tui::IDENTITY_ART_LINE_COUNT == i2p::identicon::RANDOMART_FIELD_HEIGHT + 2,
		"TUI identity art line count must match the renderer frame");
	static_assert (i2p::tui::IDENTITY_ART_LINE_COLUMNS == i2p::identicon::RANDOMART_FIELD_WIDTH + 2,
		"TUI identity art columns must match the renderer frame");
	static_assert (i2p::tui::IDENTITY_ART_MAX_RENDERED_BYTES == i2p::identicon::RANDOMART_MAX_OUTPUT_BYTES,
		"TUI identity art bound must match the renderer output bound");
	static_assert (i2p::tui::IDENTITY_ICON_MIN_SIZE == i2p::identicon::IDENTICON_MIN_SIZE
			&& i2p::tui::IDENTITY_ICON_MAX_SIZE == i2p::identicon::IDENTICON_MAX_SIZE,
		"TUI identity icon size bounds must match the renderer");
	static_assert (i2p::tui::IDENTITY_ICON_MAX_VERTICES == i2p::identicon::IDENTICON_MAX_PATCH_VERTICES,
		"TUI identity icon vertex bound must match the renderer");
	static_assert (i2p::tui::IDENTITY_ICON_PATCH_COUNT == 9u, "TUI identity icon must expose nine blocks");
#ifndef NO_TORRENTS
	// The comment page size and text bounds are declared once by the
	// protocol and once by the snapshot helper; a mismatch would either
	// truncate silently or admit values the engine rejects.
	static_assert (i2p::torrents::MAX_COMMENT_PAGE == MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST,
		"TUI and torrent comment page bounds must match");
	static_assert (i2p::tui::MAX_TORRENT_COMMENT_OWNER_UNITS == i2p::torrents::MAX_COMMENT_OWNER_UNITS,
		"TUI and torrent comment owner bounds must match");
	static_assert (i2p::tui::MAX_TORRENT_COMMENT_TEXT_UNITS == i2p::torrents::MAX_COMMENT_TEXT_UNITS,
		"TUI and torrent comment text bounds must match");
#endif
	namespace
	{
		enum class QueueSlotState : uint8_t
		{
			Free = 0,
			Queued,
			Running,
			Done
		};

		struct QueueSlot
		{
			AdminCommand command { };
			AdminCommandResult result { };
			QueueSlotState state = QueueSlotState::Free;
			// Submission order, not array position, selects the next
			// command so slot reuse cannot reorder queued work.
			uint64_t sequence = 0;
			// Set by an IPC caller that stopped waiting. The executor then
			// drops the result instead of publishing it to a dead waiter.
			bool discard = false;
		};

		struct AdminQueue
		{
			~AdminQueue ()
			{
				// A joinable thread at static destruction would terminate the
				// process. Normal shutdown stops the queue first; this is the
				// last-resort guard for an abnormal exit path.
				{
					std::lock_guard<std::mutex> lock (mutex);
					stopping.store (true, std::memory_order_relaxed);
				}
				changed.notify_all ();
				if (executorThread.joinable ()) executorThread.join ();
			}

			// Serializes Start/Stop transitions with respect to each other.
			std::mutex lifecycleMutex;
			std::mutex mutex;
			std::condition_variable changed;
			std::array<QueueSlot, ADMIN_COMMAND_QUEUE_CAPACITY> slots { };
			std::thread executorThread;
			std::atomic<bool> stopping { false };
			AdminCommandExecutor executor = nullptr;
			// A waiter may resume after Stop and a new Start have
			// reused its slot. Never recycle submission identities.
			uint64_t nextSequence = 0;
			// Bumped on every accepted start and stop so config tickets
			// cannot survive a queue generation change.
			std::atomic<uint64_t> generation { 0 };
			bool running = false;
		};

		AdminQueue & GetAdminQueue ()
		{
			// Function-local so transport-only unit tests can link this
			// translation unit without constructing the daemon singleton.
			static AdminQueue queue;
			return queue;
		}

		bool HasQueuedSlot (const AdminQueue & queue)
		{
			for (const auto & slot : queue.slots)
				if (slot.state == QueueSlotState::Queued) return true;
			return false;
		}

		void SetAdminMessage (AdminCommandResult & result, const char * message)
		{
			const int written = std::snprintf (result.message, sizeof (result.message), "%s", message ? message : "");
			result.messageLength
				= written > 0 ? std::min<size_t> (static_cast<size_t> (written), sizeof (result.message) - 1) : 0;
		}

		// Fixed command buffers are copied without a trailing NUL when a
		// direct embedder fills the whole array.
		std::string_view FixedAdminText (const char * buffer, size_t size)
		{
			size_t length = 0;
			while (length < size && buffer[length]) ++length;
			return std::string_view (buffer, length);
		}

		struct ConfigPreviewTicket
		{
			bool active = false;
			std::string ticket, key, proposed, observed;
			uint64_t revision = 0;
			uint64_t generation = 0;
			std::chrono::steady_clock::time_point expires { };
		};

		std::mutex g_ConfigTicketMutex;
		std::array<ConfigPreviewTicket, MAX_CONFIG_PREVIEW_TICKETS> g_ConfigTickets { };
		std::function<std::chrono::steady_clock::time_point ()> g_ConfigTicketClock;
		std::atomic<uint64_t> g_ConfigLiveRevision { 0 };
		std::atomic<I2PControlStatusProvider> g_I2PControlStatusProvider { nullptr };
		std::atomic<SybilStatusProvider> g_SybilStatusProvider { nullptr };
		std::atomic<SybilReportProvider> g_SybilReportProvider { nullptr };

		std::chrono::steady_clock::time_point ConfigTicketNowLocked ()
		{
			return g_ConfigTicketClock ? g_ConfigTicketClock () : std::chrono::steady_clock::now ();
		}

		void PruneConfigTicketsLocked (std::chrono::steady_clock::time_point now)
		{
			for (auto & item : g_ConfigTickets)
				if (item.active && now >= item.expires) item = ConfigPreviewTicket { };
		}

		std::string IssueConfigTicket (
			std::string_view key, std::string_view proposed, std::string_view observed, uint64_t generation)
		{
			const auto revision = g_ConfigLiveRevision.load (std::memory_order_acquire);
			std::lock_guard<std::mutex> lock (g_ConfigTicketMutex);
			const auto now = ConfigTicketNowLocked ();
			PruneConfigTicketsLocked (now);
			ConfigPreviewTicket * slot = nullptr;
			for (auto & item : g_ConfigTickets)
				if (!item.active)
				{
					slot = &item;
					break;
				}
			if (!slot)
			{
				slot = &g_ConfigTickets.front ();
				for (auto & item : g_ConfigTickets)
					if (item.expires < slot->expires) slot = &item;
			}
			constexpr std::string_view digits = "0123456789abcdef";
			for (int attempt = 0; attempt < 8; ++attempt)
			{
				std::array<uint8_t, 16> bytes { };
				i2p::crypto::FillRandomBytes (bytes);
				std::string ticket;
				ticket.reserve (32);
				for (const auto byte : bytes)
				{
					ticket.push_back (digits[byte >> 4]);
					ticket.push_back (digits[byte & 15]);
				}
				bool collision = false;
				for (const auto & item : g_ConfigTickets)
					if (item.active && item.ticket == ticket)
					{
						collision = true;
						break;
					}
				if (collision) continue;
				*slot = ConfigPreviewTicket { true, ticket, std::string (key), std::string (proposed),
					std::string (observed), revision, generation,
					now + std::chrono::seconds (CONFIG_PREVIEW_TICKET_TTL_SECONDS) };
				return ticket;
			}
			throw std::runtime_error ("config preview ticket generation failed");
		}

		std::string GetConfigOptionDisplayValue (const ConfigOptionDescriptor & option)
		{
			switch (option.kind)
			{
			case ConfigValueKind::Bool:
			{
				bool value = false;
				i2p::config::GetOption (option.name, value);
				return value ? "1" : "0";
			}
			case ConfigValueKind::Int:
			{
				int value = 0;
				i2p::config::GetOption (option.name, value);
				return std::to_string (value);
			}
			case ConfigValueKind::UInt16:
			{
				uint16_t value = 0;
				i2p::config::GetOption (option.name, value);
				return std::to_string (value);
			}
			case ConfigValueKind::UInt32:
			{
				uint32_t value = 0;
				i2p::config::GetOption (option.name, value);
				return std::to_string (value);
			}
			case ConfigValueKind::String:
			{
				std::string value;
				i2p::config::GetOption (option.name, value);
				return detail::SafeDisplayText (value, MAX_CONFIG_VALUE_LENGTH);
			}
			default: return { };
			}
		}

		std::string BandwidthClassName (uint64_t limit)
		{
			if (limit > i2p::data::EXTRA_BANDWIDTH_LIMIT) return "X";
			if (limit > i2p::data::HIGH_BANDWIDTH_LIMIT) return "P";
			if (limit > 128) return "O";
			if (limit > 64) return "N";
			if (limit > i2p::data::LOW_BANDWIDTH_LIMIT) return "M";
			if (limit > 12) return "L";
			return "K";
		}

		std::string GetConfigRuntimeValue (const ConfigOptionDescriptor & option)
		{
			const std::string_view name (option.name);
			if (option.action == ConfigAction::Live)
			{
				if (name == "bandwidth") return BandwidthClassName (i2p::context.GetBandwidthLimit ());
				if (name == "share") return std::to_string (i2p::context.GetShareRatio ());
				if (name == "notransit") return i2p::context.AcceptsTunnels () ? "0" : "1";
				if (name == "loglevel")
				{
					static constexpr std::array<std::string_view, 6> levels { "none", "critical", "error", "warn",
						"info", "debug" };
					const auto level = static_cast<size_t> (i2p::log::Logger ().GetLogLevel ());
					return level < levels.size () ? std::string (levels[level]) : std::string ("none");
				}
			}
			return GetConfigOptionDisplayValue (option);
		}

		std::string BuildConfigPreview (std::string_view key, std::string_view value)
		{
			std::string payload;
			AppendField (payload, "config.preview.schema", 1);
			AppendField (payload, "config.preview.key", detail::SafeDisplayText (key, MAX_CONFIG_KEY_LENGTH));
			const auto option = FindConfigOption (key);
			if (!option)
			{
				AppendField (payload, "config.preview.current", "");
				AppendField (
					payload, "config.preview.proposed", detail::SafeDisplayText (value, MAX_CONFIG_VALUE_LENGTH));
				AppendField (payload, "config.preview.action", "invalid");
				AppendField (payload, "config.preview.changed", false);
				AppendField (payload, "config.preview.restart", false);
				AppendField (payload, "config.preview.notice", "unknown-key");
				return payload;
			}
			const auto current = GetConfigRuntimeValue (*option);
			std::string normalized;
			const bool valid = ParseConfigValue (*option, value, normalized);
			AppendField (payload, "config.preview.current", current);
			AppendField (payload, "config.preview.proposed",
				valid ? normalized : detail::SafeDisplayText (value, MAX_CONFIG_VALUE_LENGTH));
			const auto action = !valid ? std::string_view ("invalid") : ConfigActionName (option->action);
			AppendField (payload, "config.preview.action", action);
			const bool changed = valid && normalized != current;
			AppendField (payload, "config.preview.changed", changed);
			const bool restart = valid && option->action == ConfigAction::RestartRequired;
			AppendField (payload, "config.preview.restart", restart);
			std::string_view notice = "invalid";
			if (valid)
			{
				if (restart)
					notice = "restart-required";
				else
				{
					notice = changed ? "live" : "unchanged";
					const auto ticket = IssueConfigTicket (
						key, normalized, current, GetAdminQueue ().generation.load (std::memory_order_acquire));
					AppendField (payload, "config.preview.ticket", ticket);
					AppendField (payload, "config.preview.ttl", CONFIG_PREVIEW_TICKET_TTL_SECONDS);
				}
			}
			AppendField (payload, "config.preview.notice", notice);
			return payload;
		}

		enum class ConfigApplyOutcome : uint8_t
		{
			Reject,
			Noop,
			Delegate
		};

		ConfigApplyOutcome RejectConfigApply (AdminCommandResult & result, const char * message)
		{
			result = AdminCommandResult { };
			result.code = AdminResultCode::Invalid;
			SetAdminMessage (result, message);
			return ConfigApplyOutcome::Reject;
		}

		ConfigApplyOutcome PrepareConfigApply (const AdminQueue & queue, const AdminCommand & command,
			AdminCommand & translated, AdminCommandResult & result)
		{
			result = AdminCommandResult { };
			const auto ticketText = FixedAdminText (command.name, sizeof (command.name));
			if (!ConfigTicket (ticketText)) return RejectConfigApply (result, "invalid config ticket");
			ConfigPreviewTicket ticket;
			bool found = false;
			bool expired = false;
			{
				std::lock_guard<std::mutex> lock (g_ConfigTicketMutex);
				const auto now = ConfigTicketNowLocked ();
				for (auto & item : g_ConfigTickets)
				{
					if (!item.active || item.ticket != ticketText) continue;
					found = true;
					expired = now >= item.expires;
					ticket = item;
					item = ConfigPreviewTicket { };
					break;
				}
				PruneConfigTicketsLocked (now);
			}
			if (!found) return RejectConfigApply (result, "config ticket is unknown or expired");
			if (expired) return RejectConfigApply (result, "config ticket expired");
			if (ticket.generation != queue.generation.load (std::memory_order_acquire))
				return RejectConfigApply (result, "config ticket generation is stale");
			if (ticket.revision != g_ConfigLiveRevision.load (std::memory_order_acquire))
				return RejectConfigApply (result, "config revision changed");
			const auto option = FindConfigOption (ticket.key);
			if (!option || option->action != ConfigAction::Live)
				return RejectConfigApply (result, "config option is not live");
			std::string proposed;
			if (!ParseConfigValue (*option, ticket.proposed, proposed) || proposed != ticket.proposed)
				return RejectConfigApply (result, "invalid config proposal");
			const auto current = GetConfigRuntimeValue (*option);
			if (current != ticket.observed) return RejectConfigApply (result, "config value changed");
			if (current == proposed)
			{
				result.code = AdminResultCode::Ok;
				result.outcome = AdminOutcome::Noop;
				SetAdminMessage (result, "configuration unchanged");
				return ConfigApplyOutcome::Noop;
			}
			const std::string_view key (option->name);
			translated = AdminCommand { };
			if (key == "bandwidth")
			{
				translated.kind = AdminCommandKind::Bandwidth;
				translated.value = static_cast<int32_t> (proposed.front ());
			}
			else if (key == "share")
			{
				int32_t percent = 0;
				const auto parsed = std::from_chars (proposed.data (), proposed.data () + proposed.size (), percent);
				if (parsed.ec != std::errc () || parsed.ptr != proposed.data () + proposed.size ())
					return RejectConfigApply (result, "invalid config proposal");
				translated.kind = AdminCommandKind::Share;
				translated.value = percent;
			}
			else if (key == "notransit")
			{
				translated.kind = AdminCommandKind::Transit;
				translated.enabled = proposed == "0";
			}
			else if (key == "loglevel")
			{
				const auto index = detail::AdminLogLevelIndex (proposed);
				if (!index) return RejectConfigApply (result, "invalid config proposal");
				translated.kind = AdminCommandKind::LogLevel;
				translated.value = static_cast<int32_t> (*index);
			}
			else
				return RejectConfigApply (result, "config option is not live");
			return ConfigApplyOutcome::Delegate;
		}

		void RunAdminQueue (AdminQueue * queue)
		{
			for (;;)
			{
				AdminCommand command { };
				size_t index = 0;
				AdminCommandExecutor executor = nullptr;
				{
					std::unique_lock<std::mutex> lock (queue->mutex);
					queue->changed.wait (lock,
						[queue] { return queue->stopping.load (std::memory_order_relaxed) || HasQueuedSlot (*queue); });
					if (queue->stopping.load (std::memory_order_relaxed))
					{
						// Stop() must not leave a waiter blocked behind a
						// command that was never going to run.
						for (auto & slot : queue->slots)
						{
							if (slot.state == QueueSlotState::Queued)
							{
								slot.state = QueueSlotState::Free;
								slot.command = AdminCommand { };
							}
							slot.discard = false;
						}
						queue->changed.notify_all ();
						return;
					}

					index = queue->slots.size ();
					for (size_t candidate = 0; candidate < queue->slots.size (); ++candidate)
					{
						const auto & slot = queue->slots[candidate];
						if (slot.state != QueueSlotState::Queued) continue;
						if (index == queue->slots.size () || slot.sequence < queue->slots[index].sequence)
							index = candidate;
					}
					if (index == queue->slots.size ()) continue;

					auto & slot = queue->slots[index];
					// "discard" means the waiter no longer wants the result;
					// it must never mean "do not execute". The command still
					// runs exactly once and its result is dropped at completion.
					slot.state = QueueSlotState::Running;
					command = slot.command;
					// No reusable slot retains operand text once copied.
					slot.command = AdminCommand { };
					executor = queue->executor;
				}

				AdminCommandResult result { };
				bool runExecutor = true;
				bool configDelegated = false;
				if (command.kind == AdminCommandKind::ConfigApply)
				{
					AdminCommand translated { };
					switch (PrepareConfigApply (*queue, command, translated, result))
					{
					case ConfigApplyOutcome::Reject:
					case ConfigApplyOutcome::Noop: runExecutor = false; break;
					case ConfigApplyOutcome::Delegate:
						command = translated;
						configDelegated = true;
						break;
					}
				}
				if (runExecutor)
				{
					if (executor)
					{
						try
						{
							executor (command, result);
						}
						catch (...)
						{
							// A subsystem exception must not kill the single
							// administrative executor and strand every later
							// IPC waiter. The operation is reported as failed.
							result = AdminCommandResult { };
							result.code = AdminResultCode::Failed;
							SetAdminMessage (result, "admin command failed");
						}
						if (configDelegated && result.code == AdminResultCode::Ok)
							g_ConfigLiveRevision.fetch_add (1, std::memory_order_acq_rel);
					}
					else
					{
						result.code = AdminResultCode::Unavailable;
						SetAdminMessage (result, "admin command executor is unavailable");
					}
				}
				command = AdminCommand { };

				{
					std::lock_guard<std::mutex> lock (queue->mutex);
					auto & slot = queue->slots[index];
					if (slot.discard)
					{
						slot.state = QueueSlotState::Free;
						slot.discard = false;
					}
					else
					{
						slot.result = result;
						slot.state = QueueSlotState::Done;
					}
					queue->changed.notify_all ();
				}
			}
		}

		std::string_view StatusName (i2p::RouterStatus status)
		{
			switch (status)
			{
			case i2p::eRouterStatusOK: return "OK";
			case i2p::eRouterStatusFirewalled: return "Firewalled";
			case i2p::eRouterStatusUnknown: return "Unknown";
			case i2p::eRouterStatusProxy: return "Proxy";
			case i2p::eRouterStatusMesh: return "Mesh";
			case i2p::eRouterStatusStan: return "Stan";
			default: return "Unknown";
			}
		}

		std::string_view ErrorName (i2p::RouterError error)
		{
			switch (error)
			{
			case i2p::eRouterErrorNone: return "none";
			case i2p::eRouterErrorClockSkew: return "clock-skew";
			case i2p::eRouterErrorOffline: return "offline";
			case i2p::eRouterErrorSymmetricNAT: return "symmetric-nat";
			case i2p::eRouterErrorFullConeNAT: return "full-cone-nat";
			case i2p::eRouterErrorNoDescriptors: return "no-descriptors";
			default: return "unknown";
			}
		}

		std::string_view TunnelStateName (i2p::tunnel::TunnelState state)
		{
			switch (state)
			{
			case i2p::tunnel::eTunnelStatePending: return "pending";
			case i2p::tunnel::eTunnelStateBuildReplyReceived: return "build-reply";
			case i2p::tunnel::eTunnelStateBuildFailed: return "build-failed";
			case i2p::tunnel::eTunnelStateEstablished: return "established";
			case i2p::tunnel::eTunnelStateTestFailed: return "test-failed";
			case i2p::tunnel::eTunnelStateFailed: return "failed";
			case i2p::tunnel::eTunnelStateExpiring: return "expiring";
			default: return "unknown";
			}
		}

		std::string BuildState ()
		{
			std::string payload;
			payload.reserve (2048);
			AppendField (payload, "protocol", PROTOCOL_VERSION);
			AppendField (payload, "router.version", VERSION);
			AppendField (payload, "router.i2p_version", I2P_VERSION);
			// An immutable snapshot is the published reader contract for
			// external IPC; the live RouterInfo reference is not coherent
			// while address or property mutations run.
			if (const auto snapshot = i2p::context.GetRouterInfoSnapshot ())
				AppendField (payload, "router.hash", snapshot->GetIdentHashBase64 ());
			else if (const auto identity = i2p::context.GetIdentity ())
				AppendField (payload, "router.hash", identity->GetIdentHash ().ToBase64 ());
			else
				AppendField (payload, "router.hash", std::string_view { });
			AppendField (payload, "router.caps", i2p::context.GetRouterInfoProperty ("caps"));
			AppendField (payload, "router.netid", i2p::context.GetNetID ());
			AppendField (payload, "router.floodfill", i2p::context.IsFloodfill ());
			AppendField (payload, "router.accepts_tunnels", i2p::context.AcceptsTunnels ());
			AppendField (payload, "router.uptime", i2p::context.GetUptime ());
			const auto restart = i2p::util::RestartPolicy ().Get ();
			if (restart == i2p::util::SupervisedRestart::State::Starting)
				AppendField (payload, "restart.starting", true);
			if (restart == i2p::util::SupervisedRestart::State::Ready
				|| restart == i2p::util::SupervisedRestart::State::Pending)
			{
				AppendField (payload, "restart.generation", std::string (i2p::util::RestartPolicy ().Generation ()));
				AppendField (payload, "restart.pending", restart == i2p::util::SupervisedRestart::State::Pending);
			}
			AppendField (payload, "router.bandwidth_limit", i2p::context.GetBandwidthLimit ());
			AppendField (payload, "log.level", static_cast<int> (i2p::log::Logger ().GetLogLevel ()));
			AppendField (payload, "log.file", std::string (i2p::log::Logger ().FileStatus ()));
			// Keep the v1 queue metric separate from other local failures
			// and from the worker transport's own acknowledgments.
			AppendField (payload, "log.dropped", i2p::log::Logger ().GetQueueDrops ());
			AppendField (payload, "log.local.dropped", i2p::log::Logger ().GetDroppedCount ());
#if defined(__OpenBSD__) && !defined(I2PD_NO_PRIVSEP) && !defined(NO_TORRENTS)
			if (auto slots = i2p::privsep::TorrentStorageSlotMap (); !slots.empty ())
				AppendField (payload, "storage.slots", slots);
#endif
#if defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
			AppendField (
				payload, "storage.fixed.delegated", static_cast<bool> (i2p::data::GetRouterPersistenceReader ()));
#endif
			AppendField (
				payload, "storage.fixed.writer", static_cast<unsigned> (i2p::data::HasRouterPersistenceWriter ()));
			AppendField (
				payload, "storage.artifact.writer", static_cast<unsigned> (i2p::data::IsArtifactStorageInstalled ()));
			AppendField (payload, "log.worker.slot", i2p::log::Logger ().WorkerSlot ());
			AppendField (payload, "log.worker.dropped", i2p::log::Logger ().GetWorkerDrops ());
			AppendField (payload, "log.worker.confirmed", i2p::log::Logger ().WorkerConfirmed ());
			AppendField (payload, "log.worker.unknown", i2p::log::Logger ().WorkerUnconfirmed ());

			AppendField (payload, "network.v4", i2p::context.SupportsV4 ());
			AppendField (payload, "network.v6", i2p::context.SupportsV6 ());
			AppendField (payload, "network.status4", StatusName (i2p::context.GetStatus ()));
			AppendField (payload, "network.status6", StatusName (i2p::context.GetStatusV6 ()));
			AppendField (payload, "network.testing4", i2p::context.GetTesting ());
			AppendField (payload, "network.testing6", i2p::context.GetTestingV6 ());
			AppendField (payload, "network.error4", ErrorName (i2p::context.GetError ()));
			AppendField (payload, "network.error6", ErrorName (i2p::context.GetErrorV6 ()));

			const auto & transports = i2p::transport::transports;
			AppendField (payload, "router.signer", static_cast<unsigned> (i2p::context.GetSignerState ()));
			AppendField (payload, "router.signer.rejects", i2p::context.GetSignerRejections ());
			AppendField (payload, "router.signer.ssu2", i2p::context.DelegatesSSU2 ());
			AppendField (payload, "transport.ntcp2", transports.IsBoundNTCP2 ());
			AppendField (payload, "transport.ssu2", transports.IsBoundSSU2 ());
			AppendField (payload, "transport.online", transports.IsOnline ());
			const char * securityPlatform = "Unknown";
#if defined(_WIN32)
			{
				// Match applications/PlatformCapabilities.cpp: ReactOS is
				// detected at runtime, not inferred from _WIN32 alone.
				HKEY key = nullptr;
				const bool reactos
					= RegOpenKeyExW (HKEY_LOCAL_MACHINE, L"SOFTWARE\\ReactOS", 0, KEY_QUERY_VALUE, &key)
					== ERROR_SUCCESS;
				if (key) RegCloseKey (key);
				securityPlatform = reactos ? "ReactOS" : "Windows";
			}
#elif defined(__OpenBSD__)
			securityPlatform = "OpenBSD";
#elif defined(__FreeBSD__)
			securityPlatform = "FreeBSD";
#elif defined(__NetBSD__)
			securityPlatform = "NetBSD";
#elif defined(__APPLE__)
			securityPlatform = "macOS";
#elif defined(__ANDROID__)
			securityPlatform = "Android";
#elif defined(__linux__)
			securityPlatform = "Linux";
#elif defined(__DJGPP__)
			securityPlatform = "FreeDOS";
#endif
			// A log worker role is reported only after a confirmed delivery
			// (Unix slot acknowledgement or Windows confirmed send), not
			// merely because a sink was requested. Other worker markers report
			// installed or delegated configuration, matching OperationalMetrics
			// network.udp/network.tcp where 1 means bound and 2 means delegated
			// but not currently bound; they are not liveness or sandbox proof.
			const bool logWorker = i2p::log::Logger ().WorkerSlot () != 0
				|| i2p::log::Logger ().WorkerConfirmed () > 0;
			const bool artifactWorker = i2p::data::IsArtifactStorageInstalled ();
			const bool routerStorageWorker = i2p::data::HasRouterPersistenceWriter ();
			const bool signerWorker = i2p::context.DelegatesSigning ();
			const bool reseedWorker = i2p::data::netdb.HasReseedVerifier ();
			bool delegateUDP = false, delegateTCP = false;
			i2p::config::GetOption ("privsep.network", delegateUDP);
			i2p::config::GetOption ("privsep.ntcp2", delegateTCP);
			const bool networkUDPWorker = delegateUDP;
			const bool networkTCPWorker = delegateTCP;
			const bool anyWorker = logWorker || artifactWorker || routerStorageWorker || signerWorker
				|| reseedWorker || networkUDPWorker || networkTCPWorker;
			AppendField (payload, "security.platform", securityPlatform);
			AppendField (payload, "security.isolation", anyWorker ? "partial" : "monolithic");
			AppendField (payload, "security.core.network", true);
			AppendField (payload, "security.core.persistent_write", true);
			AppendField (payload, "security.worker.log", logWorker);
			AppendField (payload, "security.worker.artifacts", artifactWorker);
			AppendField (payload, "security.worker.router_storage", routerStorageWorker);
			AppendField (payload, "security.worker.signer", signerWorker);
			AppendField (payload, "security.worker.reseed", reseedWorker);
			AppendField (payload, "security.worker.network_udp", networkUDPWorker);
			AppendField (payload, "security.worker.network_tcp", networkTCPWorker);
			AppendField (payload, "bandwidth.in", transports.GetInBandwidth ());
			AppendField (payload, "bandwidth.out", transports.GetOutBandwidth ());
			AppendField (payload, "bandwidth.transit", transports.GetTransitBandwidth ());
			AppendField (payload, "bandwidth.in15", transports.GetInBandwidth15s ());
			AppendField (payload, "bandwidth.out15", transports.GetOutBandwidth15s ());
			AppendField (payload, "traffic.received", transports.GetTotalReceivedBytes ());
			i2p::util::OperationalMetrics::Read ().Publish (
				[&payload] (const auto & key, const auto & value) { AppendField (payload, key, value); });
			const auto pages = transports.GetHistory ().Snapshot ();
			AppendField (payload, "rates.generation", pages.front ().generation);
			for (size_t i = 0; i < pages.size (); ++i)
			{
				const auto key = "rates." + std::to_string (i + 1);
				AppendField (payload, key + ".in", pages[i].Encode (0));
				AppendField (payload, key + ".out", pages[i].Encode (1));
				AppendField (payload, key + ".transit", pages[i].Encode (2));
				AppendField (payload, key + ".rtt", pages[i].EncodeDelay (0));
				AppendField (payload, key + ".dbAge", pages[i].EncodeDelay (1));
				AppendField (payload, key + ".tunnelAge", pages[i].EncodeDelay (2));
			}
			if (const auto archive = transports.GetHistory ().ArchiveSnapshot ())
				for (size_t i = 0; i < archive->size (); ++i)
				{
					const auto key = "rates." + std::to_string (4 + i);
					const auto & page = (*archive)[i];
					AppendField (payload, key + ".in", page.Encode (0));
					AppendField (payload, key + ".out", page.Encode (1));
					AppendField (payload, key + ".transit", page.Encode (2));
				}
			AppendField (payload, "traffic.sent", transports.GetTotalSentBytes ());
			AppendField (payload, "traffic.transit", transports.GetTotalTransitTransmittedBytes ());
			AppendField (payload, "peers.count", transports.GetNumPeers ());
			AppendField (payload, "connections.count", transports.GetNumConnectedPeers ());

			const auto & tunnels = i2p::tunnel::tunnels;
			AppendField (payload, "tunnels.inbound", tunnels.CountInboundTunnels ());
			AppendField (payload, "tunnels.outbound", tunnels.CountOutboundTunnels ());
			AppendField (payload, "tunnels.transit", tunnels.CountTransitTunnels ());
			AppendField (payload, "tunnels.success", tunnels.GetTunnelCreationSuccessRate ());
			AppendField (payload, "tunnels.queue", tunnels.GetQueueSize ());
			AppendField (payload, "tunnels.build_queue", tunnels.GetTBMQueueSize ());

			const auto & netdb = i2p::data::netdb;
			AppendField (payload, "netdb.routers", netdb.GetNumRouters ());
			AppendField (payload, "netdb.floodfills", netdb.GetNumFloodfills ());
			AppendField (payload, "netdb.leasesets", netdb.GetNumLeaseSets ());
			AppendField (payload, "netdb.reseeding", netdb.IsReseeding ());
			const auto publication = i2p::context.GetPublicationStats ();
			AppendField (payload, "publication.acknowledged", publication.acknowledged);
			AppendField (payload, "publication.verified", publication.verified);
			AppendField (payload, "publication.unavailable", publication.unavailable);
			AppendField (payload, "publication.timed_out", publication.timedOut);
			AppendField (payload, "publication.resent", publication.resent);
			AppendField (payload, "publication.pending", publication.pending);
			const auto selection = transports.GetSelectionStats ();
			AppendField (payload, "transport.selection.ntcp2", selection.ntcp2);
			AppendField (payload, "transport.selection.ssu2", selection.ssu2);
			AppendField (payload, "transport.selection.mesh", selection.mesh);
			AppendField (payload, "transport.selection.reused", selection.reused);
			AppendField (payload, "transport.selection.capacity_fallback", selection.capacityFallback);
			AppendField (payload, "transport.selection.saturated", selection.saturated);
			const auto adminQueue = GetAdminQueueStatus ();
			AppendField (payload, "admin.queue.running", adminQueue.running);
			AppendField (payload, "admin.queue.busy", adminQueue.busy);
			AppendField (payload, "admin.queue.pending", adminQueue.pending);
			AppendField (payload, "admin.queue.capacity", adminQueue.capacity);
			return payload;
		}

		std::string TransportNames (uint8_t transports)
		{
			std::string names;
			auto append = [&names] (const char * name)
			{
				if (!names.empty ()) names.push_back (',');
				names.append (name);
			};
			if (transports & i2p::data::RouterInfo::eNTCP2V4) append ("NTCP2v4");
			if (transports & i2p::data::RouterInfo::eNTCP2V6) append ("NTCP2v6");
			if (transports & i2p::data::RouterInfo::eSSU2V4) append ("SSU2v4");
			if (transports & i2p::data::RouterInfo::eSSU2V6) append ("SSU2v6");
			if (transports & i2p::data::RouterInfo::eNTCP2V6Mesh) append ("Mesh");
			return names.empty () ? std::string ("none") : names;
		}

		void AppendPeerSnapshot (
			std::string & payload, std::string_view field, const i2p::transport::PeerSnapshot & peer)
		{
			std::string value = peer.ident.ToBase64 ();
			value.push_back ('|');
			value.append (std::to_string (peer.numAttempts));
			value.push_back ('|');
			value.append (std::to_string (peer.numSessions));
			value.push_back ('|');
			value.append (std::to_string (peer.transports));
			value.push_back ('|');
			value.push_back (peer.isHighBandwidth ? '1' : '0');
			value.push_back ('|');
			value.append (TransportNames (peer.transports));
			AppendField (payload, field, value);
		}

		std::string BuildPeers (uint32_t limit)
		{
			std::string payload;
			const auto peers = i2p::transport::transports.GetPeersSnapshot (limit);
			const auto total = i2p::transport::transports.GetNumPeers ();
			AppendField (payload, "peers.listed", peers.size ());
			AppendField (payload, "peers.total", total);
			AppendField (payload, "peers.truncated", total > peers.size ());
			for (const auto & peer : peers) AppendPeerSnapshot (payload, "peer", peer);
			return payload;
		}

		std::string BuildConnections (uint32_t limit)
		{
			std::string payload;
			const auto peers = i2p::transport::transports.GetConnectedPeersSnapshot (limit);
			const auto total = i2p::transport::transports.GetNumConnectedPeers ();
			AppendField (payload, "connections.count", peers.size ());
			AppendField (payload, "connections.listed", peers.size ());
			AppendField (payload, "connections.total", total);
			AppendField (payload, "connections.truncated", total > peers.size ());
			for (const auto & peer : peers) AppendPeerSnapshot (payload, "connection", peer);
			return payload;
		}

		std::string BuildTunnels ()
		{
			std::string payload;
			size_t count = 0;
			size_t total = 0;
			auto append = [&payload, &count, &total] (std::string_view direction, const auto & tunnel)
			{
				++total;
				if (!tunnel || count >= MAX_TUNNEL_RECORDS_PER_REQUEST) return;
				std::string value = std::to_string (tunnel->GetTunnelID ());
				value.push_back ('|');
				value.append (direction);
				value.push_back ('|');
				value.append (TunnelStateName (tunnel->GetState ()));
				value.push_back ('|');
				value.append (std::to_string (tunnel->GetNumHops ()));
				value.push_back ('|');
				value.append (std::to_string (tunnel->GetCreationTime ()));
				AppendField (payload, "tunnel", value);
				++count;
			};

			for (const auto & tunnel : i2p::tunnel::tunnels.GetInboundTunnelsList ()) append ("in", tunnel);
			for (const auto & tunnel : i2p::tunnel::tunnels.GetOutboundTunnelsList ()) append ("out", tunnel);
			for (const auto & tunnel : i2p::tunnel::tunnels.GetTransitTunnelsList ())
			{
				++total;
				if (!tunnel || count >= MAX_TUNNEL_RECORDS_PER_REQUEST) continue;
				std::string value = std::to_string (tunnel->GetTunnelID ());
				value.append ("|transit|n/a|0|");
				value.append (std::to_string (tunnel->GetCreationTime ()));
				AppendField (payload, "tunnel", value);
				++count;
			}
			AppendField (payload, "tunnels.listed", count);
			AppendField (payload, "tunnels.truncated", total > count);
			return payload;
		}

		std::string_view ReseedPhaseName (i2p::data::ReseedPhase phase)
		{
			switch (phase)
			{
			case i2p::data::ReseedPhase::Idle: return "idle";
			case i2p::data::ReseedPhase::Running: return "running";
			case i2p::data::ReseedPhase::Succeeded: return "succeeded";
			case i2p::data::ReseedPhase::Failed: return "failed";
			case i2p::data::ReseedPhase::Disabled: return "disabled";
			default: return "idle";
			}
		}

		std::string_view FloodfillHealthName (i2p::data::FloodfillHealth::Signal signal)
		{
			using Signal = i2p::data::FloodfillHealth::Signal;
			switch (signal)
			{
			case Signal::NotSampled: return "not-sampled";
			case Signal::WaitingClock: return "waiting-clock";
			case Signal::Skewed: return "skewed";
			case Signal::WaitingTransit: return "waiting-transit";
			case Signal::Ready: return "ready";
			}
			return "not-sampled";
		}

		std::string BuildNetDb ()
		{
			std::string payload;
			AppendField (payload, "netdb.routers", i2p::data::netdb.GetNumRouters ());
			AppendField (payload, "netdb.floodfills", i2p::data::netdb.GetNumFloodfills ());
			AppendField (payload, "netdb.leasesets", i2p::data::netdb.GetNumLeaseSets ());
			AppendField (payload, "netdb.reseeding", i2p::data::netdb.IsReseeding ());
			const auto routerAge = i2p::data::netdb.GetRouterAgeStatus ();
			AppendField (payload, "netdb.router_age.sampled", routerAge.sampled);
			AppendField (payload, "netdb.router_age.expired", routerAge.expired);
			AppendField (payload, "netdb.router_age.refresh_due", routerAge.refreshDue);
			AppendField (payload, "netdb.router_age.oldest_ms", routerAge.oldestMs);
			AppendField (payload, "netdb.router_age.rejected_capacity", routerAge.rejectedCapacity);
			AppendField (payload, "netdb.router_age.rejected_pressure", routerAge.rejectedPressure);
			AppendField (payload, "netdb.router_age.rejected_random", routerAge.rejectedRandom);
			AppendField (payload, "netdb.router_age.refresh_skipped", routerAge.refreshSkipped);
			AppendField (payload, "netdb.router_age.lookup_history", routerAge.lookupHistory);
			AppendField (payload, "netdb.router_age.lookup_suppressed", routerAge.lookupSuppressed);
			AppendField (payload, "netdb.router_age.pressure_evictions", routerAge.pressureEvictions);
			const auto leaseCache = i2p::data::netdb.GetLeaseSetCacheStatus ();
			AppendField (payload, "netdb.leaseset_cache.depth", leaseCache.depth);
			AppendField (payload, "netdb.leaseset_cache.capacity", leaseCache.capacity);
			AppendField (payload, "netdb.leaseset_cache.evictions", leaseCache.evictions);
			AppendField (payload, "netdb.leaseset_cache.expired", leaseCache.expired);
			AppendField (payload, "router.automatic_floodfill", i2p::data::netdb.IsAutomaticFloodfill ());
			AppendField (
				payload, "router.floodfill_health", FloodfillHealthName (i2p::data::netdb.GetFloodfillHealth ()));
			// Bounded, non-secret administrative view of the reseed job. It
			// never waits for the job and never carries a URL or a proxy.
			const auto reseed = i2p::data::netdb.GetReseedState ();
			AppendField (payload, "netdb.reseed.phase", ReseedPhaseName (reseed.phase));
			AppendField (payload, "netdb.reseed.request", reseed.request);
			AppendField (payload, "netdb.reseed.local", reseed.source != i2p::data::ReseedSource::Configured);
			AppendField (payload, "netdb.reseed.verifier", reseed.isolated);
			AppendField (payload, "netdb.reseed.imported", reseed.imported);
			AppendField (payload, "netdb.reseed.skipped", reseed.skippedStale);
			AppendField (payload, "netdb.reseed.enabled", reseed.enabled);
			AppendField (payload, "netdb.reseed.attempts", reseed.attempts);
			AppendField (payload, "netdb.reseed.succeeded", reseed.succeeded);
			AppendField (payload, "netdb.reseed.last_attempt_ms", reseed.lastAttemptMs);
			AppendField (payload, "netdb.reseed.last_success_ms", reseed.lastSuccessMs);
			AppendField (payload, "netdb.reseed.last_error",
				std::string_view (reseed.lastError).substr (0, i2p::data::RESEED_MAX_ERROR_LENGTH));
			AppendField (payload, "router.floodfill", i2p::context.IsFloodfill ());
			AppendField (payload, "router.hidden", i2p::context.IsHidden ());
			AppendField (payload, "router.family", i2p::context.GetFamily ());
			const auto blocklist = i2p::data::GetOperatorBlocklistStats ();
			AppendField (payload, "blocklist.loaded", blocklist.loaded);
			if (auto policy = i2p::data::GetRegionPolicy ())
				AppendField (payload, "blocklist.regions", policy->Count ());
			AppendField (payload, "blocklist.ipv4", blocklist.ipv4Ranges);
			AppendField (payload, "blocklist.ipv6", blocklist.ipv6Addresses);
			AppendField (payload, "blocklist.hashes", blocklist.routerHashes);
			AppendField (payload, "blocklist.runtime", i2p::data::GetRuntimeRouterBanCount ());
			return payload;
		}

		// Pages contain public directory fields only. A revision detects
		// changed membership and publication times, never authorizes edits.
		template <typename Rows, typename Key, typename Matches>
		void DirectoryPage (Rows & rows, const Request & query, Key key, Matches matches, std::string & payload)
		{
			if (query.argument.empty ()) return;
			const bool partial = rows.size () > 8192;
			if (partial) rows.resize (8192);
			std::erase_if (rows, [&] (const auto & row) { return !matches (row); });
			std::sort (rows.begin (), rows.end (),
				[&] (const auto & a, const auto & b) { return key (a).first < key (b).first; });
			uint64_t revision = 14695981039346656037ULL;
			const auto mix = [&] (uint64_t value) { revision = (revision ^ value) * 1099511628211ULL; };
			mix (i2p::util::Events ().Read ().generation);
			mix (query.type == RequestType::NetDbRouters ? 1 : 2);
			mix (partial);
			for (char ch : query.argument) mix (static_cast<unsigned char> (ch));
			for (const auto & row : rows)
			{
				const auto [hash, stamp] = key (row);
				for (size_t i = 0; i < 32; ++i) mix (hash.data ()[i]);
				mix (stamp);
			}
			if (!revision) revision = 1;
			const bool stale = query.pageRevision && query.pageRevision != revision;
			AppendField (payload, "page.revision", revision);
			AppendField (payload, "page.partial", partial);
			AppendField (payload, "page.stale", stale);
			AppendField (payload, "page.total", rows.size ());
			if (stale || query.pageOffset >= rows.size ()) return rows.clear ();
			rows.erase (rows.begin (), rows.begin () + query.pageOffset);
			if (rows.size () > query.limit) rows.resize (query.limit);
		}

		std::string BuildNetDbRouters (const Request & query, bool typesOnly = false)
		{
			std::string payload;
			const auto filter = RouterFilter::Parse (query.argument.empty () ? "all" : query.argument);
			if (!filter) return { };
			const auto cap = filter->capability;
			auto routers = i2p::data::netdb.GetRouterInfosSnapshot (query.argument.empty () ? query.limit : 8193);
			if (query.argument.empty ())
			{
				// Legacy NETDB-ROUTERS [limit] has no filter or paging
				// prefix. DirectoryPage() requires a filter token and would
				// otherwise return an empty snapshot for this command.
				if (routers.size () > query.limit) routers.resize (query.limit);
			}
			else
			{
				DirectoryPage (
					routers, query,
					[] (const auto & ri) { return std::pair { ri->GetIdentHash (), ri->GetTimestamp () }; },
					[&] (const auto & ri)
					{
						const auto id = ri->GetIdentity ();
						if (!id || !filter->Matches (id->GetSigningKeyType (), id->GetCryptoKeyType ())) return false;
						return cap == "all" || (cap == "ff" && ri->IsFloodfill ()) || (cap == "v4" && ri->IsV4 ())
							|| (cap == "v6" && ri->IsV6 ()) || (cap == "reachable" && !ri->IsUnreachable ())
							|| (cap == "family" && ri->VerifiedFamily () != 0)
							|| (cap == "fast" && ri->IsHighBandwidth ())
							|| (cap == "legacy" && ri->GetVersion () < i2p::data::NETDB_MIN_HIGHBANDWIDTH_VERSION)
							|| (cap == "modern" && ri->GetVersion () >= i2p::data::NETDB_MIN_HIGHBANDWIDTH_VERSION);
					},
					payload);
			}
			AppendField (payload, "netdb.routers.listed", routers.size ());
			for (const auto & router : routers)
			{
				const auto id = router->GetIdentity ();
				const auto types = id
					? std::to_string (id->GetSigningKeyType ()) + "/" + std::to_string (id->GetCryptoKeyType ())
					: std::string { };
				if (typesOnly)
				{
					AppendField (payload, "types", types + "/" + std::to_string (router->GetCaps ()));
					continue;
				}
				std::string value = router->GetIdentHash ().ToBase64 ();
				value.push_back ('|');
				value.append (std::to_string (router->GetVersion ()));
				value.push_back ('|');
				value.append (std::to_string (router->GetCaps ()));
				value.push_back ('|');
				value.push_back (router->IsFloodfill () ? '1' : '0');
				value.push_back ('|');
				value.push_back (router->IsV4 () ? '1' : '0');
				value.push_back ('|');
				value.push_back (router->IsV6 () ? '1' : '0');
				value.push_back ('|');
				value.append (std::to_string (router->GetTimestamp ()));
				value.push_back ('|');
				value.push_back (router->IsUnreachable () ? '0' : '1');
				if (!query.argument.empty ())
				{
					const auto & hash = router->GetIdentHash ();
					const auto facts = i2p::data::InspectProfile (hash);
					const char * reason = i2p::data::IsOperatorBlockedRouter (hash) ? "blocked"
						: i2p::data::IsRuntimeRouterBanned (hash)					? "banned"
						: !facts.resident											? "unknown"
						: facts.duplicate											? "duplicate"
						: facts.unreachable											? "unreachable"
						: facts.declined											? "declined"
						: facts.connected											? "connected"
																					: "resident";
					value += "|" + std::string (reason) + "|" + std::to_string (facts.agreed) + "|"
						+ std::to_string (facts.rejected);
					if (query.argument.find (':') != std::string::npos) value += "|" + types;
				}
				AppendField (payload, "netdb.router", value);
			}
			return payload;
		}

		std::string BuildNetDbLeaseSets (const Request & query)
		{
			std::string payload;
			auto leaseSets = i2p::data::netdb.GetLeaseSetsSnapshot (query.argument.empty () ? query.limit : 8193);
			std::erase_if (leaseSets, [] (const auto & entry) { return !entry.second; });
			if (query.argument.empty ())
			{
				// Legacy NETDB-LEASESETS [limit] has no filter or paging
				// prefix; keep its bounded snapshot semantics.
				if (leaseSets.size () > query.limit) leaseSets.resize (query.limit);
			}
			else
			{
				DirectoryPage (
					leaseSets, query,
					[] (const auto & entry) { return std::pair { entry.first, entry.second->GetExpirationTime () }; },
					[&] (const auto & entry)
					{
						return query.argument == "all"
							|| (query.argument == "valid" && entry.second->IsValid () && !entry.second->IsExpired ())
							|| (query.argument == "expired" && entry.second->IsExpired ())
							|| (query.argument == "ls1"
								&& entry.second->GetStoreType () == i2p::data::NETDB_STORE_TYPE_LEASESET)
							|| (query.argument == "ls2"
								&& entry.second->GetStoreType () == i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2)
							|| (query.argument == "encrypted"
								&& entry.second->GetStoreType () == i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
							|| (query.argument == "meta"
								&& entry.second->GetStoreType () == i2p::data::NETDB_STORE_TYPE_META_LEASESET2);
					},
					payload);
			}
			AppendField (payload, "netdb.leasesets.listed", leaseSets.size ());
			for (const auto & [ident, leaseSet] : leaseSets)
			{
				if (!leaseSet) continue;
				std::string value = ident.ToBase64 ();
				value.push_back ('|');
				value.append (std::to_string (leaseSet->GetStoreType ()));
				value.push_back ('|');
				value.append (std::to_string (leaseSet->GetEncryptionType ()));
				value.push_back ('|');
				value.append (std::to_string (leaseSet->GetExpirationTime ()));
				value.push_back ('|');
				value.append (std::to_string (leaseSet->GetEarliestLeaseDate ()));
				value.push_back ('|');
				value.push_back (leaseSet->IsValid () ? '1' : '0');
				value.push_back ('|');
				value.push_back (leaseSet->IsExpired () ? '1' : '0');
				AppendField (payload, "netdb.leaseset", value);
			}
			return payload;
		}

		std::string BuildAdminCommandResult (
			std::string_view action, const AdminCommand & command, const AdminCommandResult & result)
		{
			// The queue already executed the operation on the daemon-owned
			// administrative thread. This function only serializes the typed
			// outcome; it never touches router, tunnel or logger state.
			std::string payload;
			AppendField (payload, "admin", action);
			// A transition alone cannot distinguish two services that end
			// up in the same state. Echo only the closed service ID.
			if (command.kind == AdminCommandKind::ServiceSet)
				AppendField (payload, "service", AdminServiceName (command.service));
			std::string_view status = "error";
			if (result.code == AdminResultCode::Ok)
				status = "ok";
			else if (result.code == AdminResultCode::Accepted)
				status = "accepted";
			AppendField (payload, "result", status);
			AppendField (payload, "code", AdminResultCodeName (result.code));
			// Discrete outcome token for the verbs that have one. It is absent
			// for every other verb so an older client sees the same fields as
			// before.
			if (result.outcome != AdminOutcome::None)
				AppendField (payload, "outcome", AdminOutcomeName (result.outcome));
			AppendField (payload, "value", result.value);
			// A still-running timeout carries no applied state. Do not echo
			// default zeros as if they described the router.
			if (result.code != AdminResultCode::Accepted)
			{
				if (action == "transit") AppendField (payload, "transit", result.enabled);
				if (action == "online") AppendField (payload, "online", result.enabled);
				if (action == "log-reopen") AppendField (payload, "reopened", result.enabled);
				if (action == "tunnel-start" || action == "tunnel-stop" || action == "service-set")
					AppendField (payload, "running", result.enabled);
			}
			AppendField (payload, "message",
				std::string_view (result.message, std::min (result.messageLength, sizeof (result.message) - 1)));
			return payload;
		}

		std::string BuildDestinations ()
		{
			std::string payload;
			const auto destinations = i2p::client::context.GetDestinationsList ();
			size_t count = 0;
			for (const auto & entry : destinations)
			{
				if (count >= MAX_TUNNEL_RECORDS_PER_REQUEST) break;
				const auto & hash = entry.first;
				std::string value = hash.ToBase32 ();
				value.append (".b32.i2p|");
				value.append (hash.ToBase64 ());
				AppendField (payload, "destination", value);
				++count;
			}
			AppendField (payload, "destinations.count", count);
			AppendField (payload, "destinations.total", destinations.size ());
			AppendField (payload, "destinations.truncated", destinations.size () > count);
			return payload;
		}

		std::string BuildServices (uint32_t limit, bool auxiliaryOnly = false)
		{
			constexpr size_t payloadBudget = MAX_RESPONSE_PAYLOAD - 1024;
			std::string payload;
			size_t count = 0;
			bool serviceTruncated = false;
			auto add = [&] (std::string_view kind, std::string_view name, std::string_view endpoint,
						   std::string_view address, bool enabled)
			{
				if (count >= limit)
				{
					serviceTruncated = true;
					return;
				}
				std::string value (kind);
				value.push_back ('|');
				value.append (ServiceField (name));
				value.push_back ('|');
				value.append (ServiceField (endpoint));
				value.push_back ('|');
				value.append (ServiceField (address));
				value.push_back ('|');
				value.push_back (enabled ? '1' : '0');
				const auto rowSize = value.size () + 9;
				if (payload.size () + rowSize > payloadBudget)
				{
					serviceTruncated = true;
					return;
				}
				AppendField (payload, "service", value);
				++count;
			};
			auto addressOf = [] (const std::shared_ptr<const i2p::client::ClientDestination> & destination)
			{ return destination ? destination->GetIdentHash ().ToBase32 () + ".b32.i2p" : std::string (); };

			if (!auxiliaryOnly)
			{
				for (const auto & [endpoint, service] : i2p::client::context.GetClientTunnelsSnapshot ())
				{
					if (!service) continue;
					add ("tcp-client", service->GetName (), i2p::util::net::FormatEndpoint (endpoint),
						addressOf (service->GetLocalDestination ()), true);
				}
				for (const auto & entry : i2p::client::context.GetServerTunnelsSnapshot ())
				{
					const auto & service = entry.second;
					if (!service) continue;
					add ("tcp-server", service->GetName (),
						service->GetAddress () + ":" + std::to_string (service->GetPort ()),
						addressOf (service->GetLocalDestination ()), true);
				}
				for (const auto & [endpoint, service] : i2p::client::context.GetClientForwardsSnapshot ())
				{
					if (!service) continue;
					add ("udp-client", service->GetName (), i2p::util::net::FormatEndpoint (endpoint),
						addressOf (service->GetLocalDestination ()), true);
				}
				for (const auto & [key, service] : i2p::client::context.GetServerForwardsSnapshot ())
				{
					if (!service) continue;
					add ("udp-server", service->GetName (), "i2p port " + std::to_string (key.second),
						addressOf (service->GetLocalDestination ()), true);
				}
			}
			if (auto proxy = i2p::client::context.GetHttpProxy ())
				add ("http-proxy", proxy->GetName (), "local proxy", addressOf (proxy->GetLocalDestination ()), true);
			if (auto proxy = i2p::client::context.GetSocksProxy ())
				add ("socks-proxy", proxy->GetName (), "local proxy", addressOf (proxy->GetLocalDestination ()), true);
			const auto runtime = i2p::client::context.GetRuntimeServiceStates ();
			add ("sam", "SAM bridge", "local control", { }, runtime.sam.running);
			add ("bob", "BOB command channel", "local control", { }, runtime.bob.running);
			add ("i2cp", "I2CP server", "local control", { }, runtime.i2cp.running);
			AppendField (payload, "service.count", count);
			AppendField (payload, "service.truncated", serviceTruncated);
			if (auxiliaryOnly) return payload;

			// Configured client/server tunnels, each with its unique service
			// name, kind and running state so the console can start or stop
			// exactly one of them. Only public labels are published: no
			// private keys, no identity files and no local filesystem path
			// beyond the already-published listener endpoint. Each field is
			// additionally capped so a hostile configuration value cannot
			// turn one row into a large snapshot.
			size_t tunnelCount = 0;
			bool tunnelTruncated = false;
			for (const auto & service : i2p::client::context.GetTunnelServices ())
			{
				if (tunnelCount >= limit)
				{
					tunnelTruncated = true;
					break;
				}
				std::string value = ServiceField (service.name);
				value.push_back ('|');
				value.append (ServiceField (service.kind));
				value.push_back ('|');
				value.push_back (service.running ? '1' : '0');
				value.push_back ('|');
				value.append (ServiceField (service.localEndpoint));
				value.push_back ('|');
				value.append (ServiceField (service.destination));
				const auto rowSize = value.size () + 23;
				if (payload.size () + rowSize > payloadBudget)
				{
					tunnelTruncated = true;
					break;
				}
				AppendField (payload, "tunnel.service", value);
				++tunnelCount;
			}
			AppendField (payload, "tunnel.service.count", tunnelCount);
			AppendField (payload, "tunnel.service.truncated", tunnelTruncated);

			// Additive bounded runtime lifecycle rows. The auxiliary tunnel
			// inventory above returns before this block, so existing Android
			// and console parsers keep their exact response shape.
			RuntimeServiceAvailability control;
			if (auto provider = g_I2PControlStatusProvider.load (std::memory_order_acquire))
				control = provider ();
			else
			{
				bool enabled = false;
				i2p::config::GetOption ("i2pcontrol.enabled", enabled);
				control.configured = enabled;
			}
			size_t runtimeCount = 0;
			auto addRuntime = [&] (std::string_view id, bool running, bool configured)
			{
				std::string value (id);
				value.push_back ('|');
				value.push_back (running ? '1' : '0');
				value.push_back ('|');
				value.push_back (configured ? '1' : '0');
				if (payload.size () + value.size () + 32 > payloadBudget) return;
				AppendField (payload, "runtime.service", value);
				++runtimeCount;
			};
			addRuntime ("sam", runtime.sam.running, runtime.sam.configured);
			addRuntime ("bob", runtime.bob.running, runtime.bob.configured);
			addRuntime ("i2cp", runtime.i2cp.running, runtime.i2cp.configured);
			addRuntime ("i2pcontrol", control.running, control.configured);
			AppendField (payload, "runtime.service.count", runtimeCount);
			return payload;
		}

		std::optional<i2p::data::IdentHash> ResolveIdentityArtRouterHash ()
		{
			if (const auto snapshot = i2p::context.GetRouterInfoSnapshot ()) return snapshot->GetIdentHash ();
			if (const auto identity = i2p::context.GetIdentity ()) return identity->GetIdentHash ();
			return std::nullopt;
		}

		std::optional<i2p::data::IdentHash> ResolveIdentityArtServiceHash (std::string_view ticket)
		{
			if (!TunnelTicket (ticket)) return std::nullopt;
			for (const auto & row : i2p::client::context.TunnelInventory ())
			{
				if (row.ticket != ticket) continue;
				// Only live public server rows with a canonical 32-byte
				// destination hash can produce a visual identity aid.
				if (!IsPublicIdentityArtServiceKind (row.kind) || !AddressLabel (row.destination)) return std::nullopt;
				i2p::data::IdentHash hash;
				if (hash.FromBase32 (row.destination) != i2p::data::IdentHash::len) return std::nullopt;
				if (hash.IsZero () || hash.ToBase32 () != row.destination) return std::nullopt;
				return hash;
			}
			return std::nullopt;
		}

		std::string BuildIdentityArt (const Request & query)
		{
			const auto resolved = query.identityArtSubject == IdentityArtSubject::Router
				? ResolveIdentityArtRouterHash ()
				: ResolveIdentityArtServiceHash (query.argument);
			if (!resolved || resolved->IsZero ()) return { };
			const auto & hash = *resolved;
			const auto rendered = i2p::identicon::RenderRandomArt (
				std::span<const uint8_t> (hash.data (), i2p::data::IdentHash::len), "SHA", 256, false, { });
			if (!rendered) return { };
			const auto identity
				= query.identityArtSubject == IdentityArtSubject::Router ? hash.ToBase64 () : hash.ToBase32 ();
			const auto payload = EncodeIdentityArtPayload (query.identityArtSubject, identity, *rendered);
			if (!payload) return { };
			return *payload;
		}

		std::string BuildIdentityIcon (const Request & query)
		{
			const auto resolved = query.identityArtSubject == IdentityArtSubject::Router
				? ResolveIdentityArtRouterHash ()
				: ResolveIdentityArtServiceHash (query.argument);
			if (!resolved || resolved->IsZero ()) return { };
			const auto & hash = *resolved;
			const auto code = i2p::identicon::JavaArraysHashCode (
				std::span<const uint8_t> (hash.data (), i2p::data::IdentHash::len));
			const auto descriptor = i2p::identicon::DescribeIdenticon (code, IDENTITY_ICON_SIZE);
			const auto colorValue = [] (i2p::identicon::IdenticonColor color) -> uint32_t
			{
				return (static_cast<uint32_t> (color.red) << 16) | (static_cast<uint32_t> (color.green) << 8)
					| static_cast<uint32_t> (color.blue);
			};
			IdentityIconResponse response;
			response.subject = query.identityArtSubject;
			response.identity
				= query.identityArtSubject == IdentityArtSubject::Router ? hash.ToBase64 () : hash.ToBase32 ();
			response.size = descriptor.size;
			response.foreground = colorValue (descriptor.foreground);
			response.background = colorValue (descriptor.background);
			response.hasStroke = descriptor.hasStroke;
			response.strokeColor = descriptor.hasStroke ? colorValue (descriptor.stroke) : 0;
			for (size_t row = 0; row < 3; ++row)
			{
				for (size_t column = 0; column < 3; ++column)
				{
					const auto geometry = i2p::identicon::DescribeIdenticonPatch (descriptor, row, column);
					if (!geometry) return { };
					auto & patch = response.patches[row][column];
					patch.type = geometry->type;
					patch.rotation = geometry->rotation;
					patch.invert = geometry->invert;
					patch.stroked = geometry->stroked;
					patch.vertexCount = geometry->vertexCount;
					for (size_t i = 0; i < geometry->vertexCount; ++i)
					{
						patch.vertices[i] = IdentityIconPoint { geometry->vertices[i].x, geometry->vertices[i].y };
					}
				}
			}
			const auto payload = EncodeIdentityIconPayload (response);
			if (!payload) return { };
			return *payload;
		}

		std::string BuildAddressBook (uint32_t limit)
		{
			std::string payload;
			auto entries = i2p::client::context.GetAddressBook ().GetEntries (static_cast<size_t> (limit) + 1);
			const bool truncated = entries.size () > limit;
			if (truncated) entries.resize (limit);
			AppendField (payload, "address.count", entries.size ());
			AppendField (payload, "address.truncated", truncated);
			for (const auto & entry : entries)
			{
				std::string value = entry.name;
				value.push_back ('|');
				value.append (entry.destination);
				value.push_back ('|');
				value.push_back (entry.blinded ? '1' : '0');
				AppendField (payload, "address", value);
			}
			return payload;
		}

		// Snapshot stored merge conflicts for the bounded TUI view. Rows
		// expose only canonical host/hash labels and sanitized source
		// labels; no full destination, URL or filesystem path is emitted.
		// The book lock owns the revision and row set; callers must present
		// the returned revision with a later resolution.
		std::string BuildAddressConflicts (uint32_t limit)
		{
			std::string payload;
			const auto page = i2p::client::context.GetAddressBook ().GetConflicts (static_cast<size_t> (limit));
			std::vector<std::string> rows;
			rows.reserve (page.entries.size ());
			for (const auto & entry : page.entries)
			{
				if (rows.size () >= limit) break;
				if (!AddressHostName (entry.name) || !AddressLabel (entry.offered)) continue;
				if (!entry.current.empty () && !AddressLabel (entry.current)) continue;
				std::string row = ServiceField (entry.name);
				row.push_back ('|');
				row.append (entry.offered);
				row.push_back ('|');
				row.append (entry.current.empty () ? "-" : ServiceField (entry.current));
				row.push_back ('|');
				row.append (entry.offeredSource.empty () ? "-" : ServiceField (entry.offeredSource));
				row.push_back ('|');
				row.append (entry.currentSource.empty () ? "-" : ServiceField (entry.currentSource));
				rows.push_back (std::move (row));
			}
			AppendField (payload, "revision", page.revision);
			AppendField (payload, "conflict.count", rows.size ());
			AppendField (payload, "conflict.truncated", page.truncated);
			for (const auto & row : rows) AppendField (payload, "conflict", row);
			return payload;
		}

		std::string BuildBlockedAddresses (uint32_t limit)
		{
			std::string payload;
			auto patterns = i2p::client::context.GetAddressBook ().GetDeletedHosts (static_cast<size_t> (limit) + 1);
			const bool truncated = patterns.size () > limit;
			if (truncated) patterns.resize (limit);
			AppendField (payload, "blocked.count", patterns.size ());
			AppendField (payload, "blocked.truncated", truncated);
			for (const auto & pattern : patterns) AppendField (payload, "blocked", pattern);
			return payload;
		}

		std::string BuildSubscriptions (uint32_t limit)
		{
			std::string payload;
			auto urls = i2p::client::context.GetAddressBook ().GetSubscriptions (static_cast<size_t> (limit) + 1);
			const bool truncated = urls.size () > limit;
			if (truncated) urls.resize (limit);
			AppendField (payload, "subscription.count", urls.size ());
			AppendField (payload, "subscription.truncated", truncated);
			for (const auto & url : urls) AppendField (payload, "subscription", url);
			return payload;
		}

		std::string BuildBlocklist (uint32_t limit)
		{
			std::string payload;
			const auto stats = i2p::data::GetOperatorBlocklistStats ();
			AppendField (payload, "blocklist.loaded", stats.loaded);
			if (auto policy = i2p::data::GetRegionPolicy ())
				AppendField (payload, "blocklist.regions", policy->Count ());
			AppendField (payload, "blocklist.ipv4", stats.ipv4Ranges);
			AppendField (payload, "blocklist.ipv6", stats.ipv6Addresses);
			AppendField (payload, "blocklist.hashes", stats.routerHashes);
			std::vector<i2p::data::IdentHash> bans;
			i2p::data::GetRuntimeRouterBans (bans, static_cast<size_t> (limit) + 1);
			const bool truncated = bans.size () > limit;
			if (truncated) bans.resize (limit);
			AppendField (payload, "blocklist.runtime", i2p::data::GetRuntimeRouterBanCount ());
			AppendField (payload, "blocklist.listed", bans.size ());
			AppendField (payload, "blocklist.truncated", truncated);
			for (size_t i = 0; i < bans.size (); ++i) AppendField (payload, "blocklist.banned", bans[i].ToBase64 ());
			return payload;
		}

		std::string BuildSybil (uint32_t limit)
		{
			std::string payload;
			auto statusProvider = g_SybilStatusProvider.load (std::memory_order_acquire);
			auto reportProvider = g_SybilReportProvider.load (std::memory_order_acquire);
			AppendField (payload, "sybil.available", statusProvider && reportProvider);
			if (!statusProvider || !reportProvider) return payload;
			const auto status = statusProvider ();
			AppendField (payload, "sybil.enabled", status.enabled);
			AppendField (payload, "sybil.running", status.running);
			AppendField (payload, "sybil.have-report", status.haveReport);
			AppendField (payload, "sybil.last-success", status.lastRunSuccess);
			AppendField (payload, "sybil.blocking", status.enableBlocking);
			AppendField (payload, "sybil.generation", status.generation);
			AppendField (payload, "sybil.last-run", status.lastRunTimeMs);
			AppendField (payload, "sybil.next-run", status.nextRunInMs);
			AppendField (payload, "sybil.entries", status.entryCount);
			AppendField (payload, "sybil.overthreshold", status.overThresholdCount);
			i2p::data::SybilReport report;
			if (!reportProvider (report)) return payload;
			AppendField (payload, "sybil.generated", report.generatedAt);
			AppendField (payload, "sybil.analyzed", report.analyzedRouters);
			AppendField (payload, "sybil.floodfills", report.floodfillCount);
			AppendField (payload, "sybil.scored", report.scoredRouters);
			AppendField (payload, "sybil.pairs", report.pairCount);
			AppendField (payload, "sybil.includeall", report.includeAll);
			AppendField (payload, "sybil.input-truncated", report.inputTruncated);
			AppendField (payload, "sybil.destinations-truncated", report.destinationsTruncated);
			AppendField (payload, "sybil.pair-limit", report.pairLimitReached);
			AppendField (payload, "sybil.entries-truncated", report.entriesTruncated);
			AppendField (payload, "sybil.threshold", i2p::data::SybilFormatFixed2 (report.threshold));
			constexpr size_t payloadBudget = MAX_RESPONSE_PAYLOAD - 1024;
			size_t listed = 0;
			bool truncated = report.entries.size () > limit;
			for (const auto & entry : report.entries)
			{
				if (listed >= limit)
				{
					truncated = true;
					break;
				}
				std::string value = entry.hash.ToBase64 ();
				value.push_back ('|');
				value.append (i2p::data::SybilFormatFixed2 (entry.points));
				value.push_back ('|');
				for (size_t i = 0; i < entry.reasons.size (); ++i)
				{
					if (i) value.push_back ('|');
					value.append (entry.reasons[i]);
				}
				if (payload.size () + value.size () + 32 > payloadBudget)
				{
					truncated = true;
					break;
				}
				AppendField (payload, "sybil.entry", value);
				++listed;
			}
			AppendField (payload, "sybil.listed", listed);
			AppendField (payload, "sybil.truncated", truncated);
			return payload;
		}

		std::string BuildConfig ()
		{
			std::string payload;
			payload.reserve (4096);
			AppendField (payload, "config.schema", 1);
			// CONFIG remains a read-only snapshot. Live edits use
			// CONFIG-PREVIEW followed by ADMIN CONFIG-APPLY.
			AppendField (payload, "config.readonly", true);

			size_t index = 0;
			auto append = [&payload, &index] (const ConfigOptionDescriptor & option, std::string_view value)
			{
				if (index >= MAX_CONFIG_RECORDS_PER_REQUEST) return;
				const auto prefix = "config.option." + std::to_string (index);
				AppendField (payload, prefix + ".name", option.name);
				AppendField (payload, prefix + ".type", ConfigTypeName (option.kind));
				AppendField (payload, prefix + ".action", ConfigActionName (option.action));
				AppendField (payload, prefix + ".value", value);
				++index;
			};

			for (const auto & option : CONFIG_OPTIONS) append (option, GetConfigOptionDisplayValue (option));

			// Report what was actually emitted, not the compile-time array
			// size, so a future bound regression stays observable.
			AppendField (payload, "config.count", static_cast<uint64_t> (index));
			return payload;
		}

		std::string BuildLogs (uint64_t after, uint32_t limit)
		{
			std::string payload;
			auto records = i2p::log::Logger ().GetRecent (after, static_cast<size_t> (limit) + 1);
			const bool truncated = records.size () > limit;
			if (truncated) records.resize (limit);
			AppendField (payload, "logs.count", records.size ());
			AppendField (payload, "logs.truncated", truncated);
			if (!records.empty () && records.front ().sequence > after && records.front ().sequence - after > 1)
				AppendField (payload, "logs.gap", true);
			for (const auto & record : records)
			{
				std::string value = std::to_string (record.sequence);
				value.push_back ('|');
				value.append (std::to_string (static_cast<uint64_t> (record.timestamp)));
				value.push_back ('|');
				value.append (std::to_string (static_cast<int> (record.level)));
				value.push_back ('|');
				value.append (SanitizeTuiLogText (record.text));
				AppendField (payload, "log", value);
			}
			return payload;
		}

#ifndef NO_TORRENTS
		using TorrentsTunnelPtr = std::shared_ptr<i2p::torrents::TorrentsTunnel>;

		std::vector<TorrentsTunnelPtr> GetSortedTorrentsTunnels ()
		{
			return i2p::client::context.GetTorrentsTunnelsSnapshot ();
		}

		using i2p::torrents::ControlPage;
		using i2p::torrents::PageSection;
		i2p::expected<i2p::torrents::TorrentsSnapshot, std::string> GetTunnelSnapshot (
			const TorrentsTunnelPtr & tunnel, ControlPage page = { PageSection::Session })
		{
			if (!tunnel) return i2p::unexpected ("torrent tunnel not found");
			auto snapshot = tunnel->GetControlSnapshot (i2p::torrents::CONTROL_DEFAULT_TIMEOUT, page);
			if (!snapshot) return i2p::unexpected ("torrent snapshot timed out");
			return std::move (*snapshot);
		}

		void AppendPage (std::string & payload, const i2p::torrents::ControlSlice & page)
		{
			AppendField (payload, "page.total", page.total);
			AppendField (payload, "page.offset", page.offset);
			AppendField (payload, "page.count", page.count);
			AppendField (payload, "page.revision", page.revision);
			if (page.cursor) AppendField (payload, "page.cursor", page.cursor);
			AppendField (payload, "page.stale", page.stale);
			AppendField (payload, "page.next", page.offset + page.count < page.total ? page.offset + page.count : 0);
		}

		void AppendTorrentSummary (
			std::string & payload, std::string_view prefix, const i2p::torrents::TorrentInfo & torrent)
		{
			auto field = [prefix] (std::string_view suffix)
			{
				std::string name (prefix);
				name.push_back ('.');
				name.append (suffix);
				return name;
			};
			AppendField (payload, field ("id"), torrent.id);
			AppendField (payload, field ("name"), torrent.name);
			AppendField (payload, field ("status"), torrent.status);
			AppendField (payload, field ("error"), torrent.error);
			AppendField (payload, field ("hash"), torrent.hash);
			AppendField (payload, field ("magnet"), torrent.magnet);
			AppendField (payload, field ("total"), torrent.totalSize);
			AppendField (payload, field ("wanted"), torrent.wantedSize);
			AppendField (payload, field ("have"), torrent.have);
			AppendField (payload, field ("private"), torrent.privateTorrent);
			AppendField (payload, field ("downloaded"), torrent.downloaded);
			AppendField (payload, field ("uploaded"), torrent.uploaded);
			AppendField (payload, field ("downRate"), torrent.downRate);
			AppendField (payload, field ("upRate"), torrent.upRate);
			AppendField (payload, field ("peers"), torrent.peers);
			AppendField (payload, field ("seeders"), torrent.seeders);
			AppendField (payload, field ("leechers"), torrent.leechers);
			AppendField (payload, field ("percent"), std::to_string (torrent.percent));
			AppendField (payload, field ("eta"),
				torrent.etaSeconds ? static_cast<int64_t> (*torrent.etaSeconds) : static_cast<int64_t> (-1));
			AppendField (payload, field ("recoveryHeld"), torrent.recoveryHeld);
		}

		void AppendTorrentDetail (std::string & payload, const i2p::torrents::TorrentInfo & torrent,
			uint32_t commentOffset, uint32_t commentLimit, size_t offset)
		{
			AppendTorrentSummary (payload, "detail", torrent);
			AppendField (payload, "detail.swarmSeed", torrent.swarmSeed);
			AppendField (payload, "detail.trackerRevision", torrent.trackerRevision);
			AppendField (payload, "detail.lastTrackerEdit", torrent.lastTrackerEdit);
			AppendField (payload, "detail.trackerPending", torrent.trackerPending);
			AppendField (payload, "detail.trackerError", torrent.trackerError);
			const auto & check = torrent.verification;
			AppendField (payload, "detail.checkJob", check.generation);
			AppendField (payload, "detail.checkActive", check.active);
			AppendField (payload, "detail.checkTotal", check.total);
			AppendField (payload, "detail.checkDone", check.checked);
			AppendField (payload, "detail.checkInvalid", check.invalid);
			AppendField (payload, "detail.checkErrors", check.errors);
			AppendField (payload, "detail.policyRevision", torrent.policyRevision);
			AppendField (payload, "detail.effectivePeers", torrent.maxPeers);
			AppendField (payload, "detail.metadataUploaded", torrent.metadataUploaded);
			AppendField (payload, "detail.metadataRejected", torrent.metadataRejected);
			AppendField (payload, "detail.inOrder", torrent.inOrder);
			AppendField (payload, "detail.historyEnabled", torrent.historyEnabled);
			AppendField (payload, "detail.webHost", torrent.webHost);
			AppendField (payload, "detail.webActive", torrent.webActive);
			AppendField (payload, "detail.webEnabled", torrent.webEnabled);
			AppendField (payload, "detail.webSlot", torrent.webSlot);
			AppendField (payload, "detail.webTotal", torrent.webTotal);
			for (size_t i = 0; i < torrent.webSources.size (); ++i)
			{
				const auto prefix = "web." + std::to_string (i);
				const auto & source = torrent.webSources[i];
				AppendField (payload, prefix + ".index", offset + i);
				AppendField (payload, prefix + ".slot", source.slot);
				AppendField (payload, prefix + ".host", source.host);
				AppendField (payload, prefix + ".retry", source.retrySeconds);
			}
			AppendField (payload, "detail.uploadedHistory", torrent.uploadedHistory);
			AppendField (payload, "detail.activityHour", torrent.activityHour);
			AppendField (payload, "detail.addedHour", torrent.addedHour);
			AppendField (payload, "detail.completedHour", torrent.completedHour);
			AppendField (payload, "detail.settingsPending", torrent.settingsPending);
			AppendField (payload, "detail.settingsError", !torrent.commentPersistenceError.empty ());
			AppendField (payload, "detail.comment", torrent.metaComment);
			AppendField (payload, "detail.createdBy", torrent.createdBy);
			AppendField (payload, "comments.enabled", torrent.commentsEnabled);
			AppendField (payload, "comments.view", static_cast<unsigned> (torrent.commentView));
			AppendField (payload, "comments.total", torrent.commentCount);
			// Classification covers the active comment view (the
			// snapshot's Present() rows), not only the emitted page.
			// Hidden records remain countable after a page boundary, while
			// rating-only records and masked fields follow the active view.
			AppendField (payload, "comments.visible", torrent.commentVisibleCount);
			AppendField (payload, "comments.hidden", torrent.commentHiddenCount);
			AppendField (payload, "comments.local", torrent.commentLocalCount);
			// One response emits at most MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST
			// records. Clients page with TORRENT-DETAIL &lt;tunnel&gt;
			// &lt;id&gt; &lt;offset&gt; &lt;limit&gt;; without the page
			// arguments this is the newest page, which is exactly the response
			// earlier clients already parse.
			const auto page = i2p::torrents::SliceCommentPage (torrent.comments.size (), commentOffset, commentLimit);
			// comments.offset/count describe the emitted slice; comments.total
			// is the active view's row count, so clients must not iterate count
			// against a truncated comments array or assume masked rows exist.
			AppendField (payload, "comments.offset", page.offset);
			AppendField (payload, "comments.count", page.count);
			AppendField (payload, "comments.ratingCount", torrent.ratingCount);
			{
				char average[16];
				std::snprintf (average, sizeof (average), "%.1f", torrent.averageRating);
				AppendField (payload, "comments.average", average);
			}
			AppendField (payload, "comments.persistenceError", torrent.commentPersistenceError);
			for (size_t i = 0; i < page.count; ++i)
			{
				const auto & comment = torrent.comments[page.offset + i];
				auto prefix = "comment." + std::to_string (i);
				AppendField (payload, prefix + ".id", comment.localId);
				AppendField (payload, prefix + ".owner", comment.owner);
				AppendField (payload, prefix + ".text", comment.text);
				AppendField (payload, prefix + ".rating", comment.rating);
				AppendField (payload, prefix + ".time", comment.time);
				AppendField (payload, prefix + ".hidden", comment.hidden);
				AppendField (payload, prefix + ".local", comment.local);
			}
			AppendField (payload, "comments.truncated", page.truncated);

			size_t count = 0;
			for (const auto & file : torrent.files)
			{
				if (count++ >= MAX_TORRENT_FILE_RECORDS_PER_REQUEST) break;
				auto prefix = "file." + std::to_string (count - 1);
				AppendField (payload, prefix + ".index", offset + count - 1);
				AppendField (payload, prefix + ".name", file.name);
				AppendField (payload, prefix + ".length", file.length);
				AppendField (payload, prefix + ".completed", file.completed);
				AppendField (payload, prefix + ".priority", file.priority);
			}
			count = 0;
			for (const auto & peer : torrent.peerDetails)
			{
				if (count++ >= MAX_TORRENT_PEER_RECORDS_PER_REQUEST) break;
				auto prefix = "peer." + std::to_string (count - 1);
				AppendField (payload, prefix + ".index", offset + count - 1);
				AppendField (payload, prefix + ".ident", peer.ident);
				AppendField (payload, prefix + ".client", peer.client);
				AppendField (payload, prefix + ".flags", peer.flags);
				AppendField (payload, prefix + ".progress", std::to_string (peer.progress));
				AppendField (payload, prefix + ".downRate", peer.downRate);
				AppendField (payload, prefix + ".upRate", peer.upRate);
			}
			count = 0;
			for (const auto & tracker : torrent.trackers)
			{
				if (count++ >= MAX_TORRENT_TRACKER_RECORDS_PER_REQUEST) break;
				auto prefix = "tracker." + std::to_string (count - 1);
				AppendField (payload, prefix + ".index", offset + count - 1);
				AppendField (payload, prefix + ".announce", tracker.announce);
				AppendField (payload, prefix + ".tier", tracker.tier);
				AppendField (payload, prefix + ".slot", tracker.slot);
				AppendField (payload, prefix + ".shareable", tracker.shareable);
				AppendField (payload, prefix + ".primary", tracker.primary);
				AppendField (payload, prefix + ".peers", tracker.peers);
				AppendField (payload, prefix + ".seeders", tracker.seeders);
				AppendField (payload, prefix + ".leechers", tracker.leechers);
				AppendField (payload, prefix + ".lastResult", tracker.lastResult);
				AppendField (payload, prefix + ".lastAnnounce", tracker.lastAnnounce);
				AppendField (payload, prefix + ".nextAnnounce", tracker.nextAnnounce);
			}
		}

		std::string BuildTorrentTunnelList ()
		{
			std::string payload;
			auto tunnels = GetSortedTorrentsTunnels ();
			size_t count = std::min<size_t> (tunnels.size (), MAX_TORRENT_RECORDS_PER_REQUEST);
			AppendField (payload, "torrent.tunnels", count);
			AppendField (payload, "torrent.tunnels.total", tunnels.size ());
			AppendField (payload, "torrent.tunnels.truncated", tunnels.size () > count);
			for (size_t i = 0; i < count; i++)
			{
				auto prefix = "torrent.tunnel." + std::to_string (i);
				AppendField (payload, prefix + ".name", tunnels[i]->GetName ());
				AppendField (payload, prefix + ".torrents", tunnels[i]->GetTorrentIDs ().size ());
				AppendField (payload, prefix + ".index", i);
			}
			return payload;
		}

		i2p::expected<std::string, std::string> BuildTorrentList (uint32_t tunnelIndex, ControlPage page)
		{
			auto tunnels = GetSortedTorrentsTunnels ();
			if (tunnelIndex >= tunnels.size ()) return i2p::unexpected ("torrent tunnel not found");
			auto snapshot = GetTunnelSnapshot (tunnels[tunnelIndex], page);
			if (!snapshot) return i2p::unexpected (snapshot.error ());

			std::string payload;
			AppendField (payload, "torrent.tunnel.index", tunnelIndex);
			AppendField (payload, "torrent.tunnel.name", snapshot->tunnelName);
			size_t count = 0;
			for (const auto & torrent : snapshot->torrents)
			{
				std::string row;
				const auto prefix = "torrent." + std::to_string (count);
				AppendField (row, prefix + ".index", snapshot->page.offset + count);
				AppendTorrentSummary (row, prefix, torrent);
				if (payload.size () + row.size () > MAX_RESPONSE_PAYLOAD - 512) break;
				payload += row;
				++count;
			}
			if (!count && !snapshot->torrents.empty ()) return i2p::unexpected ("torrent row too large");
			snapshot->page.count = count;
			AppendPage (payload, snapshot->page);
			AppendField (payload, "torrent.count", count);
			return payload;
		}

		i2p::expected<std::string, std::string> BuildTorrentDetail (uint32_t tunnelIndex, int torrentId,
			uint32_t commentOffset, uint32_t commentLimit, ControlPage page = { PageSection::Detail })
		{
			auto tunnels = GetSortedTorrentsTunnels ();
			if (tunnelIndex >= tunnels.size ()) return i2p::unexpected ("torrent tunnel not found");
			page.torrentId = torrentId;
			auto snapshot = GetTunnelSnapshot (tunnels[tunnelIndex], page);
			if (!snapshot) return i2p::unexpected (snapshot.error ());

			auto it = std::find_if (snapshot->torrents.begin (), snapshot->torrents.end (),
				[torrentId] (const auto & torrent) { return torrent.id == torrentId; });
			std::string payload;
			if (!page.magnetSlots.empty ())
			{
				if (it == snapshot->torrents.end ())
					AppendField (
						payload, "magnet.state", std::string (snapshot->magnetTooLong ? "too-long" : "rejected"));
				else
				{
					AppendField (payload, "magnet.state", std::string ("ok"));
					AppendField (payload, "magnet.id", it->id);
					AppendField (payload, "magnet.hash", it->hash);
					AppendField (payload, "magnet.revision", it->trackerRevision);
					AppendField (payload, "magnet.uri", it->magnet);
				}
				return payload;
			}
			if (it == snapshot->torrents.end ()) return i2p::unexpected ("torrent not found");
			// A directory picker can outlive a tunnel reload. Return the
			// identity from the same snapshot as the torrent ID and hash.
			AppendField (payload, "torrent.tunnel.index", tunnelIndex);
			AppendField (payload, "torrent.tunnel.name", snapshot->tunnelName);
			AppendField (payload, "detail.listRevision", snapshot->listRevision);
			if (page.section != PageSection::Detail) AppendPage (payload, snapshot->page);
			AppendTorrentDetail (payload, *it, commentOffset, commentLimit, snapshot->page.offset);
			return payload;
		}

		i2p::expected<std::string, std::string> BuildTorrentSession (uint32_t tunnelIndex)
		{
			auto tunnels = GetSortedTorrentsTunnels ();
			if (tunnelIndex >= tunnels.size ()) return i2p::unexpected ("torrent tunnel not found");
			auto snapshot = GetTunnelSnapshot (tunnels[tunnelIndex]);
			if (!snapshot) return i2p::unexpected (snapshot.error ());

			std::string payload;
			AppendField (payload, "session.downloaded", snapshot->session.downloaded);
			AppendField (payload, "session.uploaded", snapshot->session.uploaded);
			AppendField (payload, "session.active", snapshot->session.active);
			AppendField (payload, "session.paused", snapshot->session.paused);
			AppendField (payload, "session.downloadKiB", snapshot->session.downloadKiB);
			AppendField (payload, "session.uploadKiB", snapshot->session.uploadKiB);
			AppendField (payload, "session.uploadSlots", snapshot->session.uploadSlots);
			const auto & session = snapshot->session;
			AppendField (payload, "session.protocolRejected", session.protocolRejected);
			AppendField (payload, "session.metadataUploaded", session.metadataUploaded);
			AppendField (payload, "session.metadataRejected", session.metadataRejected);
			AppendField (payload, "session.peerCeiling", snapshot->maxPeersPerTorrent);
			AppendField (payload, "session.maxTotalPeers", snapshot->maxTotalPeers);
			AppendField (payload, "session.minEffective", session.minEffective);
			AppendField (payload, "session.maxEffective", session.maxEffective);
			AppendField (payload, "session.protocolWindowSeconds", session.protocolWindowSeconds);
			AppendField (payload, "session.limitsRevision", session.limitsRevision);
			AppendField (payload, "session.limitsPending", session.limitsPending);
			AppendField (payload, "session.limitsError", session.limitsError);
			AppendField (payload, "session.limitsPersisted", session.limitsPersisted);
			AppendField (payload, "session.limitsConfigured", session.limitsConfigured);
			AppendField (payload, "session.limitsClamped", session.limitsClamped);
			AppendField (payload, "session.startupRevision", session.startupRevision);
			AppendField (payload, "session.historyDefault", session.historyDefault);
			AppendField (payload, "session.startup",
				session.startup.pause ? std::string ("pause") : std::to_string (session.startup.minutes));
			AppendField (payload, "session.startupRemaining", session.startupRemainingSeconds);
			AppendField (payload, "session.startupPending", session.startupPending);
			AppendField (payload, "session.startupError", session.startupError);
			AppendField (payload, "session.activeUploadSlots", snapshot->session.activeUploadSlots);
			AppendField (payload, "inbox.revision", snapshot->session.inboxRevision);
			AppendField (payload, "inbox.enabled", snapshot->session.inboxEnabled);
			AppendField (payload, "inbox.error", snapshot->session.inboxError);
			AppendField (payload, "inbox.full", snapshot->session.inboxFull);
			AppendField (payload, "inbox.count", snapshot->session.inbox.size ());
			for (size_t i = 0; i < snapshot->session.inbox.size (); ++i)
			{
				const auto prefix = "inbox." + std::to_string (i);
				const auto & item = snapshot->session.inbox[i];
				AppendField (payload, prefix + ".hash", item.hash);
				AppendField (payload, prefix + ".length", item.length);
				AppendField (payload, prefix + ".private", item.privateTorrent);
			}
			AppendField (payload, "catalog.revision", snapshot->session.catalogRevision);
			AppendField (payload, "catalog.pending", snapshot->session.catalogPending);
			AppendField (payload, "catalog.error", snapshot->session.catalogError);
			AppendField (payload, "catalog.count", snapshot->session.catalog.size ());
			for (size_t i = 0; i < snapshot->session.catalog.size (); ++i)
			{
				const auto prefix = "catalog." + std::to_string (i);
				const auto & entry = snapshot->session.catalog[i];
				AppendField (payload, prefix, entry.endpoint);
				AppendField (payload, prefix + ".label", entry.label);
				AppendField (payload, prefix + ".scope", entry.scope);
				AppendField (payload, prefix + ".id", entry.id);
			}
			AppendField (payload, "session.idleRevision", snapshot->session.idleRevision);
			AppendField (payload, "session.idleEnabled", snapshot->session.idleEnabled);
			AppendField (payload, "session.idleAvailable", snapshot->session.idleAvailable);
			AppendField (payload, "session.demand", snapshot->session.demand);
			AppendField (payload, "fetch.job", snapshot->fetch.job);
			AppendField (payload, "fetch.phase", snapshot->fetch.phase);
			AppendField (payload, "fetch.host", snapshot->fetch.host);
			AppendField (payload, "fetch.hash", snapshot->fetch.hash);
			AppendField (payload, "fetch.bytes", snapshot->fetch.bytes);
			AppendField (payload, "fetch.payload", snapshot->fetch.payload);
			AppendField (payload, "creation.job", snapshot->creation.job);
			AppendField (payload, "creation.pending", snapshot->creation.pending);
			AppendField (payload, "creation.success", snapshot->creation.success);
			AppendField (payload, "creation.torrentId", snapshot->creation.torrentId);
			AppendField (payload, "creation.message", snapshot->creation.message);
			AppendField (payload, "creation.bytesDone", snapshot->creation.bytesDone);
			AppendField (payload, "creation.totalBytes", snapshot->creation.totalBytes);
			AppendField (payload, "creation.filesDone", snapshot->creation.filesDone);
			AppendField (payload, "creation.totalFiles", snapshot->creation.totalFiles);
			return payload;
		}

		i2p::expected<std::string, std::string> BuildTorrentDht (uint32_t tunnelIndex)
		{
			auto tunnels = GetSortedTorrentsTunnels ();
			if (tunnelIndex >= tunnels.size ()) return i2p::unexpected ("torrent tunnel not found");
			auto snapshot = GetTunnelSnapshot (tunnels[tunnelIndex]);
			if (!snapshot) return i2p::unexpected (snapshot.error ());

			std::string payload;
			AppendField (payload, "dht.supported", snapshot->dht.supported);
			AppendField (payload, "dht.numNodes", snapshot->dht.numNodes);
			AppendField (payload, "dht.numBuckets", snapshot->dht.numBuckets);
			AppendField (payload, "dht.numTorrents", snapshot->dht.numTorrents);
			AppendField (payload, "dht.numHeardFrom", snapshot->dht.numHeardFrom);
			AppendField (payload, "dht.numFailedPeers", snapshot->dht.numFailedPeers);
			return payload;
		}

		std::string BuildTorrentCommandResult (uint32_t tunnelIndex, const i2p::torrents::TorrentCommand & command)
		{
			i2p::torrents::TorrentCommandResult result { false, "torrent tunnel not found", command.torrentId };
			auto tunnels = GetSortedTorrentsTunnels ();
			if (tunnelIndex < tunnels.size ())
				result = tunnels[tunnelIndex]->ExecuteControlCommand (command, i2p::torrents::CONTROL_DEFAULT_TIMEOUT);

			std::string payload;
			AppendField (payload, "result", result.success ? "ok" : "error");
			AppendField (payload, "message", result.message);
			AppendField (payload, "id", result.id);
			if (result.uncertain) AppendField (payload, "command.unknown", true);
			if (result.stalePage) AppendField (payload, "page.stale", true);
			if (!result.outcomes.empty ())
			{
				std::string outcomes;
				for (const auto & [id, status] : result.outcomes)
				{
					if (!outcomes.empty ()) outcomes.push_back (' ');
					outcomes += std::to_string (id) + ":";
					outcomes += status;
				}
				AppendField (payload, "batch.revision", command.listRevision);
				AppendField (payload, "batch.outcomes", outcomes);
			}
			if (!result.failed.empty ())
			{
				std::string ids;
				for (const int id : result.failed)
				{
					if (!ids.empty ()) ids.push_back (' ');
					ids += std::to_string (id);
				}
				AppendField (payload, "batch.failed", ids);
			}
			AppendField (payload, "tunnel", tunnelIndex);
			return payload;
		}
#endif
	}

	std::string SanitizeTuiLogText (std::string_view text)
	{
		constexpr size_t maximum = i2p::log::LOG_RECENT_TEXT_LIMIT;
		// Relayed records have their own trust boundary. Keep each field
		// on one line and reserve tabs for IPC column separators.
		auto redacted = i2p::log::text::Redact (text.substr (0, maximum), 8);
		return i2p::log::text::Flatten (redacted, maximum, false);
	}

	void SetConfigPreviewTicketClockForTesting (std::function<std::chrono::steady_clock::time_point ()> clock)
	{
		std::lock_guard<std::mutex> lock (g_ConfigTicketMutex);
		g_ConfigTicketClock = std::move (clock);
	}

	std::string TunnelProfile (std::string_view name)
	{
		if (!ManagedLabel (name)) return { };
		for (const auto & record : i2p::client::context.ManagedProfiles ())
		{
			const auto profile = i2p::client::ManagedTunnel::Parse (record);
			if (profile && profile->name == name) return record;
		}
		return "new";
	}

	std::string ExportReseed ()
	{
		static_assert (i2p::data::bootstrap::MaxBytes <= MAX_RESEED_EXPORT && MAX_RESEED_EXPORT + 1024 <= 64 * 1024
			&& MAX_RESEED_EXPORT <= MAX_RESPONSE_PAYLOAD);
		static std::mutex gate;
		static std::chrono::steady_clock::time_point next;
		std::unique_lock lock (gate, std::try_to_lock);
		const auto now = std::chrono::steady_clock::now ();
		if (!lock || now < next) return { };
		const auto identity = i2p::context.GetIdentity ();
		if (!identity || i2p::context.IsHidden () || i2p::context.IsLimitedConnectivity ()
			|| i2p::transport::transports.RoutesRestricted ())
			return { };
		next = now + std::chrono::seconds (30);
		return i2p::data::bootstrap::Sample (identity->GetIdentHash (), i2p::data::netdb.GetRouterInfosSnapshot (8192),
			i2p::util::GetMillisecondsSinceEpoch ());
	}

	std::string RouterTypesPage (std::string_view input)
	{
		if (input.empty () || input.size () > 64) return { };
		const auto query = ParseRequest ("I2PDTUI/1 NETDB-PAGE routers " + std::string (input));
		if (!query || query->type != RequestType::NetDbRouters) return { };
		return BuildNetDbRouters (*query, true);
	}

	std::string PoolPage (size_t offset)
	{
		if (offset > 65535) return { };
		const auto rows = i2p::client::context.PoolInventory (offset, 17);
		std::string payload;
		AppendField (payload, "offset", offset);
		AppendField (payload, "count", std::min<size_t> (rows.size (), 16));
		AppendField (payload, "more", rows.size () > 16 && offset + 16 <= 65535 ? "1" : "0");
		for (size_t i = 0; i < rows.size () && i < 16; ++i)
		{
			const auto & row = rows[i];
			const auto & s = row.shape;
			AppendField (payload, "pool",
				row.ticket + (row.active ? "|1" : "|0") + (row.editable ? "|1|" : "|0|")
					+ std::to_string (s.inboundHops) + "," + std::to_string (s.outboundHops) + ","
					+ std::to_string (s.inboundVariance) + "," + std::to_string (s.outboundVariance) + ","
					+ std::to_string (s.inboundQuantity) + "," + std::to_string (s.outboundQuantity));
		}
		return payload;
	}

	std::string SubmitPoolEdit (bool apply, std::string_view input)
	{
		if (apply ? !TunnelTicket (input) : !PoolEdit::Parse (input)) return { };
		AdminCommand command;
		command.kind = apply ? AdminCommandKind::ApplyPool : AdminCommandKind::PreviewPool;
		std::copy (input.begin (), input.end (), command.destination);
		auto result = SubmitAdminCommand (command, ADMIN_COMMAND_TIMEOUT);
		if (result.code == AdminResultCode::Accepted) return "accepted";
		if (result.code != AdminResultCode::Ok) return { };
		if (apply) return "ok";
		if (result.messageLength != 32) return { };
		std::string ticket (result.message, result.messageLength);
		return TunnelTicket (ticket) ? ticket : std::string { };
	}

	std::string SubmitHTTPAgent (std::string_view input)
	{
		AdminCommand command { };
		const auto operation = HTTPAgent::Parse (input);
		if (!operation || input.size () >= sizeof (command.name)) return { };
		command.kind = AdminCommandKind::HTTPAgent;
		std::copy (input.begin (), input.end (), command.name);
		auto result = SubmitAdminCommand (command, ADMIN_COMMAND_TIMEOUT);
		if (result.code == AdminResultCode::Accepted) return "accepted";
		if (result.code != AdminResultCode::Ok) return "failed";
		if (result.messageLength >= sizeof (result.message)) return { };
		std::string review (result.message, result.messageLength);
		if (!operation->first.empty ()) return review == "ok" ? review : std::string { };
		const auto state = HTTPAgent::Parse (review, true);
		return state && (input == "main" || input == state->ticket) ? review : std::string { };
	}

	std::string SubmitHTTPGzip (std::string_view input)
	{
		AdminCommand command { };
		if (!HTTPCompressionOperand (input) || input.size () >= sizeof (command.name)) return { };
		command.kind = AdminCommandKind::HTTPGzip;
		std::copy (input.begin (), input.end (), command.name);
		auto result = SubmitAdminCommand (command, ADMIN_COMMAND_TIMEOUT);
		if (result.code == AdminResultCode::Accepted) return "accepted";
		if (result.code != AdminResultCode::Ok) return "failed";
		if (result.messageLength >= sizeof (result.message)) return { };
		std::string review (result.message, result.messageLength);
		if (input.find (':') != input.npos) return review == "ok" ? review : std::string { };
		const auto state = HTTPGzipReport::Parse (review);
		return state && (input == "main" || input == state->ticket) ? review : std::string { };
	}

	std::string SubmitListenerTLS (bool apply, std::string_view ticket)
	{
		if (!TunnelTicket (ticket)) return { };
		AdminCommand command;
		command.kind = apply ? AdminCommandKind::ApplyListenerTLS : AdminCommandKind::PreviewListenerTLS;
		std::copy (ticket.begin (), ticket.end (), command.name);
		auto result = SubmitAdminCommand (command, ADMIN_COMMAND_TIMEOUT);
		if (result.code == AdminResultCode::Accepted) return "accepted";
		if (result.code != AdminResultCode::Ok) return "failed";
		if (apply) return "ok";
		if (result.messageLength != 96) return { };
		std::string review (result.message, result.messageLength);
		if (review.find_first_not_of ("0123456789abcdef") != review.npos) return { };
		return review;
	}

	std::string SubmitTunnelBatch (std::string_view input)
	{
		const auto batch = TunnelBatch::Parse (input);
		AdminCommand command;
		if (!batch || input.size () >= sizeof (command.destination)) return { };
		command.kind = AdminCommandKind::BatchTunnels;
		std::copy (input.begin (), input.end (), command.destination);
		auto result = SubmitAdminCommand (command, ADMIN_COMMAND_TIMEOUT);
		if (result.code == AdminResultCode::Accepted) return "accepted";
		if (result.code != AdminResultCode::Ok || result.messageLength != batch->count) return { };
		std::string outcomes (result.message, result.messageLength);
		if (outcomes.find_first_not_of ("asf") != outcomes.npos) return { };
		return outcomes;
	}

	std::string TunnelCertificate (std::string_view ticket)
	{
		auto observed = i2p::client::context.ListenerCertificate (ticket);
		if (observed.fingerprint.size () != 64) return i2p::client::context.BackendTLSStatus (ticket);
		return std::string (!observed.current ? "invalid|"
					   : observed.expiresSoon ? "soon|"
											  : "current|")
			+ observed.fingerprint;
	}

	std::string TunnelInventoryPage (size_t offset)
	{
		const auto rows = i2p::client::context.TunnelInventory ();
		if (offset > 65535 || rows.size () > 65536) return { };
		std::string payload;
		AppendField (payload, "offset", offset);
		AppendField (payload, "total", rows.size ());
		for (size_t i = offset; i < rows.size () && i < offset + 16; ++i)
		{
			const auto & row = rows[i];
			const bool server = row.kind == "server" || row.kind == "http" || row.kind == "irc"
				|| row.kind == "httpbidirserver" || row.kind == "udpserver" || row.kind == "streamrserver";
			const auto label = ServiceField (row.name);
			const bool control = row.controllable && label == row.name;
			std::string destination;
			if (server && row.destination.size () == 52
				&& row.destination.find_first_not_of ("abcdefghijklmnopqrstuvwxyz234567") == std::string::npos)
				destination = row.destination;
			std::string suffix;
			if (row.kind == "http" || row.kind == "httpbidirserver")
			{
				suffix = row.offline.empty () ? "|online" : "|" + row.offline;
				suffix += "|" + std::to_string (row.postDenied);
			}
			else if (!row.demand.empty ())
			{
				suffix = row.offline.empty () ? "|online" : "|" + row.offline;
				suffix += "|" + row.demand;
			}
			else if (!row.offline.empty () && row.offline != "online")
				suffix = "|" + row.offline;
			AppendField (payload, "tunnel.service",
				label + "|" + row.kind + (row.running ? "|1|" : "|0|") + ServiceField (row.localEndpoint) + "|"
					+ destination + "|" + row.ticket + (control ? "|1" : "|0") + suffix);
		}
		return payload;
	}

	std::string TunnelReportPage (int32_t revision, size_t offset)
	{
		auto report = i2p::client::context.GetTunnelReloadReport ();
		if (revision <= 0 || revision != report.ticket || offset > report.entries.size ()) return { };
		auto token = [] (i2p::client::TunnelChange change) -> std::string_view
		{
			using i2p::client::TunnelChange;
			switch (change)
			{
			case TunnelChange::Keep: return "keep";
			case TunnelChange::Add: return "add";
			case TunnelChange::Replace: return "replace";
			case TunnelChange::Remove: return "remove";
			case TunnelChange::Applied: return "applied";
			case TunnelChange::Failed: return "failed";
			case TunnelChange::Restored: return "restored";
			case TunnelChange::RecoveryFailed: return "recovery-failed";
			}
			return "failed";
		};
		std::string payload;
		AppendField (payload, "ticket", report.ticket);
		AppendField (payload, "preview", report.preview);
		AppendField (payload, "offset", offset);
		AppendField (payload, "total", report.entries.size ());
		size_t index = 0;
		for (const auto & [name, change] : report.entries)
		{
			if (index >= offset + 16) break;
			if (index++ < offset) continue;
			if (report.preview && !IsReviewableTunnelName (name)) return { };
			const auto label = !report.preview && change == i2p::client::TunnelChange::Remove
				? std::string_view ("skipped")
				: token (change);
			AppendField (payload, "item", std::string (label) + "|" + ServiceField (name));
		}
		return payload;
	}

	void SetI2PControlStatusProvider (I2PControlStatusProvider provider)
	{
		g_I2PControlStatusProvider.store (provider, std::memory_order_release);
	}

	void SetSybilProviders (SybilStatusProvider status, SybilReportProvider report)
	{
		g_SybilStatusProvider.store (status, std::memory_order_release);
		g_SybilReportProvider.store (report, std::memory_order_release);
	}

	bool StartAdminCommandQueue (AdminCommandExecutor executor)
	{
		if (!executor) return false;
		auto & queue = GetAdminQueue ();
		std::lock_guard<std::mutex> lifecycle (queue.lifecycleMutex);
		std::lock_guard<std::mutex> lock (queue.mutex);
		if (queue.running) return false;
		// Hold admission closed until the worker exists. Stop
		// clears the slots before releasing the lifecycle lock.
		try
		{
			queue.executorThread = std::thread ([&queue] { RunAdminQueue (&queue); });
		}
		catch (...)
		{
			return false;
		}
		queue.executor = executor;
		queue.running = true;
		queue.generation.fetch_add (1, std::memory_order_acq_rel);
		return true;
	}

	void StopAdminCommandQueue ()
	{
		auto & queue = GetAdminQueue ();
		std::lock_guard<std::mutex> lifecycle (queue.lifecycleMutex);
		{
			std::lock_guard<std::mutex> lock (queue.mutex);
			if (!queue.running) return;
			queue.stopping.store (true, std::memory_order_relaxed);
			queue.generation.fetch_add (1, std::memory_order_acq_rel);
			queue.changed.notify_all ();
		}
		if (queue.executorThread.joinable ()) queue.executorThread.join ();
		{
			std::lock_guard<std::mutex> lock (queue.mutex);
			for (auto & slot : queue.slots)
			{
				slot = QueueSlot { };
				slot.state = QueueSlotState::Free;
			}
			queue.executor = nullptr;
			queue.running = false;
			queue.stopping.store (false, std::memory_order_relaxed);
		}
	}

	AdminQueueStatus GetAdminQueueStatus ()
	{
		auto & queue = GetAdminQueue ();
		std::lock_guard<std::mutex> lock (queue.mutex);
		AdminQueueStatus status;
		status.running = queue.running;
		status.capacity = queue.slots.size ();
		for (const auto & slot : queue.slots)
		{
			if (slot.state == QueueSlotState::Queued || slot.state == QueueSlotState::Running) ++status.pending;
			if (slot.state == QueueSlotState::Running) status.busy = true;
		}
		return status;
	}

	AdminCommandResult SubmitAdminCommand (const AdminCommand & command, std::chrono::milliseconds timeout)
	{
		AdminCommandResult unavailable { };
		unavailable.code = AdminResultCode::Unavailable;
		SetAdminMessage (unavailable, "admin command queue is not running");

		auto & queue = GetAdminQueue ();
		std::unique_lock<std::mutex> lock (queue.mutex);
		if (!queue.running || queue.stopping.load (std::memory_order_relaxed) || !queue.executor
			|| queue.nextSequence == UINT64_MAX)
			return unavailable;

		QueueSlot * selected = nullptr;
		size_t index = 0;
		for (; index < queue.slots.size (); ++index)
		{
			if (queue.slots[index].state == QueueSlotState::Free)
			{
				selected = &queue.slots[index];
				break;
			}
		}
		if (!selected)
		{
			AdminCommandResult full { };
			full.code = AdminResultCode::QueueFull;
			SetAdminMessage (full, "admin command queue is full");
			return full;
		}

		selected->command = command;
		selected->result = AdminCommandResult { };
		selected->discard = false;
		const auto sequence = ++queue.nextSequence;
		selected->sequence = sequence;
		selected->state = QueueSlotState::Queued;
		queue.changed.notify_all ();

		auto & slot = queue.slots[index];
		// The wait ends when the result is published, when the slot was retired
		// by a stop (free again), or when the queue reported its stop. Waiting
		// for the full timeout after the queue retired the command would hold
		// the local-IPC caller for two seconds for an outcome that is already
		// known.
		const bool signalled = queue.changed.wait_for (lock, timeout,
			[&slot, &queue, sequence]
			{
				return slot.sequence != sequence || slot.state == QueueSlotState::Done
					|| slot.state == QueueSlotState::Free || queue.stopping.load (std::memory_order_relaxed);
			});
		if (slot.sequence != sequence) return unavailable;
		if (!signalled)
		{
			// Only a plain timeout reaches here, so the command is still queued
			// or executing. Do not cancel it: record that the result is no
			// longer wanted and let the daemon thread finish at its own bounded
			// pace.
			slot.discard = true;
			AdminCommandResult accepted { };
			accepted.code = AdminResultCode::Accepted;
			SetAdminMessage (accepted, "command accepted; still running");
			return accepted;
		}

		if (slot.state == QueueSlotState::Free) return unavailable;
		if (slot.state != QueueSlotState::Done)
		{
			// The queue is stopping. A command that was still queued is dropped
			// by the stop instead of executed, so the caller must not be told it
			// was accepted; a command the executor already took still runs. In
			// both cases the slot belongs to the executor or to the stopping
			// thread, which frees it: record that the result is unwanted so it is
			// not published to a caller that already left, and never free the
			// slot here.
			slot.discard = true;
			return unavailable;
		}

		auto result = slot.result;
		slot.state = QueueSlotState::Free;
		slot.discard = false;
		queue.changed.notify_all ();
		return result;
	}

	AdminResultCode TryEnqueueAdminCommand (const AdminCommand & command)
	{
		auto & queue = GetAdminQueue ();
		std::lock_guard<std::mutex> lock (queue.mutex);
		if (!queue.running || queue.stopping.load (std::memory_order_relaxed) || !queue.executor
			|| queue.nextSequence == UINT64_MAX)
			return AdminResultCode::Unavailable;
		size_t index = 0;
		for (; index < queue.slots.size (); ++index)
			if (queue.slots[index].state == QueueSlotState::Free) break;
		if (index == queue.slots.size ()) return AdminResultCode::QueueFull;
		auto & slot = queue.slots[index];
		slot.command = command;
		slot.result = AdminCommandResult { };
		// There is no waiter, so the executor frees the slot after the
		// command runs without publishing a result.
		slot.discard = true;
		slot.sequence = ++queue.nextSequence;
		slot.state = QueueSlotState::Queued;
		queue.changed.notify_all ();
		return AdminResultCode::Ok;
	}

	namespace
	{
		DispatchResult DispatchUnchecked (std::string_view line, std::string_view owner)
		{
			auto request = ParseRequest (line);
			if (!request) return { MakeErrorResponse (request.error ().code, request.error ().message), false };

			// A response that exceeds the wire limit is rejected rather than
			// truncated: partial snapshots can hide state or mix sections.
			auto makeOk = [] (std::string payload) -> DispatchResult
			{
				if (payload.size () > MAX_RESPONSE_PAYLOAD)
					return { MakeErrorResponse (ErrorCode::ResponseTooLarge, "snapshot too large"), false };
				return { MakeResponse (ResponseStatus::Ok, payload), false };
			};

#ifndef NO_TORRENTS
			auto makeQuery = [&makeOk] (i2p::expected<std::string, std::string> result) -> DispatchResult
			{
				if (!result) return { MakeErrorResponse (ErrorCode::Internal, result.error ()), false };
				return makeOk (std::move (*result));
			};
#endif

			// Router-wide writes are handed to the daemon-owned executor. The
			// IPC thread only submits a fixed-size command and waits for a
			// bounded, typed result; it never mutates router, tunnel, NetDb or
			// logger state itself.
			auto runAdmin = [&makeOk] (std::string_view action, const AdminCommand & command) -> DispatchResult
			{
				return makeOk (BuildAdminCommandResult (
					action, command, SubmitAdminCommand (command, ADMIN_COMMAND_TIMEOUT)));
			};

			switch (request->type)
			{
			case RequestType::State: return makeOk (BuildState ());
			case RequestType::Progress:
			{
				std::string fields;
				AppendField (fields, "sequence", i2p::util::progressSequence.load (std::memory_order_acquire));
				AppendField (
					fields, "stalled", (i2p::util::progressFlags.load (std::memory_order_acquire) >> 8) & 127U);
				return makeOk (fields);
			}
			case RequestType::Peers: return makeOk (BuildPeers (request->limit));
			case RequestType::Connections: return makeOk (BuildConnections (request->limit));
			case RequestType::Tunnels: return makeOk (BuildTunnels ());
			case RequestType::NetDb: return makeOk (BuildNetDb ());
			case RequestType::NetDbBanStatus:
			{
				i2p::data::IdentHash hash { };
				if (hash.FromBase64 (request->argument) != i2p::data::IdentHash::len)
					return { MakeErrorResponse (ErrorCode::BadArgument, "invalid router hash"), false };
				const auto state = i2p::transport::transports.InspectBan (hash);
				if (!state.ticket) return makeOk ("none");
				const auto phase = state.failed ? "failed" : state.Complete () ? "closed" : "pending";
				return makeOk (std::to_string (state.ticket) + "|" + phase + "|" + std::to_string (state.closed) + "|"
					+ std::to_string (state.admitted));
			}
			case RequestType::NetDbRouters: return makeOk (BuildNetDbRouters (*request));
			case RequestType::NetDbLeaseSets: return makeOk (BuildNetDbLeaseSets (*request));
			case RequestType::Destinations: return makeOk (BuildDestinations ());
			case RequestType::TunnelOffline:
			{
				std::string payload;
				AppendField (payload, "offline", i2p::client::context.OfflineStatus (request->argument, true));
				return makeOk (payload);
			}
			case RequestType::TunnelCertificate:
			{
				std::string payload;
				AppendField (payload, "certificate", TunnelCertificate (request->argument));
				return makeOk (payload);
			}
			case RequestType::PoolList: return makeOk (PoolPage (static_cast<size_t> (request->after)));
			case RequestType::TunnelInventory:
				return makeOk (TunnelInventoryPage (static_cast<size_t> (request->after)) + BuildServices (5, true));
			case RequestType::ApplicationRoute:
			{
				const auto generation = i2p::client::context.ApplicationRouteTicket (*request->route);
				return makeOk (generation.empty () ? "unavailable" : generation);
			}
			case RequestType::TunnelProfile:
			{
				std::string response;
				AppendField (response, "profile", TunnelProfile (request->argument));
				return makeOk (response);
			}
			case RequestType::TunnelReport:
				return makeOk (TunnelReportPage (
					static_cast<int32_t> (request->adminValue), static_cast<size_t> (request->after)));
			case RequestType::Services: return makeOk (BuildServices (request->limit));
			case RequestType::IdentityArt:
			{
				auto payload = BuildIdentityArt (*request);
				if (payload.empty ())
					return { MakeErrorResponse (ErrorCode::BadArgument, "identity art unavailable"), false };
				return makeOk (std::move (payload));
			}
			case RequestType::IdentityIcon:
			{
				auto payload = BuildIdentityIcon (*request);
				if (payload.empty ())
					return { MakeErrorResponse (ErrorCode::BadArgument, "identity icon unavailable"), false };
				return makeOk (std::move (payload));
			}
			case RequestType::HostsBegin:
			case RequestType::HostsPart:
			case RequestType::HostsExport:
			case RequestType::HostsRead:
			case RequestType::HostsCancel:
			case RequestType::AdminHostsApply:
			{
				auto refuse = [] () -> DispatchResult
				{ return { MakeErrorResponse (ErrorCode::BadArgument, "transfer unavailable"), false }; };
				if (owner.empty () || owner.size () > 64 || owner.find ('\0') != owner.npos) return refuse ();
				auto & book = i2p::client::context.GetAddressBook ();
				if (request->type == RequestType::AdminHostsApply)
				{
					AdminCommand command { };
					command.kind = AdminCommandKind::HostsCommit;
					request->argument.copy (command.name, sizeof (command.name) - 1);
					owner.copy (command.destination, sizeof (command.destination) - 1);
					return runAdmin ("hosts-apply", command);
				}
				if (request->type == RequestType::HostsCancel)
					return book.CancelHosts (owner, request->argument) ? makeOk ("result=ok\n") : refuse ();
				if (request->type == RequestType::HostsRead)
				{
					auto page = book.ReadExport (owner, request->argument, request->pageOffset);
					return page ? makeOk (std::move (*page)) : refuse ();
				}
				i2p::client::AddressBook::HostsReview review;
				if (request->type == RequestType::HostsBegin)
					review = book.BeginHosts (owner, request->pageOffset);
				else if (request->type == RequestType::HostsPart)
					review = book.AppendHosts (owner, request->argument, request->pageOffset, request->argument2);
				else
					review = book.PreviewExport (
						owner, request->argument, static_cast<char> (request->adminValue), request->argument2 == "all");
				if (review.ticket.empty ()) return refuse ();
				std::string rows;
				AppendField (rows, "ticket", review.ticket);
				AppendField (rows, "bytes", review.bytes);
				AppendField (rows, "records", review.records);
				AppendField (rows, "duplicates", review.duplicates);
				AppendField (rows, "conflicts", review.conflicts);
				AppendField (rows, "blocked", review.blocked);
				AppendField (rows, "missing", review.missing);
				return makeOk (std::move (rows));
			}
			case RequestType::AddressPending:
			{
				std::string rows;
				for (const auto & row : i2p::client::context.GetAddressBook ().GetPendingHostActions (32))
				{
					constexpr std::array actions { "add", "update", "adddest", "addname", "addsubdomain", "changedest",
						"changename", "remove", "removeall" };
					const auto index = static_cast<size_t> (row.action);
					if (index >= actions.size ()) continue;
					AppendField (rows, "change",
						row.id + "|" + actions[index] + "|" + row.name + "|" + row.previousName + "|"
							+ std::to_string (row.affected) + "|" + std::to_string (row.expires));
				}
				return makeOk (rows);
			}
			case RequestType::AccessList:
			{
				std::string rows;
				size_t index = 0;
				for (const auto & label : i2p::data::GetLeaseAccess ().List ())
				{
					const auto prefix = "key." + std::to_string (index++);
					AppendField (rows, prefix + ".alias", label.alias);
					AppendField (rows, prefix + ".ticket", label.ticket);
					AppendField (rows, prefix + ".expires", std::to_string (label.expires));
					AppendField (rows, prefix + ".type", std::string (label.flag == 1 ? "DH" : "PSK"));
				}
				AppendField (rows, "count", std::to_string (index));
				return makeOk (rows);
			}
			case RequestType::AccessPrepare:
				if (!i2p::data::GetLeaseAccess ().Prepare (owner))
					return { MakeErrorResponse (ErrorCode::Internal, "read unavailable"), false };
				return makeOk ("ready=1\n");
			case RequestType::AdminAccess:
			{
				AdminCommand command { AdminCommandKind::LeaseAccess, 0, request->enabled };
				const auto ticket
					= request->enabled ? i2p::data::GetLeaseAccess ().Claim (owner) : std::string (request->argument);
				if (!TunnelTicket (ticket))
					return { MakeErrorResponse (ErrorCode::BadArgument, "read not prepared"), false };
				std::copy (ticket.begin (), ticket.end (), command.name);
				return runAdmin ("lease-access", command);
			}
			case RequestType::Trust:
			{
				std::string rows;
				size_t cursor = 0, emitted = 0;
				auto append = [&] (const std::string & prefix, const i2p::data::TrustInventory & view)
				{
					AppendField (rows, prefix + ".attempted", view.attempted);
					AppendField (rows, prefix + ".complete", view.complete);
					AppendField (rows, prefix + ".loaded", view.loaded);
					AppendField (rows, prefix + ".rejected", view.rejected);
					AppendField (rows, prefix + ".revoked", view.revoked);
					AppendField (rows, prefix + ".warnings", view.warnings);
					for (const auto & item : view.entries)
					{
						if (cursor++ < request->pageOffset || emitted >= request->limit) continue;
						const auto field = "anchor." + std::to_string (emitted++);
						AppendField (rows, field + ".purpose", prefix);
						AppendField (rows, field + ".sha256", item.fingerprint);
						AppendField (
							rows, field + ".window", item.current ? (item.expiresSoon ? "soon" : "valid") : "outside");
					}
				};
				append ("family", i2p::data::netdb.GetFamilies ().GetTrustInventory ());
				const auto member = i2p::context.GetFamily ();
				AppendField (rows, "membership", member.empty () ? std::string ("-") : member);
				if (auto policy = i2p::data::GetRegionPolicy ()) AppendField (rows, "regions", policy->Count ());
				const auto saved = i2p::context.SavedFamily ();
				if (!saved.empty ()) AppendField (rows, "savedMembership", saved);
				append ("reseed", i2p::data::netdb.GetReseedTrust ());
				AppendField (rows, "total", cursor);
				AppendField (rows, "count", emitted);
				return makeOk (rows);
			}
			case RequestType::AddressNote:
			{
				const auto note
					= i2p::client::context.GetAddressBook ().GetNote (request->argument, request->argument2, 0);
				if (!note) return { MakeErrorResponse (ErrorCode::BadArgument, "address detail unavailable"), false };
				std::string rows;
				AppendField (rows, "revision", note->revision);
				AppendField (rows, "note", EncodeAddressNote (note->text));
				return makeOk (rows);
			}
			case RequestType::AddressAliases:
			case RequestType::AddressFind:
			{
				auto & book = i2p::client::context.GetAddressBook ();
				const auto source = static_cast<char> (request->adminValue);
				const auto page = request->type == RequestType::AddressAliases
					? book.ReverseLookup (request->argument, source, request->pageRevision, request->argument2)
					: source == 'p'
					? book.SearchPrivate (request->argument, request->pageRevision, request->argument2)
					: book.Search (request->argument, source, request->pageRevision, request->argument2);
				std::string rows;
				AppendField (rows, "revision", page.revision);
				AppendField (rows, "next", page.next);
				if (page.stale) AppendField (rows, "stale", true);
				for (const auto & [entry, feed] : page.entries)
					AppendField (rows, "entry",
						entry.name + "|" + entry.destination
							+ (source == 'p' ? (feed ? "|shadow" : "|p") : (feed ? "|f" : "|u")));
				return makeOk (rows);
			}
			case RequestType::AddressChoices:
			{
				std::string rows;
				for (const auto & entry :
					i2p::client::context.GetAddressBook ().GetDestinations (request->argument, 0, 8))
					AppendField (rows, "choice", entry.destination);
				return makeOk (rows);
			}
			case RequestType::AddressBook: return makeOk (BuildAddressBook (request->limit));
			case RequestType::AddressBookBlocked: return makeOk (BuildBlockedAddresses (request->limit));
			case RequestType::AddressConflicts: return makeOk (BuildAddressConflicts (request->limit));
			case RequestType::AddressBookSubscriptions: return makeOk (BuildSubscriptions (request->limit));
			case RequestType::Blocklist: return makeOk (BuildBlocklist (request->limit));
			case RequestType::Sybil: return makeOk (BuildSybil (request->limit));
			case RequestType::Logs: return makeOk (BuildLogs (request->after, request->limit));
			case RequestType::Config: return makeOk (BuildConfig ());
			case RequestType::ConfigPreview: return makeOk (BuildConfigPreview (request->argument, request->argument2));
			case RequestType::AdminConfigApply:
			{
				AdminCommand command { AdminCommandKind::ConfigApply, 0, false };
				if (request->argument.size () >= sizeof (command.name))
					return { MakeErrorResponse (ErrorCode::BadArgument, "invalid config ticket"), false };
				std::copy (request->argument.begin (), request->argument.end (), command.name);
				return runAdmin ("config-apply", command);
			}
			case RequestType::AdminTransit:
				return runAdmin ("transit", { AdminCommandKind::Transit, 0, request->enabled });
			case RequestType::AdminOnline:
				return runAdmin ("online", { AdminCommandKind::Online, 0, request->enabled });
			case RequestType::AdminLogReopen: return runAdmin ("log-reopen", { AdminCommandKind::LogReopen, 0, false });
			case RequestType::LogWindows:
			{
				std::string rows;
				for (size_t i = 0; i < 8; ++i)
				{
					const auto [level, seconds] = i2p::log::Logger ().Override (i);
					AppendField (rows, "window." + std::to_string (i),
						std::to_string (static_cast<int> (level)) + "/" + std::to_string (seconds));
				}
				return makeOk (rows);
			}
			case RequestType::AdminLogWindow:
				return runAdmin (
					"log-window", { AdminCommandKind::LogWindow, static_cast<int32_t> (request->adminValue), false });
			case RequestType::AdminLogLevel:
				return runAdmin (
					"loglevel", { AdminCommandKind::LogLevel, static_cast<int32_t> (request->adminValue), false });
			case RequestType::NetworkPolicy:
			{
				std::string rows;
				i2p::util::NetworkPlanStore::Instance ().Publish (
					[&] (auto key, const auto & value) { AppendField (rows, key, value); });
				if (const auto rates = i2p::transport::transports.GetHistory ().Sustained ())
					AppendField (rows, "policy.observed",
						std::to_string (rates->front ()) + "/" + std::to_string (rates->back ()));
				return makeOk (rows);
			}
			case RequestType::AdminSetFamily:
			{
				AdminCommand command { AdminCommandKind::SetFamily, 0, request->enabled };
				if (request->argument.size () >= sizeof (command.name)
					|| request->argument2.size () >= sizeof (command.destination))
					return makeOk ("result=error\n");
				std::copy (request->argument.begin (), request->argument.end (), command.name);
				std::copy (request->argument2.begin (), request->argument2.end (), command.destination);
				return runAdmin (request->enabled ? "family-save" : "family-set", command);
			}
			case RequestType::AdminNetworkPolicy:
			{
				AdminCommand command { AdminCommandKind::NetworkPolicy };
				if (request->argument.size () >= sizeof (command.name)) return makeOk ("result=error\n");
				std::copy (request->argument.begin (), request->argument.end (), command.name);
				return runAdmin ("network-policy", command);
			}
			case RequestType::AdminPeerTest:
				return runAdmin (
					"peertest", { AdminCommandKind::PeerTest, static_cast<int32_t> (request->adminValue), false });
			case RequestType::AdminHttpAccountsReload:
				return runAdmin ("http-accounts-reload", { AdminCommandKind::HttpAccountsReload, 0, false });
			case RequestType::AdminSamAccountsReload:
				return runAdmin ("sam-accounts-reload", { AdminCommandKind::SamAccountsReload, 0, false });
			case RequestType::AdminServiceSet:
			{
				AdminCommand command { AdminCommandKind::ServiceSet, 0, request->enabled };
				command.service = request->adminService;
				return runAdmin ("service-set", command);
			}
			case RequestType::AdminSybilRun:
			{
				AdminCommand command { AdminCommandKind::SybilRun, 0, false };
				command.value = request->adminValue == 1 ? 1 : 0;
				return runAdmin ("sybil-run", command);
			}
			case RequestType::AdminBlocklistReload:
				return runAdmin ("blocklist-reload", { AdminCommandKind::BlocklistReload, 0, false });
			case RequestType::AdminExportReseed:
			{
				auto bytes = ExportReseed ();
				if (bytes.empty ()) return { MakeErrorResponse (ErrorCode::Internal, "sample unavailable"), false };
				return makeOk (std::move (bytes));
			}
			case RequestType::AdminCancelReseed:
			{
				AdminCommand command;
				command.kind = AdminCommandKind::CancelReseed;
				std::copy (request->argument.begin (), request->argument.end (), command.name);
				return runAdmin ("reseed-cancel", command);
			}
			case RequestType::AdminReseed:
				return runAdmin ("reseed", { AdminCommandKind::Reseed, 0, request->enabled });
			case RequestType::AdminPoolApply:
			case RequestType::AdminPoolPreview:
			{
				std::string payload;
				AppendField (payload, "pool.result",
					SubmitPoolEdit (request->type == RequestType::AdminPoolApply, request->argument));
				return makeOk (payload);
			}
			case RequestType::AdminHTTPAgent:
			{
				std::string payload;
				AppendField (payload, "agent.result", SubmitHTTPAgent (request->argument));
				return makeOk (payload);
			}
			case RequestType::AdminHTTPGzip:
			{
				std::string payload;
				AppendField (payload, "gzip.result", SubmitHTTPGzip (request->argument));
				return makeOk (payload);
			}
			case RequestType::AdminListenerTLSApply:
			case RequestType::AdminListenerTLSPreview:
			{
				std::string payload;
				AppendField (payload, "listener.result",
					SubmitListenerTLS (request->type == RequestType::AdminListenerTLSApply, request->argument));
				return makeOk (payload);
			}
			case RequestType::AdminTunnelBatch:
			{
				std::string payload;
				AppendField (payload, "batch", SubmitTunnelBatch (request->argument));
				return makeOk (payload);
			}
			case RequestType::AdminTunnelSet:
			{
				AdminCommand command;
				command.kind = AdminCommandKind::SetTunnel;
				command.enabled = request->enabled;
				std::copy (request->argument.begin (), request->argument.end (), command.name);
				return runAdmin ("tunnel-set", command);
			}
			case RequestType::AdminSaveTunnel:
			case RequestType::AdminRetireTunnel:
			{
				AdminCommand command;
				const bool retire = request->type == RequestType::AdminRetireTunnel;
				command.kind = retire ? AdminCommandKind::RetireTunnel : AdminCommandKind::SaveTunnel;
				std::copy (request->argument.begin (), request->argument.end (), command.destination);
				return runAdmin (retire ? "tunnel-retire" : "tunnel-save", command);
			}
			case RequestType::AdminPreviewTunnels:
				return runAdmin ("tunnel-preview", { AdminCommandKind::PreviewTunnels, 0, false });
			case RequestType::AdminApplyTunnels:
				return runAdmin ("tunnel-apply",
					{ AdminCommandKind::ApplyTunnels, static_cast<int32_t> (request->adminValue), false });
			case RequestType::AdminReloadTunnels:
				return runAdmin ("reload-tunnels", { AdminCommandKind::ReloadTunnels, 0, false });
			case RequestType::AdminBandwidth:
				return runAdmin (
					"bandwidth", { AdminCommandKind::Bandwidth, static_cast<int32_t> (request->adminValue), false });
			case RequestType::AdminShare:
				return runAdmin (
					"share", { AdminCommandKind::Share, static_cast<int32_t> (request->adminValue), false });
			case RequestType::AdminTunnelStart:
			case RequestType::AdminTunnelStop:
			{
				AdminCommand command;
				const bool start = request->type == RequestType::AdminTunnelStart;
				command.kind = start ? AdminCommandKind::TunnelStart : AdminCommandKind::TunnelStop;
				// The parser already bounded the name to printable,
				// whitespace-free text; the fixed buffer copy is the second
				// bound and never depends on the request length.
				std::snprintf (command.name, sizeof (command.name), "%s", request->argument.c_str ());
				return runAdmin (start ? "tunnel-start" : "tunnel-stop", command);
			}
			case RequestType::AdminAddressReview:
			case RequestType::AdminPrivateBinding:
			case RequestType::AdminAddressNote:
			case RequestType::AdminAddressChoice:
			case RequestType::AdminAddressConflict:
			case RequestType::AdminAddressAdd:
			case RequestType::AdminAddressReplace:
			case RequestType::AdminAddressRemove:
			case RequestType::AdminAddressBlock:
			case RequestType::AdminAddressUnblock:
			{
				AdminCommand command;
				std::string_view action;
				if (request->type == RequestType::AdminAddressReview)
				{
					command.kind = AdminCommandKind::AddressReview;
					command.enabled = request->argument2 == "ADDRESS-APPROVE";
					action = command.enabled ? "address-approve" : "address-reject";
				}
				else if (request->type == RequestType::AdminPrivateBinding)
				{
					command.kind = AdminCommandKind::PrivateBinding;
					command.addressRevision = request->pageRevision;
					command.enabled = request->adminValue != 0;
					action = "private-binding";
				}
				else if (request->type == RequestType::AdminAddressNote)
				{
					if (request->argument2.size () < 52
						|| !i2p::client::AddressBook::ValidNote (std::string_view (request->argument2).substr (52)))
						return { MakeErrorResponse (ErrorCode::BadArgument, "invalid address note"), false };
					command.kind = AdminCommandKind::AddressNote;
					command.addressRevision = request->pageRevision;
					action = "address-note";
				}
				else if (request->type == RequestType::AdminAddressChoice)
				{
					command.kind = AdminCommandKind::AddressChoice;
					command.enabled = request->argument2.starts_with ('S');
					action = command.enabled ? "address-select" : "address-drop";
				}
				else if (request->type == RequestType::AdminAddressConflict)
				{
					command.kind = AdminCommandKind::AddressConflict;
					command.enabled = request->enabled;
					command.addressRevision = request->pageRevision;
					action = command.enabled ? "address-conflict-adopt" : "address-conflict-keep";
				}
				else if (request->type == RequestType::AdminAddressAdd
					|| request->type == RequestType::AdminAddressReplace)
				{
					command.kind = AdminCommandKind::AddressAdd;
					// ADDRESS-ADD never re-points an existing name; only the
					// explicit replace verb authorises the overwrite.
					command.enabled = request->type == RequestType::AdminAddressReplace;
					command.addressRevision = request->pageRevision;
					action = command.enabled ? "address-replace" : "address-add";
				}
				else if (request->type == RequestType::AdminAddressRemove)
				{
					command.kind = AdminCommandKind::AddressRemove;
					action = "address-remove";
				}
				else if (request->type == RequestType::AdminAddressBlock)
				{
					command.kind = AdminCommandKind::AddressBlock;
					action = "address-block";
				}
				else
				{
					command.kind = AdminCommandKind::AddressUnblock;
					action = "address-unblock";
				}
				std::snprintf (command.name, sizeof (command.name), "%s", request->argument.c_str ());
				std::snprintf (command.destination, sizeof (command.destination), "%s", request->argument2.c_str ());
				return runAdmin (action, command);
			}
			case RequestType::AdminNetDbBan:
			case RequestType::AdminNetDbUnban:
			{
				AdminCommand command;
				const bool ban = request->type == RequestType::AdminNetDbBan;
				command.kind = ban ? AdminCommandKind::NetDbBan : AdminCommandKind::NetDbUnban;
				std::snprintf (command.name, sizeof (command.name), "%s", request->argument.c_str ());
				return runAdmin (ban ? "netdb-ban" : "netdb-unban", command);
			}
			case RequestType::AdminAddressSubAdd:
			case RequestType::AdminAddressSubRemove:
			{
				AdminCommand command;
				const bool add = request->type == RequestType::AdminAddressSubAdd;
				command.kind = add ? AdminCommandKind::AddressSubAdd : AdminCommandKind::AddressSubRemove;
				std::snprintf (command.destination, sizeof (command.destination), "%s", request->argument.c_str ());
				return runAdmin (add ? "address-sub-add" : "address-sub-remove", command);
			}
			case RequestType::AdminRestart:
			{
				AdminCommand command { AdminCommandKind::Restart, 0, request->enabled };
				if (request->argument.size () >= sizeof (command.name)) return makeOk ("result=error\n");
				std::copy (request->argument.begin (), request->argument.end (), command.name);
				return runAdmin ("restart", command);
			}
			case RequestType::AdminShutdown:
			{
				switch (request->shutdownMode)
				{
				case AdminShutdownMode::Graceful:
					return runAdmin ("shutdown", { AdminCommandKind::ShutdownGraceful, 0, false });
				case AdminShutdownMode::Immediate:
					return runAdmin ("shutdown", { AdminCommandKind::ShutdownImmediate, 0, false });
				case AdminShutdownMode::Cancel:
					return runAdmin ("shutdown", { AdminCommandKind::ShutdownCancel, 0, false });
				}
				return { MakeErrorResponse (ErrorCode::BadArgument, "unknown shutdown mode"), false };
			}
			case RequestType::Ping:
			{
				std::string payload;
				AppendField (payload, "pong", i2p::util::GetSecondsSinceEpoch ());
				return makeOk (std::move (payload));
			}
			case RequestType::Quit: return { MakeResponse (ResponseStatus::Ok, { }), true };
#ifndef NO_TORRENTS
			case RequestType::TorrentTunnels: return makeOk (BuildTorrentTunnelList ());
			case RequestType::Torrents:
				return makeQuery (BuildTorrentList (request->tunnelIndex, { PageSection::List, 0, 0, request->limit }));
			case RequestType::TorrentPage:
			{
				ControlPage page { PageSection::List, request->torrentId, request->pageOffset, request->limit,
					request->pageRevision };
				if (request->argument == "list")
				{
					page.cursor = request->listCursor;
					page.order = request->listOrder;
					page.filter = request->listFilter;
					page.descending = request->listDescending;
					return makeQuery (BuildTorrentList (request->tunnelIndex, page));
				}
				if (request->argument == "magnet") page.magnetSlots = request->magnetSlots;
				if (request->argument == "files")
					page.section = PageSection::Files;
				else if (request->argument == "peers")
					page.section = PageSection::Peers;
				else if (request->argument == "web")
					page.section = PageSection::WebSeeds;
				else
					page.section = PageSection::Trackers;
				return makeQuery (
					BuildTorrentDetail (request->tunnelIndex, request->torrentId, 0, request->commentLimit, page));
			}
			case RequestType::TorrentDetail:
				return makeQuery (BuildTorrentDetail (
					request->tunnelIndex, request->torrentId, request->commentOffset, request->commentLimit));
			case RequestType::TorrentSession: return makeQuery (BuildTorrentSession (request->tunnelIndex));
			case RequestType::TorrentDht: return makeQuery (BuildTorrentDht (request->tunnelIndex));
			case RequestType::TorrentStart:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::Start, request->torrentId, false, { } }));
			case RequestType::TorrentStop:
				return makeOk (BuildTorrentCommandResult (
					request->tunnelIndex, { i2p::torrents::TorrentCommandKind::Stop, request->torrentId, false, { } }));
			case RequestType::TorrentPause:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::Pause, request->torrentId, false, { } }));
			case RequestType::TorrentResume:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::Resume, request->torrentId, false, { } }));
			case RequestType::TorrentReannounce:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::Reannounce, request->torrentId, false, { } }));
			case RequestType::TorrentRecheck:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::Recheck, request->torrentId, false, { } }));
			case RequestType::TorrentRemove:
			case RequestType::TorrentRemoveAll:
			{
				using Kind = i2p::torrents::TorrentCommandKind;
				const auto kind = request->type == RequestType::TorrentRemove ? Kind::Remove : Kind::RemoveAll;
				i2p::torrents::TorrentCommand command { kind, request->torrentId, request->deleteFiles };
				command.listRevision = request->pageRevision;
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex, command));
			}
			case RequestType::TorrentFetch:
			case RequestType::TorrentFetchConfirm:
			case RequestType::TorrentFetchCancel:
			{
				using Kind = i2p::torrents::TorrentCommandKind;
				const auto kind = request->type == RequestType::TorrentFetch ? Kind::Fetch
					: request->type == RequestType::TorrentFetchCancel		 ? Kind::FetchCancel
																			 : Kind::FetchConfirm;
				i2p::torrents::TorrentCommand command { kind, 0, false, request->argument };
				command.policyRevision = request->pageRevision;
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex, command));
			}
			case RequestType::TorrentInbox:
			{
				i2p::torrents::TorrentCommand command { i2p::torrents::TorrentCommandKind::SetInbox, 0, false,
					request->argument };
				command.policyRevision = request->pageRevision;
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex, command));
			}
			case RequestType::TorrentCatalog:
			{
				i2p::torrents::TorrentCommand command { i2p::torrents::TorrentCommandKind::SetCatalog, 0, false,
					request->argument };
				command.policyRevision = request->pageRevision;
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex, command));
			}
			case RequestType::TorrentIdle:
			case RequestType::TorrentPolicy:
			{
				i2p::torrents::TorrentCommand command { request->type == RequestType::TorrentIdle
						? i2p::torrents::TorrentCommandKind::SetIdle
						: i2p::torrents::TorrentCommandKind::SetPolicy,
					request->torrentId, false, request->argument };
				command.policyRevision = request->pageRevision;
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex, command));
			}
			case RequestType::TorrentStartup:
			{
				i2p::torrents::TorrentCommand command { i2p::torrents::TorrentCommandKind::SetStartup };
				command.policyRevision = request->pageRevision;
				command.startup.pause = request->argument == "pause";
				if (request->argument == "history-on" || request->argument == "history-off")
					command.argument = request->argument;
				else if (!command.startup.pause)
					command.startup.minutes = static_cast<uint16_t> (*detail::ParseUnsigned (request->argument));
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex, command));
			}
			case RequestType::TorrentLimits:
			{
				i2p::torrents::TorrentCommand command { i2p::torrents::TorrentCommandKind::SetLimits };
				command.persistLimits = request->persistLimits;
				command.maxPeersPerTorrent = request->peerCeiling;
				command.policyRevision = request->pageRevision;
				command.downloadKiB = request->downloadKiB;
				command.uploadKiB = request->uploadKiB;
				command.uploadSlots = request->uploadSlots;
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex, command));
			}
			case RequestType::TorrentBatch:
			{
				i2p::torrents::TorrentCommand command { i2p::torrents::TorrentCommandKind::Batch, 0, false,
					request->argument };
				command.listRevision = request->pageRevision;
				command.selected = request->selected;
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex, command));
			}
			case RequestType::TorrentStartAll:
				return makeOk (BuildTorrentCommandResult (
					request->tunnelIndex, { i2p::torrents::TorrentCommandKind::StartAll, 0, false, { } }));
			case RequestType::TorrentStopAll:
				return makeOk (BuildTorrentCommandResult (
					request->tunnelIndex, { i2p::torrents::TorrentCommandKind::StopAll, 0, false, { } }));
			case RequestType::TorrentReannounceAll:
				return makeOk (BuildTorrentCommandResult (
					request->tunnelIndex, { i2p::torrents::TorrentCommandKind::ReannounceAll, 0, false, { } }));
			case RequestType::TorrentEditTracker:
			{
				i2p::torrents::TorrentCommand command { i2p::torrents::TorrentCommandKind::EditTracker,
					request->torrentId, false, request->argument };
				command.policyRevision = request->pageRevision;
				command.trackerSlot = request->trackerSlot;
				command.trackerTier = request->trackerTier;
				command.trackerPrimary = request->trackerPrimary;
				command.trackerDelete = request->trackerDelete;
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex, command));
			}
			case RequestType::TorrentAddTracker:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::AddTracker, request->torrentId, false, request->argument }));
			case RequestType::TorrentRemoveTracker:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::RemoveTracker, request->torrentId, false,
						request->argument }));
			case RequestType::TorrentCommentsEnable:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::CommentsEnable, request->torrentId, false,
						request->argument }));
			case RequestType::TorrentCommentAdd:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::CommentAdd, request->torrentId, false, request->argument }));
			case RequestType::TorrentCommentHide:
			case RequestType::TorrentCommentUnhide:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ request->type == RequestType::TorrentCommentHide
							? i2p::torrents::TorrentCommandKind::CommentHide
							: i2p::torrents::TorrentCommandKind::CommentUnhide,
						request->torrentId, false, request->argument }));
			case RequestType::TorrentFileSet:
			{
				i2p::torrents::TorrentCommand command { i2p::torrents::TorrentCommandKind::FilePriority,
					request->torrentId, false, request->argument };
				command.fileRevision = request->pageRevision;
				command.filePriorities = request->filePriorities;
				command.fileFolder = request->fileFolder;
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex, command));
			}
			case RequestType::TorrentFilePriority:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::FilePriority, request->torrentId, false, request->argument }));
			case RequestType::TorrentSetComment:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::SetMetaComment, request->torrentId, false,
						request->argument }));
			case RequestType::TorrentSetCreatedBy:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::SetCreatedBy, request->torrentId, false, request->argument }));
			case RequestType::TorrentCreateV1:
			case RequestType::TorrentCreateV2:
			case RequestType::TorrentCreateV3:
			{
				i2p::torrents::TorrentCommand command { i2p::torrents::TorrentCommandKind::Create, 0, false,
					request->argument };
				command.createPieceLength = request->createPieceLength;
				command.createPrivate = request->createPrivate;
				command.createTrackers = request->createTrackers;
				command.createComment = request->createComment;
				command.createCreatedBy = request->createCreatedBy;
				command.createWebSeeds = request->createWebSeeds;
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex, command));
			}
			case RequestType::TorrentCreateCancel:
				return makeOk (BuildTorrentCommandResult (
					request->tunnelIndex, { i2p::torrents::TorrentCommandKind::CancelCreate, 0, false, { } }));
			case RequestType::TorrentCreate:
				return makeOk (BuildTorrentCommandResult (
					request->tunnelIndex, { i2p::torrents::TorrentCommandKind::Create, 0, false, request->argument }));
			case RequestType::TorrentAddMagnet:
				return makeOk (BuildTorrentCommandResult (request->tunnelIndex,
					{ i2p::torrents::TorrentCommandKind::AddMagnet, 0, false, request->argument }));
			case RequestType::TorrentAddFile:
				return makeOk (BuildTorrentCommandResult (
					request->tunnelIndex, { i2p::torrents::TorrentCommandKind::AddFile, 0, false, request->argument }));
#endif
			default: return { MakeErrorResponse (ErrorCode::UnknownCommand, "unknown command"), false };
			}
		}
	}

	std::string NewHostsOwner ()
	{
		std::array<uint8_t, 16> random { };
		i2p::crypto::FillRandomBytes (random);
		constexpr std::string_view hex = "0123456789abcdef";
		std::string owner = "ipc-";
		for (auto byte : random)
		{
			owner += hex[byte >> 4];
			owner += hex[byte & 15];
		}
		return owner;
	}

	DispatchResult Dispatch (std::string_view line, std::string_view owner)
	{
		// Snapshot collection runs on the IPC thread and must never unwind
		// into std::thread: an allocation or engine failure while serving a
		// local request would terminate the whole router.
		try
		{
			return DispatchUnchecked (line, owner);
		}
		catch (const std::exception &)
		{
			return { MakeErrorResponse (ErrorCode::Internal, "internal error"), false };
		}
		catch (...)
		{
			return { MakeErrorResponse (ErrorCode::Internal, "internal error"), false };
		}
	}

	DispatchResult ImportTorrent (uint32_t tunnelIndex, std::span<const uint8_t> content)
	{
		try
		{
#ifndef NO_TORRENTS
			if (content.empty () || content.size () > i2p::torrents::MAX_CONTROL_FILE_BYTES)
				return { MakeErrorResponse (ErrorCode::BadArgument, "invalid metainfo size"), false };
			auto tunnels = GetSortedTorrentsTunnels ();
			if (tunnelIndex >= tunnels.size ())
				return { MakeErrorResponse (ErrorCode::BadArgument, "torrent tunnel not found"), false };
			const auto result = tunnels[tunnelIndex]->AddTorrentFromRpc (
				std::string_view (reinterpret_cast<const char *> (content.data ()), content.size ()));
			std::string payload;
			AppendField (payload, "result", result.success ? "ok" : "error");
			AppendField (payload, "message",
				result.success				  ? "torrent imported"
					: result.message.empty () ? "invalid metainfo or import timed out"
											  : result.message);
			AppendField (payload, "id", result.id);
			if (result.uncertain) AppendField (payload, "command.unknown", true);
			AppendField (payload, "tunnel", tunnelIndex);
			return { MakeResponse (ResponseStatus::Ok, payload), false };
#else
			// Keep the shared signature used by the torrent-enabled build.
			(void)tunnelIndex;
			(void)content;
			return { MakeErrorResponse (ErrorCode::UnknownCommand, "torrents unavailable"), false };
#endif
		}
		catch (...)
		{
			return { MakeErrorResponse (ErrorCode::Internal, "import failed"), false };
		}
	}
}
}
