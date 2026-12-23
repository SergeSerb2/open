#include "open/tab_actions.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/simple_message_box.h"
#include "chrome/browser/ui/startup/startup_tab.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/sessions/content/content_serialized_navigation_builder.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/web_contents.h"
#include "open/archive.h"
#include "open/basics.h"
#include "open/little_window.h"
#include "open/peek_stack.h"
#include "open/sidebar_import.h"
#include "open/sidebar_store.h"
#include "open/start_page.h"
#include "open/translate/config.h"
#include "ui/base/base_window.h"
#include "ui/base/accelerators/accelerator.h"

namespace open_desktop {
namespace {

bool creating_unsynced_window = false;
bool creating_little_window = false;

void ShowEmpty(BrowserWindowInterface* window, const Space& space) {
  auto& spaces = WindowSpaces::From(window);
  spaces.ClearPlaceholder(window);
  spaces.SelectEmpty(space);
  spaces.calendar_anchor.clear();
  spaces.EnsureBlank(window, /*select=*/true);
  // Empty-to-empty switches reuse the selected contents. There may be no
  // native activation notification to publish the new Space.
  spaces.Save(window);
}

// Selects another tab before `tab` leaves the Space together with `leaving`.
void SwitchAway(tabs::TabInterface* tab, const Panes& leaving = {}) {
  auto* window = tab->GetBrowserWindowInterface();
  auto& spaces = WindowSpaces::From(window);
  tabs::TabInterface* recent = nullptr;
  for (auto* other : *window->GetTabStripModel()) {
    if (other != tab &&
        (!tab->IsSplit() || other->GetSplit() != tab->GetSplit()) &&
        !OpenTabData::From(other).parent() &&
        OpenTabData::From(other).Visible(spaces) &&
        !std::ranges::contains(leaving, other) &&
        (!recent || OpenTabData::From(other).last_selected() >
                        OpenTabData::From(recent).last_selected())) {
      recent = other;
    }
  }
  if (recent) {
    ActivateTab(recent);
  } else if (spaces.Locked(spaces.active())) {
    spaces.EnsureBlank(window, /*select=*/true);
  } else {
    ShowStart(window);
  }
}

// The windows that share the sidebar of `window`, itself included, in a fixed
// order. Activating a window must not change the order of its sidebar.
std::vector<BrowserWindowInterface*> Owners(BrowserWindowInterface* window) {
  auto owners = WindowSpaces::From(window).Peers(window);
  owners.push_back(window);
  std::ranges::sort(owners, {},
                    [](auto* owner) { return owner->GetSessionID().id(); });
  return owners;
}

bool InSidebar(const WindowSpaces& spaces, const tabs::TabInterface* tab) {
  const auto& data = OpenTabData::From(tab);
  return !data.parent() && !data.lock_tab() &&
         (data.kind() == TabKind::kEssential ||
          std::ranges::contains(spaces.all(), data.space(), &Space::id));
}

// Fills the places that sidebar tabs have in this strip in sidebar order.
// Previews and the blank keep their places. Puts the `moved` tabs in their
// places first. When only those are out of order, no other tab moves.
void ArrangeStrip(BrowserWindowInterface* window,
                  const std::vector<std::string>& ids,
                  const Panes& moved) {
  auto& spaces = WindowSpaces::From(window);
  auto* strip = window->GetTabStripModel();
  auto arranging = spaces.BeginArrange();
  // Only members of this strip can take its places, each of them once.
  std::vector<tabs::TabInterface*> plan;
  std::set<std::string> seen;
  for (const auto& id : ids) {
    auto* tab = OpenTabData::Find(window->GetProfile(), id);
    if (tab && tab->GetBrowserWindowInterface() == window &&
        InSidebar(spaces, tab) && seen.insert(id).second)
      plan.push_back(tab);
  }
  // Asking the strip for each place would count from its first tab each time.
  Panes strip_tabs(strip->begin(), strip->end());
  for (const bool all : {false, true}) {
    size_t place = 0;
    for (auto* tab : plan) {
      const auto panes = tab->IsSplit() ? SplitPanes(tab) : Panes{tab};
      if (panes.front() != tab)
        continue;
      while (place < strip_tabs.size() &&
             !InSidebar(spaces, strip_tabs[place]))
        ++place;
      if (place < strip_tabs.size() && strip_tabs[place] == tab) {
        place += panes.size();
        continue;
      }
      if (all || std::ranges::contains(moved, tab)) {
        const int from = strip->GetIndexOfTab(tab);
        const int target = static_cast<int>(place);
        // The tabs above the place go up by one unit when this one leaves.
        const int to =
            from < target ? target - static_cast<int>(panes.size()) : target;
        if (tab->IsSplit())
          strip->MoveSplitTo(*tab->GetSplit(), to, tab->IsPinned(),
                             std::nullopt);
        else
          strip->MoveWebContentsAt(from, to, /*select_after_move=*/false);
        strip_tabs.assign(strip->begin(), strip->end());
      }
      place = strip->GetIndexOfTab(tab) + panes.size();
    }
  }
}

}  // namespace

bool ValidSpace(const std::string& name,
                const std::optional<std::string>& icon) {
  return !base::TrimWhitespaceASCII(name, base::TRIM_ALL).empty() &&
         name.size() <= 400 && (!icon || icon->size() <= 64);
}

void ShowStart(BrowserWindowInterface* window) {
  auto* spaces = WindowSpaces::MaybeFrom(window);
  if (window->GetType() != BrowserWindowInterface::TYPE_NORMAL || !spaces ||
      spaces->little() || !OwnsNewTab(window->GetProfile())) {
    chrome::AddTabAt(window, GURL(), -1, true);
    return;
  }
  ShowEmpty(window, *spaces->Find(spaces->active()));
}

void InitializeWindow(BrowserWindowInterface* window) {
  if (CreatingLittleWindow())
    WindowSpaces::From(window).MarkLittle();
  WindowSpaces::From(window).Initialize(window, !creating_unsynced_window,
                                        base::BindRepeating(&RestorePreview));
  if (auto* archive = Archive::For(window->GetProfile()))
    archive->Watch(window);
}

bool CreatingLittleWindow() {
  return creating_little_window;
}

BrowserWindowInterface* RestoreWaitingSession(Profile* profile) {
  if (profile->IsOffTheRecord())
    return nullptr;
  auto* service = SessionServiceFactory::GetForProfile(profile);
  if (!service || service->had_window() ||
      !service->RestoreIfNecessary(StartupTabs(), /*restore_apps=*/false))
    return nullptr;
  return RegularWindow(profile);
}

BrowserWindowInterface* OpenUnsyncedWindow(Profile* profile, bool little) {
  // Before the marks below, which would also apply to the restored windows.
  if (!little)
    RestoreWaitingSession(profile);
  base::AutoReset<bool> popup(&creating_little_window, little);
  base::AutoReset<bool> unsynced(&creating_unsynced_window, true);
  return chrome::OpenEmptyWindow(profile, false);
}

bool IsActiveInWindow(BrowserWindowInterface* window, tabs::TabInterface* tab) {
  const auto& preview = WindowSpaces::From(window).placeholder_tab();
  return preview.empty()
             ? tab->GetBrowserWindowInterface() == window && tab->IsActivated()
             : preview == OpenTabData::Id(tab);
}

void RestorePreview(BrowserWindowInterface* window) {
  auto& spaces = WindowSpaces::From(window);
  if (!spaces.closing() && !spaces.transferring() &&
      !spaces.placeholder_tab().empty()) {
    auto* tab =
        OpenTabData::Find(window->GetProfile(), spaces.placeholder_tab());
    if (tab && !OpenTabData::From(tab).Locked(spaces))
      ActivateInWindow(window, tab);
  }
}

std::vector<std::string> SidebarItems(BrowserWindowInterface* window,
                                      bool strip_wins) {
  auto& spaces = WindowSpaces::From(window);
  std::vector<OrderedTab> tabs;
  int index = 0;
  for (auto* owner : Owners(window)) {
    std::optional<split_tabs::SplitTabId> split;
    for (auto* tab : *owner->GetTabStripModel()) {
      if (!InSidebar(spaces, tab))
        continue;
      const auto& data = OpenTabData::From(tab);
      tabs.push_back({OpenTabData::Id(tab), data.kind(), data.space(),
                      data.folder().value_or(""), index,
                      split && tab->GetSplit() == split});
      split = tab->GetSplit();
    }
    ++index;
  }
  return ArrangeIds(spaces.all(), spaces.folders(), tabs, spaces.Order(window),
                    strip_wins);
}

Panes SidebarTabs(BrowserWindowInterface* window) {
  return SidebarTabs(window, SidebarItems(window));
}

Panes SidebarTabs(BrowserWindowInterface* window,
                  const std::vector<std::string>& items) {
  Panes tabs;
  for (const auto& id : items) {
    if (auto* tab = OpenTabData::Find(window->GetProfile(), id))
      tabs.push_back(tab);
  }
  return tabs;
}

void SettleOrder(BrowserWindowInterface* window) {
  auto items = SidebarItems(window);
  WindowSpaces::From(window).Order(window) = std::move(items);
}

void ApplyOrder(BrowserWindowInterface* window,
                std::vector<std::string> order,
                const Panes& moved) {
  auto& saved = WindowSpaces::From(window).Order(window);
  saved = std::move(order);
  const auto items = SidebarItems(window, /*strip_wins=*/false);
  saved = items;
  const auto owners = Owners(window);
  for (auto* owner : owners)
    ArrangeStrip(owner, items, moved);
  // Save notifies peer observers, so update every window before publishing.
  for (auto* owner : owners)
    WindowSpaces::From(owner).Save(owner);
}

void WindowSpaces::ReorderSpaces(BrowserWindowInterface* window,
                                 const std::vector<std::string>& ordered_ids) {
  // The strips still have the old order. Read it before the Spaces change, or
  // their tabs would exchange places with those of other Spaces.
  auto items = SidebarItems(window);
  for (auto* owner : Owners(window)) {
    auto& state = From(owner);
    std::vector<Space> reordered;
    reordered.reserve(state.spaces_.size());
    base::flat_set<std::string> seen;
    for (const auto& id : ordered_ids) {
      if (!seen.insert(id).second)
        continue;
      auto it = std::ranges::find(state.spaces_, id, &Space::id);
      if (it != state.spaces_.end())
        reordered.push_back(*it);
    }
    // Omitted Spaces keep their relative order at the end.
    for (const auto& space : state.spaces_) {
      if (seen.insert(space.id).second)
        reordered.push_back(space);
    }
    state.spaces_ = std::move(reordered);
  }
  ApplyOrder(window, std::move(items));
}

void ActivateInWindow(BrowserWindowInterface* window,
                      tabs::TabInterface* tab,
                      bool exchange_active) {
  auto* source = tab->GetBrowserWindowInterface();
  const auto& data = OpenTabData::From(tab);
  if (data.lock_tab() || data.Locked(WindowSpaces::From(source)) ||
      data.Locked(WindowSpaces::From(window)))
    return;
  if (source != window) {
    PeekStack::CloseDismissed(source);
    auto* from = source->GetTabStripModel();
    auto* to = window->GetTabStripModel();
    auto panes = tab->IsSplit() ? SplitPanes(tab) : Panes{tab};
    Panes previews, owners;
    for (auto* pane : panes) {
      for (auto* preview : OpenTabData::From(pane).peeks()) {
        previews.push_back(preview);
        owners.push_back(pane);
      }
    }
    std::string departed_active;
    if (auto* src_active = from->GetActiveTab()) {
      if (auto* parent = OpenTabData::From(src_active).parent()) {
        src_active = parent;
      }
      if (std::ranges::contains(panes, src_active)) {
        departed_active = OpenTabData::Id(src_active);
      }
    }
    auto& source_spaces = WindowSpaces::From(source);
    const bool shared = std::ranges::contains(Owners(window), source);
    if (shared)
      SettleOrder(window);
    auto moving = source_spaces.BeginTransfer();
    if (!departed_active.empty())
      source_spaces.SetPlaceholder(source, departed_active);
    // An empty strip closes its window. Exchange the receiving window's
    // outgoing tab when possible. The blank keeps the strip alive during the
    // exchange, and stays under the preview when there is no such tab.
    tabs::TabInterface* exchange = nullptr;
    if (static_cast<size_t>(from->count()) == panes.size() + previews.size()) {
      auto* outgoing = to->GetActiveTab();
      if (exchange_active && outgoing && !outgoing->IsSplit() &&
          !OpenTabData::From(outgoing).lock_tab() &&
          !OpenTabData::From(outgoing).parent() &&
          !OpenTabData::From(outgoing).glance())
        exchange = outgoing;
      source_spaces.EnsureBlank(source, /*select=*/true);
    }
    for (auto* preview : previews) {
      PeekStack::Release(preview);
    }
    const int index =
        WindowSpaces::From(window).ConstrainIndex(*to, tab, to->count());
    const bool pinned = tab->IsPinned();
    if (tab->IsSplit()) {
      auto collection = from->DetachSplitTabForInsertion(*tab->GetSplit());
      to->InsertDetachedSplitTabAt(std::move(collection), index, pinned);
    } else {
      auto detached = from->DetachTabForInsertion(tab->GetHandle());
      to->InsertDetachedTabAt(
          index, std::move(detached),
          pinned ? AddTabTypes::ADD_PINNED : AddTabTypes::ADD_NONE);
    }
    for (size_t i = 0; i < previews.size(); ++i) {
      auto detached = from->DetachTabForInsertion(previews[i]->GetHandle());
      to->InsertDetachedTabAt(to->count(), std::move(detached), 0);
      PeekStack::Push(owners[i], previews[i]);
    }
    if (exchange) {
      const bool pin = exchange->IsPinned();
      auto detached = to->DetachTabForInsertion(exchange->GetHandle());
      from->InsertDetachedTabAt(
          source_spaces.ConstrainIndex(*from, exchange, from->count()),
          std::move(detached),
          pin ? AddTabTypes::ADD_PINNED : AddTabTypes::ADD_NONE);
      from->ActivateTab(exchange->GetHandle());
      source_spaces.DiscardUnusedBlank(source);
    }
    if (shared)
      ApplyOrder(window, WindowSpaces::From(window).Order(window));
  }
  WindowSpaces::From(window).ClearPlaceholder(window);
  ActivateTab(tab);
}

void ReturnTabs(BrowserWindowInterface* window, bool transfer) {
  auto& spaces = WindowSpaces::From(window);
  // Window close has passed its beforeunload checks. Remove transient
  // previews before session and recently-closed window snapshots are made.
  PeekStack::CloseAll(window);
  if (!transfer)
    return;
  auto peers = spaces.Peers(window);
  if (peers.empty()) {
    return;
  }
  BrowserWindowInterface* peer = peers.front();
  auto* from = window->GetTabStripModel();
  auto* to = peer->GetTabStripModel();
  auto& peer_spaces = WindowSpaces::From(peer);
  const std::string peer_placeholder = peer_spaces.placeholder_tab();
  Panes groups;
  Panes singles;
  for (auto* tab : *from) {
    const auto& data = OpenTabData::From(tab);
    if (data.parent() || data.lock_tab()) {
      continue;
    }
    if (data.kind() != TabKind::kEssential && !peer_spaces.Find(data.space())) {
      continue;
    }
    // Each window opens with a New Tab page. Do not collect the unused ones.
    if (OpenTabData::UnusedNewTab(tab) &&
        OpenTabData::Id(tab) != peer_placeholder) {
      continue;
    }
    if (tab->IsSplit()) {
      if (SplitPanes(tab).front() == tab) {
        groups.push_back(tab);
      }
    } else {
      singles.push_back(tab);
    }
  }
  tabs::TabInterface* restore_active = nullptr;
  for (auto* tab : groups) {
    auto panes = SplitPanes(tab);
    for (auto* pane : panes) {
      if (!peer_placeholder.empty() &&
          OpenTabData::Id(pane) == peer_placeholder) {
        restore_active = pane;
      }
    }
    const int index = peer_spaces.ConstrainIndex(*to, tab, to->count());
    const bool pinned = tab->IsPinned();
    auto collection = from->DetachSplitTabForInsertion(*tab->GetSplit());
    to->InsertDetachedSplitTabAt(std::move(collection), index, pinned);
  }
  for (auto* tab : singles) {
    if (!peer_placeholder.empty() && OpenTabData::Id(tab) == peer_placeholder) {
      restore_active = tab;
    }
    const int index = peer_spaces.ConstrainIndex(*to, tab, to->count());
    const bool pinned = tab->IsPinned();
    auto detached = from->DetachTabForInsertion(tab->GetHandle());
    to->InsertDetachedTabAt(
        index, std::move(detached),
        pinned ? AddTabTypes::ADD_PINNED : AddTabTypes::ADD_NONE);
  }
  if (restore_active &&
      !OpenTabData::From(restore_active).Locked(peer_spaces)) {
    peer_spaces.ClearPlaceholder(peer);
    ActivateTab(restore_active);
  }
  // SidebarStore::WindowClosing() saved the order that had both windows.
  ApplyOrder(peer, peer_spaces.Order(peer));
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

bool CanStartNativeSplit(BrowserWindowInterface* window) {
  auto* active = window->GetTabStripModel()->GetActiveTab();
  if (!active || active->IsSplit() ||
      window->GetType() != BrowserWindowInterface::TYPE_NORMAL)
    return false;
  const auto& spaces = WindowSpaces::From(window);
  const auto& data = OpenTabData::From(active);
  // Chromium saves the original index before inserting the new partner.
  // Blanks and Folder members can move during insertion. Essentials can't
  // be paired with the new Space-local tab either.
  return !spaces.little() && !spaces.Locked(spaces.active()) &&
         data.Visible(spaces) && !data.parent() && !data.folder() &&
         data.kind() != TabKind::kEssential;
}

std::string CreateSplit(Panes panes,
                        std::string_view layout,
                        std::optional<split_tabs::SplitTabId> restore) {
  if (panes.size() < 2 ||
      (layout != "grid" && layout != "vsep" && layout != "hsep"))
    return "invalid-split";
  auto* window = panes.front()->GetBrowserWindowInterface();
  auto* strip = window->GetTabStripModel();
  auto& spaces = WindowSpaces::From(window);
  if (spaces.little())
    return "popup";
  if (panes.size() > 4) {
    if (!restore)
      spaces.ShowSplitLimit();
    return "split-limit";
  }
  if (window->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return "popup";
  }
  std::vector<tabs::TabHandle> handles;
  const auto& first_data = OpenTabData::From(panes.front());
  for (auto* pane : panes) {
    const auto& data = OpenTabData::From(pane);
    if (pane->GetBrowserWindowInterface() != window || data.parent() ||
        (!restore && !data.Visible(spaces)) ||
        data.kind() != first_data.kind() ||
        data.space() != first_data.space() ||
        pane->IsPinned() != panes.front()->IsPinned() ||
        data.folder() != first_data.folder() ||
        (data.kind() == TabKind::kEssential && spaces.separate_essentials() &&
         data.container() != first_data.container())) {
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
    // A restored grid knows on which side its single pane is.
    auto& data = OpenTabData::From(pane);
    if (!restore || data.grid() != (layout == "grid"))
      data.SetGrid(pane, layout == "grid");
  }
  // Chromium builds a split in strip order. Put the requested panes in
  // that order first, even when they were inserted newest first.
  int start = strip->GetIndexOfTab(panes.front());
  for (auto* pane : panes) {
    start = std::min(start, strip->GetIndexOfTab(pane));
  }
  for (auto* pane : panes) {
    int index = strip->GetIndexOfTab(pane);
    if (index != start) {
      strip->MoveWebContentsAt(index, start, false);
    }
    ++start;
  }
  const auto orientation = layout == "hsep"
                               ? split_tabs::SplitTabLayout::kStacked
                               : split_tabs::SplitTabLayout::kSideBySide;
  if (restore) {
    std::vector<int> indices;
    for (auto* pane : panes)
      indices.push_back(strip->GetIndexOfTab(pane));
    strip->RestoreSplit(*restore, indices,
                        split_tabs::SplitTabVisualData(orientation));
    return {};
  }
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

void Unsplit(TabStripModel* strip, split_tabs::SplitTabId id) {
  if (!strip || !strip->ListSplits().contains(id))
    return;
  if (auto* split = strip->GetSplitData(id)) {
    for (auto* pane : split->ListTabs()) {
      OpenTabData::From(pane).SetGrid(pane, false);
    }
  }
  strip->RemoveSplit(id);
}

bool SwapSplitPanes(tabs::TabInterface* a, tabs::TabInterface* b) {
  if (!a || !b || a == b || !a->IsSplit() || a->GetSplit() != b->GetSplit())
    return false;
  auto* window = a->GetBrowserWindowInterface();
  if (b->GetBrowserWindowInterface() != window)
    return false;
  auto* strip = window->GetTabStripModel();
  const auto id = *a->GetSplit();
  auto* split = strip->GetSplitData(id);
  if (!split)
    return false;
  auto panes = split->ListTabs();
  auto it_a = std::ranges::find(panes, a);
  auto it_b = std::ranges::find(panes, b);
  if (it_a == panes.end() || it_b == panes.end())
    return false;
  const auto visual = *split->visual_data();
  std::iter_swap(it_a, it_b);
  {
    auto arranging = WindowSpaces::From(window).BeginArrange();
    strip->RemoveSplit(id);
    int start = strip->GetIndexOfTab(panes.front());
    for (auto* pane : panes)
      start = std::min(start, strip->GetIndexOfTab(pane));
    std::vector<int> indices;
    indices.reserve(panes.size());
    for (auto* pane : panes) {
      const int index = strip->GetIndexOfTab(pane);
      if (index != start)
        strip->MoveWebContentsAt(index, start, /*select_after_move=*/false);
      indices.push_back(start++);
    }
    strip->RestoreSplit(id, indices, visual);
  }
  // Keep focus with the moved page without re-entering activation.
  if (!a->IsActivated())
    ActivateTab(a);
  else
    a->GetContents()->Focus();
  SettleOrder(window);
  WindowSpaces::From(window).Save(window);
  return true;
}

bool SwapAdjacentPane(tabs::TabInterface* tab, bool next) {
  if (!tab || !tab->IsSplit())
    return false;
  const auto panes = SplitPanes(tab);
  if (panes.size() < 2)
    return false;
  const auto it = std::ranges::find(panes, tab);
  if (it == panes.end())
    return false;
  const size_t index = static_cast<size_t>(it - panes.begin());
  const size_t other =
      next ? (index + 1) % panes.size()
           : (index + panes.size() - 1) % panes.size();
  return SwapSplitPanes(tab, panes[other]);
}

namespace {

// An Essential belongs to every Space and stays in its place. Its page joins
// the split as a normal tab of this Space.
tabs::TabInterface* CopyToSpace(tabs::TabInterface* essential) {
  auto* strip = essential->GetBrowserWindowInterface()->GetTabStripModel();
  return strip->GetTabAtIndex(strip->InsertWebContentsAt(
      strip->count(), essential->GetContents()->Clone(),
      AddTabTypes::ADD_NONE));
}

// Takes a Peek out of its stack, into the Space and the folder of its source.
void MoveToSource(tabs::TabInterface* peek) {
  auto& data = OpenTabData::From(peek);
  const auto& source = OpenTabData::From(data.parent());
  auto& spaces = WindowSpaces::From(peek->GetBrowserWindowInterface());
  PeekStack::Release(peek);
  data.Move(peek, source.kind() == TabKind::kEssential ? spaces.active()
                                                       : source.space());
  if (source.folder())
    MoveTabToFolder(peek, spaces.FindFolder(*source.folder()));
}

}  // namespace

void ExpandPeek(tabs::TabInterface* peek) {
  auto* window = peek->GetBrowserWindowInterface();
  auto* strip = window->GetTabStripModel();
  auto* source = OpenTabData::From(peek).parent();
  MoveToSource(peek);
  const auto panes = source->IsSplit() ? SplitPanes(source) : Panes{source};
  const int from = strip->GetIndexOfTab(peek);
  const int last = strip->GetIndexOfTab(panes.back());
  const int to = last + (from > last);
  if (from != to && source->IsPinned() == peek->IsPinned())
    strip->MoveWebContentsAt(from, to, peek->IsActivated());
  if (peek->IsActivated())
    peek->GetContents()->Focus();
}

bool RunGlance(BrowserWindowInterface* window, GlanceCommand command) {
  auto* peek = window->GetTabStripModel()->GetActiveTab();
  auto* source = peek ? OpenTabData::From(peek).parent() : nullptr;
  if (!source) {
    return false;
  }
  if (command == GlanceCommand::kClose) {
    PeekStack::Dismiss(peek);
    return true;
  }
  if (command == GlanceCommand::kExpand) {
    ExpandPeek(peek);
    return true;
  }
  if (source->IsSplit() && SplitPanes(source).size() == 4) {
    WindowSpaces::From(window).ShowSplitLimit();
    return false;
  }
  MoveToSource(peek);
  Panes panes;
  if (OpenTabData::From(source).kind() == TabKind::kEssential) {
    panes = {CopyToSpace(source)};
  } else {
    panes = source->IsSplit() ? SplitPanes(source) : Panes{source};
    if (source->IsPinned() && !OpenTabData::From(source).folder())
      SetTabKind(peek, TabKind::kPinned);
  }
  panes.push_back(peek);
  RecordMove(window->GetProfile(), kMoveSplit);
  CreateSplit(std::move(panes), "vsep");
  // The source page is on screen again. The rest of its stack has no place
  // there.
  PeekStack::Close(source);
  return true;
}

bool LacksPageFor(BrowserWindowInterface* window, int command) {
  static constexpr auto kPageCommands = std::to_array<int>(
      {IDC_BACK,
       IDC_FORWARD,
       IDC_RELOAD,
       IDC_RELOAD_BYPASSING_CACHE,
       IDC_RELOAD_CLEARING_CACHE,
       IDC_STOP,
       IDC_DUPLICATE_TAB,
       IDC_MOVE_TAB_TO_NEW_WINDOW,
       IDC_WINDOW_PIN_TAB,
       IDC_WINDOW_MUTE_SITE,
       IDC_BOOKMARK_THIS_TAB,
       IDC_READING_LIST_MENU_ADD_TAB,
       IDC_SHOW_READING_MODE,
       IDC_SHOW_TRANSLATE,
       IDC_FIND,
       IDC_FIND_NEXT,
       IDC_FIND_PREVIOUS,
       IDC_PRINT,
       IDC_BASIC_PRINT,
       IDC_SAVE_PAGE,
       IDC_ZOOM_PLUS,
       IDC_ZOOM_NORMAL,
       IDC_ZOOM_MINUS,
       IDC_COPY_URL,
       IDC_EMAIL_PAGE_LOCATION,
       IDC_QRCODE_GENERATOR,
       IDC_ROUTE_MEDIA,
       IDC_SEND_TAB_TO_SELF,
       IDC_SHARING_HUB,
       IDC_SHARING_HUB_SCREENSHOT,
       IDC_CREATE_SHORTCUT,
       IDC_INSTALL_PWA,
       IDC_VIEW_SOURCE,
       IDC_DEV_TOOLS,
       IDC_DEV_TOOLS_CONSOLE,
       IDC_DEV_TOOLS_INSPECT,
       IDC_DEV_TOOLS_TOGGLE});
  if (command == IDC_SHOW_TRANSLATE && !translate::IsFeatureAvailable()) {
    return true;
  }
  const auto* contents = window->GetTabStripModel()->GetActiveWebContents();
  return contents && OpenTabData::IsLockTab(contents) &&
         std::ranges::contains(kPageCommands, command);
}

std::string SplitWithNewTab(Panes panes, std::string_view layout) {
  if (panes.empty())
    return "invalid-split";
  auto* source = panes.front();
  auto* window = source->GetBrowserWindowInterface();
  auto& spaces = WindowSpaces::From(window);
  const auto& place = OpenTabData::From(source);
  if (window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      spaces.little())
    return "popup";
  // Reject before NewTab: it replaces a Space blank and changes the selection.
  for (auto* pane : panes) {
    const auto& data = OpenTabData::From(pane);
    if (pane->GetBrowserWindowInterface() != window || !data.Visible(spaces) ||
        data.parent() || data.kind() != place.kind() ||
        data.space() != place.space() || data.folder() != place.folder())
      return "incompatible-tabs";
  }
  if (panes.size() >= 4) {
    spaces.ShowSplitLimit();
    return "split-limit";
  }
  const TabKind kind = place.kind();
  if (kind == TabKind::kEssential) {
    if (spaces.Locked(spaces.active()))
      return "space-locked";
    // The tile stays. Copies of its pages go into the Space.
    for (auto*& pane : panes)
      pane = CopyToSpace(pane);
  }
  const auto folder = place.folder();
  auto* strip = window->GetTabStripModel();
  auto space_guard = spaces.SetInsertionSpace(
      kind == TabKind::kEssential ? spaces.active() : place.space());
  auto* before = strip->GetActiveTab();
  chrome::NewTab(window, NewTabTypes::kNewTabCommand);
  auto* created = strip->GetActiveTab();
  if (!created || created == before || std::ranges::contains(panes, created))
    return "no-new-tab";
  if (folder)
    MoveTabToFolder(created, spaces.FindFolder(*folder));
  else if (kind == TabKind::kPinned)
    SetTabKind(created, TabKind::kPinned);
  panes.push_back(created);
  return CreateSplit(std::move(panes), layout);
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
    RecordMove(tab->GetBrowserWindowInterface()->GetProfile(), kMoveSplit);
    CreateSplit(std::move(panes), "vsep");
  }
}

void ActivateTab(tabs::TabInterface* tab) {
  const auto& data = OpenTabData::From(tab);
  if (data.lock_tab() ||
      data.Locked(WindowSpaces::From(tab->GetBrowserWindowInterface())))
    return;
  // Activating it again starts no load that could ask.
  if (data.MissingContainer(tab) && tab->IsActivated())
    HoldMissingContainer(tab);
  if (auto* preview = OpenTabData::From(tab).glance()) {
    tab = preview;
  }
  tab->GetBrowserWindowInterface()->GetTabStripModel()->ActivateTab(
      tab->GetHandle());
  tab->GetContents()->Focus();
}

tabs::TabInterface* TabToResume(BrowserWindowInterface* window,
                                const Space& space,
                                const Panes& tabs) {
  // Only the tab that this Space showed last may load.
  auto* last = OpenTabData::Find(window->GetProfile(), space.last_tab);
  return last && std::ranges::contains(tabs, last) &&
                 OpenTabData::From(last).VisibleIn(WindowSpaces::From(window),
                                                   space.id)
             ? last
             : nullptr;
}

void ActivateSpace(BrowserWindowInterface* window,
                   const Space& space,
                   bool cycling) {
  auto& spaces = WindowSpaces::From(window);
  if (spaces.Locked(space.id)) {
    spaces.lock()->Enter(window, space.id, cycling);
    return;
  }
  auto* active = window->GetTabStripModel()->GetActiveTab();
  if (space.id == spaces.active() && active &&
      !OpenTabData::From(active).lock_tab())
    return;
  spaces.lock_state.settle.Stop();
  spaces.lock_state.waiting_for.clear();
  if (auto* last = TabToResume(window, space, SidebarTabs(window))) {
    const bool essential =
        OpenTabData::From(last).kind() == TabKind::kEssential;
    if (essential)
      spaces.SelectEssentialIn(space);
    ActivateInWindow(window, last);
    // The same Essential can already be active for the previous Space.
    if (essential)
      spaces.Selected(last);
  } else {
    ShowEmpty(window, space);
  }
}

bool DeleteSpace(BrowserWindowInterface* window,
                 std::string id,
                 bool user_gesture) {
  auto& spaces = WindowSpaces::From(window);
  if (spaces.all().size() <= 1 || !spaces.Find(id) || spaces.Locked(id) ||
      !SidebarRefusal(window).empty())
    return false;
  std::string fallback_space;
  for (const auto& s : spaces.all()) {
    if (s.id != id && !spaces.Locked(s.id)) {
      fallback_space = s.id;
      break;
    }
  }
  // A locked replacement would start asynchronous authentication while
  // deleting the Space that cancellation would have to return to.
  if (fallback_space.empty())
    return false;
  auto windows = spaces.Peers(window);
  windows.push_back(window);
  for (auto* w : windows) {
    auto& local = WindowSpaces::From(w);
    if (local.active() == id) {
      const auto* next = local.Find(fallback_space);
      CHECK(next);
      ActivateSpace(w, *next);
    }
  }
  std::vector<tabs::TabHandle> to_close;
  for (auto* w : windows) {
    for (auto* tab : *w->GetTabStripModel()) {
      const auto& data = OpenTabData::From(tab);
      if (data.kind() == TabKind::kEssential)
        continue;
      if (data.space() == id)
        to_close.push_back(tab->GetHandle());
    }
  }
  const uint32_t close_types =
      user_gesture ? (CLOSE_USER_GESTURE | CLOSE_CREATE_HISTORICAL_TAB)
                   : CLOSE_NONE;
  for (auto handle : to_close) {
    auto* tab = handle.Get();
    if (!tab)
      continue;
    auto* owner = tab->GetBrowserWindowInterface();
    auto* strip = owner->GetTabStripModel();
    if (strip->count() == 1)
      ShowStart(owner);
    strip->CloseTab(handle, close_types);
  }
  // A page can veto close in beforeunload. Retain the Space if any owned
  // non-Essential tab survived.
  for (auto* w : windows) {
    for (auto* tab : *w->GetTabStripModel()) {
      const auto& data = OpenTabData::From(tab);
      if (data.kind() != TabKind::kEssential && data.space() == id)
        return false;
    }
  }
  spaces.RemoveSpace(window, id);
  return !spaces.Find(id);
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
  if (key.key_code() == ui::VKEY_ESCAPE && !key.modifiers()) {
    auto* tab = window->GetTabStripModel()->GetActiveTab();
    return tab && OpenTabData::From(tab).parent() &&
           RunGlance(window, GlanceCommand::kClose);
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
    if (list[index].id != spaces.active())
      RecordMove(window->GetProfile(), kMoveSpace);
    ActivateSpace(window, list[index]);
    return true;
  }
  if (key.modifiers() == cycle &&
      (key.key_code() == ui::VKEY_LEFT || key.key_code() == ui::VKEY_RIGHT)) {
    CycleSpace(window, key.key_code() == ui::VKEY_RIGHT);
    return true;
  }
  return false;
}

void CycleSpace(BrowserWindowInterface* window, bool next) {
  auto& spaces = WindowSpaces::From(window);
  const auto& list = spaces.all();
  size_t index =
      std::ranges::find(list, spaces.active(), &Space::id) - list.begin();
  if (list.size() <= 1 || ((next ? index + 1 == list.size() : index == 0) &&
                           !window->GetProfile()->GetPrefs()->GetBoolean(
                               "open.spaces.wrap_around")))
    return;
  index = (index + (next ? 1 : list.size() - 1)) % list.size();
  RecordMove(window->GetProfile(), kMoveSpace);
  ActivateSpace(window, list[index], /*cycling=*/true);
}

std::string SidebarRefusal(BrowserWindowInterface* window) {
  return WindowSpaces::From(window).Shares(window)
             ? std::string(SidebarStore::For(window->GetProfile())->Refusal())
             : std::string();
}

std::string SetTabKind(tabs::TabInterface* tab, TabKind kind) {
  const auto& data = OpenTabData::From(tab);
  const auto& state = WindowSpaces::From(tab->GetBrowserWindowInterface());
  if (data.lock_tab() || data.Locked(state) ||
      (data.kind() == TabKind::kEssential && state.Locked(state.active())))
    return "space-locked";
  if (data.kind() == kind) {
    return {};
  }
  auto* window = tab->GetBrowserWindowInterface();
  if (window->GetProfile()->IsOffTheRecord()) {
    return "private-window";
  }
  return MoveItems(window, {OpenTabData::Id(tab)},
                   {.section = kind,
                    .space = data.kind() == TabKind::kEssential
                                 ? state.active()
                                 : data.space()});
}

bool MoveTab(tabs::TabInterface* tab, const Space& space) {
  const auto& data = OpenTabData::From(tab);
  return data.kind() != TabKind::kEssential &&
         (data.space() == space.id ||
          MoveItems(tab->GetBrowserWindowInterface(), {OpenTabData::Id(tab)},
                    {.section = data.kind(), .space = space.id})
              .empty());
}

namespace {

// The pinned items of each folder, or of each Space outside its folders.
using PinnedGroups =
    std::map<std::pair<std::string, std::optional<std::string>>,
             std::vector<PinnedItem>>;

PinnedGroups CollectPinnedItems(BrowserWindowInterface* window,
                                const std::vector<std::string>& items) {
  PinnedGroups siblings;
  const auto& state = WindowSpaces::From(window);
  for (const auto& id : items) {
    if (const auto* folder = state.FindFolder(id)) {
      siblings[{folder->space, folder->parent}].push_back(
          {nullptr, folder, {}});
      continue;
    }
    auto* tab = OpenTabData::Find(window->GetProfile(), id);
    const auto& data = OpenTabData::From(tab);
    if (data.kind() == TabKind::kPinned)
      siblings[{data.space(), data.folder()}].push_back({tab, nullptr, {}});
  }
  return siblings;
}

// True when the tab or folder is in the section, Space and folder of `place`.
bool IsIn(const Profile* profile,
          const WindowSpaces& spaces,
          const std::string& id,
          const MoveTarget& place) {
  if (const auto* folder = spaces.FindFolder(id)) {
    return place.section == TabKind::kPinned && folder->space == place.space &&
           folder->parent.value_or("") == place.folder;
  }
  const auto& data = OpenTabData::From(OpenTabData::Find(profile, id));
  return data.kind() == place.section &&
         (data.kind() == TabKind::kEssential || data.space() == place.space) &&
         data.folder().value_or("") == place.folder;
}

}  // namespace

std::string MoveToEdge(tabs::TabInterface* tab, bool first) {
  auto* window = tab->GetBrowserWindowInterface();
  const auto& spaces = WindowSpaces::From(window);
  const auto& data = OpenTabData::From(tab);
  MoveTarget target{.section = data.kind(),
                    .space = data.space(),
                    .folder = data.folder().value_or(""),
                    .before = first};
  const auto panes = tab->IsSplit() ? SplitPanes(tab) : Panes{tab};
  for (const auto& id : SidebarItems(window)) {
    if (!IsIn(window->GetProfile(), spaces, id, target) ||
        std::ranges::contains(panes,
                              OpenTabData::Find(window->GetProfile(), id)))
      continue;
    target.neighbor = id;
    if (first)
      break;
  }
  return target.neighbor.empty()
             ? std::string()
             : MoveItems(window, {OpenTabData::Id(tab)}, target);
}

namespace {

// True for a tab of a window that has its own Spaces. Tabs of a private window
// are in another profile.
bool CanTake(BrowserWindowInterface* window, tabs::TabInterface* tab) {
  auto* source = tab->GetBrowserWindowInterface();
  const auto& data = OpenTabData::From(tab);
  return source->GetProfile() == window->GetProfile() &&
         source->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
         !std::ranges::contains(Owners(window), source) && !data.parent() &&
         !data.lock_tab() && !data.Locked(WindowSpaces::From(source));
}

}  // namespace

void TakeTab(BrowserWindowInterface* window,
             tabs::TabInterface* tab,
             const Space& space) {
  auto* source = tab->GetBrowserWindowInterface();
  auto& spaces = WindowSpaces::From(source);
  const auto panes = tab->IsSplit() ? SplitPanes(tab) : Panes{tab};
  if (spaces.KeepSpace(source, panes)) {
    spaces.SelectEmpty(*spaces.Find(spaces.active()));
    spaces.EnsureBlank(source, /*select=*/true);
  }
  for (auto* pane : panes) {
    auto& data = OpenTabData::From(pane);
    if (data.folder())
      data.SetFolder(pane, nullptr);
    data.SetDetachedSpace(space);
    for (auto* preview : data.peeks())
      OpenTabData::From(preview).SetDetachedSpace(space);
  }
  ActivateInWindow(window, tab, /*exchange_active=*/false);
  // The tab does not come back when its old window gets the focus.
  spaces.ClearPlaceholder(source);
  if (!spaces.synced() && SidebarTabs(source).empty())
    source->GetWindow()->Close();
}

std::string CheckTarget(BrowserWindowInterface* window,
                        const MoveTarget& target) {
  auto& spaces = WindowSpaces::From(window);
  const bool essential = target.section == TabKind::kEssential;
  if (auto refusal = SidebarRefusal(window); !refusal.empty())
    return refusal;
  if (target.section != TabKind::kNormal &&
      window->GetProfile()->IsOffTheRecord())
    return "private-window";
  if (!essential && !spaces.Find(target.space))
    return "unknown-space";
  if (spaces.Locked(essential ? spaces.active() : target.space))
    return "space-locked";
  const Folder* parent = spaces.FindFolder(target.folder);
  if (!target.folder.empty()) {
    if (!parent || target.section != TabKind::kPinned ||
        parent->space != target.space)
      return "unknown-folder";
    if (parent->is_live_folder)
      return "live-folder";
  }
  return {};
}

std::string MoveItems(BrowserWindowInterface* window,
                      const std::vector<std::string>& ids,
                      const MoveTarget& target) {
  if (auto error = CheckTarget(window, target); !error.empty())
    return error;
  auto& spaces = WindowSpaces::From(window);
  const auto* profile = window->GetProfile();
  const bool essential = target.section == TabKind::kEssential;
  const Folder* parent = spaces.FindFolder(target.folder);

  // Collect the tabs that move, and everything that keeps its place.
  const auto items = SidebarItems(window);
  const Folder* folder = ids.size() == 1 ? spaces.FindFolder(ids[0]) : nullptr;
  Panes tabs, taken;
  if (folder) {
    if (target.section != TabKind::kPinned)
      return "unsupported-section";
    if (spaces.Locked(folder->space))
      return "space-locked";
    size_t height = 0;
    for (const auto& other : spaces.folders()) {
      for (const Folder* above = &other; above;
           above = above->parent ? spaces.FindFolder(*above->parent)
                                 : nullptr) {
        if (above != folder)
          continue;
        if (&other == parent)
          return "folder-cycle";
        height = std::max(
            height, spaces.FolderLevel(other) - spaces.FolderLevel(*folder));
      }
    }
    if ((parent ? spaces.FolderLevel(*parent) + 1 : 0) + height >=
        kMaxFolderDepth)
      return "folder-depth";
    for (auto* tab : SidebarTabs(window)) {
      if (spaces.Contains(*folder, tab))
        tabs.push_back(tab);
    }
  } else {
    std::set<std::string> wanted;
    for (const auto& id : ids) {
      auto* tab = OpenTabData::Find(profile, id);
      const bool here = std::ranges::contains(items, id);
      if (!tab || (!here && !CanTake(window, tab)))
        return "unknown-tab";
      for (auto* pane : tab->IsSplit() ? SplitPanes(tab) : Panes{tab}) {
        if (here)
          wanted.insert(OpenTabData::Id(pane));
        else if (!std::ranges::contains(taken, pane))
          taken.push_back(pane);
      }
    }
    for (auto* tab : SidebarTabs(window)) {
      if (wanted.contains(OpenTabData::Id(tab)))
        tabs.push_back(tab);
    }
    tabs.insert(tabs.end(), taken.begin(), taken.end());
    if (tabs.empty())
      return "unknown-tab";
  }
  auto candidates = SidebarTabs(window);
  candidates.insert(candidates.end(), taken.begin(), taken.end());
  for (auto* tab : tabs) {
    const auto& data = OpenTabData::From(tab);
    // An Essential that is in the grid now does not make it larger.
    const bool added = data.kind() != TabKind::kEssential ||
                       std::ranges::contains(taken, tab);
    if (data.Locked(spaces) || (data.kind() == TabKind::kEssential &&
                                spaces.Locked(spaces.active())))
      return "space-locked";
    // An Essential of another window first takes the Space on screen there.
    // Check it now, so that the move cannot fail halfway.
    const auto& owner = WindowSpaces::From(tab->GetBrowserWindowInterface());
    if (!essential && data.kind() == TabKind::kEssential &&
        owner.Locked(owner.active()))
      return "space-locked";
    if (!essential)
      continue;
    if (added && spaces.separate_essentials() &&
        data.container() != spaces.Find(spaces.active())->container)
      return "container-mismatch";
    size_t count = 0;
    for (auto* other : candidates) {
      if (other->IsSplit() && SplitPanes(other).front() != other)
        continue;
      const auto& candidate = OpenTabData::From(other);
      count += (candidate.kind() == TabKind::kEssential ||
                std::ranges::contains(tabs, other)) &&
               (!spaces.separate_essentials() ||
                candidate.container() == data.container());
    }
    if (count > kEssentialsLimit && added)
      return "essentials-limit";
  }

  auto moves = [&](const std::string& id) {
    if (const auto* other = spaces.FindFolder(id)) {
      for (; other; other = other->parent ? spaces.FindFolder(*other->parent)
                                          : nullptr) {
        if (other == folder)
          return true;
      }
      return false;
    }
    return std::ranges::contains(tabs, OpenTabData::Find(profile, id));
  };
  auto sibling = [&](const std::string& id) {
    return IsIn(profile, spaces, id, target);
  };
  auto sibling_tab = [&](const std::string& id) {
    return !spaces.FindFolder(id) && sibling(id);
  };
  std::vector<std::string> order, block;
  for (const auto& id : items)
    (moves(id) ? block : order).push_back(id);
  for (auto* tab : taken)
    block.push_back(OpenTabData::Id(tab));
  auto place = order.end();
  if (!target.neighbor.empty()) {
    place = std::ranges::find(order, target.neighbor);
    if (place == order.end() || !sibling(*place))
      return "invalid-neighbor";
    if (auto* tab = OpenTabData::Find(profile, *place); tab && tab->IsSplit()) {
      const auto panes = SplitPanes(tab);
      place = std::ranges::find(
          order, OpenTabData::Id(target.before ? panes.front() : panes.back()));
    }
    if (!target.before)
      ++place;
  } else if (target.section == TabKind::kNormal) {
    // New arrivals go to the top, as new tabs do.
    place = std::ranges::find_if(order, sibling_tab);
  } else if (target.section == TabKind::kPinned && !folder &&
             OpenTabData::From(tabs[0]).kind() == TabKind::kEssential) {
    place = std::ranges::find_if(order, sibling);
  } else if (target.section == TabKind::kPinned && !folder) {
    // Below the other tabs, above the folders.
    auto last = std::ranges::find_if(order.rbegin(), order.rend(), sibling_tab);
    place = last != order.rend() ? last.base()
                                 : std::ranges::find_if(order, sibling);
  }
  order.insert(place, block.begin(), block.end());

  // Nothing can fail from here.
  for (auto* tab : taken) {
    if (tab->GetBrowserWindowInterface() != window)
      TakeTab(window, tab, *spaces.Find(essential ? spaces.active()
                                                  : target.space));
  }
  // A tab that leaves the Space on screen must not
  // take the window with it.
  for (auto* tab : tabs) {
    auto* owner = tab->GetBrowserWindowInterface();
    if (!essential && target.space != WindowSpaces::From(owner).active() &&
        (tab->IsActivated() ||
         std::ranges::any_of(OpenTabData::From(tab).peeks(), [](auto* peek) {
           return peek->IsActivated();
         })))
      SwitchAway(tab, tabs);
  }
  if (folder)
    spaces.MoveFolder(window, std::string(folder->id), target.space, parent);
  for (auto* tab : tabs) {
    auto& data = OpenTabData::From(tab);
    const bool leaves = !essential && data.space() != target.space;
    if (folder) {
      data.MoveWithFolder(tab, target.space);
    } else {
      data.SetKind(tab, target.section);
      if (!essential && data.space() != target.space)
        data.Move(tab, target.space);
      if (data.folder().value_or("") != target.folder)
        data.SetFolder(tab, parent);
    }
    for (auto* preview : PeekStack::All(tab)) {
      if (leaves)
        OpenTabData::From(preview).Move(preview, target.space);
    }
    auto* owner = tab->GetBrowserWindowInterface();
    if (leaves && !folder)
      WindowSpaces::From(owner).Find(target.space)->last_tab =
          OpenTabData::Id(tab);
    const bool pin = target.section != TabKind::kNormal;
    if (tab->IsPinned() == pin)
      continue;
    auto* strip = owner->GetTabStripModel();
    if (!tab->IsSplit()) {
      strip->SetTabPinned(tab->GetHandle(), pin);
      continue;
    }
    // Pinning a single pane would dissolve the split, and MoveSplitTo() keeps
    // the state of the split beside it. Change it as one when all its panes
    // have their new kind. ApplyOrder() moves it.
    if (std::ranges::all_of(SplitPanes(tab), [&](auto* pane) {
          return OpenTabData::From(pane).kind() == target.section;
        })) {
      auto arranging = WindowSpaces::From(owner).BeginArrange();
      strip->SetSplitPinned(*tab->GetSplit(), pin);
    }
  }
  ApplyOrder(window, std::move(order), tabs);
  return {};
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
  if (spaces.Shares(window)) {
    const auto refusal =
        SidebarStore::For(window->GetProfile())->Refusal();
    if (!refusal.empty())
      return base::unexpected(refusal);
  }
  if (parent && parent->is_live_folder)
    return base::unexpected("live-folder");
  if (parent && spaces.FolderLevel(*parent) + 1 >= kMaxFolderDepth) {
    return base::unexpected("folder-depth");
  }
  std::string space = parent         ? parent->space
                      : tabs.empty() ? spaces.active()
                                     : OpenTabData::From(tabs.front()).space();
  if (spaces.Locked(space))
    return base::unexpected("space-locked");
  for (auto* tab : tabs) {
    const auto& data = OpenTabData::From(tab);
    if (data.lock_tab() || data.parent()) {
      return base::unexpected("glance");
    }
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
  base::TrimWhitespaceASCII(name, base::TRIM_ALL, &name);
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
  const auto& data = OpenTabData::From(tab);
  if (data.lock_tab() ||
      data.Locked(WindowSpaces::From(tab->GetBrowserWindowInterface())) ||
      data.parent() || tab->IsSplit() || data.kind() == TabKind::kEssential ||
      (folder && (folder->is_live_folder || folder->space != data.space()))) {
    return false;
  }
  if (data.folder() ==
      (folder ? std::make_optional(folder->id) : std::nullopt)) {
    return true;
  }
  return MoveItems(tab->GetBrowserWindowInterface(), {OpenTabData::Id(tab)},
                   {.section = TabKind::kPinned,
                    .space = data.space(),
                    .folder = folder ? folder->id : ""})
      .empty();
}

namespace {

// Copy the navigation stack in the source Container. The new contents have
// no renderer until selected or explicitly loaded by the caller.
std::unique_ptr<content::WebContents> CopyTabHistory(tabs::TabInterface* tab) {
  auto* old = tab->GetContents();
  content::WebContents::CreateParams params(
      old->GetBrowserContext(),
      CreateContainerSiteInstance(old->GetBrowserContext(), old->GetVisibleURL(),
                                  OpenTabData::From(tab).container()));
  params.initially_hidden = true;
  params.desired_renderer_state =
      content::WebContents::CreateParams::kNoRendererProcess;
  auto copy = content::WebContents::Create(params);
  copy->GetController().CopyStateFrom(&old->GetController(), true);
  return copy;
}

}  // namespace

void UnloadTab(tabs::TabInterface* tab) {
  auto* owner = tab->GetBrowserWindowInterface();
  if (OpenTabData::From(tab).parent() || OpenTabData::From(tab).lock_tab()) {
    return;
  }
  Panes targets = tab->IsSplit() ? SplitPanes(tab) : Panes{tab};
  const bool any_live = std::ranges::any_of(targets, [](auto* t) {
    return t->GetContents()->GetPrimaryMainFrame()->IsRenderFrameLive();
  });
  if (!any_live) {
    return;
  }
  for (auto* target : targets) {
    PeekStack::Close(target);
  }
  const bool visible = std::ranges::any_of(
      targets, [](auto* t) { return t->IsActivated() || t->IsVisible(); });
  if (visible) {
    SwitchAway(tab);
  }
  for (auto* target : targets) {
    auto* old = target->GetContents();
    if (!old->GetPrimaryMainFrame()->IsRenderFrameLive()) {
      continue;
    }
    auto replacement = CopyTabHistory(target);
    WindowSpaces::From(owner).ForgetRevealedTab(target);
    owner->GetTabStripModel()->DiscardWebContents(old, std::move(replacement));
    if (auto* service = SessionServiceFactory::GetForProfileIfExisting(
            owner->GetProfile())) {
      service->TabRestored(target->GetContents(), target->IsPinned());
    }
  }
}

void UnloadOtherSpaces(BrowserWindowInterface* window) {
  const auto& spaces = WindowSpaces::From(window);
  for (auto* tab : SidebarTabs(window)) {
    auto* owner = tab->GetBrowserWindowInterface();
    const auto& data = OpenTabData::From(tab);
    auto* old = tab->GetContents();
    if (data.kind() == TabKind::kEssential || data.space() == spaces.active() ||
        data.parent() || data.glance() || tab->IsActivated() ||
        tab->IsVisible() || !old->GetPrimaryMainFrame()->IsRenderFrameLive()) {
      continue;
    }
    auto replacement = CopyTabHistory(tab);
    WindowSpaces::From(owner).ForgetRevealedTab(tab);
    owner->GetTabStripModel()->DiscardWebContents(old, std::move(replacement));
    if (auto* service = SessionServiceFactory::GetForProfileIfExisting(
            window->GetProfile()))
      service->TabRestored(tab->GetContents(), tab->IsPinned());
  }
}

void UnloadFolder(BrowserWindowInterface* window, const Folder& folder) {
  auto& spaces = WindowSpaces::From(window);
  auto* strip = window->GetTabStripModel();
  auto* active = strip->GetActiveTab();
  if (active && OpenTabData::From(active).parent()) {
    active = OpenTabData::From(active).parent();
  }
  if (active && spaces.Contains(folder, active)) {
    Panes members;
    for (auto* tab : *strip) {
      if (spaces.Contains(folder, tab))
        members.push_back(tab);
    }
    SwitchAway(active, members);
  }
  for (auto* tab : *strip) {
    if (spaces.Contains(folder, tab)) {
      ResetPin(tab, true);
    }
  }
  spaces.CollapseUnloadedFolder(window, folder);
}

std::vector<PinnedItem> PinnedItems(BrowserWindowInterface* window,
                                    const std::string& space) {
  return std::move(PinnedItems(window, SidebarItems(window))[space]);
}

std::map<std::string, std::vector<PinnedItem>> PinnedItems(
    BrowserWindowInterface* window,
    const std::vector<std::string>& items) {
  auto siblings = CollectPinnedItems(window, items);
  auto nest =
      [&](auto&& self, const std::string& space,
          const std::optional<std::string>& parent) -> std::vector<PinnedItem> {
    auto children = std::move(siblings[{space, parent}]);
    for (auto& item : children) {
      if (item.folder) {
        item.children = self(self, space, item.folder->id);
      }
    }
    return children;
  };
  std::map<std::string, std::vector<PinnedItem>> pinned;
  for (const auto& space : WindowSpaces::From(window).all())
    pinned.emplace(space.id, nest(nest, space.id, std::nullopt));
  return pinned;
}

namespace {
void ResetPinWithActivation(tabs::TabInterface* tab,
                            bool unload,
                            bool activate_loaded) {
  auto* window = tab->GetBrowserWindowInterface();
  const auto& data = OpenTabData::From(tab);
  if (!data.pinned_entry() || data.Locked(WindowSpaces::From(window)))
    return;
  PeekStack::Close(tab);
  auto* old = tab->GetContents();
  if (unload && tab->IsActivated()) {
    SwitchAway(tab);
  }
  if (unload) {
    WindowSpaces::From(window).ForgetRevealedTab(tab);
  }
  const auto& pin = *data.pinned_entry();
  content::WebContents::CreateParams params(
      old->GetBrowserContext(),
      CreateContainerSiteInstance(old->GetBrowserContext(), pin.virtual_url(),
                                  data.container()));
  params.initially_hidden = true;
  params.desired_renderer_state =
      content::WebContents::CreateParams::kNoRendererProcess;
  auto contents = content::WebContents::Create(params);
  auto entries =
      sessions::ContentSerializedNavigationBuilder::ToNavigationEntries(
          base::span_from_ref(pin), old->GetBrowserContext());
  contents->GetController().Restore(0, content::RestoreType::kRestored,
                                    &entries);
  window->GetTabStripModel()->DiscardWebContents(old, std::move(contents));
  if (auto* service = SessionServiceFactory::GetForProfileIfExisting(
          window->GetProfile())) {
    service->TabRestored(tab->GetContents(), true);
  }
  if (!unload) {
    if (activate_loaded) {
      ActivateTab(tab);
    }
    tab->GetContents()->GetController().LoadIfNecessary();
  }
}
}  // namespace

void ResetPin(tabs::TabInterface* tab, bool unload) {
  if (tab->IsSplit() && OpenTabData::From(tab).kind() == TabKind::kEssential) {
    auto targets = SplitPanes(tab);
    auto* window = tab->GetBrowserWindowInterface();
    auto* active = window->GetTabStripModel()->GetActiveTab();
    if (unload && std::ranges::any_of(targets, [](auto* pane) {
          return pane->IsActivated() || pane->IsVisible();
        })) {
      SwitchAway(tab);
    }
    auto last = std::ranges::find(targets, active);
    if (last == targets.end())
      last = std::ranges::find(targets, tab);
    if (last != targets.end())
      std::iter_swap(last, targets.end() - 1);
    for (auto* pane : targets) {
      ResetPinWithActivation(
          pane, unload, /*activate_loaded=*/!unload && pane == targets.back());
    }
    return;
  }
  ResetPinWithActivation(tab, unload, /*activate_loaded=*/!unload);
}

void HoldMissingContainer(tabs::TabInterface* tab) {
  auto& data = OpenTabData::From(tab);
  if (auto* profile = tab->GetBrowserWindowInterface()->GetProfile();
      HasContainer(profile, data.container())) {
    // The container came back, for example with a sync. A page cannot change
    // its cookie jar, so give the tab a page that has the right one.
    auto replacement = CopyTabHistory(tab);
    tab->GetBrowserWindowInterface()->GetTabStripModel()->DiscardWebContents(
        tab->GetContents(), std::move(replacement));
    if (auto* service = SessionServiceFactory::GetForProfileIfExisting(profile))
      service->TabRestored(tab->GetContents(), tab->IsPinned());
    if (tab->IsActivated())
      tab->GetContents()->GetController().LoadIfNecessary();
    return;
  }
  // The next activation tries again.
  tab->GetContents()->GetController().SetNeedsReload();
  if (!tab->IsActivated() || std::exchange(data.asking_container, true))
    return;
  chrome::ShowQuestionMessageBoxAsync(
      tab->GetBrowserWindowInterface()->GetWindow()->GetNativeWindow(),
      u"Open Without a Container?",
      u"The container of “" + data.Title(tab) +
          u"” was deleted. Open this tab with the cookies and sign-ins of "
          u"your normal tabs?",
      base::BindOnce(
          [](base::WeakPtr<tabs::TabInterface> weak,
             chrome::MessageBoxResult choice) {
            if (!weak)
              return;
            auto& data = OpenTabData::From(weak.get());
            data.asking_container = false;
            if (choice != chrome::MESSAGE_BOX_RESULT_YES)
              return;
            data.LeaveContainer(weak.get());
            if (weak->IsActivated())
              weak->GetContents()->GetController().LoadIfNecessary();
          },
          tab->GetWeakPtr()));
}

int CountContainerPins(Profile* profile, const std::string& id) {
  auto* store = SidebarStore::For(profile);
  int count = store ? store->CountStoredPins(id) : 0;
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetProfile() != profile)
      continue;
    for (auto* tab : *window->GetTabStripModel()) {
      const auto& data = OpenTabData::From(tab);
      count += data.kind() != TabKind::kNormal && data.container() == id;
    }
  }
  return count;
}

bool DeleteContainerAndKeepPins(Profile* profile, const std::string& id) {
  if (!HasContainer(profile, id))
    return false;
  std::vector<tabs::TabInterface*> pins;
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetProfile() != profile)
      continue;
    for (auto* tab : *window->GetTabStripModel()) {
      const auto& data = OpenTabData::From(tab);
      if (data.kind() != TabKind::kNormal && data.container() == id)
        pins.push_back(tab);
    }
  }
  for (auto* tab : pins) {
    auto* window = tab->GetBrowserWindowInterface();
    auto& data = OpenTabData::From(tab);
    const GURL url = data.pinned_entry()->virtual_url();
    const std::string title = base::UTF16ToUTF8(data.pinned_entry()->title());
    // A page cannot change its cookie jar. Start again from the pinned page.
    WindowSpaces::From(window).ForgetRevealedTab(tab);
    window->GetTabStripModel()->DiscardWebContents(
        tab->GetContents(),
        MakeUnloaded(window, {.url = url, .title = title}));
    if (auto* service = SessionServiceFactory::GetForProfileIfExisting(profile))
      service->TabRestored(tab->GetContents(), /*pinned=*/true);
    data.ApplyIdentity(tab, url, title, /*container=*/"", data.icon());
    if (tab->IsActivated())
      tab->GetContents()->GetController().LoadIfNecessary();
  }
  if (auto* store = SidebarStore::For(profile))
    store->ReleaseStoredPins(id, /*keep=*/true);
  return DeleteContainer(profile, id);
}

void ResetPinFromSidebar(BrowserWindowInterface* window,
                         tabs::TabInterface* tab,
                         bool duplicate) {
  const auto& data = OpenTabData::From(tab);
  auto& spaces = WindowSpaces::From(window);
  if (!tab->IsPinned() || !data.Changed(tab) || !data.Visible(spaces))
    return;
  if (tab->GetBrowserWindowInterface() != window) {
    ActivateInWindow(window, tab);
    if (tab->GetBrowserWindowInterface() != window)
      return;
  }
  spaces.ClearPlaceholder(window);
  if (duplicate) {
    // Snapshot before resetting. A normal background insertion gives the copy
    // its own identity, without copying the pin or its Folder membership.
    auto copy = CopyTabHistory(tab);
    auto* contents = copy.get();
    auto insertion = spaces.SetInsertionSpace(data.space());
    window->GetTabStripModel()->AppendWebContents(std::move(copy), false);
    contents->GetController().LoadIfNecessary();
  }
  ResetPin(tab, false);
}

bool ValidPinnedCloseBehavior(std::string_view behavior) {
  return behavior == "reset-unload-switch" || behavior == "unload-switch" ||
         behavior == "reset-switch" || behavior == "switch" ||
         behavior == "reset" || behavior == "close";
}

bool HandlePinnedClose(tabs::TabInterface* tab, bool from_shortcut) {
  auto* window = tab->GetBrowserWindowInterface();
  const auto& data = OpenTabData::From(tab);
  if (data.lock_tab() || data.Locked(WindowSpaces::From(window)))
    return true;
  const std::string behavior =
      window->GetProfile()->GetPrefs()->GetString("open.pinned.close_behavior");
  auto targets = tab->IsSplit() ? SplitPanes(tab) : Panes{tab};
  const bool close_pending =
      !from_shortcut &&
      (behavior == "reset-unload-switch" || behavior == "unload-switch") &&
      std::ranges::all_of(targets, [](auto* pane) {
        return !pane->IsActivated() &&
               OpenTabData::From(pane).kind() != TabKind::kEssential &&
               pane->GetContents()->GetController().NeedsReload();
      });
  if (behavior == "close" || close_pending) {
    if (from_shortcut || !tab->IsSplit())
      return false;
    // A sidebar action targets this split regardless of the strip selection.
    // Use Chromium's batch close path to preserve its undo history.
    std::vector<tabs::TabHandle> handles;
    for (auto* pane : targets)
      handles.push_back(pane->GetHandle());
    window->GetTabStripModel()->ExecuteCloseTabsCommand(
        base::BindRepeating(
            [](const std::vector<tabs::TabHandle>& tabs) { return tabs; },
            std::move(handles)),
        /*delete_groups=*/true);
    return true;
  }
  if (behavior == "unload-switch") {
    UnloadTab(tab);
    return true;
  }
  auto active =
      std::ranges::find(targets, window->GetTabStripModel()->GetActiveTab());
  if (active != targets.end()) {
    if (behavior == "reset") {
      // Replacing the active contents refreshes the views for all panes.
      std::iter_swap(active, targets.end() - 1);
    } else {
      SwitchAway(*active);
    }
  }
  if (behavior != "switch") {
    const bool unload = behavior != "reset" && behavior != "reset-switch";
    for (auto* pane : targets) {
      ResetPinWithActivation(pane, unload,
                             /*activate_loaded=*/pane->IsActivated());
    }
  }
  return true;
}

void CloseTab(tabs::TabInterface* tab) {
  auto* window = tab->GetBrowserWindowInterface();
  const auto& data = OpenTabData::From(tab);
  if (data.lock_tab() || data.Locked(WindowSpaces::From(window)))
    return;
  if (data.live_folder_item_id().has_value()) {
    window->GetTabStripModel()->CloseTab(
        tab->GetHandle(), CLOSE_USER_GESTURE | CLOSE_CREATE_HISTORICAL_TAB);
    return;
  }
  if (tab->IsActivated()) {
    chrome::CloseTab(window);
  } else if (tab->IsPinned() && HandlePinnedClose(tab)) {
    return;
  } else {
    window->GetTabStripModel()->CloseTab(
        tab->GetHandle(), CLOSE_USER_GESTURE | CLOSE_CREATE_HISTORICAL_TAB);
  }
}

void CloseUnpinned(BrowserWindowInterface* window) {
  const auto& spaces = WindowSpaces::From(window);
  const auto& active = spaces.active();
  if (spaces.Locked(active))
    return;
  std::vector<tabs::TabHandle> closable;
  Panes cleared;
  for (auto* tab : *window->GetTabStripModel()) {
    auto& data = OpenTabData::From(tab);
    if (!data.lock_tab() && !data.parent() &&
        !(data.glance() && data.glance()->IsActivated()) && !tab->IsPinned() &&
        !tab->IsSelected() && !tab->GetContents()->IsCurrentlyAudible() &&
        OpenTabData::From(tab).space() == active) {
      closable.push_back(tab->GetHandle());
      cleared.push_back(tab);
    }
  }
  if (auto* archive = Archive::For(window->GetProfile()))
    archive->Clearing(cleared);
  for (auto handle : closable) {
    window->GetTabStripModel()->CloseTab(
        handle, CLOSE_USER_GESTURE | CLOSE_CREATE_HISTORICAL_TAB);
  }
}

namespace {
constexpr char kCalendarEnabled[] = "open.integrations.google_calendar.enabled";
constexpr char kCalendarPrompted[] =
    "open.integrations.google_calendar.prompted";
constexpr char kPills[] = "open.integrations.pills";
// Sent reminders by event, with the start of the event.
constexpr char kRemindersSent[] =
    "open.integrations.google_calendar.reminders_sent";

}  // namespace

std::string CalendarSlot(tabs::TabInterface* tab) {
  std::string_view path =
      OpenTabData::From(tab).pinned_entry()->virtual_url().path();
  auto prefix = path.find("/u/");
  if (prefix != std::string_view::npos) {
    path.remove_prefix(prefix + 3);
    auto slot = path.substr(0, path.find('/'));
    if (!slot.empty() && base::ContainsOnlyChars(slot, "0123456789"))
      return std::string(slot);
  }
  return "0";
}

std::string CalendarContext(tabs::TabInterface* tab) {
  return OpenTabData::From(tab).container() + ":" + CalendarSlot(tab);
}

bool CalendarAnchor(tabs::TabInterface* tab) {
  const auto& data = OpenTabData::From(tab);
  auto* profile = tab->GetBrowserWindowInterface()->GetProfile();
  if (profile->IsOffTheRecord() || !tab->IsPinned() || !data.pinned_entry())
    return false;
  const auto& url = data.pinned_entry()->virtual_url();
  auto* prefs = profile->GetPrefs();
  return !url.has_username() && !url.has_password() && url.SchemeIs("https") &&
         url.host() == "calendar.google.com" &&
         prefs->GetBoolean("open.integrations.enabled") &&
         prefs->GetBoolean(kCalendarEnabled);
}
bool CalendarPill(tabs::TabInterface* tab) {
  return tab->GetBrowserWindowInterface()
      ->GetProfile()
      ->GetPrefs()
      ->GetDict(kPills)
      .FindBool(CalendarContext(tab))
      .value_or(true);
}
void SetCalendarPill(tabs::TabInterface* tab, bool enabled) {
  auto* window = tab->GetBrowserWindowInterface();
  ScopedDictPrefUpdate(window->GetProfile()->GetPrefs(), kPills)
      ->Set(CalendarContext(tab), enabled);
  WindowSpaces::From(window).NotifyChanged();
}
base::DictValue CalendarPanel(BrowserWindowInterface* window,
                              std::string_view action,
                              tabs::TabInterface* tab) {
  auto& spaces = WindowSpaces::From(window);
  auto& anchor = spaces.calendar_anchor;
  auto* prefs = window->GetProfile()->GetPrefs();
  auto eligible = [&](auto* candidate) {
    return candidate && candidate->GetBrowserWindowInterface() == window &&
           CalendarAnchor(candidate) &&
           OpenTabData::From(candidate).Visible(spaces);
  };
  if (action == "show") {
    anchor = eligible(tab) ? OpenTabData::Id(tab) : "";
    if (!anchor.empty())
      spaces.last_calendar_tab = anchor;
  }
  const auto* profile = window->GetProfile();
  auto* current =
      anchor.empty() ? nullptr : OpenTabData::Find(profile, anchor);
  bool open = eligible(current);
  if (open && (!tab || current == tab)) {
    if ((action == "enable" || action == "dismiss") &&
        !prefs->GetBoolean(kCalendarPrompted)) {
      prefs->SetBoolean(kCalendarPrompted, true);
      open = action == "enable";
      prefs->SetBoolean(kCalendarEnabled, open);
    } else if (action == "close") {
      open = false;
    }
  }
  if (!open)
    anchor.clear();
  bool prompted = prefs->GetBoolean(kCalendarPrompted);
  auto* last = OpenTabData::Find(profile, spaces.last_calendar_tab);
  if (!action.empty())
    spaces.NotifyChanged();
  return base::DictValue()
      .Set("open", open)
      .Set("state", !open       ? "closed"
                    : !prompted ? "prompt"
                    : spaces.calendar_states.contains(CalendarContext(current))
                        ? spaces.calendar_states.at(CalendarContext(current))
                        : "loading")
      .Set("kind", "events")
      .Set("prompted", prompted)
      .Set("provider_enabled", prefs->GetBoolean(kCalendarEnabled))
      .Set("reminder_minutes",
           prefs->GetInteger(
               "open.integrations.google_calendar.reminder_minutes"))
      .Set("reminded_count", CalendarReminderCount(window->GetProfile()))
      .Set("pill_enabled",
           last && last->GetBrowserWindowInterface() == window &&
               OpenTabData::From(last).pinned_entry() && CalendarPill(last));
}

Panes CalendarReminderTabs(Profile* profile) {
  Panes tabs;
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    const auto* spaces = WindowSpaces::MaybeFrom(window);
    if (window->GetProfile() != profile ||
        window->GetType() != BrowserWindowInterface::TYPE_NORMAL || !spaces ||
        spaces->little() || spaces->closing())
      continue;
    for (auto* tab : *window->GetTabStripModel()) {
      if (CalendarAnchor(tab) && !OpenTabData::From(tab).Locked(*spaces))
        tabs.push_back(tab);
    }
  }
  return tabs;
}

bool MarkCalendarReminderSent(Profile* profile,
                              const std::string& event_key,
                              base::Time start) {
  // An older one is forgotten at once and would come again.
  const auto oldest = base::Time::Now() - base::Days(1);
  if (profile->IsOffTheRecord() || event_key.empty() || start < oldest)
    return false;
  auto* prefs = profile->GetPrefs();
  if (prefs->GetDict(kRemindersSent).contains(event_key))
    return false;
  {
    ScopedDictPrefUpdate update(prefs, kRemindersSent);
    base::DictValue kept;
    for (const auto [key, value] : *update) {
      if (value.GetIfDouble().value_or(0) >= oldest.InMillisecondsFSinceUnixEpoch())
        kept.Set(key, value.Clone());
    }
    kept.Set(event_key, start.InMillisecondsFSinceUnixEpoch());
    *update = std::move(kept);
  }
  // The next start must know it, also after a crash.
  prefs->CommitPendingWrite();
  return true;
}

int CalendarReminderCount(Profile* profile) {
  return static_cast<int>(profile->GetPrefs()->GetDict(kRemindersSent).size());
}

}  // namespace open_desktop
