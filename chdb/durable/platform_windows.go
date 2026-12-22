package durable

import "golang.org/x/sys/windows"

// errConnRefused is what a refused connection fails with. On Windows
// syscall.ECONNREFUSED is a number of Go's own that no call returns.
const errConnRefused = windows.WSAECONNREFUSED
