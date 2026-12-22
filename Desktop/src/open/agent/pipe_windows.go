package main

import (
	"fmt"
	"io"
	"os"
	"os/exec"
	"syscall"
)

func start(cmd *exec.Cmd, input, output *os.File) error {
	// Chromium adopts the two inherited handles into CRT file descriptors.
	handles := []syscall.Handle{syscall.Handle(input.Fd()), syscall.Handle(output.Fd())}
	for _, h := range handles {
		if err := syscall.SetHandleInformation(h, syscall.HANDLE_FLAG_INHERIT, syscall.HANDLE_FLAG_INHERIT); err != nil {
			return err
		}
	}
	cmd.SysProcAttr = &syscall.SysProcAttr{AdditionalInheritedHandles: handles}
	cmd.Args = append(cmd.Args, fmt.Sprintf("--remote-debugging-io-pipes=%d,%d", handles[0], handles[1]))
	return cmd.Start()
}

// The helper always waits for the next message, also while it sends one. A
// synchronous handle would make the two wait for each other.
func dial(folder string) (io.ReadWriteCloser, error) {
	return os.OpenFile(pipeName(folder), os.O_RDWR|syscall.FILE_FLAG_OVERLAPPED, 0)
}
