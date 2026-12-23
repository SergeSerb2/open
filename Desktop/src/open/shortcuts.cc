#include "open/shortcuts.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace open_desktop {
namespace {

using Event = blink::WebInputEvent;
constexpr int kCtrl = Event::kControlKey;
constexpr int kAlt = Event::kAltKey;
constexpr int kShift = Event::kShiftKey;
#if BUILDFLAG(IS_MAC)
constexpr int kAccel = Event::kMetaKey;
constexpr int kSpace = kCtrl;
#else
constexpr int kAccel = kCtrl;
constexpr int kSpace = kAlt;
#endif

// Browser bindings, including alternate accelerators (spec/kbs.md).
constexpr Binding kBindings[] = {
    {"compact-mode-toggle", ui::VKEY_S, kAccel, "Toggle Compact Mode", "ask",
     false, 0},
    {"compact-mode-show-sidebar", ui::VKEY_S, kAccel | kAlt,
     "Toggle Floating Sidebar", "ask", false, 0},
    {"space-switch-1", ui::VKEY_1, kSpace, "Space Switch 1", "ask", false, 0},
    {"space-switch-2", ui::VKEY_2, kSpace, "Space Switch 2", "ask", false, 0},
    {"space-switch-3", ui::VKEY_3, kSpace, "Space Switch 3", "ask", false, 0},
    {"space-switch-4", ui::VKEY_4, kSpace, "Space Switch 4", "ask", false, 0},
    {"space-switch-5", ui::VKEY_5, kSpace, "Space Switch 5", "ask", false, 0},
    {"space-switch-6", ui::VKEY_6, kSpace, "Space Switch 6", "ask", false, 0},
    {"space-switch-7", ui::VKEY_7, kSpace, "Space Switch 7", "ask", false, 0},
    {"space-switch-8", ui::VKEY_8, kSpace, "Space Switch 8", "ask", false, 0},
    {"space-switch-9", ui::VKEY_9, kSpace, "Space Switch 9", "ask", false, 0},
    {"space-switch-10", ui::VKEY_0, kSpace, "Space Switch 10", "ask", false, 0},
    {"space-forward", ui::VKEY_RIGHT, kAccel | kAlt, "Space Forward", "website",
     false, 0},
    {"space-backward", ui::VKEY_LEFT, kAccel | kAlt, "Space Backward",
     "website", false, 0},
    {"space-create", ui::VKEY_UNKNOWN, 0, "Space Create", "ask", false, 0},
    {"close-all-unpinned-tabs", ui::VKEY_K, kAccel | kShift,
     "Close All Unpinned Tabs", "website", false, 0},
    {"split-view-grid", ui::VKEY_G, kAccel | kAlt, "Split View Grid", "ask",
     false, 0},
    {"split-view-vertical", ui::VKEY_V, kAccel | kAlt, "Split View Vertical",
     "ask", false, 0},
    {"split-view-horizontal", ui::VKEY_H, kAccel | kAlt,
     "Split View Horizontal", "ask", false, 0},
    {"split-view-unsplit", ui::VKEY_U, kAccel | kAlt, "Close Split View", "ask",
     false, 0},
    {"new-empty-split-view", ui::VKEY_8, kAccel | kShift,
     "New Empty Split View", "ask", false, 0},
    {"split-view-swap-next", ui::VKEY_UNKNOWN, 0, "Swap With Next Pane", "ask",
     false, 0},
    {"split-view-swap-previous", ui::VKEY_UNKNOWN, 0, "Swap With Previous Pane",
     "ask", false, 0},
    {"toggle-sidebar", ui::VKEY_UNKNOWN, 0, "Toggle Sidebar", "ask", false,
     IDC_TOGGLE_VERTICAL_TABS_COLLAPSE},
    {"library-toggle", ui::VKEY_L, kAccel | kShift, "Library Toggle", "website",
     false, 0},
    {"glance-expand", ui::VKEY_O, kAccel, "Peek Expand", "ask", false, 0},
    {"glance-split", ui::VKEY_UNKNOWN, 0, "Peek Split", "browser", false, 0},
    {"toggle-pin-tab", ui::VKEY_D, kAccel | kShift, "Pin Tab", "ask", false, 0},
    {"pinned-tab-reset-shortcut", ui::VKEY_UNKNOWN, 0, "Reset Pinned Tab",
     "ask", false, 0},
    {"duplicate-tab", ui::VKEY_UNKNOWN, 0, "Duplicate Tab", "ask", false, 0},
    {"rename-tab", ui::VKEY_UNKNOWN, 0, "Rename Tab", "ask", false, 0},
    {"new-unsynced-window", ui::VKEY_N, kAccel | kShift, "New Unsynced Window",
     "ask", false, 0},
#if BUILDFLAG(IS_MAC)
    {"new-little-window", ui::VKEY_N, kAccel | kAlt, "New Little Open Window",
     "ask", false, 0},
#else
    {"new-little-window", ui::VKEY_L, kAlt, "New Little Open Window", "ask",
     false, 0},
#endif
    {"copy-url", ui::VKEY_C, kAccel | kShift, "Copy URL", "browser", false, 0},
    {"copy-url-markdown", ui::VKEY_C, kAccel | kAlt | kShift,
     "Copy URL as Markdown", "browser", false, 0},
    {"close-tab", ui::VKEY_W, kAccel, "Close Tab", "browser", true,
     IDC_CLOSE_TAB},
    {"close-window", ui::VKEY_W, kAccel | kShift, "Close Window", "browser",
     true, IDC_CLOSE_WINDOW},
    {"new-tab", ui::VKEY_T, kAccel, "New Tab", "browser", true, 0},
#if BUILDFLAG(IS_MAC)
    {"back", ui::VKEY_OEM_4, kAccel, "Back", "browser", false, IDC_BACK},
    {"back", ui::VKEY_LEFT, kAccel, "Back", "website", false, IDC_BACK},
#else
    {"back", ui::VKEY_LEFT, kAlt, "Back", "browser", false, IDC_BACK},
#endif
#if BUILDFLAG(IS_MAC)
    {"forward", ui::VKEY_OEM_6, kAccel, "Forward", "browser", false,
     IDC_FORWARD},
    {"forward", ui::VKEY_RIGHT, kAccel, "Forward", "website", false,
     IDC_FORWARD},
#else
    {"forward", ui::VKEY_RIGHT, kAlt, "Forward", "browser", false, IDC_FORWARD},
#endif
    {"next-tab", ui::VKEY_TAB, kCtrl, "Next Tab", "ask", false, 0},
#if BUILDFLAG(IS_MAC)
    {"next-tab", ui::VKEY_DOWN, kAccel | kAlt, "Next Tab", "ask", false, 0},
#else
    {"next-tab", ui::VKEY_NEXT, kCtrl, "Next Tab", "ask", false, 0},
#endif
    {"previous-tab", ui::VKEY_TAB, kCtrl | kShift, "Previous Tab", "ask", false,
     0},
#if BUILDFLAG(IS_MAC)
    {"previous-tab", ui::VKEY_UP, kAccel | kAlt, "Previous Tab", "ask", false,
     0},
#else
    {"previous-tab", ui::VKEY_PRIOR, kCtrl, "Previous Tab", "ask", false, 0},
#endif
    {"openFileKb", ui::VKEY_UNKNOWN, 0, "Open File", "ask", false,
     IDC_OPEN_FILE},
    {"key_savePage", ui::VKEY_S, kAccel | kAlt | kShift, "Save Page", "website",
     false, IDC_SAVE_PAGE},
    {"key_newNavigator", ui::VKEY_N, kAccel, "New Window", "browser", true, 0},
    {"key_privatebrowsing", ui::VKEY_P, kAccel | kShift, "New Private Window",
     "browser", true, 0},
    {"key_restoreLastClosedTabOrWindowOrSession", ui::VKEY_T, kAccel | kShift,
     "Reopen Closed Tab", "browser", false, 0},
    {"focusURLBar", ui::VKEY_L, kAccel, "Focus Address Bar", "browser", false,
     0},
#if BUILDFLAG(IS_MAC)
    {"focusURLBar2", ui::VKEY_UNKNOWN, 0, "Focus Address Bar", "browser", false,
     0},
#else
    {"focusURLBar2", ui::VKEY_D, kAlt, "Focus Address Bar", "browser", false,
     0},
#endif
#if BUILDFLAG(IS_WIN)
    {"key_quitApplication", ui::VKEY_Q, kAccel | kShift, "Quit", "browser",
     true, IDC_EXIT},
#else
    {"key_quitApplication", ui::VKEY_Q, kAccel, "Quit", "browser", true,
     IDC_EXIT},
#endif
    {"key_find", ui::VKEY_F, kAccel, "Find", "website", false, 0},
    {"key_selectAll", ui::VKEY_A, kAccel, "Select All", "website", false, 0},
    {"key_reload", ui::VKEY_R, kAccel, "Reload", "website", false, 0},
    {"key_preferences", ui::VKEY_OEM_COMMA, kAccel, "Open Settings", "website",
     false, 0},
    {"addBookmarkAsKb", ui::VKEY_D, kAccel, "Bookmark This Page", "website",
     false, IDC_BOOKMARK_THIS_TAB},
#if BUILDFLAG(IS_LINUX)
    {"key_openAddons", ui::VKEY_F, kAccel | kShift, "Manage Extensions", "ask",
     false, 0},
#else
    {"key_openAddons", ui::VKEY_A, kAccel | kShift, "Manage Extensions", "ask",
     false, 0},
#endif
    {"printKb", ui::VKEY_P, kAccel, "Print", "website", false, 0},
    {"bookmarkAllTabsKb", ui::VKEY_UNKNOWN, 0, "Bookmark All Tabs", "ask",
     false, IDC_BOOKMARK_ALL_TABS},
    {"key_undoCloseWindow", ui::VKEY_UNKNOWN, 0, "Undo Close Window", "ask",
     false, IDC_RESTORE_TAB},
    {"key_reload2", ui::VKEY_F5, 0, "Reload", "website", false, IDC_RELOAD},
    {"key_reload_skip_cache", ui::VKEY_R, kAccel | kShift,
     "Reload Without Cache", "website", false, IDC_RELOAD_BYPASSING_CACHE},
    {"key_findAgain", ui::VKEY_G, kAccel, "Find Next", "website", false,
     IDC_FIND_NEXT},
    {"key_findAgain", ui::VKEY_F3, 0, "Find Next", "website", false,
     IDC_FIND_NEXT},
    {"key_findPrevious", ui::VKEY_G, kAccel | kShift, "Find Previous",
     "website", false, IDC_FIND_PREVIOUS},
    {"key_findPrevious", ui::VKEY_F3, kShift, "Find Previous", "website", false,
     IDC_FIND_PREVIOUS},
#if BUILDFLAG(IS_MAC)
    {"key_stop", ui::VKEY_OEM_PERIOD, kAccel, "Stop", "website", false,
     IDC_STOP},
#else
    {"key_stop", ui::VKEY_UNKNOWN, 0, "Stop", "website", false, IDC_STOP},
    {"key_reload_skip_cache", ui::VKEY_F5, kCtrl, "Reload Without Cache",
     "website", false, IDC_RELOAD_BYPASSING_CACHE},
#endif
};
}  // namespace

std::span<const Binding> RegisteredShortcuts() {
  return kBindings;
}

const Binding* FindShortcut(std::string_view action) {
  auto it = std::ranges::find(kBindings, action, &Binding::action);
  return it == std::end(kBindings) ? nullptr : &*it;
}

ui::Accelerator Binding::Key() const {
  int flags = ui::EF_NONE;
  for (auto [blink, native] :
       {std::pair(Event::kShiftKey, ui::EF_SHIFT_DOWN),
        std::pair(Event::kControlKey, ui::EF_CONTROL_DOWN),
        std::pair(Event::kAltKey, ui::EF_ALT_DOWN),
        std::pair(Event::kMetaKey, ui::EF_COMMAND_DOWN)}) {
    if (modifiers & blink)
      flags |= native;
  }
  return ui::Accelerator(static_cast<ui::KeyboardCode>(code), flags);
}

std::string Binding::Chord(bool display) const {
  if (!code)
    return {};
  std::string text;
#if BUILDFLAG(IS_MAC)
  if (modifiers & kAccel)
    text += display ? "Cmd+" : "Accel+";
  if (modifiers & kCtrl)
    text += "Ctrl+";
  if (modifiers & kAlt)
    text += display ? "Option+" : "Alt+";
#else
  if (modifiers & kCtrl)
    text += display || code == ui::VKEY_TAB || code == ui::VKEY_PRIOR ||
                    code == ui::VKEY_NEXT
                ? "Ctrl+"
                : "Accel+";
  if (modifiers & kAlt)
    text += "Alt+";
#endif
  if (modifiers & kShift)
    text += "Shift+";
  switch (code) {
    case ui::VKEY_LEFT:
      return text + "ArrowLeft";
    case ui::VKEY_RIGHT:
      return text + "ArrowRight";
    case ui::VKEY_UP:
      return text + "ArrowUp";
    case ui::VKEY_DOWN:
      return text + "ArrowDown";
    case ui::VKEY_TAB:
      return text + "Tab";
    case ui::VKEY_PRIOR:
      return text + "PageUp";
    case ui::VKEY_NEXT:
      return text + "PageDown";
    case ui::VKEY_HOME:
      return text + "Home";
    case ui::VKEY_END:
      return text + "End";
    case ui::VKEY_INSERT:
      return text + "Insert";
    case ui::VKEY_DELETE:
      return text + "Delete";
    case ui::VKEY_BACK:
      return text + "Backspace";
    case ui::VKEY_SPACE:
      return text + "Space";
    case ui::VKEY_RETURN:
      return text + "Enter";
    case ui::VKEY_F1:
      return text + "F1";
    case ui::VKEY_F2:
      return text + "F2";
    case ui::VKEY_F3:
      return text + "F3";
    case ui::VKEY_F4:
      return text + "F4";
    case ui::VKEY_F5:
      return text + "F5";
    case ui::VKEY_F6:
      return text + "F6";
    case ui::VKEY_F7:
      return text + "F7";
    case ui::VKEY_F8:
      return text + "F8";
    case ui::VKEY_F9:
      return text + "F9";
    case ui::VKEY_F10:
      return text + "F10";
    case ui::VKEY_F11:
      return text + "F11";
    case ui::VKEY_F12:
      return text + "F12";
    case ui::VKEY_OEM_4:
      return text + "[";
    case ui::VKEY_OEM_6:
      return text + "]";
    case ui::VKEY_OEM_COMMA:
      return text + ",";
    case ui::VKEY_OEM_PERIOD:
      return text + ".";
    case ui::VKEY_OEM_MINUS:
      return text + "-";
    case ui::VKEY_OEM_PLUS:
      return text + "=";
    case ui::VKEY_OEM_1:
      return text + ";";
    case ui::VKEY_OEM_2:
      return text + "/";
    case ui::VKEY_OEM_3:
      return text + "`";
    case ui::VKEY_OEM_5:
      return text + "\\";
    case ui::VKEY_OEM_7:
      return text + "'";
    case ui::VKEY_8:
      if (modifiers & kShift)
        return text + "*";
      break;
  }
  if ((code >= ui::VKEY_A && code <= ui::VKEY_Z) ||
      (code >= ui::VKEY_0 && code <= ui::VKEY_9)) {
    return text + static_cast<char>(code);
  }
  return {};
}

int ParseShortcutModifiers(bool ctrl, bool alt, bool shift, bool meta) {
  int mods = 0;
  if (ctrl) mods |= kCtrl;
  if (alt) mods |= kAlt;
  if (shift) mods |= kShift;
  if (meta) mods |= Event::kMetaKey;
  return mods;
}

int ParseShortcutKey(std::string_view key) {
  if (key.size() == 1) {
    unsigned char ch = static_cast<unsigned char>(key[0]);
    if (std::isalpha(ch))
      return ui::VKEY_A + (std::toupper(ch) - 'A');
    if (std::isdigit(ch))
      return ui::VKEY_0 + (ch - '0');
    switch (ch) {
      case '[': case '{': return ui::VKEY_OEM_4;
      case ']': case '}': return ui::VKEY_OEM_6;
      case ',': case '<': return ui::VKEY_OEM_COMMA;
      case '.': case '>': return ui::VKEY_OEM_PERIOD;
      case '-': case '_': return ui::VKEY_OEM_MINUS;
      case '=': case '+': return ui::VKEY_OEM_PLUS;
      case ';': case ':': return ui::VKEY_OEM_1;
      case '/': case '?': return ui::VKEY_OEM_2;
      case '`': case '~': return ui::VKEY_OEM_3;
      case '\\': case '|': return ui::VKEY_OEM_5;
      case '\'': case '"': return ui::VKEY_OEM_7;
      case ' ': return ui::VKEY_SPACE;
      case '*': return ui::VKEY_8;
    }
    return ui::VKEY_UNKNOWN;
  }
  if (key == "ArrowLeft") return ui::VKEY_LEFT;
  if (key == "ArrowRight") return ui::VKEY_RIGHT;
  if (key == "ArrowUp") return ui::VKEY_UP;
  if (key == "ArrowDown") return ui::VKEY_DOWN;
  if (key == "Tab") return ui::VKEY_TAB;
  if (key == "PageUp") return ui::VKEY_PRIOR;
  if (key == "PageDown") return ui::VKEY_NEXT;
  if (key == "Home") return ui::VKEY_HOME;
  if (key == "End") return ui::VKEY_END;
  if (key == "Insert") return ui::VKEY_INSERT;
  if (key == "Delete") return ui::VKEY_DELETE;
  if (key == "Backspace") return ui::VKEY_BACK;
  if (key == "Enter") return ui::VKEY_RETURN;
  if (key == "Space") return ui::VKEY_SPACE;
  if (key == "F1") return ui::VKEY_F1;
  if (key == "F2") return ui::VKEY_F2;
  if (key == "F3") return ui::VKEY_F3;
  if (key == "F4") return ui::VKEY_F4;
  if (key == "F5") return ui::VKEY_F5;
  if (key == "F6") return ui::VKEY_F6;
  if (key == "F7") return ui::VKEY_F7;
  if (key == "F8") return ui::VKEY_F8;
  if (key == "F9") return ui::VKEY_F9;
  if (key == "F10") return ui::VKEY_F10;
  if (key == "F11") return ui::VKEY_F11;
  if (key == "F12") return ui::VKEY_F12;
  return ui::VKEY_UNKNOWN;
}

std::vector<Binding> EffectiveShortcuts(Profile* profile) {
  const auto* overrides =
      profile ? &profile->GetPrefs()->GetDict(kShortcutOverridesPref) : nullptr;
  std::vector<Binding> out;
  out.reserve(std::size(kBindings));
  base::flat_set<std::string_view> overridden_seen;
  for (const auto& entry : kBindings) {
    Binding copy = entry;
    if (overrides && !entry.locked) {
      if (const auto* custom = overrides->FindDict(entry.action)) {
        if (overridden_seen.insert(entry.action).second) {
          copy.code = custom->FindInt("code").value_or(ui::VKEY_UNKNOWN);
          copy.modifiers = custom->FindInt("modifiers").value_or(0);
          out.push_back(copy);
        }
        continue;
      }
    }
    out.push_back(copy);
  }
  return out;
}

std::optional<Binding> FindEffectiveShortcut(Profile* profile,
                                             std::string_view action) {
  for (const auto& binding : EffectiveShortcuts(profile)) {
    if (binding.action == action)
      return binding;
  }
  return std::nullopt;
}

bool IsShortcutCustomized(Profile* profile, std::string_view action) {
  return profile &&
         profile->GetPrefs()->GetDict(kShortcutOverridesPref).contains(action);
}

bool IsAddressBarAccelerator(int code, int modifiers) {
#if BUILDFLAG(IS_MAC)
  if (code == ui::VKEY_K && modifiers == kAccel)
    return true;
#endif
  return code == ui::VKEY_F6 && !modifiers;
}

bool IsTextEditingChord(int code, int modifiers) {
  if (code == ui::VKEY_ESCAPE ||
      (code >= ui::VKEY_F1 && code <= ui::VKEY_F24))
    return false;
  const bool shift = modifiers & kShift;
  const int mods = modifiers & ~kShift;
  if (!mods)
    return true;
#if BUILDFLAG(IS_MAC)
  // Option types a character or moves by one word.
  if (mods == kAlt)
    return true;
  if (mods == kCtrl) {
    // The standard AppKit control-key bindings.
    return code == ui::VKEY_A || code == ui::VKEY_B || code == ui::VKEY_D ||
           code == ui::VKEY_E || code == ui::VKEY_F || code == ui::VKEY_H ||
           code == ui::VKEY_K || code == ui::VKEY_N || code == ui::VKEY_O ||
           code == ui::VKEY_P || code == ui::VKEY_T || code == ui::VKEY_V ||
           code == ui::VKEY_Y;
  }
  // Paste and Match Style.
  if (mods == (kAccel | kAlt))
    return shift && code == ui::VKEY_V;
#endif
  if (mods != kAccel)
    return false;
  switch (code) {
    case ui::VKEY_LEFT:
    case ui::VKEY_RIGHT:
    case ui::VKEY_UP:
    case ui::VKEY_DOWN:
    case ui::VKEY_BACK:
    case ui::VKEY_DELETE:
    case ui::VKEY_Z:
      return true;
    case ui::VKEY_A:
    case ui::VKEY_C:
    case ui::VKEY_X:
      return !shift;
#if BUILDFLAG(IS_MAC)
    case ui::VKEY_V:
      return !shift;
#else
    case ui::VKEY_HOME:
    case ui::VKEY_END:
    case ui::VKEY_INSERT:
    case ui::VKEY_V:
      return true;
    case ui::VKEY_Y:
      return !shift;
#endif
    default:
      return false;
  }
}

bool RunsBeforePage(const Binding& binding) {
  return binding.locked || binding.action == "focusURLBar" ||
         binding.action == "focusURLBar2";
}

base::expected<ShortcutEdit, std::string> PrepareShortcutEdit(
    Profile* profile,
    std::string_view action,
    std::optional<int> code,
    int modifiers) {
  const auto* entry = FindShortcut(action);
  if (!profile || !entry)
    return base::unexpected("invalid");
  if (entry->locked)
    return base::unexpected("locked");

  ShortcutEdit edit{*entry, true, {}};
  if (code) {
    const bool is_f_key = *code >= ui::VKEY_F1 && *code <= ui::VKEY_F12;
    const int required = kCtrl | kAlt | Event::kMetaKey;
    modifiers &= required | kShift;
    if (!*code || (!is_f_key && !(modifiers & required)))
      return base::unexpected("invalid");
    // Recording the primary default also restores all alternate chords.
    if (*code != entry->code || modifiers != entry->modifiers) {
      edit.restore_defaults = false;
      edit.target.code = *code;
      edit.target.modifiers = modifiers;
    }
  }

  const auto current = EffectiveShortcuts(profile);
  const std::array custom = {edit.target};
  const auto desired = edit.restore_defaults ? RegisteredShortcuts()
                                             : std::span<const Binding>(custom);
  for (const auto& chord : desired) {
    if (chord.action != action || !chord.code)
      continue;
    // These are consumed before the editable table in Host::Key.
#if !BUILDFLAG(IS_MAC)
    if (chord.code == ui::VKEY_F && chord.modifiers == kAlt)
      return base::unexpected("locked-conflict:Application Menu");
#endif
    if (IsAddressBarAccelerator(chord.code, chord.modifiers))
      return base::unexpected("locked-conflict:Focus Address Bar");
    for (const auto& other : current) {
      if (other.action == action || other.code != chord.code ||
          other.modifiers != chord.modifiers)
        continue;
      if (other.locked)
        return base::unexpected("locked-conflict:" + std::string(other.title));
      if (!std::ranges::contains(edit.conflicts, other.action, &Binding::action))
        edit.conflicts.push_back(other);
    }
  }
  return edit;
}

void CommitShortcutEdit(Profile* profile, const ShortcutEdit& edit) {
  auto* prefs = profile->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs, kShortcutOverridesPref);
    for (const auto& other : edit.conflicts) {
      update->Set(other.action,
                  base::DictValue().Set("code", 0).Set("modifiers", 0));
    }
    if (edit.restore_defaults) {
      update->Remove(edit.target.action);
    } else {
      update->Set(edit.target.action,
                  base::DictValue()
                      .Set("code", edit.target.code)
                      .Set("modifiers", edit.target.modifiers));
    }
  }
  prefs->CommitPendingWrite();
}

bool ClearShortcutBinding(Profile* profile, std::string_view action) {
  const auto* entry = FindShortcut(action);
  if (!profile || !entry || entry->locked)
    return false;
  auto* prefs = profile->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs, kShortcutOverridesPref);
    update->Set(action, base::DictValue().Set("code", 0).Set("modifiers", 0));
  }
  prefs->CommitPendingWrite();
  return true;
}

void ResetAllShortcuts(Profile* profile) {
  if (!profile)
    return;
  auto* prefs = profile->GetPrefs();
  prefs->ClearPref(kShortcutOverridesPref);
  prefs->CommitPendingWrite();
}

std::vector<ShortcutInfo> ListShortcuts(Profile* profile) {
  const auto& policies = profile->GetPrefs()->GetDict(kShortcutConflictPref);
  std::vector<ShortcutInfo> result;
  for (const auto& binding : EffectiveShortcuts(profile)) {
    auto it = std::ranges::find(result, binding.action, &ShortcutInfo::action);
    if (it == result.end()) {
      auto* policy = policies.FindString(binding.action);
      result.push_back(
          {binding.action,
           {},
           policy && !binding.locked ? *policy : std::string(binding.policy),
           binding.locked});
      it = std::prev(result.end());
    }
    if (binding.code)
      it->chords.push_back(binding.Chord());
  }
  return result;
}

ShortcutPrefError SetShortcutConflict(Profile* profile,
                                      std::string_view action,
                                      std::string_view policy) {
  if (policy != "ask" && policy != "browser" && policy != "website") {
    return ShortcutPrefError::kInvalidArgs;
  }
  const auto* entry = FindShortcut(action);
  if (!entry) {
    return ShortcutPrefError::kInvalidArgs;
  }
  if (entry->locked && policy != "browser") {
    return ShortcutPrefError::kLocked;
  }
  auto* prefs = profile->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs, kShortcutConflictPref);
    update->Set(action, policy);
  }
  prefs->CommitPendingWrite();
  return ShortcutPrefError::kOk;
}

}  // namespace open_desktop
