/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TunnelEndpoint.
 *
 * Declares TunnelEndpoint, which reassembles decrypted tunnel data
 * messages and follow-on fragments, dispatches local, tunnel and router
 * deliveries, and buffers outbound I2NP messages for its transport
 * sender.
 *
 */

#ifndef TUNNEL_ENDPOINT_H__
#define TUNNEL_ENDPOINT_H__

#include <inttypes.h>
#include <atomic>
#include <cstring>
#include <vector>
#include <list>
#include <string>
#include <unordered_map>
#include <memory>
#include "I2NPProtocol.h"
#include "TunnelBase.h"

namespace i2p
{
namespace tunnel
{
	// Java FragmentHandler keeps an incomplete message for 45 s; the
	// generic I2NP expiration (8 s) is far too short for a multi-tunnel
	// retransmission.
	const uint64_t TUNNEL_FRAGMENT_REASSEMBLY_TIMEOUT = 45 * 1000; // milliseconds

	/// Reassembles tunnel fragments and routes complete I2NP messages.
	/// Reassembly maps and delivery queues are owned by the tunnel's
	/// caller; calls that manipulate them must be serialized with cleanup
	/// and flushing.
	class TunnelEndpoint final
	{
		struct TunnelMessageBlockEx : public TunnelMessageBlock
		{
			uint64_t receiveTime; // milliseconds since epoch
			uint8_t nextFragmentNum;
		};

		struct Fragment
		{
			Fragment (bool last, uint64_t t, const uint8_t * buf, size_t size)
				: isLastFragment (last)
				, receiveTime (t)
				, data (size)
			{
				memcpy (data.data (), buf, size);
			};
			bool isLastFragment;
			uint64_t receiveTime; // milliseconds since epoch
			std::vector<uint8_t> data;
		};

	public:
		TunnelEndpoint (bool isInbound)
			: m_IsInbound (isInbound)
			, m_NumReceivedBytes (0)
			, m_LastReceiveTime (0)
			, m_CurrentMsgID (0) { };
		~TunnelEndpoint () = default;
		size_t GetNumReceivedBytes () const { return m_NumReceivedBytes; };
		/// Drain the count of checksum-checked cells for one
		/// sampling interval. Does not reset byte statistics.
		uint32_t TakeCheckedCells () { return m_CheckedCells.exchange (0, std::memory_order_relaxed); }
		/*
		 * arrival time of the last tunnel data message in milliseconds, 0 if
		 * none
		 */
		uint64_t GetLastReceiveTimeMs () const { return m_LastReceiveTime.load (std::memory_order_relaxed); };
		/*
		 * pending reassembly state sizes, for diagnostics and regression
		 * tests
		 */
		size_t GetNumIncompleteMessages () const { return m_IncompleteMessages.size (); };
		size_t GetNumOutOfSequenceFragments () const { return m_OutOfSequenceFragments.size (); };
		void Cleanup ();
		/*
		 * expiry pass against an explicit clock, used by deterministic tests
		 */
		void Cleanup (uint64_t nowMs);

		/// Parse a decrypted cell after its owning tunnel has checked its
		/// size.
		/// @param msg Shared message whose buffer holds a complete tunnel cell:
		///            at least TUNNEL_DATA_MSG_SIZE payload bytes plus 16
		///            writable bytes after them for the checksum's IV suffix.
		///            The declared length must also cover a cell, except that
		///            the TUNNEL_GATEWAY_HEADER_SIZE reserved ahead of the I2NP
		///            header by NewI2NPTunnelMessage(true) may shorten it. A
		///            message that does not satisfy these bounds is dropped with
		///            an error instead of being parsed, so a caller can never
		///            turn the IV copy into a heap overflow.
		/// @pre The message is not null; the buffer must remain alive while
		///      retained, because the final fragment may reuse it.
		void HandleDecryptedTunnelDataMsg (std::shared_ptr<I2NPMessage> msg);
		void FlushI2NPMsgs ();

		/// Borrow the current outbound target, or null when no sender/queue
		/// exists. The pointed-to value may change on a later send and does
		/// not outlive this endpoint.
		const i2p::data::IdentHash * GetCurrentHash () const;
		const std::unique_ptr<TunnelTransportSender> & GetSender () const { return m_Sender; };

	private:
		void HandleFollowOnFragment (
			uint32_t msgID, bool isLastFragment, uint8_t fragmentNum, const uint8_t * fragment, size_t size);
		bool ConcatFollowOnFragment (
			TunnelMessageBlockEx & msg, const uint8_t * fragment, size_t size) const; // true if success
		void HandleCurrenMessageFollowOnFragment (const uint8_t * fragment, size_t size, bool isLastFragment);
		void HandleNextMessage (const TunnelMessageBlock & msg);
		void SendMessageTo (const i2p::data::IdentHash & to, std::shared_ptr<i2p::I2NPMessage> msg);

		void AddOutOfSequenceFragment (
			uint32_t msgID, uint8_t fragmentNum, bool isLastFragment, const uint8_t * fragment, size_t size);
		bool ConcatNextOutOfSequenceFragment (uint32_t msgID, TunnelMessageBlockEx & msg); // true if something added
		void HandleOutOfSequenceFragments (uint32_t msgID, TunnelMessageBlockEx & msg);
		void AddIncompleteCurrentMessage ();

	private:
		std::unordered_map<uint32_t, TunnelMessageBlockEx> m_IncompleteMessages;
		std::unordered_map<uint64_t, Fragment> m_OutOfSequenceFragments; // (msgID << 32 | fragment#) -> fragment
		bool m_IsInbound;
		size_t m_NumReceivedBytes;
		std::atomic<uint32_t> m_CheckedCells { 0 };
		std::atomic<uint64_t> m_LastReceiveTime; // milliseconds since epoch
		TunnelMessageBlockEx m_CurrentMessage;
		uint32_t m_CurrentMsgID;
		// I2NP messages to send
		std::list<std::shared_ptr<i2p::I2NPMessage>> m_I2NPMsgs; // to send
		i2p::data::IdentHash m_CurrentHash; // send msgs to
		std::unique_ptr<TunnelTransportSender> m_Sender;
	};
}
}

#endif
