package staticbundle

import (
	"fmt"
	"testing"
)

// TestMain runs nothing: static engines are built for and on Linux and macOS
// only, with tools and symbolic links Windows does not have.
func TestMain(*testing.M) {
	fmt.Println("skipped: static engines are not built on Windows")
}
