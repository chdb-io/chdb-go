package durable

import (
	"context"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"golang.org/x/sys/windows"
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

// While one name of a file is being removed, its other names cannot be opened.
// That lasts a moment, so a reader must not fail because of it.
func TestLocalBackendReadsWhileAnotherLinkIsRemoved(t *testing.T) {
	ctx := context.Background()
	backend := localBackend(t)
	const key = "wal/1-1-aaaa1111.jsonl"
	if _, err := backend.PutBytesIfAbsent(ctx, key, []byte("x")); err != nil {
		t.Fatal(err)
	}
	path, err := backend.pathFor(key)
	if err != nil {
		t.Fatal(err)
	}
	name, err := windows.UTF16PtrFromString(path)
	if err != nil {
		t.Fatal(err)
	}
	for _, read := range []func() error{
		func() error {
			_, _, err := backend.GetBytes(ctx, key)
			return err
		},
		func() error {
			reader, _, err := backend.OpenReader(ctx, key)
			if err == nil {
				err = reader.Close()
			}
			return err
		},
	} {
		remover, err := windows.CreateFile(name, windows.DELETE,
			windows.FILE_SHARE_READ|windows.FILE_SHARE_WRITE|windows.FILE_SHARE_DELETE,
			nil, windows.OPEN_EXISTING, 0, 0)
		if err != nil {
			t.Fatal(err)
		}
		time.AfterFunc(100*time.Millisecond, func() { windows.CloseHandle(remover) })
		if err := read(); err != nil {
			t.Error(err)
		}
	}
}

func TestLocalBackendRefusesKeysThatAreNotFileNames(t *testing.T) {
	ctx := context.Background()
	backend := localBackend(t)
	for _, key := range []string{"C:/dir/file", "wal/file:stream", "wal/NUL", "wal/file."} {
		if _, _, err := backend.GetBytes(ctx, key); err == nil {
			t.Errorf("reading %q should be refused", key)
		}
		if _, err := backend.PutBytesIfAbsent(ctx, key, []byte("x")); err == nil {
			t.Errorf("writing %q should be refused", key)
		}
	}
}

// Windows would open another object's directory, or a device, under these names.
func TestFileNamespaceRefusesIDsThatAreNotDirectoryNames(t *testing.T) {
	root := t.TempDir()
	ns, err := NewNamespace(fileURL(root), NamespaceOptions{})
	if err != nil {
		t.Fatal(err)
	}
	for _, id := range []string{"tenant.", "tenant ", "tenant. .", "...", "a:b", "C:", "NUL", "aux.prod", "com1", "COM\u00b9", "LPT9 "} {
		if _, _, err := ns.Open(context.Background(), id, OpenOptions{}); err == nil || !strings.Contains(err.Error(), "directory name") {
			t.Errorf("opening %q: %v", id, err)
		}
	}
	if entries, err := os.ReadDir(root); err != nil || len(entries) != 0 {
		t.Errorf("the refused ids left %v (err=%v)", entries, err)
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
