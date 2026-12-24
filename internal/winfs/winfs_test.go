package winfs

import (
	"runtime"
	"testing"
)

func TestTrimDriveSlash(t *testing.T) {
	drive := "/C:/dir"
	if runtime.GOOS == "windows" {
		drive = "C:/dir"
	}
	for in, want := range map[string]string{
		"/C:/dir": drive,
		"C:/dir":  "C:/dir",
		"/dir":    "/dir",
		"/":       "/",
		"":        "",
	} {
		if got := TrimDriveSlash(in); got != want {
			t.Errorf("TrimDriveSlash(%q) = %q, want %q", in, got, want)
		}
	}
}
