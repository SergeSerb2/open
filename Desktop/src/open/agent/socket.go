package main

import (
	"bufio"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"io"
	"os"
	"path/filepath"
	"time"
)

const socketVersion = 1

// How long one tool call waits for the person. Most clients give up on a call
// after a minute, but not while it reports progress. Open ends a question after
// two minutes, and another one can be first.
const (
	patience     = 45 * time.Second
	longPatience = 5 * time.Minute
)

// connected sends commands to the person's running browser. The browser checks
// every one of them. This side only carries them.
type connected struct {
	folder, name string
	link         io.ReadWriteCloser
	replies      chan reply
	ready        bool
	pending      bool   // The last command waits for the person's answer.
	asked        bool   // The person got a question since the last look.
	progress     func() // Tells the client that the call is alive, or nil.
	id           int
}

type reply struct {
	ID      int
	Result  object
	Error   string
	Waiting bool // Open asks the person first. The answer follows.
}

func agentFolder() (string, error) {
	if folder := os.Getenv("OPEN_AGENT_DIR"); folder != "" {
		return folder, nil
	}
	home, err := os.UserHomeDir()
	return filepath.Join(home, ".open-agent"), err
}

func connect(name string) (backend, error) {
	folder, err := agentFolder()
	if err != nil {
		return nil, fault{code: "not_running"}
	}
	link, err := dial(folder)
	if err != nil {
		return nil, fault{code: "not_running"}
	}
	c := &connected{folder: folder, name: name, link: link, replies: make(chan reply, 1)}
	go func() {
		defer close(c.replies)
		in := bufio.NewReaderSize(link, 1<<16)
		for {
			line, err := in.ReadBytes('\n')
			var r reply
			if err != nil || json.Unmarshal(line, &r) != nil {
				return
			}
			c.replies <- r
		}
	}()
	return c, nil
}

func (c *connected) close() error { return c.link.Close() }

func (c *connected) keyFile() string { return filepath.Join(c.folder, "keys.json") }

func (c *connected) keys() map[string]string {
	keys := map[string]string{}
	if data, err := os.ReadFile(c.keyFile()); err == nil {
		json.Unmarshal(data, &keys)
	}
	return keys
}

func (c *connected) remember(key string) error {
	keys := c.keys()
	keys[c.name] = key
	data, err := json.Marshal(keys)
	if err != nil {
		return err
	}
	temp, err := os.CreateTemp(c.folder, "keys-") // Made with mode 0600.
	if err != nil {
		return err
	}
	_, err = temp.Write(data)
	temp.Close()
	if err == nil {
		err = os.Rename(temp.Name(), c.keyFile())
	}
	if err != nil {
		os.Remove(temp.Name())
	}
	return err
}

func (c *connected) send(command string, args object) error {
	c.id++
	data, err := json.Marshal(object{"id": c.id, "cmd": command, "args": args})
	if err == nil {
		_, err = c.link.Write(append(data, '\n'))
	}
	if err != nil {
		return fault{code: "stopped"}
	}
	return nil
}

func (c *connected) receive() (object, error) {
	// The person can take two minutes to pick a file.
	late, deadline := "timeout", time.After(150*time.Second)
	var alive <-chan time.Time
	wait := func() {
		c.pending, c.asked, late = true, true, "waiting_for_person"
		if c.progress == nil {
			deadline = time.After(patience)
			return
		}
		deadline, alive = time.After(longPatience), time.Tick(10*time.Second)
		c.progress()
	}
	if c.pending {
		wait()
	}
	for {
		select {
		case <-alive:
			c.progress()
		case r, open := <-c.replies:
			switch {
			case !open:
				return nil, fault{code: "stopped"}
			case r.ID != c.id:
				continue // The answer to a command that timed out.
			case r.Waiting:
				if !c.pending {
					wait()
				}
				continue
			}
			c.pending = false
			switch {
			case r.Error != "":
				return nil, fault{code: r.Error}
			case r.Result == nil:
				return object{}, nil
			}
			return r.Result, nil
		case <-deadline:
			return nil, fault{code: late}
		}
	}
}

// greet asks for permission. While the person decides, the next call waits for
// the same answer. After a refusal, the next call asks the browser again.
func (c *connected) greet() error {
	if !c.pending {
		if err := c.send("hello", object{"version": socketVersion, "name": c.name, "key": c.keys()[c.name]}); err != nil {
			return err
		}
	}
	welcome, err := c.receive()
	if err != nil {
		return err
	}
	if key := str(welcome, "key"); key != "" {
		if err := c.remember(key); err != nil {
			return fault{code: "not_allowed", detail: "The key could not be saved in " + c.folder + "."}
		}
	}
	c.ready = true
	return nil
}

func (c *connected) do(command string, args object) (object, error) {
	if !c.ready {
		if err := c.greet(); err != nil {
			return nil, err
		}
	}
	if c.pending {
		return nil, fault{code: "waiting_for_person"}
	}
	if err := c.send(command, args); err != nil {
		return nil, err
	}
	return c.receive()
}

// resume waits for the answer to a step of an earlier call. It says whether
// there was one.
func (c *connected) resume() (bool, error) {
	if !c.ready || !c.pending {
		return false, nil
	}
	_, err := c.receive()
	return true, err
}

// Windows pipe names cannot hold a path. The browser makes the same name.
func pipeName(folder string) string {
	sum := sha256.Sum256([]byte(folder))
	return `\\.\pipe\open-agent-` + hex.EncodeToString(sum[:16])
}
