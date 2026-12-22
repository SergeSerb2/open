package main

import (
	"bufio"
	"bytes"
	"encoding/json"
	"os"
	"os/exec"
	"path/filepath"
	"time"
)

// Set by the distribution build. Never accept a program or flags from a client.
var browserName = "chrome"

type message struct {
	ID      int
	Method  string
	Session string `json:"sessionId"`
	Params  object
	Result  json.RawMessage
	Error   json.RawMessage
}

// A pipe is a private DevTools connection to one disposable browser.
type pipe struct {
	cmd           *exec.Cmd
	dir           string
	input, output *os.File
	messages      chan message
	id            int
	event         func(message)
}

func launch(event func(message)) (*pipe, error) {
	exe, err := os.Executable()
	if err != nil {
		return nil, fault{code: "browser_unavailable"}
	}
	if exe, err = filepath.EvalSymlinks(exe); err != nil {
		return nil, fault{code: "browser_unavailable"}
	}
	dir, err := os.MkdirTemp("", "open-agent-")
	if err != nil {
		return nil, fault{code: "profile_unavailable"}
	}
	p := &pipe{dir: dir, event: event, messages: make(chan message, 64)}
	started := false
	defer func() {
		if !started {
			p.close()
		}
	}()
	reader, write, err := os.Pipe()
	if err != nil {
		return nil, fault{code: "browser_unavailable"}
	}
	defer reader.Close()
	p.input = write
	read, writer, err := os.Pipe()
	if err != nil {
		return nil, fault{code: "browser_unavailable"}
	}
	defer writer.Close()
	p.output = read
	p.cmd = exec.Command(filepath.Join(filepath.Dir(exe), browserName),
		"--user-data-dir="+dir, "--headless", "--window-size=1280,900",
		"--open-agent", "--remote-debugging-pipe", "--no-first-run",
		"--no-default-browser-check", "--disable-background-networking",
		"--disable-sync", "--disable-extensions", "--disable-component-update",
		"--use-mock-keychain", "--password-store=basic",
		"--enable-features=WebMCP", "about:blank")
	if start(p.cmd, reader, writer) != nil {
		return nil, fault{code: "browser_unavailable"}
	}
	started = true
	go func() {
		defer close(p.messages)
		in := bufio.NewReaderSize(read, 1<<16)
		for {
			data, err := in.ReadBytes(0)
			if err != nil {
				return
			}
			var m message
			if json.Unmarshal(bytes.TrimSuffix(data, []byte{0}), &m) != nil {
				return
			}
			p.messages <- m
		}
	}()
	return p, nil
}

func (p *pipe) close() error {
	if p.input != nil {
		p.input.Close() // The browser exits when the pipe closes.
	}
	if p.output != nil {
		p.output.Close()
	}
	if p.cmd != nil && p.cmd.Process != nil {
		timeout := time.AfterFunc(3*time.Second, func() { p.cmd.Process.Kill() })
		p.cmd.Wait()
		timeout.Stop()
	}
	// On Windows a child process may still have a profile file open briefly.
	for i := 0; i < 10; i++ {
		if os.RemoveAll(p.dir) == nil {
			return nil
		}
		time.Sleep(50 * time.Millisecond)
	}
	return os.RemoveAll(p.dir)
}

func (p *pipe) send(session, method string, params object) (int, error) {
	p.id++
	req := object{"id": p.id, "method": method, "params": params}
	if session != "" {
		req["sessionId"] = session
	}
	data, err := json.Marshal(req)
	if err == nil {
		_, err = p.input.Write(append(data, 0))
	}
	if err != nil {
		return 0, fault{code: "browser_unavailable"}
	}
	return p.id, nil
}

// Handles events until done reports true or the time is over.
func (p *pipe) wait(limit time.Duration, done func(*message) bool) error {
	timeout := time.NewTimer(limit)
	defer timeout.Stop()
	for {
		select {
		case m, open := <-p.messages:
			if !open {
				return fault{code: "browser_unavailable"}
			}
			if m.Method != "" {
				p.event(m)
			}
			if done(&m) {
				return nil
			}
		case <-timeout.C:
			return fault{code: "timeout"}
		}
	}
}

// Browser error details can hold page data, so they stop here.
func (p *pipe) call(session, method string, params object) (object, error) {
	var result object
	err := p.fetch(session, method, params, &result)
	return result, err
}

func (p *pipe) fetch(session, method string, params object, result any) error {
	id, err := p.send(session, method, params)
	if err != nil {
		return err
	}
	ok := false
	err = p.wait(20*time.Second, func(m *message) bool {
		if m.ID != id {
			return false
		}
		ok = m.Error == nil && json.Unmarshal(m.Result, result) == nil
		return true
	})
	if err == nil && !ok {
		err = errPage
	}
	return err
}
