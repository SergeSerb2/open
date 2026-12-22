# Agents

Outside agents (Claude Code, Codex, any MCP client) use the person's running browser. There is no chat and no AI service in Open. Decisions 29 and 30.

## Shape

`agent client → stdio → open-agent mcp → local socket → browser`

- **`open-agent`** (Go, standard library only) has the tools, references, paging, "changed since" and output size. It has one tool layer and two backends for the same small command set. *Isolated* starts a disposable headless browser on a private DevTools pipe. *Connected* sends the commands to the running browser.
- **The browser** (`src/open/agents`) checks every connected command. A program can skip `open-agent` and write to the socket itself, so no rule lives in `open-agent`. The socket takes tool-level commands only: no script, selector, DevTools message or file path. The browser runs them with an in-process DevTools client on one tab. There is no TCP or debugging port.
- Input goes in at the page's own render widget as trusted input, marked as injected. It carries no native key code, so an unhandled key never reaches a browser shortcut. It cannot reach a prompt, a menu or the sidebar. Exception: a `<select>` is set by script, because its list is a system menu.

## Threats

| Attacker | Can do | Defense | What stays open |
| --- | --- | --- | --- |
| Malicious page | Put orders to the agent in text, labels, page tools | Results are marked as page data. No page text sets a level, a Space or an approval. Page tools never join the tool list | The agent can still believe the page, within its level and Space |
| | Turn a password field into text, or show it to the accessibility tree | The browser drops all text-field values from snapshots. A field that was ever a password field gives nothing. Password fill and autofill are off in a controlled tab | A site that copies a password into plain page text, or a screenshot of one it shows |
| Malicious local program, same user | Open the socket and claim to be "Claude Code" | A new name needs the prompt. The prompt shows the claimed name **and** the program path that the browser read from the system. A known agent needs its key | It can read the key file, or start the real agent. A browser cannot stop software that runs as the person. The visible Space, marker and Stop limit it |
| Another user on the computer | Open the socket | Folder mode 0700, socket 0600, peer user check | — |
| Confused agent | Act in the wrong tab, on an old control | Space scope on each command. References are tied to one document and one control, and expire | Wrong but allowed actions in its Space |

Never available, at any level: saved passwords, password field values, private windows, the Keychain, other profiles, locked Spaces, Essentials of the person, browser pages (`chrome:`), `file:`.

## Pairing

1. `open-agent` sends the client's name, and its key if it has one. The browser keeps only a SHA-256 of each key, in the profile's `open.agents`.
2. No key: a native prompt names the client and shows the program path. The person picks Read, Interact or Full, or **Don't Allow**. Return does not allow. Only one prompt shows at a time. After Don't Allow, that name gets no new prompt until the person changes it in Settings.
3. The browser sends the new key once. `open-agent` keeps it in `~/.open-agent/keys.json` (0600).
4. Settings > Agents lists each agent with level, last use and Remove. Remove ends control at once and voids the key.

**Socket.** `~/.open-agent/socket`, or `agent/socket` in the folder given with `--user-data-dir`, so a test browser never takes over the person's socket. Windows uses a named pipe for this user only. `OPEN_AGENT_DIR` points `open-agent` to another folder.

## Levels and scope

| Level | Adds |
| --- | --- |
| Off | Nothing. Default |
| Read | Open pages, read, snapshot, scroll, wait, screenshot, close its own tabs |
| Interact | Click, type, select, upload, download, page tools |
| Full | All unlocked Spaces of this profile. Cookies of the open page |

- The agent gets one Space, named after it, with the normal sign-ins. A tab is in scope when it is in that Space now. The person hands over a tab when they move it there, and takes it back when they move it out. Little windows, unsynced windows and Peek are out of scope. A new tab or pop-up from an agent tab stays in the agent's Space.
- The sidebar marks the Space with the agent's name, marks the tab in use, and shows **Stop**. Stop ends all sessions of that agent, fails the running command, and the next connection needs the prompt again.
- **Take over:** a real click or key in a controlled tab pauses the agent there until the person presses **Continue**.

## Tools

`tabs` list or close · `open` go to a URL, back, forward, reload · `read` page text, or one field · `snapshot` controls with references · `click` · `type` text or a key · `select` · `scroll` · `wait` text appears or goes · `screenshot` · `download` · `upload` · `site` list or call the page's own tools · `cookies` (Full)

- `read` and `snapshot` take `after` (next part) and `changed` (only lines that differ since the last call). Both come from the accessibility tree and cover frames and shadow roots. `click`, `type`, `select` and `open` take `then: "read"` or `"snapshot"`, which saves a call.
- `upload` opens the system file dialog. The person picks. The agent learns only the file names. In isolated mode, only files given with `--file` exist.
- Every error names the next step, for example `stale_ref: @4 changed. Call snapshot, then use the new reference.`

**Page tools (WebMCP).** Chromium 160.0.8195.19 has `document.modelContext`, but it is off by default: Blink status `experimental`, open only with an origin-trial token. The base feature is only a kill switch. `site` lists tools under the origin that the browser reads from the frame. The hints `readOnly` and `consequential` are claims of the page: they can add a prompt, never remove one.

## Approval for buying, sending and deleting (for review, not built)

Any of these stops the action **before** it leaves the browser and asks the person. The rules hold at every level.

1. **Control.** Before a click or Enter, the browser reads the target itself. It asks when the target submits a form (except a GET search form with no password or card field), when its form has card or password fields, or when its label, `formaction` or link says buy, pay, order, send, post, publish, delete, remove, transfer or similar (a word list per language).
2. **Effect.** In the 5 seconds after agent input, the first request from that tab with POST, PUT, PATCH or DELETE waits for approval. This finds icons without labels and script-only buttons. "Allow" covers one action. The person can choose "Allow ordinary requests on this site for this session"; rule 1 and DELETE still ask.
3. **Browser actions.** Payment sheets, passkeys, permission prompts, file dialogs, page `confirm()` dialogs and external apps always belong to the person.
4. **Page tools.** Each call asks, unless the person allowed that tool on that site for the session. `consequential` always asks.

The prompt is native. It names the agent, the site and the action, quotes the control's label as page text, and shows the form's field names. Don't Allow is the default. It ignores input for its first 500 ms. It closes as "no" after two minutes, on navigation and on Stop. The agent gets `not_approved` and must not retry.

**What this cannot detect.** A GET that changes something. Messages on a WebSocket that was already open (many chat apps) when the label gives no hint. Editors that save or share while the agent types. An action that the page starts later than the window. A page that lies about a label and uses GET. Data that the agent puts in a URL. A browser cannot recognize every purchase or message.

**Until this exists.** In a tab that an agent controls, the browser cancels each form submission by navigation, except to loopback hosts, at both Interact and Full. Page tools are refused in the same way. This does **not** stop a button that sends with `fetch`. Do not give Interact on real accounts before the approval step ships.
