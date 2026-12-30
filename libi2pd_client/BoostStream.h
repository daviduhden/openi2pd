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

#include <algorithm>
#include <memory>
#include <type_traits>
#include <utility>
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

		/// Transfer a nonempty prefix. The caller retains the underlying
		/// bytes through completion. The sequence itself may be temporary.
		/// AsyncReceive drains queued bytes on the destination executor
		/// before reporting EOF or reset, even after a peer close.
		template <typename MutableBufferSequence, typename ReadHandler>
		void async_read_some (const MutableBufferSequence & bufs, ReadHandler && handler)
		{
			const auto buffer = FirstBuffer (bufs);
			auto complete = Completion (std::forward<ReadHandler> (handler));
			if (!buffer.size ()) return complete ({ }, 0);
			m_Stream->AsyncReceive (buffer, std::move (complete), m_ReceiveTimeout);
		}

		/// Gather a bounded prefix before moving the handler. Keep
		/// HTTP header fragments together in the same queued send.
		/// The composed writer advances on consumption or cancellation.
		template <typename ConstBufferSequence, typename WriteHandler>
		void async_write_some (const ConstBufferSequence & bufs, WriteHandler && handler)
		{
			size_t size = 0;
			const auto end = boost::asio::buffer_sequence_end (bufs);
			for (auto it = boost::asio::buffer_sequence_begin (bufs); it != end && size < MAX_TRANSFER; ++it)
			{
				const boost::asio::const_buffer buffer = *it;
				size += std::min (buffer.size (), MAX_TRANSFER - size);
			}
			if (!size) return Completion (std::forward<WriteHandler> (handler)) ({ }, 0);
			auto send = std::make_shared<i2p::stream::SendBuffer> (size);
			const auto copied = boost::asio::buffer_copy (boost::asio::buffer (send->buf, size), bufs);
			auto complete = Completion (std::forward<WriteHandler> (handler));
			if (copied != size) return complete (boost::asio::error::invalid_argument, 0);
			send->handler = std::move (complete);
			m_Stream->Send (std::move (send));
		}

	private:
		static constexpr size_t MAX_TRANSFER = 64 * 1024;

		template <typename Sequence>
		static boost::asio::mutable_buffer FirstBuffer (const Sequence & bufs)
		{
			const auto end = boost::asio::buffer_sequence_end (bufs);
			for (auto it = boost::asio::buffer_sequence_begin (bufs); it != end; ++it)
			{
				const boost::asio::mutable_buffer buffer = *it;
				if (buffer.size ()) return boost::asio::buffer (buffer, MAX_TRANSFER);
			}
			return { };
		}

		// The stream's SendHandler may be std::function. Keep move-only
		// composed operations alive on either backend and run their next
		// step outside queue accounting. Both contexts must keep running
		// while a paused write waits for a new send window.
		template <typename Handler>
		auto Completion (Handler && handler)
		{
			auto executor = boost::asio::get_associated_executor (handler, get_executor ());
			auto owned = std::make_shared<std::decay_t<Handler>> (std::forward<Handler> (handler));
			return [owned = std::move (owned), streamWork = boost::asio::make_work_guard (get_executor ()),
					   work = boost::asio::make_work_guard (executor)] (
					   const boost::system::error_code & ec, size_t count)
			{
				// A composed operation may submit its next chunk from a
				// different executor. Keep the stream running until then.
				boost::asio::post (work.get_executor (),
					[owned, streamWork, ec, count]
					{
						(void)streamWork;
						std::move (*owned) (ec, count);
					});
			};
		}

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
	const auto fallback = s ? stream.get_executor () : boost::asio::any_io_executor (boost::asio::system_executor ());
	const auto executor = boost::asio::get_associated_executor (handler, fallback);
	boost::system::error_code result;
	if (s) s->AsyncClose ();
	else result = boost::asio::error::not_connected;
	// Report close submission asynchronously. The stream owns FIN delivery.
	boost::asio::post (executor, [handler = std::forward<TeardownHandler> (handler), result] () mutable
		{ std::move (handler) (result); });
}
}
#endif
