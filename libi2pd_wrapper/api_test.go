// See the LICENSE file at the top of the project tree for copyright
// and license details.

package api

import (
	"strings"
	"testing"
)

// Only drive rejected initializations. No service, proxy or router starts.
func TestHostArgumentBoundary(t *testing.T) {
	const marker = "synthetic-argument-marker"
	base := []string{"host", "--datadir=" + t.TempDir(), "--version", "--host-only"}
	for _, arg := range []string{
		"--port=" + marker,
		"--ntcp2.proxy=http://" + marker + "@localhost:8080",
		"--reseed.verify=false",
		"--port=1234\x00" + marker,
	} {
		err := InitI2P(append(base, arg), "openi2pd-test")
		if err == nil || strings.Contains(err.Error(), marker) {
			t.Fatal("expected a redacted initialization refusal")
		}
	}
	for _, name := range []string{"", "..", "invalid/name", "app\x00suffix"} {
		if InitI2P(base, name) == nil {
			t.Fatal("invalid application name accepted")
		}
	}
	// The original entry point still accepts a pointer into a string
	// slice. It must copy every argument, including the final refusal.
	args := append(base, "--port="+marker)
	C_InitI2P(len(args), &args[0], "openi2pd-test")
	if C_TryTerminateI2P() != 0 {
		t.Fatal("rejected initialization left the adapter ready")
	}
}
