/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: secret.
 *
 * Bounded loading of an i2cp.leaseSetSecret option value for tools.
 * The file contains the same base64-encoded UTF-8 value accepted by
 * the router configuration; the decoded secret is never logged and the
 * caller wipes it with a scope guard.
 *
 */

#ifndef I2PD_TOOLS_COMMON_SECRET_HPP
#define I2PD_TOOLS_COMMON_SECRET_HPP

#include <string>
#include <string_view>
#include <vector>

#include "Destination.h"
#include "Expected.h"
#include "Modern.h"
#include "file.hpp"

namespace i2p::tools
{
/*
 * Load one bounded leaseSetSecret file for a tool. The file must hold the
 * base64-encoded i2cp.leaseSetSecret value; one trailing CR/LF is
 * ignored so shell-created files work. The same validator as the router
 * configuration enforces the 255-byte decoded limit and printable UTF-8
 * text, and never logs either representation. On failure @a secret is
 * empty and the diagnostic names only a structural reason or path.
 *
 * @param path file containing the base64-encoded secret option.
 * @param secret receives the decoded UTF-8 bytes; caller must wipe.
 * @return success, or a non-secret diagnostic.
 */
inline i2p::expected<void, std::string> LoadLeaseSetSecretFile (
	const std::string & path, std::string & secret)
{
	secret.clear ();
	if (path.empty ()) return i2p::unexpected ("leaseSetSecret file path is empty");
	constexpr size_t MAX_ENCODED_FILE = 1024;
	auto input = ReadFile (path, MAX_ENCODED_FILE);
	if (!input) return i2p::unexpected (input.error ());
	i2p::modern::ScopeExit wipeInput ([&] { Wipe (*input); });
	std::string_view encoded (reinterpret_cast<const char *> (input->data ()), input->size ());
	if (!encoded.empty () && encoded.back () == '\n') encoded.remove_suffix (1);
	if (!encoded.empty () && encoded.back () == '\r') encoded.remove_suffix (1);
	if (encoded.empty ()) return i2p::unexpected ("leaseSetSecret file is empty");
	if (!i2p::client::ParseLeaseSetSecretOption (encoded, secret))
	{
		secret.clear ();
		return i2p::unexpected ("invalid leaseSetSecret encoding");
	}
	if (secret.empty ()) return i2p::unexpected ("leaseSetSecret file is empty");
	return { };
}
} // namespace i2p::tools

#endif
