/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Revision-checked local startup policy. No caller-supplied paths.
 */
#ifndef OPENI2PD_NETWORK_PLAN_STORE_H
#define OPENI2PD_NETWORK_PLAN_STORE_H
#include "Config.h"
#include "FS.h"
#include "NetworkPlan.h"
#include "PersistentStorage.h"
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <span>

namespace i2p::util
{
	/// One daemon owns its data directory. External edits are supported
	/// only while stopped. Startup runs before any transport readers.
	class NetworkPlanStore
	{
		static constexpr const char * leaf = "network-plan-v1";
		std::mutex m_Mutex;
		NetworkPlan m_Current {};
		NetworkPlanHistory m_History {};
		bool m_Locked = true;

		static std::optional<NetworkPlanHistory> Read (NetworkPlan base)
		{
			const auto path = i2p::fs::DataDirPath (leaf);
			std::error_code ec;
			const auto status = std::filesystem::symlink_status (path, ec);
			if (status.type () == std::filesystem::file_type::not_found) return NetworkPlanHistory { base, {} };
			if (ec || !std::filesystem::is_regular_file (status)
				|| std::filesystem::hard_link_count (path, ec) != 1 || ec) return {};
			std::ifstream input (path, std::ios::binary);
			char data[129];
			input.read (data, sizeof (data));
			if (!input.eof () || input.bad () || input.gcount () <= 0) return {};
			return NetworkPlanHistory::Parse ({ data, static_cast<size_t> (input.gcount ()) });
		}
	public:
		static NetworkPlanStore & Instance ()
		{
			static NetworkPlanStore store;
			return store;
		}
		/// Explicit file and command-line options own the entire group.
		bool Load ()
		{
			std::lock_guard lock (m_Mutex);
			NetworkPlan base;
			bool external = false;
			for (size_t i = 0; i < base.keys.size (); ++i)
			{
				auto key = base.keys[i];
				external |= !i2p::config::IsDefault (key);
				if (i < 3) i2p::config::GetOption (key, base.values[i]);
				else
				{
					int value = 0;
					i2p::config::GetOption (key, value);
					base.values[i] = value > 0 ? static_cast<uint32_t> (value) : 0;
				}
			}
			m_Locked = external;
			m_Current = base;
			m_History = { base, {} };
			if (external) return true;
			auto history = Read (base);
			if (!history) return false;
			const auto & plan = history->pending;
			if (plan.revision)
			{
				for (size_t i = 0; i < base.keys.size (); ++i)
				{
					auto value = plan.values[i];
					if (!(i < 3 ? i2p::config::SetOption (base.keys[i], value)
						: i2p::config::SetOption (base.keys[i], static_cast<int> (value)))) return false;
				}
			}
			m_Current = plan;
			m_History = *history;
			return true;
		}
		/// Serialize administrative writes. No reload of a running queue.
		bool Save (NetworkPlan draft)
		{
			std::lock_guard lock (m_Mutex);
			if (m_Locked || draft.revision != m_History.pending.revision
				|| draft.revision == std::numeric_limits<uint32_t>::max ()
				|| !NetworkPlan::Parse (draft.Encode ())) return false;
			auto base = m_Current;
			base.revision = 0;
			if (Read (base) != m_History) return false;
			++draft.revision;
			const NetworkPlanHistory updated { draft, m_History.pending };
			const auto text = updated.Encode ();
			if (NetworkPlanHistory::Parse (text) != updated) return false;
			const auto * bytes = reinterpret_cast<const uint8_t *> (text.data ());
			if (!i2p::data::WriteArtifact (i2p::data::StorageArtifact::NetworkPlan, leaf, { bytes, text.size () }))
			{
				// A replacement may have reached disk before an error.
				m_Locked = true;
				return false;
			}
			m_History = updated;
			return true;
		}
		/// Skip a contended read while an atomic replacement is pending.
		template <typename Sink> void Publish (Sink sink)
		{
			std::unique_lock lock (m_Mutex, std::try_to_lock);
			if (!lock) return;
			sink ("policy.active", m_Current.Encode ());
			sink ("policy.pending", m_History.pending.Encode ());
			if (m_History.previous) sink ("policy.previous", m_History.previous->Encode ());
			sink ("policy.locked", std::to_string (m_Locked));
		}
	};
}
#endif
