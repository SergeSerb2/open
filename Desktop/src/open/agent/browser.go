package main

import (
	"bufio"
	"bytes"
	_ "embed"
	"encoding/json"
	"errors"
	"os"
	"os/exec"
	"path/filepath"
	"time"
)

// Set by the distribution build. Never accept a program or flags from a client.
var browserName = "chrome"

//go:embed page.js
var pageFunction string

var (
	errPipe = errors.New("browser_unavailable")
	errPage = errors.New("page_unavailable")
)

type Browser struct {
	cmd                    *exec.Cmd
	dir                    string
	input, output          *os.File
	messages               *bufio.Scanner
	session, frame, loaded string
	reader                 string
	id, ref                int
}

func launch() (*Browser, error) {
	exe, err := os.Executable()
	if err != nil {
		return nil, errPipe
	}
	exe, err = filepath.EvalSymlinks(exe)
	if err != nil {
		return nil, errPipe
	}
	binary := filepath.Join(filepath.Dir(exe), browserName)
	dir, err := os.MkdirTemp("", "open-agent-")
	if err != nil {
		return nil, errors.New("profile_unavailable")
	}
	b := &Browser{dir: dir}
	started := false
	defer func() {
		if !started {
			b.close()
		}
	}()
	reader, write, err := os.Pipe()
	if err != nil {
		return nil, errPipe
	}
	defer reader.Close()
	b.input = write
	read, writer, err := os.Pipe()
	if err != nil {
		return nil, errPipe
	}
	defer writer.Close()
	b.output = read
	b.messages = bufio.NewScanner(read)
	b.messages.Buffer(make([]byte, 8192), 2<<20)
	b.messages.Split(func(data []byte, eof bool) (int, []byte, error) {
		if end := bytes.IndexByte(data, 0); end >= 0 {
			return end + 1, data[:end], nil
		}
		return 0, nil, nil
	})
	profile, err := filepath.Abs(dir)
	if err != nil {
		return nil, errPipe
	}
	b.cmd = exec.Command(binary, "--user-data-dir="+profile, "--headless",
		"--open-agent", "--remote-debugging-pipe", "--no-first-run",
		"--no-default-browser-check", "--disable-background-networking",
		"--disable-sync", "--disable-extensions", "--disable-component-update",
		"--use-mock-keychain", "--password-store=basic", "about:blank")
	if start(b.cmd, reader, writer) != nil {
		return nil, errPipe
	}
	started = true
	return b, nil
}

func (b *Browser) close() error {
	if b.input != nil {
		b.input.Close() // Browser exits on disconnect, including when stdin closes.
	}
	if b.output != nil {
		b.output.Close()
	}
	if b.cmd != nil && b.cmd.Process != nil {
		timeout := time.AfterFunc(3*time.Second, func() { b.cmd.Process.Kill() })
		b.cmd.Wait()
		timeout.Stop()
	}
	// On Windows a child process may still have a profile file open briefly.
	for i := 0; i < 10; i++ {
		if err := os.RemoveAll(b.dir); err == nil {
			return nil
		}
		time.Sleep(50 * time.Millisecond)
	}
	return os.RemoveAll(b.dir)
}

type message struct {
	ID      int
	Method  string
	Session string `json:"sessionId"`
	Params  struct{ Name, LoaderID string }
	Result  object
	Error   json.RawMessage
}

func (b *Browser) receive() (message, error) {
	var m message
	if !b.messages.Scan() || json.Unmarshal(b.messages.Bytes(), &m) != nil {
		return m, errPipe
	}
	if m.Session == b.session && m.Method == "Page.frameNavigated" {
		b.reader = ""
	}
	if m.Session == b.session && m.Method == "Page.lifecycleEvent" && m.Params.Name == "load" {
		b.loaded = m.Params.LoaderID
	}
	return m, nil
}

// Only one request in flight. Never forward browser messages or error details.
func (b *Browser) call(method string, params object) (object, error) {
	b.id++
	req := object{"id": b.id, "method": method, "params": params}
	if b.session != "" {
		req["sessionId"] = b.session
	}
	data, err := json.Marshal(req)
	if err != nil {
		return nil, errPipe
	}
	if _, err = b.input.Write(append(data, 0)); err != nil {
		return nil, errPipe
	}
	for {
		m, err := b.receive()
		if err != nil {
			return nil, err
		}
		if m.ID == b.id {
			if m.Error != nil || m.Result == nil {
				return nil, errPage
			}
			return m.Result, nil
		}
	}
}

func (b *Browser) setup() error {
	// Never enumerate existing tabs. Only attach to the target we just created.
	ctx, err := b.call("Target.createBrowserContext", object{"disposeOnDetach": true})
	id, _ := ctx["browserContextId"].(string)
	if err != nil || id == "" {
		return errPipe
	}
	if _, err := b.call("Browser.setDownloadBehavior", object{"browserContextId": id, "behavior": "deny"}); err != nil {
		return errPipe
	}
	target, err := b.call("Target.createTarget", object{"browserContextId": id, "url": "about:blank"})
	tab, _ := target["targetId"].(string)
	if err != nil || tab == "" {
		return errPipe
	}
	attached, err := b.call("Target.attachToTarget", object{"targetId": tab, "flatten": true})
	b.session, _ = attached["sessionId"].(string)
	if err != nil || b.session == "" {
		return errPipe
	}
	if _, err := b.call("Page.enable", object{}); err != nil {
		return errPipe
	}
	if _, err = b.call("Page.setLifecycleEventsEnabled", object{"enabled": true}); err != nil {
		return err
	}
	// Load the fixed adapter once per document. Warm requests carry only data.
	_, err = b.call("Page.addScriptToEvaluateOnNewDocument", object{
		"worldName": "OpenAgent", "source": pageFunction,
	})
	return err
}

func (b *Browser) navigate(url string) error {
	result, err := b.call("Page.navigate", object{"url": url})
	if err != nil {
		return err
	}
	b.frame, _ = result["frameId"].(string)
	if b.frame == "" || result["errorText"] != nil || result["isDownload"] == true {
		return errors.New("navigation_failed")
	}
	loader, _ := result["loaderId"].(string)
	for loader != "" && loader != b.loaded {
		if _, err := b.receive(); err != nil {
			return err
		}
	}
	return nil
}

func (b *Browser) command(a []string) (object, error) {
	timeout := time.AfterFunc(20*time.Second, func() {
		b.cmd.Process.Kill()
		b.output.Close()
		b.input.Close()
	})
	defer timeout.Stop()
	if b.session == "" {
		if err := b.setup(); err != nil {
			return nil, err
		}
	}
	if a[0] == "open" {
		if err := b.navigate(a[1]); err != nil {
			return nil, err
		}
		a = a[:1]
	}
	deadline := time.Now().Add(5 * time.Second)
	for {
		result, err := b.page(a)
		if err == nil && result["error"] != "waiting" {
			if code, ok := result["error"].(string); ok {
				return nil, errors.New(code)
			}
			return result, nil
		}
		if a[0] != "wait" || errors.Is(err, errPipe) {
			return nil, err
		}
		if time.Now().After(deadline) {
			return nil, errors.New("wait_timeout")
		}
		time.Sleep(75 * time.Millisecond)
	}
}

func (b *Browser) page(a []string) (object, error) {
	// A remote function handle belongs to one document. Reuse it for reads,
	// never for actions. Navigation can race the frame notification.
	reading := a[0] == "read" || a[0] == "changes" || a[0] == "wait"
	if reading && b.reader != "" {
		result, err := b.readPage(a)
		if !errors.Is(err, errPage) {
			return result, err
		}
		b.reader = ""
	}
	// Reacquire the world after navigation. The document owns the reference map.
	world, err := b.call("Page.createIsolatedWorld", object{"frameId": b.frame, "worldName": "OpenAgent"})
	if err != nil {
		return nil, err
	}
	if world["executionContextId"] == nil {
		return nil, errPage
	}
	if reading {
		function, err := b.call("Runtime.callFunctionOn", object{
			"executionContextId":  world["executionContextId"],
			"functionDeclaration": "function() { return openAgent }",
		})
		if err != nil {
			return nil, err
		}
		remote, _ := function["result"].(object)
		b.reader, _ = remote["objectId"].(string)
		if b.reader == "" {
			return nil, errPage
		}
		return b.readPage(a)
	}
	// All input is data. The caller cannot supply code, selectors or protocol names.
	reply, err := b.call("Runtime.callFunctionOn", object{
		"executionContextId": world["executionContextId"], "functionDeclaration": "function(a, n) { return openAgent(a, n) }",
		"arguments": []object{{"value": a}, {"value": b.ref}}, "returnByValue": true,
	})
	if err != nil {
		return nil, err
	}
	return b.unpack(reply)
}

func (b *Browser) readPage(a []string) (object, error) {
	reply, err := b.call("Runtime.callFunctionOn", object{
		"objectId": b.reader, "functionDeclaration": "function(a) { return this(a) }",
		"arguments": []object{{"value": a}}, "returnByValue": true,
	})
	if err != nil {
		return nil, err
	}
	return b.unpack(reply)
}

func (b *Browser) unpack(reply object) (object, error) {
	value, _ := reply["result"].(object)
	result, ok := value["value"].(object)
	if !ok || reply["exceptionDetails"] != nil {
		return nil, errPage
	}
	if refs, ok := result["controls"].([]any); ok {
		b.ref += len(refs)
	}
	return result, nil
}
