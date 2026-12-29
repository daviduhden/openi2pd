/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: RouterAPI.
 * Router lifecycle declarations shared with the C adapter. Keep this
 * header independent of transport, provider and destination headers.
 */

#ifndef I2PD_ROUTER_API_H
#define I2PD_ROUTER_API_H

#include <iosfwd>
#include <memory>

namespace i2p::api
{
/// Parse command-line options and finalize config, initialize
/// directories, crypto and router state, and set the app name.
/// Call before StartI2P(). Supply a single application name and either
/// zero arguments or a vector starting with the host's program name.
/// Errors throw. Host help and version flags never terminate the process.
/// Only an explicit --conf selects a file. Worker options require the daemon.
/// Serialize lifecycle calls. Init takes the daemon's exclusive directory
/// lock before touching session state. Stop keeps it for a possible restart.
void InitI2P (int argc, char * argv[], const char * appName);
/// Release process-wide crypto state and the directory lock. Stop router services and
/// destroy destinations first. Failure to drain pending writes throws.
/// Retry termination before changing directories or reinitializing.
void TerminateI2P ();
/// Install @a logStream as the log destination, or `<appName>.log`
/// in the data directory when null, then start the logger and
/// initialize transports, then start netDb, transports, tunnels and
/// the router context. Invalid explicit routes stop startup before
/// transport admission. This legacy void interface reports errors via the log.
void StartI2P (std::shared_ptr<std::ostream> logStream = nullptr);
/// Return false if the required services could not start. Exceptions
/// propagate after rolling back partial startup.
[[nodiscard]] bool TryStartI2P (std::shared_ptr<std::ostream> logStream = nullptr);
/// Stop the router context, tunnels, transports, netDb and logger
/// in reverse order. Does not terminate crypto.
void StopI2P ();
void RunPeerTest (); // should be called after UPnP
}

#endif
