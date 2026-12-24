package chdbpurego

import (
	"os"
	"path/filepath"
	"testing"
)

func TestRequirePrivateRootRejectsNonDirectory(t *testing.T) {
	root := filepath.Join(t.TempDir(), "chdb-go")
	if err := os.WriteFile(root, nil, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := requirePrivateRoot(root); err == nil {
		t.Error("a regular file was accepted as a cache root")
	}
}

func TestCacheCandidatesAreAbsolute(t *testing.T) {
	// A relative TMPDIR (TMP on Windows) would otherwise produce a relative
	// library path, which a binary built with the macOS hardened runtime refuses
	// to load.
	t.Setenv(CacheDirEnv, "")
	t.Setenv("TMPDIR", "relative/tmp")
	t.Setenv("TMP", "relative/tmp")
	for _, c := range cacheCandidates() {
		if !filepath.IsAbs(c.dir) {
			t.Errorf("%s candidate %q is not absolute", c.origin, c.dir)
		}
	}
}
