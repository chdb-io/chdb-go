package chdb

import (
	"path/filepath"
	"testing"
)

func TestResolveTargetDriveLetter(t *testing.T) {
	for _, in := range []string{
		`C:\data\db`,
		"C:/data/db",
		"file:C:/data/db",
		"file:///C:/data/db",
		"file:///C:/data/db?mode=ro",
	} {
		if key, dir := resolveTarget(in); key != `C:\data\db` || dir != key {
			t.Errorf("resolveTarget(%q) = %q, %q", in, key, dir)
		}
	}
}

// The registry above and the native layer below it each parse the string, and
// have to agree on the directory.
func TestSessionOpensAFileURLWithADriveLetter(t *testing.T) {
	dir := filepath.Join(t.TempDir(), "db")
	session, err := NewSession("file:///" + filepath.ToSlash(dir))
	if err != nil {
		t.Fatal(err)
	}
	defer session.Cleanup()
	if session.Path() != dir {
		t.Errorf("the session is in %q, want %q", session.Path(), dir)
	}
	if _, err := session.Query("CREATE DATABASE IF NOT EXISTS here ENGINE = Atomic"); err != nil {
		t.Fatal(err)
	}
	if entries, err := filepath.Glob(filepath.Join(dir, "metadata", "here*")); err != nil || len(entries) == 0 {
		t.Errorf("the engine wrote nothing under %s (err=%v)", dir, err)
	}
}
