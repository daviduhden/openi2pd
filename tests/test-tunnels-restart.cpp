/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test tunnels restart.
 *
 * Checks tunnel service restart: Stop() is idempotent, joins both
 * workers and clears runtime maps so Start() can run again without
 * replacing a joinable thread; no transports are started.
 *
 */

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Tunnel.h"

int main ()
{
	using namespace i2p::tunnel;
	using i2p::eI2NPData;
	using i2p::I2NPMessage;
	using i2p::I2NPMessageBuffer;
	auto makeMessage = [] () -> std::shared_ptr<i2p::I2NPMessage>
	{
		auto msg = std::make_shared<i2p::I2NPMessageBuffer<32>> ();
		msg->FillI2NPMessageHeader (eI2NPData, 1, false); // valid header, safely ignored by the worker
		return msg;
	};

	std::mutex watchdogMutex;
	std::condition_variable watchdogChanged;
	bool finished = false;
	std::thread watchdog (
		[&] ()
		{
			std::unique_lock lock (watchdogMutex);
			if (!watchdogChanged.wait_for (
					lock, std::chrono::seconds (30), [&] { return finished; }))
			{
				std::cerr << "tunnel restart timed out" << std::endl;
				std::_Exit (2);
			}
		});
	auto stopWatchdog = [&] ()
	{
		{
			std::lock_guard lock (watchdogMutex);
			finished = true;
		}
		watchdogChanged.notify_all ();
	};
	auto fail = [&] (const std::string & message) -> int
	{
		std::cerr << message << std::endl;
		stopWatchdog ();
		watchdog.join ();
		return 1;
	};

	auto beforeStart = makeMessage ();
	if (tunnels.PostTunnelData (beforeStart) || !beforeStart || tunnels.GetQueueSize () != 0)
		return fail ("PostTunnelData accepted data before Start()");
	std::list<std::shared_ptr<I2NPMessage>> beforeStartBatch { makeMessage () };
	if (tunnels.PostTunnelData (beforeStartBatch) || !beforeStartBatch.empty () || tunnels.GetQueueSize () != 0)
		return fail ("stopped list post was not rejected and consumed");

	tunnels.Stop (); // safe before the first Start()
	tunnels.Stop ();

	// Start() publishes worker readiness; Stop() immediately afterwards must
	// wake and join the worker without a startup sleep or polling delay.
	for (int cycle = 0; cycle < 3; ++cycle)
	{
		tunnels.Start ();
		const auto stopStarted = std::chrono::steady_clock::now ();
		tunnels.Stop ();
		const auto stopElapsed = std::chrono::steady_clock::now () - stopStarted;
		if (stopElapsed >= std::chrono::milliseconds (750))
			return fail ("Stop() did not complete promptly after worker readiness");
	}

	for (int round = 0; round < 3; round++)
	{
		tunnels.Start ();
		tunnels.Start (); // second Start() must be a no-op
		if (!tunnels.PostTunnelData (makeMessage ()))
			return fail ("PostTunnelData rejected data after Start()");
		std::list<std::shared_ptr<I2NPMessage>> batch { makeMessage (), makeMessage () };
		if (!tunnels.PostTunnelData (batch) || !batch.empty ())
			return fail ("running list post was not accepted and consumed");

		std::mutex raceMutex;
		std::condition_variable raceChanged;
		bool raceGo = false;
		int producersReady = 0;
		bool stopReturned = false;
		std::atomic<bool> raceSemanticsOk { true };
		auto producerBody = [&] ()
		{
			{
				std::unique_lock lock (raceMutex);
				raceChanged.wait (lock, [&] { return raceGo; });
				++producersReady;
				raceChanged.notify_all ();
			}
			// Keep attempting posts until Stop() has returned. The producer
			// threads are therefore live across the Stop() call without any
			// scheduler-timed delay and observe admission closure and queue
			// consumption deterministically.
			for (;;)
			{
				{
					std::lock_guard lock (raceMutex);
					if (stopReturned) break;
				}
				tunnels.PostTunnelData (makeMessage ());
				std::list<std::shared_ptr<I2NPMessage>> queued { makeMessage () };
				tunnels.PostTunnelData (queued);
				if (!queued.empty ()) raceSemanticsOk.store (false, std::memory_order_release);
			}
		};
		std::vector<std::thread> producers;
		for (int producer = 0; producer < 2; ++producer) producers.emplace_back (producerBody);
		{
			std::unique_lock lock (raceMutex);
			raceGo = true;
			raceChanged.notify_all ();
			raceChanged.wait (lock, [&] { return producersReady == 2; });
		}
		tunnels.Stop ();
		{
			std::lock_guard lock (raceMutex);
			stopReturned = true;
		}
		raceChanged.notify_all ();
		for (auto & producer : producers) producer.join ();
		std::list<std::shared_ptr<I2NPMessage>> afterStopBatch { makeMessage () };
		if (!raceSemanticsOk.load (std::memory_order_acquire) || tunnels.GetQueueSize () != 0
			|| tunnels.PostTunnelData (makeMessage ()) || tunnels.PostTunnelData (afterStopBatch)
			|| !afterStopBatch.empty ())
			return fail ("Stop() retained queued data or admitted a post-stop message");
		tunnels.Stop (); // idempotent

		if (tunnels.CountInboundTunnels () != 0 || tunnels.CountOutboundTunnels () != 0
			|| tunnels.CountTransitTunnels () != 0)
			return fail ("Stop() left runtime tunnels in round " + std::to_string (round));
		if (tunnels.GetExploratoryPool ())
			return fail ("unexpected exploratory pool without transports");
	}

	tunnels.Start ();
	tunnels.Stop ();

	stopWatchdog ();
	watchdog.join ();
	return 0;
}
