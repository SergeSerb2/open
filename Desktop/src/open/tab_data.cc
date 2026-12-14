#include "open/tab_data.h"

#include <map>

#include "base/no_destructor.h"
#include "base/supports_user_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace open_desktop {
namespace {

// Non-owning. TabFeatures registers once, even if the strip changes or a
// discarded page is replaced. M1 has one live TabModel per UUID.
using OpenTabIndex = std::map<OpenTabId, tabs::TabHandle>;

OpenTabIndex& Index() {
  static base::NoDestructor<OpenTabIndex> index;
  return *index;
}

// Session restore constructs WebContents before it constructs the TabModel.
struct RestoredId : base::SupportsUserData::Data {
  explicit RestoredId(OpenTabId value) : id(value) {}
  OpenTabId id;
};

OpenTabId TakeId(content::WebContents* contents) {
  auto restored = contents->TakeUserData(kTabKey);
  return restored ? static_cast<RestoredId*>(restored.get())->id
                  : base::Uuid::GenerateRandomV4();
}

}  // namespace

DEFINE_USER_DATA(OpenTabData);

OpenTabData::OpenTabData(tabs::TabInterface& tab)
    : id_(TakeId(tab.GetContents())),
      registration_(tab.GetUnownedUserDataHost(), *this) {
  CHECK(Index().emplace(id_, tab.GetHandle()).second);
}

OpenTabData::~OpenTabData() {
  Index().erase(id_);
}

tabs::TabInterface* OpenTabData::Find(const std::string& id) {
  auto it = Index().find(base::Uuid::ParseLowercase(id));
  return it == Index().end() ? nullptr : it->second.Get();
}

void OpenTabData::StageRestore(content::WebContents* contents,
                               const std::string& id) {
  contents->SetUserData(
      kTabKey, std::make_unique<RestoredId>(base::Uuid::ParseLowercase(id)));
}

std::string OpenTabData::Id(const tabs::TabInterface* tab) {
  return Get(tab->GetUnownedUserDataHost())->id_.AsLowercaseString();
}

std::string OpenTabData::Id(content::WebContents* contents) {
  return Id(tabs::TabInterface::GetFromContents(contents));
}

}  // namespace open_desktop
