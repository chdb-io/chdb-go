//go:build !windows

package chdbpurego

import (
	"syscall"
	"unsafe"

	"github.com/ebitengine/purego"
)

// sigactionBufSize is large enough to hold a struct sigaction on every
// platform we care about: 16 B on macOS, ~152 B on glibc/Linux.
const sigactionBufSize = 256

// signalsToProtect lists the signals the Go runtime owns and must keep
// owning. libchdb's chdb_set_signal_handlers_enabled(0) wipes the kernel's
// handler list for the same set as a side effect; we save and restore these
// around that call so Go's handlers survive.
//
// Signal numbers are NOT the same on Linux and macOS (e.g. SIGBUS is 10 on
// Darwin but 7 on Linux; SIGURG is 16 on Darwin but 23 on Linux). Use the
// syscall package's per-platform constants so the values resolve correctly
// at compile time on each OS.
var signalsToProtect = []int{
	int(syscall.SIGILL),
	int(syscall.SIGABRT),
	int(syscall.SIGFPE),
	int(syscall.SIGBUS),
	int(syscall.SIGSEGV),
	int(syscall.SIGURG), // Go uses SIGURG for async preemption
}

// libcSigaction is the libc sigaction(2) function, resolved from whichever
// libc the process was already linked against. We pass opaque buffers
// rather than typed structs so the same code works for the differently-
// laid-out struct sigaction on macOS vs glibc.
var libcSigaction func(sig int, act, oact unsafe.Pointer) int

func loadSigaction() {
	// Prefer the empty-path form: on Linux (glibc, musl) dlopen("") returns
	// a handle to the running process's symbol table, which always contains
	// sigaction because libc is already loaded by the Go runtime. No path
	// to maintain.
	libc, err := purego.Dlopen("", purego.RTLD_NOW)
	if err != nil {
		// macOS dyld interprets "" as a file lookup, not as "current
		// process", so the empty-path form fails. Fall back to libSystem,
		// which is always present and always contains sigaction.
		libc, err = purego.Dlopen("/usr/lib/libSystem.B.dylib", purego.RTLD_NOW)
	}
	if err != nil {
		panic("chdb-purego: cannot resolve sigaction(2): " + err.Error())
	}
	purego.RegisterLibFunc(&libcSigaction, libc, "sigaction")
}

// snapshotSignalHandlers stores the current sigaction state for the signals
// we need to protect, in opaque buffers.
func snapshotSignalHandlers() [][sigactionBufSize]byte {
	saved := make([][sigactionBufSize]byte, len(signalsToProtect))
	for i, sig := range signalsToProtect {
		libcSigaction(sig, nil, unsafe.Pointer(&saved[i][0]))
	}
	return saved
}

// restoreSignalHandlers writes a previously-snapshotted sigaction state back.
func restoreSignalHandlers(saved [][sigactionBufSize]byte) {
	for i, sig := range signalsToProtect {
		libcSigaction(sig, unsafe.Pointer(&saved[i][0]), nil)
	}
}
