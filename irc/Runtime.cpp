/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded IRC event and command processing.
 */

#include "Runtime.h"
#include "Tunnel.h"
#include "Otr.h"
#include "../applications/PrivateStorage.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <stdexcept>
#include <utility>
#include <openssl/crypto.h>

namespace openi2pd::irc
{
namespace
{
using namespace std::chrono_literals;

std::unique_ptr<OtrProvider> Load (const Account & account)
{
	if (account.identity.empty ()) return { };
#if defined(I2PD_HAVE_OTR)
	const auto profile = i2p::app::Utf8FilesystemPath (account.identity);
	auto provider = OpenOtr (account.config, account.service, profile);
	if (provider) return provider;
#endif
	// Never silently change to another identity or unprotected profile.
	throw std::runtime_error ("IRC identity unavailable");
}

class Network final
{
public:
	Network (const Account & account, const i2p::app::Endpoint & endpoint)
		: guard (endpoint, { i2p::app::ApplicationRoute::Kind::Irc, account.config.port, account.service,
			account.config.destination })
		, provider (Load (account))
		, session (account.config, provider.get ())
		, tunnel ([this] (const Configuration &, bool connected)
		{
			routeRefused = true;
			const bool ok = connected ? guard.AfterConnect () : guard.BeforeConnect ();
			routeRefused = !ok;
			return ok;
		})
	{
	}

	void Advance (std::stop_token stop = { })
	{
		tunnel.Poll (session, stop);
		if (session.State () != Phase::Connecting) guard.Cancel ();
	}

	Activity Status () const
	{
		const auto & events = session.Events ();
		return { session.State (), events.empty () ? 0 : events.back ().serial, routeRefused, provider != nullptr };
	}

	bool routeRefused = false;
	i2p::app::RouteGuard guard;
	std::unique_ptr<OtrProvider> provider;
	Session session;
	Tunnel tunnel;
};

using Networks = std::vector<std::unique_ptr<Network>>;

/// Consume only the selected account's message bodies. The other
/// accounts expose a sequence number and state, never message text.
std::shared_ptr<const View> Collect (const Networks & networks, std::size_t active,
	const std::shared_ptr<const View> & previous, std::uint64_t completed, View::Result result)
{
	const auto & network = *networks.at (active);
	const auto & session = network.session;
	auto selection = Selection::Capture (active, session);
	const bool same = previous && previous->selection.network == active;
	const bool sameEvents = same && previous->networks.at (active).last == network.Status ().last;
	const auto & target = selection.target;
	const auto & members = session.Members (target);
	const auto topic = session.Topic (target);
	const auto complete = session.MembersComplete (target);
	const auto smp = IsPrivatePeer (target) ? session.Smp (target) : SmpStatus { };
	if (sameEvents && previous->completed == completed && previous->selection == selection
		&& previous->members == members && previous->complete == complete && previous->topic == topic
		&& previous->smp == smp && previous->channels == session.Channels ()
		&& std::ranges::equal (previous->queries, session.Queries ())
		&& std::ranges::equal (previous->capabilities, session.Capabilities ())
		&& std::ranges::equal (previous->networks, networks, std::ranges::equal_to { }, std::identity { },
			[] (const auto & item) { return item->Status (); }))
		return previous;

	auto view = std::make_shared<View> ();
	view->completed = completed;
	view->result = result;
	for (const auto & item : networks) view->networks.push_back (item->Status ());
	view->channels = session.Channels ();
	view->queries.assign (session.Queries ().begin (), session.Queries ().end ());
	view->capabilities.assign (session.Capabilities ().begin (), session.Capabilities ().end ());
	view->members = members;
	view->topic = topic;
	view->complete = complete;
	view->smp = smp;
	view->selection = std::move (selection);
	if (network.provider) view->localFingerprint = network.provider->LocalFingerprint ();
	view->events = sameEvents ? previous->events : std::make_shared<const std::deque<Event>> (session.Events ());
	return view;
}
}

struct Runtime::Request
{
	Selection selection;
	std::array<char, MaxLine> buffer { };
	std::size_t size = 0;
	Review approved = Review::None;

	~Request () { OPENSSL_cleanse (buffer.data (), buffer.size ()); }
};

Runtime::Runtime (Preferences prefs, i2p::app::Endpoint endpoint)
	: m_Prefs (std::move (prefs))
	, m_Endpoint (std::move (endpoint))
	, m_Owner ([this] (std::stop_token token)
	{
		try { Run (token); }
		catch (...)
		{
			std::lock_guard lock (m_Mutex);
			m_Failed = true;
			m_View.reset ();
			m_Request.reset ();
		}
	})
{
}

Runtime::~Runtime ()
{
	{
		std::lock_guard lock (m_Mutex);
		m_Owner.request_stop ();
	}
	m_Ready.notify_one ();
	// m_Owner is destroyed and joined before the mailbox and profiles.
}

std::shared_ptr<const View> Runtime::Snapshot ()
{
	std::lock_guard lock (m_Mutex);
	return m_View;
}

bool Runtime::Failed ()
{
	std::lock_guard lock (m_Mutex);
	return m_Failed;
}

bool Runtime::Enqueue (std::unique_ptr<Request> request)
{
	{
		std::lock_guard lock (m_Mutex);
		if (m_Failed || m_Busy || !m_View || request->selection.network >= m_Prefs.accounts.size ()) return false;
		m_Busy = true;
		m_Request = std::move (request);
	}
	m_Ready.notify_one ();
	return true;
}

bool Runtime::Switch (std::size_t network)
{
	auto request = std::make_unique<Request> ();
	request->selection.network = network;
	return Enqueue (std::move (request));
}

bool Runtime::Submit (const Selection & selection, std::string_view input, Review approved)
{
	if (input.empty () || input.size () > MaxLine || !IsText (input) || approved == Review::Invalid
		|| RequiredReview (selection, input) != approved) return false;
	auto request = std::make_unique<Request> ();
	request->selection = selection;
	input.copy (request->buffer.data (), input.size ());
	request->size = input.size ();
	request->approved = approved;
	return Enqueue (std::move (request));
}

void Runtime::Run (std::stop_token token)
{
	Networks networks;
	if (m_Prefs.accounts.empty () || m_Prefs.accounts.size () > Preferences::MaxNetworks || !m_Prefs.create.empty ())
		throw std::invalid_argument ("Invalid network list");
	// Load every requested identity before the first connection attempt.
	for (const auto & account : m_Prefs.accounts)
	{
		if (token.stop_requested ()) return;
		networks.push_back (std::make_unique<Network> (account, m_Endpoint));
	}
	for (std::size_t i = 0; i < networks.size (); ++i)
	{
		if (token.stop_requested ()) return;
		if (m_Prefs.accounts[i].connect) networks[i]->session.Command ("/connect");
	}
	std::size_t active = 0;
	std::uint64_t completed = 0;
	auto outcome = View::Result::Idle;
	std::shared_ptr<const View> previous;
	while (!token.stop_requested ())
	{
		for (auto & network : networks)
		{
			if (token.stop_requested ()) break;
			network->Advance (token);
		}
		std::unique_ptr<Request> request;
		{
			std::lock_guard lock (m_Mutex);
			request = std::move (m_Request);
		}
		if (token.stop_requested ()) break;
		if (request)
		{
			++completed;
			if (!request->size)
			{
				active = request->selection.network;
				outcome = View::Result::Idle;
			}
			else
			{
				auto & session = networks[active]->session;
				const std::string_view line (request->buffer.data (), request->size);
				const auto now = Session::Clock::now ();
				session.Tick (now);
				if (request->selection != Selection::Capture (active, session))
					outcome = View::Result::Changed;
				else if (RequiredReview (request->selection, line) != request->approved || !session.Command (line, now))
					outcome = View::Result::Refused;
				else outcome = View::Result::Accepted;
			}
		}
		const bool consumed = static_cast<bool> (request);
		request.reset ();
		previous = Collect (networks, active, previous, completed, outcome);
		std::unique_lock lock (m_Mutex);
		m_View = previous;
		if (consumed) m_Busy = false;
		const bool idle = std::ranges::all_of (previous->networks, [] (const Activity & item)
		{ return item.phase == Phase::Offline || item.phase == Phase::Closed; });
		m_Ready.wait_for (lock, idle ? 1500ms : 40ms, [&] { return token.stop_requested () || m_Request; });
	}
	for (auto & network : networks) network->session.Command ("/quit");
	const auto deadline = Session::Clock::now () + 3s;
	while (Session::Clock::now () < deadline)
	{
		bool closing = false;
		for (auto & network : networks)
			if (network->session.State () == Phase::Closing)
			{
				network->Advance ();
				closing = true;
			}
		if (!closing) break;
		std::this_thread::sleep_for (20ms);
	}
}
}
