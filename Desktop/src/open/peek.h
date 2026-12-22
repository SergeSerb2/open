#ifndef OPEN_PEEK_H_
#define OPEN_PEEK_H_

#include <string>

#include "base/supports_user_data.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/gfx/geometry/rect.h"

class BrowserWindowInterface;
class GURL;
class Profile;
namespace content {
class WebContents;
}

namespace open_desktop {

class OpenTabData;

inline constexpr size_t kMaxPeeks = 5;
inline constexpr char kPeekOtherSites[] = "open.peek.other_sites";
inline constexpr char kPeekShiftClick[] = "open.peek.shift_click";

// Where a Peek came from. It grows from this link and shrinks back to it.
struct PeekOrigin : base::SupportsUserData::Data {
  PeekOrigin(std::string source, gfx::Rect link);
  ~PeekOrigin() override;
  static PeekOrigin* Of(content::WebContents* page);
  static void Set(content::WebContents* page,
                  std::string source,
                  gfx::Rect link);

  // The tab with the link: the source tab, or the Peek below in the stack.
  std::string source;
  // In the source page, from its top left corner.
  gfx::Rect link;
  // The next picture shows this Peek for the first time.
  bool fresh = true;
  // Without Peek, the link would have loaded in the tab `source`.
  bool in_place = false;
  // The page was silent by choice before it closed.
  bool muted = false;
};

// The part of a window that offers Undo after a Peek closes.
class PeekUndoHost {
 public:
  DECLARE_USER_DATA(PeekUndoHost);
  static PeekUndoHost* Get(BrowserWindowInterface* window);
  // Five seconds from now, or until `HidePeekUndo`.
  virtual void ShowPeekUndo(const std::string& tab) = 0;
  virtual void HidePeekUndo(const std::string& tab) = 0;

 protected:
  virtual ~PeekUndoHost() = default;
};

// A sign-in or payment page, or an answer of one. It belongs in a tab: the flow
// goes to other sites and returns to the page that started it.
bool NeedsTab(const GURL& url);

// The source is a pinned tab, an Essential or a Peek, and the link goes to a
// different registrable domain.
bool PeeksOtherSite(Profile* profile,
                    const OpenTabData& source,
                    const GURL& from,
                    const GURL& to);

// The modifiers (blink::WebInputEvent) ask for a Peek.
bool PeeksWithModifiers(Profile* profile, int modifiers);

}  // namespace open_desktop

#endif  // OPEN_PEEK_H_
