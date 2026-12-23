package chdbpurego

import (
	"errors"
	"fmt"
	"os"
	"time"
	"unsafe"

	"golang.org/x/sys/windows"
)

// FILE_DELETE_CHILD and ACCESS_ALLOWED_CALLBACK_ACE_TYPE, which x/sys/windows
// does not define.
const (
	fileDeleteChild              = 0x40
	accessAllowedCallbackAceType = 0x9
)

// plantRights are the access rights that let their holder put a file into a
// directory, replace one in it, or grant itself the right to.
const plantRights = windows.FILE_WRITE_DATA | windows.FILE_APPEND_DATA | fileDeleteChild |
	windows.DELETE | windows.WRITE_DAC | windows.WRITE_OWNER |
	windows.GENERIC_WRITE | windows.GENERIC_ALL

// requirePrivateRoot rejects a cache root that someone other than this user could
// have put a file into, for the reason extract_unix.go gives: the file found
// under the digest is loaded without looking at its content.
//
// Go reports mode 0777 for every directory on Windows, so the access control list
// is read instead. The owner, and everyone the list lets write, has to be this
// user, SYSTEM or the Administrators group, who can replace any file on the
// machine anyway. Entries that only apply to what is created inside count too,
// because the digest directory inherits them.
//
// Parent directories are not checked separately as they are on POSIX: access
// lists are inherited, so a parent that others can change shows in the root's own
// list.
func requirePrivateRoot(root string) error {
	fi, err := os.Stat(root)
	if err != nil {
		return err
	}
	if !fi.IsDir() {
		return fmt.Errorf("%s is not a directory", root)
	}

	sd, err := windows.GetNamedSecurityInfo(root, windows.SE_FILE_OBJECT,
		windows.OWNER_SECURITY_INFORMATION|windows.DACL_SECURITY_INFORMATION)
	if err != nil {
		return fmt.Errorf("cannot read the access control list of %s: %w", root, err)
	}
	return requirePrivateDescriptor(root, sd)
}

// requirePrivateDescriptor makes the check of requirePrivateRoot on what the
// file system says about root.
func requirePrivateDescriptor(root string, sd *windows.SECURITY_DESCRIPTOR) error {
	user, err := windows.GetCurrentProcessToken().GetTokenUser()
	if err != nil {
		return fmt.Errorf("cannot determine the current user: %w", err)
	}
	trusted := func(sid *windows.SID) bool {
		return sid.Equals(user.User.Sid) ||
			sid.IsWellKnown(windows.WinLocalSystemSid) ||
			sid.IsWellKnown(windows.WinBuiltinAdministratorsSid)
	}

	owner, _, err := sd.Owner()
	if err != nil {
		return fmt.Errorf("cannot determine the owner of %s: %w", root, err)
	}
	if !trusted(owner) {
		return fmt.Errorf("%s belongs to %s rather than to this user, so a library placed "+
			"there could not be trusted to be the one this build carries", root, accountName(owner))
	}

	dacl, _, err := sd.DACL()
	if err != nil {
		return fmt.Errorf("cannot read the access control list of %s: %w", root, err)
	}
	if dacl == nil {
		// No list at all, as on FAT volumes, means everyone has every right.
		return writableByOthers(root, "everyone")
	}
	for i := uint32(0); i < uint32(dacl.AceCount); i++ {
		var ace *windows.ACCESS_ALLOWED_ACE
		if err := windows.GetAce(dacl, i, &ace); err != nil {
			return fmt.Errorf("cannot read the access control list of %s: %w", root, err)
		}
		// A callback entry grants its rights under a condition, which counts as
		// granting them. It has the same layout, with the condition at the end.
		allows := ace.Header.AceType == windows.ACCESS_ALLOWED_ACE_TYPE ||
			ace.Header.AceType == accessAllowedCallbackAceType
		if !allows || ace.Mask&plantRights == 0 {
			continue
		}
		sid := (*windows.SID)(unsafe.Pointer(&ace.SidStart))
		// CREATOR OWNER stands for whoever creates an entry, which the rest of
		// the list limits to the same few. OWNER RIGHTS stands for the owner,
		// checked above; Python's mkdtemp grants it full control, for example.
		if !trusted(sid) && !sid.IsWellKnown(windows.WinCreatorOwnerSid) &&
			!sid.IsWellKnown(windows.WinCreatorOwnerRightsSid) {
			return writableByOthers(root, accountName(sid))
		}
	}
	return nil
}

func writableByOthers(root, who string) error {
	return fmt.Errorf("%s is writable by other users (%s), so a library placed there could "+
		"not be trusted to be the one this build carries", root, who)
}

func accountName(sid *windows.SID) string {
	account, domain, _, err := sid.LookupAccount("")
	if err != nil {
		return sid.String()
	}
	if domain == "" {
		return account
	}
	return domain + `\` + account
}

// syncDir does nothing: Windows cannot flush a directory, and NTFS journals the
// names in it.
func syncDir(string) error { return nil }

// renameDir retries for a few seconds, because Windows does not rename a
// directory while a file in it is open, and a virus scanner opens a new DLL as
// soon as it is written.
func renameDir(from, to string) error {
	deadline := time.Now().Add(5 * time.Second)
	for {
		err := os.Rename(from, to)
		if !errors.Is(err, windows.ERROR_ACCESS_DENIED) && !errors.Is(err, windows.ERROR_SHARING_VIOLATION) {
			return err
		}
		// An existing destination is reported as access denied too, and no
		// amount of waiting changes that.
		if _, statErr := os.Stat(to); statErr == nil || time.Now().After(deadline) {
			return err
		}
		time.Sleep(50 * time.Millisecond)
	}
}

// errLockHeld is what tryLock returns while another process holds the lock.
const errLockHeld = windows.ERROR_LOCK_VIOLATION

func tryLock(f *os.File) error {
	return windows.LockFileEx(windows.Handle(f.Fd()),
		windows.LOCKFILE_EXCLUSIVE_LOCK|windows.LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, new(windows.Overlapped))
}

func unlockFile(f *os.File) error {
	return windows.UnlockFileEx(windows.Handle(f.Fd()), 0, 1, 0, new(windows.Overlapped))
}
