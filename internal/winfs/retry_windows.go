package winfs

import (
	"errors"
	"time"

	"golang.org/x/sys/windows"
)

// RetryInUse repeats op for up to two seconds while it fails because somebody
// has a file open. Windows then refuses to rename or remove the file, and to open
// it while that is under way. Mostly this lasts a moment: another reader or
// writer of the same file, or a virus scanner looking at a new one.
func RetryInUse(op func() error) error {
	deadline := time.Now().Add(2 * time.Second)
	for {
		err := op()
		if !inUse(err) || time.Now().After(deadline) {
			return err
		}
		time.Sleep(5 * time.Millisecond)
	}
}

// inUse reports whether err can come from an open file. A directory is not empty
// while a removed file in it is still open.
func inUse(err error) bool {
	return errors.Is(err, windows.ERROR_SHARING_VIOLATION) ||
		errors.Is(err, windows.ERROR_ACCESS_DENIED) ||
		errors.Is(err, windows.ERROR_DIR_NOT_EMPTY)
}
