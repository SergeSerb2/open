#include "open/tab_actions.h"

#include <algorithm>
#include <map>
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

void SwitchAway(tabs::TabInterface* tab,
                const Folder* excluded_folder = nullptr) {
  auto* window = tab->GetBrowserWindowInterface();
  auto& spaces = WindowSpaces::From(window);
  tabs::TabInterface* recent = nullptr;
  for (auto* other : *window->GetTabStripModel()) {
    if (other != tab && OpenTabData::From(other).Visible(spaces.active()) &&
        (!excluded_folder || !spaces.Contains(*excluded_folder, other)) &&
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

SpaceShortcutModifiers GetSpaceShortcutModifiers() {
#if BUILDFLAG(IS_MAC)
  return {ui::EF_CONTROL_DOWN, ui::EF_COMMAND_DOWN | ui::EF_ALT_DOWN};
#else
  return {ui::EF_ALT_DOWN, ui::EF_CONTROL_DOWN | ui::EF_ALT_DOWN};
#endif
}

bool HandleSpaceShortcut(BrowserWindowInterface* window,
                         const ui::Accelerator& key) {
  const auto [number, cycle] = GetSpaceShortcutModifiers();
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

base::expected<std::string, std::string_view> CreateFolder(
    BrowserWindowInterface* window,
    const std::vector<tabs::TabInterface*>& tabs,
    std::string name,
    const Folder* parent) {
  auto& spaces = WindowSpaces::From(window);
  if (window->GetProfile()->IsOffTheRecord()) {
    return base::unexpected("private-window");
  }
  if (parent && spaces.FolderLevel(*parent) + 1 >= kMaxFolderDepth) {
    return base::unexpected("folder-depth");
  }
  std::string space = parent         ? parent->space
                      : tabs.empty() ? spaces.active()
                                     : OpenTabData::From(tabs.front()).space();
  for (auto* tab : tabs) {
    const auto& data = OpenTabData::From(tab);
    if (data.kind() == TabKind::kEssential) {
      return base::unexpected("essential");
    }
    if (tab->IsSplit()) {
      return base::unexpected("split");
    }
    if (tab->GetBrowserWindowInterface() != window || data.space() != space) {
      return base::unexpected("different-space");
    }
  }
  if (name.empty()) {
    name = parent ? "Subfolder" : "New Folder";
  }
  auto id = spaces.CreateFolder(window, space, std::move(name), parent);
  for (auto* tab : tabs) {
    MoveTabToFolder(tab, spaces.FindFolder(id));
  }
  return base::ok(std::move(id));
}

bool MoveTabToFolder(tabs::TabInterface* tab, const Folder* folder) {
  auto& data = OpenTabData::From(tab);
  if (tab->IsSplit() || data.kind() == TabKind::kEssential ||
      (folder && folder->space != data.space())) {
    return false;
  }
  if (folder && !SetTabKind(tab, TabKind::kPinned).empty()) {
    return false;
  }
  data.SetFolder(tab, folder);
  Place(tab, false);
  return true;
}

void UnloadFolder(BrowserWindowInterface* window, const Folder& folder) {
  auto& spaces = WindowSpaces::From(window);
  auto* strip = window->GetTabStripModel();
  auto* active = strip->GetActiveTab();
  if (active && spaces.Contains(folder, active)) {
    SwitchAway(active, &folder);
  }
  for (auto* tab : *strip) {
    if (spaces.Contains(folder, tab)) {
      ResetPin(tab, true);
    }
  }
  spaces.SetFolderCollapsed(window, folder.id, true);
  spaces.Save(window);
}

std::vector<PinnedItem> PinnedItems(BrowserWindowInterface* window,
                                    const std::string& space) {
  std::map<std::optional<std::string>, std::vector<PinnedItem>> siblings;
  for (auto* tab : *window->GetTabStripModel()) {
    const auto& data = OpenTabData::From(tab);
    if (data.kind() == TabKind::kPinned && data.space() == space) {
      siblings[data.folder()].push_back({tab, nullptr, {}});
    }
  }
  for (const auto& folder : WindowSpaces::From(window).folders()) {
    if (folder.space == space) {
      siblings[folder.parent].push_back({nullptr, &folder, {}});
    }
  }
  auto nest =
      [&](auto&& self,
          const std::optional<std::string>& parent) -> std::vector<PinnedItem> {
    auto items = std::move(siblings[parent]);
    for (auto& item : items) {
      if (item.folder) {
        item.children = self(self, item.folder->id);
      }
    }
    return items;
  };
  return nest(nest, std::nullopt);
}

void ResetPin(tabs::TabInterface* tab, bool unload) {
  auto* window = tab->GetBrowserWindowInterface();
  auto* old = tab->GetContents();
  if (unload && tab->IsActivated()) {
    SwitchAway(tab);
  }
  if (unload) {
    WindowSpaces::From(window).ForgetRevealedTab(tab);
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
