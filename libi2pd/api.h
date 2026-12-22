/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: api.
 *
 * Declares the embeddable libi2pd API for starting and stopping the
 * router and for creating, using and destroying local destinations and
 * stream connections.
 *
 */

#ifndef API_H__
#define API_H__

#include <memory>
#include <iostream>
#include "Identity.h"
#include "Destination.h"
#include "Streaming.h"
#include "util.h"

namespace i2p
{
namespace api
{
	/// Parse command-line options and finalize config, initialize
	/// directories, crypto and router state, and set the app name.
	/// Call before StartI2P(); crypto failure throws and option misuse
	/// exits.
	void InitI2P (int argc, char * argv[], const char * appName);
	/// Release process-wide crypto state. Stop router services and
	/// destroy destinations first.
	void TerminateI2P ();
	/// Install @a logStream as the log destination, or `<appName>.log`
	/// in the data directory when null, then start the logger and
	/// initialize transports, then start netDb, transports, tunnels and
	/// the router context.
	void StartI2P (std::shared_ptr<std::ostream> logStream = nullptr);
	/// Stop the router context, tunnels, transports, netDb and logger
	/// in reverse order. Does not terminate crypto.
	void StopI2P ();
	void RunPeerTest (); // should be called after UPnP

	// destinations
	/// Create and start a local destination from existing private
	/// keys. The handle owns a running destination; stop it with
	/// DestroyLocalDestination() and release the shared_ptr only after
	/// its service has stopped.
	std::shared_ptr<i2p::client::ClientDestination> CreateLocalDestination (
		const i2p::data::PrivateKeys & keys, bool isPublic = true, const i2p::util::Mapping * params = nullptr);
	/// Create and start a destination with fresh random keys.
	/// Transient destinations are usually not published; provider
	/// failure throws.
	std::shared_ptr<i2p::client::ClientDestination> CreateLocalDestination (bool isPublic = false,
		i2p::data::SigningKeyType sigType = i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519,
		const i2p::util::Mapping * params = nullptr);
	/// Request an orderly stop of @a dest; the caller's shared_ptr may
	/// keep the object alive until outstanding users release it.
	void DestroyLocalDestination (std::shared_ptr<i2p::client::ClientDestination> dest);

	// streams
	/// Begin an asynchronous LeaseSet lookup for @a remote; a
	/// successful result is cached by the destination.
	void RequestLeaseSet (std::shared_ptr<i2p::client::ClientDestination> dest, const i2p::data::IdentHash & remote);
	/// Return a connecting stream when a cached LeaseSet is available
	/// and stream creation succeeds; otherwise request the LeaseSet or
	/// return null. The caller owns the stream and should close it with
	/// DestroyStream().
	std::shared_ptr<i2p::stream::Stream> CreateStream (
		std::shared_ptr<i2p::client::ClientDestination> dest, const i2p::data::IdentHash & remote);
	/// Register @a acceptor for incoming streams on @a dest.
	void AcceptStream (std::shared_ptr<i2p::client::ClientDestination> dest,
		const i2p::stream::StreamingDestination::Acceptor & acceptor);
	/// Request closing @a stream; the destination service performs
	/// teardown and drops its reference.
	void DestroyStream (std::shared_ptr<i2p::stream::Stream> stream);
}
}

#endif
