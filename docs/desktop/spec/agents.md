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
| | Turns a password field into text | Snapshots hold no field values. A field that was ever a password field gives nothing. Password fill and autofill are off in a controlled tab | A site that copies a password into page text |
| Malicious program of the same user | Opens the socket and claims to be "Claude Code" | The prompt shows the claimed name **and** the program path from the system. A known name without its key is a new program | It can read the key file or start the real agent. A browser cannot stop software that runs as the person |
| Other user | Opens the socket | Folder 0700, socket 0600, user check | — |
| | Asks again and again until the person gives in | A refused program is blocked. After two refusals in ten minutes, Open shows no new connection prompts | — |
| Confused agent | Wrong tab, old control | Space check on each command. A reference belongs to one document and one control. When the page draws the same row again, the new control takes the reference over, but never one of another row that looks alike | Wrong but allowed actions in its Space |

Never available: saved passwords, password field values, private windows, the Keychain, other profiles, locked Spaces, Essentials, `chrome:` and `file:` pages.

## Pairing

The key is the identity. The name is only text.

1. `open-agent` sends the client's name, and its key if it has one. The profile keeps a SHA-256 of the key.
2. Without a valid key, a native prompt names the client and its program. Read is selected and Don't Allow is the default button. One prompt shows at a time.
3. If the name, or a look-alike of it, belongs to an agent already, the title is "Another program calls itself “…”. Let it use Open?". The program becomes a separate agent, "Name (2)". No answer changes the first agent.
4. After Don't Allow, the program (its path and the path of its parent) is blocked until the person presses Unblock in Settings. After two refusals in ten minutes from any programs, new programs get no prompt until the person presses Ask Again in Settings.
5. The browser sends the new key once. `open-agent` adds it as one line to `~/.open-agent/keys.jsonl` (0600). Each profile gives its own key, so a name can have several, and `hello` sends the newest 16. `open-agent` sends no key if another user owns the folder or can open it.
6. Settings > Agents lists each agent with level, last use and Remove. A new level works at once. Off and Remove end control at once. After Stop, the same agent needs a new Allow.

The socket is `~/.open-agent/socket`, or `agent/socket` in the folder of `--user-data-dir`. Windows uses a named pipe for this user only.

## Levels and scope

| Level | Adds |
| --- | --- |
| Off | Nothing. Default |
| Read | Open and close tabs in its Space. Read, scroll, wait, screenshot |
| Interact | Click, type, select, download, upload, page tools |
| Full | All unlocked Spaces of this profile. Cookies of the open page |

Read is not harmless: the agent opens addresses with the person's sign-ins, and an address can carry data out or change something on a bad site.

- The agent gets one Space, named after it, with the person's sign-ins. The person hands over a tab by moving it there, and takes it back by moving it out. New tabs and pop-ups of an agent's tab stay in the agent's Space, behind the person's tab. Little windows, unsynced windows and Peek are out of scope.
- The Space shows the agent's name and **Stop**, and marks the tab in use. Stop ends the running command and refuses all that waits. The next connection asks again.
- **Take over:** a real click or key in a controlled tab pauses every agent there until the person presses **Continue**. The state belongs to the tab, so a second connection or a restart does not undo it.

## Tools

`open` · `read` · `click` · `fill` · `press` · `scroll` · `wait` · `screenshot` · `tabs` · `site` (the page's own tools) · `upload` · `cookies`

- A page is one text with its controls in it. It comes from the accessibility tree, with frames and shadow roots. Actions return what changed. Each cut says what is missing. Details: [agent-cli.md](../agent-cli.md).
- `fill` sends one browser command for each field and one for the submit, so every rule of the browser sees every step.
- `upload` opens the system dialog, which names the agent and the site. The person picks. The agent learns only file names.
- Every error names the next step.

**Page tools (WebMCP).** Chromium 160.0.8195.19 contains `document.modelContext`, off by default. Patch 0119 lets the browser turn it on for one document, in the same way as Chromium does for shared workers and direct sockets. `Control::ReadyToCommitNavigation` does this only in tabs that an agent controls. The person's own tabs do not have it. The patch removes the origin trial, so a site cannot turn it on with a token. A tab that the person hands over gets it with its next page. `site` lists tools under the origin that the browser reads from the frame.

## Approval for buying, sending and deleting

The browser asks the person before the action happens. The rules hold at every level, also for a program that skips `open-agent`.

1. **Control** (`page.cc`, `words.cc`). Before each click, choice and Enter, the browser reads the target twice: before the question and again after Allow. If something changed, it asks again. It asks each time when
   - a name of the control says pay, send, delete, confirm or similar. The lists cover English, French, Spanish, German, Portuguese, Italian, Punjabi, Hindi, Chinese, Japanese and Korean;
   - it submits a form, except a GET form without password or card fields and with an ordinary button;
   - it is Enter in an editor that is not a search field and not in such a GET form. This covers chats on a WebSocket;
   - it is Delete or Backspace outside an editor;
   - the path of its link says delete, unsubscribe or similar.

   Filling a form does not ask: a text field, and a check box, radio button or list in a form that has a submit button. The submit asks, and it judges the options that the agent chose. So one `fill` with `submit` gives one question. What the page itself sends before the submit waits under rule 2, and one Yes covers the fields that follow at once.
2. **Effect** (`guard.cc`). For 5 seconds after agent input, each POST, PUT, PATCH and DELETE waits in the browser process: requests of all frames and workers of the tab, form posts, and the same from tabs that it opened. Requests of shared and service workers count when the worker's site is open in the tab. The waiting request is only the two ends of its pipes. If its frame, tab or worker goes away, it cannot start. `sendBeacon` and `<a ping>` pass.
3. **Browser actions.** Payment sheets, passkeys, permission prompts, file dialogs, `confirm()` and external apps always belong to the person.
4. **Page tools.** Each call asks, unless the person allowed that tool on that site for the session. A tool that says it is `consequential` always asks.

"Allow ordinary requests on this site for this session" covers rule 2 only, for one origin, one agent and one connection. It never covers rule 1, DELETE, or a control that Open cannot judge (no name, only an icon, a language without a list).

**The question** is a native window dialog. It names the agent, the control, the site and the reason. It shows the text that the agent typed, the amount near the control, where the form goes and the names of its fields, if there are any. Don't Allow is the default. It ignores input for the first moment and while something covers it, and it closes floating video windows. The page and the agent have no way to read it or press it. It closes as "no" after two minutes, on Stop, on take-over and when the page goes away.

**After No**, the agent gets `refused` with the order not to try another way. Later requests to the same address in that tab wait for the person too, at any time. When the page itself goes away, the agent gets `no_answer`, and nothing counts as refused.

**While the person decides**, the agent's call waits. Clients give up on a call after about a minute, so it ends after 45 seconds with `waiting_for_person`. This tells the agent to stop until the person says so. The next call returns what the earlier step changed. It does not act, so nothing happens twice.

**When the client cancels the call**, `open-agent` sends `{"id": N, "cmd": "cancel"}` for the running command. The browser ends the command, closes its question and refuses the requests that waited. It allows nothing and does not undo what already reached the page. The same happens after the time limit of a command. Then the next call first takes the answer to that command, so a repeated step does not run twice.

**What Open cannot see.** Settings > Agents says this in one sentence.

- A GET that changes something, also when a page does it as it opens, or behind a false label. Data that the agent puts in an address.
- A message on a WebSocket that is already open, when the name of the control gives no hint.
- An editor that saves or shares while the agent types, on a site with permission for ordinary requests or over a WebSocket.
- An action that the page starts later than 5 seconds after the agent's step, or as it opens an address.
- Data in `sendBeacon` or a ping.
- Another tab of the same site that hears from the agent's tab (`BroadcastChannel`). A worker that ran before the first agent connected.

In the other direction, a service worker serves all tabs of its site. Open can then ask about a request that the person caused in their own tab, within the same 5 seconds.

**Until this passes in a real build**, the browser gives no agent more than Read. The prompt and Settings offer only Off and Read, and every other command gets `read_only`. The feature `OpenAgentActions` (off) opens the other levels for the test flows. With it off, a stored higher level becomes Read for good.
