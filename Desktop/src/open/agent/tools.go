package main

import (
	"crypto/sha256"
	"fmt"
	"maps"
	"net/url"
	"regexp"
	"slices"
	"sort"
	"strconv"
	"strings"
	"time"
	"unicode"
	"unicode/utf16"
	"unicode/utf8"
)

const (
	chunk    = 4000 // UTF-16 units of page text in one reply of the command line.
	perReply = 80   // Controls in one reply of the command line.
	partSize = 5000 // Characters of a page in one reply to a model.
	pageSize = 6000 // A page up to this size comes whole. A longer one starts with
	headSize = 3000 // less, because the agent will look for something in it.
	findSize = 3000 // Characters of found lines in one reply.
	longLine = 1000 // A longer line is cut into several.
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
	held    map[string]bool   // Tabs with something in the three maps above.
	menus   map[[32]byte]bool // Folded parts that the agent saw, without their text.
	site    []string          // Every page tool that was listed. "p1" is the first.
	job     job               // The running call.
	no      string            // The person's No that came during this call.
}

// What the agent saw last in one tab.
type view struct {
	page  *outline        // The page that the next changes are compared with.
	now   *outline        // The last look, for controls by name.
	read  string          // The page, if the agent read its start and saw all changes since.
	known map[string]bool // Every line of this document so far.
}

func newAgent(start func() (backend, error)) *agent {
	return &agent{start: start, refs: map[string]control{}, nodes: map[string]string{},
		views: map[string]*view{}, held: map[string]bool{}, menus: map[[32]byte]bool{}, job: noJob}
}

func (a *agent) close() error {
	if a.backend == nil {
		return nil
	}
	return a.backend.close()
}

func (a *agent) do(command string, args object) (object, error) {
	if a.job.Err() != nil {
		return nil, errCancelled
	}
	if a.backend == nil {
		var err error
		if a.backend, err = a.start(); err != nil {
			return nil, err
		}
	}
	result, err := a.backend.do(a.job, command, args)
	if err == nil && command == "tabs" {
		for tab := range a.held {
			if pick(result, tab) == nil {
				a.forget(tab)
			}
		}
	}
	f, _ := err.(fault)
	switch f.code {
	case "no_tab":
		a.forget(str(args, "tab"))
	case "refused", "no_answer", "asked_too_often":
		a.no = f.code
	}
	if f.code == "stopped" || f.code == "browser_unavailable" {
		// The next call starts again, with no tab and no reference.
		a.backend.close()
		a.backend, a.tab, a.site = nil, "", nil
		clear(a.refs)
		clear(a.nodes)
		clear(a.views)
		clear(a.held)
		clear(a.menus)
	}
	if a.job.Err() != nil {
		return nil, errCancelled
	}
	return result, err
}

// Keeps nothing of a tab that closed.
func (a *agent) forget(tab string) {
	delete(a.held, tab)
	delete(a.views, tab)
	maps.DeleteFunc(a.refs, func(_ string, c control) bool { return c.tab == tab })
	maps.DeleteFunc(a.nodes, func(key, _ string) bool { return strings.HasPrefix(key, tab+"/") })
	if a.tab == tab {
		a.tab = ""
	}
}

// Nobody read the last result, so the next one comes whole.
func (a *agent) unseen() {
	clear(a.views)
	clear(a.menus)
}

// Runs one tool. Every argument was checked against the schema in mcp.go. The
// text is for a model. A picture is the only other result.
func (a *agent) run(tool string, args object) (text, picture string, err error) {
	// The browser says it only once, to any request. No step can swallow it.
	a.no = ""
	defer func() {
		if f, _ := err.(fault); a.no != "" && f.code != a.no {
			text, picture, err = "", "", fault{code: a.no, page: text + f.page}
		}
	}()
	if c, ok := a.backend.(*connected); ok {
		done, err := c.resume(a.job)
		f, _ := err.(fault)
		if err != nil && f.code != "refused" && f.code != "no_answer" {
			return "", "", err
		}
		if done && err == nil && !slices.Contains([]string{"read", "tabs", "wait", "screenshot", "cookies"}, tool) {
			f.code = "allowed_now" // This call can be the same step again.
		}
		if f.code != "" {
			if a.tab != "" {
				f.page, _ = a.after(a.tab, func() (object, error) { return nil, nil })
			}
			return "", "", f
		}
	}
	tab := str(args, "tab")
	if tab == "" {
		tab = a.tab
	}
	if tab == "" && tool != "tabs" && tool != "open" {
		return "", "", fault{code: "open_first"}
	}
	switch tool {
	case "tabs":
		text, err = a.tabs(str(args, "close"))
	case "open":
		text, err = a.open(tab, args)
	case "read":
		text, err = a.read(tab, args)
	case "wait":
		text, err = a.wait(tab, args)
	case "screenshot":
		var result object
		result, err = a.do("shot", object{"tab": tab})
		picture = str(result, "image")
	case "cookies":
		var result object
		result, err = a.do("cookies", object{"tab": tab})
		for _, c := range list(result["cookies"]) {
			text += str(c, "name") + "=" + str(c, "value") + "\n"
		}
	case "site":
		text, err = a.pageTool(tab, args)
	case "click":
		text, err = a.click(tab, args)
	case "fill":
		text, err = a.fill(tab, args)
	case "press":
		text, err = a.act(tab, "key", object{"tab": tab, "key": args["key"]})
	case "scroll":
		target, to := object{"tab": tab, "to": str(args, "to")}, str(args, "to")
		if ref := str(args, "ref"); ref != "" {
			var c control
			if c, err = a.find(tab, ref); err != nil {
				break
			}
			tab = c.tab
			target["tab"], target["node"] = c.tab, c.node
		} else if to == "" {
			err = fault{code: "invalid_arguments", detail: "Give a ref, a direction, or both."}
			break
		}
		text, err = a.act(tab, "scroll", target)
	case "upload":
		var c control
		if c, err = a.find(tab, str(args, "ref")); err == nil {
			var result object
			if result, err = a.do("upload", object{"tab": c.tab, "node": c.node}); err == nil {
				text = fmt.Sprintf("The field has: %v", result["files"])
			}
		}
	default:
		err = fault{code: "invalid_arguments"}
	}
	if text = strings.TrimSpace(text); text == "" {
		text = "ok"
	}
	return text, picture, err
}

func (a *agent) tabs(gone string) (string, error) {
	if gone != "" {
		if _, err := a.do("close", object{"tab": gone}); err != nil {
			return "", err
		}
		a.forget(gone)
	}
	result, err := a.do("tabs", object{})
	if err != nil {
		return "", err
	}
	var out []string
	for _, t := range list(result["tabs"]) {
		line := str(t, "tab") + " " + place(t)
		if space := str(t, "space"); space != "" {
			line += fmt.Sprintf(" in Space %q", clip(space, 40))
		}
		out = append(out, line)
	}
	if len(out) == 0 {
		return "No tabs. Use open.", nil
	}
	return strings.Join(out, "\n"), nil
}

func (a *agent) pageTool(tab string, args object) (string, error) {
	if str(args, "tool") == "" {
		result, err := a.do("site", object{"tab": tab})
		if err != nil {
			return "", err
		}
		all := list(result["tools"])
		if len(all) == 0 {
			return "This page offers no tools.", nil
		}
		sort.Slice(all, func(i, j int) bool { return str(all[i], "name") < str(all[j], "name") })
		var out []string
		for _, t := range all {
			a.site = append(a.site, str(t, "tool"))
			claims := ""
			if hints, _ := t["annotations"].(object); hints != nil {
				if hints["readOnly"] == true {
					claims += ", says it only reads"
				}
				if hints["consequential"] == true {
					claims += ", says it has real effects"
				}
			}
			out = append(out, fmt.Sprintf("p%d from %s%s: %s %q\n  input %s", len(a.site), str(t, "origin"), claims,
				clip(str(t, "name"), 60), clip(str(t, "description"), 300), clip(encode(t["input"]), 1000)))
		}
		return strings.Join(out, "\n"), nil
	}
	// The browser's identifier names one registration, so a page cannot put
	// another tool in its place.
	n, _ := strconv.Atoi(strings.TrimPrefix(str(args, "tool"), "p"))
	if n < 1 || n > len(a.site) {
		return "", fault{code: "no_page_tool"}
	}
	result, err := a.do("call", object{"tab": tab, "tool": a.site[n-1], "input": args["input"]})
	if err != nil {
		return "", err
	}
	return clip(fmt.Sprint(result["output"]), chunk), nil
}

// Goes to an address or through the history. Returns the tab's state.
func (a *agent) visit(tab string, args object) (object, error) {
	command, params := "open", object{"tab": tab, "url": args["url"]}
	if to := str(args, "url"); to == "back" || to == "forward" || to == "reload" {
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
	if err == nil {
		a.tab = str(state, "tab")
	}
	return state, err
}

func (a *agent) open(tab string, args object) (string, error) {
	if url := str(args, "url"); url != "" && args["new"] != true && a.views[tab] != nil {
		tabs, err := a.do("tabs", object{})
		if err != nil {
			return "", err
		}
		if here := str(pick(tabs, tab), "url") == url; here {
			// Loading it again would lose what the agent did on it.
			text, err := a.read(tab, object{})
			return "[This page is open already. It was not loaded again. For that open reload.]\n" + text, err
		}
	}
	state, err := a.visit(tab, args)
	if f, _ := err.(fault); f.code == "no_tab" && str(args, "tab") == "" {
		state, err = a.visit("", args) // The tab of the last step is closed.
	}
	if err != nil {
		return "", err
	}
	late := state["loading"] == true
	o, err := a.settle(a.tab, nil)
	if err != nil {
		return "", err
	}
	if now, err := a.do("tabs", object{}); err == nil && pick(now, a.tab) != nil {
		state = pick(now, a.tab) // A redirect or a late title.
	}
	head := place(state)
	if tabs, _ := a.do("tabs", object{}); len(list(tabs["tabs"])) > 1 {
		head = a.tab + " " + head
	}
	if late && state["loading"] == true {
		head += "\n" + stillLoading
	}
	return a.arrive(o, head), nil
}

// The first look at a document.
func (a *agent) arrive(o *outline, head string) string {
	text, _ := a.part(o, 0)
	a.saw(o, text, true)
	a.views[o.tab].read = o.text()
	return head + "\n" + text
}

func pick(tabs object, id string) object {
	for _, t := range list(tabs["tabs"]) {
		if str(t, "tab") == id {
			return t
		}
	}
	return nil
}

const stillLoading = "[Still loading.]"

// The query and fragment can hold private data, so they stay out.
func place(state object) string {
	where := str(state, "url")
	if where == "" {
		where = "no page yet"
	} else if u, err := url.Parse(where); err == nil {
		if where = u.Scheme + "://" + u.Host + u.Path; u.Scheme != "http" && u.Scheme != "https" {
			where = u.Scheme + ":"
		}
	}
	return fmt.Sprintf("%s %q", where, clip(unlike(str(state, "title")), 80))
}

func origin(address string) string {
	u, err := url.Parse(address)
	if err != nil {
		return ""
	}
	return u.Scheme + "://" + u.Host
}

// --- Looking ---

// Takes the page as it is now. The agent has not seen it before saw().
func (a *agent) look(tab string) (*outline, error) {
	tree, err := a.do("tree", object{"tab": tab, "mark": true})
	if err != nil {
		return nil, err
	}
	return a.outline(tab, tree), nil
}

func (a *agent) outline(tab string, tree object) *outline {
	a.held[tab] = true
	o := makeOutline(tab, tree, func(c control) string {
		key := tab + "/" + c.node + " " + c.target // Another address makes another link.
		ref := a.nodes[key]
		if ref == "" {
			a.next++
			ref = fmt.Sprintf("@%d", a.next)
			a.nodes[key] = ref
		}
		return ref
	})
	// A dialog can hide the page for a while, so a reference lives as long as
	// its document.
	live := map[string]bool{}
	for _, f := range list(tree["frames"]) {
		live[tab+"/"+fmt.Sprint(f["doc"])] = true
	}
	for key, ref := range a.nodes {
		if doc, _, _ := strings.Cut(key, "."); strings.HasPrefix(doc, tab+"/") && !live[doc] {
			delete(a.nodes, key)
			delete(a.refs, ref)
		}
	}
	if v := a.views[tab]; v != nil && v.now != nil && v.now.doc == o.doc {
		if names := o.inherit(v.now); len(names) > 0 {
			heirs := map[string]bool{}
			for _, ref := range names {
				heirs[ref] = true
			}
			for key, ref := range a.nodes {
				if heirs[ref] {
					delete(a.nodes, key) // The node that is gone.
				} else if names[ref] != "" {
					a.nodes[key] = names[ref]
				}
			}
		}
	}
	return o
}

// Remembers what the agent got to see. A control that changed out of sight
// keeps its old identity, so that an action on it fails. `all` says that the
// text tells everything that changed, and not only what the agent looked for.
func (a *agent) saw(o *outline, text string, all bool) {
	v := a.views[o.tab]
	if v == nil || v.page == nil || v.page.doc != o.doc {
		v = &view{known: map[string]bool{}}
		a.views[o.tab] = v
	}
	if v.now = o; v.page == nil || all {
		v.page = o
		for _, l := range o.lines {
			v.known[l.text] = true
		}
	}
	for _, c := range o.controls {
		old, ok := a.refs[c.ref]
		if !ok || old.identity == c.identity || mentions(text, c.ref) {
			a.refs[c.ref] = c
		}
	}
}

var refPattern = regexp.MustCompile(`@\d+`)

func mentions(text, ref string) bool {
	for from := 0; ; {
		i := strings.Index(text[from:], ref)
		if i < 0 {
			return false
		}
		from += i + len(ref)
		if from == len(text) || text[from] < '0' || text[from] > '9' {
			return true
		}
	}
}

// Waits until the page rests: after an action until something changed and then
// stays the same, but not for long.
func (a *agent) settle(tab string, last *outline) (*outline, error) {
	var before *outline
	started := time.Now()
	for rest := started; ; time.Sleep(50 * time.Millisecond) {
		o, err := a.look(tab)
		if a.asked() {
			// The page goes on only now.
			before, started = nil, time.Now()
		}
		spent := time.Since(started)
		if err == errPage && spent < 3*time.Second {
			continue // The page is changing right now.
		}
		if err != nil || spent > 3*time.Second {
			return o, err
		}
		if before == nil || before.text() != o.text() {
			before, rest = o, time.Now()
		}
		if o.loading(last) {
			continue
		}
		if last != nil && spent > 1500*time.Millisecond {
			return o, nil // A page that never rests.
		}
		quiet := 400 * time.Millisecond // Most answers of a server need less.
		if last == nil || last.doc != o.doc {
			quiet = 0
		} else if last.text() == o.text() {
			quiet = 600 * time.Millisecond
		}
		if time.Since(rest) >= quiet {
			return o, nil
		}
	}
}

// Did the person get a question since the last call of this function?
func (a *agent) asked() bool {
	c, ok := a.backend.(*connected)
	if !ok || !c.asked {
		return false
	}
	c.asked = false
	return true
}

// Does the page say that more is coming? A short new text such as "Loading…"
// says so in every language.
func (o *outline) loading(last *outline) bool {
	if last != nil && last.doc != o.doc {
		last = nil
	}
	if last != nil && o.busy > last.busy {
		return true
	}
	old := map[string]bool{}
	if last != nil {
		for _, l := range last.lines {
			old[l.text] = true
		}
	} else if len(o.visible()) > 15 {
		return false
	}
	fresh, signs := 0, 0
	for _, l := range o.visible() {
		if old[l.text] {
			continue
		}
		fresh++
		if len([]rune(l.text)) < 40 && (strings.HasSuffix(l.text, "…") || strings.HasSuffix(l.text, "...")) {
			signs++
		}
	}
	return signs > 0 && (last == nil || fresh <= 3) // Teasers end in "…" too.
}

func (o *outline) visible() []*line {
	var out []*line
	for _, l := range o.lines {
		if l.fold == "" {
			out = append(out, l)
		}
	}
	return out
}

func (a *agent) read(tab string, args object) (string, error) {
	after := int(number(args["after"]))
	o, err := a.look(tab)
	if err != nil {
		return "", err
	}
	a.tab = tab
	text := ""
	if ref := str(args, "ref"); ref != "" {
		c, err := a.find(tab, ref)
		if err != nil {
			return "", err
		}
		if !c.fold && len(c.options) == 0 {
			result, err := a.do("value", object{"tab": c.tab, "node": c.node})
			return str(result, "text"), err
		}
		var inside []*line
		for _, l := range o.lines {
			if l.fold == c.ref {
				inside = append(inside, l)
			}
		}
		for _, option := range c.options {
			inside = append(inside, &line{text: option})
		}
		text, err = cut(inside, after)
		if err != nil {
			return "", err
		}
	} else if find := str(args, "find"); find != "" {
		text = o.search(find, after)
	} else if v := a.views[tab]; args["after"] == nil && v != nil && v.read == o.text() {
		return "[Nothing changed since the last result. To get the whole text again use after: 0.]", nil
	} else if text, err = a.part(o, after); err != nil {
		return "", err
	} else if after == 0 {
		a.saw(o, text, true)
		a.views[tab].read = o.text()
		return text, nil
	}
	a.saw(o, text, false)
	return text, nil
}

// One part of the page. A menu that the agent saw before is only named.
func (a *agent) part(o *outline, after int) (string, error) {
	lines := o.visible()
	for i, l := range lines {
		if at := strings.LastIndex(l.text, "]("); l.summary {
			names, ref := l.text[:at], l.text[at:]
			menu := sha256.Sum256([]byte(names))
			if title, _, _ := strings.Cut(names, ": "); a.menus[menu] {
				lines[i] = &line{text: title + ", as before" + ref}
			}
			a.menus[menu] = true
		}
	}
	return cut(lines, after)
}

// Takes as many lines as fit, and says what is missing. `after` counts lines.
func cut(lines []*line, after int) (string, error) {
	lines = wrap(lines)
	if after > len(lines) {
		return "", fault{code: "invalid_offset"}
	}
	var out, heads []string
	size, end := 0, after
	if end > 0 && end < len(lines) && lines[end].header != nil {
		out = append(out, lines[end].header.text)
	}
	limit := partSize
	if after == 0 {
		limit = pageSize
		if total := 0; slices.ContainsFunc(lines, func(l *line) bool {
			total += len([]rune(l.text)) + 1
			return total > pageSize
		}) {
			limit = headSize
		}
	}
	for ; end < len(lines); end++ {
		if size += len([]rune(lines[end].text)) + 1; size > limit && end > after {
			break
		}
		out = append(out, lines[end].text)
	}
	if end == len(lines) {
		return strings.Join(out, "\n"), nil
	}
	note := fmt.Sprintf("[Lines %d-%d of %d. Next: after=%d. Or use find.", after+1, end, len(lines), end)
	for i, l := range lines[end:] {
		if strings.HasPrefix(l.text, "#") {
			heads = append(heads, fmt.Sprintf("%s (%d)", clip(strings.TrimLeft(l.text, "# "), 50), end+i))
		}
	}
	if len(heads) > 0 {
		note += " Headings below: " + strings.Join(heads[:min(12, len(heads))], ", ")
		if len(heads) > 12 {
			note += fmt.Sprintf(", … %d more", len(heads)-12)
		}
	}
	return strings.Join(append(out, note+"]"), "\n"), nil
}

// Cuts very long lines into several.
func wrap(lines []*line) []*line {
	var out []*line
	for _, l := range lines {
		for rest := []rune(l.text); len(rest) > 0; {
			end := len(rest)
			if end > longLine {
				for end = longLine; end > longLine/2 && rest[end] != ' '; end-- {
				}
				if end == longLine/2 {
					end = longLine
				}
				// Not inside a control.
				if at := strings.LastIndex(string(rest[:end]), " ["); at > 0 && strings.Contains(string(rest[end:]), "](@") {
					end = len([]rune(string(rest[:end])[:at]))
				}
			}
			piece := *l
			piece.text, rest = strings.TrimSpace(string(rest[:end])), rest[end:]
			out = append(out, &piece)
		}
	}
	return out
}

// Finds the lines that have all words, with the heading and the table header
// above them.
func (o *outline) search(query string, after int) string {
	phrase := strings.Join(strings.Fields(strings.ToLower(query)), " ")
	words := strings.Fields(phrase)
	type hit struct {
		line  *line
		text  string
		score int // Words found. More for the phrase as it stands.
	}
	var hits []hit
	best := 0
	consider := func(l *line, from, text string) {
		lower, n := strings.ToLower(from), 0
		for _, w := range words {
			if strings.Contains(lower, w) {
				n++
			}
		}
		if n == len(words) && whole(lower, phrase) {
			n++
		}
		if n > 0 {
			hits, best = append(hits, hit{l, text, n}), max(best, n)
		}
	}
	for _, l := range o.lines {
		if l.summary {
			continue
		}
		if len(l.items) > 3 {
			for _, item := range l.items {
				consider(l, item, item)
			}
		} else {
			consider(l, l.text, l.text)
		}
	}
	// The options that the line of a long list does not show.
	for _, c := range o.controls {
		if len(c.options) <= optionLimit {
			continue
		}
		i := slices.IndexFunc(o.lines, func(l *line) bool { return !l.summary && strings.Contains(l.text, "]("+c.ref+")") })
		for _, option := range c.options[optionLimit:] {
			if i >= 0 {
				consider(o.lines[i], option, fmt.Sprintf("%q is an option of [%s %q](%s)", option, c.role, c.name, c.ref))
			}
		}
	}
	if best*2 < len(words) || best == 0 {
		return fmt.Sprintf("Nothing here has %q. Try fewer words, or read without find.", clip(query, 80))
	}
	// The phrase first, then the lines that only have its words.
	least := min(best, len(words))
	hits = slices.DeleteFunc(hits, func(h hit) bool { return h.score < least })
	slices.SortStableFunc(hits, func(a, b hit) int { return b.score - a.score })
	exact := 0
	for exact < len(hits) && hits[exact].score == best {
		exact++
	}
	if after >= len(hits) {
		return "No more matches."
	}
	end := len(hits)
	if after < exact {
		end = exact
	}
	out := []string{fmt.Sprintf("[Matches: %d]", exact)}
	if best < len(words) {
		out[0] = fmt.Sprintf("[No line has all the words. Lines with %d of %d: %d]", best, len(words), exact)
	}
	shown := map[*line]bool{}
	size, last := 0, -1
	show := func(l *line, text string) {
		i := slices.Index(o.lines, l)
		if last >= 0 && i != last && i != last+1 && l.header == nil && len(l.items) == 0 && !strings.Contains(l.text, " | ") {
			out = append(out, "…")
		}
		shown[l] = true
		size += len([]rune(text)) + 1
		out, last = append(out, text), i
	}
	n := after
	for ; n < end && size <= findSize; n++ {
		l := hits[n].line
		if shown[l] && hits[n].text == l.text {
			continue
		}
		for _, above := range []*line{l.heading, l.header} {
			if above != nil && !shown[above] {
				show(above, above.text)
			}
		}
		show(l, hits[n].text)
		// A short line needs the lines after it to make sense.
		if l.header != nil || hits[n].text != l.text || strings.HasPrefix(l.text, "- ") || strings.Contains(l.text, " | ") {
			continue
		}
		near := len([]rune(l.text))
		for _, next := range o.lines[slices.Index(o.lines, l)+1:] {
			if near += len([]rune(next.text)); near > 600 || shown[next] || next.fold != l.fold || next.summary || strings.HasPrefix(next.text, "#") {
				break
			}
			if show(next, next.text); near >= 200 {
				break
			}
		}
	}
	if n < end {
		out = append(out, fmt.Sprintf("[%d more matches: after=%d]", end-n, n))
	} else if end < len(hits) {
		out = append(out, fmt.Sprintf("[%d lines have the words, but apart or inside others: after=%d]", len(hits)-end, end))
	}
	return strings.Join(out, "\n")
}

// Is the phrase there, and not inside a longer word or number?
func whole(text, phrase string) bool {
	letter := func(r rune) bool { return unicode.IsLetter(r) || unicode.IsNumber(r) }
	for from := 0; ; {
		i := strings.Index(text[from:], phrase)
		if i < 0 {
			return false
		}
		start := from + i
		before, _ := utf8.DecodeLastRuneInString(text[:start])
		next, _ := utf8.DecodeRuneInString(text[start+len(phrase):])
		if !letter(before) && !letter(next) {
			return true
		}
		from = start + len(phrase)
	}
}

// --- Acting ---

// Finds a control by its reference, or by its name if only one control that
// the agent saw has it. Then compares it with what the agent saw.
func (a *agent) find(tab, ref string) (control, error) {
	c, ok := a.refs[ref]
	if !ok && !strings.HasPrefix(ref, "@") && a.views[tab] != nil {
		var same []control
		name := strings.Join(strings.Fields(ref), " ")
		for _, c := range a.views[tab].now.controls {
			if c.name == name && !c.fold {
				same = append(same, c)
			}
		}
		if len(same) != 1 {
			f := fault{code: "no_control", page: a.views[tab].now.search(name, 0)}
			if len(same) > 1 {
				f.code, f.detail = "several_controls", fmt.Sprintf("%d controls have this name.", len(same))
			}
			return c, f
		}
		c, ok = a.refs[same[0].ref]
	}
	if !ok {
		return c, fault{code: "stale_ref"}
	}
	return c, a.check(c)
}

func (a *agent) check(c control) error {
	now, err := a.do("node", object{"tab": c.tab, "node": c.node})
	if err == nil && (now["ignored"] == true || identity(unlikeRefs(now)) != c.identity) {
		err = fault{code: "stale_ref"}
	}
	return err
}

func (a *agent) act(tab, command string, params object) (string, error) {
	return a.after(tab, func() (object, error) { return a.do(command, params) })
}

// Acts, waits until the page rests, and tells what changed.
func (a *agent) after(tab string, action func() (object, error)) (string, error) {
	before, err := a.do("tabs", object{})
	if err != nil {
		return "", err
	}
	result, failed := action()
	if f, ok := failed.(fault); ok && !slices.Contains([]string{"stale_ref", "covered", "hidden", "disabled", "wrong_control", "no_option"}, f.code) {
		return "", failed
	}
	after, err := a.loaded(tab)
	if err != nil {
		return "", err
	}
	var out []string
	if str(result, "file") != "" {
		out = append(out, fmt.Sprintf("Saved %s, %d bytes, %s", str(result, "file"), int(number(result["bytes"])), str(result, "path")))
	}
	asked := func(o object) {
		dialogs, _ := o["dialogs"].([]string)
		for _, d := range dialogs {
			out = append(out, fmt.Sprintf("The page asked %q. Answered OK.", d))
		}
	}
	asked(before)
	asked(result)
	asked(after)
	opened := func(tabs object) {
		for _, t := range list(tabs["tabs"]) {
			if id := str(t, "tab"); pick(before, id) == nil {
				out = append(out, fmt.Sprintf("[Opened tab %s: %s. To see it, read with tab.]", id, place(t)))
			}
		}
	}
	now := pick(after, tab)
	if now == nil {
		if failed != nil {
			return "", failed
		}
		opened(after)
		return strings.Join(append(out, "["+tab+" closed]"), "\n"), nil
	}
	if now["loading"] == true {
		out = append(out, stillLoading)
	}
	v := a.views[tab]
	if v == nil {
		v = &view{}
	}
	if now["loading"] == true {
		// No page can be read while the next one is on its way.
		a.job.end = time.Now().Add(2 * time.Second)
	}
	o, err := a.settle(tab, v.page)
	a.job.end = time.Time{}
	if err == errTimeout && now["loading"] == true && failed == nil {
		return strings.Join(out, "\n"), nil
	}
	if err != nil {
		if failed != nil {
			err = failed
		}
		return strings.Join(out, "\n"), err
	}
	if slices.ContainsFunc(list(after["tabs"]), func(t object) bool { return pick(before, str(t, "tab")) == nil }) {
		// The address of a new tab can come a moment later.
		if later, err := a.do("tabs", object{}); err == nil {
			after = later
			asked(after)
		}
		opened(after)
	}
	if v.page == nil || v.page.doc != o.doc {
		text := a.arrive(o, "now "+place(now))
		if failed != nil {
			return "", fault{code: failed.(fault).code, detail: failed.(fault).detail, page: text}
		}
		return strings.Join(append(out, text), "\n"), nil
	}
	text := a.changes(o)
	a.saw(o, text, true)
	if failed != nil {
		f := failed.(fault)
		f.page = text
		return "", f
	}
	return strings.Join(append(out, text), "\n"), nil
}

// Waits until the page is loaded. Returns the tabs.
func (a *agent) loaded(tab string) (object, error) {
	time.Sleep(40 * time.Millisecond)
	for limit := time.Now().Add(10 * time.Second); ; time.Sleep(40 * time.Millisecond) {
		tabs, err := a.do("tabs", object{})
		if err != nil {
			return nil, err
		}
		if now := pick(tabs, tab); now == nil || now["loading"] != true || time.Now().After(limit) {
			return tabs, nil
		}
	}
}

func (a *agent) tabOf(ref, tab string) string {
	if c, ok := a.refs[ref]; ok {
		return c.tab
	}
	return tab
}

func (a *agent) click(tab string, args object) (string, error) {
	tab = a.tabOf(str(args, "ref"), tab)
	return a.after(tab, func() (object, error) {
		c, err := a.find(tab, str(args, "ref"))
		if err != nil {
			return nil, err
		}
		target := object{"tab": c.tab, "node": c.node}
		switch str(args, "how") {
		case "save":
			return a.do("download", target)
		case "right":
			target["button"] = "right"
		case "double":
			target["double"] = true
		}
		return a.do("click", target)
	})
}

// Fills fields in their order, then submits if asked.
func (a *agent) fill(tab string, args object) (string, error) {
	fields := list(args["fields"])
	if len(fields) > 0 {
		tab = a.tabOf(str(fields[0], "ref"), tab)
	}
	return a.after(tab, func() (object, error) {
		for i, field := range fields {
			if err := a.set(tab, str(field, "ref"), str(field, "value")); err != nil {
				if f, ok := err.(fault); ok {
					f.detail = strings.TrimSpace(fmt.Sprintf("%s stopped it. Fields done: %d of %d. %s", clip(str(field, "ref"), 60), i, len(fields), f.detail))
					err = f
				}
				return nil, err
			}
		}
		submit := str(args, "submit")
		if submit == "" {
			return object{}, nil
		}
		if _, isKey := keys[submit]; isKey {
			return a.do("key", object{"tab": tab, "key": submit})
		}
		c, err := a.find(tab, submit)
		if err != nil {
			if f, ok := err.(fault); ok {
				f.detail = strings.TrimSpace("The fields are filled. The submit control was not pressed. " + f.detail)
				err = f
			}
			return nil, err
		}
		return a.do("click", object{"tab": c.tab, "node": c.node})
	})
}

func (a *agent) set(tab, ref, value string) error {
	c, err := a.find(tab, ref)
	if err != nil {
		return err
	}
	target := object{"tab": c.tab, "node": c.node}
	switch c.role {
	case "checkbox", "radio", "switch", "menuitem":
		now, err := a.do("node", target)
		if err != nil {
			return err
		}
		is := now["checked"] == true || now["checked"] == "true"
		if want := value == "true"; !want && value != "false" {
			return fault{code: "invalid_arguments", detail: "Use true or false for this field."}
		} else if is == want {
			return nil
		}
		_, err = a.do("click", target)
		return err
	case "listbox", "combobox":
		target["options"] = []any{value}
		_, err := a.do("select", target)
		if err == nil || err != (fault{code: "wrong_control"}) && err != (fault{code: "no_option"}) {
			return err
		}
		if err == (fault{code: "no_option"}) {
			if !strings.Contains(value, " | ") {
				return err
			}
			var options []any
			for _, option := range strings.Split(value, " | ") {
				options = append(options, option)
			}
			target["options"] = options
			_, err = a.do("select", target)
			return err
		}
		delete(target, "options") // A text field with suggestions.
	}
	target["text"] = value
	_, err = a.do("type", target)
	return err
}

func (a *agent) wait(tab string, args object) (string, error) {
	text, gone := str(args, "text"), str(args, "gone")
	if (text == "") == (gone == "") {
		return "", fault{code: "invalid_arguments", detail: "Give text or gone."}
	}
	tree, err := a.until(tab, text, gone, 30*time.Second, true)
	if tree == nil {
		return "", err
	}
	o := a.outline(tab, tree)
	var seen string
	if a.views[tab] == nil || a.views[tab].page.doc != o.doc {
		seen, _ = a.part(o, 0)
	} else {
		seen = a.changes(o)
	}
	a.saw(o, seen, true)
	if err != nil {
		return "", fault{code: "wait_timeout", page: seen}
	}
	return seen, nil
}

// Reads the page until it has the text, or has it no more. Returns the page as
// it was last. The limit covers everything but the time of a question to the
// person.
func (a *agent) until(tab, text, gone string, limit time.Duration, mark bool) (last object, err error) {
	defer func() { a.job.end = time.Time{} }()
	for a.job.end = time.Now().Add(limit); ; time.Sleep(75 * time.Millisecond) {
		started := time.Now()
		tree, err := a.do("tree", object{"tab": tab, "mark": mark})
		if a.asked() {
			a.job.end = a.job.end.Add(time.Since(started))
		}
		over := time.Now().After(a.job.end)
		if err == nil {
			last = tree
			page := strings.Join(strings.Fields(makeOutline(tab, tree, nil).text()), " ")
			if text != "" && strings.Contains(page, text) || gone != "" && !strings.Contains(page, gone) {
				return last, nil
			}
		} else if err != errPage && !(over && err == errTimeout) {
			return nil, err
		}
		if over {
			return last, fault{code: "wait_timeout"}
		}
	}
}

// --- For the command line ---

// The page's text without references.
func (a *agent) plain(tab string) (*outline, error) {
	tree, err := a.do("tree", object{"tab": tab, "mark": false})
	if err != nil {
		return nil, err
	}
	return makeOutline(tab, tree, nil), nil
}

// Offsets count UTF-16 units and never split a pair.
func slice(text string, after int) (object, error) {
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

func (a *agent) controls(after int) (object, error) {
	o, err := a.look(a.tab)
	if err != nil {
		return nil, err
	}
	controls := []object{}
	for _, c := range o.controls {
		if !c.fold {
			c.shown["ref"] = c.ref
			controls = append(controls, c.shown)
		}
		a.refs[c.ref] = c
	}
	if after > len(controls) {
		return nil, fault{code: "invalid_offset"}
	}
	end := min(after+perReply, len(controls))
	result := object{"controls": controls[after:end]}
	if end < len(controls) {
		result["truncated"], result["next"] = true, end
	}
	return result, nil
}
