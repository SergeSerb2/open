package main

import (
	"bufio"
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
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
	job           job
}

// A job is one call of a tool. The client can cancel it.
type job struct {
	context.Context
	end time.Time // One limit for all its requests. Zero: each has its own.
}

var noJob = job{Context: context.Background()}

func (j job) limit(usual time.Duration) time.Duration {
	if j.end.IsZero() {
		return usual
	}
	return time.Until(j.end)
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
	p := &pipe{dir: dir, event: event, messages: make(chan message, 64), job: noJob}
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
			data, err := readTo(in, 0, mostBytes)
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

// The longest message of a browser. The biggest real pages stay far below it.
const mostBytes = 256 << 20

// Reads up to the end mark, which is a part of the result.
func readTo(in *bufio.Reader, end byte, limit int) ([]byte, error) {
	var parts [][]byte
	for size := 0; ; {
		part, err := in.ReadSlice(end)
		if size += len(part); size > limit {
			return nil, errors.New("message too long")
		}
		if err != bufio.ErrBufferFull {
			return slices.Concat(append(parts, part)...), err
		}
		parts = append(parts, bytes.Clone(part))
	}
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

// Handles events until done reports true, the time is over, or the client
// cancels the call.
func (p *pipe) wait(limit time.Duration, done func(*message) bool) error {
	return p.await(p.job, limit, done)
}

func (p *pipe) await(j job, limit time.Duration, done func(*message) bool) error {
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
			return errTimeout
		case <-j.Done():
			return errCancelled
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
	j, ok := p.job, false
	if session == "" {
		// The browser itself answers at once. Without the answer a new tab
		// would be lost.
		j = noJob
	}
	err = p.await(j, j.limit(20*time.Second), func(m *message) bool {
		if m.Method == "Target.detachedFromTarget" && str(m.Params, "sessionId") == session {
			return true // The page closed. No answer comes.
		}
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
