#ifndef OPEN_SIDEBAR_DROP_H_
#define OPEN_SIDEBAR_DROP_H_

#include <memory>
#include <optional>
#include <utility>

#include "base/supports_user_data.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/drop_data.h"
#include "content/public/common/url_constants.h"

namespace open_desktop {

// What was last dropped on a sidebar page. The page names the place, and the
// browser opens this. So the page needs no file paths, and cannot make up a
// drop.
class SidebarDrop : public base::SupportsUserData::Data {
 public:
  explicit SidebarDrop(const content::DropData& data) : data_(data) {}

  static void Keep(content::WebContents* contents,
                   const content::DropData& data) {
    const auto& url = contents->GetLastCommittedURL();
    if (url.SchemeIs(content::kChromeUIScheme) && url.host() == "open-sidebar")
      contents->SetUserData(&key_, std::make_unique<SidebarDrop>(data));
  }

  static std::optional<content::DropData> Take(content::WebContents* contents) {
    auto* kept = static_cast<SidebarDrop*>(contents->GetUserData(&key_));
    if (!kept)
      return std::nullopt;
    auto data = std::move(kept->data_);
    contents->RemoveUserData(&key_);
    return data;
  }

 private:
  inline static int key_;
  content::DropData data_;
};

}  // namespace open_desktop

#endif  // OPEN_SIDEBAR_DROP_H_
