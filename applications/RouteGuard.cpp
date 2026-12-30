/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: managed I2P tunnel admission.
 */

#include "RouteGuard.h"
#include "PrivateStorage.h"
#include "TuiClient.h"
#include "TuiProtocol.h"

#include <utility>

namespace i2p::app
{
std::optional<Endpoint> ResolveEndpoint (std::string socket, bool external)
{
	if (socket.find ('\0') != socket.npos || (external && !socket.empty ())) return { };
	if (external) return Endpoint { { }, true };
	if (!socket.empty ())
	{
		if (!IsAbsoluteLocalPath (socket)) return { };
		return Endpoint { std::move (socket), false };
	}
	// No command-line arguments belong to the console parser.
	auto options = tui::ParseOptions (0, nullptr);
	if (!options) return { };
	auto resolved = tui::ResolveSocket (std::move (*options));
	if (!resolved || !IsAbsoluteLocalPath (resolved->socketPath)) return { };
	return Endpoint { std::move (resolved->socketPath), false };
}

RouteGuard::RouteGuard (Endpoint endpoint, ApplicationRoute route)
	: m_Endpoint (std::move (endpoint)), m_Route (std::move (route))
{
}

RouteGuard::~RouteGuard () = default;

void RouteGuard::Cancel () noexcept
{
	m_Pending = false;
	m_Client.reset ();
	m_Ticket.clear ();
	m_Checked.clear ();
}

bool RouteGuard::BeforeConnect ()
{
	Cancel ();
	if (!m_Route.Valid ()) return false;
	if (m_Endpoint.external)
	{
		m_Pending = m_Endpoint.socket.empty ();
		return m_Pending;
	}
	if (!IsAbsoluteLocalPath (m_Endpoint.socket)) return false;
	auto client = std::make_unique<tui::Client> (m_Endpoint.socket);
	if (!client->Connect ()) return false;
	auto reply = client->Request ("APP-ROUTE " + m_Route.Encode ());
	if (!reply || !tui::TunnelTicket (*reply)) return false;
	m_Ticket = std::move (*reply);
	m_Client = std::move (client);
	m_Pending = true;
	return true;
}

bool RouteGuard::AfterConnect ()
{
	if (!std::exchange (m_Pending, false)) return false;
	if (m_Endpoint.external) return true;
	auto client = std::move (m_Client);
	if (!client || !tui::TunnelTicket (m_Ticket)) return false;
	const auto reply = client->Request ("APP-ROUTE " + m_Route.Encode ());
	if (!reply || *reply != m_Ticket) return false;
	m_Checked = std::move (m_Ticket);
	return true;
}
}
