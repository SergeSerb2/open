package main

import (
	"bufio"
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"os"
	"path/filepath"
	"slices"
	"time"
)

const socketVersion = 1

// How long one tool call waits for the person. Clients give up on a call after
// a minute, and a progress message does not change that.
const patience = 45 * time.Second

// connected sends commands to the person's running browser. The browser checks
// every one of them. This side only carries them.
type connected struct {
	folder, name string
	link         io.ReadWriteCloser
	replies      chan reply
	ready        bool
	pending      bool // The last command has no answer yet.
	person       bool // It waits for the person.
	acts         bool // It can change something.
	asked        bool // The person got a question since the last look.
	id           int
	job          job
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
	if err == errFolder {
		return nil, err
	}
	if err != nil {
		return nil, fault{code: "not_running"}
	}
	c := &connected{folder: folder, name: name, link: link, replies: make(chan reply, 1)}
	go func() {
		defer close(c.replies)
		in := bufio.NewReaderSize(link, 1<<16)
		for {
			line, err := readTo(in, '\n', mostBytes)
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

// A pairing is one line of the key file. Each profile of the browser gives its
// own key, so a name can have several. A new line goes to the end in one write.
// So two helpers at the same time lose nothing.
type pairing struct{ Name, Key string }

func (c *connected) keyFile() string { return filepath.Join(c.folder, "keys.jsonl") }

// The newest keys of this name.
func (c *connected) keys() []string {
	keys := []string{}
	data, _ := os.ReadFile(c.keyFile())
	for _, line := range bytes.Split(data, []byte("\n")) {
		var p pairing
		if json.Unmarshal(line, &p) == nil && p.Name == c.name {
			keys = append(keys, p.Key)
		}
	}
	return keys[max(0, len(keys)-16):]
}

func (c *connected) remember(key string) error {
	data, err := json.Marshal(pairing{c.name, key})
	if err != nil {
		return err
	}
	file, err := os.OpenFile(c.keyFile(), os.O_CREATE|os.O_APPEND|os.O_WRONLY, 0o600)
	if err != nil {
		return err
	}
	// The first line break ends a line that a crash cut.
	_, err = file.Write([]byte("\n" + string(data) + "\n"))
	return errors.Join(err, file.Close())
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
	limit := c.job.limit(150 * time.Second)
	if c.pending {
		limit = patience
	}
	c.pending, c.asked = true, c.asked || c.person
	deadline := time.After(limit)
	for {
		select {
		case r, open := <-c.replies:
			switch {
			case !open:
				return nil, fault{code: "stopped"}
			case r.ID != c.id:
				continue // The answer to a command that was given up.
			case r.Waiting:
				if !c.person {
					c.person, c.asked = true, true
					deadline = time.After(patience)
				}
				continue
			}
			c.pending, c.person = false, false
			switch {
			case r.Error != "":
				return nil, fault{code: r.Error}
			case r.Result == nil:
				return object{}, nil
			}
			return r.Result, nil
		case <-c.job.Done():
			c.giveUp()
			return nil, errCancelled
		case <-deadline:
			if c.person {
				return nil, fault{code: "waiting_for_person"}
			}
			c.giveUp()
			c.pending = c.pending || c.acts
			return nil, errTimeout
		}
	}
}

// Tells the browser that nobody waits for the last command. It closes its
// question to the person. The answer to a hello can hold a key, so the next
// call takes it. After a time limit it also takes the answer to an action.
// Otherwise the agent could repeat a step that is done.
func (c *connected) giveUp() {
	c.pending, c.person = !c.ready, false
	data, _ := json.Marshal(object{"id": c.id, "cmd": "cancel"})
	c.link.Write(append(data, '\n'))
}

// greet asks for permission. While the person decides, the next call waits for
// the same answer. After a refusal, the next call asks the browser again.
func (c *connected) greet() error {
	if !c.pending {
		if err := c.send("hello", object{"version": socketVersion, "name": c.name, "keys": c.keys()}); err != nil {
			return err
		}
	}
	welcome, err := c.receive()
	if err == errCancelled && c.job.Err() == nil {
		return c.greet() // This was the answer to an earlier call.
	}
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

func (c *connected) do(j job, command string, args object) (object, error) {
	c.job = j
	if !c.ready {
		if err := c.greet(); err != nil {
			return nil, err
		}
	}
	if c.pending {
		if c.person {
			return nil, fault{code: "waiting_for_person"}
		}
		return nil, errTimeout
	}
	c.acts = slices.Contains([]string{"click", "type", "key", "select", "download", "upload", "call"}, command)
	if err := c.send(command, args); err != nil {
		return nil, err
	}
	return c.receive()
}

// resume waits for the answer to a step of an earlier call. It says whether
// the step ended.
func (c *connected) resume(j job) (bool, error) {
	c.job = j
	if !c.ready || !c.pending {
		return false, nil
	}
	if _, err := c.receive(); err != errCancelled || j.Err() != nil {
		return true, err
	}
	return false, nil // The browser gave it up in time.
}

// Windows pipe names cannot hold a path. The browser makes the same name.
func pipeName(folder string) string {
	sum := sha256.Sum256([]byte(folder))
	return `\\.\pipe\open-agent-` + hex.EncodeToString(sum[:16])
}
