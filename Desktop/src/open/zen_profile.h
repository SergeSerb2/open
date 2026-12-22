#ifndef OPEN_ZEN_PROFILE_H_
#define OPEN_ZEN_PROFILE_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/time/time.h"
#include "base/values.h"
#include "url/gurl.h"

namespace open_desktop {

struct ZenContainer {
  // The number that Spaces and tabs use for it.
  std::string id;
  std::string name;
  std::string color;
  std::string icon;
};

struct ZenVisit {
  GURL url;
  std::string title;
  int visits = 0;
  bool typed = false;
  base::Time last;
};

struct ZenIcon {
  GURL page;
  GURL icon;
  std::vector<uint8_t> png;
};

// Something that stays behind. The text is shown to the person.
struct ZenSkipped {
  std::string what;
  int count = 0;
};

// Rows use the format of docs/desktop/spec/state-store.md, with two
// differences: `container` is a ZenContainer id, and each tab row has a `url`.
// Row IDs depend only on the source, so a second import finds the same items.
struct ZenSidebar {
  std::string active;
  std::vector<ZenContainer> containers;
  base::ListValue spaces;
  // Parents come before their children.
  base::ListValue folders;
  // In sidebar order. The panes of a split are neighbors.
  base::ListValue pins;
  base::ListValue tabs;
  base::ListValue order;
  int essentials = 0;
  int splits = 0;
};

struct ZenProfile {
  // Null when the files are missing, damaged or of an unknown version.
  std::optional<ZenSidebar> sidebar;
  // The newest file was damaged, so an older copy was read.
  bool older_sidebar = false;
  // Nodes are {title, url} or {title, children}.
  std::optional<base::ListValue> bookmark_bar;
  std::optional<base::ListValue> other_bookmarks;
  int bookmark_count = 0;
  // Newest first.
  std::optional<std::vector<ZenVisit>> history;
  std::vector<ZenIcon> icons;
  std::vector<ZenSkipped> skipped_tabs;
  std::vector<ZenSkipped> skipped_bookmarks;
  std::vector<ZenSkipped> skipped_history;
};

// Copies the files of a profile to a private temporary folder, reads the copies
// and deletes them. Never writes to, locks or opens the originals for writing.
// Returns nullopt if there is nothing to import. Blocks.
std::optional<ZenProfile> ReadZenProfile(const base::FilePath& directory);

// True for a folder that has a sidebar or a Places file.
bool IsZenProfile(const base::FilePath& directory);

}  // namespace open_desktop

#endif  // OPEN_ZEN_PROFILE_H_
