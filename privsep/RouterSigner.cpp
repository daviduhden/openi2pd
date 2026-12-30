/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: purpose-bound RouterInfo signing worker.
 */

#if defined(__linux__) && !defined(__ANDROID__)
#include "RouterSigner.h"
#include "Credentials.h"
#include "LinuxSandbox.h"
#include "Worker.h"
#include "Crypto.h"
#include "Modern.h"
#include "Signature.h"
#include "Timestamp.h"
#include <openssl/crypto.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <optional>
#include <utility>
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace i2p::privsep
{
namespace
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;
	constexpr size_t IdentitySize = i2p::data::DEFAULT_IDENTITY_SIZE + 4;
	constexpr size_t PrefixSize = IdentitySize + 32;
	constexpr size_t KeyFileSize = PrefixSize + 32;

	bool ValidFile (int fd)
	{
		struct stat info { };
		const int flags = ::fcntl (fd, F_GETFL);
		return flags >= 0 && (flags & O_ACCMODE) == O_RDONLY && !(flags & O_PATH) && !::fstat (fd, &info)
			&& S_ISREG (info.st_mode) && info.st_nlink == 1 && info.st_uid == WorkerUid () && !(info.st_mode & 0077)
			&& info.st_size == static_cast<off_t> (KeyFileSize);
	}

	// Each side reads only its designated extent of the existing
	// Ed25519/X25519 file. Never buffer the whole file in the router.
	template <size_t Size> struct Secret final
	{
		std::array<uint8_t, Size> bytes { };
		Secret () = default;
		Secret (const Secret &) = delete;
		Secret & operator= (const Secret &) = delete;
		~Secret () { OPENSSL_cleanse (bytes.data (), bytes.size ()); }
		bool Read (int fd, off_t offset)
		{
			return ::pread (fd, bytes.data (), bytes.size (), offset) == static_cast<ssize_t> (bytes.size ());
		}
	};

	class SignerClient final : public i2p::data::RouterInfoSigner
	{
	public:
		SignerClient (std::string path, bool allowSSU2)
			: m_Path (std::move (path))
			, m_AllowSSU2 (allowSSU2)
		{
		}
		~SignerClient () override { Stop (); }

		bool Load (i2p::data::PrivateKeys & encryptionOnly) override
		{
			std::lock_guard lock (m_Mutex);
			if (m_Retired || m_Generation || encryptionOnly.GetPublic ()) return false;
			static std::atomic<uint32_t> next { 0 };
			auto previous = next.load ();
			do
			{
				if (previous == UINT32_MAX) return false;
			} while (!next.compare_exchange_weak (previous, previous + 1));
			m_Generation = previous + 1;
			m_Request = 0;
			bool spawned = false;
			// A failed Load must not leave a running worker or consume this
			// object's generation. Roll back the channel/child and sequence
			// state before any return or unwind so a later Load can retry
			// with the next fresh generation.
			auto rollback = i2p::modern::ScopeExit (
				[this, &spawned] () noexcept
				{
					m_Ready = false;
					if (spawned)
					{
						m_Child.ChannelFd ().Close ();
						try
						{
							m_Child.Stop (500);
						}
						catch (...)
						{
							try
							{
								m_Child.Disown ();
							}
							catch (...)
							{
							}
						}
						m_Child = ChildProcess { };
					}
					m_Generation = 0;
					m_Request = 0;
				});
			auto child = SpawnWorker ("router-signer", { });
			if (!child) return false;
			m_Child = std::move (*child);
			spawned = true;
			const int file = ::open (m_Path.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
			if (file < 0) return false;
			auto closeFile = i2p::modern::ScopeExit ([file] () noexcept { ::close (file); });
			Secret<PrefixSize> prefix;
			if (!ValidFile (file) || !prefix.Read (file, 0)
				|| !encryptionOnly.LoadRouterEncryptionPrefix (prefix.bytes))
				return false;
			const auto & hash = encryptionOnly.GetPublic ()->GetIdentHash ();
			PayloadWriter payload;
			payload.WriteU32 (m_Generation);
			payload.WriteBytes ({ hash.data (), hash.len });
			const auto setup
				= m_AllowSSU2 ? MessageType::ConfigureRouterSignerSSU2 : MessageType::ConfigureRouterSigner;
			m_Ready = Exchange (setup, payload.Data (), file, { });
			if (!m_Ready)
			{
				// The output holder was empty on entry; leave it empty on
				// failure so a retry with the same object is not blocked by
				// the partially populated prefix.
				encryptionOnly = i2p::data::PrivateKeys { };
				return false;
			}
			rollback.dismiss ();
			return true;
		}

		bool Sign (std::span<const uint8_t> body, std::span<uint8_t> signature) noexcept override
		{
			std::lock_guard lock (m_Mutex);
			if (!m_Ready || signature.size () != 64 || body.empty () || body.size () > 4032) return false;
			try
			{
				PayloadWriter payload;
				payload.WriteU32 (m_Generation);
				payload.WriteBytes (body);
				if (Exchange (MessageType::SignRouterInfo, payload.Data (), -1, signature)) return true;
			}
			catch (...)
			{
			}
			if (!signature.empty ()) OPENSSL_cleanse (signature.data (), signature.size ());
			RetireWorkerLocked ();
			return false;
		}

		bool AllowsSSU2 () const noexcept override { return m_AllowSSU2; }

		bool SignSSU2 (const i2p::data::SSU2SignatureInput & input, std::span<uint8_t> signature) noexcept override
		{
			std::lock_guard lock (m_Mutex);
			if (!m_Ready || !m_AllowSSU2 || signature.size () != 64) return false;
			try
			{
				PayloadWriter payload;
				payload.WriteU32 (m_Generation);
				payload.WriteU8 (static_cast<uint8_t> (input.Kind ()));
				payload.WriteBytes (input.Payload ());
				bool refused = false;
				if (Exchange (MessageType::SignSSU2, payload.Data (), -1, signature, &refused)) return true;
				if (refused)
				{
					if (!signature.empty ()) OPENSSL_cleanse (signature.data (), signature.size ());
					return false;
				}
			}
			catch (...)
			{
			}
			if (!signature.empty ()) OPENSSL_cleanse (signature.data (), signature.size ());
			RetireWorkerLocked ();
			return false;
		}

		void Stop () noexcept override
		{
			std::lock_guard lock (m_Mutex);
			if (m_Retired) return;
			m_Retired = true;
			RetireWorkerLocked ();
		}

		long WorkerPid ()
		{
			std::lock_guard lock (m_Mutex);
			return static_cast<long> (m_Child.Pid ());
		}

	private:
		/*
		 * Retire a failed or stopped worker immediately under a bounded
		 * stop budget. The caller holds m_Mutex; the failed state and this
		 * object's generation remain terminal for this run.
		 */
		void RetireWorkerLocked () noexcept
		{
			m_Ready = false;
			m_Child.ChannelFd ().Close ();
			try
			{
				m_Child.Stop (500);
			}
			catch (...)
			{
				try
				{
					m_Child.Disown ();
				}
				catch (...)
				{
				}
			}
		}

		bool Exchange (
			MessageType type, const std::string & data, int file, std::span<uint8_t> output, bool * refused = nullptr)
		{
			if (m_Request == UINT32_MAX) return false;
			auto & channel = m_Child.ChannelFd ();
			const auto deadline = Clock::now () + (file >= 0 ? 5s : 1s);
			if (!channel.SendWithFdUntil ({ type, ++m_Request, data }, file, deadline)) return false;
			auto reply = channel.ReceiveUntil (deadline);
			if (!reply || !*reply || (**reply).type != MessageType::RouterSignature || (**reply).requestId != m_Request
				|| Clock::now () >= deadline)
				return false;
			PayloadReader reader ((**reply).payload);
			auto generation = reader.ReadU32 ();
			if (!generation || *generation != m_Generation) return false;
			if (refused && reader.Done ())
			{
				*refused = true;
				return false;
			}
			auto signature = reader.ReadRaw (output.size ());
			if (!signature || !reader.Done ()) return false;
			if (!output.empty ()) std::memcpy (output.data (), signature->data (), output.size ());
			return true;
		}

		std::mutex m_Mutex;
		std::string m_Path;
		const bool m_AllowSSU2;
		ChildProcess m_Child;
		uint32_t m_Generation = 0, m_Request = 0;
		bool m_Retired = false, m_Ready = false;
	};
}

std::shared_ptr<i2p::data::RouterInfoSigner> MakeRouterSigner (std::string keyFile, bool allowSSU2)
{
	return std::make_shared<SignerClient> (std::move (keyFile), allowSSU2);
}

long RouterSignerWorkerPid (const std::shared_ptr<i2p::data::RouterInfoSigner> & signer)
{
	if (!signer) return -1;
	auto * client = dynamic_cast<SignerClient *> (signer.get ());
	return client ? client->WorkerPid () : -1;
}

int RunRouterSigner (int fd)
{
	Channel channel = Channel::Adopt (fd);
	channel.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
	auto peer = channel.PeerUid ();
	if (!peer || !IsAllowedParentUid (*peer) || !::geteuid () || ::prctl (PR_SET_DUMPABLE, 0, 0, 0, 0)) return 1;
	// Load trusted provider modules before Landlock denies named
	// reads. No frame or key is consumed until confinement succeeds.
	if (!i2p::crypto::InitCrypto (false)) return 1;
	auto terminate = i2p::modern::ScopeExit ([] () noexcept { i2p::crypto::TerminateCrypto (); });
	if (!ApplyLinuxSandbox (GetLinuxSandboxProfile (WorkerClass::Crypto))) return 1;
	auto identity = std::make_shared<i2p::data::IdentityEx> ();
	std::unique_ptr<i2p::crypto::EDDSA25519Signer> signer;
	i2p::crypto::EDDSA25519Verifier verifier;
	uint32_t generation = 0;
	bool allowSSU2 = false;
	{
		auto first = channel.ReceiveWithFd (5000);
		if (!first || !*first) return 1;
		const int file = (**first).fd;
		if (file < 0) return 1;
		auto closeFile = i2p::modern::ScopeExit ([file] () noexcept { ::close (file); });
		const auto & setup = (**first).message;
		allowSSU2 = setup.type == MessageType::ConfigureRouterSignerSSU2;
		if ((!allowSSU2 && setup.type != MessageType::ConfigureRouterSigner) || setup.requestId != 1
			|| !ValidFile (file))
			return 1;
		PayloadReader reader (setup.payload);
		auto epoch = reader.ReadU32 ();
		auto expected = reader.ReadRaw (32);
		if (!epoch || !*epoch || !expected || !reader.Done ()) return 1;
		generation = *epoch;
		std::array<uint8_t, IdentitySize> prefix { };
		if (::pread (file, prefix.data (), prefix.size (), 0) != static_cast<ssize_t> (prefix.size ())
			|| identity->FromBuffer (prefix.data (), prefix.size ()) != prefix.size ()
			|| identity->GetSigningKeyType () != i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519
			|| identity->GetCryptoKeyType () != i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD
			|| std::memcmp (expected->data (), identity->GetIdentHash ().data (), 32))
			return 1;
		Secret<32> secret;
		if (!secret.Read (file, PrefixSize)) return 1;
		const auto * pub = identity->GetSigningPublicKeyBuffer ();
		if (!pub) return 1;
		verifier.SetPublicKey (pub);
		signer = std::make_unique<i2p::crypto::EDDSA25519Signer> (secret.bytes.data (), pub);
		if (!signer->IsValid ()) return 1;
	}
	PayloadWriter ack;
	ack.WriteU32 (generation);
	if (!channel.Send ({ MessageType::RouterSignature, 1, ack.Data () }, 1000)) return 1;
	uint32_t last = 1;
	auto window = Clock::now ();
	unsigned attempts = 0;
	for (;;)
	{
		auto next = channel.Receive (1000);
		if (!next) return 1;
		if (!*next) continue;
		const auto & message = **next;
		if (!AllowsOperation (EndpointRole::RouterSigner, message.type)) return 1;
		if (message.type == MessageType::Shutdown) return 0;
		const bool control = allowSSU2 && message.type == MessageType::SignSSU2;
		if ((!control && message.type != MessageType::SignRouterInfo) || last == UINT32_MAX
			|| message.requestId != last + 1)
			return 1;
		++last;
		const auto now = Clock::now ();
		if (now - window >= 60s)
		{
			window = now;
			attempts = 0;
		}
		PayloadReader reader (message.payload);
		auto epoch = reader.ReadU32 ();
		if (!epoch || *epoch != generation) return 1;
		using Input = i2p::data::SSU2SignatureInput;
		std::optional<Input> input;
		std::span<const uint8_t> body;
		if (control)
		{
			const auto purpose = reader.ReadU8 ();
			const auto fields = reader.ReadRaw (reader.Remaining ());
			if (!purpose || !fields) return 1;
			const auto & local = identity->GetIdentHash ();
			input = Input::Decode (static_cast<Input::Purpose> (*purpose),
				{ reinterpret_cast<const uint8_t *> (fields->data ()), fields->size () }, { local.data (), local.len },
				i2p::util::GetSecondsSinceEpoch ());
			// Reserve half the shared budget for RouterInfo. A stale
			// peer test must not retire the router's signing worker.
			if (!input || attempts >= 32)
			{
				if (!channel.Send ({ MessageType::RouterSignature, last, ack.Data () }, 1000)) return 1;
				continue;
			}
			body = input->Body ();
		}
		else
		{
			auto data = reader.ReadRaw (reader.Remaining ());
			if (!data) return 1;
			body = { reinterpret_cast<const uint8_t *> (data->data ()), data->size () };
			if (!i2p::data::RouterInfo::ValidSigningBody (identity, body, i2p::util::GetMillisecondsSinceEpoch ()))
				return 1;
		}
		if (++attempts > 64) return 1;
		std::array<uint8_t, 64> signature { };
		if (!signer->SignVerified (body, signature, verifier)) return 1;
		PayloadWriter reply;
		reply.WriteU32 (generation);
		reply.WriteBytes (signature);
		if (!channel.Send ({ MessageType::RouterSignature, last, reply.Data () }, 1000)) return 1;
	}
}
}
#endif
