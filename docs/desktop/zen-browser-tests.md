# Zen 1.26b browser test index

232 source files in 31 areas. Use this as a reference when writing end-to-end scenarios for Open. The file count does not measure features, coverage, or passing tests. Some files contain several cases or run only on certain platforms.

This index lists `browser_*.js` files under [Zen’s test directory](https://github.com/zen-browser/desktop/tree/1.26b/src/zen/tests) outside the `mochitests/` subtree, from the [1.26b source tree](https://api.github.com/repos/zen-browser/desktop/git/trees/1.26b?recursive=1). It links to the pinned revision `a9b6d24f89`. No Zen test code was copied or run.

| Area | Files |
| --- | ---: |
| [About](#area-about) | 1 |
| [Address bar](#area-urlbar) | 6 |
| [Boosts](#area-boosts) | 23 |
| [Browser UI](#area-ui) | 5 |
| [Compact Mode](#area-compact_mode) | 3 |
| [Container-specific Essentials](#area-container_essentials) | 4 |
| [Device sync](#area-device_sync) | 6 |
| [Folders](#area-folders) | 15 |
| [Glance](#area-glance) | 8 |
| [Integrations](#area-integrations) | 4 |
| [Keyboard shortcuts](#area-kbs) | 4 |
| [Library](#area-library) | 10 |
| [Little Zen](#area-little_window) | 9 |
| [Live Folders](#area-live-folders) | 3 |
| [Media](#area-media) | 6 |
| [Migration](#area-migration) | 3 |
| [Performance](#area-performance) | 23 |
| [Pinned tabs](#area-pinned) | 12 |
| [Popover](#area-popover) | 1 |
| [Security](#area-security) | 1 |
| [Settings](#area-settings) | 8 |
| [Share](#area-share) | 8 |
| [Site control](#area-site_control) | 6 |
| [Space routing](#area-space_routing) | 9 |
| [Spaces](#area-spaces) | 25 |
| [Split View](#area-split_view) | 8 |
| [Tabs](#area-tabs) | 9 |
| [URL bar actions](#area-ub-actions) | 2 |
| [Welcome](#area-welcome) | 1 |
| [Window dragging](#area-window_drag) | 1 |
| [Window sync](#area-window_sync) | 8 |

<a id="area-about"></a>
## About

- [browser_about_dialog.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/about/browser_about_dialog.js)

<a id="area-urlbar"></a>
## Address bar

- [browser_floating_urlbar.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/urlbar/browser_floating_urlbar.js)
- [browser_issue_7385.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/urlbar/browser_issue_7385.js)
- [browser_sidebar_provider.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/urlbar/browser_sidebar_provider.js)
- [browser_single_toolbar_blur_revert.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/urlbar/browser_single_toolbar_blur_revert.js)
- [browser_top_sites_shortcuts.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/urlbar/browser_top_sites_shortcuts.js)
- [browser_urlbar_close_token.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/urlbar/browser_urlbar_close_token.js)

<a id="area-boosts"></a>
## Boosts

- [browser_boost_selector_basic.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boost_selector_basic.js)
- [browser_boost_selector_escaping.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boost_selector_escaping.js)
- [browser_boost_selector_invalid.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boost_selector_invalid.js)
- [browser_boost_selector_nthchild.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boost_selector_nthchild.js)
- [browser_boosts_animation.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_animation.js)
- [browser_boosts_backend.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_backend.js)
- [browser_boosts_background.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_background.js)
- [browser_boosts_border.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_border.js)
- [browser_boosts_code_editor.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_code_editor.js)
- [browser_boosts_gradient.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_gradient.js)
- [browser_boosts_inline_svg.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_inline_svg.js)
- [browser_boosts_input_text.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_input_text.js)
- [browser_boosts_invert.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_invert.js)
- [browser_boosts_outline.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_outline.js)
- [browser_boosts_placeholder.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_placeholder.js)
- [browser_boosts_pseudo_before.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_pseudo_before.js)
- [browser_boosts_shadow.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_shadow.js)
- [browser_boosts_svg_background_image.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_svg_background_image.js)
- [browser_boosts_svg_image.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_svg_image.js)
- [browser_boosts_svg_linear_gradient.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_svg_linear_gradient.js)
- [browser_boosts_svg_use_sprite.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_svg_use_sprite.js)
- [browser_boosts_text_color.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_text_color.js)
- [browser_boosts_zap_bar.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/boosts/browser_boosts_zap_bar.js)

<a id="area-ui"></a>
## Browser UI

- [browser_browser_toolbar.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/ui/browser_browser_toolbar.js)
- [browser_tab_loading_indicator.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/ui/browser_tab_loading_indicator.js)
- [browser_tab_renamer.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/ui/browser_tab_renamer.js)
- [browser_toasts.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/ui/browser_toasts.js)
- [browser_zen_commands.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/ui/browser_zen_commands.js)

<a id="area-compact_mode"></a>
## Compact Mode

- [browser_compact_mode_layout_event.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/compact_mode/browser_compact_mode_layout_event.js)
- [browser_compact_mode_width.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/compact_mode/browser_compact_mode_width.js)
- [browser_issue_15814.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/compact_mode/browser_issue_15814.js)

<a id="area-container_essentials"></a>
## Container-specific Essentials

- [browser_container_auto_switch.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/container_essentials/browser_container_auto_switch.js)
- [browser_container_specific_essentials.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/container_essentials/browser_container_specific_essentials.js)
- [browser_issue_15588.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/container_essentials/browser_issue_15588.js)
- [browser_issue_15917.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/container_essentials/browser_issue_15917.js)

<a id="area-device_sync"></a>
## Device sync

- [browser_apply_skew.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/device_sync/browser_apply_skew.js)
- [browser_builtin_containers.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/device_sync/browser_builtin_containers.js)
- [browser_folder_delete.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/device_sync/browser_folder_delete.js)
- [browser_normal_tabs_apply.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/device_sync/browser_normal_tabs_apply.js)
- [browser_normal_tabs_order.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/device_sync/browser_normal_tabs_order.js)
- [browser_normal_tabs_projection.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/device_sync/browser_normal_tabs_projection.js)

<a id="area-folders"></a>
## Folders

- [browser_folder_basic_toggle.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_basic_toggle.js)
- [browser_folder_collapse_all.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_collapse_all.js)
- [browser_folder_create.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_create.js)
- [browser_folder_density.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_density.js)
- [browser_folder_empty_tab.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_empty_tab.js)
- [browser_folder_issue_15522.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_issue_15522.js)
- [browser_folder_issue_9885.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_issue_9885.js)
- [browser_folder_issue_9981.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_issue_9981.js)
- [browser_folder_level_checks.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_level_checks.js)
- [browser_folder_max_subfolders.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_max_subfolders.js)
- [browser_folder_multiselected.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_multiselected.js)
- [browser_folder_owner_tabs.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_owner_tabs.js)
- [browser_folder_reset_button.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_reset_button.js)
- [browser_folder_subfolder.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_subfolder.js)
- [browser_folder_visible_tabs.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/folders/browser_folder_visible_tabs.js)

<a id="area-glance"></a>
## Glance

- [browser_glance_basic.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/glance/browser_glance_basic.js)
- [browser_glance_close.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/glance/browser_glance_close.js)
- [browser_glance_close_select.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/glance/browser_glance_close_select.js)
- [browser_glance_expand.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/glance/browser_glance_expand.js)
- [browser_glance_next_tab.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/glance/browser_glance_next_tab.js)
- [browser_glance_prev_tab.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/glance/browser_glance_prev_tab.js)
- [browser_glance_select_parent.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/glance/browser_glance_select_parent.js)
- [browser_issue_14049.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/glance/browser_issue_14049.js)

<a id="area-integrations"></a>
## Integrations

- [browser_integrations_calendar_agenda.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/integrations/browser_integrations_calendar_agenda.js)
- [browser_integrations_gmail.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/integrations/browser_integrations_gmail.js)
- [browser_integrations_google_calendar.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/integrations/browser_integrations_google_calendar.js)
- [browser_integrations_panel.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/integrations/browser_integrations_panel.js)

<a id="area-kbs"></a>
## Keyboard shortcuts

- [browser_about_keyboard.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/kbs/browser_about_keyboard.js)
- [browser_blocked_shortcuts.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/kbs/browser_blocked_shortcuts.js)
- [browser_legacy_migration.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/kbs/browser_legacy_migration.js)
- [browser_zen_keys.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/kbs/browser_zen_keys.js)

<a id="area-library"></a>
## Library

- [browser_library_closed_tab_icon.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/library/browser_library_closed_tab_icon.js)
- [browser_library_customize_tabs.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/library/browser_library_customize_tabs.js)
- [browser_library_download_badge_windows.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/library/browser_library_download_badge_windows.js)
- [browser_library_download_click.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/library/browser_library_download_click.js)
- [browser_library_download_speed.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/library/browser_library_download_speed.js)
- [browser_library_folder_first_expand.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/library/browser_library_folder_first_expand.js)
- [browser_library_rapid_toggle.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/library/browser_library_rapid_toggle.js)
- [browser_library_space_routing.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/library/browser_library_space_routing.js)
- [browser_library_spaces_refresh.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/library/browser_library_spaces_refresh.js)
- [browser_library_toggle_sidebar_width.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/library/browser_library_toggle_sidebar_width.js)

<a id="area-little_window"></a>
## Little Zen

- [browser_little_window_chrome.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/little_window/browser_little_window_chrome.js)
- [browser_little_window_container.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/little_window/browser_little_window_container.js)
- [browser_little_window_external_links.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/little_window/browser_little_window_external_links.js)
- [browser_little_window_new_tabs.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/little_window/browser_little_window_new_tabs.js)
- [browser_little_window_open_in_space.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/little_window/browser_little_window_open_in_space.js)
- [browser_little_window_session.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/little_window/browser_little_window_session.js)
- [browser_little_window_sidebar.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/little_window/browser_little_window_sidebar.js)
- [browser_little_window_toolbar.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/little_window/browser_little_window_toolbar.js)
- [browser_little_window_urlbar_only.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/little_window/browser_little_window_urlbar_only.js)

<a id="area-live-folders"></a>
## Live Folders

- [browser_github_live_folder.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/live-folders/browser_github_live_folder.js)
- [browser_live_folder.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/live-folders/browser_live_folder.js)
- [browser_rss_live_folder.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/live-folders/browser_rss_live_folder.js)

<a id="area-media"></a>
## Media

- [browser_media_metadata.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/media/browser_media_metadata.js)
- [browser_media_mute.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/media/browser_media_mute.js)
- [browser_media_next_track.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/media/browser_media_next_track.js)
- [browser_media_sharing_two_tabs.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/media/browser_media_sharing_two_tabs.js)
- [browser_media_shows_on_tab_switch.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/media/browser_media_shows_on_tab_switch.js)
- [browser_media_stack.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/media/browser_media_stack.js)

<a id="area-migration"></a>
## Migration

- [browser_arc_sidebar.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/migration/browser_arc_sidebar.js)
- [browser_bookmark_folders.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/migration/browser_bookmark_folders.js)
- [browser_wizard_key.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/migration/browser_wizard_key.js)

<a id="area-performance"></a>
## Performance

- [browser_appmenu.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_appmenu.js)
- [browser_hidden_browser_vsync.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_hidden_browser_vsync.js)
- [browser_hiddenwindow_existence.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_hiddenwindow_existence.js)
- [browser_opaque_region.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_opaque_region.js)
- [browser_panel_vsync.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_panel_vsync.js)
- [browser_preferences_usage.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_preferences_usage.js)
- [browser_startup.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_startup.js)
- [browser_startup_content.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_startup_content.js)
- [browser_startup_content_mainthreadio.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_startup_content_mainthreadio.js)
- [browser_startup_content_subframe.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_startup_content_subframe.js)
- [browser_startup_flicker.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_startup_flicker.js)
- [browser_startup_images.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_startup_images.js)
- [browser_startup_mainthreadio.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_startup_mainthreadio.js)
- [browser_startup_syncIPC.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_startup_syncIPC.js)
- [browser_tabclose.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_tabclose.js)
- [browser_tabopen.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_tabopen.js)
- [browser_tabswitch.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_tabswitch.js)
- [browser_toolbariconcolor_restyles.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_toolbariconcolor_restyles.js)
- [browser_urlbar_search.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_urlbar_search.js)
- [browser_vsync_accessibility.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_vsync_accessibility.js)
- [browser_window_resize.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_window_resize.js)
- [browser_windowclose.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_windowclose.js)
- [browser_windowopen.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/performance/browser_windowopen.js)

<a id="area-pinned"></a>
## Pinned tabs

- [browser_issue_8726.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_issue_8726.js)
- [browser_pinned_changed.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_pinned_changed.js)
- [browser_pinned_close.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_pinned_close.js)
- [browser_pinned_created.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_pinned_created.js)
- [browser_pinned_edit_url.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_pinned_edit_url.js)
- [browser_pinned_nounload_reset.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_pinned_nounload_reset.js)
- [browser_pinned_reset_button.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_pinned_reset_button.js)
- [browser_pinned_reset_noswitch.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_pinned_reset_noswitch.js)
- [browser_pinned_switch.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_pinned_switch.js)
- [browser_pinned_to_essential.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_pinned_to_essential.js)
- [browser_pinned_unload_changed.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_pinned_unload_changed.js)
- [browser_pinned_unload_noreset.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/pinned/browser_pinned_unload_noreset.js)

<a id="area-popover"></a>
## Popover

- [browser_popover_height_constraint.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/popover/browser_popover_height_constraint.js)

<a id="area-security"></a>
## Security

- [browser_remote_settings_env_version.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/security/browser_remote_settings_env_version.js)

<a id="area-settings"></a>
## Settings

- [browser_settings_containers.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/settings/browser_settings_containers.js)
- [browser_settings_controls.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/settings/browser_settings_controls.js)
- [browser_settings_general.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/settings/browser_settings_general.js)
- [browser_settings_language.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/settings/browser_settings_language.js)
- [browser_settings_links.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/settings/browser_settings_links.js)
- [browser_settings_search.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/settings/browser_settings_search.js)
- [browser_settings_shortcuts.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/settings/browser_settings_shortcuts.js)
- [browser_settings_window.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/settings/browser_settings_window.js)

<a id="area-share"></a>
## Share

- [browser_share_boost_document.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/share/browser_share_boost_document.js)
- [browser_share_boost_receive.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/share/browser_share_boost_receive.js)
- [browser_share_client.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/share/browser_share_client.js)
- [browser_share_import.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/share/browser_share_import.js)
- [browser_share_scheme_guard.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/share/browser_share_scheme_guard.js)
- [browser_share_serialize.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/share/browser_share_serialize.js)
- [browser_share_split_link.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/share/browser_share_split_link.js)
- [browser_share_url_parsing.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/share/browser_share_url_parsing.js)

<a id="area-site_control"></a>
## Site control

- [browser_site_control_header_buttons.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/site_control/browser_site_control_header_buttons.js)
- [browser_site_control_manage_addons.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/site_control/browser_site_control_manage_addons.js)
- [browser_site_control_shows_installed_addons.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/site_control/browser_site_control_shows_installed_addons.js)
- [browser_site_data_panel_opens.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/site_control/browser_site_data_panel_opens.js)
- [browser_site_data_permission_toggle.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/site_control/browser_site_data_permission_toggle.js)
- [browser_site_data_security_scheme.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/site_control/browser_site_data_security_scheme.js)

<a id="area-space_routing"></a>
## Space routing

- [browser_space_routing_container.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/space_routing/browser_space_routing_container.js)
- [browser_space_routing_crud.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/space_routing/browser_space_routing_crud.js)
- [browser_space_routing_external_window.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/space_routing/browser_space_routing_external_window.js)
- [browser_space_routing_fuzz.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/space_routing/browser_space_routing_fuzz.js)
- [browser_space_routing_lifecycle.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/space_routing/browser_space_routing_lifecycle.js)
- [browser_space_routing_on_add_tab.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/space_routing/browser_space_routing_on_add_tab.js)
- [browser_space_routing_redirect_navigation.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/space_routing/browser_space_routing_redirect_navigation.js)
- [browser_space_routing_route_matching.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/space_routing/browser_space_routing_route_matching.js)
- [browser_space_routing_route_uri.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/space_routing/browser_space_routing_route_uri.js)

<a id="area-spaces"></a>
## Spaces

- [browser_basic_workspaces.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_basic_workspaces.js)
- [browser_bookmark_workspace_storage.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_bookmark_workspace_storage.js)
- [browser_change_to_empty.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_change_to_empty.js)
- [browser_close_all_unpinned_tabs_warning.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_close_all_unpinned_tabs_warning.js)
- [browser_default_containers.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_default_containers.js)
- [browser_double_click_newtab.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_double_click_newtab.js)
- [browser_issue_10455.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_issue_10455.js)
- [browser_issue_12112.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_issue_12112.js)
- [browser_issue_14948.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_issue_14948.js)
- [browser_issue_14948_startup_tab.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_issue_14948_startup_tab.js)
- [browser_issue_15557.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_issue_15557.js)
- [browser_issue_15725.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_issue_15725.js)
- [browser_issue_16573.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_issue_16573.js)
- [browser_issue_8699.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_issue_8699.js)
- [browser_issue_9900.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_issue_9900.js)
- [browser_newtab_paste_and_search.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_newtab_paste_and_search.js)
- [browser_overflow_scrollbox.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_overflow_scrollbox.js)
- [browser_private_mode.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_private_mode.js)
- [browser_private_mode_startup.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_private_mode_startup.js)
- [browser_select_tab_switches_space.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_select_tab_switches_space.js)
- [browser_space_lock.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_space_lock.js)
- [browser_theme_algorithm.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_theme_algorithm.js)
- [browser_unload_all_other_spaces.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_unload_all_other_spaces.js)
- [browser_workspace_bookmarks.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_workspace_bookmarks.js)
- [browser_zen_workspace_cmdline.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/spaces/browser_zen_workspace_cmdline.js)

<a id="area-split_view"></a>
## Split View

- [browser_basic_split_view.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/split_view/browser_basic_split_view.js)
- [browser_issue_16182.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/split_view/browser_issue_16182.js)
- [browser_split_browser_duplication.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/split_view/browser_split_browser_duplication.js)
- [browser_split_groups.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/split_view/browser_split_groups.js)
- [browser_split_inset_checks.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/split_view/browser_split_inset_checks.js)
- [browser_split_view_empty.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/split_view/browser_split_view_empty.js)
- [browser_split_view_with_folders.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/split_view/browser_split_view_with_folders.js)
- [browser_split_view_with_glance.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/split_view/browser_split_view_with_glance.js)

<a id="area-tabs"></a>
## Tabs

- [browser_copy_selected_urls.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/tabs/browser_copy_selected_urls.js)
- [browser_drag_drop_vertical.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/tabs/browser_drag_drop_vertical.js)
- [browser_essential_unread_dot.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/tabs/browser_essential_unread_dot.js)
- [browser_issue_14534.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/tabs/browser_issue_14534.js)
- [browser_scroll_to_selected_tab.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/tabs/browser_scroll_to_selected_tab.js)
- [browser_tabs_close_recently.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/tabs/browser_tabs_close_recently.js)
- [browser_tabs_cycle_by_attribute.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/tabs/browser_tabs_cycle_by_attribute.js)
- [browser_tabs_empty_checks.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/tabs/browser_tabs_empty_checks.js)
- [browser_tabs_fetch_checks.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/tabs/browser_tabs_fetch_checks.js)

<a id="area-ub-actions"></a>
## URL bar actions

- [browser_ub_actions_search.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/ub-actions/browser_ub_actions_search.js)
- [browser_workspace_restrict_search.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/ub-actions/browser_workspace_restrict_search.js)

<a id="area-welcome"></a>
## Welcome

- [browser_welcome.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/welcome/browser_welcome.js)

<a id="area-window_drag"></a>
## Window dragging

- [browser_window_drag_basic.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/window_drag/browser_window_drag_basic.js)

<a id="area-window_sync"></a>
## Window sync

- [browser_collect_tab_state.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/window_sync/browser_collect_tab_state.js)
- [browser_issue_12140.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/window_sync/browser_issue_12140.js)
- [browser_issue_8309.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/window_sync/browser_issue_8309.js)
- [browser_move_unloaded_tabs.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/window_sync/browser_move_unloaded_tabs.js)
- [browser_sync_folder_space.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/window_sync/browser_sync_folder_space.js)
- [browser_sync_tab_label.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/window_sync/browser_sync_tab_label.js)
- [browser_sync_tab_open.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/window_sync/browser_sync_tab_open.js)
- [browser_window_tab_tracker_cleanup.js](https://github.com/zen-browser/desktop/blob/a9b6d24f890de22ec0ea6b547d278431a2c02ed1/src/zen/tests/window_sync/browser_window_tab_tracker_cleanup.js)
