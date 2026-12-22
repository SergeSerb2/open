package main

import "fmt"

// A fault is a code for programs and a next step for the agent. Both backends
// return codes only. The detail never holds page data unless it is marked.
type fault struct {
	code, detail string
	page         string // What changed on the page, for the agent.
}

func (f fault) Error() string { return f.code }

var (
	errPage      = fault{code: "page_unavailable"}
	errFolder    = fault{code: "unsafe_folder"}
	errTimeout   = fault{code: "timeout"}
	errCancelled = fault{code: "cancelled"} // Nobody reads the result of this call.
)

var nextStep = map[string]string{
	"allowed_now":         "The earlier step is done now. This call did nothing more. Do not repeat the earlier step.",
	"asked_too_often":     "This step made the page send too many different requests, so Open stopped it. Tell the person, and let them do it.",
	"blocked_url":         "Only http and https addresses without a user name can open.",
	"browser_unavailable": "The browser stopped. Start again with open.",
	"cover_lost":          "The page changed a password, code or card field while Open took the picture, so there is no picture. Use read.",
	"covered":             "Another element is on top. Close the dialog or banner, then try again.",
	"dialog_open":         "The page shows a dialog. Ask the person to answer it in the tab.",
	"disabled":            "The control is disabled or read-only. It can depend on another field.",
	"download_failed":     "The click started no download, or it stopped. Read the page and check the link.",
	"download_held":       "Open holds this file because it can be harmful. Only the person can keep it, in Open's downloads.",
	"hidden":              "The control is not visible. It can need a menu or tab to open first.",
	"invalid_arguments":   "Check the arguments against the tool schema.",
	"invalid_offset":      "There is less now. Start again without after.",
	"navigation_failed":   "The page did not load. Check the address.",
	"needs_full":          "This needs the level Full. The person can change it in Settings > Agents.",
	"needs_interact":      "The person allowed reading only. They can change it in Settings > Agents.",
	"no_answer":           "The person did not answer, so this did not happen. Ask them before you try again.",
	"no_control":          "No control has exactly this name. Use a ref such as @3.",
	"no_files":            "No file is available. Start open-agent with --file PATH for each file the page may get.",
	"no_history":          "There is no page in that direction.",
	"no_option":           "No enabled option has that label. Read with the ref of the field to see all options.",
	"no_page_tool":        "The page has no such tool now. Call site without a tool to list them.",
	"no_tab":              "That tab is closed or not yours. Call tabs, or open an address.",
	"no_window":           "Open has no window. Ask the person to open one.",
	"not_a_file_field":    "Use the reference of the file field.",
	"not_allowed":         "The person did not allow this agent. They can change it in Settings > Agents. Do not ask again.",
	"not_asking":          "Open does not ask about new programs now. The person can turn this on in Settings > Agents.",
	"not_picked":          "The person picked no file. Ask them before you try again.",
	"not_running":         "Open is not running. Ask the person to start it.",
	"open_first":          "No page is chosen. Call open, or read with a tab from tabs.",
	"page_tool_failed":    "The page's tool reported an error.",
	"page_unavailable":    "The page changed or cannot be read. Try again.",
	"paused":              "The person took over this tab. Wait until they press Continue in the sidebar.",
	"protected_field":     "Agents cannot read or fill password, one-time code and card fields. Ask the person to fill it in the tab.",
	"read_only":           "Agents can only read in this version of Open. Ask the person to do this step in the tab.",
	"refused":             "The person said no, so this did not happen. Do not try it another way. Tell them.",
	"several_controls":    "Use the ref.",
	"sidebar_locked":      "Open cannot add a Space for you now. The sidebar tells the person why. Ask them to look there.",
	"space_locked":        "Your Space is locked. Ask the person to unlock it.",
	"stale_ref":           "That control changed or is gone. Use a new ref from the page.",
	"stopped":             "The person stopped this agent, or Open closed. Do not continue until they ask you to.",
	"timeout":             "The browser did not answer in time. A page can still be loading, and the step can still have happened. Read the page before you repeat it.",
	"unsafe_folder":       "Other users of this computer can open the folder of the connection. Ask the person to check it: ~/.open-agent or OPEN_AGENT_DIR.",
	"unsupported_page":    "Only http and https pages can be read.",
	"use_download":        "This link downloads a file. Click it with how: save.",
	"use_select":          "This is a list. Use fill with the option's label.",
	"use_upload":          "This is a file field. Use upload.",
	"wait_timeout":        "It did not happen in time.",
	"waiting_for_person":  "Open waits for the person. Ask them to answer in Open, and stop until they tell you.",
	"wrong_control":       "This tool does not fit that control. Click it, then choose from what opens.",
}

func (f fault) explain() string {
	text := nextStep[f.code]
	if f.detail != "" {
		text = f.detail + " " + text
	}
	text = fmt.Sprintf("%s: %s", f.code, text)
	if f.page != "" {
		text += "\nThe page now:\n" + f.page
	}
	return text
}
