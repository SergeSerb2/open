#include "open/tab_actions.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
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
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/peek.h"
#include "ui/base/accelerators/accelerator.h"

namespace open_desktop {
namespace {

bool creating_unsynced_window = false;
bool creating_little_window = false;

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
    if (other != tab &&
        (!tab->IsSplit() || other->GetSplit() != tab->GetSplit()) &&
        !OpenTabData::From(other).parent() &&
        OpenTabData::From(other).Visible(spaces) &&
        (!excluded_folder || !spaces.Contains(*excluded_folder, other)) &&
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
    chrome::NewTab(window, NewTabTypes::kNewTabCommand);
  }
}

void CloseHandle(tabs::TabHandle handle) {
  if (auto* tab = handle.Get()) {
    auto* window = tab->GetBrowserWindowInterface();
    if (auto* host = PeekUndoHost::Get(window))
      host->HidePeekUndo(OpenTabData::Id(tab));
    window->GetTabStripModel()->CloseTab(handle, CLOSE_NONE);
  }
}

}  // namespace

bool ValidSpace(const std::string& name,
                const std::optional<std::string>& icon) {
  return !base::TrimWhitespaceASCII(name, base::TRIM_ALL).empty() &&
         name.size() <= 400 && (!icon || icon->size() <= 64);
}

void InitializeWindow(BrowserWindowInterface* window) {
  if (CreatingLittleWindow())
    WindowSpaces::From(window).MarkLittle();
  WindowSpaces::From(window).Initialize(window, !creating_unsynced_window,
                                        base::BindRepeating(&RestorePreview));
}

bool CreatingLittleWindow() {
  return creating_little_window;
}

BrowserWindowInterface* OpenUnsyncedWindow(Profile* profile, bool little) {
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
    auto* tab = OpenTabData::Find(spaces.placeholder_tab());
    if (tab && !OpenTabData::From(tab).Locked(spaces))
      ActivateInWindow(window, tab);
  }
}

// A window's activation order must not change the shared sidebar order.
// Each strip supplies its native runs and split groups exactly once.
Panes SidebarTabs(BrowserWindowInterface* window) {
  auto& spaces = WindowSpaces::From(window);
  auto owners = spaces.Peers(window);
  owners.push_back(window);
  std::ranges::sort(owners, {},
                    [](auto* owner) { return owner->GetSessionID().id(); });
  Panes tabs;
  for (auto* owner : owners) {
    for (auto* tab : *owner->GetTabStripModel()) {
      const auto& data = OpenTabData::From(tab);
      if (!data.parent() && !data.lock_tab() &&
          (data.kind() == TabKind::kEssential || spaces.Find(data.space())))
        tabs.push_back(tab);
    }
  }
  if (spaces.has_synced_order())
    std::ranges::stable_sort(tabs, {}, [&](auto* tab) {
      return spaces.SyncedPosition(OpenTabData::Id(tab));
    });
  return tabs;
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
    CloseDismissedPeeks(source);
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
    auto moving = source_spaces.BeginTransfer();
    if (!departed_active.empty())
      source_spaces.SetPlaceholder(source, departed_active);
    // An empty strip closes its window. Exchange the receiving window's
    // outgoing tab when possible. A normal New Tab keeps the strip alive
    // during the exchange and is removed as soon as the handoff commits.
    tabs::TabInterface* exchange = nullptr;
    tabs::TabInterface* temporary = nullptr;
    if (static_cast<size_t>(from->count()) == panes.size() + previews.size()) {
      auto* outgoing = to->GetActiveTab();
      if (exchange_active && outgoing && !outgoing->IsSplit() &&
          !OpenTabData::From(outgoing).lock_tab() &&
          !OpenTabData::From(outgoing).parent() &&
          !OpenTabData::From(outgoing).glance())
        exchange = outgoing;
      chrome::NewTab(source, NewTabTypes::kNoUserAction);
      temporary = from->GetActiveTab();
      CHECK(temporary && !std::ranges::contains(panes, temporary));
    }
    for (auto* preview : previews) {
      OpenTabData::From(preview).Detach();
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
      OpenTabData::From(previews[i]).Attach(owners[i], previews[i]);
    }
    if (exchange) {
      const bool pin = exchange->IsPinned();
      auto detached = to->DetachTabForInsertion(exchange->GetHandle());
      from->InsertDetachedTabAt(
          source_spaces.ConstrainIndex(*from, exchange, from->count()),
          std::move(detached),
          pin ? AddTabTypes::ADD_PINNED : AddTabTypes::ADD_NONE);
      from->CloseTab(temporary->GetHandle(), CLOSE_NONE);
    }
  }
  WindowSpaces::From(window).ClearPlaceholder(window);
  ActivateTab(tab);
}

void ReturnTabs(BrowserWindowInterface* window, bool transfer) {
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
  peer_spaces.Save(peer);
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
  for (auto* pane : panes) {
    const auto& data = OpenTabData::From(pane);
    if (pane->GetBrowserWindowInterface() != window || data.parent() ||
        (!restore && !data.Visible(spaces)) ||
        data.space() != OpenTabData::From(panes.front()).space() ||
        pane->IsPinned() != panes.front()->IsPinned() ||
        data.folder() != OpenTabData::From(panes.front()).folder() ||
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

namespace {

// Waits for a page that asks its own questions before it closes. Undo is on
// offer only after the page has really closed.
class PeekClosing : public content::WebContentsObserver {
 public:
  PeekClosing(content::WebContents* page, tabs::TabInterface* copy)
      : content::WebContentsObserver(page),
        copy_(copy->GetHandle()),
        window_(copy->GetBrowserWindowInterface()->GetWeakPtr()) {}

 private:
  void WebContentsDestroyed() override {
    if (auto* copy = copy_.Get(); copy && window_) {
      if (auto* host = PeekUndoHost::Get(window_.get()))
        host->ShowPeekUndo(OpenTabData::Id(copy));
    }
    delete this;
  }
  void BeforeUnloadDialogCancelled() override {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&CloseHandle, copy_));
    delete this;
  }

  tabs::TabHandle copy_;
  base::WeakPtr<BrowserWindowInterface> window_;
};

void DismissPeek(tabs::TabInterface* preview) {
  auto* window = preview->GetBrowserWindowInterface();
  auto* strip = window->GetTabStripModel();
  auto* parent = OpenTabData::From(preview).parent();
  auto* page = preview->GetContents();
  if (page->NeedToFireBeforeUnload()) {
    // This page has a say in its closing, so it cannot wait out of sight.
    // Undo loads its history again.
    auto copy = page->Clone();
    if (const auto* origin = PeekOrigin::Of(page))
      PeekOrigin::Set(copy.get(), origin->source, origin->link);
    const auto handle = preview->GetHandle();
    const int index = strip->InsertWebContentsAt(
        strip->count(), std::move(copy), AddTabTypes::ADD_NONE);
    auto* stand_in = strip->GetTabAtIndex(index);
    auto& data = OpenTabData::From(stand_in);
    data.Attach(parent, stand_in);
    data.Dismiss(base::BindOnce(&CloseHandle, stand_in->GetHandle()));
    new PeekClosing(page, stand_in);
    strip->CloseTab(handle, CLOSE_USER_GESTURE);
    return;
  }
  if (auto* origin = PeekOrigin::Of(page))
    origin->muted = page->IsAudioMuted();
  page->SetAudioMuted(true);
  OpenTabData::From(preview).Dismiss(
      base::BindOnce(&CloseHandle, preview->GetHandle()));
  ActivateTab(parent);
  if (auto* host = PeekUndoHost::Get(window))
    host->ShowPeekUndo(OpenTabData::Id(preview));
}

// An Essential belongs to every Space and stays in its place. Its page joins
// the split as a normal tab of this Space.
tabs::TabInterface* CopyToSpace(tabs::TabInterface* essential) {
  auto* strip = essential->GetBrowserWindowInterface()->GetTabStripModel();
  return strip->GetTabAtIndex(strip->InsertWebContentsAt(
      strip->count(), essential->GetContents()->Clone(),
      AddTabTypes::ADD_NONE));
}

}  // namespace

void CloseDismissedPeeks(BrowserWindowInterface* window) {
  std::vector<tabs::TabHandle> dismissed;
  for (auto* tab : *window->GetTabStripModel()) {
    if (OpenTabData::From(tab).dismissed())
      dismissed.push_back(tab->GetHandle());
  }
  for (auto handle : dismissed)
    CloseHandle(handle);
}

bool UndoPeek(BrowserWindowInterface* window, const std::string& id) {
  auto* tab = OpenTabData::Find(id);
  if (!tab || tab->GetBrowserWindowInterface() != window)
    return false;
  auto& data = OpenTabData::From(tab);
  auto* parent = data.parent();
  if (!data.dismissed() || !parent)
    return false;
  if (auto* origin = PeekOrigin::Of(tab->GetContents())) {
    tab->GetContents()->SetAudioMuted(origin->muted);
    origin->fresh = true;
  }
  data.Attach(parent, tab);
  tab->GetContents()->GetController().LoadIfNecessary();
  ActivateTab(tab);
  return true;
}

bool RunGlance(BrowserWindowInterface* window, GlanceCommand command) {
  auto* strip = window->GetTabStripModel();
  auto* preview = strip->GetActiveTab();
  auto* parent = preview ? OpenTabData::From(preview).parent() : nullptr;
  if (!parent) {
    return false;
  }
  if (command == GlanceCommand::kClose) {
    DismissPeek(preview);
    return true;
  }
  auto& spaces = WindowSpaces::From(window);
  const bool split = command == GlanceCommand::kSplit;
  if (split && parent->IsSplit() && SplitPanes(parent).size() == 4) {
    spaces.ShowSplitLimit();
    return false;
  }
  OpenTabData::From(preview).Detach();
  OpenTabData::From(preview).Move(preview, spaces.active());
  if (split && OpenTabData::From(parent).kind() == TabKind::kEssential) {
    CreateSplit({CopyToSpace(parent), preview}, "vsep");
    return true;
  }
  auto panes = parent->IsSplit() ? SplitPanes(parent) : Panes{parent};
  const auto& owner = OpenTabData::From(parent);
  if (owner.folder()) {
    MoveTabToFolder(preview, spaces.FindFolder(*owner.folder()));
  } else if (parent->IsPinned() && split) {
    SetTabKind(preview, TabKind::kPinned);
  }
  if (split) {
    // The source page is on screen again. The Peeks between it and the new
    // pane have no place there.
    std::vector<tabs::TabHandle> below;
    for (auto* peek : owner.peeks())
      below.push_back(peek->GetHandle());
    panes.push_back(preview);
    CreateSplit(std::move(panes), "vsep");
    for (auto handle : below)
      CloseHandle(handle);
  } else {
    const int from = strip->GetIndexOfTab(preview);
    const int last = strip->GetIndexOfTab(panes.back());
    const int to = last + (from > last);
    if (from != to && parent->IsPinned() == preview->IsPinned()) {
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
  const auto& data = OpenTabData::From(tab);
  if (data.lock_tab() ||
      data.Locked(WindowSpaces::From(tab->GetBrowserWindowInterface())))
    return;
  if (auto* preview = OpenTabData::From(tab).glance()) {
    tab = preview;
  }
  tab->GetBrowserWindowInterface()->GetTabStripModel()->ActivateTab(
      tab->GetHandle());
  tab->GetContents()->Focus();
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
  tabs::TabInterface* recent = nullptr;
  for (auto* tab : SidebarTabs(window)) {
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
    ActivateInWindow(window, recent);
  } else {
    spaces.ClearPlaceholder(window);
    spaces.SelectEmpty(space);
    spaces.calendar_anchor.clear();
    spaces.EnsureBlank(window, /*select=*/true);
    // Empty-to-empty switches reuse the selected contents. There may be no
    // native activation notification to publish the new Space.
    spaces.Save(window);
  }
}

bool DeleteSpace(BrowserWindowInterface* window,
                 std::string id,
                 bool user_gesture) {
  auto& spaces = WindowSpaces::From(window);
  if (spaces.all().size() <= 1 || !spaces.Find(id) || spaces.Locked(id))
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
      chrome::NewTab(owner, NewTabTypes::kNoUserAction);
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
  // Essentials survive Space deletion; clear any dangling Space reference.
  for (auto* w : windows) {
    for (auto* tab : *w->GetTabStripModel()) {
      auto& data = OpenTabData::From(tab);
      if (data.kind() == TabKind::kEssential && data.space() == id)
        data.Move(tab, fallback_space);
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
  ActivateSpace(window, list[index], /*cycling=*/true);
}

std::string SetTabKind(tabs::TabInterface* tab, TabKind kind) {
  auto& data = OpenTabData::From(tab);
  const auto& state = WindowSpaces::From(tab->GetBrowserWindowInterface());
  if (data.lock_tab() || data.Locked(state) ||
      (data.kind() == TabKind::kEssential && state.Locked(state.active())))
    return "space-locked";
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
    auto& spaces = WindowSpaces::From(tab->GetBrowserWindowInterface());
    if (spaces.separate_essentials()) {
      if (const auto* active_space = spaces.Find(spaces.active());
          active_space && data.container() != active_space->container) {
        return "container-mismatch";
      }
    }
    size_t count = 0;
    for (auto* other : SidebarTabs(tab->GetBrowserWindowInterface())) {
      const auto& candidate = OpenTabData::From(other);
      count += candidate.kind() == TabKind::kEssential &&
               (!spaces.separate_essentials() ||
                candidate.container() == data.container());
    }
    if (count >= 12) {
      return "essentials-limit";
    }
  }
  const bool demoting = data.kind() == TabKind::kEssential;
  data.SetKind(tab, kind);
  if (tab->IsPinned() == (kind != TabKind::kNormal)) {
    // Switching between Essential and pinned stays in the pinned collection.
    Place(tab, demoting);
  } else {
    strip->SetTabPinned(tab->GetHandle(), kind != TabKind::kNormal);
  }
  return {};
}

bool MoveTab(tabs::TabInterface* tab, const Space& space) {
  auto& data = OpenTabData::From(tab);
  auto& spaces = WindowSpaces::From(tab->GetBrowserWindowInterface());
  if (data.lock_tab() || data.Locked(spaces) || spaces.Locked(space.id))
    return false;
  if (space.id != data.space()) {
    // Moving a tab leaves the user in the source Space.
    const auto previews = data.peeks();
    if (tab->IsActivated() ||
        std::ranges::any_of(previews,
                            [](auto* peek) { return peek->IsActivated(); })) {
      SwitchAway(tab);
    }
    data.Move(tab, space.id);
    Place(tab, data.kind() == TabKind::kNormal);
    for (auto* preview : previews) {
      OpenTabData::From(preview).Move(preview, space.id);
      Place(preview, false);
    }
  }
  return true;
}

namespace {

using PinnedGroups =
    std::map<std::optional<std::string>, std::vector<PinnedItem>>;

PinnedGroups CollectPinnedItems(BrowserWindowInterface* window,
                                const std::string& space) {
  PinnedGroups siblings;
  const auto& state = WindowSpaces::From(window);
  for (auto* tab : SidebarTabs(window)) {
    const auto& data = OpenTabData::From(tab);
    if (data.kind() == TabKind::kPinned && data.space() == space) {
      siblings[data.folder()].push_back({tab, nullptr, {}});
    }
  }
  for (const auto& folder : state.folders()) {
    if (folder.space == space) {
      siblings[folder.parent].push_back({nullptr, &folder, {}});
    }
  }
  if (state.has_synced_order()) {
    for (auto& [parent, items] : siblings) {
      std::ranges::stable_sort(items, {}, [&](const PinnedItem& item) {
        return state.SyncedPosition(
            item.folder ? item.folder->id : OpenTabData::Id(item.tab.get()));
      });
    }
  }
  return siblings;
}

// Use the same sibling list as the sidebar and Library. A Folder occupies one
// position among its siblings, independent of the positions of its children.
std::map<std::string, size_t> RelativeOrder(
    tabs::TabInterface* tab,
    const Space& space,
    TabKind kind,
    const std::optional<std::string>& parent,
    tabs::TabInterface* anchor,
    bool before) {
  auto* window = tab->GetBrowserWindowInterface();
  std::map<std::string, size_t> order;
  auto append = [&](const std::string& id) {
    order.try_emplace(id, order.size());
  };
  auto append_tab = [&](tabs::TabInterface* sibling) {
    if (sibling == tab)
      return;
    if (sibling == anchor && before)
      append(OpenTabData::Id(tab));
    // Sync represents a split by its UUID, while the UI uses pane IDs.
    if (auto split = sibling->GetSplit()) {
      auto panes = SplitPanes(sibling);
      if (panes.front() != sibling)
        return;
      std::string id = base::ToLowerASCII(split->ToString());
      for (size_t offset : {20, 16, 12, 8})
        id.insert(offset, "-");
      append(id);
      for (auto* pane : panes)
        append(OpenTabData::Id(pane));
      sibling = panes.back();
    } else {
      append(OpenTabData::Id(sibling));
    }
    if (sibling == anchor && !before)
      append(OpenTabData::Id(tab));
  };
  if (kind == TabKind::kPinned) {
    auto groups = CollectPinnedItems(window, space.id);
    for (const auto& item : groups[parent]) {
      if (item.folder)
        append(item.folder->id);
      else
        append_tab(item.tab.get());
    }
  } else {
    for (auto* sibling : SidebarTabs(window)) {
      const auto& data = OpenTabData::From(sibling);
      if (data.kind() == kind && data.space() == space.id)
        append_tab(sibling);
    }
  }
  if (!anchor)
    append(OpenTabData::Id(tab));
  return order;
}

}  // namespace

void MoveTabRelative(tabs::TabInterface* tab,
                     const Space& space,
                     tabs::TabInterface* anchor,
                     bool before,
                     const Folder* folder) {
  auto& data = OpenTabData::From(tab);
  auto* window = tab->GetBrowserWindowInterface();
  auto& spaces = WindowSpaces::From(window);
  if (data.lock_tab() || data.Locked(spaces) || spaces.Locked(space.id) ||
      data.parent() || data.kind() == TabKind::kEssential || tab->IsSplit() ||
      anchor == tab)
    return;

  TabKind kind = TabKind::kPinned;
  std::optional<std::string> folder_id;
  if (anchor) {
    const auto& target = OpenTabData::From(anchor);
    kind = target.kind();
    folder_id = target.folder();
    if (target.lock_tab() || target.Locked(spaces) || target.parent() ||
        kind == TabKind::kEssential ||
        target.space() != space.id || (folder && folder_id != folder->id))
      return;
    if (anchor->IsSplit()) {
      auto panes = SplitPanes(anchor);
      anchor = before ? panes.front() : panes.back();
    }
  } else {
    if (!folder || data.folder() == folder->id)
      return;
    folder_id = folder->id;
  }
  if (folder_id) {
    folder = spaces.FindFolder(*folder_id);
    if (!folder || folder->is_live_folder || folder->space != space.id)
      return;
  }

  auto order = RelativeOrder(tab, space, kind, folder_id, anchor, before);
  if (!order.contains(OpenTabData::Id(tab)))
    return;  // The anchor is not in this window's shared sidebar.

  if (data.space() != space.id && !MoveTab(tab, space))
    return;
  if (!folder && !SetTabKind(tab, kind).empty())
    return;
  if (!MoveTabToFolder(tab, folder))
    return;

  // Keep the native strip in step for local moves. An anchor in another
  // window only changes logical order and never takes ownership of the page.
  if (anchor && window == anchor->GetBrowserWindowInterface()) {
    auto* strip = window->GetTabStripModel();
    const int from = strip->GetIndexOfTab(tab);
    const int index = strip->GetIndexOfTab(anchor);
    const int target = index + (before ? 0 : 1) - (from < index ? 1 : 0);
    if (target != from)
      strip->MoveWebContentsAt(from, target, /*select_after_move=*/false);
  }
  spaces.ApplyOrder(window, order);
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
  auto& data = OpenTabData::From(tab);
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
  if (folder && !tab->IsPinned()) {
    if (tab->GetBrowserWindowInterface()->GetProfile()->IsOffTheRecord()) {
      return false;
    }
    data.SetKind(tab, TabKind::kPinned);
    data.SetFolder(tab, folder);
    tab->GetBrowserWindowInterface()->GetTabStripModel()->SetTabPinned(
        tab->GetHandle(), true);
  } else {
    data.SetFolder(tab, folder);
    Place(tab, false);
  }
  return true;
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
    if (auto* preview = OpenTabData::From(target).glance()) {
      owner->GetTabStripModel()->CloseTab(preview->GetHandle(), CLOSE_NONE);
    }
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
    SwitchAway(active, &folder);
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
  auto siblings = CollectPinnedItems(window, space);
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

namespace {
void ResetPinWithActivation(tabs::TabInterface* tab,
                            bool unload,
                            bool activate_loaded) {
  auto* window = tab->GetBrowserWindowInterface();
  const auto& data = OpenTabData::From(tab);
  if (!data.pinned_entry() || data.Locked(WindowSpaces::From(window)))
    return;
  if (auto* preview = data.glance()) {
    window->GetTabStripModel()->CloseTab(preview->GetHandle(), CLOSE_NONE);
  }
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
  ResetPinWithActivation(tab, unload, /*activate_loaded=*/!unload);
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
  for (auto* tab : *window->GetTabStripModel()) {
    auto& data = OpenTabData::From(tab);
    if (!data.lock_tab() && !data.parent() &&
        !(data.glance() && data.glance()->IsActivated()) && !tab->IsPinned() &&
        !tab->IsSelected() && !tab->GetContents()->IsCurrentlyAudible() &&
        OpenTabData::From(tab).space() == active) {
      closable.push_back(tab->GetHandle());
    }
  }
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
  auto* current = anchor.empty() ? nullptr : OpenTabData::Find(anchor);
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
  auto* last = OpenTabData::Find(spaces.last_calendar_tab);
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
      .Set("pill_enabled",
           last && last->GetBrowserWindowInterface() == window &&
               OpenTabData::From(last).pinned_entry() && CalendarPill(last));
}

}  // namespace open_desktop
