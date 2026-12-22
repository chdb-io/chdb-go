//go:build !windows

package chdbpurego

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"syscall"
)

// requirePrivateRoot rejects a cache root that someone other than this user could
// have put a file into.
//
// The extraction is content-addressed, and the fast path on every start after the
// first is a single stat of <root>/<digest>/<name> followed by handing that path
// to dlopen. Neither the digest nor the layout is secret — the digest ships in the
// module — so on a shared root such as /tmp, another user can create that exact
// path first and have this process load their library instead. Nothing later in
// the extraction notices: there is nothing to overwrite, so the file that is
// already there is the one that gets used.
//
// Verifying the payload's SHA-256 on every start would also close it, and would
// cost a few hundred milliseconds of hashing per process for a threat that only
// exists when the directory is writable by someone else. Requiring the directory
// to be private instead costs one stat and rules the case out rather than
// detecting it: if only this user can write there, only this user's bytes can be
// found there.
//
// A root that already exists and is owned by this user is accepted even if it is
// group- or world-readable, because 0755 is what a previous version created and
// readable is not writable.
//
// Owning the root is not sufficient on its own: whoever can write to a directory
// on the way to it can rename the whole root aside and leave a private-looking one
// of their own in its place, between this check and the load. So every ancestor is
// checked too, and has to be either not writable by other users or sticky — the
// combination that means an entry can only be replaced by whoever owns it. That is
// what makes /tmp usable at all: it is world-writable, and sticky, so a root this
// user owns there cannot be swapped out by anyone else. A world-writable ancestor
// without the sticky bit is refused rather than worked around, because there is no
// way to hold the path still afterwards.
func requirePrivateRoot(root string) error {
	// Resolved first, so that a symlink planted as any component is judged by what
	// it actually points at rather than by the name it was reached under.
	if resolved, err := filepath.EvalSymlinks(root); err == nil {
		root = resolved
	}

	fi, err := os.Stat(root)
	if err != nil {
		return err
	}
	if !fi.IsDir() {
		return fmt.Errorf("%s is not a directory", root)
	}
	if err := requireUnswappableAncestors(root); err != nil {
		return err
	}
	if perm := fi.Mode().Perm(); perm&0o022 != 0 {
		return fmt.Errorf("%s is writable by other users (mode %#o), so a library placed "+
			"there could not be trusted to be the one this build carries", root, perm)
	}
	st, ok := fi.Sys().(*syscall.Stat_t)
	if !ok {
		return nil
	}
	if uid := os.Getuid(); uint64(st.Uid) != uint64(uid) {
		return fmt.Errorf("%s belongs to uid %d rather than to this user (uid %d), so a "+
			"library placed there could not be trusted to be the one this build carries",
			root, st.Uid, uid)
	}
	return nil
}

// requireUnswappableAncestors walks from dir up to the filesystem root and refuses
// any component another user could replace.
//
// A directory writable by group or others lets anyone in that set rename its
// entries — including the cache root, which they can substitute with a directory
// of their own that passes every check made on the root itself, since they own it
// and can set it to 0700. The sticky bit removes exactly that: with it set, only an
// entry's owner may rename or unlink it. So each ancestor has to be one or the
// other, not writable or sticky, and /tmp being 1777 is the case this permits on
// purpose.
//
// This checks the same thing a directory descriptor would hold still, and it does
// it without one: syscall exposes openat on Linux and not on Darwin, so an
// fd-relative walk would need golang.org/x/sys, and a dependency to avoid a few
// stats is a poor trade. The stats race in principle, but only where an ancestor is
// writable by others without being sticky — which is what this refuses.
func requireUnswappableAncestors(dir string) error {
	for {
		parent := filepath.Dir(dir)
		if parent == dir {
			return nil
		}
		fi, err := os.Stat(parent)
		if err != nil {
			return err
		}
		mode := fi.Mode()
		if mode.Perm()&0o022 != 0 && mode&os.ModeSticky == 0 {
			return fmt.Errorf("%s is writable by other users and not sticky (mode %v), so "+
				"anyone able to write there could replace the cache directory beneath it; "+
				"point %s somewhere only this user can write",
				parent, mode, CacheDirEnv)
		}
		dir = parent
	}
}

func syncDir(dir string) error {
	d, err := os.Open(dir)
	if err != nil {
		return err
	}
	defer d.Close()
	// Directory sync is not supported on every filesystem; the rename is still
	// atomic, so a refusal here is not fatal. Anything else is: the caller is
	// about to report the extraction as durable.
	if err := d.Sync(); err != nil && !errors.Is(err, os.ErrInvalid) {
		return err
	}
	return nil
}

func renameDir(from, to string) error { return os.Rename(from, to) }

// errLockHeld is what tryLock returns while another process holds the lock.
const errLockHeld = syscall.EWOULDBLOCK

func tryLock(f *os.File) error {
	return syscall.Flock(int(f.Fd()), syscall.LOCK_EX|syscall.LOCK_NB)
}

func unlockFile(f *os.File) error {
	return syscall.Flock(int(f.Fd()), syscall.LOCK_UN)
}
