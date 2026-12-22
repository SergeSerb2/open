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
| Malicious program of the same user | Opens the socket and claims to be "Claude Code" | The prompt shows the claimed name **and** the program path from the system. A known name needs its key | It can read the key file or start the real agent. A browser cannot stop software that runs as the person |
| Other user | Opens the socket | Folder 0700, socket 0600, user check | — |
| Confused agent | Wrong tab, old control | Space check on each command. A reference belongs to one document and one control. When the page draws the same row again, the new control takes the reference over, but never one of another row that looks alike | Wrong but allowed actions in its Space |

Never available: saved passwords, password field values, private windows, the Keychain, other profiles, locked Spaces, Essentials, `chrome:` and `file:` pages.

## Pairing

1. `open-agent` sends the client's name, and its key if it has one. The profile keeps a SHA-256 of the key.
2. Without a valid key, a native prompt names the client and its program. The person picks Read (selected first), Interact or Full and presses Allow, or Don't Allow. Return does not allow. One prompt shows at a time. After Don't Allow, the name stays Off until the person changes it in Settings.
3. The browser sends the new key once. `open-agent` keeps it in `~/.open-agent/keys.json` (0600).
4. Settings > Agents lists each agent with level, last use and Remove. A new level works at once with the same key. Off and Remove end control at once.

The socket is `~/.open-agent/socket`, or `agent/socket` in the folder of `--user-data-dir`. Windows uses a named pipe for this user only.

## Levels and scope

| Level | Adds |
| --- | --- |
| Off | Nothing. Default |
| Read | Open and close tabs in its Space. Read, snapshot, scroll, wait, screenshot |
| Interact | Click, type, select, download, upload, page tools |
| Full | All unlocked Spaces of this profile. Cookies of the open page |

Read is not harmless: the agent opens addresses with the person's sign-ins, and an address can carry data out or change something on a bad site.

- The agent gets one Space, named after it, with the person's sign-ins. The person hands over a tab by moving it there, and takes it back by moving it out. New tabs and pop-ups of an agent's tab stay in the agent's Space, behind the person's tab. Little windows, unsynced windows and Peek are out of scope.
- The Space shows the agent's name and **Stop**, and marks the tab in use. Stop ends the running command and voids the key, so the next connection asks again.
- **Take over:** a real click or key in a controlled tab pauses every agent there until the person presses **Continue**. The state belongs to the tab, so a second connection or a restart does not undo it.

## Tools

`open` · `read` · `click` · `fill` · `press` · `scroll` · `wait` · `screenshot` · `tabs` · `site` (the page's own tools) · `upload` · `cookies`

- A page is one text with its controls in it. It comes from the accessibility tree, with frames and shadow roots. Actions return what changed. Each cut says what is missing. Details: [agent-cli.md](../agent-cli.md).
- `fill` sends one browser command for each field and one for the submit, so every rule of the browser sees every step.
- `upload` opens the system dialog, which names the agent and the site. The person picks. The agent learns only file names.
- Every error names the next step.

**Page tools (WebMCP).** Chromium 160.0.8195.19 contains `document.modelContext`, but it is off by default (Blink status `experimental`, origin trial). `site` lists tools under the origin that the browser reads from the frame. A page's hints can add a prompt, never remove one.

## Approval for buying, sending and deleting (for review, not built)

The browser stops the action **before** it leaves and asks the person. The rules hold at every level.

1. **Control.** Before a click or Enter, the browser reads the target. It asks when the target submits a form (except a GET search without password or card field), or when its label, link or `formaction` says buy, pay, order, send, post, publish, delete, transfer or similar (a word list per language).
2. **Effect.** For 5 seconds after agent input, the first POST, PUT, PATCH or DELETE request from that tab, or from a tab it opened, waits for approval. This finds icons without labels and script-only buttons. "Allow" covers one action. The person can choose "Allow ordinary requests on this site for this session". Rule 1 and DELETE still ask.
3. **Browser actions.** Payment sheets, passkeys, permission prompts, file dialogs, `confirm()` and external apps always belong to the person.
4. **Page tools.** Each call asks, unless the person allowed that tool on that site for the session. `consequential` always asks.

The prompt is native. It names the agent, the site and the action, quotes the control's label as page text and lists the form's field names, not values. Don't Allow is the default. It ignores input for 500 ms. It closes as "no" after two minutes, on navigation and on Stop.

**What this cannot detect.** A GET that changes something. A message on a WebSocket that was already open (many chat apps), when the label gives no hint. An editor that saves or shares while the agent types. An action that the page starts later than 5 seconds. A page that lies about a label and uses GET. Data that the agent puts in a URL. A browser cannot recognize every purchase or message.

**Until this exists**, the browser cancels each form submission in a controlled tab and in tabs that it opened, except from localhost to localhost, and refuses page tools in the same way. This does **not** stop a button that sends with `fetch`. Do not give Interact on real accounts before the approval step ships.
