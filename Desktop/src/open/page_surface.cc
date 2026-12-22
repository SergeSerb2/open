#include "open/page_surface.h"

#include <algorithm>
#include "base/json/json_reader.h"
#include "base/strings/string_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "open/little_window.h"
#include "open/share.h"
#include "open/sidebar_import.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "open/urlbar.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "ui/base/base_window.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "url/origin.h"

namespace open_desktop {
namespace {
void AddRows(mojom::PageSurfaceModel& model,
             const base::ListValue& items,
             int depth) {
  for (const auto& value : items) {
    const auto& item = value.GetDict();
    if (const auto* folder = item.FindList("items")) {
      model.rows.push_back(
          mojom::ShareRow::New(depth, *item.FindString("name"), true));
      AddRows(model, *folder, depth + 1);
    } else if (const auto* split = item.FindList("tabs")) {
      AddRows(model, *split, depth);
    } else {
      auto* label = item.FindString("label");
      model.rows.push_back(mojom::ShareRow::New(
          depth, label ? *label : *item.FindString("url"), false));
    }
  }
}
}  // namespace
PageSurface::PageSurface(BrowserView* owner) : PageBase(owner) {}
PageSurface::~PageSurface() = default;
void PageSurface::SetLoading(bool loading, base::TimeTicks start) {
  if (loading == model_->loading)
    return;
  model_->loading = loading;
  model_->long_load = false;
  timer_.Stop();
  if (loading) {
    timer_.Start(FROM_HERE,
                 std::max(base::TimeDelta(),
                          base::Seconds(3) - (base::TimeTicks::Now() - start)),
                 base::BindOnce(
                     [](PageSurface* self) {
                       self->model_->long_load = true;
                       self->Update();
                     },
                     base::Unretained(this)));
  } else if (!HasShare() && !model_->crash_hold) {
    timer_.Start(FROM_HERE, base::Milliseconds(300),
                 base::BindOnce(
                     [](PageSurface* self) {
                       if (!self->HasShare() && !self->model_->crash_hold)
                         self->Remove();
                     },
                     base::Unretained(this)));
  }
  Update();
}
void PageSurface::Position() {
  auto* view = owner()->GetActiveContentsWebView();
  if (!view)
    return;
  auto bounds =
      views::View::ConvertRectToTarget(view, owner(), view->GetLocalBounds());
  if (model_->top == bounds.y() && model_->left == bounds.x() &&
      model_->width == bounds.width() && model_->height == bounds.height())
    return;
  model_->top = bounds.y();
  model_->left = bounds.x();
  model_->width = bounds.width();
  model_->height = bounds.height();
  Update();
}
void PageSurface::Update() {
  if (page_)
    page_->Update(model_.Clone());
}
void PageSurface::Preview(const base::DictValue& link, const GURL& url) {
  url_ = url;
  model_->share_type = *link.FindString("type");
  Update();
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = url::Origin::Create(url).GetURL().Resolve(
      "/api/shares/" + *link.FindString("id"));
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  request->redirect_mode = network::mojom::RedirectMode::kError;
  constexpr auto annotation =
      net::DefineNetworkTrafficAnnotation("open_share_preview", R"(
    semantics {
      sender: "Open Desktop"
      description: "Retrieves a shared sidebar preview from the configured server."
      trigger: "User navigates to a shared Space or Folder link."
      data: "Share identifier in the URL."
      destination: WEBSITE
    }
    policy {
      cookies_allowed: NO
      setting: "No request is made unless a share server has been configured."
      policy_exception_justification: "User-initiated navigation."
    })");
  loader_ = network::SimpleURLLoader::Create(std::move(request), annotation);
  loader_->SetTimeoutDuration(base::Seconds(30));
  loader_->DownloadAsStream(window()
                                ->GetProfile()
                                ->GetDefaultStoragePartition()
                                ->GetURLLoaderFactoryForBrowserProcess()
                                .get(),
                            this);
}
void PageSurface::OnDataReceived(std::string_view bytes,
                                 base::OnceClosure resume) {
  if (body_.size() + bytes.size() > kMaxImportBytes) {
    loader_.reset();
    OnComplete(false);
    return;
  }
  body_.append(bytes);
  std::move(resume).Run();
}
void PageSurface::OnRetry(base::OnceClosure retry) {
  NOTREACHED();
}
void PageSurface::OnComplete(bool success) {
  auto envelope = success
                      ? base::JSONReader::ReadDict(body_, base::JSON_PARSE_RFC)
                      : std::nullopt;
  body_.clear();
  body_.shrink_to_fit();
  auto* doc = envelope ? envelope->FindDict("data") : nullptr;
  const bool split = model_->share_type == "split-view";
  if (!doc || !ValidateShare(*doc) || !FitsImportBudget(*doc) ||
      *doc->FindStringByDottedPath("shared.type") !=
          (split ? "splitView" : model_->share_type)) {
    model_->failed = true;
    if (split)
      ShowToast(owner(), "share-error", "Unable to open shared split");
  } else if (split) {
    doc_ = std::move(*doc);
    ImportAndClose();
    return;
  } else {
    doc_ = std::move(*doc);
    model_->title = *doc_.FindStringByDottedPath("shared.name");
    base::TrimWhitespaceASCII(model_->title, base::TRIM_ALL, &model_->title);
    if (model_->title.empty())
      model_->title = model_->share_type == "space" ? "Space" : "Folder";
    if (auto* name = envelope->FindString("name"))
      model_->author = *name;
    AddRows(*model_, *doc_.FindListByDottedPath("shared.items"), 0);
  }
  Update();
}
void PageSurface::ShowCrashHold(bool can_load) {
  model_->crash_hold = true;
  model_->can_load_held = can_load;
  Update();
}
void PageSurface::SetSolidRects(std::vector<mojom::SolidRectPtr> rects) {
  preview_rendered_ = !rects.empty() && !doc_.empty();
  crash_hold_rendered_ = !rects.empty() && model_->crash_hold;
  UpdateRects(rects);
}
void PageSurface::AcceptShare() {
  ConfirmShare();
}
void PageSurface::LoadHeldTab() {
  if (!model_->crash_hold)
    return;
  auto* browser = window();
  auto& spaces = WindowSpaces::From(browser);
  const std::string id = spaces.crash_hold_tab();
  if (auto* tab = id.empty()
                      ? nullptr
                      : OpenTabData::Find(browser->GetProfile(), id)) {
    // Activating the tab removes this surface inside Host::TabChanged.
    ActivateInWindow(browser, tab);
    return;
  }
  spaces.ClearCrashHold();
  Remove();
}
bool PageSurface::ConfirmShare() {
  return HasPreview() && ImportAndClose();
}
bool PageSurface::ImportAndClose() {
  auto* strip = window()->GetTabStripModel();
  auto* tab = strip->GetActiveTab();

  if (!tab || tab->GetContents()->GetLastCommittedURL() != url_ || doc_.empty())
    return false;
  auto handle = tab->GetHandle();
  auto document = std::move(doc_);
  const bool only_tab = strip->count() == 1;
  auto* source = window();
  auto* target = source;
  auto regular = [](BrowserWindowInterface* w) {
    return w->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
           WindowSpaces::From(w).synced() && !WindowSpaces::From(w).little() &&
           !WindowSpaces::From(w).closing();
  };
  if (!regular(source)) {
    target = nullptr;
    for (auto* candidate : GetAllBrowserWindowInterfaces()) {
      if (candidate->GetProfile() == source->GetProfile() &&
          regular(candidate)) {
        target = candidate;
        break;
      }
    }
    if (!target) {
      auto alive = source->GetWeakPtr();
      target = chrome::OpenEmptyWindow(source->GetProfile(), false);
      if (!alive)
        return false;
    }
  }
  const bool from_little = WindowSpaces::From(source).little();
  // Activating a standalone split can destroy the preview synchronously.
  std::string created_space;
  if (target && ImportShare(target, document, &created_space)) {
    ShowToast(BrowserView::GetBrowserViewForBrowser(target), "share-imported",
              "Import complete");
    if (from_little && !created_space.empty()) {
      if (const auto* space = WindowSpaces::From(target).Find(created_space)) {
        ActivateSpace(target, *space);
      }
      if (target->GetWindow()->IsMinimized())
        target->GetWindow()->Restore();
      target->GetWindow()->Activate();
      CancelLittleCaller(source);
      source->GetWindow()->Close();
      return true;
    }
    if (target == source && only_tab && strip->GetActiveTab() == tab)
      ShowStart(source);
    strip->CloseTab(handle, CLOSE_NONE);
    return true;
  }
  return false;
}
BEGIN_METADATA(PageSurface)
END_METADATA
}  // namespace open_desktop
