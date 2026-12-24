package winfs

import (
	"os"
	"path/filepath"
	"testing"
	"time"
)

func TestRemoveAllWaitsForAnOpenFile(t *testing.T) {
	dir := filepath.Join(t.TempDir(), "data")
	if err := os.Mkdir(dir, 0o700); err != nil {
		t.Fatal(err)
	}
	f, err := os.Create(filepath.Join(dir, "part"))
	if err != nil {
		t.Fatal(err)
	}
	if err := os.RemoveAll(dir); err == nil {
		t.Fatal("removing a directory with an open file succeeded, so this tests nothing")
	}
	time.AfterFunc(100*time.Millisecond, func() { f.Close() })
	if err := RemoveAll(dir); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(dir); !os.IsNotExist(err) {
		t.Errorf("the directory is still there: %v", err)
	}
}
