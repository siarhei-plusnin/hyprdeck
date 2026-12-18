# hyprdeck

`hyprdeck` is a purely vibeslopped Hyprland workspace overview plugin.

> [!WARNING]
> VIBESLOP ahead

## Lua Configuration

```lua
if hl.plugin.hyprdeck then
    hl.config({
        plugin = {
            hyprdeck = {
                named_special_workspaces = "scratch, music",
                minimum_numbered_workspaces = 3,
                numbered_workspaces_after_last = 1,
                active_workspace_background = false,
                default_zoom = 0.48,
                animations = true,
                font_family = "JetBrainsMono Nerd Font",
                shortcuts_footer = "hint",
                output_colors = "DP-1:#73a7ff, HDMI-A-1:#f08c46",
                window_mode_border_color = "#ff5fa2",
            },
        },
    })

    hl.bind("SUPER + TAB", hl.plugin.hyprdeck.toggle)
    hl.bind("SUPER + SHIFT + TAB", hl.plugin.hyprdeck.close)
end
```

In addition to `hl.plugin.hyprdeck.toggle`, the overview exposes `hl.plugin.hyprdeck.open` and `hl.plugin.hyprdeck.close`. The same actions are available as the `hyprdeck:toggle`, `hyprdeck:open`, and `hyprdeck:close` dispatchers.

`shortcuts_footer` accepts `full`, `hint`, or `none`.

`minimum_numbered_workspaces` and `numbered_workspaces_after_last` accept values from `0` through `100`. The final numbered card is the greater of the configured minimum and the highest existing numbered workspace plus the configured trailing count.

Set `animations = false` to disable hyprdeck's overview animations while keeping Hyprland's global animation config unchanged.

`output_colors` accepts comma-separated `OUTPUT:#RRGGBB` mappings. Outputs without a configured color receive a deterministic rainbow color based on their name.

`window_mode_border_color` accepts a `#RRGGBB` color for the inner window selection frame and the window placement preview border; it defaults to `#ff5fa2`. A dark outer frame separates the selection frame from workspace borders.

Layer-shell `overlay` surfaces and `top` surfaces that request exclusive keyboard input are drawn above the overview while it is open. Other `top` and `bottom` layer surfaces, such as bars and docks, are not drawn above the overview; they remain part of the workspace previews.

## Multiple Outputs

hyprdeck renders one overview at a time. Opening it from another focused output immediately moves the overview there. The output where it opens hosts the UI; the output boxes at the top-left always show their assigned colors, and the selected box controls the destination for workspace actions. Use `Tab` and `Shift+Tab` to cycle through outputs in Hyprland order.

The normal row shows one global, contiguous workspace list, including numeric gaps and a configurable numbered horizon. Active workspace borders use their owner output's color. A foreign workspace also shows its output name and keeps a live, aspect-preserving preview of that output.

Existing name-based normal workspaces appear alphabetically at the left of the normal row. A thin divider separates them from numeric workspaces when both groups are visible. Renamed numeric workspaces display both their ID and custom name.

`h`/`l` and the arrow keys focus foreign normal workspaces without switching to them. `Enter`/`f` moves the focused workspace to the selected output, activates it, and closes hyprdeck; `Space` or a click moves and activates it while keeping hyprdeck open. A numeric shortcut focuses a foreign workspace on the first press and moves it when that workspace is already focused. Existing active or non-empty special workspaces are visible across all outputs and move to the selected output when activated.

On the special row, `Ctrl+h`/`Ctrl+Left` and `Ctrl+l`/`Ctrl+Right` move the selected workspace within hyprdeck's runtime order. Add `Shift` to move it directly to the leftmost or rightmost position. The order survives closing and reopening the overview but resets when the plugin is reloaded or Hyprland exits. Reordering is disabled while a workspace filter is active.

Press `r` on the special row to rename a workspace in place, preserving its window order, split ratios, floating positions, groups, and focus. The new `special:<name>` address is used by Hyprland bindings; rules matching the new name still apply.

Lua bindings can call `hl.plugin.hyprdeck.focus_special("l")` or `hl.plugin.hyprdeck.focus_special("r")` to focus the adjacent visible special workspace in the same runtime order. The function returns whether a workspace was focused.

The same action is registered as the `hyprdeck:focus_special` dispatcher with an `l`/`left` or `r`/`right` argument. With Hyprland's Lua config provider, invoke it from a shell through `hyprctl eval 'hl.plugin.hyprdeck.focus_special("l")'`; direct `hyprctl dispatch NAME ARG` lookup is only available through the legacy config provider.

## Window Dragging

Drag a window preview to another workspace card to move it there, including special cards and empty numeric cards (which are created on drop). Moving a window inserts it into Hyprland's tiled layout at the chosen position while keeping the workspace's existing windows in place. Scrolling workspaces are treated as a single drop target and use Hyprland's native move action. Dropping a dragged window on empty space outside workspace cards creates a new special workspace and moves the window into it. Pinned windows can be picked up but only dropped back on their source card, where they are repositioned; floating windows can also be repositioned within their own card. Dropping a tiled window on another window in its own card relocates it to that position instead of swapping. A ghost thumbnail follows the pointer and valid drop targets are highlighted. While a window preview is dragged, holding the pointer near the left or right edge of the overview pans the row under it (the normal row or the special row) so off-screen workspaces can be reached without releasing; drop targets update as the row moves. Plain left-drag on empty row/card background, middle-drag, and scrolling still pan the row.

Press `w` to select windows inside the focused card; use `h/j/k/l` or the arrow keys to move the highlight across windows and workspace cards. Press `q` to close the selected window after confirmation; window selection stays active and moves to another window on the card when one remains. Press `Enter` or `Space` to pick up the selected window, then use `h/j/k/l` or the arrow keys to move the highlighted drop position within the current workspace or across to another workspace card, including its own workspace and empty workspace cards, and press `Enter` or `Space` again to drop it there. In window selection or while carrying, press `n` to move to the `new special` placeholder card at the right end of the special row; from window selection this also picks up the highlighted window. Press `Enter` or `Space` there to create the new special workspace and drop the carried window into it. Pressing `Esc` cancels without creating a workspace. Pinned windows cannot target the placeholder. While carrying, `Esc` cancels the carry and returns to window selection, while `w` cancels both the carry and window selection. After a successful drop, window selection stays active on the dropped window. Selecting or dropping onto another native normal workspace activates that workspace.

## Animation Leaves

hyprdeck reads Hyprland animation leaves directly for enabled state and interpolation timing/curve. Animation `style` values are ignored.

| hyprdeck animation | Hyprland leaf |
| --- | --- |
| Overview open opacity | `layersIn` |
| Overview close opacity | `layersOut` |
| Normal workspace row centering | `workspacesIn` |
| Special workspace row centering | `specialWorkspaceIn` |
| New special card opacity | `specialWorkspaceIn` |
| Closing special card opacity | `specialWorkspaceOut` |
| Zoom changes | `workspacesIn` |

Comma-separated workspace names are trimmed, de-duplicated, and may include or omit a leading `special:` prefix.
