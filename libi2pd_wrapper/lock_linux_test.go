// See the LICENSE file at the top of the project tree for copyright
// and license details.

package api

import (
	"os"
	"path/filepath"
	"syscall"
	"testing"
)

func TestDirectoryLeaseRefusal(t *testing.T) {
	dir := t.TempDir()
	state := filepath.Join(dir, "state")
	if err := os.Mkdir(state, 0700); err != nil {
		t.Fatal(err)
	}
	owner, err := os.OpenFile(filepath.Join(state, "i2pd.lock"), os.O_CREATE|os.O_EXCL|os.O_RDWR, 0600)
	if err != nil {
		t.Fatal(err)
	}
	defer owner.Close()
	args := []string{"host", "--datadir=" + state}
	refuse := func() {
		t.Helper()
		if InitI2P(args, "openi2pd-test") == nil || C_TryTerminateI2P() != 0 {
			t.Fatal("initialization should have failed before touching router state")
		}
	}
	lock := func(mode int) {
		t.Helper()
		if err := syscall.Flock(int(owner.Fd()), mode|syscall.LOCK_NB); err != nil {
			t.Fatal(err)
		}
	}
	// Linux flock is scoped to an open file description, even when both
	// contenders run in the same process.
	lock(syscall.LOCK_EX)
	refuse()
	entries, err := os.ReadDir(state)
	if err != nil || len(entries) != 1 || entries[0].Name() != "i2pd.lock" {
		t.Fatal("contending initialization wrote into another instance's directory")
	}
	lock(syscall.LOCK_UN)

	// A refused child directory must roll back a successful acquisition.
	if err := os.Symlink(dir, filepath.Join(state, "tags")); err != nil {
		t.Fatal(err)
	}
	refuse()
	lock(syscall.LOCK_EX)
}
