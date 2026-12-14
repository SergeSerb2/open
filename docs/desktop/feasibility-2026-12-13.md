# Can Open deliver Zen on Chromium?

> Snapshot of the 2026-12-13 assessment. Links into `.re/` point to local, git-ignored evidence on the Linux VM.

**Decision, December 13, 2026.** A shared desktop browser with Zen’s visible behavior is technically plausible. A literal engine replacement that keeps every Firefox capability and third-party integration unchanged is not. I would fund a short proof of the difficult parts before committing to a full port.

The reference is the installed Mac version, [Zen 1.26b](https://github.com/zen-browser/desktop/releases/tag/1.26b), built on Firefox 162. The platform scope follows [Zen desktop](https://zen-browser.app/download/). Open’s existing [Unified targets](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/README.md:3) cover macOS arm64, Windows x64 and Linux x64. Additional CPU architectures and Linux packages need their own qualification.

## Which base to keep

- **Keep the native Mac app available.** Its [AppKit UI](/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/docs/architecture.md:15), [pin behavior check](/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/tools/e2e/sidebar_pinfav.py:119) and [quit-time history capture](/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/App/AppDelegate.swift:300) set a quality floor. Use Zen as the reference wherever the expected behavior differs. Keep the existing app and its user data separate through the transition.
- **Start a clean browser window on current full Chromium.** Keep Chromium in charge of live tabs, navigation, browser contexts, permissions, extensions and page hosting. Try its [vertical tab strip and split content views](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/browser_view.cc#L965-L1008) as foundations. Give Open ownership of the user’s organization, appearance and commands. Associate one persistent tab ID with its live page, or with saved state when unloaded. Treat a Favorite or pane as a way to reach that tab.
- **Use Unified selectively.** The [build scripts](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/scripts/unified-build:74), [socket client](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/tests/e2e/open_client.py:6), profile plumbing and WebUI packaging are useful starting points. Evaluate Peek, ad blocking, sync, settings and other features individually. The old shell [overrides Chromium’s window layout](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/patches/chromium/0002-open-browser-view-hook.patch:108) and [synchronizes two tab models](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.h:66). Reusing that entire shell would carry the defects below into the new product.
- **Keep one implementation of the interface across desktops.** Use Chromium Views for window and page layout, focus and drag handling. Use internal WebUI for rich panels. Prototype CSS styling for the sidebar early if compatibility with existing Zen Mods is important. Native Views do not provide Firefox’s UI element tree. Use OS-specific code for menus, window controls, accessibility, shortcuts, packaging and updates.

## What I reproduced

I ran the prebuilt November 27 macOS Unified app at Chromium 156.0.8078.48 through its automation socket with two disposable profiles and local pages. I used the runner and source from `t3/windows-version-feasibility` at `8fc5c99b`. Both sessions included a clean quit and relaunch. [Display record](/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/.re/zen-1.26b/displays.txt).

| Flow | Observed result | Evidence |
| --- | --- | --- |
| Pin, select and press Command-W | The pin went to Archive. Zen’s default resets and unloads the tab, then switches away. | [Before](/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/.re/zen-1.26b/pin-before.png) · [After](/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/.re/zen-1.26b/pin-after.png) · [Open close path](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.cc:1437) · [Zen defaults](https://github.com/zen-browser/desktop/blob/1.26b/prefs/zen/workspaces.yaml#L57-L58) |
| Follow a link, quit, reopen, go Back | Both trials restored the last URL. The history length fell from two to one, and Back failed. One trial used direct navigation and one followed an actual link. | [Unified shutdown capture](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_sleep_controller.cc:142) · [Existing exit check](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/tests/e2e/verify_unified.py:1972). The cause still needs tracing. |
| Select a Favorite and individual split panes | Creation worked. The selection command rejected all three IDs. This was an app command check. I did not test every pointer route. | [Split snapshot](/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/.re/zen-1.26b/split.png) · [Selection](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.cc:1385) requires a sidebar node, but [the lookup](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/core/model/browser_model.cc:563) excludes Favorites and panes. [Tile](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_window_controller.cc:2939) and [pane](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_window_controller.cc:8587) handlers call that same entry point. |
| Run Unified’s extension check | Passed with zero extension actions. Store installation, action popups and tab access remain unverified. | [The check](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/tests/e2e/verify_unified.py:966) only checks the types of two lists. |

I did not rebuild the native browser, run the native Mac release or repeat the desktop checks on Windows or Linux. In an isolated copy, both Unified WebUI and SyncServer passed their tsrs checks and production builds, including Vite and resource generation for WebUI.

## Chromium upgrade cost

I ran the branch’s [hook checker](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/scripts/apply-chromium-hooks.py:1669) with `--check` against the upstream files referenced by its 15 patch groups. [Google’s December release record](https://chromereleases.googleblog.com/2026/12/) identifies the updated 156 branch for Mac and Windows and the move to 159 for all three desktop platforms.

| Source tag | Check result |
| --- | --- |
| [156.0.8078.48](/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/.re/zen-1.26b/hooks-156.0.8078.48.txt) | All 110 checks passed on Open’s existing pin. |
| [156.0.8078.149](/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/.re/zen-1.26b/hooks-156.0.8078.149.txt) | All 110 passed on the newer 156 tag. |
| [159.0.8154.58](/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/.re/zen-1.26b/hooks-159.0.8154.58.txt) | 107 passed. The UI build target no longer matches and two hooks refer to a missing tab helper header. |

These results only show whether the expected source locations still exist and match. They do not establish compilation, Rust dependency compatibility or runtime quality. Automated upstream updates, builds, signed packages and an installable update path are ongoing costs. Unified’s [manual update action](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_window_controller.cc:6736) opens a download URL.

## Where 1:1 gets expensive

| Area | Assessment |
| --- | --- |
| Sidebar, Essentials, folders, shortcuts, search, themes, Compact Mode, Glance, splits, Little Zen | Rebuildable. Compare against [Compact Mode](https://docs.zen-browser.app/user-manual/compact-mode) and [Glance’s implementation](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/glance/ZenGlanceManager.mjs#L67-L108). The latter creates Firefox-specific UI and browser elements. Match focus, gestures, timing and interactions across features. |
| Shared windows and recovery | [Zen mirrors a single live tab](https://docs.zen-browser.app/user-manual/window-sync) and shows a preview in the inactive window. Its [window sync](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/sessionstore/ZenWindowSync.sys.mjs#L6-L23) uses Firefox’s session services. Open needs an explicit owner for the live page, with independent selection per window and verified restart behavior. |
| Container tabs | [Zen containers](https://docs.zen-browser.app/user-manual/workspaces) allow different logins inside one profile while sharing history and extensions. [Unified assigns profiles by Space](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_model_util.cc:56). A profile per account is a different behavior. Prove per-tab isolation, including redirects, popups, permissions and restored sessions. |
| Mods, extensions and sync | [Zen Mods style the browser with CSS and Zen uses Firefox add-ons](https://docs.zen-browser.app/user-manual/extensions). Chromium extensions and redesigned style hooks can offer equivalents. Existing Firefox add-ons and CSS selectors have no general drop-in path. [Zen’s cross-device Spaces sync](https://zen-browser.app/release-notes/) uses Mozilla accounts. [Open Sync](/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/docs/sync.md) can support equivalent workflows. Compatibility with an existing account or dataset requires separate proof and a migration plan. |

I found no drop-in base among the projects checked. [Zenium](https://github.com/BenItBuhner/Zenium) targets an earlier Zen release on Electron, which [supports only a subset of Chrome extensions](https://www.electronjs.org/docs/latest/api/extensions). [Loka](https://github.com/loka-browser/loka) describes itself as early and Windows-first. [Essence](https://github.com/essence-dx/browser) describes its migration as unfinished. This comparison uses project documentation, not runtime evaluation.

## First decision point

Use a separate experimental build. Budget a few weeks to assess the following risks, then estimate the full effort from measured progress. A polished three-platform release is a multi-month project with ongoing upkeep. These are planning estimates.

1. Build the same Chromium revision on all three desktop targets. Carry one update through the build process. Keep the Mac release independent.
2. On each platform, put a tab in a folder, pin it, close it with the shortcut and reopen it. Move a tab between Spaces, open Glance, promote to a split, change the active pane, then select that same tab in a second window. Check actual page identity, focus and Back history after quit and after forced recovery.
3. Sign in to one test site with two isolated accounts in one profile. Install a real Chrome Web Store extension. Check its popup, active-tab identity and behavior in both sessions. Confirm the accounts stay isolated after restart.
4. Compare the actual windows with Zen 1.26b per platform at matching display scales. Review hover, drag, keyboard navigation, animations, scrolling and accessibility. Compare Mac responsiveness with native Open. Add migration and rollback checks before using real profiles.

If these checks cannot pass without splitting the interface into separate implementations or sacrificing required behavior, revisit the architecture before building the remaining features. Use the [linked index of 232 Zen browser test files](zen-browser-tests.md) to track the wider scope. They are reference material, not a parity score.
