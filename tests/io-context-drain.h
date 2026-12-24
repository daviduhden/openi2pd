/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */

#ifndef I2PD_TEST_IO_CONTEXT_DRAIN_H
#define I2PD_TEST_IO_CONTEXT_DRAIN_H

#include <cassert>
#include <boost/asio/io_context.hpp>

namespace i2p::test
{
/*
 * Run every ready handler, including handlers posted by an earlier ready
 * handler. One poll() call is not guaranteed to drain chained posts on
 * every supported Boost.Asio version.
 */
inline void DrainReadyHandlers (boost::asio::io_context & service)
{
	for (unsigned pass = 0; pass < 1024; ++pass)
	{
		if (service.stopped ()) service.restart ();
		if (service.poll () == 0) return;
	}
	assert (false && "io_context did not drain its ready handlers");
}
}
#endif
