//go:build linux || darwin

package main

import (
	"io"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"syscall"
)

func start(cmd *exec.Cmd, input, output *os.File) error {
	// Chromium reads descriptor 3 and writes descriptor 4.
	cmd.ExtraFiles = []*os.File{input, output}
	return cmd.Start()
}

func dial(folder string) (io.ReadWriteCloser, error) {
	// Whoever can change the folder can take the keys of the agent.
	info, err := os.Stat(folder)
	if err != nil {
		return nil, err
	}
	if owner, ok := info.Sys().(*syscall.Stat_t); !ok || int(owner.Uid) != os.Geteuid() || info.Mode()&0o077 != 0 {
		return nil, errFolder
	}
	return net.Dial("unix", filepath.Join(folder, "socket"))
}
