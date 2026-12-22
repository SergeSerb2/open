package main

import (
	"fmt"
	"net/url"
	"sort"
	"strconv"
	"strings"
	"time"
	"unicode/utf16"
)

const (
	chunk    = 4000 // UTF-16 units of page text in one reply.
	perReply = 80   // Controls in one reply.
)

// An agent is the tool layer. It is the same for the person's browser and for
// an isolated one, and for the command line and MCP.
type agent struct {
	start   func() (backend, error)
	backend backend
	tab     string // The tab that a call without a tab means.
	refs    map[string]control
	nodes   map[string]string // tab and node -> reference
	next    int
	views   map[string]*view
	site    []string // Every page tool that was listed. "p1" is the first.
}

// What the agent saw last in one tab.
type view struct {
	read, snapshot map[string]int
}

func newAgent(start func() (backend, error)) *agent {
	return &agent{start: start, refs: map[string]control{}, nodes: map[string]string{}, views: map[string]*view{}}
}

func (a *agent) close() error {
	if a.backend == nil {
		return nil
	}
	return a.backend.close()
}

func (a *agent) do(command string, args object) (object, error) {
	if a.backend == nil {
		var err error
		if a.backend, err = a.start(); err != nil {
			return nil, err
		}
	}
	result, err := a.backend.do(command, args)
	if f, ok := err.(fault); ok && (f.code == "stopped" || f.code == "browser_unavailable") {
		// The next call starts again, with no tab and no reference.
		a.backend.close()
		a.backend, a.tab, a.site = nil, "", nil
		clear(a.refs)
		clear(a.nodes)
		clear(a.views)
	}
	return result, err
}

func (a *agent) view(tab string) *view {
	if a.views[tab] == nil {
		a.views[tab] = &view{}
	}
	return a.views[tab]
}

// Runs one tool. Every argument was checked against the schema in mcp.go.
func (a *agent) run(tool string, args object) (object, error) {
	tab := str(args, "tab")
	if tab == "" {
		tab = a.tab
	}
	if tab == "" && tool != "tabs" && tool != "open" {
		return nil, fault{code: "open_first"}
	}
	switch tool {
	case "tabs":
		if gone := str(args, "close"); gone != "" {
			if _, err := a.do("close", object{"tab": gone}); err != nil {
				return nil, err
			}
			if a.tab == gone {
				a.tab = ""
			}
		}
		return a.do("tabs", object{})
	case "open":
		return a.open(tab, args)
	case "read":
		return a.read(tab, args)
	case "snapshot":
		return a.snapshot(tab, args)
	case "wait":
		return a.wait(tab, args)
	case "screenshot":
		return a.do("shot", object{"tab": tab})
	case "cookies":
		return a.do("cookies", object{"tab": tab})
	case "site":
		if str(args, "tool") == "" {
			result, err := a.do("site", object{"tab": tab})
			for _, tool := range list(result["tools"]) {
				a.site = append(a.site, str(tool, "tool"))
				tool["tool"] = fmt.Sprintf("p%d", len(a.site))
			}
			return result, err
		}
		// The browser's identifier names one registration, so a page cannot put
		// another tool in its place.
		n, _ := strconv.Atoi(strings.TrimPrefix(str(args, "tool"), "p"))
		if n < 1 || n > len(a.site) {
			return nil, fault{code: "no_page_tool"}
		}
		result, err := a.do("call", object{"tab": tab, "tool": a.site[n-1], "input": args["input"]})
		if err == nil {
			text := fmt.Sprint(result["output"])
			result["output"] = clip(text, chunk)
		}
		return result, err
	}

	node := ""
	if ref := str(args, "ref"); ref != "" {
		c, err := a.check(ref)
		if err != nil {
			return nil, err
		}
		tab, node = c.tab, c.node
	}
	target := object{"tab": tab, "node": node}
	switch tool {
	case "click":
		target["button"], target["double"] = args["button"], args["double"]
		return a.act(tab, "click", target, args)
	case "type":
		if text, ok := args["text"].(string); ok {
			if node == "" {
				return nil, fault{code: "invalid_arguments", detail: "Text needs a ref."}
			}
			target["text"] = text
			if str(args, "key") == "" {
				return a.act(tab, "type", target, args)
			}
			if _, err := a.do("type", target); err != nil {
				return nil, err
			}
		} else if str(args, "key") == "" || node != "" {
			return nil, fault{code: "invalid_arguments", detail: "Give a ref with text, a key, or both."}
		}
		return a.act(tab, "key", object{"tab": tab, "key": args["key"]}, args)
	case "select":
		target["options"] = args["options"]
		return a.act(tab, "select", target, args)
	case "scroll":
		target["to"] = str(args, "to")
		if node == "" && str(args, "to") == "" {
			return nil, fault{code: "invalid_arguments", detail: "Give a ref, a direction, or both."}
		}
		return a.act(tab, "scroll", target, args)
	case "download":
		return a.do("download", target)
	case "upload":
		return a.do("upload", target)
	}
	return nil, fault{code: "invalid_arguments"}
}

func (a *agent) open(tab string, args object) (object, error) {
	command, params := "open", object{"tab": tab, "url": args["url"]}
	if to := str(args, "go"); to != "" {
		if tab == "" {
			return nil, fault{code: "open_first"}
		}
		command, params = "go", object{"tab": tab, "to": to}
	} else if !validURL(str(args, "url")) {
		return nil, fault{code: "blocked_url"}
	} else if args["new"] == true {
		params["tab"] = ""
	}
	state, err := a.do(command, params)
	if err != nil {
		return nil, err
	}
	a.tab = str(state, "tab")
	return a.then(a.tab, state, args)
}

// Acts, then waits until the page is quiet enough to look at.
func (a *agent) act(tab, command string, params, args object) (object, error) {
	before, err := a.do("tabs", object{})
	if err != nil {
		return nil, err
	}
	result, err := a.do(command, params)
	if err != nil {
		return nil, err
	}
	time.Sleep(40 * time.Millisecond)
	var after object
	for limit := time.Now().Add(10 * time.Second); ; time.Sleep(40 * time.Millisecond) {
		if after, err = a.do("tabs", object{}); err != nil {
			return nil, err
		}
		now := pick(after, tab)
		if now == nil || now["loading"] != true || time.Now().After(limit) {
			break
		}
	}
	known := map[string]bool{}
	for _, t := range list(before["tabs"]) {
		known[str(t, "tab")] = true
	}
	for _, t := range list(after["tabs"]) {
		if !known[str(t, "tab")] {
			result["opened"] = place(t)
		}
	}
	for _, o := range []object{before, after} {
		if o["dialogs"] != nil {
			result["dialogs"] = o["dialogs"]
		}
	}
	was, now := pick(before, tab), pick(after, tab)
	if now == nil {
		result["closed"] = tab
		if a.tab == tab {
			a.tab = ""
		}
		return result, nil
	}
	if str(was, "url") != str(now, "url") {
		result["page"] = place(now)
	}
	return a.then(tab, result, args)
}

func pick(tabs object, id string) object {
	for _, t := range list(tabs["tabs"]) {
		if str(t, "tab") == id {
			return t
		}
	}
	return nil
}

// Adds what the caller asked to see after the action.
func (a *agent) then(tab string, result, args object) (object, error) {
	switch str(args, "then") {
	case "read":
		seen, err := a.read(tab, object{"changed": a.views[tab] != nil && a.views[tab].read != nil})
		result["then"] = seen
		return result, err
	case "snapshot":
		seen, err := a.snapshot(tab, object{"changed": a.views[tab] != nil && a.views[tab].snapshot != nil})
		result["then"] = seen
		return result, err
	}
	return result, nil
}

// The query and fragment can hold private data, so they stay out.
func place(state object) string {
	where := str(state, "url")
	if u, err := url.Parse(where); err == nil {
		if where = u.Scheme + "://" + u.Host + u.Path; u.Scheme != "http" && u.Scheme != "https" {
			where = u.Scheme + ":"
		}
	}
	return strings.TrimSpace(fmt.Sprintf("%s %s %q", str(state, "tab"), where, clip(str(state, "title"), 80)))
}

func (a *agent) outline(tab string, mark bool) (*outline, error) {
	tree, err := a.do("tree", object{"tab": tab, "mark": mark})
	if err != nil {
		return nil, err
	}
	return makeOutline(tab, tree), nil
}

func (a *agent) read(tab string, args object) (object, error) {
	if ref := str(args, "ref"); ref != "" {
		c, err := a.check(ref)
		if err != nil {
			return nil, err
		}
		result, err := a.do("value", object{"tab": c.tab, "node": c.node})
		if err != nil {
			return nil, err
		}
		return page(str(result, "text"), int(number(args["after"])))
	}
	o, err := a.outline(tab, false)
	if err != nil {
		return nil, err
	}
	text := strings.TrimSpace(o.text.String())
	v := a.view(tab)
	last := v.read
	v.read = count(strings.Split(text, "\n"))
	if args["changed"] == true && last != nil {
		lines := strings.Split(text, "\n")
		added, gone := diff(lines, last)
		if len(added) == 0 && gone == 0 {
			return object{"unchanged": true}, nil
		}
		var fresh []string
		for _, i := range added {
			fresh = append(fresh, lines[i])
		}
		result, err := page(strings.Join(fresh, "\n"), 0)
		result["gone"] = gone
		return result, err
	}
	return page(text, int(number(args["after"])))
}

func count(lines []string) map[string]int {
	out := map[string]int{}
	for _, line := range lines {
		out[line]++
	}
	return out
}

// The positions of lines that were not there before, and how many are gone.
func diff(lines []string, last map[string]int) (added []int, gone int) {
	left := map[string]int{}
	for line, n := range last {
		left[line] = n
		gone += n
	}
	for i, line := range lines {
		if left[line] > 0 {
			left[line]--
			gone--
		} else {
			added = append(added, i)
		}
	}
	return added, gone
}

// Offsets count UTF-16 units and never split a pair.
func page(text string, after int) (object, error) {
	units := utf16.Encode([]rune(text))
	low := func(i int) bool { return i < len(units) && units[i] >= 0xdc00 && units[i] < 0xe000 }
	if after < 0 || after > len(units) || low(after) {
		return nil, fault{code: "invalid_offset"}
	}
	end := min(after+chunk, len(units))
	if low(end) {
		end--
	}
	result := object{"text": string(utf16.Decode(units[after:end]))}
	if end < len(units) {
		result["next"] = end
	}
	return result, nil
}

func (a *agent) snapshot(tab string, args object) (object, error) {
	o, err := a.outline(tab, true)
	if err != nil {
		return nil, err
	}
	same := map[string]int{}
	for _, c := range o.controls {
		same[c.line]++
	}
	live := map[string]bool{}
	lines, shown := []string{}, []int{}
	for i, c := range o.controls {
		key := tab + "/" + c.node
		ref := a.nodes[key]
		if ref == "" {
			a.next++
			ref = fmt.Sprintf("@%d", a.next)
			a.nodes[key] = ref
		}
		live[ref] = true
		a.refs[ref] = c
		c.shown["ref"] = ref
		line := ref + " " + c.line
		// A row's text tells one "Delete" from the next.
		if same[c.line] > 1 && c.near != "" && c.near != c.shown["name"] {
			line += fmt.Sprintf(" in %q", c.near)
		}
		lines, shown = append(lines, line), append(shown, i)
	}
	for key, ref := range a.nodes {
		if strings.HasPrefix(key, tab+"/") && !live[ref] {
			delete(a.nodes, key)
			delete(a.refs, ref)
		}
	}
	v := a.view(tab)
	last := v.snapshot
	v.snapshot = count(lines)
	result := object{}
	if args["changed"] == true && last != nil {
		var gone int
		if shown, gone = diff(lines, last); len(shown) == 0 && gone == 0 {
			return object{"unchanged": true}, nil
		}
		result["gone"] = gone
	}
	if find := strings.ToLower(str(args, "find")); find != "" {
		var kept []int
		for _, i := range shown {
			if strings.Contains(strings.ToLower(lines[i]), find) {
				kept = append(kept, i)
			}
		}
		shown = kept
	}
	after := int(number(args["after"]))
	if after < 0 || after > len(shown) {
		return nil, fault{code: "invalid_offset"}
	}
	end := min(after+perReply, len(shown))
	if end < len(shown) {
		result["next"] = end
		result["more"] = len(shown) - end
	}
	text, controls := []string{}, []object{}
	for _, i := range shown[after:end] {
		text, controls = append(text, lines[i]), append(controls, o.controls[i].shown)
	}
	result["lines"], result["controls"] = text, controls
	return result, nil
}

// Finds the control again and compares it with what the agent saw.
func (a *agent) check(ref string) (control, error) {
	c, ok := a.refs[ref]
	if !ok {
		return c, fault{code: "stale_ref"}
	}
	now, err := a.do("node", object{"tab": c.tab, "node": c.node})
	if err == nil && (now["ignored"] == true || identity(now) != c.identity) {
		err = fault{code: "stale_ref"}
	}
	return c, err
}

func (a *agent) wait(tab string, args object) (object, error) {
	text, gone := str(args, "text"), str(args, "gone")
	if (text == "") == (gone == "") {
		return nil, fault{code: "invalid_arguments", detail: "Give text or gone."}
	}
	seconds := number(args["seconds"])
	if seconds == 0 {
		seconds = 5
	}
	for limit := time.Now().Add(time.Duration(seconds * float64(time.Second))); ; time.Sleep(75 * time.Millisecond) {
		o, err := a.outline(tab, false)
		if err != nil && err != errPage {
			return nil, err
		}
		if err == nil {
			page := strings.Join(strings.Fields(o.text.String()), " ")
			if text != "" && strings.Contains(page, text) || gone != "" && !strings.Contains(page, gone) {
				return a.then(tab, object{}, args)
			}
		}
		if time.Now().After(limit) {
			return nil, fault{code: "wait_timeout"}
		}
	}
}

// Shows a result as short text for a model.
func render(result object) string {
	var out []string
	add := func(format string, v ...any) { out = append(out, fmt.Sprintf(format, v...)) }
	if s := str(result, "tab"); s != "" {
		add("%s", place(result))
	}
	if tabs, ok := result["tabs"]; ok {
		all := list(tabs)
		for _, t := range all {
			line := place(t)
			if space := str(t, "space"); space != "" {
				line += " in Space " + fmt.Sprintf("%q", clip(space, 40))
			}
			out = append(out, line)
		}
		if len(all) == 0 {
			add("No tabs. Use open.")
		}
	}
	if s := str(result, "page"); s != "" {
		add("now %s", s)
	}
	if s := str(result, "opened"); s != "" {
		add("opened %s", s)
	}
	if s := str(result, "closed"); s != "" {
		add("%s closed", s)
	}
	dialogs, _ := result["dialogs"].([]string)
	for _, d := range dialogs {
		add("The page asked %q. Answered OK.", d)
	}
	if result["unchanged"] == true {
		add("unchanged")
	}
	if s, ok := result["text"].(string); ok {
		add("%s", s)
	}
	if lines, ok := result["lines"].([]string); ok {
		if len(lines) == 0 && result["gone"] == nil {
			add("No controls.")
		}
		out = append(out, lines...)
	}
	if gone, _ := result["gone"].(int); gone > 0 {
		add("[%d lines gone]", gone)
	}
	if next, ok := result["next"].(int); ok {
		if more, ok := result["more"].(int); ok {
			add("[%d more: after=%d]", more, next)
		} else {
			add("[more: after=%d]", next)
		}
	}
	if s := str(result, "file"); s != "" {
		add("%s, %d bytes, %s", s, int(number(result["bytes"])), str(result, "path"))
	}
	if files, ok := result["files"].([]any); ok {
		add("The field has: %v", files)
	}
	if tools, ok := result["tools"]; ok {
		all := list(tools)
		sort.Slice(all, func(i, j int) bool { return str(all[i], "name") < str(all[j], "name") })
		for _, t := range all {
			claims := ""
			if hints, _ := t["annotations"].(object); hints != nil {
				if hints["readOnly"] == true {
					claims += ", says it only reads"
				}
				if hints["consequential"] == true {
					claims += ", says it has real effects"
				}
			}
			add("%s from %s%s: %s %q\n  input %s", str(t, "tool"), str(t, "origin"), claims,
				clip(str(t, "name"), 60), clip(str(t, "description"), 300), clip(encode(t["input"]), 1000))
		}
		if len(all) == 0 {
			add("This page offers no tools.")
		}
	}
	if s, ok := result["output"].(string); ok {
		add("%s", s)
	}
	for _, c := range list(result["cookies"]) {
		add("%s=%s", str(c, "name"), str(c, "value"))
	}
	if then, _ := result["then"].(object); then != nil {
		out = append(out, render(then))
	}
	if len(out) == 0 {
		return "ok"
	}
	return strings.Join(out, "\n")
}

func origin(address string) string {
	u, err := url.Parse(address)
	if err != nil {
		return ""
	}
	return u.Scheme + "://" + u.Host
}
