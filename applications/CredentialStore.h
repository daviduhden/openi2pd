/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: native credential-protection adapters for optional applications.
 */

#pragma once

#include <cstddef>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace i2p::app
{
enum class CredentialStatus
{
	Ok,
	Unavailable,
	NotFound,
	Invalid,
	TooLarge,
	Failed
};

/// Opaque, owner-scoped protected bytes. The container cleanses its storage on
/// destruction; callers never log or render it.
class ProtectedCredential final
{
public:
	ProtectedCredential () = default;
	explicit ProtectedCredential (std::vector<unsigned char> bytes) : m_Bytes (std::move (bytes)) { }
	~ProtectedCredential () { Wipe (); }
	ProtectedCredential (const ProtectedCredential &) = delete;
	ProtectedCredential & operator= (const ProtectedCredential &) = delete;
	ProtectedCredential (ProtectedCredential && other) noexcept : m_Bytes (std::move (other.m_Bytes))
	{
		other.Wipe ();
	}
	ProtectedCredential & operator= (ProtectedCredential && other) noexcept
	{
		if (this != &other)
		{
			Wipe ();
			m_Bytes = std::move (other.m_Bytes);
			other.Wipe ();
		}
		return *this;
	}

	std::span<const unsigned char> Bytes () const noexcept { return m_Bytes; }
	void Wipe () noexcept;

private:
	std::vector<unsigned char> m_Bytes;
};

/// Windows uses DPAPI (CurrentUser scope) for Protect/Unprotect and Windows
/// Credential Manager generic credentials for Store/Load/Erase. Other desktop
/// platforms report Unavailable for DPAPI because they rely on their private
/// file/permission and agent backends; callers must keep their existing policy.
bool CredentialProtectionAvailable () noexcept;
CredentialStatus ProtectWithDpapi (std::span<const unsigned char> plaintext, ProtectedCredential & output) noexcept;
CredentialStatus UnprotectWithDpapi (const ProtectedCredential & input, std::vector<unsigned char> & plaintext) noexcept;

/// Store a bounded secret under a fixed ASCII logical target. The target is
/// namespaced as openi2pd/<target>; no arbitrary target path or shell data is
/// accepted. Secrets stay opaque bytes and are never logged.
CredentialStatus StoreSystemCredential (std::string_view target, std::span<const unsigned char> secret) noexcept;
CredentialStatus LoadSystemCredential (std::string_view target, std::vector<unsigned char> & secret) noexcept;
CredentialStatus EraseSystemCredential (std::string_view target) noexcept;

/// Wipe a byte span without optimizer elision where the platform provides a
/// primitive. Used on failed/consumed credential buffers.
void WipeCredential (std::span<unsigned char> bytes) noexcept;
}
