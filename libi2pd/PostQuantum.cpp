/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: PostQuantum.
 *
 * Implements ML-KEM-512/768/1024 generation, import/export,
 * encapsulation and decapsulation through typed RAII backend owners
 * for OpenSSL EVP and LibreSSL, and initialises the Noise protocol
 * names for the hybrid IK and XK handshakes. Shared secrets and
 * temporary encoded keys are wiped on every failure path, copied keys
 * are rejected, and unsupported parameter sets fail closed.
 *
 */

#include <array>
#include <cstring>
#include <span>
#include <utility>
#include <vector>
#include <mutex>
#include <openssl/crypto.h>
#include "Expected.h"
#include "Log.h"
#include "Modern.h"
#include "PostQuantum.h"

#if OPENSSL_PQ

#ifndef LIBRESSL_VERSION_NUMBER
#include <openssl/param_build.h>
#include <openssl/core_names.h>
#endif

namespace i2p
{
namespace crypto
{
	namespace
	{
		constexpr size_t MLKEM_SHARED_SECRET_LENGTH = 32;

		enum class MLKEMError
		{
			InvalidState,
			InvalidInput,
			OperationFailed,
			LengthMismatch
		};

		using MLKEMResult = i2p::expected<void, MLKEMError>;

		inline MLKEMResult FailMLKEM (MLKEMError error)
		{
			return i2p::unexpected<MLKEMError> (error);
		}

#ifndef LIBRESSL_VERSION_NUMBER
		inline const char * GetMLKEMName (MLKEMTypes type)
		{
			return std::get<0> (MLKEMS.at (static_cast<size_t> (type)));
		}
#endif

		inline size_t GetMLKEMKeyLen (MLKEMTypes type)
		{
			return std::get<1> (MLKEMS.at (static_cast<size_t> (type)));
		}

		inline size_t GetMLKEMCTLen (MLKEMTypes type)
		{
			return std::get<2> (MLKEMS.at (static_cast<size_t> (type)));
		}

#ifdef LIBRESSL_VERSION_NUMBER
		// LibreSSL allocates operation outputs. Always wipe and release
		// them, including when an operation or a subsequent length check
		// fails. Declared before the backend and provider probe so both
		// use the same wiping owner.
		struct MLKEMBuffer
		{
			MLKEMBuffer () = default;
			MLKEMBuffer (const MLKEMBuffer &) = delete;
			MLKEMBuffer & operator= (const MLKEMBuffer &) = delete;
			MLKEMBuffer (MLKEMBuffer && other) noexcept
				: data (other.data)
				, len (other.len)
			{
				other.data = nullptr;
				other.len = 0;
			}
			MLKEMBuffer & operator= (MLKEMBuffer && other) noexcept
			{
				if (this != &other)
				{
					Reset ();
					data = other.data;
					len = other.len;
					other.data = nullptr;
					other.len = 0;
				}
				return *this;
			}
			void Reset () noexcept
			{
				if (data) OPENSSL_cleanse (data, len);
				OPENSSL_free (data);
				data = nullptr;
				len = 0;
			}
			~MLKEMBuffer () { Reset (); }
			uint8_t * data = nullptr;
			size_t len = 0;
		};
#endif

#ifndef LIBRESSL_VERSION_NUMBER
		using EvpPkeyOwner = std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)>;
		using EvpPkeyCtxOwner = std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)>;

		inline EvpPkeyOwner MakeEvpPkeyOwner (EVP_PKEY * pkey = nullptr) noexcept
		{
			return EvpPkeyOwner (pkey, &EVP_PKEY_free);
		}

		inline EvpPkeyCtxOwner MakeEvpPkeyCtxOwner (EVP_PKEY_CTX * ctx = nullptr) noexcept
		{
			return EvpPkeyCtxOwner (ctx, &EVP_PKEY_CTX_free);
		}

		/// OpenSSL provider key owner for one parameter set. All backend
		/// pointers live in unique_ptr owners with the matching OpenSSL
		/// deleters; copying is rejected and moving transfers ownership.
		class OpenSSLKeyBackend
		{
		public:
			explicit OpenSSLKeyBackend (MLKEMTypes type) noexcept
				: m_Type (type)
			{
			}
			OpenSSLKeyBackend (const OpenSSLKeyBackend &) = delete;
			OpenSSLKeyBackend & operator= (const OpenSSLKeyBackend &) = delete;
			OpenSSLKeyBackend (OpenSSLKeyBackend &&) noexcept = default;
			OpenSSLKeyBackend & operator= (OpenSSLKeyBackend &&) noexcept = default;

			void Reset () noexcept { m_Pkey.reset (); }

			MLKEMResult Generate ()
			{
				Reset ();
				m_Pkey = MakeEvpPkeyOwner (
					EVP_PKEY_Q_keygen (nullptr, nullptr, GetMLKEMName (m_Type)));
				if (!m_Pkey) return FailMLKEM (MLKEMError::OperationFailed);
				return {};
			}

			MLKEMResult ExportPublicKey (std::span<uint8_t> out) const
			{
				if (!m_Pkey) return FailMLKEM (MLKEMError::InvalidState);
				if (out.empty ()) return FailMLKEM (MLKEMError::InvalidInput);
				size_t length = 0;
				if (EVP_PKEY_get_octet_string_param (m_Pkey.get (), OSSL_PKEY_PARAM_PUB_KEY,
						out.data (), out.size (), &length)
					!= 1)
					return FailMLKEM (MLKEMError::OperationFailed);
				if (length != out.size ()) return FailMLKEM (MLKEMError::LengthMismatch);
				return {};
			}

			MLKEMResult ImportPublicKey (std::span<const uint8_t> pub)
			{
				Reset ();
				if (pub.empty ()) return FailMLKEM (MLKEMError::InvalidInput);
				OSSL_PARAM params[] = { OSSL_PARAM_octet_string (OSSL_PKEY_PARAM_PUB_KEY,
											   const_cast<uint8_t *> (pub.data ()), pub.size ()),
					OSSL_PARAM_END };
				auto ctx = MakeEvpPkeyCtxOwner (
					EVP_PKEY_CTX_new_from_name (nullptr, GetMLKEMName (m_Type), nullptr));
				if (!ctx || EVP_PKEY_fromdata_init (ctx.get ()) != 1)
					return FailMLKEM (MLKEMError::OperationFailed);
				EVP_PKEY * raw = nullptr;
				const bool ok
					= EVP_PKEY_fromdata (ctx.get (), &raw, OSSL_KEYMGMT_SELECT_PUBLIC_KEY, params) == 1;
				auto candidate = MakeEvpPkeyOwner (raw);
				if (!ok || !candidate) return FailMLKEM (MLKEMError::OperationFailed);
				m_Pkey = std::move (candidate);
				return {};
			}

			MLKEMResult Encaps (std::span<uint8_t> ciphertext, std::span<uint8_t> shared) const
			{
				if (!m_Pkey) return FailMLKEM (MLKEMError::InvalidState);
				auto ctx = MakeEvpPkeyCtxOwner (
					EVP_PKEY_CTX_new_from_pkey (nullptr, m_Pkey.get (), nullptr));
				if (!ctx || EVP_PKEY_encapsulate_init (ctx.get (), nullptr) != 1)
					return FailMLKEM (MLKEMError::OperationFailed);
				size_t cipherTextLength = ciphertext.size ();
				size_t sharedLength = shared.size ();
				if (EVP_PKEY_encapsulate (ctx.get (), ciphertext.data (), &cipherTextLength,
						shared.data (), &sharedLength)
					!= 1)
					return FailMLKEM (MLKEMError::OperationFailed);
				if (cipherTextLength != ciphertext.size ())
					return FailMLKEM (MLKEMError::LengthMismatch);
				if (sharedLength != shared.size ()) return FailMLKEM (MLKEMError::LengthMismatch);
				return {};
			}

			MLKEMResult Decaps (std::span<const uint8_t> ciphertext, std::span<uint8_t> shared) const
			{
				if (!m_Pkey) return FailMLKEM (MLKEMError::InvalidState);
				auto ctx = MakeEvpPkeyCtxOwner (
					EVP_PKEY_CTX_new_from_pkey (nullptr, m_Pkey.get (), nullptr));
				if (!ctx || EVP_PKEY_decapsulate_init (ctx.get (), nullptr) != 1)
					return FailMLKEM (MLKEMError::OperationFailed);
				size_t sharedLength = shared.size ();
				if (EVP_PKEY_decapsulate (ctx.get (), shared.data (), &sharedLength,
						ciphertext.data (), ciphertext.size ())
					!= 1)
					return FailMLKEM (MLKEMError::OperationFailed);
				if (sharedLength != shared.size ()) return FailMLKEM (MLKEMError::LengthMismatch);
				return {};
			}

		private:
			MLKEMTypes m_Type;
			EvpPkeyOwner m_Pkey { nullptr, &EVP_PKEY_free };
		};
#else
		using MlkemPrivateKeyOwner
			= std::unique_ptr<MLKEM_private_key, decltype (&MLKEM_private_key_free)>;
		using MlkemPublicKeyOwner
			= std::unique_ptr<MLKEM_public_key, decltype (&MLKEM_public_key_free)>;

		inline MlkemPrivateKeyOwner MakeMlkemPrivateKeyOwner (MLKEM_private_key * key = nullptr) noexcept
		{
			return MlkemPrivateKeyOwner (key, &MLKEM_private_key_free);
		}

		inline MlkemPublicKeyOwner MakeMlkemPublicKeyOwner (MLKEM_public_key * key = nullptr) noexcept
		{
			return MlkemPublicKeyOwner (key, &MLKEM_public_key_free);
		}

		inline int GetLibreSSLRank (MLKEMTypes type) noexcept
		{
			switch (type)
			{
			case eMLKEM768: return MLKEM768_RANK;
			case eMLKEM1024: return MLKEM1024_RANK;
			default: return 0; // ML-KEM-512 has no LibreSSL rank.
			}
		}

		/// LibreSSL key owner for one parameter set. Both key handles and
		/// every operation output use RAII owners with the matching
		/// LibreSSL deleters; copying is rejected and moving transfers
		/// ownership.
		class LibreSSLKeyBackend
		{
		public:
			explicit LibreSSLKeyBackend (MLKEMTypes type) noexcept
				: m_Type (type)
				, m_Rank (GetLibreSSLRank (type))
			{
			}
			LibreSSLKeyBackend (const LibreSSLKeyBackend &) = delete;
			LibreSSLKeyBackend & operator= (const LibreSSLKeyBackend &) = delete;
			LibreSSLKeyBackend (LibreSSLKeyBackend &&) noexcept = default;
			LibreSSLKeyBackend & operator= (LibreSSLKeyBackend &&) noexcept = default;

			void Reset () noexcept
			{
				m_PrivateKey.reset ();
				m_PublicKey.reset ();
			}

			MLKEMResult Generate ()
			{
				Reset ();
				if (!m_Rank) return FailMLKEM (MLKEMError::InvalidState);
				MLKEMBuffer pub;
				auto privateKey = MakeMlkemPrivateKeyOwner (MLKEM_private_key_new (m_Rank));
				auto publicKey = MakeMlkemPublicKeyOwner (MLKEM_public_key_new (m_Rank));
				if (!privateKey || !publicKey) return FailMLKEM (MLKEMError::OperationFailed);
				// No seed is needed: LibreSSL wipes its temporary seed internally.
				if (MLKEM_generate_key (privateKey.get (), &pub.data, &pub.len, nullptr, nullptr) != 1
					|| pub.len != GetMLKEMKeyLen (m_Type)
					|| MLKEM_public_from_private (privateKey.get (), publicKey.get ()) != 1)
					return FailMLKEM (MLKEMError::OperationFailed);
				m_PrivateKey = std::move (privateKey);
				m_PublicKey = std::move (publicKey);
				return {};
			}

			MLKEMResult ExportPublicKey (std::span<uint8_t> out) const
			{
				if (!m_PublicKey) return FailMLKEM (MLKEMError::InvalidState);
				if (out.empty ()) return FailMLKEM (MLKEMError::InvalidInput);
				MLKEMBuffer encoded;
				if (MLKEM_marshal_public_key (m_PublicKey.get (), &encoded.data, &encoded.len) != 1)
					return FailMLKEM (MLKEMError::OperationFailed);
				if (encoded.len != out.size ()) return FailMLKEM (MLKEMError::LengthMismatch);
				std::memcpy (out.data (), encoded.data, out.size ());
				return {};
			}

			MLKEMResult ImportPublicKey (std::span<const uint8_t> pub)
			{
				Reset ();
				if (!m_Rank) return FailMLKEM (MLKEMError::InvalidState);
				if (pub.empty ()) return FailMLKEM (MLKEMError::InvalidInput);
				auto publicKey = MakeMlkemPublicKeyOwner (MLKEM_public_key_new (m_Rank));
				if (!publicKey) return FailMLKEM (MLKEMError::OperationFailed);
				if (MLKEM_parse_public_key (publicKey.get (), pub.data (), pub.size ()) != 1)
					return FailMLKEM (MLKEMError::OperationFailed);
				m_PublicKey = std::move (publicKey);
				return {};
			}

			MLKEMResult Encaps (std::span<uint8_t> ciphertext, std::span<uint8_t> shared) const
			{
				if (!m_PublicKey) return FailMLKEM (MLKEMError::InvalidState);
				MLKEMBuffer ct, secret;
				if (MLKEM_encap (m_PublicKey.get (), &ct.data, &ct.len, &secret.data, &secret.len)
					!= 1)
					return FailMLKEM (MLKEMError::OperationFailed);
				if (ct.len != ciphertext.size ()) return FailMLKEM (MLKEMError::LengthMismatch);
				if (secret.len != shared.size ()) return FailMLKEM (MLKEMError::LengthMismatch);
				std::memcpy (ciphertext.data (), ct.data, ciphertext.size ());
				std::memcpy (shared.data (), secret.data, shared.size ());
				return {};
			}

			MLKEMResult Decaps (std::span<const uint8_t> ciphertext, std::span<uint8_t> shared) const
			{
				if (!m_PrivateKey) return FailMLKEM (MLKEMError::InvalidState);
				MLKEMBuffer secret;
				if (MLKEM_decap (m_PrivateKey.get (), ciphertext.data (), ciphertext.size (),
						&secret.data, &secret.len)
					!= 1)
					return FailMLKEM (MLKEMError::OperationFailed);
				// Success includes implicit rejection. The following Noise AEAD
				// authentication detects an invalid, correctly sized ciphertext.
				if (secret.len != shared.size ()) return FailMLKEM (MLKEMError::LengthMismatch);
				std::memcpy (shared.data (), secret.data, shared.size ());
				return {};
			}

		private:
			MLKEMTypes m_Type;
			int m_Rank;
			MlkemPrivateKeyOwner m_PrivateKey { nullptr, &MLKEM_private_key_free };
			MlkemPublicKeyOwner m_PublicKey { nullptr, &MLKEM_public_key_free };
		};
#endif

#ifndef LIBRESSL_VERSION_NUMBER
		using BackendKey = OpenSSLKeyBackend;
#else
		using BackendKey = LibreSSLKeyBackend;
#endif

		// One cached provider probe per parameter set. Probe keys are
		// generated only to prove that the provider implements the algorithm;
		// they are released immediately and never used as protocol key
		// material.
		struct MLKEMProviderProbe
		{
			std::once_flag flag;
			bool supported = false;
		};

		std::array<MLKEMProviderProbe, MLKEMS.size ()> g_MLKEMProviderProbes { };

#ifndef LIBRESSL_VERSION_NUMBER
		bool ProbeOpenSSLMLKEMProvider (size_t index)
		{
			const size_t keyLength = std::get<1> (MLKEMS[index]);
			const size_t cipherTextLength = std::get<2> (MLKEMS[index]);
			auto ctx = MakeEvpPkeyCtxOwner (
				EVP_PKEY_CTX_new_from_name (nullptr, std::get<0> (MLKEMS[index]), nullptr));
			if (!ctx) return false;
			EVP_PKEY * rawPkey = nullptr;
			const bool keygenOk
				= EVP_PKEY_keygen_init (ctx.get ()) > 0 && EVP_PKEY_keygen (ctx.get (), &rawPkey) > 0;
			auto pkey = MakeEvpPkeyOwner (rawPkey);
			if (!keygenOk || !pkey) return false;
			// Also confirm the provider returns the wire size this build
			// expects, so a mismatched alias cannot be advertised.
			size_t publicKeyLength = 0;
			if (EVP_PKEY_get_octet_string_param (pkey.get (), OSSL_PKEY_PARAM_PUB_KEY, nullptr, 0,
					&publicKeyLength)
					!= 1
				|| publicKeyLength != keyLength)
				return false;
			// Key generation alone is not interoperability: a provider may
			// expose keymgmt but fail the KEM operation. Exercise one
			// encapsulate/decapsulate round trip before advertising a
			// hybrid version.
			std::vector<uint8_t> cipherText (cipherTextLength);
			std::array<uint8_t, MLKEM_SHARED_SECRET_LENGTH> encapsulated { }, decapsulated { };
			[[maybe_unused]] auto wipeProbeSecrets = i2p::modern::ScopeExit (
				[&encapsulated, &decapsulated] () noexcept
				{
					OPENSSL_cleanse (encapsulated.data (), encapsulated.size ());
					OPENSSL_cleanse (decapsulated.data (), decapsulated.size ());
				});
			auto kem = MakeEvpPkeyCtxOwner (
				EVP_PKEY_CTX_new_from_pkey (nullptr, pkey.get (), nullptr));
			size_t ctLen = cipherText.size ();
			size_t encLen = encapsulated.size ();
			size_t decLen = decapsulated.size ();
			if (!kem || EVP_PKEY_encapsulate_init (kem.get (), nullptr) != 1
				|| EVP_PKEY_encapsulate (kem.get (), cipherText.data (), &ctLen,
					   encapsulated.data (), &encLen)
					!= 1
				|| ctLen != cipherText.size () || encLen != encapsulated.size ())
				return false;
			if (EVP_PKEY_decapsulate_init (kem.get (), nullptr) != 1
				|| EVP_PKEY_decapsulate (kem.get (), decapsulated.data (), &decLen,
					   cipherText.data (), ctLen)
					!= 1
				|| decLen != decapsulated.size ())
				return false;
			return CRYPTO_memcmp (encapsulated.data (), decapsulated.data (), encLen) == 0;
		}
#else
		bool ProbeLibreSSLMLKEMProvider (size_t index)
		{
			// LibreSSL has no provider interface; mirror the OpenSSL round trip
			// through the rank-specific API: generate, marshal/parse the public
			// key, then encapsulate and decapsulate while comparing the shared
			// secrets. Key generation alone would advertise a parameter set
			// whose KEM operation is broken. ML-KEM-512 has no rank in the
			// supported LibreSSL API and stays unsupported.
			const int rank = GetLibreSSLRank (static_cast<MLKEMTypes> (index));
			if (!rank) return false;
			const size_t keyLength = std::get<1> (MLKEMS[index]);
			const size_t cipherTextLength = std::get<2> (MLKEMS[index]);
			auto privateKey = MakeMlkemPrivateKeyOwner (MLKEM_private_key_new (rank));
			auto publicKey = MakeMlkemPublicKeyOwner (MLKEM_public_key_new (rank));
			auto importedKey = MakeMlkemPublicKeyOwner (MLKEM_public_key_new (rank));
			if (!privateKey || !publicKey || !importedKey) return false;
			MLKEMBuffer generated, marshalled, cipherText, encapsulated, decapsulated;
			if (MLKEM_generate_key (privateKey.get (), &generated.data, &generated.len, nullptr, nullptr)
					!= 1
				|| generated.len != keyLength
				|| MLKEM_public_from_private (privateKey.get (), publicKey.get ()) != 1)
				return false;
			if (MLKEM_marshal_public_key (publicKey.get (), &marshalled.data, &marshalled.len) != 1
				|| marshalled.len != keyLength
				|| MLKEM_parse_public_key (importedKey.get (), marshalled.data, marshalled.len) != 1)
				return false;
			if (MLKEM_encap (importedKey.get (), &cipherText.data, &cipherText.len,
					&encapsulated.data, &encapsulated.len)
					!= 1
				|| cipherText.len != cipherTextLength
				|| encapsulated.len != MLKEM_SHARED_SECRET_LENGTH)
				return false;
			if (MLKEM_decap (privateKey.get (), cipherText.data, cipherText.len,
					&decapsulated.data, &decapsulated.len)
					!= 1
				|| decapsulated.len != MLKEM_SHARED_SECRET_LENGTH)
				return false;
			// MLKEMBuffer wipes every buffer above on scope exit.
			return CRYPTO_memcmp (encapsulated.data, decapsulated.data, MLKEM_SHARED_SECRET_LENGTH) == 0;
		}
#endif

		bool ProbeMLKEMProvider (size_t index)
		{
			if (index >= MLKEMS.size ()) return false;
#ifndef LIBRESSL_VERSION_NUMBER
			return ProbeOpenSSLMLKEMProvider (index);
#else
			return ProbeLibreSSLMLKEMProvider (index);
#endif
		}
	} // namespace

	bool IsMLKEMSupported (i2p::data::CryptoKeyType type)
	{
		const size_t keyLength = GetMLKEMPublicKeyLen (type);
		if (!keyLength) return false;
		const size_t index = type - i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD - 1;
		if (index >= g_MLKEMProviderProbes.size ()) return false;
		auto & probe = g_MLKEMProviderProbes[index];
		std::call_once (probe.flag, [&probe, index] () { probe.supported = ProbeMLKEMProvider (index); });
		return probe.supported;
	}

	bool CanPublishPQ (int version)
	{
		switch (version)
		{
		case 3: return IsMLKEMSupported (i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD);
		case 4: return IsMLKEMSupported (i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD);
		case 5: return IsMLKEMSupported (i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD);
		default: return false;
		}
	}

	int HighestSupportedPQVersion (int requested, int maximum)
	{
		const int start = requested < maximum ? requested : maximum;
		for (int version = start; version >= 3; --version)
			if (CanPublishPQ (version)) return version;
		return 0;
	}

	struct MLKEMKeys::Impl
	{
		explicit Impl (MLKEMTypes type)
			: backend (type)
		{
		}

		BackendKey backend;
	};

	MLKEMKeys::MLKEMKeys (MLKEMTypes type)
		: m_Impl (std::make_unique<Impl> (type))
		, m_Type (type)
		, m_KeyLen (GetMLKEMKeyLen (type))
		, m_CTLen (GetMLKEMCTLen (type))
	{
	}

	MLKEMKeys::~MLKEMKeys () noexcept = default;

	MLKEMKeys::MLKEMKeys (MLKEMKeys && other) noexcept
		: m_Impl (std::move (other.m_Impl))
		, m_Type (other.m_Type)
		, m_KeyLen (other.m_KeyLen)
		, m_CTLen (other.m_CTLen)
	{
	}

	MLKEMKeys & MLKEMKeys::operator= (MLKEMKeys && other) noexcept
	{
		if (this != &other)
		{
			m_Impl = std::move (other.m_Impl);
			m_Type = other.m_Type;
			m_KeyLen = other.m_KeyLen;
			m_CTLen = other.m_CTLen;
		}
		return *this;
	}

	void MLKEMKeys::Reset () noexcept
	{
		if (m_Impl) m_Impl->backend.Reset ();
	}

	bool MLKEMKeys::GenerateKeys ()
	{
		if (!m_Impl) m_Impl = std::make_unique<Impl> (m_Type);
		if (m_Impl && m_Impl->backend.Generate ()) return true;
		if (m_Impl) m_Impl->backend.Reset ();
		LogPrint (eLogError, "MLKEM: Failed to generate keys");
		return false;
	}

	bool MLKEMKeys::GetPublicKey (uint8_t * pub) const
	{
		if (!pub)
		{
			LogPrint (eLogError, "MLKEM: null public key output buffer");
			return false;
		}
		return GetPublicKey (std::span<uint8_t> (pub, m_KeyLen));
	}

	bool MLKEMKeys::GetPublicKey (std::span<uint8_t> pub) const
	{
		if (pub.size () < m_KeyLen)
		{
			LogPrint (eLogError, "MLKEM: public key output buffer too small");
			return false;
		}
		if (!m_Impl || !m_Impl->backend.ExportPublicKey (pub.first (m_KeyLen)))
		{
			LogPrint (eLogError, "MLKEM: Failed to export public key");
			return false;
		}
		return true;
	}

	bool MLKEMKeys::SetPublicKey (const uint8_t * pub)
	{
		if (!pub)
		{
			Reset ();
			LogPrint (eLogError, "MLKEM: null public key input buffer");
			return false;
		}
		return SetPublicKey (std::span<const uint8_t> (pub, m_KeyLen));
	}

	bool MLKEMKeys::SetPublicKey (std::span<const uint8_t> pub)
	{
		if (!m_Impl) m_Impl = std::make_unique<Impl> (m_Type);
		if (pub.size () != m_KeyLen)
		{
			m_Impl->backend.Reset ();
			LogPrint (eLogError, "MLKEM: Failed to parse public key");
			return false;
		}
		if (!m_Impl->backend.ImportPublicKey (pub))
		{
			m_Impl->backend.Reset ();
			LogPrint (eLogError, "MLKEM: Failed to parse public key");
			return false;
		}
		return true;
	}

	bool MLKEMKeys::Encaps (uint8_t * ciphertext, uint8_t * shared)
	{
		if (!ciphertext || !shared)
		{
			if (shared) OPENSSL_cleanse (shared, MLKEM_SHARED_SECRET_LENGTH);
			LogPrint (eLogError, "MLKEM: null encapsulation buffer");
			return false;
		}
		return Encaps (std::span<uint8_t> (ciphertext, m_CTLen),
			std::span<uint8_t> (shared, MLKEM_SHARED_SECRET_LENGTH));
	}

	bool MLKEMKeys::Encaps (std::span<uint8_t> ciphertext, std::span<uint8_t> shared)
	{
		if (ciphertext.size () != m_CTLen || shared.size () != MLKEM_SHARED_SECRET_LENGTH)
		{
			if (!shared.empty ()) OPENSSL_cleanse (shared.data (), shared.size ());
			LogPrint (eLogError, "MLKEM: invalid encapsulation buffer");
			return false;
		}
		if (m_Impl && m_Impl->backend.Encaps (ciphertext, shared)) return true;
		OPENSSL_cleanse (shared.data (), shared.size ());
		LogPrint (eLogError, "MLKEM: Encapsulation failed");
		return false;
	}

	bool MLKEMKeys::Decaps (const uint8_t * ciphertext, uint8_t * shared)
	{
		if (!ciphertext || !shared)
		{
			if (shared) OPENSSL_cleanse (shared, MLKEM_SHARED_SECRET_LENGTH);
			LogPrint (eLogError, "MLKEM: null decapsulation buffer");
			return false;
		}
		return Decaps (std::span<const uint8_t> (ciphertext, m_CTLen),
			std::span<uint8_t> (shared, MLKEM_SHARED_SECRET_LENGTH));
	}

	bool MLKEMKeys::Decaps (std::span<const uint8_t> ciphertext, std::span<uint8_t> shared)
	{
		if (ciphertext.size () != m_CTLen || shared.size () != MLKEM_SHARED_SECRET_LENGTH)
		{
			if (!shared.empty ()) OPENSSL_cleanse (shared.data (), shared.size ());
			LogPrint (eLogError, "MLKEM: invalid decapsulation buffer");
			return false;
		}
		if (m_Impl && m_Impl->backend.Decaps (ciphertext, shared)) return true;
		OPENSSL_cleanse (shared.data (), shared.size ());
		LogPrint (eLogError, "MLKEM: Decapsulation failed");
		return false;
	}

	std::unique_ptr<MLKEMKeys> CreateMLKEMKeys (i2p::data::CryptoKeyType type)
	{
		if (!IsMLKEMSupported (type)) return nullptr;
		return std::make_unique<MLKEMKeys> ((MLKEMTypes)(type - i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD - 1));
	}

	static constexpr std::array NoiseIKInitMLKEMKeys
		= { std::make_pair (
				std::array<uint8_t, 32> { 0xb0, 0x8f, 0xb1, 0x73, 0x92, 0x66, 0xc9, 0x90, 0x45, 0x7f, 0xdd, 0xc6, 0x4e,
					0x55, 0x40, 0xd8, 0x0a, 0x37, 0x99, 0x06, 0x92, 0x2a, 0x78, 0xc4, 0xb1, 0xef, 0x86, 0x06, 0xd0,
					0x15, 0x9f, 0x4d }, // SHA256("Noise_IKhfselg2_25519+MLKEM512_ChaChaPoly_SHA256")
				std::array<uint8_t, 32> { 0x95, 0x8d, 0xf6, 0x6c, 0x95, 0xce, 0xa9, 0xf7, 0x42, 0xfc, 0xfa, 0x62, 0x71,
					0x36, 0x1e, 0xa7, 0xdc, 0x7a, 0xc0, 0x75, 0x01, 0xcf, 0xf9, 0xfc, 0x9f, 0xdb, 0x4c, 0x68, 0x3a,
					0x53, 0x49, 0xeb } // SHA256 (first)
				),
			  std::make_pair (
				  std::array<uint8_t, 32> { 0x36, 0x03, 0x90, 0x2d, 0xf9, 0xa2, 0x2a, 0x5e, 0xc9, 0x3d, 0xdb, 0x8f,
					  0xa8, 0x1b, 0xdb, 0x4b, 0xae, 0x9d, 0x93, 0x9c, 0xdf, 0xaf, 0xde, 0x55, 0x49, 0x13, 0xfe, 0x98,
					  0xf8, 0x4a, 0xd4, 0xbd }, // SHA256("Noise_IKhfselg2_25519+MLKEM768_ChaChaPoly_SHA256")
				  std::array<uint8_t, 32> { 0x15, 0x44, 0x89, 0xbf, 0x30, 0xf0, 0xc9, 0x77, 0x66, 0x10, 0xcb, 0xb1,
					  0x57, 0x3f, 0xab, 0x68, 0x79, 0x57, 0x39, 0x57, 0x0a, 0xe7, 0xc0, 0x31, 0x8a, 0xa2, 0x96, 0xef,
					  0xbf, 0xa9, 0x6a, 0xbb } // SHA256 (first)
				  ),
			  std::make_pair (
				  std::array<uint8_t, 32> { 0x86, 0xa5, 0x36, 0x44, 0xc6, 0x12, 0xd5, 0x71, 0xa1, 0x2d, 0xd8, 0xb6,
					  0x0a, 0x00, 0x9f, 0x2c, 0x1a, 0xa8, 0x7d, 0x22, 0xa4, 0xff, 0x2b, 0xcd, 0x61, 0x34, 0x97, 0x6d,
					  0xa1, 0x49, 0xeb, 0x4a }, // SHA256("Noise_IKhfselg2_25519+MLKEM1024_ChaChaPoly_SHA256")
				  std::array<uint8_t, 32> { 0x42, 0x0d, 0xc2, 0x1c, 0x7b, 0x18, 0x61, 0xb7, 0x4a, 0x04, 0x3d, 0xae,
					  0x0f, 0xdc, 0xf2, 0x71, 0xb9, 0xba, 0x19, 0xbb, 0xbd, 0x5f, 0xd4, 0x9c, 0x3f, 0x4b, 0x01, 0xed,
					  0x6d, 0x13, 0x1d, 0xa2 } // SHA256 (first)
				  ) };

	bool InitNoiseIKStateMLKEM (NoiseSymmetricState & state, i2p::data::CryptoKeyType type, const uint8_t * pub)
	{
		if (!pub || type <= i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD
			|| type - i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD > (int)NoiseIKInitMLKEMKeys.size ())
		{
			LogPrint (eLogError, "Noise: unsupported ML-KEM IK key type ", (int)type);
			OPENSSL_cleanse (state.m_CK, sizeof (state.m_CK));
			memset (state.m_H, 0, sizeof (state.m_H));
			state.m_N = 0;
			return false;
		}
		auto ind = type - i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD - 1;
		state.Init (NoiseIKInitMLKEMKeys[ind].first.data (), NoiseIKInitMLKEMKeys[ind].second.data (), pub);
		return true;
	}

	static constexpr std::array NoiseXKInitMLKEMKeys
		= { std::make_pair (
				std::array<uint8_t, 32> { 0xf9, 0x9f, 0x6c, 0x60, 0xea, 0x06, 0x78, 0x7f, 0x8d, 0xc2, 0x3f, 0xa3, 0xe9,
					0xf7, 0xc0, 0xa5, 0x34, 0x77, 0x10, 0xc1, 0x1d, 0x99, 0xe0, 0xe9, 0x9c, 0xe3, 0x90, 0x2b, 0x92,
					0x32, 0x07, 0x20 }, // SHA256("Noise_XKhfsaesobfse+hs2+hs3_25519+MLKEM512_ChaChaPoly_SHA256")
				std::array<uint8_t, 32> { 0x6a, 0xc4, 0x2c, 0xd8, 0x31, 0xeb, 0xd3, 0x0c, 0xdf, 0x90, 0x2e, 0x67, 0xf4,
					0x66, 0x39, 0xab, 0x85, 0xcf, 0xac, 0x0f, 0x77, 0xba, 0x79, 0x58, 0x61, 0xe9, 0x56, 0x97, 0x44,
					0x99, 0xad, 0xe1 } // SHA256 (first)
				),
			  std::make_pair (std::array<uint8_t, 32> { 0xb9, 0xc3, 0x44, 0x56, 0x11, 0xcc, 0x80, 0xec, 0xca, 0x15,
								  0xde, 0x37, 0xa4, 0x1a, 0xb6, 0xc6, 0xfb, 0x59, 0xdb, 0x83, 0xeb, 0x1e, 0x9d, 0x7e,
								  0x27, 0x63, 0xa8, 0xa5, 0x34, 0xec, 0x53,
								  0xd1 }, // SHA256("Noise_XKhfsaesobfse+hs2+hs3_25519+MLKEM768_ChaChaPoly_SHA256")
				  std::array<uint8_t, 32> { 0x0b, 0xcd, 0x38, 0xaf, 0xcf, 0xb7, 0xaa, 0xeb, 0x25, 0x73, 0xb8, 0x4f,
					  0x74, 0x83, 0x02, 0x94, 0x8b, 0x53, 0xf5, 0x42, 0xce, 0x3f, 0x23, 0xdc, 0xcc, 0x9a, 0xe9, 0xb0,
					  0x21, 0xab, 0x48, 0xff } // SHA256 (first)
				  ),
			  std::make_pair (std::array<uint8_t, 32> { 0x97, 0xe6, 0x8d, 0x27, 0x49, 0x41, 0x50, 0xea, 0x80, 0x54,
								  0x8e, 0x73, 0x04, 0x45, 0x3f, 0x61, 0x29, 0xbc, 0x07, 0x8b, 0x14, 0x05, 0x13, 0xbe,
								  0x9a, 0x55, 0xb2, 0x07, 0xa2, 0xda, 0x37,
								  0x0c }, // SHA256("Noise_XKhfsaesobfse+hs2+hs3_25519+MLKEM1024_ChaChaPoly_SHA256")
				  std::array<uint8_t, 32> { 0x59, 0x50, 0x1a, 0x59, 0x87, 0x82, 0x65, 0x55, 0x58, 0x09, 0x9b, 0xec,
					  0xab, 0x2a, 0x64, 0x1d, 0xf1, 0x7b, 0xca, 0xe7, 0xb3, 0x5d, 0x6d, 0xa7, 0x8c, 0x6e, 0x79, 0x7e,
					  0xab, 0xf3, 0x57, 0x3f } // SHA256 (first)
				  ) };

	bool InitNoiseXKStateMLKEM (NoiseSymmetricState & state, i2p::data::CryptoKeyType type, const uint8_t * pub)
	{
		if (!pub || type <= i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD
			|| type - i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD > (int)NoiseXKInitMLKEMKeys.size ())
		{
			LogPrint (eLogError, "Noise: unsupported ML-KEM XK key type ", (int)type);
			OPENSSL_cleanse (state.m_CK, sizeof (state.m_CK));
			memset (state.m_H, 0, sizeof (state.m_H));
			state.m_N = 0;
			return false;
		}
		auto ind = type - i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD - 1;
		state.Init (NoiseXKInitMLKEMKeys[ind].first.data (), NoiseXKInitMLKEMKeys[ind].second.data (), pub);
		return true;
	}

	static constexpr std::array NoiseXKInitMLKEMKeys1 = {
		std::make_pair (
			std::array<uint8_t, 32> { 0x16, 0x22, 0x45, 0x4d, 0xbe, 0xa3, 0xf7, 0x7b, 0xcf, 0x5a, 0x0b, 0x60, 0xf8,
				0x56, 0xe0, 0x54, 0xa6, 0x79, 0x72, 0x74, 0x2a, 0xb7, 0x1a, 0xdf, 0x39, 0x38, 0x7d, 0x35, 0xf8, 0x90,
				0x41, 0x68 }, // SHA256("Noise_XKhfschaobfse+hs1+hs2+hs3_25519+MLKEM512_ChaChaPoly_SHA256")
			std::array<uint8_t, 32> { 0xb1, 0x84, 0xaf, 0x89, 0xb5, 0xd2, 0x7f, 0xbd, 0xa4, 0x62, 0xbe, 0x35, 0xa4,
				0xc0, 0x17, 0x77, 0xfb, 0x70, 0xc7, 0x39, 0x28, 0x72, 0xcf, 0x74, 0x4a, 0xbf, 0x3c, 0xc5, 0xb8, 0x6c,
				0xaf, 0xcf } // SHA256 (first)
			),
		std::make_pair (
			std::array<uint8_t, 32> { 0x06, 0x45, 0x8d, 0x7f, 0x4a, 0x0e, 0x53, 0xd3, 0x7b, 0xdb, 0xbb, 0x74, 0x77,
				0x99, 0xa1, 0x04, 0xc7, 0x52, 0x00, 0x0b, 0xe0, 0xd1, 0x2a, 0x83, 0x03, 0x7b, 0xe3, 0xd1, 0xdb, 0x77,
				0xf2, 0x90 }, // SHA256("Noise_XKhfschaobfse+hs1+hs2+hs3_25519+MLKEM768_ChaChaPoly_SHA256")
			std::array<uint8_t, 32> { 0xd6, 0xae, 0x20, 0x15, 0x44, 0x5f, 0x61, 0xa5, 0xa7, 0xe2, 0x87, 0xcf, 0x64,
				0xe0, 0x0c, 0xcc, 0x97, 0xeb, 0xea, 0x1c, 0x5d, 0xd0, 0x8c, 0x26, 0x34, 0x32, 0x06, 0xf5, 0x5e, 0x28,
				0xad, 0x12 } // SHA256 (first)
			)
		// no ML-KEM-1024
	};

	bool InitNoiseXKStateMLKEM1 (NoiseSymmetricState & state, i2p::data::CryptoKeyType type, const uint8_t * pub)
	{
		if (!pub || type <= i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD
			|| type - i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD > (int)NoiseXKInitMLKEMKeys1.size ())
		{
			LogPrint (eLogError, "Noise: unsupported ML-KEM SSU2 key type ", (int)type);
			OPENSSL_cleanse (state.m_CK, sizeof (state.m_CK));
			memset (state.m_H, 0, sizeof (state.m_H));
			state.m_N = 0;
			return false;
		}
		auto ind = type - i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD - 1;
		state.Init (NoiseXKInitMLKEMKeys1[ind].first.data (), NoiseXKInitMLKEMKeys1[ind].second.data (), pub);
		return true;
	}
}
}
#endif
