package main

import (
	"fmt"
	"regexp"
	"slices"
	"strings"
)

// A page often draws a whole list again when one row changes. The new rows are
// other nodes, but for a reader most of them are the same rows. This file lets
// them keep their references, and finds what really changed.

var controlEnd = regexp.MustCompile(`\]\(@\d+\)`)
var hasWords = regexp.MustCompile(`[\pL\pN]`)

// Says what a line is without references and states. `loose` also leaves out
// everything after its first piece, such as a price, if that piece names the
// row. The label of a button does not: every row can have an "Accept".
type trait struct {
	key, loose string
	head       string // Which row it is.
	refs       []string
}

func (o *outline) traits() []trait {
	controls := map[string]*control{}
	for i := range o.controls {
		controls[o.controls[i].ref] = &o.controls[i]
	}
	out := make([]trait, len(o.lines))
	above := "" // The nearest line with words of its own.
	for i, l := range o.lines {
		t, place, names := &out[i], "", ""
		text, words, sure := l.text, l.text, true
		for _, end := range controlEnd.FindAllString(l.text, -1) {
			c := controls[end[2:len(end)-1]]
			t.refs = append(t.refs, c.ref)
			if place == "" {
				place = c.place
			}
			names += "\x00" + c.role + " " + c.name + " " + c.target
			sure = sure && c.target != ""
			if c.text != "" {
				words = strings.Replace(words, c.text, "", 1)
				text = strings.Replace(text, c.text, "["+c.role+" "+c.name+"]", 1)
			}
		}
		text = bare(text)
		t.head = place + "\x00" + head(text)
		t.key = place + "\x00" + text + names
		if hasWords.MatchString(words) {
			above = text
		} else if !sure {
			t.key += "\x00" + above
		}
		first := strings.HasPrefix(strings.TrimPrefix(text, "- "), "[")
		if head(text) != text && (!first || len(t.refs) > 0 && controls[t.refs[0]].target != "") {
			t.loose = t.head + names
		}
	}
	return out
}

func bare(text string) string { return controlEnd.ReplaceAllString(text, "]") }

// The first piece of a row says which row it is.
func head(text string) string {
	first, _, _ := strings.Cut(text, " | ")
	if strings.HasPrefix(strings.TrimPrefix(first, "- "), "[") {
		first, _, _ = strings.Cut(first, "]")
	}
	return first
}

// Pairs the values that both lists have exactly once. Empty ones do not count.
func pairs(old, now []string) map[int]int {
	count := func(list []string) (map[string]int, map[string]int) {
		at, times := map[string]int{}, map[string]int{}
		for i, s := range list {
			at[s] = i
			times[s]++
		}
		return at, times
	}
	at, times := count(old)
	_, again := count(now)
	out := map[int]int{}
	for j, s := range now {
		if s != "" && times[s] == 1 && again[s] == 1 {
			out[j] = at[s]
		}
	}
	return out
}

func column[T any](list []T, f func(T) string) []string {
	out := make([]string, len(list))
	for i, v := range list {
		out[i] = f(v)
	}
	return out
}

// Gives new nodes the references of the nodes that they stand for. Returns the
// new names of the references. A reference must never move to another row.
func (o *outline) inherit(old *outline) map[string]string {
	known, still := map[string]bool{}, map[string]bool{}
	for _, c := range old.controls {
		known[c.ref] = true
	}
	fresh := 0
	for _, c := range o.controls {
		if still[c.ref] = true; !known[c.ref] {
			fresh++
		}
	}
	if fresh == 0 || !slices.ContainsFunc(old.controls, func(c control) bool { return !still[c.ref] }) {
		return nil
	}
	names := map[string]string{}
	taken := map[string]bool{}
	pair := func(before, after string) {
		if !known[after] && !still[before] && !taken[before] && names[after] == "" {
			names[after], taken[before] = before, true
		}
	}
	was, is := old.traits(), o.traits()
	same := func(i, j int) {
		if len(was[i].refs) == len(is[j].refs) {
			for n, ref := range is[j].refs {
				pair(was[i].refs[n], ref)
			}
		}
	}
	key := func(t trait) string { return t.key }
	sure := pairs(column(was, key), column(is, key))
	for j, i := range sure {
		same(i, j)
	}
	// Lines that look alike count only between the same neighbors.
	line := func(list []trait, i int) string {
		if i < 0 || i >= len(list) {
			return ""
		}
		return list[i].key
	}
	around := func(list []trait, i int) string {
		var keys []string
		for n := i - 6; n <= i+6; n++ {
			keys = append(keys, line(list, n))
		}
		return strings.Join(keys, "\x00")
	}
	near := func(list []trait) []string {
		out := make([]string, len(list))
		for i, t := range list {
			if len(t.refs) > 0 {
				out[i] = around(list, i)
			}
		}
		return out
	}
	for j, i := range pairs(near(was), near(is)) {
		same(i, j)
	}
	loose := func(t trait) string { return t.loose }
	for j, i := range pairs(column(was, loose), column(is, loose)) {
		same(i, j)
	}
	// Rows of links: each link says what it is.
	item := func(o *outline) ([]string, []string) {
		var ids, refs []string
		controls := map[string]control{}
		for _, c := range o.controls {
			controls[c.ref] = c
		}
		for _, l := range o.lines {
			if len(l.items) > 1 {
				for _, end := range controlEnd.FindAllString(l.text, -1) {
					if c := controls[end[2:len(end)-1]]; c.target != "" {
						ids, refs = append(ids, c.place+"\x00"+c.role+" "+c.name+" "+c.target), append(refs, c.ref)
					}
				}
			}
		}
		return ids, refs
	}
	oldIDs, oldRefs := item(old)
	newIDs, newRefs := item(o)
	for j, i := range pairs(oldIDs, newIDs) {
		pair(oldRefs[i], newRefs[j])
	}
	o.rename(names)
	return names
}

func (o *outline) rename(names map[string]string) {
	swap := func(s string) string {
		return controlEnd.ReplaceAllStringFunc(s, func(end string) string {
			if name := names[end[2:len(end)-1]]; name != "" {
				return "](" + name + ")"
			}
			return end
		})
	}
	for _, l := range o.lines {
		l.text = swap(l.text)
		for i := range l.items {
			l.items[i] = swap(l.items[i])
		}
		if name := names[l.fold]; name != "" {
			l.fold = name
		}
	}
	for i := range o.controls {
		if name := names[o.controls[i].ref]; name != "" {
			o.controls[i].ref = name
			o.controls[i].text = swap(o.controls[i].text)
		}
	}
}

// Finds for each new text the old one that it continues, in order. The rest is
// new, gone or moved.
func align(old, now []string) map[int]int {
	out := map[int]int{}
	sure := pairs(old, now)
	// The longest run of sure pairs that keeps its order.
	var ends []int
	before := map[int]int{}
	for j := range now {
		i, ok := sure[j]
		if !ok {
			continue
		}
		n, _ := slices.BinarySearchFunc(ends, i, func(end, i int) int { return sure[end] - i })
		if before[j] = -1; n > 0 {
			before[j] = ends[n-1]
		}
		ends = append(ends[:n], append([]int{j}, ends[min(n+1, len(ends)):]...)...)
	}
	var anchors []int
	if len(ends) > 0 {
		for j := ends[len(ends)-1]; j >= 0; j = before[j] {
			anchors = append(anchors, j)
		}
	}
	slices.Reverse(anchors)
	i, j := 0, 0
	for n := 0; n <= len(anchors); n++ {
		iEnd, jEnd := len(old), len(now)
		if n < len(anchors) {
			jEnd = anchors[n]
			iEnd = sure[jEnd]
			out[jEnd] = iEnd
		}
		for ; i < iEnd && j < jEnd && old[i] == now[j]; i, j = i+1, j+1 {
			out[j] = i
		}
		for a, b := iEnd-1, jEnd-1; a >= i && b >= j && old[a] == now[b]; a, b = a-1, b-1 {
			out[b] = a
			iEnd, jEnd = a, b
		}
		common(old[i:iEnd], now[j:jEnd], func(a, b int) { out[j+b] = i + a })
		if n < len(anchors) {
			i, j = sure[anchors[n]]+1, anchors[n]+1
		}
	}
	return out
}

// The longest common part of two short lists.
func common(a, b []string, found func(int, int)) {
	if len(a)*len(b) == 0 || len(a)*len(b) > 100_000 {
		return
	}
	size := make([][]int, len(a)+1)
	for i := range size {
		size[i] = make([]int, len(b)+1)
	}
	for i := len(a) - 1; i >= 0; i-- {
		for j := len(b) - 1; j >= 0; j-- {
			if a[i] == b[j] {
				size[i][j] = size[i+1][j+1] + 1
			} else {
				size[i][j] = max(size[i+1][j], size[i][j+1])
			}
		}
	}
	for i, j := 0, 0; i < len(a) && j < len(b); {
		if a[i] == b[j] {
			found(i, j)
			i, j = i+1, j+1
		} else if size[i+1][j] >= size[i][j+1] {
			i++
		} else {
			j++
		}
	}
}

// Tells what is new since the last look: new and changed lines as they are,
// then parts whose lines moved or look alike, then lines that went.
func (a *agent) changes(o *outline) string {
	v := a.views[o.tab]
	if v.read == v.page.text() {
		v.read = o.text()
	}
	was, is := v.page.visible(), o.visible()
	text := func(l *line) string { return l.text }
	same := align(column(was, text), column(is, text))
	left, again := map[string]int{}, map[string]int{} // Old lines without a partner, with and without references.
	kept := map[int]bool{}
	for _, i := range same {
		kept[i] = true
	}
	for i, l := range was {
		if !kept[i] {
			left[l.text]++
			again[bare(l.text)]++
		}
	}
	const (
		fresh = iota + 1
		moved
		redrawn // The same text, with new references or another neighbor.
		back
	)
	kind := map[int]int{}
	backs := 0
	for j, l := range is {
		if _, ok := same[j]; ok {
			continue
		}
		words := bare(l.text)
		switch {
		case left[l.text] > 0:
			left[l.text]--
			again[words]--
			kind[j] = moved
		case v.known[l.text]:
			kind[j] = back
			backs++
		default:
			kind[j] = fresh
		}
	}
	for j, l := range is {
		if words := bare(l.text); kind[j] == fresh && words != l.text && again[words] > 0 {
			again[words]--
			kind[j] = redrawn
		}
	}
	// Lines went between two that stayed. If those are short pieces or look like
	// others, nobody can tell from the rest what stands together now.
	exact := map[string]int{}
	piece := func(s string) bool { return len([]rune(s)) < 40 && bare(s) == s && !strings.Contains(s, " | ") }
	for _, l := range was {
		exact[l.text]++
	}
	for j := 1; j < len(is); j++ {
		i, ok := same[j-1]
		if next, also := same[j]; ok && also && next != i+1 &&
			(exact[is[j-1].text] > 1 || exact[is[j].text] > 1 || piece(is[j-1].text) && piece(is[j].text)) {
			kind[j-1], kind[j] = redrawn, redrawn
		}
	}
	if backs <= 8 {
		for j := range kind {
			if kind[j] == back {
				kind[j] = fresh
			}
		}
		backs = 0
	}
	var gone []string
	row := map[*line]string{}
	now := map[string]string{} // The row of each reference.
	for i, t := range v.page.traits() {
		row[v.page.lines[i]] = t.head
	}
	for i, t := range o.traits() {
		for _, ref := range t.refs {
			if o.lines[i].fold == "" {
				now[ref] = t.head
			}
		}
	}
	times := map[string]int{}
	for _, l := range was {
		times[bare(l.text)]++
	}
	for i, l := range was {
		words := bare(l.text)
		if kept[i] || again[words] <= 0 {
			continue
		}
		again[words]--
		// A row whose controls are still there is not gone. It has changed.
		if slices.ContainsFunc(refPattern.FindAllString(l.text, -1), func(ref string) bool {
			return now[ref] != "" && (head(words) == words || row[l] == now[ref])
		}) {
			continue
		}
		gone = append(gone, clip(words, 100))
	}
	for _, l := range is {
		again[bare(l.text)] = 0
	}
	for _, l := range is {
		again[bare(l.text)]++
	}
	alike := func(j int) bool { return again[bare(is[j].text)] > 1 || times[bare(is[j].text)] > 1 }
	var plain, parts []string
	size, more, first := 0, 0, -1
	show := func(j int, out *[]string) {
		if size += len([]rune(is[j].text)) + 1; size > partSize {
			if more++; first < 0 || j < first {
				first = j
			}
			return
		}
		*out = append(*out, is[j].text)
	}
	for j := 0; j < len(is); j++ {
		if kind[j] == 0 || kind[j] == back {
			continue
		}
		start, end := j, j
		unclear := false
		for next := j; next < len(is) && next <= end+4; next++ {
			if kind[next] != 0 && kind[next] != back {
				end = next
				unclear = unclear || kind[next] != fresh || alike(next)
			}
		}
		if !unclear {
			for ; j <= end; j++ {
				if kind[j] == fresh {
					show(j, &plain)
				}
			}
			continue
		}
		// These lines do not say where they belong. So this part of the page
		// comes as it reads now, from the last line that is like no other.
		for start > 0 && j-start < 6 && alike(start-1) {
			start--
		}
		if start == 0 {
			parts = append(parts, "[Now at the top:]")
		} else {
			parts = append(parts, "[Now below “"+clip(bare(is[start-1].text), 60)+"”:]")
		}
		for j = start; j <= end; j++ {
			show(j, &parts)
		}
		j--
	}
	out := append(plain, parts...)
	if more > 0 {
		out = append(out, fmt.Sprintf("[%d more changed lines: read after=%d]", more, first))
		v.read = ""
	}
	if backs > 0 {
		out = append(out, fmt.Sprintf("[%d lines from before are back.]", backs))
	}
	if len(gone) > 6 {
		out = append(out, fmt.Sprintf("[%d lines no longer shown, from %q to %q]", len(gone), gone[0], gone[len(gone)-1]))
	} else if len(gone) > 0 {
		out = append(out, "[No longer shown: "+strings.Join(gone, " / ")+"]")
	}
	if len(out) == 0 {
		return "[Nothing changed.]"
	}
	return strings.Join(out, "\n")
}
