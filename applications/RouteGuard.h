/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: route admission for optional desktop clients.
 */

#pragma once

#include "ApplicationRoute.h"
#include <memory>
#include <optional>
#include <string>

namespace i2p::tui
{
class Client;
}

namespace i2p::app
{
/// Only an explicit operator choice may trust an external I2P tunnel.
/// A failed native check never changes modes.
struct Endpoint
{
	std::string socket;
	bool external = false;
};

/// Use the same user configuration as the local console. An absolute
/// override does not require access to any router configuration file.
std::optional<Endpoint> ResolveEndpoint (std::string socket, bool external);

/// Single-owner, one outstanding check. Before each call to connect,
/// observe a live tunnel. Recheck on the same IPC channel before any
/// protocol bytes, including credentials, can leave the application.
class RouteGuard final
{
public:
	RouteGuard (Endpoint endpoint, ApplicationRoute route);
	~RouteGuard ();
	RouteGuard (const RouteGuard &) = delete;
	RouteGuard & operator= (const RouteGuard &) = delete;

	bool BeforeConnect ();
	bool AfterConnect ();
	void Cancel () noexcept;
	/// Bind an in-memory selection to this listener only. An external
	/// endpoint or an incomplete check has no authenticated generation.
	const std::string & Generation () const noexcept { return m_Checked; }

private:
	const Endpoint m_Endpoint;
	const ApplicationRoute m_Route;
	std::unique_ptr<i2p::tui::Client> m_Client;
	std::string m_Ticket, m_Checked;
	bool m_Pending = false;
};
}
