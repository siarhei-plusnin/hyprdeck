# AGENTS.md

## Commands
- Configure/build exactly as HyprPM does: `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release` then `cmake --build build`.
- For a focused compile check after source edits, use `cmake --build build` when `build/` already exists.
- After a successful build, reload the plugin with `hyprctl plugin unload "$XDG_CONFIG_HOME/hypr/plugins/hyprdeck.so"` then `hyprctl plugin load "$XDG_CONFIG_HOME/hypr/plugins/hyprdeck.so"`.
- `.clangd` expects `build/compile_commands.json`; re-run the CMake configure command if compile commands or Hyprland include paths go stale.
- No test target, CI, or test files were found; the CMake build is the available verification step.

## Project Shape
- This is a Hyprland C++ plugin named `hyprdeck`; HyprPM expects the artifact at `build/hyprdeck.so`.
- Treat `build/` as generated output except for reading `compile_commands.json`; source of truth is `CMakeLists.txt`, `hyprpm.toml`, and `src/`.
- Plugin entrypoints are in `src/main.cpp`: `PLUGIN_API_VERSION`, `PLUGIN_INIT`, and `PLUGIN_EXIT`.
- `PLUGIN_INIT` registers dispatchers `hyprdeck:toggle`, `hyprdeck:open`, `hyprdeck:close`, and `hyprdeck:focus_special`, Lua functions `hyprdeck.toggle`, `hyprdeck.open`, `hyprdeck.close`, and `hyprdeck.focus_special`, config keys `plugin:hyprdeck:named_special_workspaces`, `plugin:hyprdeck:minimum_numbered_workspaces`, `plugin:hyprdeck:numbered_workspaces_after_last`, `plugin:hyprdeck:default_zoom`, `plugin:hyprdeck:animations`, `plugin:hyprdeck:active_workspace_background`, `plugin:hyprdeck:font_family`, `plugin:hyprdeck:shortcuts_footer`, `plugin:hyprdeck:output_colors`, `plugin:hyprdeck:window_mode_border_color`, and render/input hooks.
- Global runtime state is `hyprdeck::state()` in `src/state.*`; use nested groups (`session`, `interaction`, `layout`, `selection`, `naming`, `filter`, `confirmation`, `shortcuts`, `renderCache`, `hooks`) directly.

## Module Map
- `colors.*` owns named UI color palette helpers; avoid inline `CHyprColor(...)` literals outside this file.
- `config.*` owns typed plugin config access, enum normalization, and cached parsing of named special workspace presets.
- `keyboard.*` owns keyboard modifier and repeat-rate helpers shared by overview, naming, and shortcut search input.
- `overview.*` opens/closes/toggles the overview and manages pointer locking.
- `overview_controller.*` owns overview-mode keyboard command mapping/dispatch using shared shortcut command IDs.
- `overview_interaction.*` owns overview mouse drag/scroll handling and render-stage handling.
- `input.*` owns Hyprland callback entrypoints and modal keyboard routing.
- `layout.*` owns dirty/signature-based card recalculation, camera offsets, row hit-testing (`rowAt`), row camera scrolling/clamping (`scrollRow`/`setRowCamera`), card centering (`centerCard`), and centering helpers.
- `naming.*` owns create/rename prompt state and text input routing; `naming_render.*` draws the prompt.
- `confirmation.*` owns modal confirmation prompts for destructive overview actions.
- `workspace_filter.*` owns overview workspace filter input, matching by window class/title, and filter status rendering.
- `render/ui_helpers.*` owns shared modal chrome helpers (`snappedBox`, `renderComponentBox`, `renderClippedFill`, `labelTexture`).
- `navigation.*` switches workspaces and creates/closes/renames special workspaces; `selection.*` also owns window-drag/drop rules and the `w` window-selection/carry keyboard workflow.
- `selection.*` owns selected-card lookup, mouse/keyboard selection actions, selected workspace window-close actions, and selection-driven camera centering.
- `shortcut_catalog.*` is the single source for shortcut command IDs and keybinding descriptions used by overview/naming/search dispatch, footer, and searchable help.
- `shortcuts.*` owns shortcut menu lifecycle and command-based search input routing; `shortcuts_menu.*` owns filtering/sizing text, and `shortcuts_render.*` draws footer/menu overlays without mutating menu measurements.
- `textinput.*` owns reusable text state, key-to-character mapping, cursor movement, and word/line editing helpers.
- `textinput_repeat.*` owns shared text input key-repeat timers used by modal text inputs.
- `ui.*` owns render-pass primitives and shared text texture rendering/cache behavior.
- `workspaces.*` filters normal numeric workspaces and visible global special workspaces, owns the runtime special order, and supports row reordering.
- `rendering.*` draws workspace previews and labels; it builds per-render window/layer snapshots before drawing cards, and prompt drawing is delegated to `naming.*`. The overview cursor is delegated to Hyprland's pointer manager: hardware cursors are used when available, otherwise `renderSoftwareCursorsFor()` draws the fallback at `RENDER_LAST_MOMENT`.

## Behavior Gotchas
- When adding, removing, renaming, or changing defaults/accepted values for plugin config options, update `README.md` in the same change.
- Named special workspace config is read from the Hyprland config string; current behavior trims whitespace, strips a leading `special:`, and de-duplicates names.
- `plugin:hyprdeck:active_workspace_background = false` draws an empty-workspace backdrop by rendering the monitor background layer surfaces, so wallpaper remains visible without active workspace windows.
- Layer-shell `overlay` surfaces and `top` surfaces that request exclusive keyboard input are drawn above the overview; other top/bottom layer surfaces (bars, docks) stay inside the workspace previews. In code, `overlay` (e.g. `COverlayPolicy`, `overlayLayers`) means any layer drawn above the overview, not specifically the wlr-layer-shell `overlay` layer.
- The normal row only shows positive numeric workspaces; the global special row shows special workspaces that are active or have windows. Its custom order lasts until plugin unload.
- Layout recalculation is cached by a signature of monitor geometry, visible workspace lists, zoom/camera, and selection state; call `invalidateLayout()` after direct mutations to those inputs.
- Rendering happens on `RENDER_LAST_MOMENT` for the overview monitor; state/layout changes generally need `g_pHyprRenderer->damageMonitor(monitor)`.
- Window drag/drop: `moveWindowUnitToWorkspace` and `moveFloatingWindowBy` handle moves. Pinned windows are only valid on their source card. `CWorkspacePreviewRenderer::buildDropLayout` is the single source for unit/default drop slots and ghost boxes; mouse dragging, keyboard carry slots, drop-anchor lookup, and drop guide rendering all consume it. Scrolling workspaces expose only the whole-workspace default slot and use Hyprland's native `moveToWorkspace` path.
- Window drag edge-scroll: `COverviewPointerController::updateDragScrollFrame()` runs from `COverviewController`'s render-stage hook (frame-paced, dt-scaled) while a window is dragged; pointer inside the left/right edge band (`DRAG_SCROLL_*` constants) pans the row under the pointer via the layout controller and recomputes the drop target each frame.
- Selection/reveal: use `CSelectionController::centerSelectedCard()`, `syncToActiveWorkspace()`, and `applySpecialNavigationResult()` instead of duplicating invalidate/recalc/`cardIndexByID`/center/animation sequences. Source monitor, card model, and pinned-window checks come from `CWorkspacePreviewRenderer::sourceMonitorForCard` / `buildCardModelFor` and `CHyprlandFacade::windowIsPinned`.
- Keyboard carry: pressing `n` in `WINDOW` or `CARRY` mode calls `moveWindowToNewSpecialTarget()`, which sets `SSelectionState::newSpecialTarget`, enters carry from window selection, and appends the reserved `WORKSPACE_NEW_SPECIAL` placeholder to the special row unless a workspace filter is applied. `SLayoutSignature::showNewSpecial` makes that target part of layout recalculation; it is not shown automatically just because carry mode is active. Confirming creates the real workspace and drops the window; cancelling clears `newSpecialTarget`, so no workspace is created before confirmation. In carry mode `Esc` cancels carry back to window selection, while `w` cancels carry and leaves window selection.
- Preview refresh is frame-budgeted from monitor refresh rate (`previewRefreshFramesRemaining` / `previewRefreshSettledFrames`) inside the shared render stage; do not add wall-clock refresh timers.

## Style
- CMake builds as C++26 and depends on `pkg-config` resolving `hyprland`.
- `.clang-format` is LLVM-derived but preserves include order, uses 4-space indentation, pointer-left alignment, and a 180-column limit; do not sort includes.
- New UI components must use square corners, opaque backgrounds, and neutral/dark component backgrounds; do not introduce rounded borders, blue backgrounds, or semi-transparent component backgrounds.
