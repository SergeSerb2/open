package main

import (
	"fmt"
	"slices"
	"strings"
	"unicode"
)

// A longer list says how many options are not shown.
const optionLimit = 12

// A control as the agent last saw it.
type control struct {
	tab, node  string
	role, name string
	identity   string
	ref        string
	place      string // The roles around it.
	target     string // Stands for the address of a link.
	text       string // How the page view shows it.
	options    []string
	fold       bool   // Not a control: a folded part of the page.
	shown      object // For the command line.
}

// One line of the page.
type line struct {
	text    string
	heading *line    // The heading above it.
	header  *line    // The header row of its table.
	fold    string   // The reference of the folded part that holds it.
	summary bool     // Stands for a folded part.
	items   []string // The controls of a line that has only controls.
}

// An outline is the page in reading order: its text, with each control where it
// stands in the text. It comes from the accessibility trees of all frames.
type outline struct {
	tab      string
	doc      string               // Names the document of the page itself.
	ref      func(control) string // Gives a control its reference. Nil: text only.
	lines    []*line
	parts    []string // The line that is being written.
	last     string   // The name of the control that ends it.
	path     string   // The roles around the current node.
	controls []control
	frames   map[string]object
	heading  *line
	header   *line
	cell     int    // Inside a table cell nothing starts a line.
	quiet    int    // Inside a control whose name already has the text.
	busy     int    // Signs that more is coming.
	inner    int    // Inside a frame of the page.
	main     [2]int // Where the main part starts and ends.
	aside    [][2]int
}

var controlRoles = map[string]string{
	"link": "link", "button": "button", "checkbox": "checkbox", "radio": "radio", "switch": "switch",
	"textbox": "textbox", "searchbox": "textbox", "spinbutton": "textbox", "combobox": "combobox",
	"listbox": "listbox", "slider": "slider", "tab": "tab", "menuitem": "menuitem",
	"menuitemcheckbox": "menuitem", "menuitemradio": "menuitem", "option": "option", "treeitem": "treeitem",
	"DisclosureTriangle": "button", "Date": "date", "DateTime": "date", "InputTime": "time", "ColorWell": "color",
}

// A generic node is a box with text of its own. Spans have no node.
var blocks = map[string]bool{
	"heading": true, "paragraph": true, "listitem": true, "row": true, "article": true, "region": true,
	"main": true, "navigation": true, "banner": true, "contentinfo": true, "complementary": true, "form": true,
	"list": true, "table": true, "dialog": true, "alertdialog": true, "alert": true, "status": true,
	"blockquote": true, "code": true, "LineBreak": true, "Section": true, "figure": true, "term": true,
	"definition": true, "group": true, "search": true, "Iframe": true, "tabpanel": true, "menu": true,
	"generic": true, "DescriptionList": true,
}

const (
	cardLimit = 300 // A longer item keeps its lines.
	foldLinks = 6   // A menu with fewer controls stays as it is.
	foldNames = 400 // Characters of names that stand for a folded part.
	footNames = 150 // The same for a footer.
)

func makeOutline(tab string, tree object, ref func(control) string) *outline {
	o := &outline{tab: tab, ref: ref, frames: map[string]object{}}
	frames := list(tree["frames"])
	for _, f := range frames {
		if owner := str(f, "owner"); owner != "" {
			o.frames[owner] = f
		}
	}
	if len(frames) > 0 {
		o.doc = fmt.Sprint(frames[0]["doc"])
		o.frame(frames[0])
	}
	o.flush()
	o.mainFirst()
	return o
}

func (o *outline) text() string {
	var out []string
	for _, l := range o.lines {
		out = append(out, l.text)
	}
	return strings.Join(out, "\n")
}

// "(@" is always one of our references. So no text of a page can look like a
// control, or like one of another line.
func unlike(text string) string { return strings.ReplaceAll(text, "(@", "( @") }

// Every node of a page comes through here first.
func unlikeRefs(n object) object {
	for key, value := range n {
		if s, ok := value.(string); ok {
			n[key] = unlike(s)
		}
	}
	return n
}

func (o *outline) frame(f object) {
	nodes := map[string]object{}
	all := list(f["nodes"])
	for _, n := range all {
		nodes[str(n, "id")] = unlikeRefs(n)
	}
	if len(all) > 0 {
		o.walk(all[0], nodes)
	}
}

func (o *outline) flush() {
	if len(o.parts) > 0 {
		l := &line{text: strings.Join(o.parts, " "), heading: o.heading, header: o.header}
		if !slices.ContainsFunc(o.parts, func(s string) bool { return !strings.HasPrefix(s, "[") }) {
			l.items = o.parts
		}
		o.lines = append(o.lines, l)
	}
	o.parts, o.last = nil, ""
}

func (o *outline) breakLine() {
	if o.cell == 0 && o.quiet == 0 {
		o.flush()
	}
}

func (o *outline) add(s string) {
	s = strings.Join(strings.Fields(s), " ")
	if s == "" || o.quiet > 0 {
		return
	}
	if o.ref != nil {
		if s == o.last {
			return // The label of the control before it.
		}
	}
	o.parts, o.last = append(o.parts, s), ""
}

func clip(s string, limit int) string {
	s = strings.Join(strings.Fields(s), " ")
	units := 0
	for i, r := range s {
		if units++; r > 0xffff {
			units++
		}
		if units > limit {
			return s[:i] + "…"
		}
	}
	return s
}

func each(n object, nodes map[string]object, f func(object)) {
	children, _ := n["children"].([]any)
	for _, id := range children {
		if key, _ := id.(string); nodes[key] != nil {
			f(nodes[key])
		}
	}
}

func (o *outline) children(n object, nodes map[string]object) {
	if o.ref == nil || !cards(n, nodes) {
		each(n, nodes, func(child object) { o.walk(child, nodes) })
		return
	}
	each(n, nodes, func(child object) {
		o.breakLine()
		o.card(func() { o.walk(child, nodes) })
	})
}

// Three or more neighbors that each hold a few short texts are a list, also
// when the page builds it from plain boxes. One line for each keeps a price
// with its product.
func cards(n object, nodes map[string]object) bool {
	alike, other := 0, 0
	each(n, nodes, func(child object) {
		if role := str(child, "role"); role == "StaticText" || role == "row" || role == "cell" || controlRoles[role] != "" {
			other += 4
			return
		}
		pieces, size := measure(child, nodes, 0)
		if pieces > 1 && size <= cardLimit {
			alike++
		} else if pieces > 0 {
			other++
		}
	})
	return alike >= 3 && alike >= 4*other
}

// Counts the texts and controls under a node, and their length. It stops when
// the node is too big to be a card.
func measure(n object, nodes map[string]object, size int) (pieces, total int) {
	total = size
	role := str(n, "role")
	switch role {
	case "main", "navigation", "banner", "contentinfo", "complementary", "form", "dialog", "table":
		return 2, cardLimit + 1 // A part of the page, not a card.
	}
	if role == "StaticText" || controlRoles[role] != "" && n["ignored"] != true {
		return 1, total + len([]rune(str(n, "name")))
	}
	each(n, nodes, func(child object) {
		if total <= cardLimit {
			var more int
			more, total = measure(child, nodes, total)
			pieces += more
		}
	})
	return pieces, total
}

// Writes the lines of one item as one line, if it is short.
func (o *outline) card(write func()) {
	if o.cell > 0 || o.quiet > 0 {
		write()
		return
	}
	start := len(o.lines)
	write()
	o.flush()
	if len(o.lines)-start > 1 && o.lines[start].text == "-" {
		o.lines[start].text += " " + o.lines[start+1].text
		o.lines = append(o.lines[:start+1], o.lines[start+2:]...)
	}
	size := 0
	for _, l := range o.lines[start:] {
		if size += len([]rune(l.text)); l.header != nil || l.summary || l.fold != "" {
			return
		}
	}
	if len(o.lines)-start < 2 || size > cardLimit {
		return
	}
	joined := o.lines[start]
	joined.text, joined.items = strings.TrimLeft(joined.text, "# "), nil
	for _, l := range o.lines[start+1:] {
		joined.text += " | " + strings.TrimLeft(l.text, "# ")
	}
	if slices.Contains(o.lines[start+1:], o.heading) {
		o.heading = joined.heading
	}
	o.lines = append(o.lines[:start], joined)
}

// All text under a node.
func plain(n object, nodes map[string]object) string {
	if role := str(n, "role"); role == "StaticText" || role == "image" || role == "img" {
		return str(n, "name")
	}
	out := ""
	each(n, nodes, func(child object) { out += plain(child, nodes) + " " })
	return out
}

func letters(s string) string {
	return strings.Map(func(r rune) rune {
		if unicode.IsLetter(r) || unicode.IsNumber(r) {
			return unicode.ToLower(r)
		}
		return -1
	}, s)
}

func (o *outline) walk(n object, nodes map[string]object) {
	role, name := str(n, "role"), str(n, "name")
	if n["ignored"] == true {
		o.children(n, nodes)
		return
	}
	defer func(path string) { o.path = path }(o.path)
	o.path += "/" + role
	if n["busy"] == true || role == "progressbar" {
		o.busy++
	}
	acts := false
	if n["editable"] != nil && role != "StaticText" {
		// A script can give a text field any role. Never read below it.
		if n["editable"] == "plaintext" {
			if n["focusable"] == true {
				o.control("textbox", n)
			}
			return
		}
		if n["focusable"] == true {
			o.control("textbox", n)
		}
	} else if shown := controlRoles[role]; shown != "" {
		if shown == "combobox" || shown == "listbox" {
			o.list(shown, n, nodes)
			return
		}
		o.control(shown, n)
		acts = true
	} else if n["focusable"] == true && role != "RootWebArea" && role != "Iframe" && name != "" {
		o.control(role, n)
		acts = true
	}
	if acts && o.ref != nil && strings.Contains(letters(name), letters(plain(n, nodes))) {
		// The name says it all. There can still be a control inside.
		o.quiet++
		defer func() { o.quiet-- }()
	}
	switch role {
	case "StaticText":
		// Only preformatted text still has line breaks.
		for i, part := range strings.Split(name, "\n") {
			if i > 0 {
				o.breakLine()
			}
			o.add(part)
		}
		return
	case "ListMarker", "MenuListPopup":
		return
	case "image", "img":
		if name != "" {
			o.add("(image: " + name + ")")
		}
		return
	case "Iframe":
		if f := o.frames[str(n, "node")]; f != nil {
			o.breakLine()
			o.inner++
			o.frame(f)
			o.inner--
			o.breakLine()
		}
		return
	case "cell", "gridcell", "columnheader", "rowheader":
		if len(o.parts) > 0 {
			o.add("|")
		}
		o.cell++
		o.children(n, nodes)
		o.cell--
		return
	}
	if !blocks[role] {
		o.children(n, nodes)
		return
	}
	o.breakLine()
	start, controls := len(o.lines), len(o.controls)
	switch role {
	case "heading":
		o.add(strings.Repeat("#", max(int(number(n["level"])), 1)))
		o.cell++ // One line.
		o.children(n, nodes)
		if o.cell--; o.cell == 0 && o.quiet == 0 {
			if len(o.parts) < 2 {
				o.parts = nil
			}
			o.heading = nil
			o.flush()
			if len(o.lines) > start {
				o.heading = o.lines[len(o.lines)-1]
			}
		}
	case "listitem":
		if o.ref == nil {
			o.add("-")
			o.children(n, nodes)
			break
		}
		o.card(func() {
			o.add("-")
			o.children(n, nodes)
		})
	case "article":
		o.card(func() { o.children(n, nodes) })
	case "table":
		above := o.header
		o.header = nil
		o.children(n, nodes)
		o.flush()
		o.header = above
	case "row":
		o.children(n, nodes)
		if heads := 0; o.cell == 0 && o.header == nil {
			each(n, nodes, func(cell object) {
				if str(cell, "role") == "columnheader" {
					heads++
				}
			})
			if o.flush(); heads > 1 && len(o.lines) > start {
				o.header = o.lines[len(o.lines)-1]
			}
		}
	case "dialog", "alertdialog":
		o.add(strings.TrimSpace("[dialog "+strings.Join(strings.Fields(name), " ")) + "]")
		o.breakLine()
		o.children(n, nodes)
	case "navigation", "contentinfo":
		o.children(n, nodes)
		o.breakLine()
		o.fold(n, role, start, controls)
	case "main", "complementary":
		o.children(n, nodes)
		o.breakLine()
		if part := [2]int{start, len(o.lines)}; o.inner > 0 {
		} else if role == "main" {
			o.main = part
		} else {
			o.aside = append(o.aside, part)
		}
	case "list":
		o.children(n, nodes)
		o.breakLine()
		o.shorten(start)
	default:
		o.children(n, nodes)
	}
	o.breakLine()
}

// Items that are one link each go on one line.
func (o *outline) shorten(start int) {
	if o.ref == nil || o.cell > 0 || o.quiet > 0 || len(o.lines)-start < 3 {
		return
	}
	joined := &line{text: "-", heading: o.lines[start].heading}
	for _, l := range o.lines[start:] {
		item, ok := strings.CutPrefix(l.text, "- [")
		if !ok || strings.Count(l.text, "(@") != 1 || !strings.HasSuffix(l.text, ")") || l.fold != "" {
			return
		}
		joined.text += " [" + item
		joined.items = append(joined.items, "["+item)
	}
	o.lines = append(o.lines[:start], joined)
}

// A menu costs more than most pages need. Its names stay, so that the agent can
// press one of them or ask for the rest.
func (o *outline) fold(n object, role string, start, first int) {
	if o.ref == nil || o.cell > 0 || o.quiet > 0 || len(o.controls)-first < foldLinks {
		return
	}
	for _, l := range o.lines[start:] {
		if l.fold != "" {
			return // It holds a folded part already.
		}
	}
	if role == "contentinfo" {
		role = "footer"
	}
	c := control{tab: o.tab, node: str(n, "node"), role: role, name: str(n, "name"), place: o.path, fold: true, identity: identity(n)}
	c.ref = o.ref(c)
	names, left, limit := "", 0, foldNames
	if role == "footer" || strings.EqualFold(c.name, "footer") {
		limit = footNames
	}
	for _, inner := range o.controls[first:] {
		if name := clip(inner.name, 60); left > 0 || len([]rune(names))+len([]rune(name)) > limit {
			left++
		} else if name != "" {
			names += ", " + name
		}
	}
	text := role
	if c.name != "" {
		text += fmt.Sprintf(" %q", c.name)
	}
	text = "[" + text + ": " + strings.TrimPrefix(names, ", ")
	if left > 0 {
		text += fmt.Sprintf(", … %d more", left)
	}
	for i := range o.lines[start:] {
		o.lines[start+i].fold = c.ref
	}
	o.controls = append(o.controls, c)
	o.lines = append(o.lines, &line{text: text + "](" + c.ref + ")", summary: true})
}

// Moves sidebars that stand before the main part behind it.
func (o *outline) mainFirst() {
	if o.ref == nil || o.main[1] == 0 {
		return
	}
	var order, later []*line
	for i, l := range o.lines {
		if i == o.main[1] {
			order, later = append(order, later...), nil
		}
		moved := slices.ContainsFunc(o.aside, func(a [2]int) bool {
			return a[1] <= o.main[0] && i >= a[0] && i < a[1]
		})
		if moved && l.fold == "" && !l.summary {
			later = append(later, l)
		} else {
			order = append(order, l)
		}
	}
	o.lines = append(order, later...)
}

func (o *outline) list(role string, n object, nodes map[string]object) {
	var options, chosen []string
	own := false // A list that the page draws itself. Its options are controls.
	var find func(object)
	find = func(child object) {
		if role := str(child, "role"); role == "option" {
			options = append(options, str(child, "name"))
			if child["selected"] == true {
				chosen = append(chosen, str(child, "name"))
			}
		} else if role == "StaticText" {
			own = true
		}
		each(child, nodes, find)
	}
	each(n, nodes, find)
	if own && o.ref != nil && (len(options) > 0 || str(n, "value") == "") {
		o.control(role, n)
		o.children(n, nodes)
		return
	}
	if role == "listbox" && len(chosen) > 0 {
		n["value"] = strings.Join(chosen, " | ")
	}
	if len(options) > 0 {
		n["options"] = strings.Join(options[:min(len(options), optionLimit)], " | ")
		if len(options) > optionLimit {
			n["options"] = fmt.Sprintf("%s | … %d more, read this ref to see all", n["options"], len(options)-optionLimit)
		}
	}
	o.control(role, n)
	if len(o.controls) > 0 {
		o.controls[len(o.controls)-1].options = options
	}
}

func (o *outline) control(role string, n object) {
	name := str(n, "name")
	c := control{tab: o.tab, node: str(n, "node"), role: role, name: strings.Join(strings.Fields(name), " "), place: o.path,
		target: str(n, "target"), identity: identity(n), shown: object{"role": role, "name": clip(name, 100)}}
	if c.node == "" {
		return
	}
	if n["checked"] != nil {
		c.shown["checked"] = n["checked"] == true || n["checked"] == "true"
	}
	if o.ref != nil {
		ref := o.ref(c)
		c.ref = ref
		// The label in front of the field is its name.
		if end := len(o.parts) - 1; end >= 0 && c.name != "" && o.parts[end] == c.name {
			o.parts = o.parts[:end]
		}
		if states := state(role, n); role == "link" && c.name != "" {
			o.parts = append(o.parts, "["+c.name+"]("+ref+")"+states)
		} else if c.name != "" {
			o.parts = append(o.parts, fmt.Sprintf("[%s %q%s](%s)", role, c.name, states, ref))
		} else {
			o.parts = append(o.parts, "["+role+states+"]("+ref+")")
		}
		o.last, c.text = c.name, o.parts[len(o.parts)-1]
	}
	o.controls = append(o.controls, c)
}

// An action needs the same control that the agent saw. The other states change
// often and page.js checks them again.
func identity(n object) string {
	return fmt.Sprint(n["role"], "\x00", n["name"], "\x00", n["checked"], "\x00", n["pressed"], "\x00", n["target"])
}

// The value and the states of a control in words.
func state(role string, n object) string {
	out := ""
	if value := str(n, "value"); value != "" {
		out += " = " + strings.Join(strings.Fields(value), " ")
	}
	if n["filled"] == true {
		out += " filled"
	}
	for _, state := range []string{"checked", "pressed"} {
		switch n[state] {
		case true, "true":
			out += " " + state
		case "mixed":
			out += " partly " + state
		case false, "false":
			out += " not " + state
		}
	}
	if role != "option" || n["selected"] == true {
		for _, state := range []string{"selected", "disabled", "required"} {
			if n[state] == true {
				out += " " + state
			}
		}
	}
	if n["readonly"] == true && role != "option" {
		out += " read-only"
	}
	if n["invalid"] != nil {
		out += " error"
	}
	if n["expanded"] == true && role != "listbox" {
		out += " open"
	}
	if options := str(n, "options"); options != "" {
		out += " (" + options + ")"
	}
	return out
}
