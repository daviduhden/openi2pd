/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: fuzz initialize.
 *
 * Shared libFuzzer initialization. The harness does not start the async
 * log worker, so parser diagnostics would fill the bounded log queue.
 * Disable logging before input processing to keep per-input diagnostic
 * allocation and queue saturation out of the fuzz loop.
 *
 */

#include "Log.h"

extern "C" int LLVMFuzzerInitialize (int *, char ***)
{
	i2p::log::Logger ().SetLogLevel ("none");
	return 0;
}
