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
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/sessions/content/content_serialized_navigation_builder.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/split_tab_data.h"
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
    if (other != tab && !OpenTabData::From(other).parent() &&
        OpenTabData::From(other).Visible(spaces.active()) &&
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

// A split moves as one native collection. Project the remote members in the
// sidebar by Open ID so selecting one doesn't create a second live page.
Panes SidebarTabs(BrowserWindowInterface* window) {
  Panes tabs;
  for (auto* tab : *window->GetTabStripModel()) {
    tabs.push_back(tab);
  }
  auto& spaces = WindowSpaces::From(window);
  if (auto* peer = spaces.peer()) {
    for (auto* tab : *peer->GetTabStripModel()) {
      if (tab->IsSplit() && spaces.Find(OpenTabData::From(tab).space())) {
        tabs.push_back(tab);
      }
    }
  }
  return tabs;
}

void ActivateInWindow(BrowserWindowInterface* window, tabs::TabInterface* tab) {
  auto* source = tab->GetBrowserWindowInterface();
  if (source != window) {
    auto* from = source->GetTabStripModel();
    auto* to = window->GetTabStripModel();
    auto panes = SplitPanes(tab);
    Panes previews, owners;
    for (auto* pane : panes) {
      if (auto* preview = OpenTabData::From(pane).glance()) {
        previews.push_back(preview);
        owners.push_back(pane);
      }
    }
    // Chromium closes an empty source strip. Keep a single landing page
    // only when the transfer takes every tab in that window.
    if (static_cast<size_t>(from->count()) == panes.size() + previews.size()) {
      chrome::NewTab(source, NewTabTypes::kNewTabCommand);
    }
    for (auto* preview : previews) {
      OpenTabData::From(preview).Detach();
    }
    const int index =
        WindowSpaces::From(window).ConstrainIndex(*to, tab, to->count());
    const bool pinned = tab->IsPinned();
    auto collection = from->DetachSplitTabForInsertion(*tab->GetSplit());
    to->InsertDetachedSplitTabAt(std::move(collection), index, pinned);
    size_t i = 0;
    for (auto* pane : panes) {
      if (i < previews.size() && owners[i] == pane) {
        auto* preview = previews[i++];
        auto detached = from->DetachTabForInsertion(preview->GetHandle());
        to->InsertDetachedTabAt(to->count(), std::move(detached), 0);
        OpenTabData::From(preview).Attach(pane, preview);
      }
    }
  }
  ActivateTab(tab);
}

void ReturnSplits(BrowserWindowInterface* window) {
  auto& spaces = WindowSpaces::From(window);
  auto* strip = window->GetTabStripModel();
  std::vector<tabs::TabHandle> previews;
  for (auto* tab : *strip) {
    if (OpenTabData::From(tab).parent()) {
      previews.push_back(tab->GetHandle());
    }
  }
  // Window close has passed its beforeunload checks. Remove transient
  // previews before session and recently-closed window snapshots are made.
  for (auto handle : previews) {
    strip->CloseTab(handle, CLOSE_NONE);
  }
  auto* peer = spaces.peer();
  if (!peer) {
    return;
  }
  spaces.Unlink();
  WindowSpaces::From(peer).Unlink();
  auto* from = window->GetTabStripModel();
  auto* to = peer->GetTabStripModel();
  Panes groups;
  for (auto* tab : *from) {
    if (tab->IsSplit() && SplitPanes(tab).front() == tab &&
        WindowSpaces::From(peer).Find(OpenTabData::From(tab).space())) {
      groups.push_back(tab);
    }
  }
  for (auto* tab : groups) {
    const int index =
        WindowSpaces::From(peer).ConstrainIndex(*to, tab, to->count());
    const bool pinned = tab->IsPinned();
    auto collection = from->DetachSplitTabForInsertion(*tab->GetSplit());
    to->InsertDetachedSplitTabAt(std::move(collection), index, pinned);
  }
  WindowSpaces::From(peer).Save(peer);
}

Panes SplitPanes(tabs::TabInterface* tab) {
  auto* strip = tab->GetBrowserWindowInterface()->GetTabStripModel();
  return strip->GetSplitData(tab->GetSplit().value())->ListTabs();
}

std::string SplitLayout(tabs::TabInterface* tab) {
  auto* strip = tab->GetBrowserWindowInterface()->GetTabStripModel();
  auto* split = strip->GetSplitData(tab->GetSplit().value());
  if (OpenTabData::From(tab).grid()) {
    return "grid";
  }
  return split->visual_data()->split_layout() ==
                 split_tabs::SplitTabLayout::kStacked
             ? "hsep"
             : "vsep";
}

std::string CreateSplit(Panes panes, std::string_view layout) {
  auto* window = panes.front()->GetBrowserWindowInterface();
  auto* strip = window->GetTabStripModel();
  auto& spaces = WindowSpaces::From(window);
  if (panes.size() > 4) {
    spaces.ShowSplitLimit();
    return "split-limit";
  }
  if (window->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return "popup";
  }
  std::vector<tabs::TabHandle> handles;
  for (auto* pane : panes) {
    const auto& data = OpenTabData::From(pane);
    if (pane->GetBrowserWindowInterface() != window || data.parent() ||
        !data.Visible(spaces.active()) ||
        pane->IsPinned() != panes.front()->IsPinned() ||
        data.kind() == TabKind::kEssential) {
      return "incompatible-tabs";
    }
    if (pane->IsSplit() &&
        !std::ranges::all_of(SplitPanes(pane), [&](auto* member) {
          return std::ranges::contains(panes, member);
        })) {
      return "partial-split";
    }
    handles.push_back(pane->GetHandle());
  }
  for (auto* pane : panes) {
    if (auto id = pane->GetSplit()) {
      strip->RemoveSplit(*id);
    }
    OpenTabData::From(pane).SetGrid(pane, layout == "grid");
  }
  const auto orientation = layout == "hsep"
                               ? split_tabs::SplitTabLayout::kStacked
                               : split_tabs::SplitTabLayout::kSideBySide;
  strip->AddToNewSplit(handles, split_tabs::SplitTabVisualData(orientation),
                       split_tabs::SplitTabCreatedSource::kTabContextMenu);
  if (!std::ranges::contains(panes, strip->GetActiveTab())) {
    ActivateTab(panes.front());
  }
  return {};
}

void RemovePane(tabs::TabInterface* tab) {
  auto* strip = tab->GetBrowserWindowInterface()->GetTabStripModel();
  auto panes = SplitPanes(tab);
  const auto id = *tab->GetSplit();
  auto visual = *strip->GetSplitData(id)->visual_data();
  if (OpenTabData::RemoveGridLeaf(panes, tab)) {
    visual.set_split_layout(split_tabs::SplitTabLayout::kStacked);
  }
  strip->RemoveSplit(id);
  std::erase(panes, tab);
  if (panes.size() > 1) {
    // Rebuild existing membership without the visibility and activation
    // policy for a user creating a new split.
    std::vector<int> indices;
    for (auto* pane : panes) {
      indices.push_back(strip->GetIndexOfTab(pane));
    }
    strip->RestoreSplit(id, indices, visual);
  }
}

bool RunGlance(BrowserWindowInterface* window, GlanceCommand command) {
  auto* strip = window->GetTabStripModel();
  auto* preview = strip->GetActiveTab();
  auto* parent = preview ? OpenTabData::From(preview).parent() : nullptr;
  if (!parent) {
    return false;
  }
  auto panes = parent->IsSplit() ? SplitPanes(parent) : Panes{parent};
  if (command == GlanceCommand::kSplit &&
      (panes.size() == 4 || parent->IsPinned())) {
    return false;
  }
  if (command == GlanceCommand::kClose) {
    strip->CloseTab(preview->GetHandle(), CLOSE_USER_GESTURE);
    return true;
  }
  OpenTabData::From(preview).Detach();
  auto& spaces = WindowSpaces::From(window);
  OpenTabData::From(preview).Move(preview, spaces.active());
  if (command == GlanceCommand::kSplit) {
    panes.push_back(preview);
    CreateSplit(std::move(panes), "vsep");
  } else {
    const int from = strip->GetIndexOfTab(preview);
    const int last = strip->GetIndexOfTab(panes.back());
    const int to = last + (from > last);
    if (from != to && !parent->IsPinned()) {
      strip->MoveWebContentsAt(from, to, true);
    }
    preview->GetContents()->Focus();
  }
  return true;
}

void ToggleSplit(tabs::TabInterface* tab) {
  if (OpenTabData::From(tab).parent()) {
    return;
  }
  if (tab->IsSplit()) {
    RemovePane(tab);
    return;
  }
  auto* active =
      tab->GetBrowserWindowInterface()->GetTabStripModel()->GetActiveTab();
  if (!active) {
    return;
  }
  if (auto* parent = OpenTabData::From(active).parent()) {
    active = parent;
  }
  if (active != tab) {
    auto panes = active->IsSplit() ? SplitPanes(active) : Panes{active};
    panes.push_back(tab);
    CreateSplit(std::move(panes), "vsep");
  }
}

void ActivateTab(tabs::TabInterface* tab) {
  if (auto* preview = OpenTabData::From(tab).glance()) {
    tab = preview;
  }
  tab->GetBrowserWindowInterface()->GetTabStripModel()->ActivateTab(
      tab->GetHandle());
  tab->GetContents()->Focus();
}

void ActivateSpace(BrowserWindowInterface* window, const Space& space) {
  auto& spaces = WindowSpaces::From(window);
  if (space.id == spaces.active()) {
    return;
  }
  tabs::TabInterface* recent = nullptr;
  for (auto* tab : *window->GetTabStripModel()) {
    if (!OpenTabData::From(tab).parent() &&
        OpenTabData::From(tab).space() == space.id) {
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

  } else if (auto* peer = spaces.peer();
             peer && std::ranges::any_of(SidebarTabs(window), [&](auto* tab) {
               return tab->GetBrowserWindowInterface() == peer &&
                      OpenTabData::From(tab).space() == space.id;
             })) {
    spaces.SelectEmpty(space);
    spaces.Save(window);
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
  if (key.key_code() == ui::VKEY_ESCAPE && !key.modifiers()) {
    auto* tab = window->GetTabStripModel()->GetActiveTab();
    if (tab && OpenTabData::From(tab).parent()) {
      return OpenTabData::From(tab).ConfirmEscape(tab) ||
             RunGlance(window, GlanceCommand::kClose);
    }
    return false;
  }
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
    auto* preview = data.glance();
    if (tab->IsActivated() || (preview && preview->IsActivated())) {
      SwitchAway(tab);
    }
    data.Move(tab, space.id);
    Place(tab, false);
    if (preview) {
      OpenTabData::From(preview).Move(preview, space.id);
      Place(preview, false);
    }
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
    auto& data = OpenTabData::From(tab);
    if (!data.parent() && !(data.glance() && data.glance()->IsActivated()) &&
        !tab->IsPinned() && !tab->IsSelected() &&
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
