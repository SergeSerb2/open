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

// How long one tool call waits for the person to answer the prompt. Clients
// give up on a call after about a minute.
const patience = 45 * time.Second

// connected sends commands to the person's running browser. The browser checks
// every one of them. This side only carries them.
type connected struct {
	folder, name string
	link         io.ReadWriteCloser
	replies      chan reply
	ready        bool
	id           int
}

type reply struct {
	ID     int
	Result object
	Error  string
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
	return c, c.send("hello", object{"version": socketVersion, "name": name, "key": c.keys()[name]})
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

func (c *connected) receive(limit time.Duration, late string) (object, error) {
	select {
	case r, open := <-c.replies:
		if !open {
			return nil, fault{code: "stopped"}
		}
		if r.Error != "" {
			return nil, fault{code: r.Error}
		}
		if r.Result == nil {
			r.Result = object{}
		}
		return r.Result, nil
	case <-time.After(limit):
		return nil, fault{code: late}
	}
}

func (c *connected) do(command string, args object) (object, error) {
	if !c.ready {
		welcome, err := c.receive(patience, "waiting_for_person")
		if err != nil {
			return nil, err
		}
		if key := str(welcome, "key"); key != "" {
			if err := c.remember(key); err != nil {
				return nil, fault{code: "not_allowed", detail: "The key could not be saved in " + c.folder + "."}
			}
		}
		c.ready = true
	}
	if err := c.send(command, args); err != nil {
		return nil, err
	}
	// The person can take two minutes to pick a file.
	return c.receive(150*time.Second, "timeout")
}

// Windows pipe names cannot hold a path. The browser makes the same name.
func pipeName(folder string) string {
	sum := sha256.Sum256([]byte(folder))
	return `\\.\pipe\open-agent-` + hex.EncodeToString(sum[:16])
}
