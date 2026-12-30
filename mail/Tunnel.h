/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

#pragma once

#include <chrono>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include "ChannelInput.h"
#include "../applications/LocalSocket.h"
#include "../applications/RouteGuard.h"

namespace i2p::mail
{
/// A single transaction on the dedicated account worker. The entire
/// exchange, including connect, shares one absolute deadline.
/// No hostname, resolver, external socket or alternate endpoint.
class Tunnel final
{
	using Clock = std::chrono::steady_clock;
	app::LocalSocket m_Socket;
	std::stop_token m_Stop;
	std::string m_Generation;
	Clock::time_point m_End = Clock::now () + std::chrono::seconds (45);
	ChannelInput m_Input;

	void Wait (bool read, bool write)
	{
		const auto ready = m_Socket.Wait (read, write, m_End, m_Stop);
		Require (ready == app::LocalSocket::WaitResult::Ready && Clock::now () < m_End
			&& !m_Stop.stop_requested ());
	}

	size_t Refill (std::span<char> data)
	{
		for (;;)
		{
			Wait (true, false);
			size_t count = 0;
			const auto result = m_Socket.Receive (data, count);
			if (result == app::LocalSocket::IoResult::WouldBlock) continue;
			Require (result == app::LocalSocket::IoResult::Ok && count > 0);
			return count;
		}
	}

public:
	Tunnel (const app::Endpoint & endpoint, const app::ApplicationRoute & route, std::stop_token stop = { })
		: m_Stop (std::move (stop))
	{
		Require (route.kind == app::ApplicationRoute::Kind::Mail, Reason::InvalidInput);
		app::RouteGuard guard (endpoint, route);
		Require (!m_Stop.stop_requested () && guard.BeforeConnect () && !m_Stop.stop_requested ());
		Require (m_Socket.Open ());
		const auto started = m_Socket.StartConnect (route.local);
		if (started == app::LocalSocket::StartResult::InProgress)
		{
			Wait (false, true);
			Require (m_Socket.FinishConnect () == 0);
		}
		else
			Require (started == app::LocalSocket::StartResult::Connected);
		Require (!m_Stop.stop_requested () && guard.AfterConnect () && !m_Stop.stop_requested ()
			&& Clock::now () < m_End);
		m_Generation = guard.Generation ();
	}

	Tunnel (const Tunnel &) = delete;
	Tunnel & operator= (const Tunnel &) = delete;
	const std::string & Generation () const noexcept { return m_Generation; }

	/// Send all bytes or fail.
	void Send (std::string_view input)
	{
		while (!input.empty ())
		{
			Wait (false, true);
			size_t sent = 0;
			const auto result = m_Socket.Send (input, sent);
			if (result == app::LocalSocket::IoResult::WouldBlock) continue;
			Require (result == app::LocalSocket::IoResult::Ok && sent > 0);
			input.remove_prefix (sent);
		}
	}

	/// Require CRLF and reject EOF or oversized remote lines.
	std::string Line ()
	{
		return m_Input.Line ([this] (auto data) { return Refill (data); });
	}

	/// Borrow the same read buffer and deadline as the framing lines.
	std::string Literal (size_t size)
	{
		return m_Input.Literal (size, [this] (auto data) { return Refill (data); });
	}
};
}
