package chdbpurego

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"golang.org/x/sys/windows"
)

// The descriptors are written out in SDDL: O: is the owner, D: the access control
// list, and each entry is (type;inheritance;;rights;;;who).
func TestRequirePrivateDescriptor(t *testing.T) {
	user, err := windows.GetCurrentProcessToken().GetTokenUser()
	if err != nil {
		t.Fatal(err)
	}
	me := user.User.Sid.String()
	const other = "S-1-5-21-1-2-3-1001"
	// What a directory in a user profile has: full control for SYSTEM, the
	// Administrators and the user.
	profile := "(A;OICIID;FA;;;SY)(A;OICIID;FA;;;BA)(A;OICIID;FA;;;" + me + ")"

	for _, tc := range []struct {
		name string
		sddl string
		want string // part of the error, empty when the root is private
	}{
		{"user profile", "O:" + me + "D:" + profile, ""},
		{"owned by the administrators", "O:BAD:" + profile, ""},
		{"creator owner", "O:" + me + "D:" + profile + "(A;OICIIO;FA;;;CO)", ""},
		// What Python's tempfile.mkdtemp creates.
		{"owner rights", "O:" + me + "D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;OW)", ""},
		{"readable by everyone", "O:" + me + "D:" + profile + "(A;OICI;0x1200a9;;;WD)", ""},
		{"denied to everyone", "O:" + me + "D:(D;OICI;FA;;;WD)" + profile, ""},

		{"owned by another user", "O:" + other + "D:" + profile, "belongs to"},
		// As in C:\Windows\Temp, where every user may create entries.
		{"users can add entries", "O:" + me + "D:" + profile + "(A;CI;0x100026;;;BU)", "writable by other users"},
		{"users can add directories", "O:" + me + "D:" + profile + "(A;;0x4;;;BU)", "writable by other users"},
		{"users can delete entries", "O:" + me + "D:" + profile + "(A;;0x40;;;BU)", "writable by other users"},
		{"users can change the list", "O:" + me + "D:" + profile + "(A;;0x40000;;;BU)", "writable by other users"},
		// As in the root of a data drive.
		{"users can modify what is inside", "O:" + me + "D:" + profile + "(A;OICIIO;0x1301bf;;;AU)", "writable by other users"},
	} {
		sd, err := windows.SecurityDescriptorFromString(tc.sddl)
		if err != nil {
			t.Errorf("%s: %q: %v", tc.name, tc.sddl, err)
			continue
		}
		err = requirePrivateDescriptor("root", sd)
		switch {
		case tc.want == "" && err != nil:
			t.Errorf("%s: rejected: %v", tc.name, err)
		case tc.want != "" && err == nil:
			t.Errorf("%s: accepted", tc.name)
		case tc.want != "" && !strings.Contains(err.Error(), tc.want):
			t.Errorf("%s: rejected for the wrong reason: %v", tc.name, err)
		}
	}

	// Rights given under a condition. Only the type of the entry is changed,
	// because Wine does not read conditions in SDDL.
	sd, err := windows.SecurityDescriptorFromString("O:" + me + "D:(A;;FA;;;WD)" + profile)
	if err != nil {
		t.Fatal(err)
	}
	dacl, _, err := sd.DACL()
	if err != nil {
		t.Fatal(err)
	}
	var ace *windows.ACCESS_ALLOWED_ACE
	if err := windows.GetAce(dacl, 0, &ace); err != nil {
		t.Fatal(err)
	}
	ace.Header.AceType = accessAllowedCallbackAceType
	if err := requirePrivateDescriptor("root", sd); err == nil || !strings.Contains(err.Error(), "writable by other users") {
		t.Errorf("a root that everyone can write to under a condition: %v", err)
	}

	// No access control list at all, which lets everyone do everything.
	sd, err = windows.NewSecurityDescriptor()
	if err != nil {
		t.Fatal(err)
	}
	if err := sd.SetOwner(user.User.Sid, false); err != nil {
		t.Fatal(err)
	}
	if err := sd.SetDACL(nil, true, false); err != nil {
		t.Fatal(err)
	}
	if err := requirePrivateDescriptor("root", sd); err == nil || !strings.Contains(err.Error(), "everyone") {
		t.Errorf("a root without an access control list: %v", err)
	}
}

func TestRequireUnswappableBelow(t *testing.T) {
	const other = "S-1-5-21-1-2-3-1001"
	admins := "D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)"

	for _, tc := range []struct {
		name string
		sddl string
		ok   bool
	}{
		// The lists of C:\ and C:\Windows\Temp.
		{"system drive", "O:" + trustedInstaller + admins + "(A;OICI;0x1200a9;;;BU)(A;OICIIO;0x1301bf;;;AU)(A;;0x4;;;AU)", true},
		{"system temporary directory", "O:SY" + admins + "(A;CI;0x100026;;;BU)(A;OICIIO;FA;;;CO)", true},

		{"owned by another user", "O:" + other + admins, false},
		{"users can delete entries", "O:SY" + admins + "(A;;0x40;;;BU)", false},
		{"users can rename it", "O:SY" + admins + "(A;;0x10000;;;BU)", false},
		{"users can change the list", "O:SY" + admins + "(A;;0x40000;;;BU)", false},
		// As in the root of a data drive.
		{"users can modify it", "O:SY" + admins + "(A;OICI;0x1301bf;;;AU)", false},
	} {
		sd, err := windows.SecurityDescriptorFromString(tc.sddl)
		if err != nil {
			t.Errorf("%s: %q: %v", tc.name, tc.sddl, err)
			continue
		}
		if err := requireUnswappableBelow("parent", sd); (err == nil) != tc.ok {
			t.Errorf("%s: %v", tc.name, err)
		}
	}
}

func TestRequirePrivateRootReadsTheDirectory(t *testing.T) {
	root := filepath.Join(t.TempDir(), "chdb-go")
	if err := os.Mkdir(root, 0o700); err != nil {
		t.Fatal(err)
	}
	if err := requirePrivateRoot(root); err != nil {
		t.Fatalf("a new directory was rejected: %v", err)
	}

	sd, err := windows.SecurityDescriptorFromString("D:(A;OICI;FA;;;WD)")
	if err != nil {
		t.Fatal(err)
	}
	dacl, _, err := sd.DACL()
	if err != nil {
		t.Fatal(err)
	}
	if err := windows.SetNamedSecurityInfo(root, windows.SE_FILE_OBJECT,
		windows.DACL_SECURITY_INFORMATION, nil, nil, dacl, nil); err != nil {
		t.Fatal(err)
	}
	if err := requirePrivateRoot(root); err == nil {
		t.Error("a directory that everyone can write to was accepted")
	}
}

// A list that inherits nothing does not show what others may do with the parent.
func TestRequirePrivateRootChecksTheParents(t *testing.T) {
	user, err := windows.GetCurrentProcessToken().GetTokenUser()
	if err != nil {
		t.Fatal(err)
	}
	mine := "D:P(A;OICI;FA;;;" + user.User.Sid.String() + ")"
	parent := filepath.Join(t.TempDir(), "shared")
	root := filepath.Join(parent, "chdb-go")
	if err := os.MkdirAll(root, 0o700); err != nil {
		t.Fatal(err)
	}
	setList := func(dir, sddl string) {
		t.Helper()
		sd, err := windows.SecurityDescriptorFromString(sddl)
		if err != nil {
			t.Fatal(err)
		}
		dacl, _, err := sd.DACL()
		if err != nil {
			t.Fatal(err)
		}
		if err := windows.SetNamedSecurityInfo(dir, windows.SE_FILE_OBJECT,
			windows.DACL_SECURITY_INFORMATION|windows.PROTECTED_DACL_SECURITY_INFORMATION, nil, nil, dacl, nil); err != nil {
			t.Fatal(err)
		}
	}
	setList(root, mine)
	// As in C:\Windows\Temp, others may add entries, but not replace those of this user.
	setList(parent, mine+"(A;;0x100026;;;BU)")
	if err := requirePrivateRoot(root); err != nil {
		t.Errorf("a parent that others can only add entries to: %v", err)
	}
	setList(parent, mine+"(A;;FA;;;WD)")
	if err := requirePrivateRoot(root); err == nil || !strings.Contains(err.Error(), "replace the cache directory") {
		t.Errorf("a parent that everyone has full control of: %v", err)
	}
}

// The check is only worth having if it leaves the root real users get.
func TestRequirePrivateRootAcceptsTheUserCacheDir(t *testing.T) {
	dir, err := os.UserCacheDir()
	if err != nil {
		t.Skip(err)
	}
	if err := requirePrivateRoot(dir); err != nil {
		t.Errorf("the user cache directory would be refused: %v", err)
	}
}
