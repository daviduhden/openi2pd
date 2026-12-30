/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test routercontext service lifecycle.
 *
 * Overlaps SubmitECIESx25519Key() and uptime reads with repeated
 * idempotent Start()/Stop() cycles. Admission must be synchronous and
 * bound to the exact service generation which initiated the operation.
 *
 */

#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <thread>

#include "I2NPProtocol.h"
#include "RouterContext.h"
#include "Transports.h"

namespace i2p
{
struct RouterPublicationTestAccess
{
	static void CheckResend ()
	{
		// Drive the router executor on this thread. Stay offline so a
		// valid retry schedules its timer without a network or identity.
		transport::transports.SetOnline (false);
		RouterContext router;
		router.m_LastUpdateTime.store (UINT64_MAX / 2);
		auto install = [&]
		{
			auto run = std::make_shared<RouterContext::RouterService> ();
			router.m_Service.Store (run);
			router.m_PublishTimer = std::make_unique<boost::asio::steady_timer> (run->GetService ());
			router.Publish ();
			return run;
		};
		auto run = install ();
		const std::array<uint8_t, 32> key { 31 }, tag { 48 };
		assert (router.SubmitECIESx25519Key (key.data (), 9));
		assert (!router.SubmitECIESx25519Key (key.data (), 9));
		assert (router.SubmitSessionKey (key.data (), tag.data ()));
		assert (!router.SubmitSessionKey (key.data (), tag.data ()));
		const auto first = router.m_PublishAttempt;
		assert (first && !first->replyToken);
		auto zero = CreateDeliveryStatusMsg (1);
		std::memset (zero->GetPayload () + DELIVERY_STATUS_MSGID_OFFSET, 0, 4);
		router.PostDeliveryStatusMessage (zero);
		assert (router.m_PublishAttempt == first);

		// A posted drop and a ready timeout lose authority even
		// when the next publication happens to reuse the wire token.
		first->replyToken = 73;
		auto dropped = router.MakePublishDrop ();
		dropped ();
		router.PostDeliveryStatusMessage (CreateDeliveryStatusMsg (73));
		assert (!router.m_PublishAttempt);
		assert (router.GetPublicationStats ().acknowledged == 1);
		assert (!router.GetPublicationStats ().verified);
		router.m_Verification = first;
		router.m_VerifyPending.store (true);
		router.Publish ();
		assert (!router.GetPublicationStats ().pending);
		router.VerifyPublication (first);
		assert (!router.GetPublicationStats ().resent);
		const auto second = router.m_PublishAttempt;
		second->replyToken = 73;
		assert (run->GetService ().poll () >= 1);
		RouterContext::RetryPublish (first);
		assert (router.m_PublishAttempt == second);

		auto retry = router.MakePublishDrop ();
		retry ();
		retry ();
		assert (run->GetService ().poll_one () == 1);
		const auto third = router.m_PublishAttempt;
		assert (third && third != second && !third->replyToken);
		assert (run->GetService ().poll () >= 1);
		assert (router.m_PublishAttempt == third);

		auto retired = router.MakePublishDrop ();
		router.m_Verification = second;
		router.m_VerifyPending.store (true);
		router.Stop ();
		assert (!router.m_PublishAttempt);
		assert (!router.GetPublicationStats ().pending);
		assert (!router.SubmitECIESx25519Key (key.data (), 9));
		assert (!router.SubmitSessionKey (key.data (), tag.data ()));
		auto next = install ();
		assert (!router.AddECIESx25519Key (key.data (), 9, run));
		assert (!router.AddSessionKey (key.data (), tag.data (), run));
		assert (!router.SubmitECIESx25519Key (nullptr, 9));
		assert (!router.SubmitSessionKey (key.data (), nullptr));
		assert (router.SubmitECIESx25519Key (key.data (), 9));
		assert (router.SubmitSessionKey (key.data (), tag.data ()));
		const auto fourth = router.m_PublishAttempt;
		retired ();
		run->GetService ().poll ();
		assert (!next->GetService ().poll ());
		assert (router.m_PublishAttempt == fourth);
		router.Stop ();
	}
};
}

int main ()
{
	i2p::RouterPublicationTestAccess::CheckResend ();
	i2p::RouterContext router;
	std::atomic<bool> stop { false };
	std::atomic<bool> finished { false };

	std::thread watchdog (
		[&] ()
		{
			const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (30);
			while (!finished.load (std::memory_order_acquire) && std::chrono::steady_clock::now () < deadline)
				std::this_thread::sleep_for (std::chrono::milliseconds (10));
			if (!finished.load (std::memory_order_acquire))
			{
				std::cerr << "RouterContext service lifecycle timed out" << std::endl;
				std::_Exit (2);
			}
		});

	std::thread poster (
		[&] ()
		{
			uint8_t key[32];
			std::memset (key, 0x42, sizeof (key));
			uint64_t tag = 1;
			while (!stop.load (std::memory_order_relaxed))
			{
				router.SubmitECIESx25519Key (key, tag++);
				(void)router.GetUptime ();
				std::this_thread::yield ();
			}
		});

	for (int round = 0; round < 8; round++)
	{
		router.Start ();
		router.Start (); // idempotent
		std::this_thread::sleep_for (std::chrono::milliseconds (5));
		router.Stop ();
		router.Stop (); // idempotent
	}

	stop.store (true, std::memory_order_release);
	poster.join ();

	// Final Start()/Stop() after the poster has finished.
	router.Start ();
	router.Stop ();

	finished.store (true, std::memory_order_release);
	watchdog.join ();
	return 0;
}
