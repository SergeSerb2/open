// open-agent owns one disposable Open Desktop process for the lifetime of stdin.
package main

import (
	"bufio"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/url"
	"os"
	"os/signal"
	"strconv"
	"strings"
	"syscall"
	"unicode/utf8"
)

const help = `open-agent — drive one disposable, headless Open Desktop tab
  open-agent --isolated read URL       Read up to 4000 UTF-16 units
  open-agent --isolated snapshot URL   List visible controls and references
  open-agent --isolated run            Keep one browser until EOF

run accepts one JSON array per line and flushes one JSON reply per command.
  ["open","https://example.org/"]   Navigate to an HTTP(S) page
  ["read"]                          Read visible text
  ["read","4000"]                   Continue at the returned UTF-16 offset
  ["changes"]                       Read first chunk only if it changed
  ["snapshot"]                      Refresh up to 80 control references
  ["fill","@1","search words"]       Replace a text or search field
  ["click","@2"]                    Activate a control
  ["wait","Results"]                Wait up to 5 seconds for visible text

Use the latest snapshot. Take a new one after navigation or control changes.
Use only public, non-sensitive data. No login, profile attachment or raw RPC.
Stop on the first error. Exit 0 on success, 1 on command failure, 2 on usage errors.`

type object = map[string]any

func validURL(raw string) bool {
	u, err := url.Parse(raw)
	return err == nil && (u.Scheme == "http" || u.Scheme == "https") &&
		u.Hostname() != "" && u.User == nil && !strings.ContainsAny(raw, "\\\r\n\t ")
}

func valid(a []string) bool {
	if len(a) == 0 {
		return false
	}
	switch a[0] {
	case "open":
		return len(a) == 2 && len(a[1]) <= 8192 && validURL(a[1])
	case "read":
		if len(a) == 1 {
			return true
		}
		if len(a) == 2 {
			_, err := strconv.ParseUint(a[1], 10, 31)
			return err == nil
		}
	case "snapshot", "changes":
		return len(a) == 1
	case "wait":
		return len(a) == 2 && len(a[1]) > 0 && len(a[1]) <= 512
	case "click", "fill":
		if (a[0] == "click" && len(a) != 2) ||
			(a[0] == "fill" && (len(a) != 3 || len(a[2]) > 4096)) {
			return false
		}
		_, err := strconv.ParseUint(strings.TrimPrefix(a[1], "@"), 10, 31)
		return err == nil && strings.HasPrefix(a[1], "@")
	}
	return false
}

// Decode arrays of strings strictly. Unmarshaling null into a Go string
// would silently replace a missing fill argument with the empty string.
func decode(line []byte) []string {
	var values []any
	if !utf8.Valid(line) || json.Unmarshal(line, &values) != nil {
		return nil
	}
	cmd := make([]string, len(values))
	for i, v := range values {
		s, ok := v.(string)
		if !ok {
			return nil
		}
		cmd[i] = s
	}
	return cmd
}

func run(args []string, in io.Reader, out io.Writer) (status int) {
	if len(args) == 0 || (len(args) == 1 && (args[0] == "--help" || args[0] == "-h" || args[0] == "help")) {
		fmt.Fprintln(out, help)
		return 0
	}
	enc := json.NewEncoder(out)
	enc.SetEscapeHTML(false)
	fail := func(code string) { enc.Encode(object{"error": code}) }
	if args[0] != "--isolated" {
		fail("isolation_required")
		return 2
	}
	stream := len(args) == 2 && args[1] == "run"
	if !stream && (len(args) != 3 || (args[1] != "read" && args[1] != "snapshot") || !valid([]string{"open", args[2]})) {
		fail("invalid_arguments")
		return 2
	}

	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	var browser *Browser
	defer func() {
		if browser != nil && browser.close() != nil {
			fmt.Fprintln(os.Stderr, "Could not remove the disposable profile.")
			status = 1
		}
	}()
	execute := func(a []string) (object, error) {
		if browser == nil {
			if a[0] != "open" {
				return nil, errors.New("open_first")
			}
			var err error
			browser, err = launch()
			if err != nil {
				return nil, err
			}
		}
		return browser.command(a)
	}
	if !stream {
		_, err := execute([]string{"open", args[2]})
		if err == nil {
			var result object
			result, err = execute(args[1:2])
			if err == nil {
				err = enc.Encode(result)
			}
		}
		if err != nil {
			fail(err.Error())
			return 1
		}
		return 0
	}

	input := bufio.NewScanner(in)
	input.Buffer(make([]byte, 4096), 16*1024)
	// Waiting for another command must not prevent cleanup on interrupt.
	lines := make(chan []string)
	go func() {
		defer close(lines)
		for input.Scan() {
			select {
			case lines <- decode(input.Bytes()):
			case <-ctx.Done():
				return
			}
		}
	}()
	for count := 0; ; count++ {
		select {
		case <-ctx.Done():
			return 130
		case a, more := <-lines:
			if !more {
				if input.Err() != nil || count == 0 {
					fail("invalid_input")
					return 2
				}
				return 0
			}
			if !valid(a) {
				fail("invalid_command")
				return 1
			}
			result, err := execute(a)
			if err != nil {
				fail(err.Error())
				return 1
			}
			if enc.Encode(result) != nil {
				return 1
			}
		}
	}
}

func main() { os.Exit(run(os.Args[1:], os.Stdin, os.Stdout)) }
