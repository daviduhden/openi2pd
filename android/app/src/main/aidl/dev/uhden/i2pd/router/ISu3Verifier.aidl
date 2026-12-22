// See the LICENSE file at the top of the project tree for copyright
// and license details. openi2pd: isolated SU3 verifier.

package dev.uhden.i2pd.router;

// Synchronous requests preserve Binder caller PID authority.
interface ISu3Verifier {
    byte[] step(long generation, int operation, int index, in byte[] data);
}
