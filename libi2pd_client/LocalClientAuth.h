/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: loopback application token verification.
 */

#ifndef I2PD_LOCAL_CLIENT_AUTH_H
#define I2PD_LOCAL_CLIENT_AUTH_H

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <openssl/crypto.h>
#include <openssl/evp.h>

namespace i2p::client
{
	/// Numeric principals belong to one listener. Zero means no
	/// authenticated identity. SAM may replace the whole table.
	class LocalClientAuth final
	{
	public:
		enum class Service { SAM, I2CP };
		using Principal = uint64_t;
		static constexpr size_t MaxUsers = 64;
		static constexpr size_t MaxBytes = 8192;
		static constexpr unsigned MaxFailures = 16;

		/// Load the service's fixed private file before binding.
		/// Missing or malformed records throw without exposing input.
		static std::shared_ptr<LocalClientAuth> Load (Service service);

		/// Parse complete LF-delimited verifier records. The caller
		/// supplies trusted storage. No input references survive.
		LocalClientAuth (Service service, std::string_view records)
			: m_Service (service)
		{
			if (records.empty () || records.size () > MaxBytes) Invalid ();
			m_Users.reserve (MaxUsers);
			while (!records.empty ())
			{
				auto end = records.find ('\n');
				if (end == records.npos || m_Users.size () >= MaxUsers) Invalid ();
				auto line = records.substr (0, end);
				records.remove_prefix (end + 1);
				if (!line.starts_with (Domain ())) Invalid ();
				line.remove_prefix (Domain ().size ());
				auto colon = line.find (':');
				if (colon == line.npos) Invalid ();
				auto name = line.substr (0, colon);
				auto digest = line.substr (colon + 1);
				if (!ValidName (name) || !ValidHex (digest)) Invalid ();
				for (const auto & user : m_Users)
					if (user.name == name) Invalid ();
				auto & user = m_Users.emplace_back ();
				user.id = ++m_Last;
				user.name.assign (name);
				for (size_t i = 0; i < user.hash.size (); ++i)
					user.hash[i] = static_cast<uint8_t> (16 * Hex (digest[2 * i]) + Hex (digest[2 * i + 1]));
			}
		}

		/// Verify a borrowed, randomly generated 256-bit hex token.
		/// Compare every stored digest. One shared failure budget
		/// prevents a new connection from resetting the limit.
		Principal Verify (std::string_view name, std::string_view token)
		{
			std::lock_guard lock (m_Mutex);
			auto now = std::chrono::steady_clock::now ();
			if (now >= m_Reset)
			{
				m_Attempts = 0;
				m_Reset = now + std::chrono::minutes (1);
			}
			Principal result = 0;
			if (m_Attempts < MaxFailures && ValidName (name) && ValidHex (token))
			{
				// The verifier binds the service and user to the
				// token. Human passwords are outside this format.
				std::array<char, 128> input {};
				size_t size = 0;
				for (auto part : { Domain (), name, std::string_view (":"), token })
				{
					std::memcpy (input.data () + size, part.data (), part.size ());
					size += part.size ();
				}
				std::array<unsigned char, 32> hash {};
				unsigned length = 0;
				const int ok = EVP_Digest (input.data (), size, hash.data (), &length, EVP_sha256 (), nullptr);
				OPENSSL_cleanse (input.data (), input.size ());
				if (ok == 1 && length == hash.size ())
				{
					for (size_t i = 0; i < m_Users.size (); ++i)
					{
						const auto & user = m_Users[i];
						const bool match = CRYPTO_memcmp (user.hash.data (), hash.data (), hash.size ()) == 0;
						if (match && user.name == name) result = user.id;
					}
				}
				OPENSSL_cleanse (hash.data (), hash.size ());
			}
			if (!result)
			{
				if (m_Attempts < MaxFailures) ++m_Attempts;
				++m_Failures;
			}
			return result;
		}

		uint64_t Failures () const { return m_Failures.load (); }
		Service GetService () const { return m_Service; }
		size_t Count () const { std::lock_guard lock (m_Mutex); return m_Users.size (); }
		bool Active (Principal id) const
		{
			std::lock_guard lock (m_Mutex);
			for (const auto & user : m_Users)
				if (user.id == id) return true;
			return false;
		}

	private:
		friend class SAMBridge;
		// The bridge alone owns the candidate. A reintroduced
		// verifier never revives a retired principal. Quotas
		// and authentication failure counters survive the swap.
		bool ReplaceSAM (LocalClientAuth & candidate)
		{
			std::lock_guard lock (m_Mutex);
			if (m_Service != Service::SAM || candidate.m_Service != Service::SAM || this == &candidate
				|| candidate.m_Users.empty ()) return false;
			auto last = m_Last;
			for (auto & user : candidate.m_Users)
			{
				user.id = 0;
				for (const auto & old : m_Users)
					if (old.name == user.name && !CRYPTO_memcmp (old.hash.data (), user.hash.data (), user.hash.size ()))
						user.id = old.id;
				if (user.id) continue;
				if (last == (std::numeric_limits<Principal>::max) ()) return false;
				user.id = ++last;
			}
			m_Last = last;
			m_Users.swap (candidate.m_Users);
			return true;
		}

		[[noreturn]] static void Invalid () { throw std::runtime_error ("Invalid local authentication policy"); }
		std::string_view Domain () const { return m_Service == Service::SAM ? "sam:" : "i2cp:"; }
		static bool ValidName (std::string_view value)
		{
			return !value.empty () && value.size () <= 32
				&& value.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")
					== value.npos;
		}
		static bool ValidHex (std::string_view value)
		{
			return value.size () == 64 && value.find_first_not_of ("0123456789abcdef") == value.npos;
		}
		static int Hex (char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }
		struct User
		{
			Principal id = 0;
			std::string name;
			std::array<unsigned char, 32> hash {};
			~User () { OPENSSL_cleanse (hash.data (), hash.size ()); }
		};
		Principal m_Last = 0;
		const Service m_Service;
		std::vector<User> m_Users;
		mutable std::mutex m_Mutex;
		std::chrono::steady_clock::time_point m_Reset {};
		unsigned m_Attempts = 0;
		std::atomic<uint64_t> m_Failures { 0 };
	};
}

#endif
