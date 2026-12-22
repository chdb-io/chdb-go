//go:build !windows

package chdbpurego

import (
	"os/exec"

	"github.com/ebitengine/purego"
)

// installHint is the first remedy a failed search suggests.
const installHint = "install the library system-wide:  curl -sL https://lib.chdb.io | bash"

var systemLibDirs = []string{"/usr/local/lib", "/opt/homebrew/lib", "/usr/lib"}

func lookPath(name string) (string, error) { return exec.LookPath(name) }

// dlopenLibrary is the single place the loader flags are chosen. RTLD_GLOBAL is
// required: the engine's own internal references resolve against the global
// namespace once it is loaded.
func dlopenLibrary(path string) (uintptr, error) {
	return purego.Dlopen(path, purego.RTLD_NOW|purego.RTLD_GLOBAL)
}

func lookupSymbol(lib uintptr, name string) (uintptr, error) {
	return purego.Dlsym(lib, name)
}
