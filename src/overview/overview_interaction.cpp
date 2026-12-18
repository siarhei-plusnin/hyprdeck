#include "overview_interaction.hpp"

#include "constants.hpp"
#include "layout.hpp"
#include "input.hpp"
#include "monitor_selector.hpp"
#include "overview.hpp"
#include "overlays.hpp"
#include "plugin.hpp"
#include "selection.hpp"
#include "workspace_preview_renderer.hpp"
#include "workspace_filter.hpp"
#include "workspaces.hpp"

#include <output/Monitor.hpp>
#include <render/Renderer.hpp>
#include <workspace/HLWorkspace.hpp>

#include <linux/input-event-codes.h>
#include <wayland-server-protocol.h>
#include <algorithm>
#include <chrono>

namespace hyprdeck {
    namespace {

        void resetDragState(SInteractionState& state) {
            state.dragging                = false;
            state.dragMode                = EDragMode::NONE;
            state.dragRow                 = EDragRow::NONE;
            state.dragStart               = {};
            state.dragStartCameraX        = 0.0;
            state.dragStartSpecialCameraX = 0.0;
            state.windowDrag              = SWindowDragState{};
            state.specialDrag             = SSpecialCardDragState{};
        }

        void beginPan(SInteractionState& state, const Vector2D& pos, const PHLMONITOR& selectedMonitor) {
            state.dragging                = true;
            state.dragMode                = EDragMode::PAN;
            state.dragRow                 = activePlugin()->layout().rowAt(pos);
            state.dragStart               = pos;
            state.dragStartCameraX        = activePlugin()->layout().cameraX();
            state.dragStartSpecialCameraX = activePlugin()->layout().specialCameraX();
            state.windowDrag              = SWindowDragState{};
            state.specialDrag             = SSpecialCardDragState{};
            (void)selectedMonitor;
        }

        SPreviewModel cardModelFor(const SWorkspaceCard& card, const PHLMONITOR& selectedMonitor) {
            return activePlugin()->workspacePreviewRenderer().buildCardModelFor(card, selectedMonitor, activePlugin()->workspaces().cardIsSelected(card));
        }

        void resolveDropPlacement(SWindowDragState& drag, const SWorkspaceCard& card, const Vector2D& renderPos, const PHLMONITOR& selectedMonitor) {
            drag.placement    = {};
            drag.dropGhostBox = {};

            const auto window = drag.window.lock();
            if (!window || drag.pinned || drag.floating)
                return;

            const auto&          renderer   = activePlugin()->workspacePreviewRenderer();
            const auto           model      = renderer.buildCardModelFor(card, selectedMonitor, true);
            const SCardDropLayout dropLayout = renderer.buildDropLayout(model, card.box);
            if (const auto* slot = renderer.nearestUnitDropSlot(dropLayout, renderPos); slot && slot->placement.mode == SWindowDropPlacement::EMode::TILE && slot->placement.swapWindow.lock()) {
                drag.placement    = slot->placement;
                drag.dropGhostBox = slot->ghostBox;
                return;
            }

            drag.placement    = dropLayout.defaultSlot.placement;
            drag.dropGhostBox = dropLayout.defaultSlot.ghostBox;
        }

        bool updateWindowDragTarget(SInteractionState& interaction, const Vector2D& renderPos, const PHLMONITOR& selectedMonitor) {
            auto&      drag   = interaction.windowDrag;
            const auto window = drag.window.lock();
            if (!window)
                return false;

            bool        targetValid    = false;
            WORKSPACEID targetID       = WORKSPACE_INVALID;
            bool        targetSpecial  = false;
            bool        targetSameCard = false;
            if (const auto card = activePlugin()->layout().cardAt(renderPos); card) {
                targetID         = card->id;
                targetSpecial    = card->special;
                targetSameCard   = card->special == drag.sourceCardSpecial && card->id == drag.sourceCardID;
                targetValid      = activePlugin()->selection().canDropWindowOnCard(*card, window, drag.sourceCardID, drag.sourceCardSpecial);
                if (targetValid)
                    resolveDropPlacement(drag, *card, renderPos, selectedMonitor);
            }
            if (!targetValid) {
                drag.placement    = {};
                drag.dropGhostBox = {};
            }
            drag.targetCardID      = targetID;
            drag.targetCardSpecial = targetSpecial;
            drag.targetSameCard    = targetSameCard;
            drag.targetValid       = targetValid;
            return true;
        }

        void updateSpecialCardDragTarget(SInteractionState& interaction, const Vector2D& renderPos) {
            auto&      drag = interaction.specialDrag;
            const auto card = activePlugin()->layout().cardAt(renderPos);
            drag.targetID   = card && card->special && card->id != drag.draggedID ? card->id : WORKSPACE_INVALID;
        }

    } // namespace

    const SWindowDragState& COverviewPointerController::windowDrag() const {
        return m_state.windowDrag;
    }

    const SSpecialCardDragState& COverviewPointerController::specialDrag() const {
        return m_state.specialDrag;
    }

    void COverviewPointerController::handleMouseMove(Vector2D position, Event::SCallbackInfo& info, const PHLMONITOR& monitor) {
        auto& interaction = m_state;
        if (!interaction.dragging && activePlugin()->overlays().pointerOverOverlay(monitor))
            return;

        activePlugin()->hyprland().revealCursorOnMotion(monitor);

        info.cancelled = true;

        const auto renderPos = (position - monitor->m_position) * monitor->m_scale;

        if (!interaction.dragging)
            return;

        if (interaction.dragMode == EDragMode::WINDOW) {
            auto&      drag   = interaction.windowDrag;
            const auto window = drag.window.lock();
            if (!window) {
                m_lastDragScrollFrame = {};
                resetDragState(interaction);
                activePlugin()->overview().damageHost();
                return;
            }

            if (!drag.active) {
                if (drag.pointerStart.distance(renderPos) < CLICK_DRAG_THRESHOLD)
                    return;
                drag.active          = true;
                m_lastDragScrollFrame = {};
            }

            drag.pointerCurrent = renderPos;

            const auto selectedMonitor = activePlugin()->overview().selectedMonitor();
            if (selectedMonitor && !updateWindowDragTarget(interaction, renderPos, selectedMonitor)) {
                m_lastDragScrollFrame = {};
                resetDragState(interaction);
                activePlugin()->overview().damageHost();
                return;
            }

            activePlugin()->overview().damageHost();
            activePlugin()->hyprland().scheduleAnimationFrame(monitor);
            return;
        }

        if (interaction.dragMode == EDragMode::SPECIAL_CARD) {
            auto& drag = interaction.specialDrag;
            if (!drag.active) {
                if (interaction.dragStart.distance(renderPos) < CLICK_DRAG_THRESHOLD)
                    return;
                drag.active = true;
            }

            updateSpecialCardDragTarget(interaction, renderPos);
            activePlugin()->overview().damageHost();
            return;
        }

        if (interaction.dragMode != EDragMode::PAN)
            return;

        if (interaction.dragRow == EDragRow::SPECIAL)
            activePlugin()->layout().setRowCamera(EDragRow::SPECIAL, interaction.dragStartSpecialCameraX - (renderPos.x - interaction.dragStart.x));
        else if (interaction.dragRow == EDragRow::NORMAL)
            activePlugin()->layout().setRowCamera(EDragRow::NORMAL, interaction.dragStartCameraX - (renderPos.x - interaction.dragStart.x));
        else
            return;

        activePlugin()->overview().damageHost();
    }

    void COverviewPointerController::handleMouseButton(IPointer::SButtonEvent event, Event::SCallbackInfo& info, const PHLMONITOR& monitor) {
        auto& interaction = m_state;
        if (!interaction.dragging && activePlugin()->overlays().pointerOverOverlay(monitor))
            return;

        info.cancelled = true;

        if (event.button == BTN_RIGHT) {
            if (event.state == WL_POINTER_BUTTON_STATE_PRESSED)
                activePlugin()->overview().close();
            return;
        }

        const auto pos = activePlugin()->layout().cursorRenderPos(monitor);

        if (event.button == BTN_LEFT && event.state == WL_POINTER_BUTTON_STATE_RELEASED && interaction.pressedMonitorID != MONITOR_INVALID) {
            const auto pressedMonitorID  = interaction.pressedMonitorID;
            interaction.pressedMonitorID = MONITOR_INVALID;
            if (activePlugin()->monitorSelector().monitorAt(pos, monitor) == pressedMonitorID && activePlugin()->inputRouter().activeInputMode() == EInputMode::OVERVIEW)
                activePlugin()->overview().selectMonitor(activePlugin()->hyprland().monitorFromID(pressedMonitorID));
            activePlugin()->overview().damageHost();
            return;
        }

        if (event.button == BTN_LEFT && event.state == WL_POINTER_BUTTON_STATE_PRESSED) {
            interaction.pressedMonitorID = activePlugin()->monitorSelector().monitorAt(pos, monitor);
            if (interaction.pressedMonitorID != MONITOR_INVALID) {
                resetDragState(interaction);
                return;
            }
        }

        const auto selectedMonitor = activePlugin()->overview().selectedMonitor();
        if (!selectedMonitor)
            return;

        activePlugin()->layout().recalculateCards(selectedMonitor);

        if (event.button == BTN_MIDDLE) {
            if (event.state == WL_POINTER_BUTTON_STATE_PRESSED) {
                activePlugin()->animations().cancelCameraAnimations();
                beginPan(interaction, pos, selectedMonitor);
            } else if (event.state == WL_POINTER_BUTTON_STATE_RELEASED && interaction.dragMode == EDragMode::PAN) {
                resetDragState(interaction);
                activePlugin()->overview().damageHost();
            }
            return;
        }

        if (event.button != BTN_LEFT)
            return;

        if (event.state == WL_POINTER_BUTTON_STATE_PRESSED) {
            activePlugin()->animations().cancelCameraAnimations();

            const auto          modifiers = activePlugin()->hyprland().keyboardModifiers();
            const auto          card      = activePlugin()->layout().cardAt(pos);
            SPreviewModel       cardModel;
            const SPreviewUnit* hitUnit = nullptr;
            if (card) {
                cardModel = cardModelFor(*card, selectedMonitor);
                hitUnit   = activePlugin()->workspacePreviewRenderer().hitTestUnit(cardModel, pos);
            }

            if (modifiers.ctrl && card && card->special && !activePlugin()->workspaceFilter().applied()) {
                interaction.dragging   = true;
                interaction.dragMode   = EDragMode::SPECIAL_CARD;
                interaction.dragRow    = EDragRow::NONE;
                interaction.dragStart  = pos;
                interaction.windowDrag = SWindowDragState{};
                interaction.specialDrag = SSpecialCardDragState{
                    .active    = false,
                    .draggedID = card->id,
                    .targetID  = WORKSPACE_INVALID,
                };
                return;
            }

            if (card && hitUnit && hitUnit->window) {
                interaction.dragging   = true;
                interaction.dragMode   = EDragMode::WINDOW;
                interaction.dragRow    = EDragRow::NONE;
                interaction.dragStart  = pos;
                interaction.specialDrag = SSpecialCardDragState{};
                interaction.windowDrag = SWindowDragState{
                    .active            = false,
                    .window            = hitUnit->window,
                    .sourceCardID      = card->id,
                    .sourceCardSpecial = card->special,
                    .sourceCardBox     = card->box,
                    .sourceUnitBox     = hitUnit->box,
                    .pointerStart      = pos,
                    .pointerCurrent    = pos,
                    .pinned            = hitUnit->pinned,
                    .floating          = hitUnit->floating,
                };
                return;
            }

            beginPan(interaction, pos, selectedMonitor);
            return;
        }

        if (event.state != WL_POINTER_BUTTON_STATE_RELEASED || !interaction.dragging)
            return;

        if (interaction.dragMode == EDragMode::WINDOW) {
            auto       drag   = interaction.windowDrag;
            const auto window = drag.window.lock();
            m_lastDragScrollFrame = {};
            if (drag.active && window) {
                interaction.windowDrag.pointerCurrent = pos;
                if (updateWindowDragTarget(interaction, pos, selectedMonitor))
                    activePlugin()->selection().dropWindowAtPosition(interaction.windowDrag, selectedMonitor, pos);
            } else if (!drag.active && drag.pointerStart.distance(pos) < CLICK_DRAG_THRESHOLD) {
                activePlugin()->selection().selectWorkspaceAt(pos, selectedMonitor);
            }
            resetDragState(interaction);
            activePlugin()->overview().damageHost();
            return;
        }

        if (interaction.dragMode == EDragMode::SPECIAL_CARD) {
            const auto drag = interaction.specialDrag;
            if (drag.active) {
                if (const auto card = activePlugin()->layout().cardAt(pos); card && card->special && card->id != drag.draggedID) {
                    const int targetIndex = activePlugin()->workspaces().cardIndexByID(activePlugin()->layout().specialCards(), card->id);
                    if (targetIndex >= 0 && activePlugin()->workspaces().moveSpecialWorkspaceToIndex(drag.draggedID, targetIndex)) {
                        activePlugin()->selection().setSelectedRow(ESelectedRow::SPECIAL);
                        activePlugin()->selection().setSelectedSpecialID(drag.draggedID);
                        activePlugin()->animations().cancelSpecialCameraAnimation();
                        activePlugin()->layout().invalidate();
                        activePlugin()->layout().recalculateCards(selectedMonitor);
                        activePlugin()->selection().centerSelectedCard();
                    }
                }
            } else if (interaction.dragStart.distance(pos) < CLICK_DRAG_THRESHOLD) {
                activePlugin()->selection().selectWorkspaceAt(pos, selectedMonitor);
            }
            resetDragState(interaction);
            activePlugin()->overview().damageHost();
            return;
        }

        if (interaction.dragMode == EDragMode::PAN) {
            if (interaction.dragStart.distance(pos) < CLICK_DRAG_THRESHOLD)
                activePlugin()->selection().selectWorkspaceAt(pos, selectedMonitor);
            resetDragState(interaction);
            activePlugin()->overview().damageHost();
        }
    }

    void COverviewPointerController::handleMouseAxis(IPointer::SAxisEvent event, Event::SCallbackInfo& info, const PHLMONITOR& monitor) {
        if (activePlugin()->overlays().pointerOverOverlay(monitor))
            return;

        info.cancelled = true;

        const auto selectedMonitor = activePlugin()->overview().selectedMonitor();
        if (!selectedMonitor)
            return;

        activePlugin()->layout().recalculateCards(selectedMonitor);

        const auto pos = activePlugin()->layout().cursorRenderPos(monitor);
        const auto row = activePlugin()->layout().rowAt(pos);
        if (row == EDragRow::NONE || !activePlugin()->layout().scrollRow(row, event.delta * ROW_SCROLL_SCALE))
            return;

        activePlugin()->layout().recalculateCards(selectedMonitor);

        if (m_state.dragging && m_state.dragMode == EDragMode::WINDOW && m_state.windowDrag.active) {
            m_state.windowDrag.pointerCurrent = pos;
            if (!updateWindowDragTarget(m_state, pos, selectedMonitor)) {
                m_lastDragScrollFrame = {};
                resetDragState(m_state);
            }
        } else if (m_state.dragging && m_state.dragMode == EDragMode::SPECIAL_CARD && m_state.specialDrag.active) {
            updateSpecialCardDragTarget(m_state, pos);
        }

        activePlugin()->overview().damageHost();
    }

    bool COverviewPointerController::updateDragScrollFrame() {
        auto& interaction = m_state;
        if (!activePlugin()->overview().active() || !interaction.dragging || interaction.dragMode != EDragMode::WINDOW || !interaction.windowDrag.active) {
            m_lastDragScrollFrame = {};
            return false;
        }

        const auto selectedMonitor = activePlugin()->overview().selectedMonitor();
        const auto hostMonitor     = activePlugin()->overview().hostMonitor();
        const auto window          = interaction.windowDrag.window.lock();

        if (!window || !selectedMonitor || !hostMonitor) {
            m_lastDragScrollFrame = {};
            return false;
        }

        auto& layout = activePlugin()->layout();
        layout.recalculateCards(selectedMonitor);

        const auto   viewSize  = hostMonitor->m_transformedSize;
        const auto&  pos       = interaction.windowDrag.pointerCurrent;
        const auto   row       = layout.rowAt(pos);
        const double edgeWidth = std::clamp(viewSize.x * DRAG_SCROLL_EDGE_RATIO, DRAG_SCROLL_EDGE_MIN, DRAG_SCROLL_EDGE_MAX);

        double direction = 0.0;
        if (pos.x < edgeWidth)
            direction = -(1.0 - std::clamp(pos.x, 0.0, edgeWidth) / edgeWidth);
        else if (pos.x > viewSize.x - edgeWidth)
            direction = 1.0 - std::clamp(viewSize.x - pos.x, 0.0, edgeWidth) / edgeWidth;

        if (row == EDragRow::NONE || direction == 0.0 || !layout.canScrollRow(row, direction)) {
            m_lastDragScrollFrame = {};
            return false;
        }

        const auto now = std::chrono::steady_clock::now();
        if (m_lastDragScrollFrame == std::chrono::steady_clock::time_point{}) {
            m_lastDragScrollFrame = now;
            return true;
        }

        const double elapsed = std::clamp(std::chrono::duration<double>(now - m_lastDragScrollFrame).count(), 0.0, DRAG_SCROLL_MAX_FRAME_TIME);
        m_lastDragScrollFrame = now;

        if (elapsed <= 0.0)
            return true;

        if (!layout.scrollRow(row, viewSize.x * DRAG_SCROLL_SPEED_RATIO * direction * elapsed)) {
            m_lastDragScrollFrame = {};
            return false;
        }

        layout.recalculateCards(selectedMonitor);

        if (!updateWindowDragTarget(interaction, pos, selectedMonitor)) {
            resetDragState(interaction);
            m_lastDragScrollFrame = {};
            return false;
        }

        return true;
    }

    void COverviewPointerController::resetState() {
        resetDragState(m_state);
        m_state.pressedMonitorID = MONITOR_INVALID;
        m_lastDragScrollFrame    = {};
    }

} // namespace hyprdeck
