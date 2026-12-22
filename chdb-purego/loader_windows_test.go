package chdbpurego

import (
	"os"
	"path/filepath"
	"testing"
)

// exec.LookPath fails when the current directory has another copy.
func TestSearchPathsFindsPathDespiteACopyInTheCurrentDirectory(t *testing.T) {
	onPath, current := t.TempDir(), t.TempDir()
	for _, dir := range []string{onPath, current} {
		if err := os.WriteFile(filepath.Join(dir, "libchdb.dll"), []byte("not a library"), 0o644); err != nil {
			t.Fatal(err)
		}
	}
	before, err := os.Getwd()
	if err != nil {
		t.Fatal(err)
	}
	if err := os.Chdir(current); err != nil {
		t.Fatal(err)
	}
	// Before the temporary directories are removed: Windows does not delete a
	// directory a process is in.
	defer os.Chdir(before)
	t.Setenv("PATH", "relative;"+onPath)

	want := filepath.Join(onPath, "libchdb.dll")
	for _, a := range searchPaths() {
		if a.origin == "PATH" {
			if a.path != want {
				t.Errorf("PATH candidate is %q, want %q", a.path, want)
			}
			return
		}
	}
	t.Error("no candidate came from PATH")
}
