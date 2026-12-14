#include "open/shortcuts.h"

#include <array>
#include <optional>
#include <utility>

#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "open/tab_actions.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"

namespace open_desktop {
namespace {

struct DefaultShortcut {
  std::string_view action;
  const char* mac_chord;
  const char* other_chord;
  std::string_view conflict;
  bool locked;
};

// Zen 1.26b shortcut table (docs/desktop/spec/kbs.md, PROTOCOL.md §9.1).
constexpr std::array<DefaultShortcut, 54> kDefaultShortcuts = {{
    {"compact-mode-toggle", "Accel+S", "Accel+S", "ask", false},
    {"compact-mode-show-sidebar", "Accel+Alt+S", "Accel+Alt+S", "ask", false},
    {"space-switch-1", "Ctrl+1", "Alt+1", "ask", false},
    {"space-switch-2", "Ctrl+2", "Alt+2", "ask", false},
    {"space-switch-3", "Ctrl+3", "Alt+3", "ask", false},
    {"space-switch-4", "Ctrl+4", "Alt+4", "ask", false},
    {"space-switch-5", "Ctrl+5", "Alt+5", "ask", false},
    {"space-switch-6", "Ctrl+6", "Alt+6", "ask", false},
    {"space-switch-7", "Ctrl+7", "Alt+7", "ask", false},
    {"space-switch-8", "Ctrl+8", "Alt+8", "ask", false},
    {"space-switch-9", "Ctrl+9", "Alt+9", "ask", false},
    {"space-switch-10", "Ctrl+0", "Alt+0", "ask", false},
    {"space-forward", "Accel+Alt+ArrowRight", "Accel+Alt+ArrowRight", "website",
     false},
    {"space-backward", "Accel+Alt+ArrowLeft", "Accel+Alt+ArrowLeft", "website",
     false},
    {"space-create", nullptr, nullptr, "ask", false},
    {"close-all-unpinned-tabs", "Accel+Shift+K", "Accel+Shift+K", "website",
     false},
    {"split-view-grid", "Accel+Alt+G", "Accel+Alt+G", "ask", false},
    {"split-view-vertical", "Accel+Alt+V", "Accel+Alt+V", "ask", false},
    {"split-view-horizontal", "Accel+Alt+H", "Accel+Alt+H", "ask", false},
    {"split-view-unsplit", "Accel+Alt+U", "Accel+Alt+U", "ask", false},
    {"new-empty-split-view", "Accel+Shift+*", "Accel+Shift+*", "ask", false},
    {"toggle-sidebar", nullptr, nullptr, "ask", false},
    {"library-toggle", "Alt+Shift+L", "Alt+Shift+L", "website", false},
    {"glance-expand", "Accel+O", "Accel+O", "ask", false},
    {"glance-split", nullptr, nullptr, "browser", false},
    {"toggle-pin-tab", "Accel+Shift+D", "Accel+Shift+D", "ask", false},
    {"pinned-tab-reset-shortcut", nullptr, nullptr, "ask", false},
    {"duplicate-tab", nullptr, nullptr, "ask", false},
    {"new-unsynced-window", "Accel+Shift+N", "Accel+Shift+N", "ask", false},
    {"new-little-window", "Accel+Alt+N", "Alt+L", "ask", false},
    {"copy-url", "Accel+Shift+C", "Accel+Shift+C", "browser", false},
    {"copy-url-markdown", "Accel+Alt+Shift+C", "Accel+Alt+Shift+C", "browser",
     false},
    {"close-tab", "Accel+W", "Accel+W", "browser", true},
    {"close-window", "Accel+Shift+W", "Accel+Shift+W", "browser", true},
    {"new-tab", "Accel+T", "Accel+T", "browser", true},
    {"back", "Accel+[", "Alt+ArrowLeft", "browser", false},
    {"forward", "Accel+]", "Alt+ArrowRight", "browser", false},
    {"next-tab", "Ctrl+Tab", "Ctrl+Tab", "ask", false},
    {"previous-tab", "Ctrl+Shift+Tab", "Ctrl+Shift+Tab", "ask", false},
    {"openFileKb", nullptr, nullptr, "ask", false},
    {"key_savePage", "Accel+Alt+Shift+S", "Accel+Alt+Shift+S", "website",
     false},
    {"key_newNavigator", "Accel+N", "Accel+N", "browser", true},
    {"key_privatebrowsing", "Accel+Shift+P", "Accel+Shift+P", "browser", true},
    {"key_restoreLastClosedTabOrWindowOrSession", "Accel+Shift+T",
     "Accel+Shift+T", "browser", false},
    {"focusURLBar", "Accel+L", "Accel+L", "browser", false},
    {"focusURLBar2", nullptr, "Alt+D", "browser", false},
    {"key_quitApplication", "Accel+Q",
#if BUILDFLAG(IS_WIN)
     "Accel+Shift+Q",
#else
     "Accel+Q",
#endif
     "browser", true},
    {"key_find", "Accel+F", "Accel+F", "website", false},
    {"key_selectAll", "Accel+A", "Accel+A", "website", false},
    {"key_reload", "Accel+R", "Accel+R", "website", false},
    {"key_preferences", "Accel+,", "Accel+,", "website", false},
    {"addBookmarkAsKb", "Accel+D", "Accel+D", "website", false},
    {"key_openAddons", "Accel+Shift+A", "Accel+Shift+A", "ask", false},
    {"printKb", "Accel+P", "Accel+P", "website", false},
}};

const DefaultShortcut* FindDefault(std::string_view action) {
  for (const auto& entry : kDefaultShortcuts) {
    if (entry.action == action) {
      return &entry;
    }
  }
  return nullptr;
}

}  // namespace

std::vector<ShortcutInfo> ListShortcuts(Profile* profile) {
  const base::DictValue* overrides =
      profile ? &profile->GetPrefs()->GetDict(kShortcutConflictPref) : nullptr;
  std::vector<ShortcutInfo> result;
  result.reserve(kDefaultShortcuts.size());
  for (const auto& entry : kDefaultShortcuts) {
    std::vector<std::string> chords;
#if BUILDFLAG(IS_MAC)
    const char* chord = entry.mac_chord;
#else
    const char* chord = entry.other_chord;
#endif
    if (chord) {
      chords.emplace_back(chord);
    }
    std::string conflict(entry.conflict);
    if (!entry.locked && overrides) {
      if (const auto* custom = overrides->FindString(entry.action)) {
        conflict = *custom;
      }
    }
    result.push_back(
        {entry.action, std::move(chords), std::move(conflict), entry.locked});
  }
  return result;
}

ShortcutPrefError SetShortcutConflict(Profile* profile,
                                      std::string_view action,
                                      std::string_view policy) {
  if (policy != "ask" && policy != "browser" && policy != "website") {
    return ShortcutPrefError::kInvalidArgs;
  }
  const auto* entry = FindDefault(action);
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

bool HandleOpenShortcut(BrowserWindowInterface* window,
                        const ui::Accelerator& key) {
  if (HandleSpaceShortcut(window, key)) {
    return true;
  }
  constexpr int kAccel = ui::EF_PLATFORM_ACCELERATOR;
  const int mods = key.modifiers() &
                   (ui::EF_PLATFORM_ACCELERATOR | ui::EF_CONTROL_DOWN |
                    ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN | ui::EF_COMMAND_DOWN);
  const auto code = key.key_code();

  if (mods == kAccel && code == ui::VKEY_S) {
    WindowSpaces::From(window).ToggleCompactMode(window);
    return true;
  }
  if (mods == (kAccel | ui::EF_ALT_DOWN) && code == ui::VKEY_S) {
    WindowSpaces::From(window).ToggleCompactSidebar(window);
    return true;
  }
  if (mods == kAccel && code == ui::VKEY_O) {
    return RunGlance(window, GlanceCommand::kExpand);
  }
  if (mods == (kAccel | ui::EF_SHIFT_DOWN) && code == ui::VKEY_D) {
    if (auto* active = window->GetTabStripModel()->GetActiveTab()) {
      if (!OpenTabData::From(active).parent()) {
        SetTabKind(active,
                   active->IsPinned() ? TabKind::kNormal : TabKind::kPinned);
      }
    }
    return true;
  }
  if (mods == (kAccel | ui::EF_SHIFT_DOWN) && code == ui::VKEY_K) {
    CloseUnpinned(window);
    return true;
  }
  if (mods == (kAccel | ui::EF_SHIFT_DOWN) && code == ui::VKEY_N) {
    if (auto* created = chrome::OpenEmptyWindow(window->GetProfile(), false)) {
      WindowSpaces::From(created).SetUnsynced();
    }
    return true;
  }
  if (mods == (kAccel | ui::EF_ALT_DOWN) && code == ui::VKEY_U) {
    if (auto* active = window->GetTabStripModel()->GetActiveTab();
        active && active->IsSplit()) {
      RemovePane(active);
      return true;
    }
    return false;
  }
  if ((mods == (kAccel | ui::EF_SHIFT_DOWN) ||
       mods == (kAccel | ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN)) &&
      code == ui::VKEY_C) {
    if (auto* active = window->GetTabStripModel()->GetActiveTab()) {
      const std::string url =
          active->GetContents()->GetLastCommittedURL().spec();
      std::string text = url;
      if (mods & ui::EF_ALT_DOWN) {
        text = "[" + base::UTF16ToUTF8(active->GetTitle()) + "](" + url + ")";
      }
      ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
      writer.WriteText(base::UTF8ToUTF16(text));
    }
    return true;
  }
  return false;
}

}  // namespace open_desktop
