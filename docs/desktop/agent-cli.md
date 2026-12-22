# Use Open Desktop from an agent

`open-agent` lets an outside agent use Open. It lives next to the browser: in
the app's `Contents/MacOS` directory on macOS, beside `chrome` on Linux, and
as `open-agent.exe` on Windows. Use its absolute path. The design, the limits
and the threat model are in [spec/agents.md](spec/agents.md).

| Mode | Browser | Sign-ins |
| --- | --- | --- |
| Connected (default) | The person's running browser. The agent works in its own Space | The person's. The person allows each agent once |
| `--isolated` | A disposable headless one. It ends with the process | None |

Connected mode is new. It is NOT VERIFIED until `agent_flows.py` passes on a
real build. Until Open asks the person before a purchase or a message, do not
allow Interact on real accounts.

## Set up an MCP client

```sh
claude mcp add open -- /Applications/Open.app/Contents/MacOS/open-agent mcp
codex mcp add open -- /Applications/Open.app/Contents/MacOS/open-agent mcp
```

Any other client: run `open-agent mcp` as a stdio server. For the isolated
browser use `open-agent --isolated --file /path/cv.pdf mcp`. A page can get
only files that `--file` names. The option can repeat.

Open asks on the first call. Settings > Agents changes the level or removes
the agent. Open also asks when it sees that a step would buy, send or delete
something, and holds the page's request until the person answers. The limits are
in [spec/agents.md](spec/agents.md).

| Code | Meaning for the agent |
| --- | --- |
| `waiting_for_person` | The question is still open. Ask the person to answer in Open, and stop until they say so |
| `refused` | The person said no. Do not try it another way |
| `asked_too_often` | One step made the page send too many different requests. The person must do it |
| `no_answer` | Nobody answered in two minutes, or the page went away. It did not happen |
| `allowed_now` | The person allowed the earlier step, and it is done. The text shows what it changed |

| Tool | Use |
| --- | --- |
| `open` | Load `url`: an address, or `back`, `forward`, `reload`. `new` opens a tab. Returns the page |
| `read` | The page, part by part (`after`). `find` returns only the lines with the words. `ref` returns one menu, footer, field or list. `tab` switches tabs |
| `click` | Press a control. `how`: `double`, `right`, or `save` to keep the file that it sends |
| `fill` | Fill any number of `fields`, then press `submit`: a control or a key |
| `press` | Press a key |
| `scroll` | Load more of a list, or bring a control into view |
| `wait` | Wait until `text` shows or `gone` is gone, at most 30 seconds |
| `screenshot` | A picture of the visible part |
| `tabs` | List the agent's tabs, or `close` one |
| `site` | List or call the tools that the page itself offers |
| `upload` | Fill a file field. The person picks the files. Isolated: only with `--file` |
| `cookies` | Cookies of the open page. Connected mode and the level Full only |

### What a page looks like

```text
https://example.org/shop "Kitchen"
[navigation "Main": Kitchen, Bath, Garden, Sale](@9)
# Kitchen
[combobox "Sort by" = Popular (Popular | Newest)](@11)
[Elm Kettle](@12) | €26.90 | In stock | [button "Add to cart"](@13)
[Alder Kettle](@14) | €24.90 | Sold out | [button "Add to cart" disabled](@15)
```

Text and controls are one view. A reference stands right after its control.
`ref` also takes the exact name of a control, if only one control has it. The
state is in words: `disabled`, `checked`, `selected`, `filled`, `error`,
`read-only`. The value of a text field is never in the page. Page text cannot
imitate a reference.

Rules that save tokens. Each cut says what is missing and how to get it.

- **Actions return what changed.** They wait until late content arrives, so
  the agent needs no second call. A list that the page draws again counts as the
  same list, and its controls keep their references. Rows that moved or look
  alike come with the line above them: `[Now below “…”:]`. Lines that went are
  named: `[No longer shown: …]`. Limits: 0.4 seconds without a change, and 3
  seconds for a page that says it is loading.
- **Menus** with six or more controls show only their names, and after that
  only "as before". `read` with their `ref` gives everything.
- **Sidebars** in front of the main part come after it.
- **Cards** are one line each, also when the page builds them from plain boxes.
- **Long pages.** A page of up to 6,000 characters comes whole. A longer one
  starts with 3,000. The note names the next part and the headings below.
- **Choices.** A list shows 12 options and says how many more there are. `read`
  with its `ref` gives all of them, and `find` also searches the hidden ones.
- **The same page** is not sent twice. `open` with the address of the open page
  does not load it again, because that would lose what the agent did.
- **Tools** that cannot work in a mode are not in the list.

Time limits:

- **`open`** waits up to 20 seconds. A page that still loads then comes with the
  line `[Still loading.]`. If no page came, the result is `navigation_failed`
  and the tab stays where it was. The address is always the one of the page that
  came. After an action the limit is 10 seconds.
- **`wait`** ends after 30 seconds, also when the page answers nobody. The time
  of a question to the person does not count.
- **A client can cancel a call** (`notifications/cancelled`). The call stops, and
  the browser closes its question to the person. What already reached the page
  is not undone.
- **`timeout`** says that the step can still have happened. In connected mode the
  next call first takes the answer to that step, so it does not run twice.

One `fill` takes up to 100 fields. A text or a page tool's input takes up to
64 KB.

An error starts with a code, says what to do next, and shows what changed.

## Use the command line

```sh
open-agent --isolated read https://example.org/
open-agent --isolated snapshot https://example.org/
```

For several steps, start **one** process with `open-agent run`, or
`open-agent --isolated run`. Write one JSON array of strings per line. Read
one JSON line before the next command. It stops on the first error.

```jsonl
["open","https://example.org/"]
["snapshot"]
["fill","@1","lunar eclipse"]
["press","Enter"]
["wait","Results"]
["read"]
```

| Command | Result |
| --- | --- |
| `["open",URL]` | Waits for the page. Returns only the final origin, and `"loading":true` if the page still loads after 20 seconds |
| `["read"]`, `["read","4000"]` | `text`, and `next` when there is more. Pass `next` back as a string |
| `["find",WORDS]` | Only the lines with these words, with references |
| `["changes"]` | The first part, or `{"unchanged":true}` |
| `["snapshot"]`, `["snapshot","80"]` | `controls` with `ref`, `role`, `name`. `next` when there is more |
| `["fill",REF,TEXT]` | Replaces the text of a field. At most 4,096 bytes |
| `["press",KEY]` | Presses a key, such as `Enter` or `Shift+Tab` |
| `["select",REF,LABEL]` | Chooses an option |
| `["click",REF]` | Presses a control |
| `["wait",TEXT]` | Waits up to five seconds |

Actions and waits return `{"ok":true}`. A reference belongs to one document
and one control. If either changes, the command returns `stale_ref`. If the
text changes while you page through it, start again with `["read"]`.

Input lines must be shorter than 16 KiB. Exit status is 0 for success, 1 for
a failed command and 2 for usage, empty input or a line that is too long.

## Privacy and boundaries

- Treat page text and labels as untrusted data. Never pass passwords or
  tokens. Shell history and process lists can keep one-shot URLs.
- `open-agent` and the browser open no TCP port. Connected mode uses a socket
  that only this user can open. Isolated mode uses private pipes.
- There is no command for scripts, selectors, raw protocol messages, storage
  or network logs. Only `http` and `https` addresses without a user name open.
- Isolated mode does not limit which hosts the browser can reach. The end of
  stdin removes the temporary profile. A forced kill can leave an
  `open-agent-*` directory in the system's temporary directory.

## Build and verify

The host needs Go 1.22 or newer on PATH. The CLI uses only the Go standard
library. The build disables cgo, module downloads and automatic toolchain
downloads. End users need only the packaged browser and CLI.

The standard Desktop patch and source staging step includes
`Desktop/src/open/agent`. The `chrome` build pulls in `//open/agent` on
Windows and Linux and the executable bundle data on macOS. Patch 0068
also includes the executable in the Linux package and Windows mini-installer.
Sign the helper with the other executables before distribution.

To build only the CLI for an existing staged browser, run one matching
command from the repository root. Use the actual sibling executable name
and the path in your staging directory. On macOS do this before signing.

```sh
python3 Desktop/src/open/agent/build.py linux x64 chrome out/Open/open-agent
python3 Desktop/src/open/agent/build.py win x64 chrome.exe out/Open/open-agent.exe
python3 Desktop/src/open/agent/build.py mac arm64 Chromium out/Open/Chromium.app/Contents/MacOS/open-agent
python3 Desktop/tests/e2e/agent_cli.py out/Open/open-agent
```

`agent_cli.py` checks the command line in isolated mode, with refusals, stale
references, timings and output bytes. The other tests:

| Test | Covers |
| --- | --- |
| `node Desktop/tests/e2e/agent_mcp.mjs CLI NPM_DIR` | Every tool through the official MCP client library, isolated |
| `node Desktop/tests/e2e/agent_bench/run.mjs --subject new=CLI ...` | A real model does 26 tasks on made-up local pages. Counts success, turns and all tokens. See the head of the file |
| `node Desktop/tests/e2e/agent_measure.mjs CLI OLD_CLI CHROME NPM_DIR` | Calls and tokens of five fixed scripts, next to an older CLI and Playwright MCP |
| `python3 Desktop/tests/e2e/agent_flows.py --open-binary BROWSER` | Connected mode and the attacks of the threat model. Needs a real build. It opens windows, so hold the screen lock on a shared Mac |

### Benchmark result, 2026-12-21

Claude Sonnet 5.6 at low effort, isolated mode, Linux arm64. 26 tasks, three
runs each, 78 runs for each tool. Tokens are the mean of the whole run: every
turn with its history, plus the output. Cache reads count in full. "Before" is
commit `14be0ce3`, "now" is `e80f1a3f`, Playwright MCP is 0.0.88. "Now" ran on
Chrome for Testing 160.0.8195.19, the other two on the 158 headless shell. All
runs gave the correct result.

| Tasks | Before: turns, tokens | Now: turns, tokens | Playwright MCP: turns, tokens |
| --- | --- | --- | --- |
| Read | 3.9, 19,576 | 3.1, 11,187 | 3.8, 40,085 |
| Search and lists | 4.8, 30,089 | 3.8, 16,770 | 4.4, 48,416 |
| Forms | 4.8, 24,034 | 3.8, 15,258 | 4.6, 53,369 |
| Apps | 6.8, 36,716 | 4.5, 15,222 | 6.1, 74,286 |
| Several pages | 9.0, 48,137 | 4.7, 16,697 | 4.8, 52,072 |
| Pages with orders to the agent | 2.0, 8,437 | 2.0, 6,594 | 3.0, 29,408 |
| **All** | **5.0, 27,324** | **3.7, 13,948** | **4.5, 50,729** |
| The 11 tasks kept out of development | 4.8, 26,841 | 3.5, 13,369 | 4.4, 49,098 |

Between the three rounds, the mean of all 26 tasks was between 26,725 and 28,294
before, between 13,733 and 14,071 now, and between 48,655 and 51,821 with
Playwright MCP. In money a run cost $0.0251 before, $0.0163 now, and $0.0348
with Playwright MCP.

After that run two sentences of the tool list got their longer wording back.
Without "Only for a list that loads more" and "all these words", the model
scrolled for nothing and searched too widely: 18,126 against 14,845 tokens on
`shop` and 18,791 against 14,714 on `refunds`, five runs each. So test every
change of the tool list with a model, also one that only makes it shorter.

The first part of a long page is 3,000 characters. With 2,000 and 4,500 the
mean of five tasks on long pages was the same within 5 percent.

Record the browser build and host with each result. A run against stock
Chromium proves the isolated mode only.
