//go:build !windows

package durable

import "syscall"

const errConnRefused = syscall.ECONNREFUSED
