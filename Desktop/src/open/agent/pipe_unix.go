//go:build linux || darwin

package main

import (
	"io"
	"net"
	"os"
	"os/exec"
	"path/filepath"
)

func start(cmd *exec.Cmd, input, output *os.File) error {
	// Chromium reads descriptor 3 and writes descriptor 4.
	cmd.ExtraFiles = []*os.File{input, output}
	return cmd.Start()
}

func dial(folder string) (io.ReadWriteCloser, error) {
	return net.Dial("unix", filepath.Join(folder, "socket"))
}
