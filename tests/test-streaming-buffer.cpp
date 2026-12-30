/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test streaming buffer.
 *
 * Checks the owning Streaming SendBuffer and span constructors copy
 * caller memory, expose owned writable storage, and keep queued bytes
 * alive after the producer releases its buffer.
 *
 */

#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "Streaming.h"

int main ()
{
	const uint8_t source[] = { 0x10, 0x20, 0x30, 0x40 };
	i2p::stream::SendBuffer copy (source, sizeof (source), i2p::stream::SendHandler ());
	assert (copy.GetRemainingSize () == sizeof (source));
	assert (std::memcmp (copy.GetRemaningBuffer (), source, sizeof (source)) == 0);

	// The constructor must copy, not retain a caller stack pointer.
	const uint8_t * view = copy.GetRemaningBuffer ();
	assert (view != source);
	assert (view[0] == 0x10);

	i2p::stream::SendBuffer fromSpan { std::span<const uint8_t> (source), i2p::stream::SendHandler () };
	assert (fromSpan.GetRemainingSize () == sizeof (source));
	assert (std::memcmp (fromSpan.GetRemaningBuffer (), source, sizeof (source)) == 0);

	// The writable constructor still exposes an owned, writable buffer.
	i2p::stream::SendBuffer writable (sizeof (source));
	assert (writable.buf != nullptr);
	std::memcpy (writable.buf, source, sizeof (source));
	assert (std::memcmp (writable.GetRemaningBuffer (), source, sizeof (source)) == 0);

	// A queue owns its buffers: dropping the producer's shared_ptr and
	// reusing the source must not change the bytes later copied by Get().
	i2p::stream::SendBufferQueue queue;
	auto queued = std::make_shared<i2p::stream::SendBuffer> (sizeof (source));
	std::memcpy (queued->buf, source, sizeof (source));
	queue.Add (std::move (queued));
	assert (!queued);
	uint8_t out[sizeof (source)] = { };
	assert (queue.Get (out, sizeof (out)) == sizeof (source));
	assert (std::memcmp (out, source, sizeof (source)) == 0);
	assert (queue.IsEmpty ());

	// A shared alias must neither delay completion nor report it again.
	// The first callback observes the fully published partial tail and
	// cancels it while Get still owns the completed prefix.
	using i2p::stream::SendBuffer;
	unsigned completed = 0, canceled = 0;
	auto first = std::make_shared<SendBuffer> (source, sizeof (source),
		[&] (const boost::system::error_code & ec, size_t count)
		{
			assert (!ec && count == sizeof (source));
			assert (queue.GetSize () == 2 && !queue.IsEmpty ());
			++completed;
			queue.CleanUp ();
		});
	auto second = std::make_shared<SendBuffer> (source, sizeof (source),
		[&] (const boost::system::error_code & ec, size_t count)
		{
			assert (ec == boost::asio::error::operation_aborted && count == 2);
			assert (!queue.GetSize () && queue.IsEmpty ());
			++canceled;
			queue.CleanUp ();
		});
	auto alias = first;
	queue.Add (std::move (first));
	queue.Add (std::move (second));
	uint8_t prefix[sizeof (source) + 2] { };
	assert (queue.Get (prefix, sizeof (prefix)) == sizeof (prefix));
	assert (!std::memcmp (prefix, source, sizeof (source)) && !std::memcmp (prefix + sizeof (source), source, 2));
	assert (completed == 1 && canceled == 1);
	alias->Cancel ();
	alias.reset ();
	assert (completed == 1 && canceled == 1);

	// A bad segment total must never expose uninitialized tail bytes or
	// silently drop a suffix. The caller retains any unsubmitted request.
	const std::vector<std::pair<const uint8_t *, size_t>> segments { { source, 2 }, { source + 2, 2 } };
	for (const size_t size : { sizeof (source) - 1, sizeof (source) + 1 })
	{
		bool refused = false;
		try
		{
			SendBuffer invalid (segments, size, { });
		}
		catch (const std::invalid_argument &)
		{
			refused = true;
		}
		assert (refused);
	}

	return 0;
}
