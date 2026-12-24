/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test ssu2 fragment ordering.
 *
 * Checks SSU2 follow-on fragment ordering: a second last fragment or
 * any fragment at or above a known last marker is rejected, preventing
 * silent truncation at the first marker.
 *
 */

#include <cassert>
#include <cstdint>
#include <memory>

#include "I2NPProtocol.h"
#include "SSU2.h"
#include "SSU2Session.h"
#include "Timestamp.h"

namespace i2p::transport
{
struct SSU2ReassemblyTestAccess
{
	static void HandleFirst (SSU2Session & session, const uint8_t * buf, size_t len)
	{
		session.HandleFirstFragment (buf, len);
	}
	static void HandleFollowOn (SSU2Session & session, const uint8_t * buf, size_t len)
	{
		session.HandleFollowOnFragment (buf, len);
	}
	static void Insert (SSU2Session & session, uint32_t msgID, uint32_t receiveBegin, uint32_t nextFragment)
	{
		auto entry = std::make_shared<SSU2IncompleteMessage> ();
		entry->msg = i2p::NewI2NPShortMessage ();
		entry->msg->len = entry->msg->offset;
		entry->nextFragmentNum = nextFragment;
		entry->firstFragmentInsertTime = receiveBegin;
		session.m_IncompleteMessages[msgID] = std::move (entry);
	}
	static bool Has (const SSU2Session & session, uint32_t msgID)
	{
		return session.m_IncompleteMessages.contains (msgID);
	}
	static uint32_t FirstTime (const SSU2Session & session, uint32_t msgID)
	{
		auto it = session.m_IncompleteMessages.find (msgID);
		assert (it != session.m_IncompleteMessages.end ());
		return it->second->firstFragmentInsertTime;
	}
	static void CleanUp (SSU2Session & session, uint64_t ts)
	{
		session.CleanUp (ts);
	}
};
}

namespace
{
std::shared_ptr<i2p::transport::SSU2IncompleteMessage::Fragment> MakeFragment (int number, bool isLast)
{
	const uint8_t data[1] = { 0 };
	return std::make_shared<i2p::transport::SSU2IncompleteMessage::Fragment> (data, sizeof (data), number, isLast);
}
}

int main ()
{
	using namespace i2p::transport;
	auto fresh = std::make_shared<SSU2IncompleteMessage> ();
	assert (fresh->msg == nullptr);
	assert (fresh->nextFragmentNum == 0);
	assert (fresh->lastFragmentNum == -1);
	assert (fresh->firstFragmentInsertTime == 0);
	assert (fresh->outOfSequenceBytes == 0 && fresh->numOutOfSequenceFragments == 0);
	assert (!fresh->IsExpired (1000));

	auto message = std::make_shared<i2p::transport::SSU2IncompleteMessage> ();
	message->nextFragmentNum = 0;
	message->firstFragmentInsertTime = 100;
	assert (!message->IsExpired (110));
	assert (message->IsExpired (111));

	// Last fragment 3 arrives first.
	auto fragment3 = MakeFragment (3, true);
	message->AddOutOfSequenceFragment (fragment3);
	assert (message->lastFragmentNum == 3);
	assert (message->outOfSequenceFragments == fragment3);

	// A fragment above the last one must not be queued.
	message->AddOutOfSequenceFragment (MakeFragment (4, false));
	assert (message->lastFragmentNum == 3);
	assert (message->outOfSequenceFragments == fragment3);
	assert (!fragment3->next);

	// A second last marker must not replace the first one.
	message->AddOutOfSequenceFragment (MakeFragment (2, true));
	assert (message->lastFragmentNum == 3);
	assert (message->outOfSequenceFragments == fragment3);

	// Missing fragments below the last one are still accepted in order.
	auto fragment2 = MakeFragment (2, false);
	message->AddOutOfSequenceFragment (fragment2);
	assert (message->outOfSequenceFragments == fragment2);
	assert (fragment2->next == fragment3);
	assert (!fragment3->next);

	// A duplicate last fragment is ignored.
	auto duplicate3 = MakeFragment (3, true);
	message->AddOutOfSequenceFragment (duplicate3);
	assert (message->outOfSequenceFragments == fragment2);
	assert (fragment2->next == fragment3);
	assert (!fragment3->next);
	// Adding follow-on fragments never extends the immutable receive start.
	assert (message->firstFragmentInsertTime == 100);
	assert (message->IsExpired (111) && !message->IsExpired (110));

	// An in-sequence fragment accepted before expiry leaves the immutable
	// receive start unchanged; expired state is removed before an arriving
	// fragment is accepted, and cleanup uses the same receive start.
	SSU2Server server;
	auto session = std::make_shared<SSU2Session> (server);
	constexpr uint32_t msgID = 0x11223344;
	const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	uint8_t followOn[6] { 2, 0x44, 0x33, 0x22, 0x11, 0xAA }; // fragment 1, non-last
	SSU2ReassemblyTestAccess::Insert (*session, msgID, now, 1);
	SSU2ReassemblyTestAccess::HandleFollowOn (*session, followOn, sizeof (followOn));
	assert (SSU2ReassemblyTestAccess::Has (*session, msgID));
	assert (SSU2ReassemblyTestAccess::FirstTime (*session, msgID) == now);
	uint8_t first[12] { 0, 0x44, 0x33, 0x22, 0x11, 0, 0, 0, 0, 0, 0, 0x55 };
	SSU2ReassemblyTestAccess::Insert (*session, msgID, now - 11, 1);
	SSU2ReassemblyTestAccess::HandleFollowOn (*session, followOn, sizeof (followOn));
	assert (!SSU2ReassemblyTestAccess::Has (*session, msgID));
	SSU2ReassemblyTestAccess::Insert (*session, msgID, now - 11, 1);
	SSU2ReassemblyTestAccess::HandleFirst (*session, first, sizeof (first));
	assert (!SSU2ReassemblyTestAccess::Has (*session, msgID));
	SSU2ReassemblyTestAccess::Insert (*session, msgID, now - 11, 1);
	SSU2ReassemblyTestAccess::CleanUp (*session, now);
	assert (!SSU2ReassemblyTestAccess::Has (*session, msgID));

	return 0;
}
