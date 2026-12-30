/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: local IRC socket ownership and partial I/O.
 */

#include "Tunnel.h"

#include <array>
#include <utility>
#include <openssl/crypto.h>

namespace openi2pd::irc
{
namespace
{
	struct Scratch
	{
		std::array<char, 4096> input;
		~Scratch () { OPENSSL_cleanse (input.data (), input.size ()); }
	};
}

Tunnel::Tunnel (Verify verify) : m_Verify (std::move (verify)) { }
Tunnel::~Tunnel () { Close (); }

void Tunnel::Close ()
{
	m_Socket.Close ();
	m_Connecting = false;
}

bool Tunnel::Verified (Session & session, bool connected, const std::stop_token & stop)
{
	bool accepted = false;
	try
	{
		accepted = !stop.stop_requested () && m_Verify && m_Verify (session.Config (), connected);
	}
	catch (...)
	{
		// Treat any unavailable route proof as a refusal.
	}
	const auto now = Session::Clock::now ();
	session.Tick (now);
	if (session.Epoch () == m_Epoch && session.State () == Phase::Connecting)
	{
		// A supervisor request can outlive a terminal shutdown request.
		if (accepted && !stop.stop_requested ()) return true;
		session.Lost (now);
	}
	Close ();
	return false;
}

bool Tunnel::Start (const Configuration & config)
{
	if (!Valid (config) || !m_Socket.Open ()) return false;
	const auto result = m_Socket.StartConnect (config.port);
	if (result == i2p::app::LocalSocket::StartResult::Connected)
	{
		m_Connecting = false;
		return true;
	}
	m_Connecting = result == i2p::app::LocalSocket::StartResult::InProgress;
	return m_Connecting;
}

void Tunnel::Poll (Session & session, std::stop_token stop)
{
	using Clock = Session::Clock;
	using Socket = i2p::app::LocalSocket;
	if (stop.stop_requested ()) return;
	session.Tick (Clock::now ());
	if (m_Owner.lock () != session.m_Lifetime || m_Epoch != session.Epoch ())
	{
		Close ();
		m_Owner = session.m_Lifetime;
		m_Epoch = session.Epoch ();
	}
	const auto phase = session.State ();
	if (phase == Phase::Offline || phase == Phase::Closed || phase == Phase::Waiting) return Close ();
	auto lost = [&]
	{
		Close ();
		session.Lost (Clock::now ());
	};
	if (!m_Socket.IsOpen ())
	{
		if (phase != Phase::Connecting) return lost ();
		if (!Verified (session, false, stop)) return;
		if (!Start (session.Config ())) return lost ();
		if (!m_Connecting)
		{
			if (!Verified (session, true, stop)) return;
			session.Opened (Clock::now ());
		}
		if (m_Epoch != session.Epoch ()) return Close ();
	}
	const auto now = Clock::now ();
	if (m_Connecting)
	{
		const auto ready = m_Socket.Wait (false, true, now);
		if (ready == Socket::WaitResult::Timeout) return;
		if (ready != Socket::WaitResult::Ready || m_Socket.FinishConnect () != 0) return lost ();
		m_Connecting = false;
		if (!Verified (session, true, stop)) return;
		session.Opened (Clock::now ());
		if (m_Epoch != session.Epoch ()) return Close ();
	}
	if (stop.stop_requested ()) return;
	const auto currentPhase = session.State ();
	const bool wantRead = currentPhase != Phase::Closing;
	const bool wantWrite = !session.Pending ().empty ();
	if (wantRead)
	{
		const auto ready = m_Socket.Wait (true, false, Clock::now ());
		if (ready == Socket::WaitResult::Failed) return lost ();
		if (ready == Socket::WaitResult::Ready)
		{
			Scratch scratch;
			size_t count = 0;
			const auto result = m_Socket.Receive (scratch.input, count);
			if (result == Socket::IoResult::Failed) return lost ();
			if (result == Socket::IoResult::Closed) return lost ();
			if (result == Socket::IoResult::Ok)
			{
				if (!session.Feed ({ scratch.input.data (), count }, Clock::now ())) return Close ();
			}
		}
	}
	if (wantWrite)
	{
		const auto ready = m_Socket.Wait (false, true, Clock::now ());
		if (ready == Socket::WaitResult::Failed) return lost ();
		if (ready == Socket::WaitResult::Ready)
		{
			for (unsigned int attempt = 0; attempt < 4; ++attempt)
			{
				session.Tick (Clock::now ());
				if (m_Epoch != session.Epoch ()) return Close ();
				if (stop.stop_requested ()) return;
				const auto bytes = session.Pending ();
				if (bytes.empty ()) break;
				size_t count = 0;
				const auto result = m_Socket.Send (bytes, count);
				if (result == Socket::IoResult::WouldBlock) return;
				if (result != Socket::IoResult::Ok || count == 0) return lost ();
				session.Consume (count);
				if (m_Epoch != session.Epoch ()) return Close ();
			}
		}
	}
}
}
