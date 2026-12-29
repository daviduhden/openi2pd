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
/// Call before StartI2P(); crypto failure throws and option misuse
/// exits.
void InitI2P (int argc, char * argv[], const char * appName);
/// Release process-wide crypto state. Stop router services and
/// destroy destinations first.
void TerminateI2P ();
/// Install @a logStream as the log destination, or `<appName>.log`
/// in the data directory when null, then start the logger and
/// initialize transports, then start netDb, transports, tunnels and
/// the router context. Invalid explicit routes stop startup before
/// transport admission. This legacy void interface reports errors via the log.
void StartI2P (std::shared_ptr<std::ostream> logStream = nullptr);
/// Stop the router context, tunnels, transports, netDb and logger
/// in reverse order. Does not terminate crypto.
void StopI2P ();
void RunPeerTest (); // should be called after UPnP
}

#endif
