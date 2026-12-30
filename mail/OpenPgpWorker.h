/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: private request channel to the optional desktop mail provider.
 */

#pragma once

#include "OpenPgp.h"

namespace i2p::mail::pgp
{
#if defined(I2PD_HAVE_OPENPGP)
/// Start once on the single-threaded startup path, before curses,
/// mailbox credentials or tunnel descriptors exist. Keep sole wait
/// authority over the child. Startup shares a five-second deadline
/// across fork, child setup and the readiness exchange. Destruction
/// revokes outstanding proxies and waits for an active call to end.
/// A revoked proxy cannot retain or release another child's slot.
/// Failures use Reason::Protection without provider diagnostics.
class ProviderWorker final
{
public:
	explicit ProviderWorker (std::string_view root);
	~ProviderWorker ();
	ProviderWorker (const ProviderWorker &) = delete;
	ProviderWorker & operator= (const ProviderWorker &) = delete;

	/// One modal operation leases the private channel and copies the
	/// account name. Keep the proxy alive until its call returns.
	/// A 30-second deadline covers request preparation through reply
	/// decoding. Cancellation in flight or a lost reply retires the
	/// process with a separate bounded wait. Never replay a write
	/// automatically. Its effect may survive a lost acknowledgment.
	std::unique_ptr<Provider> For (std::string_view account, std::stop_token stop);

private:
	struct State;
	std::shared_ptr<State> m_State;
};
#endif
}
