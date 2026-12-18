#include "selection.hpp"

#include "confirmation.hpp"
#include "layout.hpp"
#include "naming.hpp"
#include "navigation.hpp"
#include "overview.hpp"
#include "plugin.hpp"
#include "workspace_filter.hpp"
#include "workspaces.hpp"
#include "workspace_preview_renderer.hpp"

#include <desktop/view/window/Window.hpp>
#include <layout/target/Target.hpp>
#include <output/Monitor.hpp>
#include <render/Renderer.hpp>
#include <workspace/HLWorkspace.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace hyprdeck {
    namespace {

        bool sameCardIdentity(const SWorkspaceCard& card, const WORKSPACEID sourceCardID, const bool sourceSpecial) {
            return card.special == sourceSpecial && card.id == sourceCardID;
        }

        bool isNewSpecialCard(const SWorkspaceCard& card) {
            return card.special && card.id == WORKSPACE_NEW_SPECIAL && !card.workspace;
        }

        void refreshAfterWindowChange(const PHLMONITOR& monitor, const PHLWORKSPACE& first = {}, const PHLWORKSPACE& second = {}) {
            activePlugin()->layout().invalidate();
            activePlugin()->layout().recalculateCards(monitor);
            activePlugin()->overview().requestPreviewRefresh(first, second);
        }

        Vector2D dropAnchorNormalized(const SWorkspaceCard& card, const PHLMONITOR& fallbackMonitor, const SWindowDropPlacement& placement, const Vector2D* dropPos) {
            if (!dropPos || placement.mode != SWindowDropPlacement::EMode::TILE)
                return {0.5, 0.5};

            const auto anchorWindow = placement.swapWindow.lock();
            if (!anchorWindow)
                return {0.5, 0.5};

            const auto& renderer = activePlugin()->workspacePreviewRenderer();
            if (!renderer.sourceMonitorForCard(card, fallbackMonitor))
                return {0.5, 0.5};

            const auto          model = renderer.buildCardModelFor(card, fallbackMonitor, true);
            const SPreviewUnit* unit  = renderer.unitForWindow(model, anchorWindow);
            if (!unit || unit->box.w <= 0.5 || unit->box.h <= 0.5)
                return {0.5, 0.5};

            return {
                std::clamp((dropPos->x - unit->box.x) / unit->box.w, 0.0, 1.0),
                std::clamp((dropPos->y - unit->box.y) / unit->box.h, 0.0, 1.0),
            };
        }

    } // namespace

    SSelectionState CSelectionController::snapshot() const {
        return m_state;
    }

    ESelectedRow CSelectionController::selectedRow() const {
        return m_state.selectedRow;
    }

    WORKSPACEID CSelectionController::selectedNormalID() const {
        return m_state.selectedNormalID;
    }

    WORKSPACEID CSelectionController::selectedSpecialID() const {
        return m_state.selectedSpecialID;
    }

    WORKSPACEID CSelectionController::lastActiveNormalID() const {
        return m_state.lastActiveNormalID;
    }

    WORKSPACEID CSelectionController::lastActiveSpecialID() const {
        return m_state.lastActiveSpecialID;
    }

    void CSelectionController::resetState() {
        m_state.selectedRow         = ESelectedRow::NORMAL;
        m_state.selectedNormalID    = 1;
        m_state.selectedSpecialID   = WORKSPACE_INVALID;
        m_state.lastActiveNormalID  = WORKSPACE_INVALID;
        m_state.lastActiveSpecialID = WORKSPACE_INVALID;
    }

    void CSelectionController::setSelectedRow(const ESelectedRow row) {
        m_state.selectedRow = row;
    }

    void CSelectionController::setSelectedNormalID(const WORKSPACEID id) {
        m_state.selectedNormalID = id;
    }

    void CSelectionController::setSelectedSpecialID(const WORKSPACEID id) {
        m_state.selectedSpecialID = id;
    }

    void CSelectionController::setLastActiveNormalID(const WORKSPACEID id) {
        m_state.lastActiveNormalID = id;
    }

    void CSelectionController::setLastActiveSpecialID(const WORKSPACEID id) {
        m_state.lastActiveSpecialID = id;
    }

    void CSelectionController::setActiveSelection(const WORKSPACEID activeNormalID, const WORKSPACEID activeSpecialID) {
        m_state.selectedNormalID    = activeNormalID;
        m_state.selectedSpecialID   = activeSpecialID;
        m_state.selectedRow         = activeSpecialID != WORKSPACE_INVALID ? ESelectedRow::SPECIAL : ESelectedRow::NORMAL;
        m_state.lastActiveNormalID  = activeNormalID;
        m_state.lastActiveSpecialID = activeSpecialID;
    }

    void CSelectionController::ensureSelection(const PHLMONITOR& monitor) {
        const auto& cards        = activePlugin()->layout().cards();
        const auto& specialCards = activePlugin()->layout().specialCards();
        auto&       selection    = m_state;

        if (cards.empty()) {
            selection.selectedNormalID = WORKSPACE_INVALID;
            if (selection.selectedRow == ESelectedRow::NORMAL && !specialCards.empty())
                selection.selectedRow = ESelectedRow::SPECIAL;
        } else if (activePlugin()->workspaces().cardIndexByID(cards, selection.selectedNormalID) < 0) {
            const auto activeID        = activePlugin()->workspaces().activeNormalWorkspaceID(monitor);
            selection.selectedNormalID = activePlugin()->workspaces().cardIndexByID(cards, activeID) >= 0 ? activeID : cards.front().id;
        }

        if (!specialCards.empty()) {
            if (activePlugin()->workspaces().cardIndexByID(specialCards, selection.selectedSpecialID) >= 0)
                return;

            const auto activeSpecial   = monitor->m_activeSpecialWorkspace;
            const auto activeSpecialID = activePlugin()->workspaces().specialWorkspaceId(activeSpecial);
            if (activeSpecial && activePlugin()->workspaces().cardIndexByID(specialCards, activeSpecialID) >= 0)
                selection.selectedSpecialID = activeSpecialID;
            else
                selection.selectedSpecialID = specialCards.front().id;

            return;
        }

        selection.selectedSpecialID = WORKSPACE_INVALID;
        if (selection.selectedRow == ESelectedRow::SPECIAL)
            selection.selectedRow = ESelectedRow::NORMAL;
    }

    bool CSelectionController::applyNavigationResult(const SWorkspaceNavigationResult& result) {
        if (!result.success)
            return false;

        if (result.selectedRow)
            setSelectedRow(*result.selectedRow);
        if (result.selectedNormalID)
            setSelectedNormalID(*result.selectedNormalID);
        if (result.selectedSpecialID)
            setSelectedSpecialID(*result.selectedSpecialID);

        return true;
    }

    bool CSelectionController::applySpecialNavigationResult(const SWorkspaceNavigationResult& result, const PHLMONITOR& monitor, const bool centerSpecial) {
        if (!applyNavigationResult(result))
            return false;

        activePlugin()->layout().invalidate();
        activePlugin()->layout().recalculateCards(monitor);
        if (centerSpecial && result.selectedSpecialID)
            revealSpecialSelection(*result.selectedSpecialID);

        activePlugin()->overview().damageHost();
        return true;
    }

    void CSelectionController::syncToActiveWorkspace(const PHLMONITOR& monitor) {
        if (!monitor)
            return;

        const auto& workspaces      = activePlugin()->workspaces();
        const auto  activeSpecialID = workspaces.activeSpecialWorkspaceID(monitor);
        const auto  activeNormalID  = workspaces.activeNormalWorkspaceID(monitor);

        activePlugin()->layout().setResetCamera(true);
        setActiveSelection(activeNormalID, activeSpecialID);
        activePlugin()->layout().invalidate();
        activePlugin()->layout().recalculateCards(monitor);

        const int specialIndex = workspaces.cardIndexByID(activePlugin()->layout().specialCards(), activeSpecialID);
        if (specialIndex >= 0) {
            m_state.selectedRow       = ESelectedRow::SPECIAL;
            m_state.selectedSpecialID = activeSpecialID;
            activePlugin()->layout().centerSpecialCard(specialIndex);
            return;
        }

        const int normalIndex = workspaces.cardIndexByID(activePlugin()->layout().cards(), activeNormalID);
        if (normalIndex >= 0) {
            m_state.selectedRow      = ESelectedRow::NORMAL;
            m_state.selectedNormalID = activeNormalID;
            activePlugin()->layout().centerNormalCard(normalIndex);
            return;
        }

        ensureSelection(monitor);
    }

    void CSelectionController::centerSelectedCard() {
        const bool special = m_state.selectedRow == ESelectedRow::SPECIAL;
        activePlugin()->layout().centerCard(special, special ? m_state.selectedSpecialID : m_state.selectedNormalID);
    }

    void CSelectionController::revealSpecialSelection(const WORKSPACEID id) {
        if (id == WORKSPACE_INVALID)
            return;

        activePlugin()->layout().centerCard(true, id);
        activePlugin()->animations().startSpecialCardAppearance(id, activePlugin()->overview().hostMonitor());
    }

    const SWorkspaceCard* CSelectionController::selectedSpecialCard() const {
        const auto& specialCards = activePlugin()->layout().specialCards();
        const auto& selection    = m_state;
        const int   index        = activePlugin()->workspaces().cardIndexByID(specialCards, selection.selectedSpecialID);
        if (index < 0)
            return nullptr;

        return &specialCards[index];
    }

    const SWorkspaceCard* CSelectionController::selectedNormalCard() const {
        const auto& cards     = activePlugin()->layout().cards();
        const auto& selection = m_state;
        const int   index     = activePlugin()->workspaces().cardIndexByID(cards, selection.selectedNormalID);
        if (index < 0)
            return nullptr;

        return &cards[index];
    }

    std::string CSelectionController::selectedSpecialWorkspaceLabel() const {
        const auto* card = selectedSpecialCard();
        if (!card || !card->workspace)
            return "";

        return activePlugin()->workspaces().specialWorkspaceLabel(card->workspace);
    }

    bool CSelectionController::canDropWindowOnCard(const SWorkspaceCard& card, const PHLWINDOW& window, const WORKSPACEID sourceCardID, const bool sourceSpecial) const {
        if (!window)
            return false;

        const bool pinned = activePlugin()->hyprland().windowIsPinned(window);
        if (isNewSpecialCard(card))
            return !pinned;
        if (card.special && !card.workspace)
            return false;
        if (!card.special && !card.workspace && card.id < 1)
            return false;

        if (pinned)
            return sameCardIdentity(card, sourceCardID, sourceSpecial);

        return true;
    }

    bool CSelectionController::dropWindowOnCard(const SWorkspaceCard& card, const PHLWINDOW& window, const WORKSPACEID sourceCardID, const bool sourceSpecial,
                                                const PHLMONITOR& monitor, const Vector2D* dropPos, const Vector2D* dragDeltaRender, const CBox* sourceUnitBox,
                                                const SWindowDropPlacement* placement) {
        if (!monitor || !canDropWindowOnCard(card, window, sourceCardID, sourceSpecial))
            return false;

        const bool sameCard = sameCardIdentity(card, sourceCardID, sourceSpecial);
        const bool pinned   = activePlugin()->hyprland().windowIsPinned(window);
        const auto sourceWorkspace = window->m_workspace;

        if (sameCard) {
            if (pinned || window->isFloating()) {
                if (!dragDeltaRender || !sourceUnitBox || sourceUnitBox->w <= 0.0 || sourceUnitBox->h <= 0.0)
                    return false;
                if (dragDeltaRender->x == 0.0 && dragDeltaRender->y == 0.0)
                    return false;

                const auto mainBox = window->getWindowMainSurfaceBox();
                if (mainBox.w <= 0.0 || mainBox.h <= 0.0)
                    return false;

                const Vector2D delta{ dragDeltaRender->x * (mainBox.w / sourceUnitBox->w), dragDeltaRender->y * (mainBox.h / sourceUnitBox->h) };
                const bool moved = activePlugin()->hyprland().moveFloatingWindowBy(window, delta);
                if (moved) {
                    refreshAfterWindowChange(monitor, sourceWorkspace);
                }
                return moved;
            }

            if (placement && placement->mode == SWindowDropPlacement::EMode::TILE) {
                const auto swapWindow = placement->swapWindow.lock();
                if (!swapWindow || activePlugin()->workspacePreviewRenderer().sameWindowUnit(swapWindow, window))
                    return false;

                const auto workspace = card.workspace ? card.workspace : window->m_workspace;
                if (!workspace)
                    return false;
                const auto normalized = dropAnchorNormalized(card, monitor, *placement, dropPos);
                const bool placed     = activePlugin()->hyprland().placeWindowUnitInWorkspace(window, workspace, swapWindow, normalized);
                if (placed) {
                    refreshAfterWindowChange(monitor, workspace);
                }
                return placed;
            }

            if (!dropPos)
                return false;

            const auto& renderer = activePlugin()->workspacePreviewRenderer();
            if (!renderer.sourceMonitorForCard(card))
                return false;

            const auto model = renderer.buildCardModelFor(card, nullptr, activePlugin()->workspaces().cardIsSelected(card));
            if (model.wholeWorkspaceDropTarget)
                return false;

            const auto* hit = renderer.hitTestUnit(model, *dropPos);
            if (!hit || !hit->tiled || renderer.sameWindowUnit(hit->window, window))
                return false;

            const auto workspace = card.workspace ? card.workspace : window->m_workspace;
            if (!workspace || hit->box.w <= 0.5 || hit->box.h <= 0.5)
                return false;
            const Vector2D normalized{
                std::clamp((dropPos->x - hit->box.x) / hit->box.w, 0.0, 1.0),
                std::clamp((dropPos->y - hit->box.y) / hit->box.h, 0.0, 1.0),
            };
            const bool placed = activePlugin()->hyprland().placeWindowUnitInWorkspace(window, workspace, hit->window, normalized);
            if (placed) {
                refreshAfterWindowChange(monitor, workspace);
            }
            return placed;
        }

        if (pinned)
            return false;

        PHLWORKSPACE target = card.workspace;
        if (!target && !card.special) {
            target = activePlugin()->hyprland().createNumberedWorkspace(card.id, monitor, std::to_string(card.id), true);
            if (target)
                target->ready();
        }
        if (!target)
            return false;

        if (window->m_workspace == target)
            return false;

        if (placement && placement->mode == SWindowDropPlacement::EMode::TILE && !window->isFloating()) {
            const auto swapWindow = placement->swapWindow.lock();
            if (swapWindow && activePlugin()->workspacePreviewRenderer().sameWindowUnit(swapWindow, window))
                return false;
            if (swapWindow) {
                const auto normalized = dropAnchorNormalized(card, monitor, *placement, dropPos);
                const bool placed     = activePlugin()->hyprland().placeWindowUnitInWorkspace(window, target, swapWindow, normalized);
                if (placed) {
                    refreshAfterWindowChange(monitor, sourceWorkspace, target);
                }
                return placed;
            }
        }

        const bool moved = activePlugin()->hyprland().moveWindowUnitToWorkspace(window, target);
        if (moved) {
            refreshAfterWindowChange(monitor, sourceWorkspace, target);
        }
        return moved;
    }

    PHLWORKSPACE CSelectionController::moveWindowToNewSpecial(const PHLWINDOW& window, const PHLMONITOR& monitor) {
        if (!monitor || !window || activePlugin()->hyprland().windowIsPinned(window))
            return nullptr;

        const auto workspace = activePlugin()->navigator().createSpecialWorkspace(monitor);
        if (!workspace || !activePlugin()->hyprland().moveWindowUnitToWorkspace(window, workspace))
            return nullptr;

        return workspace;
    }

    PHLWORKSPACE CSelectionController::dropWindowOnNewSpecial(const PHLWINDOW& window, const PHLMONITOR& monitor, const Vector2D* dropPos) {
        if (!monitor || !window || activePlugin()->hyprland().windowIsPinned(window))
            return nullptr;

        activePlugin()->layout().recalculateCards(monitor);
        std::vector<WORKSPACEID> existingSpecialIDs;
        int                      insertionSlot = -1;
        if (dropPos) {
            const auto& specialCards = activePlugin()->layout().specialCards();
            existingSpecialIDs.reserve(specialCards.size());
            insertionSlot = 0;
            for (const auto& card : specialCards) {
                if (isNewSpecialCard(card))
                    continue;
                existingSpecialIDs.push_back(card.id);
                if (dropPos->x > card.box.middle().x)
                    ++insertionSlot;
            }
        }

        const auto sourceWorkspace = window->m_workspace;
        const auto workspace       = moveWindowToNewSpecial(window, monitor);
        if (!workspace)
            return nullptr;

        if (const auto id = activePlugin()->workspaces().specialWorkspaceId(workspace); id != WORKSPACE_INVALID) {
            if (insertionSlot >= 0) {
                const auto visible = activePlugin()->workspaces().specialWorkspacesToShow();
                const auto visibleIndex = [&](const WORKSPACEID target) {
                    for (size_t i = 0; i < visible.size(); ++i) {
                        if (activePlugin()->workspaces().specialWorkspaceId(visible[i]) == target)
                            return static_cast<int>(i);
                    }
                    return -1;
                };

                int targetIndex = -1;
                for (size_t i = static_cast<size_t>(insertionSlot); i < existingSpecialIDs.size() && targetIndex < 0; ++i) {
                    if (const int index = visibleIndex(existingSpecialIDs[i]); index >= 0)
                        targetIndex = index;
                }
                for (int i = insertionSlot - 1; i >= 0 && targetIndex < 0; --i) {
                    if (const int index = visibleIndex(existingSpecialIDs[static_cast<size_t>(i)]); index >= 0)
                        targetIndex = index + 1;
                }

                activePlugin()->workspaces().moveSpecialWorkspaceToIndex(id, targetIndex >= 0 ? targetIndex : 0);
            }
            activePlugin()->animations().startSpecialCardAppearance(id, activePlugin()->overview().hostMonitor());
        }
        refreshAfterWindowChange(monitor, sourceWorkspace, workspace);
        return workspace;
    }

    bool CSelectionController::dropWindowAtPosition(const SWindowDragState& drag, const PHLMONITOR& monitor, const Vector2D& position) {
        const auto window = drag.window.lock();
        if (!window || !monitor)
            return false;

        const auto card = activePlugin()->layout().cardAt(position);
        if (!card)
            return dropWindowOnNewSpecial(window, monitor, &position) != nullptr;

        if (!canDropWindowOnCard(*card, window, drag.sourceCardID, drag.sourceCardSpecial))
            return false;

        const Vector2D delta = drag.pointerCurrent - drag.pointerStart;
        return dropWindowOnCard(*card, window, drag.sourceCardID, drag.sourceCardSpecial, monitor, &position, &delta, &drag.sourceUnitBox, &drag.placement);
    }

    void CSelectionController::commitWorkspaceSelection(const PHLMONITOR& monitor) const {
        if (!monitor)
            return;

        auto&      hyprland          = activePlugin()->hyprland();
        auto&      overview          = activePlugin()->overview();
        const auto focusedMonitor    = hyprland.activeMonitor();
        const bool switchingOutput   = focusedMonitor && focusedMonitor->m_id != monitor->m_id;
        const auto workspace         = monitor->m_activeSpecialWorkspace ? monitor->m_activeSpecialWorkspace : monitor->m_activeWorkspace;
        const bool hasFocusCandidate = workspace && workspace->getFocusCandidate();

        if (!overview.prepareWorkspaceCommit())
            return;

        if (switchingOutput)
            hyprland.focusMonitor(monitor);

        const auto pointerMonitor = hyprland.monitorFromCursor();
        if (pointerMonitor && pointerMonitor->m_id == monitor->m_id && (!switchingOutput || !hasFocusCandidate))
            hyprland.refreshPointerFocus();

        overview.close();
    }

    void CSelectionController::selectWorkspaceAt(const Vector2D& position, const PHLMONITOR& monitor) {
        const auto card = activePlugin()->layout().cardAt(position);
        if (!card) {
            activePlugin()->overview().close();
            return;
        }

        const bool native = activePlugin()->workspaces().cardIsNative(*card, monitor);
        if (!card->special && native && (activePlugin()->workspaces().cardIsActive(*card, monitor) || activePlugin()->workspaces().cardIsSelected(*card))) {
            applyNavigationResult(activePlugin()->navigator().hideActiveSpecialWorkspace(monitor));
            if (!activePlugin()->workspaces().cardIsActive(*card, monitor))
                applyNavigationResult(activePlugin()->navigator().switchWorkspaceCard(*card, monitor));
            commitWorkspaceSelection(monitor);
            return;
        }

        if (applyNavigationResult(activePlugin()->navigator().switchWorkspaceCard(*card, monitor))) {
            activePlugin()->layout().invalidate();
            activePlugin()->overview().damageHost();
        }
    }

    void CSelectionController::selectRow(const ESelectedRow row, const PHLMONITOR& monitor) {
        auto& selection = m_state;
        activePlugin()->naming().resetPromptState();

        activePlugin()->layout().recalculateCards(monitor);

        if (row == ESelectedRow::SPECIAL && activePlugin()->layout().specialCardsEmpty()) {
            const auto result = activePlugin()->navigator().createSimpleSpecialWorkspace(monitor);
            if (applySpecialNavigationResult(result, monitor, true))
                activePlugin()->naming().resetPromptState();
            return;
        }

        if (row == ESelectedRow::NORMAL) {
            const auto& specialCards = activePlugin()->layout().specialCards();
            if (specialCards.size() == 1 && specialCards.front().workspace && monitor->m_activeSpecialWorkspace == specialCards.front().workspace &&
                !activePlugin()->workspaces().workspaceHasAnyWindows(specialCards.front().workspace, monitor)) {
                applyNavigationResult(activePlugin()->navigator().hideActiveSpecialWorkspace(monitor));
                activePlugin()->layout().invalidate();
                activePlugin()->layout().recalculateCards(monitor);
            }
        }

        selection.selectedRow = row;
        activePlugin()->layout().invalidate();
        ensureSelection(monitor);
        centerSelectedCard();

        activePlugin()->overview().damageHost();
    }

    void CSelectionController::toggleSelection(const PHLMONITOR& monitor) {
        activePlugin()->layout().recalculateCards(monitor);
        ensureSelection(monitor);

        auto& selection = m_state;
        if (selection.selectedRow == ESelectedRow::NORMAL) {
            applyNavigationResult(activePlugin()->navigator().hideActiveSpecialWorkspace(monitor));

            if (const auto* card = selectedNormalCard()) {
                if (applyNavigationResult(activePlugin()->navigator().switchWorkspaceCard(*card, monitor))) {
                    activePlugin()->layout().invalidate();
                    activePlugin()->overview().damageHost();
                }
            } else {
                activePlugin()->layout().invalidate();
                activePlugin()->overview().damageHost();
            }
            return;
        }

        if (const auto* card = selectedSpecialCard()) {
            if (applyNavigationResult(activePlugin()->navigator().switchWorkspaceCard(*card, monitor))) {
                activePlugin()->layout().invalidate();
                activePlugin()->overview().damageHost();
            }
        } else {
            activePlugin()->layout().invalidate();
            activePlugin()->overview().damageHost();
        }
    }

    void CSelectionController::openSelection(const PHLMONITOR& monitor) {
        activePlugin()->layout().recalculateCards(monitor);
        ensureSelection(monitor);

        auto& selection = m_state;
        if (selection.selectedRow == ESelectedRow::NORMAL) {
            applyNavigationResult(activePlugin()->navigator().hideActiveSpecialWorkspace(monitor));

            if (const auto* card = selectedNormalCard()) {
                if (applyNavigationResult(activePlugin()->navigator().switchWorkspaceCard(*card, monitor)))
                    commitWorkspaceSelection(monitor);
            } else
                activePlugin()->overview().close();
            return;
        }

        if (activePlugin()->layout().specialCardsEmpty())
            return;

        if (const auto* card = selectedSpecialCard()) {
            if (card->workspace && monitor->m_activeSpecialWorkspace != card->workspace)
                applyNavigationResult(activePlugin()->navigator().switchWorkspaceCard(*card, monitor));

            commitWorkspaceSelection(monitor);
            return;
        }

        activePlugin()->overview().close();
    }

    void CSelectionController::switchNormalWorkspaceByID(const WORKSPACEID id, const PHLMONITOR& monitor) {
        if (id < 1)
            return;

        activePlugin()->layout().recalculateCards(monitor);
        const auto& cards = activePlugin()->layout().cards();
        const int   index = activePlugin()->workspaces().cardIndexByID(cards, id);
        if (index < 0)
            return;

        const auto& card = cards[index];
        if (!activePlugin()->workspaces().cardIsNative(card, monitor) && m_state.selectedNormalID != id) {
            m_state.selectedRow      = ESelectedRow::NORMAL;
            m_state.selectedNormalID = id;
            activePlugin()->layout().invalidate();
            centerSelectedCard();
            activePlugin()->overview().damageHost();
            return;
        }

        if (id == activePlugin()->workspaces().activeNormalWorkspaceID(monitor)) {
            applyNavigationResult(activePlugin()->navigator().hideActiveSpecialWorkspace(monitor));
            commitWorkspaceSelection(monitor);
            return;
        }

        applyNavigationResult(activePlugin()->navigator().switchWorkspaceCard(card, monitor));

        activePlugin()->layout().invalidate();
        activePlugin()->layout().recalculateCards(monitor);
        centerSelectedCard();
        activePlugin()->overview().damageHost();
    }

    void CSelectionController::closeSelectedNormalWorkspaceWindows(const PHLMONITOR& monitor) {
        activePlugin()->layout().recalculateCards(monitor);

        const auto* card = selectedNormalCard();
        if (!card || !activePlugin()->workspaces().isNormalWorkspace(card->workspace))
            return;

        const auto owner = activePlugin()->workspaces().workspaceMonitor(card->workspace);
        if (!owner || !activePlugin()->workspaces().workspaceHasAnyWindows(card->workspace, owner))
            return;

        activePlugin()->confirmation().openCloseNormalWorkspaceConfirmation(activePlugin()->workspaces().workspaceId(card->workspace), owner);
    }

    void CSelectionController::closeSelectedSpecialWorkspaceWindows(const PHLMONITOR& monitor) {
        activePlugin()->layout().recalculateCards(monitor);

        auto&       selection = m_state;
        const auto* card      = selectedSpecialCard();
        if (!card || !card->workspace)
            return;

        const auto closingCard = *card;
        const int  oldIndex    = activePlugin()->workspaces().cardIndexByID(activePlugin()->layout().specialCards(), selection.selectedSpecialID);

        const auto owner = activePlugin()->workspaces().workspaceMonitor(card->workspace);
        activePlugin()->animations().startSpecialCardClose(closingCard, activePlugin()->overview().hostMonitor());
        activePlugin()->navigator().closeWorkspaceWindows(card->workspace, owner);

        if (owner && owner->m_activeSpecialWorkspace == card->workspace)
            activePlugin()->navigator().hideActiveSpecialWorkspace(owner, false);

        selection.selectedRow       = ESelectedRow::SPECIAL;
        selection.selectedSpecialID = WORKSPACE_INVALID;

        activePlugin()->layout().invalidate();

        activePlugin()->layout().recalculateCards(monitor);

        if (activePlugin()->layout().specialCardsEmpty()) {
            selection.selectedRow = ESelectedRow::NORMAL;
        } else {
            const int nextIndex = oldIndex <= 0 ? 0 : oldIndex - 1;

            selection.selectedSpecialID = activePlugin()->layout().specialCards()[nextIndex].id;
            activePlugin()->layout().centerSpecialCard(nextIndex);
        }

        activePlugin()->overview().damageHost();
    }

    void CSelectionController::moveSelection(const int direction, const PHLMONITOR& monitor) {
        activePlugin()->layout().recalculateCards(monitor);

        auto& selection = m_state;
        if (selection.selectedRow == ESelectedRow::SPECIAL && activePlugin()->layout().specialCardsEmpty()) {
            selection.selectedRow = ESelectedRow::NORMAL;
            activePlugin()->layout().invalidate();
            return;
        }

        const bool  special = selection.selectedRow == ESelectedRow::SPECIAL;
        const auto& cards   = special ? activePlugin()->layout().specialCards() : activePlugin()->layout().cards();

        if (cards.empty())
            return;

        int index = activePlugin()->workspaces().cardIndexByID(cards, special ? selection.selectedSpecialID : selection.selectedNormalID);
        if (!special && index < 0)
            index = activePlugin()->workspaces().cardIndexByID(cards, activePlugin()->workspaces().activeNormalWorkspaceID(monitor));

        if (index < 0)
            index = direction < 0 ? static_cast<int>(cards.size()) - 1 : 0;

        if (special) {
            const int nextIndex = std::clamp(index + direction, 0, static_cast<int>(cards.size()) - 1);
            if (nextIndex == index)
                return;

            selection.selectedSpecialID = cards[nextIndex].id;
            activePlugin()->layout().invalidate();
            centerSelectedCard();
            activePlugin()->overview().damageHost();
            return;
        }

        const int nextIndex = std::clamp(index + direction, 0, static_cast<int>(cards.size()) - 1);
        if (nextIndex == index)
            return;

        index              = nextIndex;
        const auto* target = &cards[index];

        selection.selectedNormalID = target->id;
        activePlugin()->layout().invalidate();
        centerSelectedCard();

        if (!activePlugin()->workspaces().cardIsNative(*target, monitor)) {
            activePlugin()->overview().damageHost();
            return;
        }

        if (applyNavigationResult(activePlugin()->navigator().switchWorkspaceCard(*target, monitor)))
            activePlugin()->overview().damageHost();
    }

    void CSelectionController::moveSelectedSpecialWorkspace(const int direction, const bool toEdge, const PHLMONITOR& monitor) {
        if (m_state.selectedRow != ESelectedRow::SPECIAL || activePlugin()->workspaceFilter().applied())
            return;

        activePlugin()->layout().recalculateCards(monitor);
        bool moved = false;
        if (toEdge)
            moved = activePlugin()->workspaces().moveSpecialWorkspaceToEdge(m_state.selectedSpecialID, direction);
        else
            moved = activePlugin()->workspaces().moveSpecialWorkspaceByOffset(m_state.selectedSpecialID, direction);
        if (!moved)
            return;

        activePlugin()->animations().cancelSpecialCameraAnimation();
        activePlugin()->layout().invalidate();
        activePlugin()->layout().recalculateCards(monitor);
        centerSelectedCard();
        activePlugin()->overview().damageHost();
    }

    void CSelectionController::jumpSelection(const int direction, const PHLMONITOR& monitor) {
        activePlugin()->layout().recalculateCards(monitor);

        auto& selection = m_state;
        if (selection.selectedRow == ESelectedRow::SPECIAL && activePlugin()->layout().specialCardsEmpty()) {
            selection.selectedRow = ESelectedRow::NORMAL;
            activePlugin()->layout().invalidate();
            return;
        }

        const bool  special = selection.selectedRow == ESelectedRow::SPECIAL;
        const auto& cards   = special ? activePlugin()->layout().specialCards() : activePlugin()->layout().cards();

        if (cards.empty())
            return;

        const int index = direction < 0 ? 0 : static_cast<int>(cards.size()) - 1;

        if (special) {
            selection.selectedSpecialID = cards[index].id;
            activePlugin()->layout().invalidate();
            centerSelectedCard();
            activePlugin()->overview().damageHost();
            return;
        }

        const auto& target         = cards[index];
        selection.selectedNormalID = target.id;
        activePlugin()->layout().invalidate();
        centerSelectedCard();

        if (!activePlugin()->workspaces().cardIsNative(target, monitor)) {
            activePlugin()->overview().damageHost();
            return;
        }

        if (activePlugin()->workspaces().cardIsActive(target, monitor))
            activePlugin()->overview().damageHost();
        else if (applyNavigationResult(activePlugin()->navigator().switchWorkspaceCard(target, monitor)))
            activePlugin()->overview().damageHost();
    }

} // namespace hyprdeck
