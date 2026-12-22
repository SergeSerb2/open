#ifndef OPEN_TAB_ACTIONS_H_
#define OPEN_TAB_ACTIONS_H_

#include <string_view>

#include "base/memory/raw_ptr.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/split_tabs/split_tab_id.h"
#include "open/tab_data.h"

namespace ui {
class Accelerator;
}

namespace open_desktop {

bool ValidSpace(const std::string& name,
                const std::optional<std::string>& icon);
using Panes = std::vector<tabs::TabInterface*>;
Panes SidebarTabs(BrowserWindowInterface* window);
void ActivateInWindow(BrowserWindowInterface* window,
                      tabs::TabInterface* tab,
                      bool exchange_active = true);
void InitializeWindow(BrowserWindowInterface* window);
bool CreatingLittleWindow();
BrowserWindowInterface* OpenUnsyncedWindow(Profile* profile, bool little = false);
bool IsActiveInWindow(BrowserWindowInterface* window, tabs::TabInterface* tab);
void RestorePreview(BrowserWindowInterface* window);
void ReturnTabs(BrowserWindowInterface* window, bool transfer);
Panes SplitPanes(tabs::TabInterface* tab);
std::string SplitLayout(tabs::TabInterface* tab);
bool CanStartNativeSplit(BrowserWindowInterface* window);
std::string CreateSplit(
    Panes panes,
    std::string_view layout,
    std::optional<split_tabs::SplitTabId> restore = std::nullopt);
enum class GlanceCommand { kClose, kExpand, kSplit };
bool RunGlance(BrowserWindowInterface* window, GlanceCommand command);
void ToggleSplit(tabs::TabInterface* tab);
void RemovePane(tabs::TabInterface* tab);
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
                                const Space& space);
void CycleSpace(BrowserWindowInterface* window, bool next);
bool HandleSpaceShortcut(BrowserWindowInterface* window,
                         const ui::Accelerator& key);
std::string SetTabKind(tabs::TabInterface* tab, TabKind kind);
bool MoveTab(tabs::TabInterface* tab, const Space& space);
void MoveTabRelative(tabs::TabInterface* tab,
                     const Space& space,
                     tabs::TabInterface* anchor,
                     bool before,
                     const Folder* folder);
base::expected<std::string, std::string_view> CreateFolder(
    BrowserWindowInterface* window,
    const std::vector<tabs::TabInterface*>& tabs,
    std::string name,
    const Folder* parent);
bool MoveTabToFolder(tabs::TabInterface* tab, const Folder* folder);
void UnloadTab(tabs::TabInterface* tab);
void UnloadOtherSpaces(BrowserWindowInterface* window);
void UnloadFolder(BrowserWindowInterface* window, const Folder& folder);

struct PinnedItem {
  raw_ptr<tabs::TabInterface> tab;
  raw_ptr<const Folder> folder;
  std::vector<PinnedItem> children;
};
std::vector<PinnedItem> PinnedItems(BrowserWindowInterface* window,
                                    const std::string& space);
void ResetPin(tabs::TabInterface* tab, bool unload);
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

}  // namespace open_desktop

#endif
