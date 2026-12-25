/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2PControl hashed credential artifact.
 *
 * Defines a bounded native credential format for the I2PControl
 * administrative password. It is not byte-compatible with Java
 * I2PControl.conf bcrypt ($2a$10$): OpenSSL and LibreSSL do not provide
 * bcrypt, so this format uses PBKDF2-HMAC-SHA256 with a fresh CSPRNG
 * salt, an explicit version and a bounded iteration range.
 *
 * The format is one LF-terminated ASCII record with five space-
 * separated fields in this exact order:
 *
 * openi2pd-i2pcontrol-v1 pbkdf2-hmac-sha256 <iterations> <salt> <key>
 *
 * Salt is 16 bytes and key is 32 bytes, both in canonical lowercase
 * hexadecimal. Iterations are canonical decimal in
 * I2PControlCredential::MIN_ITERATIONS..MAX_ITERATIONS. Any other
 * field count, order, spelling, whitespace, control byte, size or
 * encoding is rejected. The legacy plaintext i2pcontrol.password
 * configuration value is migration input only while the artifact is
 * absent. The fixed private leaf is i2pcontrol.passwd, written and
 * read directly or through the delegated data-storage worker.
 */

#ifndef I2PD_I2P_CONTROL_CREDENTIAL_H__
#define I2PD_I2P_CONTROL_CREDENTIAL_H__

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <optional>
#include <sstream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <windows.h>
#endif

#include "FS.h"
#include "Modern.h"
#include "PersistentStorage.h"

namespace i2p
{
namespace client
{
	inline constexpr std::string_view I2P_CONTROL_DEFAULT_PASSWORD { "itoopie" };
	inline constexpr std::string_view I2P_CONTROL_CREDENTIAL_LEAF { "i2pcontrol.passwd" };

	/*
	 * Maximum UTF-8 password length accepted for legacy migration and
	 * administrative changes. The bound includes the terminating length
	 * used by PBKDF2 and rejects NUL, C0/C1 controls and malformed UTF-8.
	 */
	inline constexpr size_t I2P_CONTROL_MAX_PASSWORD_BYTES = 256;

	/*
	 * Native versioned credential artifact. The destructor cleanses the
	 * salt and derived key; copies and moves preserve that guarantee so
	 * temporaries do not retain password-equivalent material.
	 */
	class I2PControlCredential
	{
	public:
		static constexpr uint32_t MIN_ITERATIONS = 100000;
		static constexpr uint32_t DEFAULT_ITERATIONS = 600000;
		static constexpr uint32_t MAX_ITERATIONS = 2000000;
		static constexpr size_t SALT_BYTES = 16;
		static constexpr size_t KEY_BYTES = 32;
		static constexpr size_t MAX_ARTIFACT_BYTES = 1024;
		static constexpr std::string_view MAGIC { "openi2pd-i2pcontrol-v1" };
		static constexpr std::string_view KDF { "pbkdf2-hmac-sha256" };

		I2PControlCredential () = default;

		I2PControlCredential (const I2PControlCredential & other)
			: m_Valid (other.m_Valid)
			, m_Iterations (other.m_Iterations)
			, m_Salt (other.m_Salt)
			, m_Key (other.m_Key)
		{
		}

		I2PControlCredential (I2PControlCredential && other) noexcept
			: m_Valid (other.m_Valid)
			, m_Iterations (other.m_Iterations)
			, m_Salt (other.m_Salt)
			, m_Key (other.m_Key)
		{
			other.Wipe ();
		}

		I2PControlCredential & operator= (const I2PControlCredential & other)
		{
			if (this != &other)
			{
				Wipe ();
				m_Valid = other.m_Valid;
				m_Iterations = other.m_Iterations;
				m_Salt = other.m_Salt;
				m_Key = other.m_Key;
			}
			return *this;
		}

		I2PControlCredential & operator= (I2PControlCredential && other) noexcept
		{
			if (this != &other)
			{
				Wipe ();
				m_Valid = other.m_Valid;
				m_Iterations = other.m_Iterations;
				m_Salt = other.m_Salt;
				m_Key = other.m_Key;
				other.Wipe ();
			}
			return *this;
		}

		~I2PControlCredential () { Wipe (); }

		bool IsValid () const noexcept { return m_Valid; }
		uint32_t Iterations () const noexcept { return m_Iterations; }

		void Wipe () noexcept
		{
			OPENSSL_cleanse (m_Salt.data (), m_Salt.size ());
			OPENSSL_cleanse (m_Key.data (), m_Key.size ());
			m_Valid = false;
			m_Iterations = 0;
		}

		/*
		 * Validate UTF-8 password text before KDF use. Rejects empty,
		 * oversized, malformed UTF-8 and control code points.
		 */
		static bool IsValidPassword (std::string_view password) noexcept
		{
			if (password.empty () || password.size () > I2P_CONTROL_MAX_PASSWORD_BYTES) return false;
			size_t index = 0;
			while (index < password.size ())
			{
				const auto byte = static_cast<unsigned char> (password[index]);
				size_t length = 0;
				uint32_t codePoint = 0;
				if (byte < 0x80)
				{
					length = 1;
					codePoint = byte;
				}
				else if ((byte & 0xE0) == 0xC0)
				{
					length = 2;
					codePoint = byte & 0x1F;
				}
				else if ((byte & 0xF0) == 0xE0)
				{
					length = 3;
					codePoint = byte & 0x0F;
				}
				else if ((byte & 0xF8) == 0xF0)
				{
					length = 4;
					codePoint = byte & 0x07;
				}
				else
					return false;
				if (index + length > password.size ()) return false;
				for (size_t offset = 1; offset < length; ++offset)
				{
					const auto continuation = static_cast<unsigned char> (password[index + offset]);
					if ((continuation & 0xC0) != 0x80) return false;
					codePoint = (codePoint << 6) | (continuation & 0x3F);
				}
				if ((length == 2 && codePoint < 0x80) || (length == 3 && codePoint < 0x800)
					|| (length == 4 && codePoint < 0x10000) || codePoint > 0x10FFFF
					|| (codePoint >= 0xD800 && codePoint <= 0xDFFF))
					return false;
				if (codePoint < 0x20 || (codePoint >= 0x7F && codePoint <= 0x9F)) return false;
				index += length;
			}
			return true;
		}

		/// Create a credential with a fresh CSPRNG salt and derived key.
		static std::optional<I2PControlCredential> Create (
			std::string_view password, uint32_t iterations = DEFAULT_ITERATIONS)
		{
			if (!IsValidPassword (password) || iterations < MIN_ITERATIONS || iterations > MAX_ITERATIONS)
				return std::nullopt;
			I2PControlCredential credential;
			credential.m_Iterations = iterations;
			if (RAND_bytes (credential.m_Salt.data (), static_cast<int> (credential.m_Salt.size ())) != 1)
			{
				credential.Wipe ();
				return std::nullopt;
			}
			if (!Derive (password, credential.m_Salt, iterations, credential.m_Key))
			{
				credential.Wipe ();
				return std::nullopt;
			}
			credential.m_Valid = true;
			return credential;
		}

		/// Verify a password in constant time over the derived key.
		bool Verify (std::string_view password) const
		{
			if (!m_Valid || !IsValidPassword (password)) return false;
			std::array<uint8_t, KEY_BYTES> derived { };
			auto wipe = i2p::modern::ScopeExit ([&] () noexcept
				{ OPENSSL_cleanse (derived.data (), derived.size ()); });
			if (!Derive (password, m_Salt, m_Iterations, derived)) return false;
			return CRYPTO_memcmp (derived.data (), m_Key.data (), m_Key.size ()) == 0;
		}

		/// Constant-time field comparison for rollback verification.
		bool Equals (const I2PControlCredential & other) const
		{
			if (!m_Valid || !other.m_Valid || m_Iterations != other.m_Iterations) return false;
			const int saltEqual
				= CRYPTO_memcmp (m_Salt.data (), other.m_Salt.data (), m_Salt.size ());
			const int keyEqual = CRYPTO_memcmp (m_Key.data (), other.m_Key.data (), m_Key.size ());
			return (saltEqual | keyEqual) == 0;
		}

		/// Encode the canonical single-line artifact.
		bool Encode (std::string & output) const
		{
			output.clear ();
			if (!m_Valid || m_Iterations < MIN_ITERATIONS || m_Iterations > MAX_ITERATIONS) return false;
			std::string encoded;
			encoded.reserve (200);
			encoded.append (MAGIC);
			encoded.push_back (' ');
			encoded.append (KDF);
			encoded.push_back (' ');
			encoded.append (std::to_string (m_Iterations));
			encoded.push_back (' ');
			AppendHex (encoded, m_Salt);
			encoded.push_back (' ');
			AppendHex (encoded, m_Key);
			encoded.push_back ('\n');
			if (encoded.size () > MAX_ARTIFACT_BYTES)
			{
				OPENSSL_cleanse (encoded.data (), encoded.size ());
				return false;
			}
			output.swap (encoded);
			return true;
		}

		/// Parse one exact canonical artifact; rejects every deviation.
		static std::optional<I2PControlCredential> Parse (std::string_view artifact)
		{
			if (artifact.size () < MAGIC.size () || artifact.size () > MAX_ARTIFACT_BYTES
				|| artifact.back () != '\n')
				return std::nullopt;
			const auto line = artifact.substr (0, artifact.size () - 1);
			for (const char ch : line)
			{
				const auto byte = static_cast<unsigned char> (ch);
				if (byte < 0x20 || byte > 0x7E) return std::nullopt;
			}
			std::array<std::string_view, 5> fields { };
			if (!SplitFields (line, fields)) return std::nullopt;
			if (fields[0] != MAGIC || fields[1] != KDF) return std::nullopt;
			uint32_t iterations = 0;
			if (!ParseCanonicalIterations (fields[2], iterations)) return std::nullopt;
			std::array<uint8_t, SALT_BYTES> salt { };
			std::array<uint8_t, KEY_BYTES> key { };
			auto wipe = i2p::modern::ScopeExit ([&] () noexcept
				{
					OPENSSL_cleanse (salt.data (), salt.size ());
					OPENSSL_cleanse (key.data (), key.size ());
				});
			if (!DecodeHex (fields[3], salt) || !DecodeHex (fields[4], key)) return std::nullopt;
			I2PControlCredential credential;
			credential.m_Iterations = iterations;
			credential.m_Salt = salt;
			credential.m_Key = key;
			credential.m_Valid = true;
			return credential;
		}

	private:
		static bool Derive (std::string_view password, const std::array<uint8_t, SALT_BYTES> & salt,
			uint32_t iterations, std::array<uint8_t, KEY_BYTES> & key)
		{
			if (password.empty () || password.size () > I2P_CONTROL_MAX_PASSWORD_BYTES
				|| iterations < MIN_ITERATIONS || iterations > MAX_ITERATIONS)
				return false;
			if (PKCS5_PBKDF2_HMAC (password.data (), static_cast<int> (password.size ()), salt.data (),
					static_cast<int> (salt.size ()), static_cast<int> (iterations), EVP_sha256 (),
					static_cast<int> (key.size ()), key.data ())
				!= 1)
			{
				OPENSSL_cleanse (key.data (), key.size ());
				return false;
			}
			return true;
		}

		static bool SplitFields (std::string_view line, std::array<std::string_view, 5> & fields) noexcept
		{
			size_t count = 0;
			size_t start = 0;
			while (true)
			{
				const auto separator = line.find (' ', start);
				const auto token
					= separator == std::string_view::npos ? line.substr (start) : line.substr (start, separator - start);
				if (token.empty () || count >= fields.size ()) return false;
				fields[count++] = token;
				if (separator == std::string_view::npos) break;
				start = separator + 1;
			}
			return count == fields.size ();
		}

		static bool ParseCanonicalIterations (std::string_view text, uint32_t & iterations) noexcept
		{
			if (text.empty () || text.size () > 7 || text.front () < '1' || text.front () > '9') return false;
			uint32_t value = 0;
			for (const char ch : text)
			{
				if (ch < '0' || ch > '9') return false;
				value = value * 10 + static_cast<uint32_t> (ch - '0');
				if (value > MAX_ITERATIONS) return false;
			}
			if (value < MIN_ITERATIONS) return false;
			iterations = value;
			return true;
		}

		static char HexDigit (uint8_t nibble) noexcept
		{
			return static_cast<char> (nibble < 10 ? '0' + nibble : 'a' + (nibble - 10));
		}

		template <size_t N> static void AppendHex (std::string & output, const std::array<uint8_t, N> & bytes)
		{
			for (const auto byte : bytes)
			{
				output.push_back (HexDigit (byte >> 4));
				output.push_back (HexDigit (byte & 0x0F));
			}
		}

		static bool DecodeHex (std::string_view text, std::span<uint8_t> output) noexcept
		{
			if (text.size () != output.size () * 2) return false;
			for (size_t i = 0; i < output.size (); ++i)
			{
				uint8_t value = 0;
				for (size_t half = 0; half < 2; ++half)
				{
					const char ch = text[i * 2 + half];
					uint8_t nibble = 0;
					if (ch >= '0' && ch <= '9')
						nibble = static_cast<uint8_t> (ch - '0');
					else if (ch >= 'a' && ch <= 'f')
						nibble = static_cast<uint8_t> (ch - 'a' + 10);
					else
						return false;
					value = static_cast<uint8_t> ((value << 4) | nibble);
				}
				output[i] = value;
			}
			return true;
		}

		bool m_Valid { false };
		uint32_t m_Iterations { 0 };
		std::array<uint8_t, SALT_BYTES> m_Salt { };
		std::array<uint8_t, KEY_BYTES> m_Key { };
	};

	enum class I2PControlCredentialFileStatus : uint8_t
	{
		Absent = 0,
		Loaded,
		Invalid
	};

	struct I2PControlCredentialFileResult
	{
		I2PControlCredentialFileStatus status { I2PControlCredentialFileStatus::Invalid };
		I2PControlCredential credential;
	};

	/*
	 * Read the fixed credential artifact without following a link.
	 * Absence is reported only for ENOENT or ERROR_FILE_NOT_FOUND /
	 * ERROR_PATH_NOT_FOUND at the validated leaf; links, hardlinks,
	 * non-regular files,
	 * non-private modes or DACLs, foreign ownership, size outside the
	 * bound and malformed content are Invalid. The read buffer is
	 * cleansed before return.
	 */
	inline I2PControlCredentialFileResult LoadI2PControlCredentialFile (std::string_view path)
	{
		I2PControlCredentialFileResult result;
		if (path.empty ()) return result;
		const std::string pathString (path);
#ifndef _WIN32
		const int file = ::open (pathString.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
		if (file < 0)
		{
			result.status = errno == ENOENT ? I2PControlCredentialFileStatus::Absent
											: I2PControlCredentialFileStatus::Invalid;
			return result;
		}
		auto closeFile = i2p::modern::ScopeExit ([file] () noexcept { ::close (file); });
		struct stat before { };
		if (::fstat (file, &before) != 0 || !S_ISREG (before.st_mode) || before.st_nlink != 1
			|| (before.st_uid != ::geteuid () && before.st_uid != 0) || (before.st_mode & 0077)
			|| before.st_size <= 0 || before.st_size > static_cast<off_t> (I2PControlCredential::MAX_ARTIFACT_BYTES))
			return result;
		std::vector<char> bytes (I2PControlCredential::MAX_ARTIFACT_BYTES + 1);
		auto wipe = i2p::modern::ScopeExit ([&bytes] () noexcept
			{ OPENSSL_cleanse (bytes.data (), bytes.size ()); });
		size_t used = 0;
		while (used < bytes.size ())
		{
			const auto count = ::read (file, bytes.data () + used, bytes.size () - used);
			if (count < 0 && errno == EINTR) continue;
			if (count < 0) return result;
			if (count == 0) break;
			used += static_cast<size_t> (count);
		}
		if (used == 0 || used > I2PControlCredential::MAX_ARTIFACT_BYTES
			|| used != static_cast<size_t> (before.st_size))
			return result;
		struct stat after { };
		if (::fstat (file, &after) != 0 || after.st_dev != before.st_dev || after.st_ino != before.st_ino
			|| after.st_size != before.st_size || after.st_nlink != 1
			|| (after.st_uid != ::geteuid () && after.st_uid != 0) || (after.st_mode & 0077)
#ifdef __APPLE__
			|| after.st_mtimespec.tv_sec != before.st_mtimespec.tv_sec
			|| after.st_mtimespec.tv_nsec != before.st_mtimespec.tv_nsec
			|| after.st_ctimespec.tv_sec != before.st_ctimespec.tv_sec
			|| after.st_ctimespec.tv_nsec != before.st_ctimespec.tv_nsec
#else
			|| after.st_mtim.tv_sec != before.st_mtim.tv_sec || after.st_mtim.tv_nsec != before.st_mtim.tv_nsec
			|| after.st_ctim.tv_sec != before.st_ctim.tv_sec || after.st_ctim.tv_nsec != before.st_ctim.tv_nsec
#endif
		)
			return result;
		auto parsed = I2PControlCredential::Parse (std::string_view (bytes.data (), used));
		if (!parsed) return result;
		result.credential = std::move (*parsed);
		result.status = I2PControlCredentialFileStatus::Loaded;
		return result;
#else
		const auto widePath = std::filesystem::path (pathString).wstring ();
		const HANDLE file = CreateFileW (widePath.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
			FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (file == INVALID_HANDLE_VALUE)
		{
			const auto error = GetLastError ();
			result.status = (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
				? I2PControlCredentialFileStatus::Absent
				: I2PControlCredentialFileStatus::Invalid;
			return result;
		}
		auto closeFile = i2p::modern::ScopeExit ([file] () noexcept { CloseHandle (file); });
		BY_HANDLE_FILE_INFORMATION before { };
		if (GetFileType (file) != FILE_TYPE_DISK || !GetFileInformationByHandle (file, &before)
			|| (before.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
			|| before.nNumberOfLinks != 1 || before.nFileSizeHigh || !before.nFileSizeLow
			|| before.nFileSizeLow > I2PControlCredential::MAX_ARTIFACT_BYTES || !i2p::fs::IsPrivateLeaseInput (file))
			return result;
		std::vector<char> bytes (I2PControlCredential::MAX_ARTIFACT_BYTES + 1);
		auto wipe = i2p::modern::ScopeExit ([&bytes] () noexcept
			{ OPENSSL_cleanse (bytes.data (), bytes.size ()); });
		DWORD count = 0;
		if (!ReadFile (file, bytes.data (), static_cast<DWORD> (bytes.size ()), &count, nullptr) || !count
			|| count > I2PControlCredential::MAX_ARTIFACT_BYTES || count != before.nFileSizeLow)
			return result;
		BY_HANDLE_FILE_INFORMATION after { };
		if (!GetFileInformationByHandle (file, &after) || after.nNumberOfLinks != 1 || after.nFileSizeHigh
			|| after.nFileSizeLow != count
			|| (after.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
			|| !i2p::fs::IsPrivateLeaseInput (file))
			return result;
		auto parsed = I2PControlCredential::Parse (std::string_view (bytes.data (), count));
		if (!parsed) return result;
		result.credential = std::move (*parsed);
		result.status = I2PControlCredentialFileStatus::Loaded;
		return result;
#endif
	}

	/// Atomically replace the private credential artifact.
	inline bool WriteI2PControlCredentialFile (std::string_view path, const I2PControlCredential & credential)
	{
		std::string encoded;
		auto wipe = i2p::modern::ScopeExit ([&encoded] () noexcept
			{
				if (!encoded.empty ()) OPENSSL_cleanse (encoded.data (), encoded.size ());
			});
		if (path.empty () || !credential.Encode (encoded)) return false;
		return i2p::fs::AtomicWritePrivate (path, encoded);
	}

	/*
	 * Read the fixed credential leaf through the installed private-input
	 * selector. The data worker returns the absence marker only for
	 * ENOENT at the leaf; a refusal, unsafe file, oversize artifact or
	 * dropped worker yields Invalid so startup fails closed. The read
	 * buffer is cleansed before return.
	 */
	inline I2PControlCredentialFileResult LoadDelegatedI2PControlCredential ()
	{
		I2PControlCredentialFileResult result;
		std::array<char, I2PControlCredential::MAX_ARTIFACT_BYTES> bytes { };
		auto wipe = i2p::modern::ScopeExit ([&bytes] () noexcept
			{ OPENSSL_cleanse (bytes.data (), bytes.size ()); });
		const auto count = i2p::data::ReadDelegatedInput (i2p::data::I2P_CONTROL_CREDENTIAL_LEAF,
			std::span<char> (bytes.data (), bytes.size ()));
		if (!count || !*count || *count > bytes.size ()) return result;
		const std::string_view artifact (bytes.data (), *count);
		if (artifact == i2p::data::I2P_CONTROL_CREDENTIAL_ABSENT)
		{
			result.status = I2PControlCredentialFileStatus::Absent;
			return result;
		}
		auto parsed = I2PControlCredential::Parse (artifact);
		if (!parsed) return result;
		result.credential = std::move (*parsed);
		result.status = I2PControlCredentialFileStatus::Loaded;
		return result;
	}

	enum class I2PControlCredentialBootstrapStatus : uint8_t
	{
		Ok = 0,
		InvalidArtifact,
		EmptyLegacyPassword,
		InvalidLegacyPassword,
		ProviderFailure
	};

	struct I2PControlCredentialBootstrapResult
	{
		I2PControlCredentialBootstrapStatus status { I2PControlCredentialBootstrapStatus::ProviderFailure };
		I2PControlCredential credential;
		bool fromArtifact { false };
		bool isDefaultPassword { false };
	};

	/*
	 * Resolve the active credential. A present artifact is the only
	 * authority and never falls back to plaintext; a malformed, unsafe
	 * or refused artifact fails closed. When the artifact is absent the
	 * legacy provider is consulted and its value is wiped after
	 * deriving the in-memory credential. Delegated storage reads only
	 * the fixed private-input selector and never touches the local
	 * filesystem.
	 */
	template <typename LegacyPasswordProvider>
	inline I2PControlCredentialBootstrapResult BootstrapI2PControlCredential (bool delegatedStorage,
		std::string_view path, LegacyPasswordProvider && readLegacyPassword, std::string_view defaultPassword)
	{
		I2PControlCredentialBootstrapResult result;
		auto file = delegatedStorage ? LoadDelegatedI2PControlCredential ()
									 : LoadI2PControlCredentialFile (path);
		if (file.status == I2PControlCredentialFileStatus::Invalid)
		{
			result.status = I2PControlCredentialBootstrapStatus::InvalidArtifact;
			return result;
		}
		I2PControlCredential credential;
		bool fromArtifact = false;
		if (file.status == I2PControlCredentialFileStatus::Loaded)
		{
			credential = std::move (file.credential);
			fromArtifact = true;
		}
		else
		{
			std::string legacy;
			readLegacyPassword (legacy);
			auto wipe = i2p::modern::ScopeExit ([&legacy] () noexcept
				{
					if (!legacy.empty ()) OPENSSL_cleanse (legacy.data (), legacy.size ());
				});
			if (legacy.empty ())
			{
				result.status = I2PControlCredentialBootstrapStatus::EmptyLegacyPassword;
				return result;
			}
			if (!I2PControlCredential::IsValidPassword (legacy))
			{
				result.status = I2PControlCredentialBootstrapStatus::InvalidLegacyPassword;
				return result;
			}
			auto created = I2PControlCredential::Create (legacy);
			if (!created)
			{
				result.status = I2PControlCredentialBootstrapStatus::ProviderFailure;
				return result;
			}
			credential = std::move (*created);
		}
		if (!credential.IsValid ())
		{
			result.status = I2PControlCredentialBootstrapStatus::ProviderFailure;
			return result;
		}
		result.isDefaultPassword = credential.Verify (defaultPassword);
		result.credential = std::move (credential);
		result.fromArtifact = fromArtifact;
		result.status = I2PControlCredentialBootstrapStatus::Ok;
		return result;
	}

	struct I2PControlCredentialState
	{
		I2PControlCredential credential;
		bool hasArtifact { false };
		bool locked { false };
	};

	enum class I2PControlPasswordChangeStatus : uint8_t
	{
		Saved = 0,
		Unchanged,
		InvalidPassword,
		Locked,
		ProviderFailure,
		EncodeFailure,
		WriteFailed,
		WriteAmbiguous
	};

	/*
	 * Stage, derive and atomically persist a new password. The active
	 * credential changes only after a confirmed write; an equal
	 * password performs no write and reports Unchanged. A failed write
	 * verifies the prior artifact state: an intact old state returns
	 * WriteFailed and keeps authentication available, while any
	 * unverifiable or changed state locks further changes and
	 * authentication. Old secret material is cleansed on replacement.
	 */
	inline I2PControlPasswordChangeStatus ChangeI2PControlPassword (I2PControlCredentialState & state,
		std::string_view path, std::string_view newPassword, uint32_t iterations = I2PControlCredential::DEFAULT_ITERATIONS)
	{
		if (state.locked) return I2PControlPasswordChangeStatus::Locked;
		if (!state.credential.IsValid ())
		{
			state.locked = true;
			return I2PControlPasswordChangeStatus::Locked;
		}
		if (newPassword.empty () || newPassword == I2P_CONTROL_DEFAULT_PASSWORD
			|| !I2PControlCredential::IsValidPassword (newPassword))
			return I2PControlPasswordChangeStatus::InvalidPassword;
		if (state.credential.Verify (newPassword)) return I2PControlPasswordChangeStatus::Unchanged;
		auto next = I2PControlCredential::Create (newPassword, iterations);
		if (!next) return I2PControlPasswordChangeStatus::ProviderFailure;
		std::string encoded;
		auto wipeEncoded = i2p::modern::ScopeExit ([&encoded] () noexcept
			{
				if (!encoded.empty ()) OPENSSL_cleanse (encoded.data (), encoded.size ());
			});
		const bool delegated = i2p::data::RequiresArtifactStorage ();
		if ((!delegated && path.empty ()) || !next->Encode (encoded))
			return I2PControlPasswordChangeStatus::EncodeFailure;
		bool written = false;
		if (delegated)
		{
			const auto bytes = std::span<const uint8_t> (
				reinterpret_cast<const uint8_t *> (encoded.data ()), encoded.size ());
			written = i2p::data::WriteArtifact (
				i2p::data::StorageArtifact::I2PControlCredential,
				i2p::data::I2P_CONTROL_CREDENTIAL_LEAF, bytes);
		}
		else
			written = i2p::fs::AtomicWritePrivate (path, encoded);
		if (written)
		{
			state.credential = std::move (*next);
			state.hasArtifact = true;
			return I2PControlPasswordChangeStatus::Saved;
		}
		// Atomic replacement and the worker writer both report false after
		// a rename whose directory fsync failed. Read back through the
		// same backend to distinguish an intact old artifact from an
		// ambiguous or changed one.
		auto current = delegated ? LoadDelegatedI2PControlCredential ()
								 : LoadI2PControlCredentialFile (path);
		if (!state.hasArtifact)
		{
			if (current.status == I2PControlCredentialFileStatus::Absent)
				return I2PControlPasswordChangeStatus::WriteFailed;
			state.locked = true;
			return I2PControlPasswordChangeStatus::WriteAmbiguous;
		}
		if (current.status == I2PControlCredentialFileStatus::Loaded
			&& current.credential.Equals (state.credential))
			return I2PControlPasswordChangeStatus::WriteFailed;
		state.locked = true;
		return I2PControlPasswordChangeStatus::WriteAmbiguous;
	}

	/*
	 * Default-password listener policy shared by TCP and local sockets.
	 * A non-default credential is always acceptable; the default one
	 * requires loopback for TCP and peer credentials for a local socket.
	 */
	inline bool I2PControlAllowsDefaultPassword (
		bool tcpListener, bool loopback, bool localPeerAuth, bool isDefaultPassword) noexcept
	{
		if (!isDefaultPassword) return true;
		return tcpListener ? loopback : localPeerAuth;
	}

	/// Append the Java-compatible SettingsSaved boolean result member.
	inline void AppendI2PControlSettingsSaved (std::ostringstream & results, bool & first, bool settingsSaved)
	{
		if (!first) results << ",";
		first = false;
		results << "\"SettingsSaved\":" << (settingsSaved ? "true" : "false");
	}
}
}

#endif
