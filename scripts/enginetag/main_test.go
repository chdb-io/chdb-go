package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestVerifyDispatchCountsThePlatformsOfItsEngine(t *testing.T) {
	four := []string{"linux-amd64", "linux-arm64", "darwin-amd64", "darwin-arm64"}
	five := append(append([]string{}, four...), "windows-amd64")

	root := t.TempDir()
	if err := os.MkdirAll(filepath.Join(root, "lib", "embedded"), 0o755); err != nil {
		t.Fatal(err)
	}
	before, err := os.Getwd()
	if err != nil {
		t.Fatal(err)
	}
	if err := os.Chdir(root); err != nil {
		t.Fatal(err)
	}
	defer os.Chdir(before)

	for _, tc := range []struct {
		version   string
		platforms []string
		ok        bool
	}{
		{"v0.260703.1", four, true}, // published before there was a Windows library
		{"v0.260703.1", five, false},
		{"v0.261200.1", four, true},
		{"v0.261200.0-rc.1.1", four, true}, // a candidate counts as its version
		{"v0.261201.0-rc.1.1", four, false},
		{"v0.261201.0-rc.1.1", five, true},
		{"v0.261201.1", five, true},
		{"v0.270100.1", four, false},
		{"v0.270100.1", five, true},
	} {
		var mod strings.Builder
		mod.WriteString("module github.com/chdb-io/chdb-go/lib/embedded\n\nrequire (\n")
		for _, p := range tc.platforms {
			mod.WriteString("\tgithub.com/chdb-io/chdb-go/lib/" + p + " " + tc.version + "\n")
		}
		mod.WriteString(")\n")
		if err := os.WriteFile(filepath.Join("lib", "embedded", "go.mod"), []byte(mod.String()), 0o644); err != nil {
			t.Fatal(err)
		}
		if err := verify("lib/embedded/" + tc.version); (err == nil) != tc.ok {
			t.Errorf("%s with %d platforms: %v", tc.version, len(tc.platforms), err)
		}
	}
}
