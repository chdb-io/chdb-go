package chdbpurego

import (
	"os"
	"os/exec"
	"path/filepath"

	"golang.org/x/sys/windows"
)

// installHint is the first remedy a failed search suggests.
const installHint = "download windows-x86_64-libchdb.tar.gz:  https://github.com/chdb-io/chdb-core/releases"

// Windows has no conventional directory for shared libraries.
var systemLibDirs []string

// lookPath finds a file in the directories of PATH. exec.LookPath is not used
// because on Windows it looks in the current directory first, and a copy there
// makes it fail instead of returning the one on PATH.
func lookPath(name string) (string, error) {
	for _, dir := range filepath.SplitList(os.Getenv("PATH")) {
		if !filepath.IsAbs(dir) {
			continue
		}
		path := filepath.Join(dir, name)
		if fi, err := os.Stat(path); err == nil && !fi.IsDir() {
			return path, nil
		}
	}
	return "", exec.ErrNotFound
}

// dlopenLibrary is the single place the loader flags are chosen. These keep the
// current directory and PATH out of the search, both for the bare-name candidate
// and for what the library itself imports, so that a DLL planted in the current
// directory is never loaded.
func dlopenLibrary(path string) (uintptr, error) {
	flags := uintptr(windows.LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)
	if filepath.IsAbs(path) {
		// Not valid with a bare name.
		flags |= windows.LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR
	}
	h, err := windows.LoadLibraryEx(path, 0, flags)
	return uintptr(h), err
}

func lookupSymbol(lib uintptr, name string) (uintptr, error) {
	return windows.GetProcAddress(windows.Handle(lib), name)
}
