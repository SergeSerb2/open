//go:build linux || darwin

package main

import (
	"os"
	"os/exec"
)

func start(cmd *exec.Cmd, input, output *os.File) error {
	// Chromium reads descriptor 3 and writes descriptor 4.
	cmd.ExtraFiles = []*os.File{input, output}
	return cmd.Start()
}
