#ifndef OPEN_PEEK_STACK_H_
#define OPEN_PEEK_STACK_H_

#include <string>
#include <vector>

class BrowserWindowInterface;
namespace tabs {
class TabInterface;
}

namespace open_desktop {

// The one owner of the Peeks of a source tab: the open ones from the bottom to
// the top, and the dismissed ones that wait for Undo. Only this class changes a
// stack or closes its pages. A page of a stack is on screen, one selection away
// from it, or on offer for Undo. In every other case it closes.
class PeekStack {
 public:
  // The Peeks of `source` in every state, from the bottom to the top.
  static std::vector<tabs::TabInterface*> All(tabs::TabInterface* source);
  // `peek` becomes the top Peek of `source`.
  static void Push(tabs::TabInterface* source, tabs::TabInterface* peek);
  // `peek` leaves its stack and becomes a normal tab.
  static void Release(tabs::TabInterface* peek);
  // Closes an open Peek and offers Undo for five seconds.
  static void Dismiss(tabs::TabInterface* peek);
  static bool Undo(BrowserWindowInterface* window, const std::string& id);

  // These close at once, without a question and without Undo, like a source tab
  // closes its Peeks.
  static void Close(tabs::TabInterface* source);
  static void CloseDismissed(BrowserWindowInterface* window);
  // Takes the Undo messages away. A new Peek has its buttons in that place.
  static void HideOffers(BrowserWindowInterface* window);
  static void CloseAll(BrowserWindowInterface* window);

  // The strip is about to remove `tab`. Its open Peeks stay as normal tabs, and
  // the dismissed ones close. Returns the tab to show after an open Peek: the
  // Peek below it, or its source.
  static tabs::TabInterface* WillRemove(tabs::TabInterface* tab);

 private:
  class Closing;

  static void Leave(tabs::TabInterface* peek);
  static void Offer(tabs::TabInterface* peek);
};

}  // namespace open_desktop

#endif  // OPEN_PEEK_STACK_H_
