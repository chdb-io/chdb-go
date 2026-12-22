// Package winfs holds what Windows needs around paths and open files, for all
// packages of this module. On other systems its functions add nothing.
package winfs

import (
	"os"
	"runtime"
)

// TrimDriveSlash turns the "/C:/dir" that is left of file:///C:/dir into
// "C:/dir" on Windows. On other systems "/C:/dir" is a path of its own and is
// returned unchanged.
func TrimDriveSlash(path string) string {
	if runtime.GOOS == "windows" && len(path) >= 3 && path[0] == '/' && path[2] == ':' {
		return path[1:]
	}
	return path
}

// RemoveAll is os.RemoveAll with RetryInUse, for a directory the engine used.
func RemoveAll(path string) error {
	return RetryInUse(func() error { return os.RemoveAll(path) })
}
