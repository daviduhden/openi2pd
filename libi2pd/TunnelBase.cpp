/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TunnelBase.
 *
 * Implements TunnelTransportSender: forwarding queued I2NP messages
 * through a cached or asynchronously resolved transport session and
 * resetting it when the session disappears.
 *
 */

#include "Transports.h"
#include "TunnelBase.h"

namespace i2p
{
namespace tunnel
{
	void TunnelTransportSender::SendMessagesTo (
		const i2p::data::IdentHash & to, std::list<std::shared_ptr<I2NPMessage>> && msgs)
	{
		if (msgs.empty ()) return;
		auto currentTransport = m_CurrentTransport.lock ();
		if (!currentTransport)
		{
			// Harvest a completed pending result, or forward through
			// Transports while that request is still in flight. A
			// completed session that never established is discarded.
			if (m_PendingTransport.valid ()) // pending request?
			{
				if (m_PendingTransport.wait_for (std::chrono::seconds (0)) == std::future_status::ready)
				{
					// pending request complete
					currentTransport = m_PendingTransport.get (); // take transports used in pending request
					if (currentTransport)
					{
						if (currentTransport->IsEstablished ())
							m_CurrentTransport = currentTransport;
						else
							currentTransport = nullptr;
					}
				}
				else // still pending
				{
					// send through transports, but don't update pending transport
					i2p::transport::transports.SendMessages (to, std::move (msgs));
					return;
				}
			}
		}
		if (currentTransport) // session is good
			// send to session directly
			currentTransport->SendI2NPMessages (msgs);
		else // no session yet
			// send through transports
			m_PendingTransport = i2p::transport::transports.SendMessages (to, std::move (msgs));
	}

	void TunnelTransportSender::SendMessagesTo (
		const i2p::data::IdentHash & to, std::list<std::shared_ptr<I2NPMessage>> & msgs)
	{
		std::list<std::shared_ptr<i2p::I2NPMessage>> msgs1;
		msgs.swap (msgs1);
		SendMessagesTo (to, std::move (msgs1));
	}

	void TunnelTransportSender::Reset ()
	{
		// Drop cached and pending session state. Releasing the future
		// does not cancel the in-flight transports task; a later send
		// starts a new lookup or connects again.
		m_CurrentTransport.reset ();
		if (m_PendingTransport.valid ())
			m_PendingTransport = std::future<std::shared_ptr<i2p::transport::TransportSession>> ();
	}
}
}
