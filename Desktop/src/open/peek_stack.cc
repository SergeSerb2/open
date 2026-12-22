#include "open/peek_stack.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/peek.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"

namespace open_desktop {
namespace {

using Handles = std::vector<tabs::TabHandle>;

void Drop(tabs::TabHandle handle) {
  if (auto* tab = handle.Get()) {
    tab->GetBrowserWindowInterface()
        ->GetTabStripModel()
        ->DetachAndDeleteWebContents(handle);
  }
}

void DropAll(const Handles& handles) {
  for (auto handle : handles)
    Drop(handle);
}

}  // namespace

// Waits for a page that asks its own questions before it closes. Undo is on
// offer only after the page has really closed.
class PeekStack::Closing : public content::WebContentsObserver {
 public:
  Closing(tabs::TabInterface* peek, tabs::TabInterface* copy)
      : content::WebContentsObserver(peek->GetContents()),
        peek_(peek->GetHandle()),
        copy_(copy->GetHandle()) {}

 private:
  void WebContentsDestroyed() override {
    if (auto* copy = copy_.Get())
      Offer(copy);
    delete this;
  }
  void BeforeUnloadDialogCancelled() override {
    if (auto* peek = peek_.Get())
      OpenTabData::From(peek).peek_state_ = OpenTabData::PeekState::kOpen;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&Drop, copy_));
    delete this;
  }

  tabs::TabHandle peek_;
  tabs::TabHandle copy_;
};

std::vector<tabs::TabInterface*> PeekStack::All(tabs::TabInterface* source) {
  std::vector<tabs::TabInterface*> all;
  for (const auto& peek : OpenTabData::From(source).peeks_) {
    if (peek)
      all.push_back(peek.get());
  }
  return all;
}

void PeekStack::Push(tabs::TabInterface* source, tabs::TabInterface* peek) {
  Release(peek);
  auto& stack = OpenTabData::From(source);
  // Undo must not make a full stack larger.
  if (stack.peeks().size() + 1 >= kMaxPeeks) {
    Handles waiting;
    for (auto* other : All(source)) {
      if (OpenTabData::From(other).dismissed())
        waiting.push_back(other->GetHandle());
    }
    DropAll(waiting);
  }
  auto& data = OpenTabData::From(peek);
  data.parent_ = source->GetWeakPtr();
  stack.peeks_.push_back(peek->GetWeakPtr());
  data.Save(peek);
}

// Out of the list and off the Undo offer. The source stays known, so that
// nobody takes the tab for a normal one.
void PeekStack::Leave(tabs::TabInterface* peek) {
  auto& data = OpenTabData::From(peek);
  if (data.dismissal_.IsRunning()) {
    data.dismissal_.Stop();
    if (auto* host = PeekUndoHost::Get(peek->GetBrowserWindowInterface()))
      host->HidePeekUndo(OpenTabData::Id(peek));
  }
  if (data.parent_) {
    std::erase_if(OpenTabData::From(data.parent_.get()).peeks_,
                  [&](const auto& other) {
                    return !other || other.get() == peek;
                  });
  }
}

void PeekStack::Release(tabs::TabInterface* peek) {
  Leave(peek);
  auto& data = OpenTabData::From(peek);
  data.parent_.reset();
  data.peek_state_ = OpenTabData::PeekState::kOpen;
}

void PeekStack::Offer(tabs::TabInterface* peek) {
  OpenTabData::From(peek).dismissal_.Start(
      FROM_HERE, base::Seconds(5), base::BindOnce(&Drop, peek->GetHandle()));
  if (auto* host = PeekUndoHost::Get(peek->GetBrowserWindowInterface()))
    host->ShowPeekUndo(OpenTabData::Id(peek));
}

void PeekStack::Dismiss(tabs::TabInterface* peek) {
  using State = OpenTabData::PeekState;
  auto& data = OpenTabData::From(peek);
  if (data.peek_state_ != State::kOpen)
    return;
  auto* strip = peek->GetBrowserWindowInterface()->GetTabStripModel();
  auto* source = data.parent();
  auto* page = peek->GetContents();
  auto* origin = PeekOrigin::Of(page);
  if (page->NeedToFireBeforeUnload()) {
    // This page has a say in its closing, so it cannot wait out of sight.
    // Undo loads its history again.
    auto copy = page->Clone();
    if (origin) {
      PeekOrigin::Set(copy.get(), origin->source, origin->link);
      PeekOrigin::Of(copy.get())->muted = page->IsAudioMuted();
    }
    const int index = strip->InsertWebContentsAt(
        strip->count(), std::move(copy), AddTabTypes::ADD_NONE);
    auto* stand_in = strip->GetTabAtIndex(index);
    auto& waiting = OpenTabData::From(stand_in);
    waiting.parent_ = source->GetWeakPtr();
    waiting.peek_state_ = State::kDismissed;
    OpenTabData::From(source).peeks_.push_back(stand_in->GetWeakPtr());
    waiting.Save(stand_in);
    data.peek_state_ = State::kAsking;
    new Closing(peek, stand_in);
    strip->CloseTab(peek->GetHandle(), CLOSE_USER_GESTURE);
    return;
  }
  if (origin)
    origin->muted = page->IsAudioMuted();
  page->SetAudioMuted(true);
  data.peek_state_ = State::kDismissed;
  ActivateTab(source);
  Offer(peek);
}

bool PeekStack::Undo(BrowserWindowInterface* window, const std::string& id) {
  auto* peek = OpenTabData::Find(window->GetProfile(), id);
  if (!peek || !OpenTabData::From(peek).dismissal_.IsRunning())
    return false;
  auto& data = OpenTabData::From(peek);
  auto* source = data.parent();
  auto& spaces = WindowSpaces::From(window);
  const auto& owner = OpenTabData::From(source);
  if (owner.Locked(spaces))
    return false;
  if (auto* origin = PeekOrigin::Of(peek->GetContents())) {
    peek->GetContents()->SetAudioMuted(origin->muted);
    origin->fresh = true;
  }
  Push(source, peek);
  // An Essential shows its Peek in the Space on screen.
  data.Move(peek, owner.kind() == TabKind::kEssential ? spaces.active()
                                                      : owner.space());
  peek->GetContents()->GetController().LoadIfNecessary();
  ActivateTab(peek);
  return true;
}

void PeekStack::Close(tabs::TabInterface* source) {
  Handles handles;
  for (auto* peek : All(source))
    handles.push_back(peek->GetHandle());
  DropAll(handles);
}

void PeekStack::CloseDismissed(BrowserWindowInterface* window) {
  Handles handles;
  for (auto* tab : *window->GetTabStripModel()) {
    if (OpenTabData::From(tab).dismissed())
      handles.push_back(tab->GetHandle());
  }
  DropAll(handles);
}

void PeekStack::HideOffers(BrowserWindowInterface* window) {
  auto* host = PeekUndoHost::Get(window);
  if (!host)
    return;
  for (auto* tab : *window->GetTabStripModel()) {
    if (OpenTabData::From(tab).dismissed())
      host->HidePeekUndo(OpenTabData::Id(tab));
  }
}

void PeekStack::CloseAll(BrowserWindowInterface* window) {
  Handles handles;
  for (auto* tab : *window->GetTabStripModel()) {
    if (OpenTabData::From(tab).parent())
      handles.push_back(tab->GetHandle());
  }
  DropAll(handles);
}

tabs::TabInterface* PeekStack::WillRemove(tabs::TabInterface* tab) {
  for (auto* peek : All(tab)) {
    if (!OpenTabData::From(peek).dismissed()) {
      Release(peek);
      continue;
    }
    // The strip is busy. Nothing can bring this page back until it closes.
    Leave(peek);
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&Drop, peek->GetHandle()));
  }
  auto& data = OpenTabData::From(tab);
  auto* source = data.parent();
  const bool open = source && !data.dismissed();
  Release(tab);
  if (!open)
    return nullptr;
  auto* below = OpenTabData::From(source).glance();
  return below ? below : source;
}

}  // namespace open_desktop
