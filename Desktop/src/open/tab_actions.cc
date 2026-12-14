#include "open/tab_actions.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/sessions/content/content_serialized_navigation_builder.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/accelerators/accelerator.h"

namespace open_desktop {
namespace {

// The strip owns the order. Insert at the end of the destination run, or at
// its start when removing an Essential.
void Place(tabs::TabInterface* tab, bool first) {
  auto* window = tab->GetBrowserWindowInterface();
  auto* strip = window->GetTabStripModel();
  int from = strip->GetIndexOfTab(tab);
  int to = WindowSpaces::From(window).ConstrainIndex(
      *strip, tab, first ? 0 : strip->count(), from);
  if (from != to) {
    strip->MoveWebContentsAt(from, to, false);
  }
}

void SwitchAway(tabs::TabInterface* tab) {
  auto* window = tab->GetBrowserWindowInterface();
  auto& spaces = WindowSpaces::From(window);
  tabs::TabInterface* recent = nullptr;
  for (auto* other : *window->GetTabStripModel()) {
    if (other != tab && OpenTabData::From(other).Visible(spaces.active()) &&
        (!recent || OpenTabData::From(other).last_selected() >
                        OpenTabData::From(recent).last_selected())) {
      recent = other;
    }
  }
  if (recent) {
    ActivateTab(recent);
  } else {
    chrome::NewTab(window, NewTabTypes::kNewTabCommand);
  }
}

}  // namespace

bool ValidSpace(const std::string& name,
                const std::optional<std::string>& icon) {
  return !base::TrimWhitespaceASCII(name, base::TRIM_ALL).empty() &&
         name.size() <= 400 && (!icon || icon->size() <= 64);
}

void ActivateTab(tabs::TabInterface* tab) {
  tab->GetBrowserWindowInterface()->GetTabStripModel()->ActivateTab(
      tab->GetHandle());
}

void ActivateSpace(BrowserWindowInterface* window, const Space& space) {
  auto& spaces = WindowSpaces::From(window);
  if (space.id == spaces.active()) {
    return;
  }
  tabs::TabInterface* recent = nullptr;
  for (auto* tab : *window->GetTabStripModel()) {
    if (OpenTabData::From(tab).space() == space.id) {
      if (OpenTabData::Id(tab) == space.last_tab) {
        recent = tab;
        break;
      }
      if (!recent || OpenTabData::From(tab).last_selected() >
                         OpenTabData::From(recent).last_selected()) {
        recent = tab;
      }
    }
  }
  if (recent) {
    ActivateTab(recent);
    recent->GetContents()->Focus();
  } else {
    spaces.SelectEmpty(space);
    chrome::NewTab(window, NewTabTypes::kNewTabCommand);
  }
}

bool HandleSpaceShortcut(BrowserWindowInterface* window,
                         const ui::Accelerator& key) {
#if BUILDFLAG(IS_MAC)
  constexpr int number = ui::EF_CONTROL_DOWN;
  constexpr int cycle = ui::EF_COMMAND_DOWN | ui::EF_ALT_DOWN;
#else
  constexpr int number = ui::EF_ALT_DOWN;
  constexpr int cycle = ui::EF_CONTROL_DOWN | ui::EF_ALT_DOWN;
#endif
  auto& spaces = WindowSpaces::From(window);
  const auto& list = spaces.all();
  size_t index;
  if (key.modifiers() == number && key.key_code() >= ui::VKEY_0 &&
      key.key_code() <= ui::VKEY_9) {
    index = key.key_code() == ui::VKEY_0 ? 9 : key.key_code() - ui::VKEY_1;
    if (index >= list.size()) {
      return false;
    }
  } else if (key.modifiers() == cycle && (key.key_code() == ui::VKEY_LEFT ||
                                          key.key_code() == ui::VKEY_RIGHT)) {
    index = std::ranges::find(list, spaces.active(), &Space::id) - list.begin();
    index = (index + (key.key_code() == ui::VKEY_RIGHT ? 1 : list.size() - 1)) %
            list.size();
  } else {
    return false;
  }
  ActivateSpace(window, list[index]);
  return true;
}

std::string SetTabKind(tabs::TabInterface* tab, TabKind kind) {
  auto& data = OpenTabData::From(tab);
  if (data.kind() == kind) {
    return {};
  }
  auto* strip = tab->GetBrowserWindowInterface()->GetTabStripModel();
  if (tab->GetBrowserWindowInterface()->GetProfile()->IsOffTheRecord()) {
    return "private-window";
  }
  if (tab->IsSplit()) {
    return "split";
  }
  if (kind == TabKind::kEssential) {
    size_t count = 0;
    for (auto* other : *strip) {
      count += OpenTabData::From(other).kind() == TabKind::kEssential;
    }
    if (count >= 12) {
      return "essentials-limit";
    }
  }
  const bool demoting = data.kind() == TabKind::kEssential;
  data.SetKind(tab, kind);
  strip->SetTabPinned(tab->GetHandle(), kind != TabKind::kNormal);
  Place(tab, demoting);
  return {};
}

void MoveTab(tabs::TabInterface* tab, const Space& space) {
  auto& data = OpenTabData::From(tab);
  if (space.id != data.space()) {
    // Moving a tab leaves the user in the source Space.
    if (tab->IsActivated()) {
      SwitchAway(tab);
    }
    data.Move(tab, space.id);
    Place(tab, false);
  }
}

void ResetPin(tabs::TabInterface* tab, bool unload) {
  auto* window = tab->GetBrowserWindowInterface();
  auto* old = tab->GetContents();
  if (unload && tab->IsActivated()) {
    SwitchAway(tab);
  }
  content::WebContents::CreateParams params(old->GetBrowserContext());
  params.initially_hidden = true;
  params.desired_renderer_state =
      content::WebContents::CreateParams::kNoRendererProcess;
  auto contents = content::WebContents::Create(params);
  auto entries =
      sessions::ContentSerializedNavigationBuilder::ToNavigationEntries(
          base::span_from_ref(*OpenTabData::From(tab).pinned_entry()),
          old->GetBrowserContext());
  contents->GetController().Restore(0, content::RestoreType::kRestored,
                                    &entries);
  window->GetTabStripModel()->DiscardWebContents(old, std::move(contents));
  if (auto* service = SessionServiceFactory::GetForProfileIfExisting(
          window->GetProfile())) {
    service->TabRestored(tab->GetContents(), true);
  }
  if (!unload) {
    ActivateTab(tab);
    tab->GetContents()->GetController().LoadIfNecessary();
  }
}

void CloseTab(tabs::TabInterface* tab) {
  auto* window = tab->GetBrowserWindowInterface();
  if (tab->IsActivated()) {
    chrome::CloseTab(window);
  } else if (tab->IsPinned() &&
             (OpenTabData::From(tab).kind() == TabKind::kEssential ||
              !tab->GetContents()->GetController().NeedsReload())) {
    ResetPin(tab, true);
  } else {
    window->GetTabStripModel()->CloseTab(
        tab->GetHandle(), CLOSE_USER_GESTURE | CLOSE_CREATE_HISTORICAL_TAB);
  }
}

void CloseUnpinned(BrowserWindowInterface* window) {
  const auto& active = WindowSpaces::From(window).active();
  std::vector<tabs::TabHandle> closable;
  for (auto* tab : *window->GetTabStripModel()) {
    if (!tab->IsPinned() && !tab->IsSelected() &&
        !tab->GetContents()->IsCurrentlyAudible() &&
        OpenTabData::From(tab).space() == active) {
      closable.push_back(tab->GetHandle());
    }
  }
  for (auto handle : closable) {
    window->GetTabStripModel()->CloseTab(
        handle, CLOSE_USER_GESTURE | CLOSE_CREATE_HISTORICAL_TAB);
  }
}

}  // namespace open_desktop
