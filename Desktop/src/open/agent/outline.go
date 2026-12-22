package main

import (
	"fmt"
	"strings"
)

// A control as the agent last saw it.
type control struct {
	tab, node string
	line      string // What the agent reads, without the reference.
	near      string // The text of the row or list item around it.
	identity  string
	shown     object // For the command line.
}

// An outline is the page's text in reading order and its controls, taken from
// the accessibility trees of all frames.
type outline struct {
	text     strings.Builder
	fresh    bool // At the start of a line.
	controls []control
	near     []string // Names of the enclosing rows and list items.
	frames   map[string]object
	tab      string
}

var controlRoles = map[string]string{
	"link": "link", "button": "button", "checkbox": "checkbox", "radio": "radio", "switch": "switch",
	"textbox": "textbox", "searchbox": "textbox", "spinbutton": "textbox", "combobox": "combobox",
	"listbox": "listbox", "slider": "slider", "tab": "tab", "menuitem": "menuitem",
	"menuitemcheckbox": "menuitem", "menuitemradio": "menuitem", "option": "option", "treeitem": "treeitem",
	"DisclosureTriangle": "button", "Date": "date", "DateTime": "date", "InputTime": "time", "ColorWell": "color",
}

var blocks = map[string]bool{
	"heading": true, "paragraph": true, "listitem": true, "row": true, "article": true, "region": true,
	"main": true, "navigation": true, "banner": true, "contentinfo": true, "complementary": true, "form": true,
	"list": true, "table": true, "dialog": true, "alertdialog": true, "alert": true, "status": true,
	"blockquote": true, "code": true, "LineBreak": true, "Section": true, "figure": true, "term": true,
	"definition": true, "group": true, "search": true, "Iframe": true, "tabpanel": true, "menu": true,
}

func makeOutline(tab string, tree object) *outline {
	o := &outline{fresh: true, tab: tab, frames: map[string]object{}}
	frames := list(tree["frames"])
	for _, f := range frames {
		if owner := str(f, "owner"); owner != "" {
			o.frames[owner] = f
		}
	}
	if len(frames) > 0 {
		o.frame(frames[0])
	}
	return o
}

func (o *outline) frame(f object) {
	nodes := map[string]object{}
	all := list(f["nodes"])
	for _, n := range all {
		nodes[str(n, "id")] = n
	}
	if len(all) > 0 {
		o.walk(all[0], nodes)
	}
}

func (o *outline) line() {
	if !o.fresh {
		o.text.WriteByte('\n')
		o.fresh = true
	}
}

func (o *outline) add(s string) {
	s = strings.Join(strings.Fields(s), " ")
	if s == "" {
		return
	}
	if !o.fresh {
		o.text.WriteByte(' ')
	}
	o.text.WriteString(s)
	o.fresh = false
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

func (o *outline) children(n object, nodes map[string]object) {
	children, _ := n["children"].([]any)
	for _, id := range children {
		if key, _ := id.(string); nodes[key] != nil {
			o.walk(nodes[key], nodes)
		}
	}
}

// The text under a node, for the row or list item that holds a control.
func plain(n object, nodes map[string]object, out *[]string) {
	if str(n, "role") == "StaticText" {
		*out = append(*out, str(n, "name"))
	}
	children, _ := n["children"].([]any)
	for _, id := range children {
		if key, _ := id.(string); nodes[key] != nil && len(*out) < 12 {
			plain(nodes[key], nodes, out)
		}
	}
}

func (o *outline) walk(n object, nodes map[string]object) {
	role, name := str(n, "role"), str(n, "name")
	if n["ignored"] == true {
		o.children(n, nodes)
		return
	}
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
	} else if n["focusable"] == true && role != "RootWebArea" && role != "Iframe" && name != "" {
		o.control(role, n)
	}
	switch role {
	case "StaticText":
		o.add(name)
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
			o.line()
			o.frame(f)
			o.line()
		}
		return
	case "cell", "gridcell", "columnheader", "rowheader":
		if !o.fresh {
			o.add("|")
		}
	}
	block := blocks[role]
	if block {
		o.line()
	}
	switch role {
	case "heading":
		level := int(number(n["level"]))
		o.add(strings.Repeat("#", max(level, 1)))
	case "listitem":
		o.add("-")
	}
	if role == "row" || role == "listitem" || role == "article" || role == "dialog" || role == "alertdialog" {
		var words []string
		plain(n, nodes, &words)
		o.near = append(o.near, clip(strings.Join(words, " "), 60))
		defer func() { o.near = o.near[:len(o.near)-1] }()
	}
	o.children(n, nodes)
	if block {
		o.line()
	}
}

func (o *outline) list(role string, n object, nodes map[string]object) {
	var options []string
	var find func(object)
	find = func(n object) {
		children, _ := n["children"].([]any)
		for _, id := range children {
			key, _ := id.(string)
			if child := nodes[key]; child != nil {
				if str(child, "role") == "option" {
					options = append(options, str(child, "name"))
				}
				find(child)
			}
		}
	}
	find(n)
	if len(options) > 0 {
		shown := options
		if len(shown) > 12 {
			shown = shown[:12]
		}
		n["options"] = strings.Join(shown, " | ")
		if len(options) > 12 {
			n["options"] = fmt.Sprintf("%s | … %d options", n["options"], len(options))
		}
	}
	o.control(role, n)
}

func (o *outline) control(role string, n object) {
	c := control{tab: o.tab, node: str(n, "node"), line: describe(role, n), identity: identity(n),
		shown: object{"role": role, "name": clip(str(n, "name"), 100)}}
	if c.node == "" {
		return
	}
	if n["checked"] != nil {
		c.shown["checked"] = n["checked"] == true || n["checked"] == "true"
	}
	if len(o.near) > 0 {
		c.near = o.near[len(o.near)-1]
	}
	o.controls = append(o.controls, c)
}

// An action needs the same control that the agent saw. The other states change
// often and page.js checks them again.
func identity(n object) string {
	return fmt.Sprint(n["role"], "\x00", n["name"], "\x00", n["checked"], "\x00", n["pressed"])
}

// One control in words: role, name, value and state.
func describe(role string, n object) string {
	parts := []string{role, fmt.Sprintf("%q", clip(str(n, "name"), 100))}
	if value := str(n, "value"); value != "" {
		parts = append(parts, "= "+clip(value, 60))
	}
	if n["filled"] == true {
		parts = append(parts, "filled")
	}
	for _, state := range []string{"checked", "pressed"} {
		switch n[state] {
		case true, "true":
			parts = append(parts, state)
		case "mixed":
			parts = append(parts, "partly "+state)
		case false, "false":
			parts = append(parts, "not "+state)
		}
	}
	if role != "option" || n["selected"] == true {
		for _, state := range []string{"selected", "disabled", "required"} {
			if n[state] == true {
				parts = append(parts, state)
			}
		}
	}
	if n["expanded"] == true && role != "listbox" {
		parts = append(parts, "open")
	}
	if options := str(n, "options"); options != "" {
		parts = append(parts, "("+options+")")
	}
	return strings.Join(parts, " ")
}
