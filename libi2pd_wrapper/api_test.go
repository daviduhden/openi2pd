// See the LICENSE file at the top of the project tree for copyright
// and license details.

package api

import (
	"os"
	"path/filepath"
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

// Initialization may queue the signed descriptor before the host chooses
// whether to start services. Keep all keys in an ephemeral test directory.
func TestEmbeddedConfigurationAndDrain(t *testing.T) {
	dir := t.TempDir()
	state := filepath.Join(dir, "state")
	config := filepath.Join(dir, "host.conf")
	args := []string{"host", "--conf=" + config, "--datadir=" + state}
	if C_TryStopI2P() != 0 || C_TryTerminateI2P() != 0 {
		t.Fatal("idle router accepted a lifecycle operation")
	}
	for _, contents := range []string{"", "port=synthetic-marker\n", "[privsep]\nnetwork=true\n"} {
		if contents != "" {
			if err := os.WriteFile(config, []byte(contents), 0600); err != nil {
				t.Fatal(err)
			}
		}
		if err := InitI2P(args, "openi2pd-test"); err == nil || strings.Contains(err.Error(), "synthetic-marker") {
			t.Fatal("expected a redacted file or worker refusal")
		}
		if _, err := os.Stat(state); !os.IsNotExist(err) {
			t.Fatal("rejected configuration touched the data directory")
		}
	}
	if err := os.WriteFile(config, []byte("[privsep]\nenabled=false\n"), 0600); err != nil {
		t.Fatal(err)
	}
	if err := InitI2P(args, "openi2pd-test"); err != nil {
		t.Fatal(err)
	}
	lease, err := os.Lstat(filepath.Join(state, "i2pd.lock"))
	if err != nil || !lease.Mode().IsRegular() || lease.Size() != 0 {
		t.Fatal("missing or invalid directory lease")
	}
	if InitI2P(args, "openi2pd-test") == nil || C_TryStopI2P() != 0 {
		t.Fatal("ready router accepted duplicate initialization or stop")
	}
	if C_TryTerminateI2P() != 1 || C_TryTerminateI2P() != 0 {
		t.Fatal("expected one successful termination")
	}
	current, err := os.Lstat(filepath.Join(state, "i2pd.lock"))
	if err != nil || !os.SameFile(lease, current) {
		t.Fatal("termination replaced the shared lock file")
	}
	info, err := os.Stat(filepath.Join(state, "router.info"))
	if err != nil || !info.Mode().IsRegular() || info.Size() == 0 {
		t.Fatal("initial descriptor not committed before termination")
	}
}
