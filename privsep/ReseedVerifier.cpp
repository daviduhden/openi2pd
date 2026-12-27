/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: one pre-provisioned SU3 verifier with bounded batch IPC.
 */

#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__OpenBSD__) || defined(_WIN32)
#include "ReseedVerifier.h"
#ifdef _WIN32
#include "WindowsSupervisor.h"
#else
#include "Credentials.h"
#include "Worker.h"
#include <unistd.h>
#endif
#include "Crypto.h"
#include "Modern.h"
#include "RouterInfo.h"
#include <algorithm>
#include <chrono>
#include <mutex>
#include <utility>
#ifdef __linux__
#include "LinuxSandbox.h"
#include <sys/prctl.h>
#elif defined(__OpenBSD__)
#include "OpenBSDSandbox.h"
#endif

namespace i2p::privsep
{
namespace
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;
	constexpr size_t Chunk = 8192;
	constexpr auto Budget = 20s;

	// Each exchange echoes its operation and generation in addition
	// to the enclosing request id. Only Extract can expose a count.
	class Client final : public data::ReseedVerifier
	{
	public:
#ifdef _WIN32
		using Owner = std::unique_ptr<WindowsWorkerSupervisor>;
#else
		using Owner = ChildProcess;
#endif
		explicit Client (Owner child)
			: m_Child (std::move (child))
		{
		}
		i2p::expected<void, std::string> SendUntil (
			const Message & message, std::chrono::steady_clock::time_point deadline)
		{
#ifdef _WIN32
			return m_Child->SendUntil (message, deadline);
#else
			return m_Child.ChannelFd ().SendUntil (message, deadline);
#endif
		}
		i2p::expected<std::optional<Message>, std::string> ReceiveUntil (std::chrono::steady_clock::time_point deadline)
		{
#ifdef _WIN32
			return m_Child->ReceiveUntil (deadline);
#else
			return m_Child.ChannelFd ().ReceiveUntil (deadline);
#endif
		}
		void Close () noexcept
		{
#ifdef _WIN32
			m_Child->CloseChannel ();
#else
			m_Child.ChannelFd ().Close ();
#endif
		}
		bool Ready ()
		{
			auto & channel = *this;
			const auto deadline = Clock::now () + 5s;
			if (!channel.SendUntil ({ MessageType::Ping, ++m_Request, { } }, deadline)) return false;
			auto reply = channel.ReceiveUntil (deadline);
			return reply && *reply && (**reply).type == MessageType::Pong && (**reply).requestId == m_Request
				&& (**reply).payload.empty ();
		}

		std::optional<data::ReseedBatch> Extract (std::string_view signer, std::span<const uint8_t> key,
			std::string_view body, std::span<const uint8_t> signature, bool fresh,
			const std::stop_token & token) override
		{
			std::unique_lock lock (m_Mutex, std::try_to_lock);
			if (!lock || m_Retired || m_Epoch == UINT32_MAX || token.stop_requested () || body.empty ()
				|| body.size () > data::MAX_LOCAL_RESEED_BYTES || signature.empty () || signature.size () > 512
				|| signer.empty () || signer.size () > 255 || key.empty () || key.size () > 1024)
				return { };
			const auto deadline = Clock::now () + Budget;
			++m_Epoch;
			auto & channel = *this;
			bool complete = false;
			auto retire = modern::ScopeExit (
				[&] () noexcept
				{
					if (!complete)
					{
						m_Retired = true;
						channel.Close ();
						// Close precedes reaping. Move assignment retires
						// without another send or an allocation on unwind.
						m_Child = Owner { };
					}
				});
			auto exchange = [&] (MessageType type, const PayloadWriter & request) -> std::optional<std::string>
			{
				if (m_Request == UINT32_MAX || token.stop_requested () || Clock::now () >= deadline) return { };
				if (!channel.SendUntil (
						{ type, ++m_Request, request.Data () }, std::min (deadline, Clock::now () + 1s)))
					return { };
				while (!token.stop_requested () && Clock::now () < deadline)
				{
					auto reply = channel.ReceiveUntil (std::min (deadline, Clock::now () + 100ms));
					if (!reply) return { };
					if (!*reply) continue;
					const auto & message = **reply;
					if (message.type != MessageType::ReseedReply || message.requestId != m_Request
						|| Clock::now () >= deadline || token.stop_requested ())
						return { };
					PayloadReader fields (message.payload);
					auto epoch = fields.ReadU32 ();
					auto operation = fields.ReadU16 ();
					if (!epoch || *epoch != m_Epoch || !operation || *operation != static_cast<uint16_t> (type))
						return { };
					return message.payload.substr (6);
				}
				return { };
			};
			PayloadWriter begin;
			begin.WriteU32 (m_Epoch);
			begin.WriteU32 (static_cast<uint32_t> (body.size () + signature.size ()));
			begin.WriteU8 (fresh ? 1 : 0);
			begin.WriteString (signer);
			begin.WriteBytes (key);
			auto ready = exchange (MessageType::ReseedBegin, begin);
			if (!ready || !ready->empty ()) return { };
			size_t offset = 0;
			for (auto part :
				{ body, std::string_view (reinterpret_cast<const char *> (signature.data ()), signature.size ()) })
			{
				while (!part.empty ())
				{
					const auto block = part.substr (0, Chunk);
					PayloadWriter chunk;
					chunk.WriteU32 (m_Epoch);
					chunk.WriteU32 (static_cast<uint32_t> (offset));
					chunk.WriteRaw (block);
					auto ack = exchange (MessageType::ReseedChunk, chunk);
					if (!ack || !ack->empty ()) return { };
					offset += block.size ();
					part.remove_prefix (block.size ());
				}
			}
			PayloadWriter extract;
			extract.WriteU32 (m_Epoch);
			auto result = exchange (MessageType::ReseedExtract, extract);
			if (!result) return { };
			PayloadReader fields (*result);
			auto count = fields.ReadU32 ();
			if (!count || !fields.Done ()) return { };
			const bool refused = *count == UINT32_MAX;
			const uint32_t size = refused ? 0 : *count;
			if (size > data::MAX_RESEED_ENTRIES) return { };
			data::ReseedBatch records;
			records.reserve (size);
			for (uint32_t index = 0; index < size; ++index)
			{
				PayloadWriter next;
				next.WriteU32 (m_Epoch);
				next.WriteU32 (index);
				auto reply = exchange (MessageType::ReseedNext, next);
				if (!reply) return { };
				PayloadReader record (*reply);
				auto position = record.ReadU32 ();
				if (!position || *position != index || !record.Remaining ()
					|| record.Remaining () > data::MAX_RI_BUFFER_SIZE)
					return { };
				records.emplace_back (reply->begin () + 4, reply->end ());
			}
			// Require a separate terminal acknowledgement, even for
			// an empty result or a correlated parser refusal.
			PayloadWriter close;
			close.WriteU32 (m_Epoch);
			close.WriteU32 (*count);
			auto ack = exchange (MessageType::ReseedNext, close);
			if (!ack) return { };
			PayloadReader terminal (*ack);
			auto closed = terminal.ReadU32 ();
			if (!closed || *closed != *count || !terminal.Done () || token.stop_requested ()) return { };
			complete = true;
			if (refused) return { };
			return records;
		}

	private:
		std::mutex m_Mutex;
		Owner m_Child;
		uint32_t m_Epoch = 0, m_Request = 0;
		bool m_Retired = false;
	};
}
}

namespace i2p::privsep
{
std::shared_ptr<data::ReseedVerifier> MakeReseedVerifier ()
{
#ifdef _WIN32
	WindowsWorkerSupervisorConfig config;
	config.role = WindowsWorkerRole::ReseedVerifier;
	config.executable.resize (32768);
	const auto length
		= GetModuleFileNameW (nullptr, config.executable.data (), static_cast<DWORD> (config.executable.size ()));
	if (!length || length >= config.executable.size ()) return { };
	config.executable.resize (length);
	auto worker = std::make_unique<WindowsWorkerSupervisor> (
		std::string (WindowsWorkerSupervisorName (config.role)), std::move (config));
	if (!worker->Start ()) return { };
	const auto channel = worker->ChannelSnapshot ();
	if (!channel || !channel->open || !channel->roleSet || !channel->coreSide
		|| channel->role != WindowsWorkerRole::ReseedVerifier)
		return { };
	// Only the owner may retire the authenticated generation. No
	// concurrent supervisor pump can replace it during a batch.
	auto client = std::make_shared<Client> (std::move (worker));
#else
	auto worker = SpawnWorker ("reseed-verifier", { });
	if (!worker) return { };
	auto client = std::make_shared<Client> (std::move (*worker));
#endif
	if (!client->Ready ()) return { };
	return client;
}

#ifdef _WIN32
int RunWindowsReseedVerifier (WindowsChannel & channel)
{
	if (!channel.IsOpen () || !channel.RoleSet () || channel.IsCoreSide ()
		|| channel.Role () != WindowsWorkerRole::ReseedVerifier)
		return 1;
#else
int RunReseedVerifier (int fd)
{
	Channel channel = Channel::Adopt (fd);
	channel.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
	auto peer = channel.PeerUid ();
	if (!peer || !IsAllowedParentUid (*peer) || !::geteuid ()) return 1;
#endif
	if (!crypto::InitCrypto (false)) return 1;
	auto terminate = modern::ScopeExit ([] () noexcept { crypto::TerminateCrypto (); });
#ifdef __linux__
	if (::prctl (PR_SET_DUMPABLE, 0, 0, 0, 0) || !ApplyLinuxSandbox (GetLinuxSandboxProfile (WorkerClass::Crypto)))
		return 1;
#elif defined(__OpenBSD__)
	// Only the already connected endpoint is needed. No descriptor
	// transfer, new socket, filesystem or process authority survives.
	if (::pledge ("stdio", OPENBSD_PLEDGE_EXECPROMISES) == -1) return 1;
#endif
	auto hello = channel.Receive (5000);
	if (!hello || !*hello || (**hello).type != MessageType::Ping || (**hello).requestId != 1
		|| !channel.Send ({ MessageType::Pong, 1, { } }, 1000))
		return 1;
	uint32_t last = 1, generation = 0, total = 0, index = 0;
	std::string signer, key, bundle;
	bool fresh = false;
	data::ReseedBatch records;
	uint32_t count = 0;
	enum class Phase
	{
		Idle,
		Receiving,
		Sending,
		Closing
	};
	Phase phase = Phase::Idle;
	auto end = Clock::time_point::max ();
	for (;;)
	{
		auto next = channel.ReceiveUntil (std::min (end, Clock::now () + 1s));
		if (!next || Clock::now () >= end) return 1;
		if (!*next) continue;
		const auto & message = **next;
		if (!AllowsOperation (EndpointRole::ReseedVerifier, message.type)) return 1;
		if (message.type == MessageType::Shutdown) return 0;
		if (last == UINT32_MAX || message.requestId != ++last) return 1;
		PayloadReader fields (message.payload);
		auto epoch = fields.ReadU32 ();
		if (!epoch || !*epoch) return 1;
		PayloadWriter reply;
		reply.WriteU32 (*epoch);
		reply.WriteU16 (static_cast<uint16_t> (message.type));
		if (message.type == MessageType::ReseedBegin)
		{
			if (phase != Phase::Idle || generation == UINT32_MAX || *epoch != generation + 1) return 1;
			auto length = fields.ReadU32 ();
			auto requireFresh = fields.ReadU8 ();
			auto name = fields.ReadString ();
			auto der = fields.ReadRaw (fields.Remaining ());
			if (!length || !*length || *length > data::MAX_SIGNED_RESEED_BYTES || !requireFresh || *requireFresh > 1
				|| !name || name->empty () || name->size () > 255 || !der || der->empty () || der->size () > 1024)
				return 1;
			generation = *epoch;
			total = *length;
			fresh = *requireFresh != 0;
			signer.assign (*name);
			key.assign (*der);
			bundle.clear ();
			bundle.reserve (total);
			phase = Phase::Receiving;
			end = Clock::now () + Budget;
		}
		else if (*epoch != generation)
			return 1;
		else if (message.type == MessageType::ReseedChunk)
		{
			auto start = fields.ReadU32 ();
			auto bytes = fields.ReadRaw (fields.Remaining ());
			if (phase != Phase::Receiving || !start || *start != bundle.size () || !bytes || bytes->empty ()
				|| bytes->size () > Chunk || bytes->size () > total - bundle.size ())
				return 1;
			bundle.append (*bytes);
		}
		else if (message.type == MessageType::ReseedExtract)
		{
			if (phase != Phase::Receiving || !fields.Done () || bundle.size () != total) return 1;
			auto batch = data::Reseeder::ExtractSigned (std::move (signer), key, std::move (bundle), fresh);
			key.clear ();
			index = 0;
			if (batch && batch->size () > data::MAX_RESEED_ENTRIES) return 1;
			count = batch ? static_cast<uint32_t> (batch->size ()) : UINT32_MAX;
			reply.WriteU32 (count);
			if (batch) records = std::move (*batch);
			phase = records.empty () ? Phase::Closing : Phase::Sending;
		}
		else if (message.type == MessageType::ReseedNext)
		{
			auto position = fields.ReadU32 ();
			if (!position || !fields.Done ()) return 1;
			if (phase == Phase::Closing)
			{
				if (*position != count || index != records.size ()) return 1;
				records.clear ();
				reply.WriteU32 (count);
				phase = Phase::Idle;
			}
			else
			{
				if (phase != Phase::Sending || *position != index || index >= records.size ()) return 1;
				reply.WriteU32 (index);
				reply.WriteBytes (records[index]);
				if (++index == records.size ()) phase = Phase::Closing;
			}
		}
		else
			return 1;
		if (Clock::now () >= end
			|| !channel.SendUntil (
				{ MessageType::ReseedReply, last, reply.Data () }, std::min (end, Clock::now () + 1s)))
			return 1;
		if (phase == Phase::Idle) end = Clock::time_point::max ();
	}
}
}
#endif
