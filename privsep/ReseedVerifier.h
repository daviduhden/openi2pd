/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: confined SU3 validation and archive extraction.
 */
#ifndef I2PD_PRIVSEP_RESEED_VERIFIER_H
#define I2PD_PRIVSEP_RESEED_VERIFIER_H

#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__OpenBSD__) || defined(_WIN32)
#include <memory>
#include "Reseed.h"

namespace i2p::privsep
{
/// Start one worker before pledge. Null means handshake failure.
/// Release after cancellation and join of the last reseed job.
std::shared_ptr<data::ReseedVerifier> MakeReseedVerifier ();

#ifdef _WIN32
class WindowsChannel;
/// Borrow the authenticated child pipe for its entire worker loop.
int RunWindowsReseedVerifier (WindowsChannel & channel);
#else
/// Adopt the authenticated child endpoint. Serve no files or URLs.
int RunReseedVerifier (int fd);
#endif
}
#endif
#endif
