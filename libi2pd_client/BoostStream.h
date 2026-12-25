/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: BoostStream.
 *
 * Adapts an I2P streaming socket to the Boost.Asio asynchronous
 * read/write stream concepts so Boost.Beast HTTP and WebSocket code can
 * use it directly. Reads honor the stream receive timeout; Beast
 * teardown closes the stream.
 *
 */

#ifndef BOOST_STREAM_H_
#define BOOST_STREAM_H_

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include "Streaming.h"

namespace i2p
{
namespace client
{
	class BoostAsyncStream // for boost::beast and boost::asio
	{
	public:
		using executor_type = boost::asio::any_io_executor;
		using lowest_layer_type = BoostAsyncStream;

		BoostAsyncStream (
			std::shared_ptr<i2p::stream::Stream> stream, int receiveTimeout = i2p::stream::MAX_RECEIVE_TIMEOUT)
			: m_Stream (stream)
			, m_ReceiveTimeout (receiveTimeout)
		{
		}

		std::shared_ptr<i2p::stream::Stream> GetStream () const { return m_Stream; }

		// AsyncStream
		executor_type get_executor () noexcept { return m_Stream->GetService ().get_executor (); }
		// Lowest-layer access required by boost::asio::ssl::stream.
		BoostAsyncStream & lowest_layer () noexcept { return *this; }
		const BoostAsyncStream & lowest_layer () const noexcept { return *this; }

		// AsyncReadStream. Try the stream's buffered receive path
		// synchronously, then post the completion to the stream executor.
		// If nothing is buffered, AsyncReceive is armed on the first
		// buffer only with m_ReceiveTimeout; a closed or terminated stream
		// completes with EOF. The handler always runs on get_executor().
		template <typename MutableBufferSequence, typename ReadHandler>
		void async_read_some (const MutableBufferSequence & bufs, ReadHandler && handler)
		{
			size_t received = 0;
			for (auto it = boost::asio::buffer_sequence_begin (bufs); it != boost::asio::buffer_sequence_end (bufs);
				it++)
			{
				auto len = m_Stream->ReadSome ((uint8_t *)it->data (), it->size ());
				received += len;
				if (received < it->size ()) break;
			}
			if (received > 0) // we have some data
				boost::asio::post (get_executor (), [received, handler = std::move (handler)] () mutable
					{ handler (boost::system::error_code (), received); });
			else if (m_Stream->GetStatus () == i2p::stream::eStreamStatusClosed
				|| m_Stream->GetStatus () == i2p::stream::eStreamStatusTerminated)
				//  return eof
				boost::asio::post (get_executor (), [handler = std::move (handler)] () mutable
					{ handler (boost::asio::error::make_error_code (boost::asio::error::eof), 0); });
			else if (bufs.size () > 0) // wait for incoming data
				m_Stream->AsyncReceive (
					*boost::asio::buffer_sequence_begin (bufs), std::move (handler), m_ReceiveTimeout);
			else
				boost::asio::post (get_executor (),
					[handler = std::move (handler)] () mutable { handler (boost::system::error_code (), 0); });
		}

		// AsyncWriteStream. Copy the buffer sequence into a SendBuffer
		// before returning. With C++23 move-only handlers the completion
		// is owned by that buffer and runs when the stream consumes it or
		// cancels it; otherwise the handler is posted right after enqueue
		// and reports locally accepted bytes, not remote delivery.
		template <typename ConstBufferSequence, typename WriteHandler>
		void async_write_some (const ConstBufferSequence & bufs, WriteHandler && handler)
		{
			std::vector<std::pair<const uint8_t *, size_t>> bufsToSend;
			size_t sent = 0;
			for (auto it = boost::asio::buffer_sequence_begin (bufs); it != boost::asio::buffer_sequence_end (bufs);
				it++)
			{
				const auto & buf = *it;
				sent += buf.size ();
				bufsToSend.push_back ({ (const uint8_t *)buf.data (), buf.size () });
			}
			if (sent)
			{
#ifdef __cpp_lib_move_only_function // with C++23
				// we can save handler with SendBuffer
				auto sendBuffer = std::make_shared<i2p::stream::SendBuffer> (bufsToSend, sent, std::move (handler));
#else
				// we can't save handler with SendBuffer due to lack of
				// std::move_only_function
				auto sendBuffer = std::make_shared<i2p::stream::SendBuffer> (bufsToSend, sent, nullptr);
#endif
				m_Stream->Send (std::move (sendBuffer));
#ifndef __cpp_lib_move_only_function // no std::move_only_function
				// invoke handler right after send
				boost::asio::post (get_executor (),
					[sent, handler = std::move (handler)] () mutable { handler (boost::system::error_code (), sent); });
#endif
			}
			else
				boost::asio::post (get_executor (),
					[handler = std::move (handler)] () mutable { handler (boost::system::error_code (), 0); });
		}

	private:
		std::shared_ptr<i2p::stream::Stream> m_Stream;
		int m_ReceiveTimeout;
	};
}
}

namespace boost::beast
{
// for websockets over BoostAsyncStream
template <typename TeardownHandler>
void async_teardown (boost::beast::role_type, i2p::client::BoostAsyncStream & stream, TeardownHandler && handler)
{
	auto s = stream.GetStream ();
	if (s) s->AsyncClose ();
	handler (boost::system::error_code ()); // TODO: check stream's status
}
}
#endif
