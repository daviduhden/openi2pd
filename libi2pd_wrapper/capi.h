/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: capi.
 *
 * C entry points expose the embedded router lifecycle and a transport
 * peer test to cgo, SWIG and other non-C++ callers.
 *
 */

#ifndef CAPI_H__
#define CAPI_H__

#ifdef __cplusplus
extern "C"
{
#endif

	// One embedding process controls one router lifecycle: initialize,
	// start, stop, then release crypto. argv is parsed synchronously and
	// appName is copied, so neither pointer needs to outlive the call.
	// These shims do not return an error status; failures from the C++
	// API (for example missing crypto providers) unwind as exceptions.
	void C_InitI2P (int argc, char * argv[], const char * appName);
	// Release crypto initialized by C_InitI2P after C_StopI2P returns.
	void C_TerminateI2P ();
	// Start logging, NetDB, transports, tunnels and the router context.
	// No log stream is passed, so the core opens <appName>.log below the
	// detected data directory.
	void C_StartI2P ();
	// Stop the router components and logger; TerminateI2P stays separate.
	void C_StopI2P ();
	// Request a transport peer test after startup and any UPnP setup.
	void C_RunPeerTest ();

#ifdef __cplusplus
}
#endif

#endif
