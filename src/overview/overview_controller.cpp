#include "overview_controller.hpp"

#include "constants.hpp"
#include "keyboard.hpp"
#include "layout.hpp"
#include "naming.hpp"
#include "navigation.hpp"
#include "overview.hpp"
#include "plugin.hpp"
#include "selection.hpp"
#include "shortcut_catalog.hpp"
#include "runtime_types.hpp"
#include "workspace_filter.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <linux/input-event-codes.h>
#include <wayland-server-protocol.h>

namespace hyprdeck {
    namespace {

        bool zoomInKey(const uint32_t keycode) {
            return keycode == KEY_EQUAL || keycode == KEY_KPPLUS;
        }

        bool zoomOutKey(const uint32_t keycode) {
            return keycode == KEY_MINUS || keycode == KEY_KPMINUS;
        }

        bool isLeftKey(const uint32_t keycode) {
            return keycode == KEY_H || keycode == KEY_LEFT;
        }

        bool isRightKey(const uint32_t keycode) {
            return keycode == KEY_L || keycode == KEY_RIGHT;
        }

        bool isUpKey(const uint32_t keycode) {
            return keycode == KEY_K || keycode == KEY_UP;
        }

        bool isDownKey(const uint32_t keycode) {
            return keycode == KEY_J || keycode == KEY_DOWN;
        }

        WORKSPACEID normalWorkspaceKey(const uint32_t keycode) {
            switch (keycode) {
                case KEY_1:
                case KEY_KP1: return 1;
                case KEY_2:
                case KEY_KP2: return 2;
                case KEY_3:
                case KEY_KP3: return 3;
                case KEY_4:
                case KEY_KP4: return 4;
                case KEY_5:
                case KEY_KP5: return 5;
                case KEY_6:
                case KEY_KP6: return 6;
                case KEY_7:
                case KEY_KP7: return 7;
                case KEY_8:
                case KEY_KP8: return 8;
                case KEY_9:
                case KEY_KP9: return 9;
                case KEY_0:
                case KEY_KP0: return 10;
                default: return WORKSPACE_INVALID;
            }
        }

        void setPresetZoom(const int direction, const PHLMONITOR& monitor) {
            auto& overview = activePlugin()->overview();
            activePlugin()->layout().recalculateCards(monitor);
            const double stepZoom = activePlugin()->animations().zoomTarget(overview.zoom());

            double       target = ZOOM_PRESETS[0];
            if (direction > 0) {
                target = ZOOM_PRESETS[std::size(ZOOM_PRESETS) - 1];
                for (const double preset : ZOOM_PRESETS) {
                    if (preset > stepZoom + 0.001) {
                        target = preset;
                        break;
                    }
                }
            } else {
                for (int i = static_cast<int>(std::size(ZOOM_PRESETS)) - 1; i >= 0; --i) {
                    if (ZOOM_PRESETS[i] < stepZoom - 0.001) {
                        target = ZOOM_PRESETS[i];
                        break;
                    }
                }
            }

            if ((direction > 0 && target <= stepZoom + 0.001) || (direction <= 0 && target >= stepZoom - 0.001))
                return;

            activePlugin()->layout().adjustZoom(target / std::max(0.001, overview.zoom()), monitor);
        }

        EShortcutCommand commandForKey(const IKeyboard::SKeyEvent event, const SKeyboardModifiers& modifiers) {
            if (event.keycode == KEY_ESC)
                return EShortcutCommand::CLOSE_OVERLAY;
            if (event.keycode == KEY_TAB && !modifiers.ctrl && !modifiers.alt)
                return EShortcutCommand::CYCLE_MONITOR;
            if (modifiers.ctrl && (zoomInKey(event.keycode) || zoomOutKey(event.keycode)))
                return EShortcutCommand::ZOOM_PRESET;
            if (modifiers.ctrl && event.keycode == KEY_F)
                return EShortcutCommand::OPEN_WORKSPACE_FILTER;
            if ((event.keycode == KEY_DELETE || (modifiers.ctrl && event.keycode == KEY_C)) && activePlugin()->workspaceFilter().applied())
                return EShortcutCommand::CLEAR_WORKSPACE_FILTER;
            if (normalWorkspaceKey(event.keycode) != WORKSPACE_INVALID)
                return EShortcutCommand::SWITCH_NORMAL_WORKSPACE;
            if (modifiers.ctrl && !modifiers.alt && activePlugin()->selection().selectedRow() == ESelectedRow::SPECIAL && !activePlugin()->workspaceFilter().applied() &&
                (isLeftKey(event.keycode) || isRightKey(event.keycode)))
                return EShortcutCommand::MOVE_SPECIAL_WORKSPACE;
            if (isLeftKey(event.keycode) || isRightKey(event.keycode))
                return modifiers.shift ? EShortcutCommand::JUMP_SELECTION : EShortcutCommand::MOVE_SELECTION;
            if (isDownKey(event.keycode))
                return EShortcutCommand::SELECT_SPECIAL_ROW;
            if (isUpKey(event.keycode))
                return EShortcutCommand::SELECT_NORMAL_ROW;
            if (event.keycode == KEY_SPACE)
                return EShortcutCommand::TOGGLE_SELECTION;
            if (event.keycode == KEY_ENTER || event.keycode == KEY_KPENTER || event.keycode == KEY_F)
                return EShortcutCommand::OPEN_SELECTION;
            if (event.keycode == KEY_Q) {
                if (activePlugin()->selection().selectedRow() == ESelectedRow::NORMAL)
                    return EShortcutCommand::CLOSE_NORMAL_WORKSPACE_WINDOWS;

                return EShortcutCommand::CLOSE_SPECIAL_WORKSPACE_WINDOWS;
            }
            if (activePlugin()->workspaceFilter().applied() && (event.keycode == KEY_A || event.keycode == KEY_N))
                return EShortcutCommand::NONE;
            if (event.keycode == KEY_A)
                return EShortcutCommand::CREATE_SIMPLE_SPECIAL;
            if (event.keycode == KEY_N)
                return EShortcutCommand::CREATE_NAMED_SPECIAL;
            if (event.keycode == KEY_R)
                return EShortcutCommand::RENAME_SPECIAL;
            if (event.keycode == KEY_W)
                return EShortcutCommand::ENTER_WINDOW_MODE;

            return EShortcutCommand::NONE;
        }

        int directionForKey(const uint32_t keycode) {
            if (isLeftKey(keycode) || isUpKey(keycode) || keycode == KEY_MINUS || keycode == KEY_KPMINUS)
                return -1;

            return 1;
        }

        bool handleWindowSelectionKey(const IKeyboard::SKeyEvent event, const PHLMONITOR& monitor) {
            if (event.keycode == KEY_ESC || event.keycode == KEY_W) {
                activePlugin()->selection().leaveWindowMode();
                return true;
            }
            if (event.keycode == KEY_Q) {
                activePlugin()->selection().closeSelectedWindow(monitor);
                return true;
            }
            if (event.keycode == KEY_ENTER || event.keycode == KEY_KPENTER || event.keycode == KEY_SPACE) {
                activePlugin()->selection().pickUpSelectedWindow(monitor);
                return true;
            }
            if (event.keycode == KEY_N) {
                activePlugin()->selection().moveWindowToNewSpecialTarget(monitor);
                return true;
            }
            if (isLeftKey(event.keycode))
                activePlugin()->selection().moveWindowSelection(-1, 0, monitor);
            else if (isRightKey(event.keycode))
                activePlugin()->selection().moveWindowSelection(1, 0, monitor);
            else if (isUpKey(event.keycode))
                activePlugin()->selection().moveWindowSelection(0, -1, monitor);
            else if (isDownKey(event.keycode))
                activePlugin()->selection().moveWindowSelection(0, 1, monitor);
            return true;
        }

        bool handleCarryKey(const IKeyboard::SKeyEvent event, const SKeyboardModifiers& modifiers, const PHLMONITOR& monitor) {
            if (event.keycode == KEY_ESC) {
                activePlugin()->selection().cancelWindowCarry(monitor);
                return true;
            }
            if (event.keycode == KEY_W) {
                activePlugin()->selection().cancelWindowCarry(monitor);
                activePlugin()->selection().leaveWindowMode();
                return true;
            }
            if (event.keycode == KEY_ENTER || event.keycode == KEY_KPENTER || event.keycode == KEY_SPACE) {
                activePlugin()->selection().dropCarriedWindow(monitor);
                return true;
            }
            if (event.keycode == KEY_N) {
                activePlugin()->selection().moveWindowToNewSpecialTarget(monitor);
                return true;
            }
            if (event.keycode == KEY_TAB && !modifiers.ctrl && !modifiers.alt) {
                activePlugin()->overview().cycleMonitor(modifiers.shift ? -1 : 1);
                return true;
            }
            if (isLeftKey(event.keycode)) {
                activePlugin()->selection().moveWindowCarrySelection(-1, 0, monitor);
                return true;
            }
            if (isRightKey(event.keycode)) {
                activePlugin()->selection().moveWindowCarrySelection(1, 0, monitor);
                return true;
            }
            if (isUpKey(event.keycode)) {
                activePlugin()->selection().moveWindowCarrySelection(0, -1, monitor);
                return true;
            }
            if (isDownKey(event.keycode)) {
                activePlugin()->selection().moveWindowCarrySelection(0, 1, monitor);
                return true;
            }
            return true;
        }

    } // namespace

    bool COverviewKeyboardController::handleKey(const IKeyboard::SKeyEvent event, const PHLMONITOR& monitor) {
        if (event.state != WL_KEYBOARD_KEY_STATE_PRESSED)
            return false;

        const auto modifiers = activePlugin()->hyprland().keyboardModifiers();

        if (modifiers.super) {
            return false;
        }

        const auto windowMode = activePlugin()->selection().windowMode();
        if (windowMode == EWindowKeyboardMode::WINDOW)
            return handleWindowSelectionKey(event, monitor);
        if (windowMode == EWindowKeyboardMode::CARRY)
            return handleCarryKey(event, modifiers, monitor);

        const auto command = commandForKey(event, modifiers);
        switch (command) {
            case EShortcutCommand::CLOSE_OVERLAY: activePlugin()->overview().close(); break;
            case EShortcutCommand::CYCLE_MONITOR: activePlugin()->overview().cycleMonitor(modifiers.shift ? -1 : 1); break;

            case EShortcutCommand::ZOOM_PRESET: setPresetZoom(directionForKey(event.keycode), monitor); break;

            case EShortcutCommand::OPEN_WORKSPACE_FILTER: activePlugin()->workspaceFilter().openPrompt(monitor); break;
            case EShortcutCommand::CLEAR_WORKSPACE_FILTER: activePlugin()->workspaceFilter().clear(monitor); break;

            case EShortcutCommand::SWITCH_NORMAL_WORKSPACE: activePlugin()->selection().switchNormalWorkspaceByID(normalWorkspaceKey(event.keycode), monitor); break;

            case EShortcutCommand::MOVE_SELECTION: activePlugin()->selection().moveSelection(directionForKey(event.keycode), monitor); break;
            case EShortcutCommand::MOVE_SPECIAL_WORKSPACE:
                activePlugin()->selection().moveSelectedSpecialWorkspace(directionForKey(event.keycode), modifiers.shift, monitor);
                break;
            case EShortcutCommand::JUMP_SELECTION: activePlugin()->selection().jumpSelection(directionForKey(event.keycode), monitor); break;
            case EShortcutCommand::TOGGLE_SELECTION: activePlugin()->selection().toggleSelection(monitor); break;
            case EShortcutCommand::OPEN_SELECTION: activePlugin()->selection().openSelection(monitor); break;

            case EShortcutCommand::CLOSE_NORMAL_WORKSPACE_WINDOWS: activePlugin()->selection().closeSelectedNormalWorkspaceWindows(monitor); break;
            case EShortcutCommand::CLOSE_SPECIAL_WORKSPACE_WINDOWS: activePlugin()->selection().closeSelectedSpecialWorkspaceWindows(monitor); break;

            case EShortcutCommand::CREATE_SIMPLE_SPECIAL:
                if (const auto result = activePlugin()->navigator().createSimpleSpecialWorkspace(monitor);
                    activePlugin()->selection().applySpecialNavigationResult(result, monitor, true))
                    activePlugin()->naming().resetPromptState();
                break;
            case EShortcutCommand::CREATE_NAMED_SPECIAL: activePlugin()->naming().openNamedSpecialPrompt(monitor); break;

            case EShortcutCommand::RENAME_SPECIAL: activePlugin()->naming().openRenameSpecialPrompt(monitor); break;

            case EShortcutCommand::SELECT_SPECIAL_ROW: activePlugin()->selection().selectRow(ESelectedRow::SPECIAL, monitor); break;
            case EShortcutCommand::SELECT_NORMAL_ROW: activePlugin()->selection().selectRow(ESelectedRow::NORMAL, monitor); break;
            case EShortcutCommand::ENTER_WINDOW_MODE: activePlugin()->selection().enterWindowMode(monitor); break;
            default: break;
        }

        return true;
    }

} // namespace hyprdeck
