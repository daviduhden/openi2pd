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
	// Checked calls return 1 for success, 0 for invalid sequencing, a
	// concurrent operation or a native failure. No exception crosses the
	// ABI. The original void functions discard this status for compatibility.
	int C_TryInitI2P (int argc, char * argv[], const char * appName);
	void C_InitI2P (int argc, char * argv[], const char * appName);
	// Release crypto initialized by C_InitI2P after C_StopI2P returns.
	int C_TryTerminateI2P (void);
	void C_TerminateI2P (void);
	// Start logging, NetDB, transports, tunnels and the router context.
	// No log stream is passed, so the core opens <appName>.log below the
	// detected data directory.
	int C_TryStartI2P (void);
	void C_StartI2P (void);
	// Stop the router components and logger; TerminateI2P stays separate.
	int C_TryStopI2P (void);
	void C_StopI2P (void);
	// Request a transport peer test after startup and any UPnP setup.
	int C_TryRunPeerTest (void);
	void C_RunPeerTest (void);

#ifdef __cplusplus
}
#endif

#endif
