package chdbpurego

// Windows has no POSIX signals, and libchdb installs no crash handlers there,
// so there is nothing of the Go runtime's to save.
type signalState struct{}

func loadSigaction() {}

func snapshotSignalHandlers() []signalState { return nil }

func restoreSignalHandlers([]signalState) {}
