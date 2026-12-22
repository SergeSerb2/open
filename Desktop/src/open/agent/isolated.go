package main

import (
	"crypto/sha256"
	_ "embed"
	"fmt"
	"math"
	"net/url"
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"time"
)

//go:embed page.js
var pageScript string

type object = map[string]any

// A backend runs the commands of docs/desktop/spec/agents.md on a browser.
// socket.go sends them to the person's browser, which applies its own rules.
type backend interface {
	do(j job, command string, args object) (object, error)
	close() error
}

// A document is one page load in one frame. Its number is never used again, so
// a node identifier such as "3.41" cannot reach a later document.
type document struct {
	session, frame, url string
	object              string // The document in the script's own world.
}

type tab struct {
	id, target, session string
	url                 string // Of the page that came, not of one on its way.
	visits              int    // Pages and addresses that came.
	loading             bool
	sessions            []string // The page, then its cross-process frames.
	tools               map[string]object
}

// isolated drives a disposable headless browser over a DevTools pipe.
type isolated struct {
	pipe      *pipe
	context   string
	files     []string
	tabs      []*tab
	front     *tab
	nextTab   int
	documents map[int]*document
	numbers   map[string]int // frame -> current document
	nextDoc   int
	attach    []object // Pop-ups and frames that need a session or a setup.
	dialogs   []string
	replies   map[string]object // Page tool invocation -> response
	download  object
	percent   object
}

func startIsolated(files []string) (backend, error) {
	b := &isolated{files: files, documents: map[int]*document{},
		numbers: map[string]int{}, replies: map[string]object{}}
	var err error
	if b.pipe, err = launch(b.event); err != nil {
		return nil, err
	}
	created, err := b.pipe.call("", "Target.createBrowserContext", object{"disposeOnDetach": true})
	b.context, _ = created["browserContextId"].(string)
	if err == nil {
		err = b.downloads("deny")
	}
	if err == nil {
		_, err = b.pipe.call("", "Target.setDiscoverTargets", object{"discover": true})
	}
	if err != nil {
		b.pipe.close()
		return nil, fault{code: "browser_unavailable"}
	}
	return b, nil
}

func (b *isolated) close() error { return b.pipe.close() }

func (b *isolated) downloads(behavior string) error {
	params := object{"browserContextId": b.context, "behavior": behavior, "eventsEnabled": true}
	if behavior != "deny" {
		params["downloadPath"] = filepath.Join(b.pipe.dir, "downloads")
	}
	_, err := b.pipe.call("", "Browser.setDownloadBehavior", params)
	return err
}

func str(o object, path ...string) string {
	for _, key := range path[:len(path)-1] {
		o, _ = o[key].(object)
	}
	s, _ := o[path[len(path)-1]].(string)
	return s
}

func number(v any) float64 {
	f, _ := v.(float64)
	return f
}

func list(v any) []object {
	items, _ := v.([]any)
	out := make([]object, 0, len(items))
	for _, item := range items {
		if o, ok := item.(object); ok {
			out = append(out, o)
		}
	}
	return out
}

func (b *isolated) bySession(session string) *tab {
	for _, t := range b.tabs {
		for _, s := range t.sessions {
			if s == session {
				return t
			}
		}
	}
	return nil
}

func (b *isolated) forget(frame string) {
	delete(b.documents, b.numbers[frame])
	delete(b.numbers, frame)
}

func (b *isolated) closed(match func(*tab) bool) {
	i := slices.IndexFunc(b.tabs, match)
	if i < 0 {
		return
	}
	for _, s := range b.tabs[i].sessions {
		b.forgetSession(s)
	}
	if b.front == b.tabs[i] {
		b.front = nil
	}
	b.tabs = append(b.tabs[:i:i], b.tabs[i+1:]...)
}

func (b *isolated) forgetSession(session string) {
	for frame, number := range b.numbers {
		if doc := b.documents[number]; doc != nil && doc.session == session {
			b.forget(frame)
		}
	}
}

// The page's tools go with the page. The browser sends no event for that.
func (t *tab) forgetTools(frame string) {
	for id, tool := range t.tools {
		if str(tool, "frameId") == frame {
			delete(t.tools, id)
		}
	}
}

// Runs inside pipe.wait, so it must not call the browser.
func (b *isolated) event(m message) {
	t := b.bySession(m.Session)
	switch m.Method {
	case "Target.targetCreated":
		info, _ := m.Params["targetInfo"].(object)
		if str(info, "type") == "page" && str(info, "browserContextId") == b.context && str(info, "openerId") != "" {
			b.attach = append(b.attach, object{"target": str(info, "targetId")})
		}
	case "Target.targetDestroyed":
		b.closed(func(t *tab) bool { return t.target == str(m.Params, "targetId") })
	case "Target.attachedToTarget":
		if t != nil && str(m.Params, "targetInfo", "type") == "iframe" {
			t.sessions = append(t.sessions, str(m.Params, "sessionId"))
			b.attach = append(b.attach, object{"session": str(m.Params, "sessionId")})
		}
	case "Target.detachedFromTarget":
		b.closed(func(t *tab) bool { return t.session == str(m.Params, "sessionId") })
		if t != nil {
			for i, s := range t.sessions {
				if s == str(m.Params, "sessionId") {
					t.sessions = append(t.sessions[:i:i], t.sessions[i+1:]...)
					b.forgetSession(s)
					break
				}
			}
		}
	case "Page.frameNavigated":
		b.forget(str(m.Params, "frame", "id"))
		if t != nil {
			t.forgetTools(str(m.Params, "frame", "id"))
		}
		if t != nil && str(m.Params, "frame", "id") == t.target {
			t.visits++
			if t.url = str(m.Params, "frame", "unreachableUrl"); t.url == "" {
				t.url = str(m.Params, "frame", "url") + str(m.Params, "frame", "urlFragment")
			}
			// The browser can keep the old page for "back". Then its frames
			// send no event, but their objects are gone.
			for frame, number := range b.numbers {
				if doc := b.documents[number]; doc != nil && slices.Contains(t.sessions, doc.session) {
					b.forget(frame)
					t.forgetTools(frame)
				}
			}
			if str(m.Params, "type") == "BackForwardCacheRestore" {
				// It does not list the tools of the page again by itself.
				b.pipe.send(m.Session, "WebMCP.disable", object{})
				b.pipe.send(m.Session, "WebMCP.enable", object{})
			}
		}
	case "Page.frameDetached":
		b.forget(str(m.Params, "frameId"))
		if t != nil {
			t.forgetTools(str(m.Params, "frameId"))
		}
	case "Page.navigatedWithinDocument":
		// A route change can reuse a control for something else.
		frame := str(m.Params, "frameId")
		if t != nil && frame == t.target {
			t.visits++
			t.url = str(m.Params, "url")
		}
		if doc := b.documents[b.numbers[frame]]; doc != nil && doc.url != str(m.Params, "url") {
			b.forget(frame)
		}
	case "Page.frameStartedLoading", "Page.frameStoppedLoading":
		if t != nil && str(m.Params, "frameId") == t.target {
			t.loading = m.Method == "Page.frameStartedLoading"
		}
	case "Page.javascriptDialogOpening":
		// Nothing is signed in here, so the page gets its answer. In the
		// person's browser the person answers.
		b.dialogs = append(b.dialogs, clip(str(m.Params, "message"), 200))
		b.pipe.send(m.Session, "Page.handleJavaScriptDialog", object{
			"accept": true, "promptText": str(m.Params, "defaultPrompt")})
	case "Browser.downloadWillBegin":
		b.download = m.Params
	case "Browser.downloadProgress":
		b.percent = m.Params
	case "WebMCP.toolsAdded":
		for _, tool := range list(m.Params["tools"]) {
			if t != nil {
				tool["session"] = m.Session
				t.tools[str(tool, "toolId")] = tool
			}
		}
	case "WebMCP.toolsRemoved":
		for _, tool := range list(m.Params["tools"]) {
			if t != nil {
				delete(t.tools, str(tool, "toolId"))
			}
		}
	case "WebMCP.toolResponded":
		b.replies[str(m.Params, "invocationId")] = m.Params
	}
}

func (b *isolated) adopt(target string) (*tab, error) {
	attached, err := b.pipe.call("", "Target.attachToTarget", object{"targetId": target, "flatten": true})
	session := str(attached, "sessionId")
	if err != nil || session == "" {
		return nil, errPage
	}
	b.nextTab++
	t := &tab{id: "t" + strconv.Itoa(b.nextTab), target: target, session: session,
		sessions: []string{session}, tools: map[string]object{}}
	b.tabs = append(b.tabs, t)
	b.front = nil // A new tab opens in front.
	return t, b.prepare(session)
}

// Sends all of it before it waits, so that a cancelled call leaves nothing out.
func (b *isolated) prepare(session string) error {
	open, failed := map[int]bool{}, false
	for _, c := range []struct {
		method string
		params object
	}{
		{"Page.enable", object{}},
		{"WebMCP.enable", object{}},
		{"Target.setAutoAttach", object{"autoAttach": true, "waitForDebuggerOnStart": false, "flatten": true}},
	} {
		id, err := b.pipe.send(session, c.method, c.params)
		if err != nil {
			return err
		}
		open[id] = true
	}
	err := b.pipe.wait(b.pipe.job.limit(20*time.Second), func(m *message) bool {
		failed = failed || open[m.ID] && m.Error != nil
		delete(open, m.ID)
		return len(open) == 0
	})
	if err == nil && failed {
		err = errPage
	}
	return err
}

// Attaches to the frames and pop-ups that events announced.
func (b *isolated) settle() {
	for len(b.attach) > 0 {
		next := b.attach[0]
		b.attach = b.attach[1:]
		if target, ok := next["target"].(string); ok {
			b.adopt(target)
		} else if b.bySession(str(next, "session")) != nil {
			b.prepare(str(next, "session")) // The frame can be gone already.
		}
	}
}

func validURL(raw string) bool {
	u, err := url.Parse(raw)
	return err == nil && len(raw) <= 8192 && (u.Scheme == "http" || u.Scheme == "https") &&
		u.Hostname() != "" && u.User == nil && !strings.ContainsAny(raw, "\\\r\n\t ")
}

func (b *isolated) do(j job, command string, args object) (result object, err error) {
	b.pipe.job = j
	b.pipe.wait(0, func(*message) bool { return false }) // Handle waiting events.
	b.settle()
	defer func() {
		if len(b.dialogs) > 0 && result != nil {
			result["dialogs"] = b.dialogs
			b.dialogs = nil
		}
	}()
	switch command {
	case "tabs":
		tabs := []any{}
		for _, t := range b.tabs {
			if state, err := b.state(t); err == nil {
				tabs = append(tabs, state)
			} else if err != (fault{code: "no_tab"}) {
				return nil, err
			}
		}
		return object{"tabs": tabs}, nil
	case "open":
		if !validURL(str(args, "url")) {
			return nil, fault{code: "blocked_url"}
		}
	}
	t, err := b.find(str(args, "tab"))
	created := command == "open" && str(args, "tab") == ""
	if created {
		var target object
		target, err = b.pipe.call("", "Target.createTarget", object{"browserContextId": b.context, "url": "about:blank"})
		if err == nil {
			t, err = b.adopt(str(target, "targetId"))
		}
	}
	if err != nil {
		return nil, err
	}
	if b.front != t && command != "state" && command != "close" {
		// A hidden page handles input seconds late.
		if _, err := b.pipe.call("", "Target.activateTarget", object{"targetId": t.target}); err != nil {
			return nil, fault{code: "no_tab"}
		}
		b.front = t
	}
	switch command {
	case "open":
		state, err := b.visit(t, "Page.navigate", object{"url": args["url"]})
		if f, ok := err.(fault); ok && f.code == "navigation_failed" && created {
			b.shut(t)
		}
		return state, err
	case "go":
		return b.history(t, str(args, "to"))
	case "state":
		return b.state(t)
	case "close":
		return object{}, b.shut(t)
	case "tree":
		return b.tree(t, args["mark"] == true)
	case "shot":
		return b.shot(t)
	case "site":
		return b.pageTools(t)
	case "call":
		return b.callPageTool(t, str(args, "tool"), args["input"])
	case "cookies":
		return nil, fault{code: "needs_full"}
	case "key":
		return object{}, b.key(t, str(args, "key"))
	case "scroll":
		return b.scroll(t, args)
	}
	doc, node, err := b.locate(str(args, "node"))
	if err != nil {
		return nil, err
	}
	switch command {
	case "node":
		var reply axTree
		err := b.pipe.fetch(doc.session, "Accessibility.getPartialAXTree",
			object{"backendNodeId": node, "fetchRelatives": false}, &reply)
		if err != nil || len(reply.Nodes) == 0 {
			return nil, fault{code: "stale_ref"}
		}
		return trim(reply.Nodes[0]), nil
	case "value":
		return b.script(doc, node, "value", nil)
	case "select":
		return b.script(doc, node, "select", args["options"])
	case "click":
		return object{}, b.click(doc, node, "click", args)
	case "type":
		return b.typeText(doc, node, str(args, "text"))
	case "download":
		return b.save(doc, node)
	case "upload":
		return b.upload(doc, node)
	}
	return nil, fault{code: "invalid_arguments"}
}

func (b *isolated) shut(t *tab) error {
	if _, err := b.pipe.call("", "Target.closeTarget", object{"targetId": t.target}); err != nil {
		return err
	}
	return b.pipe.wait(5*time.Second, func(*message) bool { return !slices.Contains(b.tabs, t) })
}

func (b *isolated) find(id string) (*tab, error) {
	for _, t := range b.tabs {
		if t.id == id {
			return t, nil
		}
	}
	return nil, fault{code: "no_tab"}
}

// The page's title, address and load state.
func (b *isolated) state(t *tab) (object, error) {
	reply, err := b.pipe.call("", "Target.getTargetInfo", object{"targetId": t.target})
	if err == errPage {
		err = fault{code: "no_tab"}
	}
	if err != nil {
		return nil, err
	}
	if t.url == "" { // A pop-up. Its page can be older than our connection.
		past, _ := b.pipe.call(t.session, "Page.getNavigationHistory", object{})
		if entries, i := list(past["entries"]), int(number(past["currentIndex"])); i < len(entries) {
			t.url = str(entries[i], "url")
		}
	}
	return object{"tab": t.id, "url": strings.TrimPrefix(t.url, "about:blank"),
		"title": str(reply, "targetInfo", "title"), "loading": t.loading}, nil
}

// Goes to another page and waits up to 20 seconds for it. A page that came and
// still loads is useful. If none came, the tab stays where it was.
func (b *isolated) visit(t *tab, method string, params object) (object, error) {
	b.pipe.job.end = time.Now().Add(20 * time.Second)
	before := t.visits
	reply, err := b.pipe.call(t.session, method, params)
	if reply["errorText"] != nil || reply["isDownload"] == true {
		return nil, fault{code: "navigation_failed"}
	}
	arrived := func(*message) bool { return t.visits != before && !t.loading }
	if err == nil && !arrived(nil) {
		err = b.pipe.wait(time.Until(b.pipe.job.end), arrived)
	}
	if err == errTimeout && t.visits == before {
		b.pipe.send(t.session, "Page.stopLoading", object{})
		return nil, fault{code: "navigation_failed", detail: "No page came in 20 seconds."}
	}
	if err != nil && err != errTimeout {
		return nil, err
	}
	return b.state(t)
}

func (b *isolated) history(t *tab, to string) (object, error) {
	if to == "reload" {
		return b.visit(t, "Page.reload", object{})
	}
	reply, err := b.pipe.call(t.session, "Page.getNavigationHistory", object{})
	if err != nil {
		return nil, err
	}
	step := map[string]int{"back": -1, "forward": 1}[to]
	entries := list(reply["entries"])
	index := int(number(reply["currentIndex"])) + step
	if step == 0 {
		return nil, fault{code: "invalid_arguments"}
	}
	// The first entry is the blank page that the tab started with.
	if index < 1 || index >= len(entries) {
		return nil, fault{code: "no_history"}
	}
	return b.visit(t, "Page.navigateToHistoryEntry", object{"entryId": entries[index]["id"]})
}

type axValue struct{ Value any }

type axTree struct{ Nodes []axNode }

type axNode struct {
	NodeID           string
	Ignored          bool
	Role, Name       struct{ Value string }
	Value            axValue
	BackendDOMNodeID int
	ChildIDs         []any
	Properties       []struct {
		Name  string
		Value axValue
	}
}

// Keeps the fields that an agent may see. The text of an editable control is
// never one of them. See "value" in page.js.
func trim(n axNode) object {
	out := object{"id": n.NodeID, "role": n.Role.Value, "name": n.Name.Value, "children": n.ChildIDs, "ignored": n.Ignored}
	for _, p := range n.Properties {
		value := p.Value.Value
		switch p.Name {
		case "busy", "checked", "disabled", "editable", "expanded", "focusable", "invalid", "level", "pressed", "readonly", "required", "selected":
			if value != nil && value != false && value != "false" || p.Name == "checked" || p.Name == "pressed" {
				out[p.Name] = value
			}
		case "url":
			// The agent does not see where a link leads, only that it changed.
			hash := sha256.Sum256([]byte(fmt.Sprint(value)))
			out["target"] = fmt.Sprintf("%x", hash[:8])
		}
	}
	value := ""
	if n.Value.Value != nil {
		value = fmt.Sprint(n.Value.Value) // A slider has a number.
	}
	if out["editable"] != nil {
		out["filled"] = value != ""
	} else if value != "" {
		out["value"] = value
	}
	return out
}

// With mark, page.js remembers where each control leads, because the agent is
// about to see them.
func (b *isolated) tree(t *tab, mark bool) (object, error) {
	frames := []any{}
	var add func(session string, tree object, parent string) error
	seen := map[string]string{} // frame -> session
	add = func(session string, tree object, parent string) error {
		frame, _ := tree["frame"].(object)
		id, address := str(frame, "id"), str(frame, "url")
		seen[id] = session
		var reply axTree
		err := b.pipe.fetch(session, "Accessibility.getFullAXTree", object{"frameId": id}, &reply)
		if err != nil {
			return err
		}
		if b.numbers[id] == 0 {
			b.nextDoc++
			b.numbers[id] = b.nextDoc
			b.documents[b.nextDoc] = &document{session: session, frame: id, url: address + str(frame, "urlFragment")}
		}
		doc := b.numbers[id]
		if mark {
			if err := b.mark(b.documents[doc]); err != nil {
				return err
			}
		}
		nodes := []any{}
		for _, n := range reply.Nodes {
			if n.Role.Value == "InlineTextBox" {
				continue
			}
			node := trim(n)
			if n.BackendDOMNodeID != 0 {
				node["node"] = fmt.Sprintf("%d.%d", doc, n.BackendDOMNodeID)
			}
			nodes = append(nodes, node)
		}
		entry := object{"doc": doc, "nodes": nodes}
		if parent != "" {
			// The owner is in the parent's process.
			owner, err := b.pipe.call(seen[parent], "DOM.getFrameOwner", object{"frameId": id})
			if err != nil {
				return nil // The frame is gone.
			}
			entry["owner"] = fmt.Sprintf("%d.%d", b.numbers[parent], int(number(owner["backendNodeId"])))
		}
		frames = append(frames, entry)
		for _, child := range list(tree["childFrames"]) {
			if err := add(session, child, id); err != nil {
				return err
			}
		}
		return nil
	}
	for i := 0; i < len(t.sessions); i++ {
		reply, err := b.pipe.call(t.sessions[i], "Page.getFrameTree", object{})
		if err != nil && i > 0 {
			continue // The frame is gone.
		}
		if err != nil {
			return nil, err
		}
		tree, _ := reply["frameTree"].(object)
		parent := str(tree, "frame", "parentId")
		if i == 0 && !validURL(str(tree, "frame", "url")) {
			return nil, fault{code: "unsupported_page"}
		}
		if err := add(t.sessions[i], tree, parent); err != nil && i == 0 {
			return nil, err
		}
		b.settle()
	}
	return object{"frames": frames}, nil
}

func (b *isolated) locate(node string) (*document, int, error) {
	number, id, _ := strings.Cut(node, ".")
	doc, _ := strconv.Atoi(number)
	n, _ := strconv.Atoi(id)
	if b.documents[doc] == nil || n == 0 {
		return nil, 0, fault{code: "stale_ref"}
	}
	return b.documents[doc], n, nil
}

func (b *isolated) worldID(doc *document) (any, error) {
	reply, err := b.pipe.call(doc.session, "Page.createIsolatedWorld",
		object{"frameId": doc.frame, "worldName": "OpenAgent"})
	return reply["executionContextId"], err
}

func (b *isolated) run(doc *document, on object, command string, arg any, byValue bool) (object, error) {
	on["functionDeclaration"] = pageScript
	on["arguments"] = []object{{"value": command}, {"value": arg}}
	on["returnByValue"] = byValue
	reply, err := b.pipe.call(doc.session, "Runtime.callFunctionOn", on)
	if err != nil || reply["exceptionDetails"] != nil {
		return nil, errPage
	}
	result, _ := reply["result"].(object)
	if code, ok := result["value"].(string); ok {
		return nil, fault{code: code}
	}
	return result, nil
}

func (b *isolated) mark(doc *document) error {
	if doc.object == "" {
		world, err := b.worldID(doc)
		if err != nil {
			return err
		}
		reply, err := b.pipe.call(doc.session, "Runtime.evaluate",
			object{"expression": "document", "contextId": world})
		if err != nil {
			return err
		}
		doc.object = str(reply, "result", "objectId")
	}
	_, err := b.run(doc, object{"objectId": doc.object}, "mark", nil, true)
	return err
}

func (b *isolated) resolve(doc *document, node int) (string, error) {
	world, err := b.worldID(doc)
	if err != nil {
		return "", fault{code: "stale_ref"}
	}
	reply, err := b.pipe.call(doc.session, "DOM.resolveNode", object{"backendNodeId": node, "executionContextId": world})
	if err != nil {
		return "", fault{code: "stale_ref"}
	}
	return str(reply, "object", "objectId"), nil
}

// Runs a command of page.js on one control.
func (b *isolated) script(doc *document, node int, command string, arg any) (object, error) {
	id, err := b.resolve(doc, node)
	if err != nil {
		return nil, err
	}
	result, err := b.run(doc, object{"objectId": id}, command, arg, true)
	value, _ := result["value"].(object)
	return value, err
}

func (b *isolated) click(doc *document, node int, command string, args object) error {
	id, err := b.resolve(doc, node)
	if err != nil {
		return err
	}
	aim, err := b.run(doc, object{"objectId": id}, command, nil, false)
	if err != nil {
		return err
	}
	reply, err := b.pipe.call(doc.session, "DOM.getContentQuads", object{"objectId": aim["objectId"]})
	if err != nil {
		return fault{code: "hidden"}
	}
	x, y, ok := center(reply["quads"])
	if !ok {
		return fault{code: "hidden"}
	}
	button, count := "left", 1
	if args["button"] == "right" {
		button = "right"
	}
	if args["double"] == true {
		count = 2
	}
	// The frame's own session takes the frame's own coordinates. The browser
	// finds the frame under the pointer from the last drawn picture, which can
	// be older than the scroll. So press only when the pointer has arrived.
	for limit := time.Now().Add(time.Second); ; time.Sleep(20 * time.Millisecond) {
		if err := b.mouse(doc.session, object{"type": "mouseMoved", "x": x, "y": y}); err != nil {
			return err
		}
		over, err := b.script(doc, node, "over", nil)
		if err != nil {
			return err
		}
		if over["ok"] == true {
			break
		}
		if time.Now().After(limit) {
			return fault{code: "covered"}
		}
	}
	for i := 1; i <= count; i++ {
		for _, kind := range []string{"mousePressed", "mouseReleased"} {
			// A cancelled press still gets its release.
			if err = b.mouse(doc.session, object{"type": kind, "x": x, "y": y, "button": button, "clickCount": i}); err != nil && err != errCancelled {
				return err
			}
		}
	}
	return err
}

func (b *isolated) mouse(session string, params object) error {
	_, err := b.pipe.call(session, "Input.dispatchMouseEvent", params)
	if err == errPage && b.bySession(session) == nil {
		return nil // The press closed the page or the frame.
	}
	return err
}

func center(quads any) (x, y float64, ok bool) {
	all, _ := quads.([]any)
	for _, item := range all {
		q, _ := item.([]any)
		if len(q) != 8 {
			continue
		}
		width := math.Hypot(number(q[2])-number(q[0]), number(q[3])-number(q[1]))
		height := math.Hypot(number(q[6])-number(q[0]), number(q[7])-number(q[1]))
		if width > 1 && height > 1 {
			for i := 0; i < 8; i += 2 {
				x += number(q[i]) / 4
				y += number(q[i+1]) / 4
			}
			return x, y, true
		}
	}
	return 0, 0, false
}

func (b *isolated) typeText(doc *document, node int, text string) (object, error) {
	result, err := b.script(doc, node, "type", text)
	if err != nil || result["ok"] == true {
		return object{}, err
	}
	// Select what is there, then replace it as an input method would.
	selectAll := object{"type": "rawKeyDown", "commands": []string{"selectAll"}}
	if _, err := b.pipe.call(doc.session, "Input.dispatchKeyEvent", selectAll); err != nil {
		return nil, err
	}
	if text == "" {
		return object{}, b.press(doc.session, "Backspace", 0)
	}
	_, err = b.pipe.call(doc.session, "Input.insertText", object{"text": text})
	return object{}, err
}

// The only keys an agent can press. None has a browser shortcut without a
// modifier, and Shift is the only modifier.
var keys = map[string]struct {
	code int
	text string
}{
	"Enter": {13, "\r"}, "Tab": {9, ""}, "Escape": {27, ""}, "Backspace": {8, ""}, "Delete": {46, ""},
	"ArrowLeft": {37, ""}, "ArrowUp": {38, ""}, "ArrowRight": {39, ""}, "ArrowDown": {40, ""},
	"Home": {36, ""}, "End": {35, ""}, "PageUp": {33, ""}, "PageDown": {34, ""}, "Space": {32, " "},
}

func (b *isolated) key(t *tab, name string) error {
	modifiers := 0
	if bare, ok := strings.CutPrefix(name, "Shift+"); ok {
		name, modifiers = bare, 8
	}
	if _, ok := keys[name]; !ok {
		return fault{code: "invalid_arguments", detail: "Allowed keys: Enter, Tab, Escape, Backspace, Delete, Space, the arrows, Home, End, PageUp, PageDown, each with Shift+ if needed."}
	}
	// The page's session finds the focused frame.
	return b.press(t.session, name, modifiers)
}

func (b *isolated) press(session, name string, modifiers int) error {
	key := keys[name]
	code, value := name, name
	if name == "Space" {
		value = " "
	}
	down := object{"type": "rawKeyDown", "key": value, "code": code, "windowsVirtualKeyCode": key.code, "modifiers": modifiers}
	if key.text != "" {
		down["type"], down["text"] = "keyDown", key.text
	}
	if _, err := b.pipe.call(session, "Input.dispatchKeyEvent", down); err != nil && err != errCancelled {
		return err
	}
	_, err := b.pipe.call(session, "Input.dispatchKeyEvent", object{"type": "keyUp", "key": value,
		"code": code, "windowsVirtualKeyCode": key.code, "modifiers": modifiers})
	if err == errPage && b.bySession(session) == nil {
		return nil
	}
	return err
}

func (b *isolated) scroll(t *tab, args object) (object, error) {
	if str(args, "to") == "" {
		doc, node, err := b.locate(str(args, "node"))
		if err != nil {
			return nil, err
		}
		_, err = b.script(doc, node, "show", nil)
		return object{}, err
	}
	reply, err := b.pipe.call(t.session, "Page.getLayoutMetrics", object{})
	if err != nil {
		return nil, err
	}
	view, _ := reply["cssLayoutViewport"].(object)
	width, height := number(view["clientWidth"]), number(view["clientHeight"])
	dx, dy := 0.0, 0.0
	switch str(args, "to") {
	case "down":
		dy = height * 0.9
	case "up":
		dy = -height * 0.9
	case "right":
		dx = width * 0.9
	case "left":
		dx = -width * 0.9
	case "top":
		dy = -1e6
	case "bottom":
		dy = 1e6
	default:
		return nil, fault{code: "invalid_arguments"}
	}
	session, x, y := t.session, width/2, height/2
	if str(args, "node") != "" {
		// Turn the wheel over this control, to scroll the list that holds it.
		doc, node, err := b.locate(str(args, "node"))
		if err != nil {
			return nil, err
		}
		reply, err := b.pipe.call(doc.session, "DOM.getContentQuads", object{"backendNodeId": node})
		ok := false
		if err == nil {
			x, y, ok = center(reply["quads"])
		}
		if !ok {
			return nil, fault{code: "hidden"}
		}
		session = doc.session
	}
	return object{}, b.mouse(session, object{"type": "mouseWheel", "x": x, "y": y, "deltaX": dx, "deltaY": dy})
}

func (b *isolated) shot(t *tab) (object, error) {
	reply, err := b.pipe.call(t.session, "Page.getLayoutMetrics", object{})
	if err != nil {
		return nil, err
	}
	view, _ := reply["cssVisualViewport"].(object)
	width := number(view["clientWidth"])
	clip := object{"x": view["pageX"], "y": view["pageY"], "width": view["clientWidth"],
		"height": view["clientHeight"], "scale": math.Min(1, 1024/width)}
	reply, err = b.pipe.call(t.session, "Page.captureScreenshot",
		object{"format": "jpeg", "quality": 70, "clip": clip})
	if err != nil {
		return nil, err
	}
	return object{"image": reply["data"]}, nil
}

func (b *isolated) save(doc *document, node int) (object, error) {
	b.download, b.percent = nil, nil
	if err := b.downloads("allow"); err != nil {
		return nil, err
	}
	defer b.downloads("deny")
	if err := b.click(doc, node, "download", object{}); err != nil {
		return nil, err
	}
	b.pipe.wait(5*time.Second, func(*message) bool { return b.download != nil })
	if b.download == nil {
		return nil, fault{code: "download_failed"}
	}
	b.pipe.wait(60*time.Second, func(*message) bool {
		return b.percent != nil && str(b.percent, "state") != "inProgress"
	})
	if str(b.percent, "state") != "completed" {
		b.pipe.call("", "Browser.cancelDownload", object{"browserContextId": b.context, "guid": b.download["guid"]})
		return nil, fault{code: "download_failed"}
	}
	path := str(b.percent, "filePath")
	return object{"file": filepath.Base(path), "path": path, "bytes": b.percent["receivedBytes"]}, nil
}

func (b *isolated) upload(doc *document, node int) (object, error) {
	id, err := b.resolve(doc, node)
	if err != nil {
		return nil, err
	}
	if _, err := b.run(doc, object{"objectId": id}, "upload", nil, false); err != nil {
		return nil, err
	}
	if len(b.files) == 0 {
		return nil, fault{code: "no_files"}
	}
	if _, err := b.pipe.call(doc.session, "DOM.setFileInputFiles", object{"objectId": id, "files": b.files}); err != nil {
		// A field for one file takes the first.
		if _, err = b.pipe.call(doc.session, "DOM.setFileInputFiles", object{"objectId": id, "files": b.files[:1]}); err != nil {
			return nil, err
		}
	}
	return b.script(doc, node, "files", nil)
}

func (b *isolated) pageTools(t *tab) (object, error) {
	tools := []any{}
	for _, tool := range t.tools {
		origin := ""
		reply, err := b.pipe.call(str(tool, "session"), "Page.getFrameTree", object{})
		if err == nil {
			origin = frameOrigin(reply["frameTree"], str(tool, "frameId"))
		}
		if origin == "" {
			continue // The frame is gone.
		}
		tools = append(tools, object{"tool": tool["toolId"], "name": tool["name"], "origin": origin,
			"description": tool["description"], "input": tool["inputSchema"], "annotations": tool["annotations"]})
	}
	return object{"tools": tools}, nil
}

func frameOrigin(tree any, id string) string {
	node, _ := tree.(object)
	if str(node, "frame", "id") == id {
		return str(node, "frame", "securityOrigin")
	}
	for _, child := range list(node["childFrames"]) {
		if origin := frameOrigin(child, id); origin != "" {
			return origin
		}
	}
	return ""
}

func (b *isolated) callPageTool(t *tab, id string, input any) (object, error) {
	tool := t.tools[id]
	if tool == nil {
		return nil, fault{code: "no_page_tool"}
	}
	if input == nil {
		input = object{}
	}
	started, err := b.pipe.call(str(tool, "session"), "WebMCP.invokeTool",
		object{"frameId": tool["frameId"], "toolId": id, "input": input})
	if err != nil {
		return nil, fault{code: "no_page_tool"}
	}
	invocation := str(started, "invocationId")
	err = b.pipe.wait(30*time.Second, func(*message) bool { return b.replies[invocation] != nil })
	reply := b.replies[invocation]
	delete(b.replies, invocation)
	if err != nil {
		b.pipe.call(str(tool, "session"), "WebMCP.cancelInvocation", object{"invocationId": invocation})
		return nil, err
	}
	if str(reply, "status") != "Completed" {
		return nil, fault{code: "page_tool_failed"}
	}
	return object{"output": reply["output"]}, nil
}

func existingFiles(paths []string) ([]string, error) {
	var files []string
	for _, path := range paths {
		full, err := filepath.Abs(path)
		if err == nil {
			_, err = os.Stat(full)
		}
		if err != nil {
			return nil, fault{code: "invalid_arguments"}
		}
		files = append(files, full)
	}
	return files, nil
}
