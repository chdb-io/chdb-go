//go:build !windows

package chdbpurego

import (
	"bytes"
	"testing"
	"unsafe"
)

// TestSignalHandlersPreservedAcrossConnect is the regression guard for issue
// #30. It snapshots the kernel sigaction state for SIGSEGV/SIGABRT/SIGBUS/
// SIGILL/SIGFPE/SIGURG before and after opening a chdb connection and fails
// if libchdb manages to overwrite any of them.
//
// Without the fix, libchdb's BaseDaemon code overwrites these handlers with
// its own crash-reporting code (and chdb_set_signal_handlers_enabled(0) makes
// it worse — it wipes the handlers to SIG_DFL as a side effect). Either case
// breaks Go's stack growth and panic recovery; under load it surfaces as the
// rare std::mutex::unlock crash reported on macOS arm64.
func TestSignalHandlersPreservedAcrossConnect(t *testing.T) {
	if !signalProtectionAvailable() {
		t.Skip("libchdb does not export chdb_set_signal_handlers_enabled; protection disabled on this build")
	}
	before := snapshotSignalHandlers()

	conn, err := NewConnectionFromConnString(":memory:")
	if err != nil {
		t.Fatalf("connect: %v", err)
	}
	res, err := conn.Query("SELECT 1", "CSV")
	if err != nil {
		t.Fatalf("query: %v", err)
	}
	if res != nil {
		res.Free()
	}
	conn.Close()

	after := snapshotSignalHandlers()

	// Only compare the handler pointer (first 8 bytes of struct sigaction
	// on every platform we target). The rest of the struct contains
	// sa_mask / sa_flags / sa_restorer which libchdb is free to touch via
	// sigprocmask without breaking Go.
	for i, sig := range signalsToProtect {
		if !bytes.Equal(before[i][:8], after[i][:8]) {
			t.Errorf("sig=%d: handler pointer changed across chdb_connect\n  before=% x\n  after =% x",
				sig, before[i][:8], after[i][:8])
		}
	}
}

// TestSignalHandlersRestoredAfterPanic models the failure mode flagged in PR
// review: if the section between snapshot and restore panics, the inline
// "restore" call would be skipped and the rest of the process would be left
// with the wiped sigaction state. Using `defer restoreSignalHandlers(saved)`
// makes the restore unconditional. This test wipes a handler, panics, and
// asserts that on unwinding the handler is back to what we snapshotted.
func TestSignalHandlersRestoredAfterPanic(t *testing.T) {
	if !signalProtectionAvailable() {
		t.Skip("libchdb does not export chdb_set_signal_handlers_enabled; protection disabled on this build")
	}
	initial := snapshotSignalHandlers()

	recovered := false
	func() {
		defer func() {
			if r := recover(); r != nil {
				recovered = true
			}
		}()

		saved := snapshotSignalHandlers()
		defer restoreSignalHandlers(saved)

		// Simulate libchdb wiping every protected handler to SIG_DFL.
		var dflBuf [sigactionBufSize]byte // zeroed = SIG_DFL on every POSIX
		for _, sig := range signalsToProtect {
			libcSigaction(sig, unsafe.Pointer(&dflBuf[0]), nil)
		}

		// Confirm the simulated wipe took effect — otherwise the test is
		// vacuously passing.
		wiped := snapshotSignalHandlers()
		for i, sig := range signalsToProtect {
			if bytes.Equal(saved[i][:8], wiped[i][:8]) {
				t.Fatalf("sig=%d: simulated wipe didn't change handler; libcSigaction call may be broken", sig)
			}
		}

		panic("simulating a C++ exception propagating out of chdb_connect")
	}()

	if !recovered {
		t.Fatal("expected panic to be recovered by outer defer")
	}

	after := snapshotSignalHandlers()
	for i, sig := range signalsToProtect {
		if !bytes.Equal(initial[i][:8], after[i][:8]) {
			t.Errorf("sig=%d: handler NOT restored after panic\n  initial=% x\n  after  =% x",
				sig, initial[i][:8], after[i][:8])
		}
	}
}
