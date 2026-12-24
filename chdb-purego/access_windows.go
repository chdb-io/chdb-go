package chdbpurego

import "os"

// checkWritable creates a file, because the mode bits Go reports on Windows say
// nothing about who may write.
func checkWritable(dir string) error {
	f, err := os.CreateTemp(dir, ".chdb-write-check-")
	if err != nil {
		return err
	}
	f.Close()
	_ = os.Remove(f.Name())
	return nil
}
