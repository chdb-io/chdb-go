package durable

import (
	"context"
	"os"
	"path/filepath"
	"testing"
)

// A writer that died between creating a version and moving head.json must not
// block the object: its version is the current one, and the next writer goes on
// from there.
func TestLocalBackendContinuesAfterAnUnpublishedVersion(t *testing.T) {
	ctx := context.Background()
	backend := localBackend(t)
	if _, err := backend.PutBytesIfAbsent(ctx, HeadKey, []byte("0")); err != nil {
		t.Fatal(err)
	}
	_, etag, _, err := backend.GetBytesWithETag(ctx, HeadKey)
	if err != nil {
		t.Fatal(err)
	}
	if outcome, err := backend.ReplaceIfMatch(ctx, HeadKey, []byte("1"), etag); err != nil || outcome.Status != ReplaceDone {
		t.Fatalf("replace reported %s, err=%v", outcome.Status, err)
	}
	if err := os.WriteFile(filepath.Join(backend.root, versionsDir, "2.json"), []byte("2"), 0o600); err != nil {
		t.Fatal(err)
	}

	data, etag, _, err := backend.GetBytesWithETag(ctx, HeadKey)
	if err != nil {
		t.Fatal(err)
	}
	if string(data) != "2" || etag != "v2" {
		t.Fatalf("read %q with the token %s, want version 2", data, etag)
	}
	if outcome, err := backend.ReplaceIfMatch(ctx, HeadKey, []byte("3"), etag); err != nil || outcome.Status != ReplaceDone {
		t.Fatalf("replace reported %s, err=%v", outcome.Status, err)
	}
	head, err := os.ReadFile(filepath.Join(backend.root, HeadKey))
	if err != nil {
		t.Fatal(err)
	}
	if string(head) != "3" {
		t.Fatalf("head.json holds %q, want 3", head)
	}
}

func TestLocalBackendRefusesKeysThatAreNotFileNames(t *testing.T) {
	ctx := context.Background()
	backend := localBackend(t)
	for _, key := range []string{"C:/dir/file", "wal/file:stream", "wal/NUL"} {
		if _, _, err := backend.GetBytes(ctx, key); err == nil {
			t.Errorf("reading %q should be refused", key)
		}
		if _, err := backend.PutBytesIfAbsent(ctx, key, []byte("x")); err == nil {
			t.Errorf("writing %q should be refused", key)
		}
	}
}

func TestFileNamespaceAcceptsADriveLetter(t *testing.T) {
	root := t.TempDir()
	for _, rawURL := range []string{fileURL(root), "local:" + filepath.ToSlash(root)} {
		ns, err := NewNamespace(rawURL, NamespaceOptions{})
		if err != nil {
			t.Fatal(err)
		}
		factory, ok := lookupScheme(ns.u.Scheme)
		if !ok {
			t.Fatalf("no backend for %s", rawURL)
		}
		backend, err := factory(context.Background(), ns.u, "orders")
		if err != nil {
			t.Errorf("%s: %v", rawURL, err)
			continue
		}
		if got, want := backend.(*LocalBackend).root, filepath.Join(root, "orders"); got != want {
			t.Errorf("%s: the object is in %s, want %s", rawURL, got, want)
		}
	}
}
