#include "open/zen_import.h"

#include <algorithm>
#include <climits>
#include <memory>
#include <set>
#include <utility>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/memory/ref_counted_memory.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/token.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/favicon/content/content_favicon_driver.h"
#include "components/favicon/core/favicon_service.h"
#include "components/history/core/browser/history_backend.h"
#include "components/history/core/browser/history_database.h"
#include "components/history/core/browser/history_db_task.h"
#include "components/history/core/browser/history_service.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "open/sidebar_file.h"
#include "open/sidebar_import.h"
#include "open/sidebar_store.h"
#include "open/tab_actions.h"
#include "ui/gfx/geometry/size.h"

namespace open_desktop {
namespace {

using Dict = base::DictValue;
using List = base::ListValue;

// One task inserts at most this many tabs and yields once the time budget is
// spent, so input and frames stay responsive during large imports.
constexpr size_t kTabsPerTask = 10;
constexpr base::TimeDelta kTabBudget = base::Milliseconds(20);
constexpr size_t kPagesPerTask = 500;
constexpr int kMaxEssentials = 12;

std::string Text(const Dict& row, std::string_view key) {
  const auto* text = row.FindString(key);
  return text ? *text : std::string();
}

// Adds the pages that the history does not have, in short steps between other
// history work.
class HistoryTask : public history::HistoryDBTask {
 public:
  // False when the history database closed before all pages were in it.
  using Added = base::OnceCallback<void(bool complete, int added, int present)>;
  HistoryTask(std::vector<ZenVisit> visits,
              base::RepeatingCallback<void(int)> progress,
              Added added)
      : visits_(std::move(visits)),
        progress_(std::move(progress)),
        added_callback_(std::move(added)) {}
  // The history service drops a task when it has no database.
  ~HistoryTask() override {
    if (added_callback_)
      std::move(added_callback_).Run(false, added_, present_);
  }

  bool RunOnDBThread(history::HistoryBackend* backend,
                     history::HistoryDatabase* db) override {
    const size_t end = std::min(next_ + kPagesPerTask, visits_.size());
    history::URLRows rows;
    for (size_t i = next_; i < end; ++i) {
      const auto& visit = visits_[i];
      history::URLRow row(visit.url);
      if (db->GetRowForURL(visit.url, &row)) {
        ++present_;
        continue;
      }
      row.set_title(base::UTF8ToUTF16(visit.title));
      row.set_visit_count(visit.visits);
      row.set_typed_count(visit.typed);
      row.set_last_visit(visit.last);
      rows.push_back(std::move(row));
    }
    backend->AddPagesWithDetails(rows, history::SOURCE_FIREFOX_IMPORTED);
    added_ += static_cast<int>(rows.size());
    progress_.Run(static_cast<int>(end - next_));
    next_ = end;
    return next_ == visits_.size();
  }

  void DoneRunOnMainThread() override {
    std::move(added_callback_).Run(true, added_, present_);
  }

 private:
  const std::vector<ZenVisit> visits_;
  const base::RepeatingCallback<void(int)> progress_;
  Added added_callback_;
  size_t next_ = 0;
  int added_ = 0;
  int present_ = 0;
};

// Folders with the same name become one folder. A page is added only once to
// each folder.
void MergeBookmarks(bookmarks::BookmarkModel& model,
                    const bookmarks::BookmarkNode* parent,
                    const List& nodes,
                    ZenImportResult& result) {
  std::map<std::u16string, const bookmarks::BookmarkNode*> folders;
  std::set<GURL> pages;
  for (const auto& child : parent->children()) {
    if (child->is_folder())
      folders.try_emplace(child->GetTitle(), child.get());
    else
      pages.insert(child->url());
  }
  for (const auto& value : nodes) {
    const auto& node = value.GetDict();
    const auto title = base::UTF8ToUTF16(Text(node, "title"));
    if (const auto* children = node.FindList("children")) {
      auto [it, added] = folders.try_emplace(title, nullptr);
      if (added)
        it->second = model.AddFolder(parent, parent->children().size(), title);
      MergeBookmarks(model, it->second, *children, result);
      continue;
    }
    const GURL url(Text(node, "url"));
    if (pages.insert(url).second) {
      model.AddURL(parent, parent->children().size(), title, url);
      ++result.bookmarks;
    } else {
      ++result.present;
    }
  }
}

void AddSkipped(std::vector<ZenSkipped>& all,
                const std::vector<ZenSkipped>& more) {
  all.insert(all.end(), more.begin(), more.end());
}

}  // namespace

ZenImporter::ZenImporter(BrowserWindowInterface* window,
                         ZenProfile profile,
                         ZenParts parts,
                         Progress progress,
                         Done done)
    : window_(window),
      browser_profile_(window->GetProfile()),
      profile_(std::move(profile)),
      parts_(parts),
      progress_(std::move(progress)),
      done_(std::move(done)) {}

ZenImporter::~ZenImporter() {
  if (adding_)
    SidebarStore::For(browser_profile_)->FinishAdd();
}

void ZenImporter::Start() {
  if (parts_.sidebar) {
    result_.sidebar_failed = !profile_.sidebar || !AddSidebar();
    if (!result_.sidebar_failed)
      AddSkipped(result_.skipped, profile_.skipped_tabs);
  }
  total_ = static_cast<int>(rows_.size());
  if (parts_.history && profile_.history)
    total_ += static_cast<int>(profile_.history->size());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ZenImporter::InsertTabs, weak_.GetWeakPtr()));
}

bool ZenImporter::AddSidebar() {
  Profile* profile = browser_profile_;
  auto* store = SidebarStore::For(profile);
  auto& spaces = WindowSpaces::From(window_);
  auto& source = *profile_.sidebar;
  if (!store || !store->ready() || !spaces.Shares(window_))
    return false;

  // A Container with the same name is the same Container.
  std::map<std::string, std::string> containers;
  std::vector<std::string> created;
  const auto known = ListContainers(profile);
  for (const auto& container : source.containers) {
    auto it = std::ranges::find(known, container.name, &ContainerInfo::name);
    if (it != known.end()) {
      containers[container.id] = it->id;
      continue;
    }
    containers[container.id] =
        CreateContainer(profile, container.name, container.color, container.icon);
    created.push_back(containers[container.id]);
  }
  auto use_container = [&](Dict& row) {
    if (const auto* id = row.FindString("container"))
      row.Set("container", containers.at(*id));
  };

  List new_spaces, new_folders, new_pins, new_order;
  std::set<std::string> added;
  for (auto& value : source.spaces) {
    auto& row = value.GetDict();
    if (spaces.Find(Text(row, "id")))
      continue;
    use_container(row);
    added.insert(Text(row, "id"));
    new_spaces.Append(std::move(row));
  }
  result_.spaces = static_cast<int>(new_spaces.size());

  // The person can have moved a folder of an earlier import. New items follow
  // it, and a folder that has no room for another level stays outside.
  struct Place {
    std::string space;
    size_t level = 0;
  };
  std::map<std::string, Place> places;
  for (const auto& folder : spaces.folders())
    places[folder.id] = {folder.space, spaces.FolderLevel(folder)};
  for (auto& value : source.folders) {
    auto& row = value.GetDict();
    const auto id = Text(row, "id");
    if (spaces.FindFolder(id))
      continue;
    Place place{Text(row, "space")};
    if (const auto* parent = row.FindString("parent")) {
      const auto& above = places.at(*parent);
      if (above.level + 1 < kMaxFolderDepth)
        place = {above.space, above.level + 1};
      else
        row.Remove("parent");
    }
    row.Set("space", place.space);
    places[id] = place;
    added.insert(id);
    new_folders.Append(std::move(row));
  }
  result_.folders = static_cast<int>(new_folders.size());

  std::map<std::string, int> essentials;
  for (auto* tab : SidebarTabs(window_)) {
    const auto& data = OpenTabData::From(tab);
    if (data.kind() == TabKind::kEssential)
      ++essentials[data.container()];
  }
  std::map<std::string, int> panes;
  std::vector<Dict> tabs;
  int demoted = 0;
  for (auto* rows : {&source.pins, &source.tabs}) {
    for (auto& value : *rows) {
      auto& row = value.GetDict();
      const auto id = Text(row, "id");
      const auto split = Text(row, "split");
      if (OpenTabData::Find(profile, id)) {
        ++result_.present;
        // The other panes stay separate.
        if (!split.empty())
          panes[split] = INT_MIN;
        continue;
      }
      use_container(row);
      if (const auto* folder = row.FindString("folder"))
        row.Set("space", places.at(*folder).space);
      const bool pin = row.contains("pin");
      if (!pin) {
        ++result_.tabs;
      } else if (!Text(row, "space").empty()) {
        ++result_.pins;
      } else if (essentials[Text(row, "container")]++ < kMaxEssentials) {
        ++result_.essentials;
      } else {
        row.Set("space", source.active);
        ++result_.pins;
        ++demoted;
      }
      if (!split.empty())
        ++panes[split];
      added.insert(id);
      tabs.push_back(std::move(row));
    }
  }
  // The panes of a split are all pinned or all normal. The store has only the
  // pinned ones, each split as one row.
  std::map<std::string, Dict> splits;
  for (auto& row : tabs) {
    const auto split = Text(row, "split");
    const bool whole = !split.empty() && panes.at(split) > 1;
    if (!whole) {
      row.Remove("split");
      row.Remove("layout");
    }
    if (!row.contains("pin"))
      continue;
    auto pin = row.Clone();
    for (auto key : {"url", "split", "layout"})
      pin.Remove(key);
    if (whole) {
      splits[split].Set("id", split);
      splits[split].Set("layout", Text(row, "layout"));
      splits[split].EnsureList("tabs")->Append(Text(row, "id"));
    }
    new_pins.Append(std::move(pin));
  }
  List new_splits;
  for (auto& [id, split] : splits)
    new_splits.Append(std::move(split));
  for (const auto& id : source.order) {
    if (added.contains(id.GetString())) {
      new_order.Append(id.GetString());
      order_.push_back(id.GetString());
    }
  }

  if (!added.empty() && !store->Add(window_, Dict()
                                                 .Set("spaces", std::move(new_spaces))
                                                 .Set("folders", std::move(new_folders))
                                                 .Set("tabs", std::move(new_pins))
                                                 .Set("splits", std::move(new_splits))
                                                 .Set("order", std::move(new_order)))) {
    for (const auto& id : created)
      DeleteContainer(profile, id);
    result_ = ZenImportResult();
    order_.clear();
    return false;
  }
  adding_ = !added.empty();
  if (demoted > 0) {
    result_.skipped.push_back(
        {"Essentials over the limit of 12, which became pinned tabs", demoted});
  }
  if (spaces.Find(source.active))
    result_.space = source.active;
  // Insert in final sidebar order so FinishSidebar() needs no bulk strip moves.
  std::vector<OrderedTab> ordered;
  ordered.reserve(tabs.size());
  std::map<std::string, size_t> row_index;
  for (size_t i = 0; i < tabs.size(); ++i) {
    const auto& row = tabs[i];
    const auto id = Text(row, "id");
    const bool pin = row.contains("pin");
    const auto space = Text(row, "space");
    const TabKind kind = !pin            ? TabKind::kNormal
                         : space.empty() ? TabKind::kEssential
                                         : TabKind::kPinned;
    ordered.push_back({id, kind, space, Text(row, "folder"), 0, false});
    row_index.emplace(id, i);
  }
  const auto arranged =
      ArrangeIds(spaces.all(), spaces.folders(), ordered, order_,
                 /*strip_wins=*/false);
  rows_.clear();
  rows_.reserve(tabs.size());
  std::vector<bool> taken(tabs.size(), false);
  for (const auto& id : arranged) {
    if (auto it = row_index.find(id); it != row_index.end() && !taken[it->second]) {
      taken[it->second] = true;
      rows_.push_back(std::move(tabs[it->second]));
    }
  }
  for (size_t i = 0; i < tabs.size(); ++i) {
    if (!taken[i])
      rows_.push_back(std::move(tabs[i]));
  }
  for (const auto& icon : profile_.icons)
    icons_.try_emplace(icon.page, &icon);
  return true;
}

void ZenImporter::InsertTabs() {
  // The page of an open tab can still stop the window from closing.
  if (window_->GetTabStripModel()->closing_all() ||
      SidebarFile::TakeFault(SidebarFile::Fault::kSlowAdd) ||
      (next_ && SidebarFile::TakeFault(SidebarFile::Fault::kSlowNextBatch))) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, base::BindOnce(&ZenImporter::InsertTabs, weak_.GetWeakPtr()),
        base::Seconds(1));
    return;
  }
  // Null when the history of this profile could not start. Tabs need no icon.
  auto* favicons = FaviconServiceFactory::GetForProfile(
      browser_profile_, ServiceAccessType::EXPLICIT_ACCESS);
  const auto started = base::TimeTicks::Now();
  const size_t start = next_;
  const size_t end = std::min(next_ + kTabsPerTask, rows_.size());
  while (next_ < end) {
    const auto& row = rows_[next_++];
    const GURL url(Text(row, "url"));
    auto* tab = InsertRecord(
        window_,
        MakeUnloaded(window_, {.url = url,
                               .title = Text(row, "title"),
                               .container = Text(row, "container")}),
        row);
    auto icon = icons_.find(url);
    if (favicons && icon != icons_.end()) {
      favicons->MergeFavicon(
          url, icon->second->icon, favicon_base::IconType::kFavicon,
          base::MakeRefCounted<base::RefCountedBytes>(icon->second->png),
          gfx::Size());
      // Shows the stored icon. An unloaded tab asks no site for it.
      if (auto* driver = favicon::ContentFaviconDriver::FromWebContents(
              tab->GetContents()))
        driver->FetchFavicon(url, /*is_same_document=*/false);
    }
    if (next_ < end && base::TimeTicks::Now() - started >= kTabBudget)
      break;
  }
  Advance(static_cast<int>(next_ - start));
  if (next_ < rows_.size()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&ZenImporter::InsertTabs, weak_.GetWeakPtr()));
    return;
  }
  if (adding_)
    FinishSidebar();
  AddBookmarks();
}

void ZenImporter::FinishSidebar() {
  std::map<std::string, std::pair<std::string, Panes>> splits;
  for (const auto& row : rows_) {
    if (const auto* split = row.FindString("split")) {
      // The person can close a tab while the import runs.
      if (auto* tab = OpenTabData::Find(browser_profile_,
                                        *row.FindString("id"))) {
        splits[*split].first = Text(row, "layout");
        splits[*split].second.push_back(tab);
      }
    }
  }
  for (auto& [id, split] : splits) {
    if (split.second.size() > 1) {
      CreateSplit(split.second, split.first,
                  split_tabs::SplitTabId::FromRawToken(
                      *base::Token::FromString(id)));
    }
  }
  // The new items are below the old ones in each section.
  auto order = WindowSpaces::From(window_).Order(window_);
  const base::flat_set<std::string_view> imported(order_.begin(), order_.end());
  std::erase_if(order, [&](const std::string& id) {
    return imported.contains(id);
  });
  order.insert(order.end(), order_.begin(), order_.end());
  ApplyOrder(window_, std::move(order));
  adding_ = false;
  SidebarStore::For(browser_profile_)->FinishAdd();
}

void ZenImporter::AddBookmarks() {
  if (parts_.bookmarks) {
    auto* model =
        BookmarkModelFactory::GetForBrowserContext(browser_profile_);
    result_.bookmarks_failed =
        !model || !model->loaded() || !profile_.bookmark_bar;
    if (!result_.bookmarks_failed) {
      model->BeginExtensiveChanges();
      MergeBookmarks(*model, model->bookmark_bar_node(), *profile_.bookmark_bar,
                     result_);
      MergeBookmarks(*model, model->other_node(), *profile_.other_bookmarks,
                     result_);
      model->EndExtensiveChanges();
      AddSkipped(result_.skipped, profile_.skipped_bookmarks);
    }
  }
  AddHistory();
}

void ZenImporter::AddHistory() {
  if (!parts_.history) {
    Finish();
    return;
  }
  auto* history = HistoryServiceFactory::GetForProfile(
      browser_profile_, ServiceAccessType::EXPLICIT_ACCESS);
  if (!history || !profile_.history) {
    result_.history_failed = true;
    Finish();
    return;
  }
  history->ScheduleDBTask(
      FROM_HERE,
      std::make_unique<HistoryTask>(
          std::move(*profile_.history),
          base::BindPostTaskToCurrentDefault(base::BindRepeating(
              &ZenImporter::Advance, weak_.GetWeakPtr())),
          base::BindPostTaskToCurrentDefault(base::BindOnce(
              &ZenImporter::HistoryAdded, weak_.GetWeakPtr()))),
      &tracker_);
}

void ZenImporter::HistoryAdded(bool complete, int added, int present) {
  result_.history_failed = !complete;
  if (complete)
    AddSkipped(result_.skipped, profile_.skipped_history);
  result_.history = added;
  result_.present += present;
  Finish();
}

void ZenImporter::Finish() {
  // The owner can delete this in the callback.
  std::move(done_).Run(std::move(result_));
}

void ZenImporter::Advance(int count) {
  completed_ += count;
  if (total_ > 0 && count > 0)
    progress_.Run(completed_, total_);
}

}  // namespace open_desktop
