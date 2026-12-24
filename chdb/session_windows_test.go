package chdb

import (
	"os"
	"path/filepath"
	"testing"
	"time"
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

// A file that is still open keeps Cleanup busy with the directory for a while. A
// session opened on it meanwhile has to wait, or it would lose what it writes.
func TestNewSessionWaitsForCleanup(t *testing.T) {
	dir := filepath.Join(t.TempDir(), "db")
	first, err := NewSession(dir)
	if err != nil {
		t.Fatal(err)
	}
	marker := filepath.Join(dir, "a")
	if err := os.WriteFile(marker, nil, 0o600); err != nil {
		t.Fatal(err)
	}
	open, err := os.Create(filepath.Join(dir, "b"))
	if err != nil {
		t.Fatal(err)
	}
	defer open.Close()

	cleaned := make(chan struct{})
	go func() {
		first.Cleanup()
		close(cleaned)
	}()
	for {
		if _, err := os.Stat(marker); os.IsNotExist(err) {
			break // The removal is under way, and the open file holds it up.
		}
		time.Sleep(time.Millisecond)
	}
	time.AfterFunc(200*time.Millisecond, func() { open.Close() })

	second, err := NewSession(dir)
	if err != nil {
		t.Fatal(err)
	}
	defer second.Cleanup()
	if _, err := second.Query("CREATE TABLE kept (x Int8) ENGINE = MergeTree ORDER BY x; INSERT INTO kept VALUES (1)"); err != nil {
		t.Fatal(err)
	}
	<-cleaned
	if parts, err := filepath.Glob(filepath.Join(dir, "store", "*", "*", "all_*")); err != nil || len(parts) == 0 {
		t.Errorf("the data of the new session is gone from %s (err=%v)", dir, err)
	}
}
