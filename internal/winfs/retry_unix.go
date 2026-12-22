//go:build !windows

package winfs

// RetryInUse runs op once: on POSIX an open file does not keep anyone from
// opening, renaming or removing it.
func RetryInUse(op func() error) error { return op() }
