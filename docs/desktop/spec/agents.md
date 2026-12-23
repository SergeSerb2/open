# Agents

Outside agents (Claude Code, Codex, any MCP client) use the person's running browser. Open has no chat and no AI service. See decisions 29 and 30. Setup and commands: [agent-cli.md](../agent-cli.md).

## Shape

`agent client → stdio → open-agent mcp → local socket → browser`

- **`open-agent`** (Go, standard library only) holds the tools, references, paging and "changed since". It has one tool layer and two backends for the same small command set. *Isolated* starts a disposable headless browser on a private pipe. *Connected* sends the commands to the running browser.
- **The browser** (`src/open/agents`) checks every connected command, because a program can skip `open-agent` and write to the socket. The socket takes tool-level commands only: no script, selector, DevTools message or file path. There is no TCP or debugging port.
- Input is trusted input at the page's own render widget, marked as injected. An unhandled key never reaches a browser shortcut. Input cannot reach a prompt, a menu or the sidebar. Exception: a script sets a `<select>`, because its list is a system menu.

## Threats

| Attacker | Attack | Defense | What stays open |
| --- | --- | --- | --- |
| Malicious page | Orders to the agent in text, labels or page tools | Results are marked as page data. No page text sets a level, a Space or an approval | The agent can believe the page, within its level and Space |
| | Turns a password field into text | Snapshots hold no field values. A field that was ever a password, code or card field gives nothing, whatever it is now, and Open hides it in screenshots, even when it is ignored in the accessibility tree (such as inside `aria-hidden`, `inert`, `role=presentation` or behind a modal). If the page takes that cover away before the end of the picture, there is no picture. Password fill and autofill are off in a controlled tab | A site that copies a password into page text |
| Malicious program of the same user | Opens the socket and claims to be "Claude Code" | The prompt shows the claimed name **and** the program path from the system. A known name without its key is a new program | It can read the key file or start the real agent. A browser cannot stop software that runs as the person |
| Other user | Opens the socket | Folder 0700, socket 0600, user check | — |
| | Asks again and again until the person gives in | A refused program is blocked. After two refusals in ten minutes, Open shows no new connection prompts | — |
| Confused agent | Wrong tab, old control | Space check on each command. A reference belongs to one document and one control. When the page draws the same row again, the new control takes the reference over. If only the label is the same, or a link leads elsewhere, the reference is stale. One agent works in a tab at a time; another one waits until 5 seconds after the last input of the first one | Wrong but allowed actions in its Space |

Never available: saved passwords, password field values, private windows, the Keychain, other profiles, locked Spaces, Essentials, `chrome:` and `file:` pages.

## Pairing

The key is the identity. The name is only text.

1. `open-agent` sends the client's name, and its key if it has one. The profile keeps a SHA-256 of the key.
2. Without a valid key, a native prompt names the client and its program. Read is selected and Don't Allow is the default button. One prompt shows at a time.
3. If the name, or a look-alike of it, belongs to an agent already, the title is "Another program calls itself “…”. Let it use Open?". The program becomes a separate agent, "Name (2)". No answer changes the first agent.
4. After Don't Allow, the program is blocked until the person presses Unblock in Settings. A program is its path and the path of its parent. Many agents run in one program, such as `node`, so the first refusal there blocks only its name and look-alikes, and the second one blocks the whole pair. If the system does not give both paths, there is no block. A program that starts itself through another parent is a new program: Open does not stop that, but it asks again. After two refusals in ten minutes from any programs, new programs get no prompt until the person presses Ask Again in Settings.
5. The browser sends the new key once. `open-agent` adds it as one line to `~/.open-agent/keys.jsonl` (0600). Each profile gives its own key, so a name can have several, and `hello` sends the newest 16. `open-agent` sends no key if another user owns the folder or can open it.
6. Settings > Agents lists each agent with level, last use and Remove. A new level works at once, and a lower one also refuses everything that waits for the person. Off and Remove end control at once. After Stop, the same agent needs a new Allow.

The socket is `~/.open-agent/socket`, or `agent/socket` in the folder of `--user-data-dir`. The file `lock` next to it belongs to the browser that listens. Windows uses a named pipe for this user only.

## Levels and scope

| Level | Adds |
| --- | --- |
| Off | Nothing. Default |
| Read | Open and close tabs in its Space. Read, scroll, wait, screenshot |
| Interact | Click, type, select, download, upload, page tools |
| Full | All unlocked Spaces of this profile. Cookies of the open page |

Read is not harmless: the agent opens addresses with the person's sign-ins, and an address can carry data out or change something on a bad site.

- The agent gets one Space, named after it, with the person's sign-ins. The person hands over a tab by moving it there, and takes it back by moving it out. New tabs and pop-ups of an agent's tab stay in the agent's Space, behind the person's tab. Little windows, unsynced windows and Peek are out of scope.
- The Space shows the agent's name and **Stop**, and marks the tab in use. Stop ends every connection of each agent that works in that Space (including its other connections in other Spaces) and refuses all that waits. That agent needs a new Allow before it acts again. An agent that does not work in that Space keeps working.
- **Take over:** a real click or key in a controlled tab pauses every agent there until the person presses **Continue**. The state belongs to the tab, so a second connection or a restart does not undo it.

## Tools

`open` · `read` · `click` · `fill` · `press` · `scroll` · `wait` · `screenshot` · `tabs` · `site` (the page's own tools) · `upload` · `cookies`

- A page is one text with its controls in it. It comes from the accessibility tree, with frames and shadow roots. Actions return what changed. Each cut says what is missing. Details: [agent-cli.md](../agent-cli.md).
- `fill` sends one browser command for each field and one for the submit, so every rule of the browser sees every step.
- `upload` opens the system dialog, which names the agent and the site. The person picks. The agent learns only file names.
- Every error names the next step.

**Page tools (WebMCP).** Chromium 160.0.8195.19 contains `document.modelContext`, off by default. Patch 0119 lets the browser turn it on for one document, in the same way as Chromium does for shared workers and direct sockets. `Control::ReadyToCommitNavigation` does this only in tabs that an agent controls. The person's own tabs do not have it. The patch removes the origin trial, so a site cannot turn it on with a token. A tab that the person hands over gets it with its next page. `site` lists tools under the origin that the browser reads from the frame.

## Approval for buying, sending and deleting

The browser asks the person before the action happens. The rules hold at every level, also for a program that skips `open-agent`. The hold on requests (rule 2) is the protection. Rule 1 reads names, so it can only ask earlier and explain better.

1. **Control** (`page.cc`, `words.cc`). Before each click, choice and key, the browser reads the target. It reads it again before every press, release and character, and stops if something changed. The page hears of a key first, so a key-down can reach a control that took the focus a moment before. It presses no button there, but a script of the page can react to it. It asks each time when
   - a visible or hidden name of the control says pay, send, delete, confirm or similar. The lists cover English, French, Spanish, German, Portuguese, Italian, Punjabi, Hindi, Chinese, Japanese and Korean. They are short on purpose: a person who gets too many questions says yes without reading;
   - it submits a form, except a GET form without password, code or card fields;
   - it is Enter in an editor that is not a search field and not in such a GET form. This covers chats on a WebSocket;
   - it is Delete or Backspace outside an editor;
   - the page hides a part of it, or what is around it, in a closed shadow root;
   - the path of its link says delete, unsubscribe or similar.

   Filling a form does not ask: a text field, and a check box, radio button or list in a form with a submit button that works. The submit asks, and it judges the options that the agent chose. So one `fill` with `submit` gives one question.
2. **Request** (`guard.cc`, `control.cc`). For 5 seconds after agent input, each POST, PUT, PATCH and DELETE waits in the browser process: requests of all frames and workers of the tab, form posts, and the same from tabs that it opened. A method in an override header counts. The waiting request is only the two ends of its pipes. If its frame, tab or worker goes away, or the page gives it up, it cannot start and its question closes. When an agent starts controlling a tab, Open flushes that tab's back/forward cache, cancels its prerendered pages, and keeps any document loaded before then out of the back/forward cache so Back and Forward reload it with the guard.
   - Each redirect of an unsafe request to another site is judged again, as a request of the site that redirects. A redirect on the same site belongs to the first request, but it does not reach an address that the person refused.
   - `sendBeacon`, `fetchLater()`, pings, reports and new WebSocket and WebTransport connections cannot wait. Open blocks them without a question in the cases where a request would ask.
   - A request of a shared or service worker counts for the tabs of its site with agent input in the last 5 seconds. The strictest tab decides, and only its approval is used up. Service workers that ran before an agent got more than Read restart, so that they get the guard too.
3. **Browser actions.** Payment sheets, passkeys, permission prompts, file dialogs, `confirm()` and external apps always belong to the person. Downloads from a controlled tab never auto-open on completion, even when "always open files of this type" is set. Automatic page translation does not start in a controlled tab so the agent and approval prompts use the page's own words; manual translation by the person still works.
4. **Page tools.** Each call asks, unless the person allowed that tool on that site for the session. A tool that says it is `consequential`, that changed its description, or that is in a frame without a site always asks.

**What one Yes covers.** Only what the question showed:

- On a control: this step, and at most 3 requests that it sends at once from this site to the named site. A control that says delete also covers one DELETE there.
- On requests: the requests in the question. They are of one kind, from one site to one other. Each DELETE has its own question.
- It ends with the next step, a new page, the arrival of the form, an error, a time limit, a cancelled call or a lower level. It belongs to one step of one agent on one connection. Tabs and windows that the page opens inherit Control at creation and share the step from the first moment.

**"Allow ordinary requests on this site for this session"** covers rule 2 only, for requests from the site to itself. The control must be proven ordinary: Open can read all its names, knows the language, and finds no reason to ask. No name, only an icon, a cut name or a language without a list is not ordinary. It never covers rule 1 or DELETE.

**The question** is a native window dialog. It names the agent, the control, the real site of the frame and the reason. It shows the text that the agent typed, where the form goes and the names of its fields. It shows an amount only if exactly one stands near the control. Page text is short and in quotation marks that it cannot close. Don't Allow is the default. The dialog ignores input for the first moment and while something covers it, and it closes floating video windows. The page and the agent have no way to read it or press it. It closes as "no" after two minutes, on Stop, on take-over and when the page goes away. One step gives at most 2 questions about its control and 3 about its requests. Then it ends with an error.

**After No**, the agent gets `refused` with the order not to try another way. The step is over: Open blocks what it still sends. The refused addresses stay blocked in that tab without a new question, until the agent opens a page there again or the person works in the tab. An address counts without its query, so on a site that sends everything to one address, one No stops all changes in that page. Another approved control can still send to them. When nobody answers or the page goes away, the agent gets `no_answer`, the step is over too, but the next step can ask again.

**While the person decides**, the agent's call waits. Clients give up on a call after about a minute, so it ends after 45 seconds with `waiting_for_person`. This tells the agent to stop until the person says so. The next call returns what the earlier step changed. It does not act, so nothing happens twice.

**When the client cancels the call**, `open-agent` sends `{"id": N, "cmd": "cancel"}` for the running command. The browser ends the command, releases a pressed button or key where it presses nothing, and closes the question. A Space that is down never goes up, because that would press the button. It blocks the requests that waited, and later ones, without a question, until the next step. It does not undo what already reached the page. The same happens after the time limit of a command, and when the connection ends during a command. After the time limit, the next call first takes the answer to that command, so a repeated step does not run twice.

**What a hostile page can still do.** Settings > Agents says this in short.

- Change something with a GET, also as it opens. Read the data that the agent puts in an address.
- Send on a WebSocket, WebTransport or WebRTC connection that is already open, on each new WebRTC connection, and on connections of its shared and service workers. WebTransport of other workers is open too.
- Send while the agent types, on a site with permission for ordinary requests or on an open connection.
- Wait. An action that starts later than 5 seconds after the agent's step, or as the page opens, is not the agent's step. The same is true for a `fetchLater()` that leaves later, for example with the next address.
- Lie in a visible label, and send to its own site under that label, on a site with permission for ordinary requests. Put `_method=delete` in the body of a POST: the question says "send or change".
- React to a click with a handler on a part of the page around the control. Open reads the control, not the handlers.
- Tell another tab of the same site (`BroadcastChannel`), which then sends.
- Get up to 3 requests to one site out of one approved step.
- Send from a shared worker that ran before the agent got more than Read. Chromium cannot give it the guard later.
- Copy a password into page text, or into a field that Open has no reason to hide.

In the other direction, a service worker serves all tabs of its site. Open can then ask about, or block, a request that the person caused in their own tab, within the same 5 seconds.

**Until this passes in a real build**, the browser gives no agent more than Read. The prompt and Settings offer only Off and Read, and every other command gets `read_only`. The feature `OpenAgentActions` (off) opens the other levels for the test flows. With it off, a stored higher level works as Read. Open stores it as Read when that agent connects.
