/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional OTRv3 provider for the standalone IRC client.
 */

#pragma once

#include "Session.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace openi2pd::irc
{
/// Creation requires explicit operator confirmation for a new profile.
enum class OtrIdentity { Load, CreateConfirmed };

/// One account on one I2P service. Keep the provider alive until its
/// Session is destroyed. Serialize all libotr work on the same thread,
/// including Poll during idle periods, Reset and final destruction.
class OtrProvider : public PrivateProvider
{
public:
	/// Public local fingerprint for independent comparison by the peer.
	virtual std::string LocalFingerprint () const = 0;
};

/// Open an absolute, account-specific directory outside router storage.
/// Load never creates an identity. CreateConfirmed requires a fresh
/// directory below an existing trusted parent and may block for entropy.
/// The service port is the exact remote I2P port, including zero.
/// Returns null on library, profile, identity or storage failure.
/// Only use in the standalone process with exclusive use of libgcrypt.
[[nodiscard]] std::unique_ptr<OtrProvider> OpenOtr (const Configuration & config, std::uint16_t servicePort,
	const std::filesystem::path & directory, OtrIdentity action = OtrIdentity::Load) noexcept;
}
