/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: nonblocking adapter for a local ircclient tunnel.
 */

#pragma once

#include "Session.h"
#include "../applications/LocalSocket.h"

#include <functional>
#include <stop_token>

namespace openi2pd::irc
{
/// Keep one adapter per session and poll it on the session owner thread.
/// A TCP socket cannot attest its service type or remote destination.
class Tunnel final
{
public:
	/// Consult the caller's bounded route check before socket creation
	/// and again after connection, before any IRC bytes. An empty
	/// verifier always refuses, including for a loopback listener.
	using Verify = std::function<bool (const Configuration &, bool connected)>;
	explicit Tunnel (Verify verify);
	~Tunnel ();
	Tunnel (const Tunnel &) = delete;
	Tunnel & operator= (const Tunnel &) = delete;

	/// Advance timers and perform a bounded amount of ready I/O. Never
	/// wait for a server response on the UI thread.
	void Poll (Session & session, std::stop_token stop = { });

private:
	bool Start (const Configuration & config);
	bool Verified (Session & session, bool connected, const std::stop_token & stop);
	void Close ();
	Verify m_Verify;
	i2p::app::LocalSocket m_Socket;
	std::uint64_t m_Epoch = 0;
	std::weak_ptr<Session::Lifetime> m_Owner;
	bool m_Connecting = false;
};
}
