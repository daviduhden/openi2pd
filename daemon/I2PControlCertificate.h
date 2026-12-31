/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2PControl TLS certificate provisioned-input policy.
 *
 * Existing TLS leaves are provisioned input. Inspect both leaves before
 * use and never replace either one: partial pairs, links, nonregular,
 * foreign or lax files, malformed PEM and mismatched pairs fail closed.
 * New credentials are published only when both leaves are absent in
 * direct storage mode, using create-only private publication. Delegated
 * artifact storage never creates TLS leaves.
 */

#ifndef I2PD_I2P_CONTROL_CERTIFICATE_H__
#define I2PD_I2P_CONTROL_CERTIFICATE_H__

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <openssl/bio.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <windows.h>
#endif

#include "FS.h"
#include "Modern.h"

namespace i2p
{
namespace client
{
	inline constexpr size_t I2P_CONTROL_CERTIFICATE_PEM_MAX_BYTES = 64 * 1024;
	inline constexpr size_t I2P_CONTROL_PRIVATE_KEY_PEM_MAX_BYTES = 64 * 1024;

	enum class I2PControlCertificateLeafStatus : uint8_t
	{
		Absent = 0,
		Loaded,
		Invalid
	};

	/// Owns one bounded leaf read. The byte buffer may hold private-key
	/// material and is cleansed on destruction and replacement.
	struct I2PControlCertificateLeaf
	{
		I2PControlCertificateLeafStatus status { I2PControlCertificateLeafStatus::Invalid };
		std::string bytes;

		I2PControlCertificateLeaf () = default;
		I2PControlCertificateLeaf (const I2PControlCertificateLeaf &) = delete;
		I2PControlCertificateLeaf & operator= (const I2PControlCertificateLeaf &) = delete;

		I2PControlCertificateLeaf (I2PControlCertificateLeaf && other) noexcept
			: status (other.status)
		{
			bytes.swap (other.bytes);
			other.Wipe ();
		}

		I2PControlCertificateLeaf & operator= (I2PControlCertificateLeaf && other) noexcept
		{
			if (this != &other)
			{
				Wipe ();
				status = other.status;
				bytes.swap (other.bytes);
				other.Wipe ();
			}
			return *this;
		}

		~I2PControlCertificateLeaf () { Wipe (); }

		void Wipe () noexcept
		{
			if (!bytes.empty ()) OPENSSL_cleanse (bytes.data (), bytes.size ());
			bytes.clear ();
			status = I2PControlCertificateLeafStatus::Invalid;
		}
	};

#ifndef _WIN32
	inline bool IsSafeI2PControlCertificateLeafStat (const struct stat & status, size_t maxBytes) noexcept
	{
		const auto mode = status.st_mode & 0777;
		return S_ISREG (status.st_mode) && status.st_nlink == 1 && status.st_uid == ::geteuid ()
			&& (mode == 0600 || mode == 0400) && status.st_size > 0
			&& static_cast<std::uintmax_t> (status.st_size) <= maxBytes;
	}
#endif

	/*
	 * Read one TLS leaf without following a link. Absence is reported
	 * only for ENOENT or the Windows missing-file errors. Links,
	 * hardlinks, nonregular files, foreign ownership, non-private
	 * permissions or DACLs, size outside the bound and read races are
	 * Invalid. The read buffer is cleansed before return.
	 */
	inline I2PControlCertificateLeaf LoadI2PControlCertificateLeaf (std::string_view path, size_t maxBytes)
	{
		I2PControlCertificateLeaf result;
		if (path.empty () || maxBytes == 0 || path.find ('\0') != path.npos) return result;
		const std::string pathString (path);
#ifndef _WIN32
		int flags = O_RDONLY | O_NONBLOCK | O_NOCTTY;
#ifdef O_CLOEXEC
		flags |= O_CLOEXEC;
#endif
#ifdef O_NOFOLLOW
		flags |= O_NOFOLLOW;
#endif
		const int file = ::open (pathString.c_str (), flags);
		if (file < 0)
		{
			if (errno == ENOENT) result.status = I2PControlCertificateLeafStatus::Absent;
			return result;
		}
		auto closeFile = i2p::modern::ScopeExit ([file] () noexcept { ::close (file); });
		struct stat before { };
		if (::fstat (file, &before) != 0 || !IsSafeI2PControlCertificateLeafStat (before, maxBytes)) return result;
		std::vector<char> bytes (maxBytes + 1);
		auto wipe = i2p::modern::ScopeExit ([&bytes] () noexcept { OPENSSL_cleanse (bytes.data (), bytes.size ()); });
		size_t used = 0;
		while (used < bytes.size ())
		{
			const auto count = ::read (file, bytes.data () + used, bytes.size () - used);
			if (count < 0 && errno == EINTR) continue;
			if (count < 0) return result;
			if (count == 0) break;
			used += static_cast<size_t> (count);
		}
		if (used == 0 || used > maxBytes || used != static_cast<size_t> (before.st_size)) return result;
		struct stat after { };
		if (::fstat (file, &after) != 0 || !IsSafeI2PControlCertificateLeafStat (after, maxBytes)
			|| after.st_dev != before.st_dev || after.st_ino != before.st_ino || after.st_size != before.st_size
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
		result.bytes.assign (bytes.data (), used);
		result.status = I2PControlCertificateLeafStatus::Loaded;
		return result;
#else
		const auto widePath = std::filesystem::path (pathString).wstring ();
		const HANDLE file = CreateFileW (widePath.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
			FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (file == INVALID_HANDLE_VALUE)
		{
			const auto error = GetLastError ();
			if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
				result.status = I2PControlCertificateLeafStatus::Absent;
			return result;
		}
		auto closeFile = i2p::modern::ScopeExit ([file] () noexcept { CloseHandle (file); });
		BY_HANDLE_FILE_INFORMATION before { };
		if (GetFileType (file) != FILE_TYPE_DISK || !GetFileInformationByHandle (file, &before)
			|| (before.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
			|| before.nNumberOfLinks != 1 || before.nFileSizeHigh || !before.nFileSizeLow
			|| static_cast<std::uint64_t> (before.nFileSizeLow) > maxBytes || !i2p::fs::IsPrivateLeaseInput (file))
			return result;
		std::vector<char> bytes (maxBytes + 1);
		auto wipe = i2p::modern::ScopeExit ([&bytes] () noexcept { OPENSSL_cleanse (bytes.data (), bytes.size ()); });
		DWORD count = 0;
		if (!ReadFile (file, bytes.data (), static_cast<DWORD> (bytes.size ()), &count, nullptr) || !count
			|| static_cast<std::uint64_t> (count) > maxBytes || count != before.nFileSizeLow)
			return result;
		BY_HANDLE_FILE_INFORMATION after { };
		if (!GetFileInformationByHandle (file, &after) || after.nNumberOfLinks != 1 || after.nFileSizeHigh
			|| after.nFileSizeLow != count
			|| (after.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
			|| before.dwVolumeSerialNumber != after.dwVolumeSerialNumber
			|| before.nFileIndexHigh != after.nFileIndexHigh || before.nFileIndexLow != after.nFileIndexLow
			|| before.dwFileAttributes != after.dwFileAttributes
			|| before.ftCreationTime.dwLowDateTime != after.ftCreationTime.dwLowDateTime
			|| before.ftCreationTime.dwHighDateTime != after.ftCreationTime.dwHighDateTime
			|| before.ftLastWriteTime.dwLowDateTime != after.ftLastWriteTime.dwLowDateTime
			|| before.ftLastWriteTime.dwHighDateTime != after.ftLastWriteTime.dwHighDateTime
			|| !i2p::fs::IsPrivateLeaseInput (file))
			return result;
		result.bytes.assign (bytes.data (), count);
		result.status = I2PControlCertificateLeafStatus::Loaded;
		return result;
#endif
	}

	enum class I2PControlCertificateParseStatus : uint8_t
	{
		Valid = 0,
		InvalidPem,
		Mismatched
	};

	/// Parsed certificate and private key, owning both OpenSSL objects.
	struct I2PControlCertificatePair
	{
		std::unique_ptr<X509, decltype (&X509_free)> certificate { nullptr, &X509_free };
		std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> privateKey { nullptr, &EVP_PKEY_free };
		I2PControlCertificateParseStatus status { I2PControlCertificateParseStatus::InvalidPem };

		explicit operator bool () const noexcept
		{
			return status == I2PControlCertificateParseStatus::Valid && certificate && privateKey;
		}
	};

	inline bool ConsumePEMTrailingWhitespace (BIO * bio) noexcept
	{
		char buffer[64];
		for (;;)
		{
			const long pending = static_cast<long> (BIO_ctrl_pending (bio));
			if (pending == 0) return true;
			if (pending < 0) return false;
			const int count = BIO_read (bio, buffer, static_cast<int> (sizeof (buffer)));
			if (count <= 0) return false;
			for (int i = 0; i < count; ++i)
			{
				const auto ch = static_cast<unsigned char> (buffer[i]);
				if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') return false;
			}
		}
	}

	/*
	 * Parse one certificate PEM and one unencrypted private-key PEM from
	 * bounded memory and classify their relationship. Malformed or
	 * trailing-data input is InvalidPem; two valid PEM objects that fail
	 * X509_check_private_key are Mismatched. The OpenSSL error queue is
	 * drained so a failed probe cannot affect a later diagnostic.
	 */
	inline I2PControlCertificatePair ParseI2PControlCertificatePair (
		std::string_view certificatePem, std::string_view keyPem) noexcept
	{
		I2PControlCertificatePair pair;
		if (certificatePem.empty () || keyPem.empty ()
			|| certificatePem.size () > I2P_CONTROL_CERTIFICATE_PEM_MAX_BYTES
			|| keyPem.size () > I2P_CONTROL_PRIVATE_KEY_PEM_MAX_BYTES)
			return pair;
		ERR_clear_error ();
		std::unique_ptr<BIO, decltype (&BIO_free)> certificateBio (
			BIO_new_mem_buf (certificatePem.data (), static_cast<int> (certificatePem.size ())), &BIO_free);
		std::unique_ptr<BIO, decltype (&BIO_free)> keyBio (
			BIO_new_mem_buf (keyPem.data (), static_cast<int> (keyPem.size ())), &BIO_free);
		if (!certificateBio || !keyBio)
		{
			ERR_clear_error ();
			return pair;
		}
		const auto refusePassword = [] (char *, int, int, void *) { return 0; };
		pair.certificate.reset (PEM_read_bio_X509 (certificateBio.get (), nullptr, nullptr, nullptr));
		pair.privateKey.reset (PEM_read_bio_PrivateKey (keyBio.get (), nullptr, refusePassword, nullptr));
		if (!pair.certificate || !pair.privateKey || !ConsumePEMTrailingWhitespace (certificateBio.get ())
			|| !ConsumePEMTrailingWhitespace (keyBio.get ()))
		{
			pair.certificate.reset ();
			pair.privateKey.reset ();
			ERR_clear_error ();
			return pair;
		}
		if (X509_check_private_key (pair.certificate.get (), pair.privateKey.get ()) != 1)
		{
			pair.certificate.reset ();
			pair.privateKey.reset ();
			pair.status = I2PControlCertificateParseStatus::Mismatched;
			ERR_clear_error ();
			return pair;
		}
		pair.status = I2PControlCertificateParseStatus::Valid;
		ERR_clear_error ();
		return pair;
	}

	inline bool I2PControlCertificatePairValid (std::string_view certificatePem, std::string_view keyPem) noexcept
	{
		return ParseI2PControlCertificatePair (certificatePem, keyPem).status
			== I2PControlCertificateParseStatus::Valid;
	}

	/// Install a validated in-memory pair into an existing TLS context.
	inline bool InstallI2PControlCertificatePair (SSL_CTX * tlsContext, const I2PControlCertificatePair & pair) noexcept
	{
		if (!tlsContext || !pair) return false;
		return SSL_CTX_use_certificate (tlsContext, pair.certificate.get ()) == 1
			&& SSL_CTX_use_PrivateKey (tlsContext, pair.privateKey.get ()) == 1
			&& SSL_CTX_check_private_key (tlsContext) == 1;
	}

	enum class I2PControlCertificateCreateOutcome : uint8_t
	{
		Created = 0,
		ProviderFailure,
		PublicationFailure
	};

	enum class I2PControlCertificateProvisionStatus : uint8_t
	{
		Loaded = 0,
		Created,
		InvalidArtifact,
		PartialArtifact,
		MismatchedPair,
		DelegatedReadOnly,
		ProviderFailure,
		PublicationFailure
	};

	/// Fixed, non-secret diagnostics for the certificate policy. No path,
	/// file content or provider error text is included.
	inline std::string_view I2PControlCertificateProvisionMessage (
		I2PControlCertificateProvisionStatus status) noexcept
	{
		switch (status)
		{
		case I2PControlCertificateProvisionStatus::Loaded:
			return "I2PControl: Using provisioned TLS credentials";
		case I2PControlCertificateProvisionStatus::Created:
			return "I2PControl: Created new TLS credentials";
		case I2PControlCertificateProvisionStatus::InvalidArtifact:
			return "I2PControl: Existing TLS credentials are invalid; refusing to replace them";
		case I2PControlCertificateProvisionStatus::PartialArtifact:
			return "I2PControl: TLS credential pair is incomplete; refusing to replace existing files";
		case I2PControlCertificateProvisionStatus::MismatchedPair:
			return "I2PControl: TLS certificate and private key do not match; refusing to replace them";
		case I2PControlCertificateProvisionStatus::DelegatedReadOnly:
			return "I2PControl: Delegated storage requires provisioned TLS credentials";
		case I2PControlCertificateProvisionStatus::ProviderFailure:
			return "I2PControl: Unable to generate TLS credentials";
		case I2PControlCertificateProvisionStatus::PublicationFailure:
			return "I2PControl: Unable to publish new TLS credentials";
		}
		return "I2PControl: TLS credentials are unavailable";
	}

	/*
	 * Resolve provisioned TLS input. Both existing leaves are validated
	 * and matched without replacement. Only a direct-storage pair with
	 * both leaves absent invokes the creator; the created leaves are
	 * reloaded and validated before success. Any failure wipes both leaf
	 * buffers and leaves existing files untouched.
	 */
	template <typename Creator>
	inline I2PControlCertificateProvisionStatus ResolveI2PControlCertificate (bool delegatedStorage,
		std::string_view certificatePath, std::string_view keyPath, I2PControlCertificateLeaf & certificateLeaf,
		I2PControlCertificateLeaf & keyLeaf, Creator && create)
	{
		using Status = I2PControlCertificateProvisionStatus;
		using LeafStatus = I2PControlCertificateLeafStatus;
		auto fail = [&certificateLeaf, &keyLeaf] (Status status) noexcept
		{
			certificateLeaf.Wipe ();
			keyLeaf.Wipe ();
			return status;
		};
		certificateLeaf.Wipe ();
		keyLeaf.Wipe ();
		if (certificatePath.empty () || keyPath.empty () || certificatePath == keyPath
			|| certificatePath.find ('\0') != certificatePath.npos || keyPath.find ('\0') != keyPath.npos)
			return Status::InvalidArtifact;
		certificateLeaf
			= LoadI2PControlCertificateLeaf (certificatePath, I2P_CONTROL_CERTIFICATE_PEM_MAX_BYTES);
		keyLeaf = LoadI2PControlCertificateLeaf (keyPath, I2P_CONTROL_PRIVATE_KEY_PEM_MAX_BYTES);
		if (certificateLeaf.status == LeafStatus::Invalid || keyLeaf.status == LeafStatus::Invalid)
			return fail (Status::InvalidArtifact);
		const bool certificateAbsent = certificateLeaf.status == LeafStatus::Absent;
		const bool keyAbsent = keyLeaf.status == LeafStatus::Absent;
		if (certificateAbsent != keyAbsent) return fail (Status::PartialArtifact);
		bool created = false;
		if (certificateAbsent)
		{
			if (delegatedStorage) return fail (Status::DelegatedReadOnly);
			const auto outcome = create ();
			if (outcome == I2PControlCertificateCreateOutcome::ProviderFailure) return fail (Status::ProviderFailure);
			if (outcome != I2PControlCertificateCreateOutcome::Created) return fail (Status::PublicationFailure);
			certificateLeaf
				= LoadI2PControlCertificateLeaf (certificatePath, I2P_CONTROL_CERTIFICATE_PEM_MAX_BYTES);
			keyLeaf = LoadI2PControlCertificateLeaf (keyPath, I2P_CONTROL_PRIVATE_KEY_PEM_MAX_BYTES);
			if (certificateLeaf.status != LeafStatus::Loaded || keyLeaf.status != LeafStatus::Loaded)
				return fail (Status::PublicationFailure);
			created = true;
		}
		const auto pair = ParseI2PControlCertificatePair (certificateLeaf.bytes, keyLeaf.bytes);
		if (!pair)
		{
			if (pair.status == I2PControlCertificateParseStatus::InvalidPem)
				return fail (created ? Status::PublicationFailure : Status::InvalidArtifact);
			return fail (Status::MismatchedPair);
		}
		return created ? Status::Created : Status::Loaded;
	}
}
}

#endif
