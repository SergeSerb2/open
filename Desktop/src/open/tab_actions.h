#ifndef OPEN_TAB_ACTIONS_H_
#define OPEN_TAB_ACTIONS_H_

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/split_tabs/split_tab_id.h"
#include "open/tab_data.h"

class TabStripModel;

namespace ui {
class Accelerator;
}

namespace open_desktop {

bool ValidSpace(const std::string& name,
                const std::optional<std::string>& icon);
using Panes = std::vector<tabs::TabInterface*>;
Panes SidebarTabs(BrowserWindowInterface* window);
// The same from a SidebarItems() list, which takes time to make.
Panes SidebarTabs(BrowserWindowInterface* window,
                  const std::vector<std::string>& items);
// The IDs of the sidebar's tabs and folders, from top to bottom. The strips own
// the order. With `strip_wins` false, the saved order overrides them.
std::vector<std::string> SidebarItems(BrowserWindowInterface* window,
                                      bool strip_wins = true);
// Saves the current order. Call before a tab changes strips, because its new
// strip position does not say where it was.
void SettleOrder(BrowserWindowInterface* window);
// Moves the tabs of every strip into this order. The others keep still when
// only the `moved` tabs have a new place.
void ApplyOrder(BrowserWindowInterface* window,
                std::vector<std::string> order,
                const Panes& moved = {});

// For each container, or for all when the Spaces share them.
inline constexpr size_t kEssentialsLimit = 12;

struct MoveTarget {
  TabKind section = TabKind::kNormal;
  // Ignored for Essentials, which belong to no Space.
  std::string space;
  // Empty for the top level of the Space.
  std::string folder;
  // A tab or folder in the same place. Empty selects the default position.
  std::string neighbor;
  bool before = false;
};
// The one way to move tabs or a folder in the sidebar. Checks everything first
// and returns why it cannot move them, or an empty string.
// Both return why the move is not possible, or an empty string.
std::string CheckTarget(BrowserWindowInterface* window,
                        const MoveTarget& target);
// Takes tabs of windows with other Spaces too, but not their folders.
std::string MoveItems(BrowserWindowInterface* window,
                      const std::vector<std::string>& ids,
                      const MoveTarget& target);
// Brings a tab, or its split, to a window with other Spaces. The window that
// loses it stays in its Space, and closes without a tab.
void TakeTab(BrowserWindowInterface* window,
             tabs::TabInterface* tab,
             const Space& space);
void ActivateInWindow(BrowserWindowInterface* window,
                      tabs::TabInterface* tab,
                      bool exchange_active = true);
// Shows the start page of the active Space in a window that has nothing else to
// show. The new tab page of an extension opens in a tab instead.
void ShowStart(BrowserWindowInterface* window);
void InitializeWindow(BrowserWindowInterface* window);
bool CreatingLittleWindow();
// Brings back the windows of the last run when no normal window has opened in
// this one, for example after a start with a Little window. Returns one of
// them, or null when there is nothing to bring back. Runs a nested loop.
BrowserWindowInterface* RestoreWaitingSession(Profile* profile);
BrowserWindowInterface* OpenUnsyncedWindow(Profile* profile, bool little = false);
bool IsActiveInWindow(BrowserWindowInterface* window, tabs::TabInterface* tab);
void RestorePreview(BrowserWindowInterface* window);
void ReturnTabs(BrowserWindowInterface* window, bool transfer);
Panes SplitPanes(tabs::TabInterface* tab);
std::string SplitLayout(tabs::TabInterface* tab);
bool CanStartNativeSplit(BrowserWindowInterface* window);
// True if `command` acts on a page and the active tab is the blank of a Space.
// The menus, the shortcuts and the address bar all ask this.
bool LacksPageFor(BrowserWindowInterface* window, int command);
std::string CreateSplit(
    Panes panes,
    std::string_view layout,
    std::optional<split_tabs::SplitTabId> restore = std::nullopt);
// Splits `panes` with a new tab. The new tab joins their section and folder. An
// Essential stays where it is, and its copy in the Space is split.
std::string SplitWithNewTab(Panes panes, std::string_view layout);
enum class GlanceCommand { kClose, kExpand, kSplit };
bool RunGlance(BrowserWindowInterface* window, GlanceCommand command);
// The Peek becomes a normal tab next to its source.
void ExpandPeek(tabs::TabInterface* peek);
void ToggleSplit(tabs::TabInterface* tab);
void RemovePane(tabs::TabInterface* tab);
void Unsplit(TabStripModel* strip, split_tabs::SplitTabId id);
bool SwapSplitPanes(tabs::TabInterface* a, tabs::TabInterface* b);
bool SwapAdjacentPane(tabs::TabInterface* tab, bool next);
void ActivateTab(tabs::TabInterface* tab);
void ActivateSpace(BrowserWindowInterface* window,
                   const Space& space,
                   bool cycling = false);
bool DeleteSpace(BrowserWindowInterface* window,
                 std::string id,
                 bool user_gesture = true);
struct SpaceShortcutModifiers {
  int select;
  int cycle;
};
SpaceShortcutModifiers GetSpaceShortcutModifiers();
// The tab that a switch to `space` selects, or null for an empty Space.
tabs::TabInterface* TabToResume(BrowserWindowInterface* window,
                                const Space& space,
                                const Panes& tabs);
void CycleSpace(BrowserWindowInterface* window, bool next);
bool HandleSpaceShortcut(BrowserWindowInterface* window,
                         const ui::Accelerator& key);
// Why the user cannot change the sidebar of this window now, or empty. The
// sidebar shows the same reason until it goes away.
std::string SidebarRefusal(BrowserWindowInterface* window);
std::string SetTabKind(tabs::TabInterface* tab, TabKind kind);
bool MoveTab(tabs::TabInterface* tab, const Space& space);
base::expected<std::string, std::string_view> CreateFolder(
    BrowserWindowInterface* window,
    const std::vector<tabs::TabInterface*>& tabs,
    std::string name,
    const Folder* parent);
bool MoveTabToFolder(tabs::TabInterface* tab, const Folder* folder);
void UnloadTab(tabs::TabInterface* tab);
void UnloadOtherSpaces(BrowserWindowInterface* window);
void UnloadFolder(BrowserWindowInterface* window, const Folder& folder);

// Moves a tab above or below everything else in its Space or folder.
std::string MoveToEdge(tabs::TabInterface* tab, bool first);

struct PinnedItem {
  raw_ptr<tabs::TabInterface> tab;
  raw_ptr<const Folder> folder;
  std::vector<PinnedItem> children;
};
std::vector<PinnedItem> PinnedItems(BrowserWindowInterface* window,
                                    const std::string& space);
// The same for each Space. `items` is the result of SidebarItems().
std::map<std::string, std::vector<PinnedItem>> PinnedItems(
    BrowserWindowInterface* window,
    const std::vector<std::string>& items);
void ResetPin(tabs::TabInterface* tab, bool unload);

// A tab of a deleted container does not load until the user agrees to open it
// without a container.
void HoldMissingContainer(tabs::TabInterface* tab);
// Pins of the container in all windows and in the sidebar store.
int CountContainerPins(Profile* profile, const std::string& id);
// Moves the pins to the default cookie jar, unloaded, instead of closing them.
bool DeleteContainerAndKeepPins(Profile* profile, const std::string& id);
void ResetPinFromSidebar(BrowserWindowInterface* window,
                         tabs::TabInterface* tab,
                         bool duplicate);
bool ValidPinnedCloseBehavior(std::string_view behavior);
bool HandlePinnedClose(tabs::TabInterface* tab, bool from_shortcut = false);
void CloseTab(tabs::TabInterface* tab);
void CloseUnpinned(BrowserWindowInterface* window);

std::string CalendarSlot(tabs::TabInterface* tab);
std::string CalendarContext(tabs::TabInterface* tab);
bool CalendarAnchor(tabs::TabInterface* tab);
bool CalendarPill(tabs::TabInterface* tab);
void SetCalendarPill(tabs::TabInterface* tab, bool enabled);
base::DictValue CalendarPanel(BrowserWindowInterface* window,
                              std::string_view action,
                              tabs::TabInterface* tab = nullptr);
// The pinned and Essential Calendar tabs of all windows of the profile, without
// those in a locked Space.
Panes CalendarReminderTabs(Profile* profile);
// False when this event already had its reminder, also in an earlier run.
bool MarkCalendarReminderSent(Profile* profile,
                              const std::string& event_key,
                              base::Time start);
int CalendarReminderCount(Profile* profile);

}  // namespace open_desktop

#endif
