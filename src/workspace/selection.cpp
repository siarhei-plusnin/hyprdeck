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

        void activateNormalCardIfNative(const SWorkspaceCard& card, const PHLMONITOR& monitor) {
            if (card.special || !monitor)
                return;

            auto& workspaces = activePlugin()->workspaces();
            if (!workspaces.cardIsNative(card, monitor) || workspaces.cardIsActive(card, monitor))
                return;

            static_cast<void>(activePlugin()->navigator().switchWorkspaceCard(card, monitor));
        }

        struct SWindowCarryPosition {
            SWindowDropPlacement placement;
            CBox                 ghostBox;
        };

        bool sameDropPlacement(const SWindowDropPlacement& lhs, const SWindowDropPlacement& rhs) {
            if (lhs.mode != rhs.mode)
                return false;

            if (lhs.mode == SWindowDropPlacement::EMode::TILE)
                return activePlugin()->workspacePreviewRenderer().sameWindowUnit(lhs.swapWindow.lock(), rhs.swapWindow.lock());

            return true;
        }

        std::vector<SWindowCarryPosition> carryPositionsForCard(const SWorkspaceCard& card, const PHLMONITOR& fallbackMonitor) {
            std::vector<SWindowCarryPosition> positions;
            const auto&                       renderer   = activePlugin()->workspacePreviewRenderer();
            const auto                        model      = renderer.buildCardModelFor(card, fallbackMonitor, true);
            const auto                        dropLayout = renderer.buildDropLayout(model, card.box);
            const auto                        appendSlot = [&](const SWindowDropSlot& slot) {
                if (slot.ghostBox.w <= 0.5 || slot.ghostBox.h <= 0.5)
                    return;

                positions.push_back(SWindowCarryPosition{
                    .placement = slot.placement,
                    .ghostBox  = slot.ghostBox,
                });
            };

            for (const auto& slot : dropLayout.unitSlots)
                appendSlot(slot);

            if (positions.empty())
                appendSlot(dropLayout.defaultSlot);

            return positions;
        }

        int carryPositionIndex(const std::vector<SWindowCarryPosition>& positions, const SWindowDropPlacement& placement, const CBox& fallbackBox) {
            for (size_t i = 0; i < positions.size(); ++i) {
                if (sameDropPlacement(positions[i].placement, placement))
                    return static_cast<int>(i);
            }

            if (fallbackBox.w > 0.5 && fallbackBox.h > 0.5) {
                const Vector2D origin    = fallbackBox.middle();
                int            best      = -1;
                double         bestScore = std::numeric_limits<double>::max();
                for (size_t i = 0; i < positions.size(); ++i) {
                    const double score = positions[i].ghostBox.middle().distance(origin);
                    if (score < bestScore) {
                        bestScore = score;
                        best      = static_cast<int>(i);
                    }
                }
                if (best >= 0)
                    return best;
            }

            return positions.empty() ? -1 : 0;
        }

        int initialCarryPositionIndex(const SWorkspaceCard& card, const PHLMONITOR& fallbackMonitor, const PHLWINDOW& window,
                                      const std::vector<SWindowCarryPosition>& positions) {
            if (positions.empty())
                return -1;

            const auto& renderer = activePlugin()->workspacePreviewRenderer();
            if (!renderer.sourceMonitorForCard(card, fallbackMonitor))
                return 0;

            const auto          model        = renderer.buildCardModelFor(card, fallbackMonitor, true);
            const SPreviewUnit* selectedUnit = renderer.unitForWindow(model, window);

            for (size_t i = 0; i < positions.size(); ++i) {
                if (positions[i].placement.mode == SWindowDropPlacement::EMode::TILE) {
                    const auto swapWindow = positions[i].placement.swapWindow.lock();
                    if (swapWindow && renderer.sameWindowUnit(swapWindow, window))
                        return static_cast<int>(i);
                }
            }

            if (selectedUnit)
                return carryPositionIndex(positions, SWindowDropPlacement{}, selectedUnit->box);

            return 0;
        }

        const SWorkspaceCard* neighborCarryCard(const SWorkspaceCard& currentCard, const Vector2D& origin, const int dx, const int dy, const PHLWINDOW& window,
                                                const WORKSPACEID sourceCardID, const bool sourceSpecial) {
            const SWorkspaceCard* best      = nullptr;
            double                bestScore = std::numeric_limits<double>::max();
            const auto            consider  = [&](const std::vector<SWorkspaceCard>& cards) {
                for (const auto& card : cards) {
                    if (sameCardIdentity(card, currentCard.id, currentCard.special))
                        continue;
                    if (!activePlugin()->selection().canDropWindowOnCard(card, window, sourceCardID, sourceSpecial))
                        continue;

                    const Vector2D delta     = card.box.middle() - origin;
                    const double   primary   = delta.x * dx + delta.y * dy;
                    if (primary <= 1.0)
                        continue;
                    const double perpendicular = std::abs((delta.x * dy) - (delta.y * dx));
                    const double score         = primary + (perpendicular * 2.5);
                    if (score < bestScore) {
                        bestScore = score;
                        best      = &card;
                    }
                }
            };

            consider(activePlugin()->layout().cards());
            consider(activePlugin()->layout().specialCards());
            return best;
        }

        int carryPositionInDirection(const std::vector<SWindowCarryPosition>& positions, const Vector2D& origin, const int dx, const int dy,
                                     const int skipIndex = -1) {
            int    best      = -1;
            double bestScore = std::numeric_limits<double>::max();
            for (size_t i = 0; i < positions.size(); ++i) {
                if (static_cast<int>(i) == skipIndex)
                    continue;

                const Vector2D delta         = positions[i].ghostBox.middle() - origin;
                const double   primary       = delta.x * dx + delta.y * dy;
                if (skipIndex >= 0 && primary <= 1.0)
                    continue;

                const double perpendicular = std::abs((delta.x * dy) - (delta.y * dx));
                const double score         = skipIndex >= 0 ? primary + (perpendicular * 0.75) : (perpendicular * 2.5) + (std::max(0.0, primary) * 0.25);
                if (score < bestScore) {
                    bestScore = score;
                    best      = static_cast<int>(i);
                }
            }

            return best;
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

        bool cardHasSelectableWindow(const SWorkspaceCard& card, const PHLMONITOR& fallbackMonitor) {
            const auto& renderer = activePlugin()->workspacePreviewRenderer();
            if (!renderer.sourceMonitorForCard(card, fallbackMonitor))
                return false;

            const auto model = renderer.buildCardModelFor(card, fallbackMonitor, true);
            for (const auto& unit : model.units) {
                if (unit.window)
                    return true;
            }

            return false;
        }

        const SWorkspaceCard* neighborWindowCard(const SWorkspaceCard& currentCard, const Vector2D& origin, const int dx, const int dy, const PHLMONITOR& fallbackMonitor) {
            const SWorkspaceCard* best      = nullptr;
            double                bestScore = std::numeric_limits<double>::max();
            const auto            consider  = [&](const std::vector<SWorkspaceCard>& cards) {
                for (const auto& card : cards) {
                    if (sameCardIdentity(card, currentCard.id, currentCard.special))
                        continue;
                    if (!cardHasSelectableWindow(card, fallbackMonitor))
                        continue;

                    const Vector2D delta         = card.box.middle() - origin;
                    const double   primary       = delta.x * dx + delta.y * dy;
                    if (primary <= 1.0)
                        continue;
                    const double perpendicular = std::abs((delta.x * dy) - (delta.y * dx));
                    const double score         = primary + (perpendicular * 2.5);
                    if (score < bestScore) {
                        bestScore = score;
                        best      = &card;
                    }
                }
            };

            consider(activePlugin()->layout().cards());
            consider(activePlugin()->layout().specialCards());
            return best;
        }

        int windowUnitInDirection(const std::vector<SPreviewUnit>& units, const Vector2D& origin, const int dx, const int dy) {
            int    best      = -1;
            double bestScore = std::numeric_limits<double>::max();
            for (size_t i = 0; i < units.size(); ++i) {
                if (!units[i].window)
                    continue;

                const Vector2D delta         = units[i].box.middle() - origin;
                const double   primary       = delta.x * dx + delta.y * dy;
                const double   perpendicular = std::abs((delta.x * dy) - (delta.y * dx));
                const double   score         = (perpendicular * 2.5) + (std::max(0.0, primary) * 0.25);
                if (score < bestScore) {
                    bestScore = score;
                    best      = static_cast<int>(i);
                }
            }

            return best;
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
        m_state.windowMode          = EWindowKeyboardMode::NONE;
        m_state.selectedWindow.reset();
        m_state.carriedWindow.reset();
        m_state.windowSourceCardID  = WORKSPACE_INVALID;
        m_state.windowSourceSpecial = false;
        m_state.windowCarryPlacement = SWindowDropPlacement{};
        m_state.windowCarryGhostBox  = {};
        m_state.windowCarryValid     = false;
        m_state.newSpecialTarget     = false;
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

    EWindowKeyboardMode CSelectionController::windowMode() const {
        return m_state.windowMode;
    }

    PHLWINDOW CSelectionController::selectedWindow() const {
        return m_state.selectedWindow.lock();
    }

    PHLWINDOW CSelectionController::carriedWindow() const {
        return m_state.carriedWindow.lock();
    }

    WORKSPACEID CSelectionController::windowSourceCardID() const {
        return m_state.windowSourceCardID;
    }

    bool CSelectionController::windowSourceSpecial() const {
        return m_state.windowSourceSpecial;
    }

    bool CSelectionController::enterWindowMode(const PHLMONITOR& monitor) {
        activePlugin()->layout().recalculateCards(monitor);
        ensureSelection(monitor);

        const SWorkspaceCard* card = m_state.selectedRow == ESelectedRow::SPECIAL ? selectedSpecialCard() : selectedNormalCard();
        if (!card)
            return false;

        const auto& renderer = activePlugin()->workspacePreviewRenderer();
        if (!renderer.sourceMonitorForCard(*card))
            return false;

        const auto  model = renderer.buildCardModelFor(*card, nullptr, true);
        const auto* firstUnit = model.units.empty() ? nullptr : &model.units.front();
        if (!firstUnit)
            return false;

        PHLWINDOW initial = firstUnit->window;
        if (const auto focused = card->workspace ? card->workspace->getLastFocusedWindow() : PHLWINDOW{}; focused) {
            for (const auto& unit : model.units) {
                if (activePlugin()->workspacePreviewRenderer().sameWindowUnit(unit.window, focused)) {
                    initial = unit.window;
                    break;
                }
            }
        }

        m_state.windowMode          = EWindowKeyboardMode::WINDOW;
        m_state.selectedWindow      = initial;
        m_state.carriedWindow.reset();
        m_state.windowSourceCardID  = card->id;
        m_state.windowSourceSpecial = card->special;
        m_state.windowCarryPlacement = SWindowDropPlacement{};
        m_state.windowCarryGhostBox  = {};
        m_state.windowCarryValid     = false;
        m_state.newSpecialTarget     = false;
        activePlugin()->overview().damageHost();
        return true;
    }

    void CSelectionController::leaveWindowMode() {
        m_state.windowMode          = EWindowKeyboardMode::NONE;
        m_state.selectedWindow.reset();
        m_state.carriedWindow.reset();
        m_state.windowSourceCardID  = WORKSPACE_INVALID;
        m_state.windowSourceSpecial = false;
        m_state.windowCarryPlacement = SWindowDropPlacement{};
        m_state.windowCarryGhostBox  = {};
        m_state.windowCarryValid     = false;
        m_state.newSpecialTarget     = false;
        if (m_state.selectedRow == ESelectedRow::NORMAL) {
            if (const auto monitor = activePlugin()->overview().selectedMonitor(); monitor) {
                activePlugin()->layout().recalculateCards(monitor);
                if (const auto* card = selectedNormalCard()) {
                    const auto cardCopy = *card;
                    activateNormalCardIfNative(cardCopy, monitor);
                }
            }
        }
        activePlugin()->overview().damageHost();
    }

    void CSelectionController::closeSelectedWindow(const PHLMONITOR& monitor) {
        if (m_state.windowMode != EWindowKeyboardMode::WINDOW)
            return;

        activePlugin()->layout().recalculateCards(monitor);
        const auto window = m_state.selectedWindow.lock();
        if (!window)
            return;

        activePlugin()->confirmation().openCloseWindowConfirmation(window, monitor);
    }

    void CSelectionController::handleClosedWindow(const PHLWINDOW& window, const PHLMONITOR& monitor) {
        if (m_state.windowMode != EWindowKeyboardMode::WINDOW)
            return;

        activePlugin()->layout().recalculateCards(monitor);
        const SWorkspaceCard* card = m_state.selectedRow == ESelectedRow::SPECIAL ? selectedSpecialCard() : selectedNormalCard();
        const auto&           renderer = activePlugin()->workspacePreviewRenderer();
        if (!card || !renderer.sourceMonitorForCard(*card, monitor)) {
            m_state.selectedWindow.reset();
            return;
        }

        const auto model = renderer.buildCardModelFor(*card, monitor, true);
        int        closedIndex = -1;
        for (size_t i = 0; i < model.units.size(); ++i) {
            if (model.units[i].window && window && renderer.sameWindowUnit(model.units[i].window, window)) {
                closedIndex = static_cast<int>(i);
                break;
            }
        }

        const SPreviewUnit* replacement = nullptr;
        for (size_t offset = 1; offset <= model.units.size(); ++offset) {
            const size_t index = closedIndex >= 0 ? (static_cast<size_t>(closedIndex) + offset) % model.units.size() : offset - 1;
            const auto&  unit  = model.units[index];
            if (!unit.window || (window && renderer.sameWindowUnit(unit.window, window)))
                continue;
            replacement = &unit;
            break;
        }

        m_state.selectedWindow = replacement ? replacement->window : PHLWINDOW{};
        activePlugin()->overview().damageHost();
    }

    bool CSelectionController::pickUpSelectedWindow(const PHLMONITOR& monitor) {
        if (m_state.windowMode != EWindowKeyboardMode::WINDOW)
            return false;

        const auto window = m_state.selectedWindow.lock();
        if (!window)
            return false;

        activePlugin()->layout().recalculateCards(monitor);
        const SWorkspaceCard* card = m_state.selectedRow == ESelectedRow::SPECIAL ? selectedSpecialCard() : selectedNormalCard();
        if (!card)
            return false;

        m_state.windowSourceCardID  = card->id;
        m_state.windowSourceSpecial = card->special;
        m_state.carriedWindow       = window;
        m_state.windowMode          = EWindowKeyboardMode::CARRY;
        m_state.newSpecialTarget    = false;

        const auto positions = carryPositionsForCard(*card, monitor);
        const int  index     = initialCarryPositionIndex(*card, monitor, window, positions);
        if (index >= 0) {
            m_state.windowCarryPlacement = positions[index].placement;
            m_state.windowCarryGhostBox  = positions[index].ghostBox;
            m_state.windowCarryValid     = true;
        } else {
            m_state.windowCarryPlacement = SWindowDropPlacement{};
            m_state.windowCarryGhostBox  = {};
            m_state.windowCarryValid     = false;
        }

        activePlugin()->overview().damageHost();
        return true;
    }

    bool CSelectionController::moveWindowToNewSpecialTarget(const PHLMONITOR& monitor) {
        if (!monitor || (m_state.windowMode != EWindowKeyboardMode::WINDOW && m_state.windowMode != EWindowKeyboardMode::CARRY))
            return false;
        if (activePlugin()->workspaceFilter().applied())
            return false;

        const auto window = m_state.windowMode == EWindowKeyboardMode::CARRY ? m_state.carriedWindow.lock() : m_state.selectedWindow.lock();
        if (!window) {
            if (m_state.windowMode == EWindowKeyboardMode::CARRY)
                leaveWindowMode();
            return false;
        }
        if (activePlugin()->hyprland().windowIsPinned(window))
            return false;

        activePlugin()->layout().recalculateCards(monitor);
        if (m_state.windowMode == EWindowKeyboardMode::WINDOW) {
            const SWorkspaceCard* source = m_state.selectedRow == ESelectedRow::SPECIAL ? selectedSpecialCard() : selectedNormalCard();
            if (!source)
                return false;

            m_state.windowSourceCardID  = source->id;
            m_state.windowSourceSpecial = source->special;
            m_state.selectedWindow      = window;
            m_state.carriedWindow       = window;
            m_state.windowMode          = EWindowKeyboardMode::CARRY;
        }

        m_state.newSpecialTarget     = true;
        m_state.selectedRow          = ESelectedRow::SPECIAL;
        m_state.selectedSpecialID    = WORKSPACE_NEW_SPECIAL;
        m_state.windowCarryPlacement = SWindowDropPlacement{};
        m_state.windowCarryGhostBox  = {};
        m_state.windowCarryValid     = false;

        activePlugin()->layout().invalidate();
        activePlugin()->layout().recalculateCards(monitor);
        if (const auto* specialCard = selectedSpecialCard()) {
            const auto positions = carryPositionsForCard(*specialCard, monitor);
            if (!positions.empty()) {
                m_state.windowCarryPlacement = positions.front().placement;
                m_state.windowCarryGhostBox  = positions.front().ghostBox;
                m_state.windowCarryValid     = true;
            }
        }
        centerSelectedCard();
        activePlugin()->overview().damageHost();
        return true;
    }

    void CSelectionController::cancelWindowCarry(const PHLMONITOR& monitor) {
        if (m_state.windowMode != EWindowKeyboardMode::CARRY)
            return;

        const auto window = m_state.carriedWindow.lock();
        m_state.selectedWindow = window;
        m_state.carriedWindow.reset();
        m_state.windowMode = window ? EWindowKeyboardMode::WINDOW : EWindowKeyboardMode::NONE;
        m_state.windowCarryPlacement = SWindowDropPlacement{};
        m_state.windowCarryGhostBox  = {};
        m_state.windowCarryValid     = false;
        m_state.newSpecialTarget     = false;

        if (m_state.windowSourceSpecial) {
            m_state.selectedRow       = ESelectedRow::SPECIAL;
            m_state.selectedSpecialID = m_state.windowSourceCardID;
        } else {
            m_state.selectedRow      = ESelectedRow::NORMAL;
            m_state.selectedNormalID = m_state.windowSourceCardID;
        }

        activePlugin()->layout().invalidate();
        activePlugin()->layout().recalculateCards(monitor);
        if (m_state.selectedRow == ESelectedRow::NORMAL) {
            if (const auto* sourceCard = selectedNormalCard()) {
                const auto card = *sourceCard;
                activateNormalCardIfNative(card, monitor);
            }
        }
        activePlugin()->layout().invalidate();
        activePlugin()->layout().recalculateCards(monitor);
        centerSelectedCard();
        activePlugin()->overview().damageHost();
    }

    void CSelectionController::moveWindowSelection(const int dx, const int dy, const PHLMONITOR& monitor) {
        if (m_state.windowMode != EWindowKeyboardMode::WINDOW || (dx == 0 && dy == 0))
            return;

        activePlugin()->layout().recalculateCards(monitor);
        const SWorkspaceCard* card = m_state.selectedRow == ESelectedRow::SPECIAL ? selectedSpecialCard() : selectedNormalCard();
        if (!card)
            return;

        const auto& renderer = activePlugin()->workspacePreviewRenderer();
        if (!renderer.sourceMonitorForCard(*card, monitor))
            return;

        const auto          model       = renderer.buildCardModelFor(*card, monitor, true);
        const auto          selected    = m_state.selectedWindow.lock();
        const SPreviewUnit* currentUnit = renderer.unitForWindow(model, selected);

        if (!currentUnit && !model.units.empty()) {
            m_state.selectedWindow = model.units.front().window;
            activePlugin()->overview().damageHost();
            return;
        }

        const Vector2D      origin = currentUnit ? currentUnit->box.middle() : card->box.middle();
        const SPreviewUnit* best   = nullptr;
        double              bestScore = std::numeric_limits<double>::max();
        if (currentUnit) {
            for (const auto& unit : model.units) {
                if (&unit == currentUnit)
                    continue;
                const Vector2D delta = unit.box.middle() - origin;
                const double   primary = delta.x * dx + delta.y * dy;
                if (primary <= 1.0)
                    continue;
                const double perpendicular = std::abs((delta.x * dy) - (delta.y * dx));
                const double score = primary + (perpendicular * 0.75);
                if (score < bestScore) {
                    bestScore = score;
                    best      = &unit;
                }
            }
        }

        if (best) {
            m_state.selectedWindow = best->window;
            activePlugin()->overview().damageHost();
            return;
        }

        const auto* neighbor = neighborWindowCard(*card, origin, dx, dy, monitor);
        if (!neighbor)
            return;

        const SWorkspaceCard targetCard = *neighbor;
        const WORKSPACEID   targetID      = targetCard.id;
        const bool          targetSpecial = targetCard.special;
        if (!renderer.sourceMonitorForCard(targetCard, monitor))
            return;

        const auto neighborModel = renderer.buildCardModelFor(targetCard, monitor, true);
        const int  targetIndex   = windowUnitInDirection(neighborModel.units, origin, dx, dy);
        if (targetIndex < 0)
            return;

        const PHLWINDOW targetWindow = neighborModel.units[static_cast<size_t>(targetIndex)].window;
        if (!targetWindow)
            return;

        m_state.selectedRow = targetSpecial ? ESelectedRow::SPECIAL : ESelectedRow::NORMAL;
        if (targetSpecial)
            m_state.selectedSpecialID = targetID;
        else
            m_state.selectedNormalID = targetID;
        m_state.selectedWindow = targetWindow;

        if (!targetSpecial)
            activateNormalCardIfNative(targetCard, monitor);

        activePlugin()->layout().invalidate();
        activePlugin()->layout().recalculateCards(monitor);
        centerSelectedCard();

        activePlugin()->overview().damageHost();
    }

    void CSelectionController::moveWindowCarrySelection(const int dx, const int dy, const PHLMONITOR& monitor) {
        if (m_state.windowMode != EWindowKeyboardMode::CARRY || (dx == 0 && dy == 0))
            return;

        const auto carried = m_state.carriedWindow.lock();
        if (!carried) {
            leaveWindowMode();
            return;
        }

        activePlugin()->layout().recalculateCards(monitor);
        const SWorkspaceCard* card = m_state.selectedRow == ESelectedRow::SPECIAL ? selectedSpecialCard() : selectedNormalCard();
        if (!card)
            return;

        const auto positions = carryPositionsForCard(*card, monitor);
        if (positions.empty())
            return;

        int index = carryPositionIndex(positions, m_state.windowCarryPlacement, m_state.windowCarryGhostBox);
        if (index < 0)
            index = 0;

        if (!m_state.windowCarryValid || !sameDropPlacement(m_state.windowCarryPlacement, positions[index].placement) || m_state.windowCarryGhostBox.w <= 0.5 ||
            m_state.windowCarryGhostBox.h <= 0.5) {
            m_state.windowCarryPlacement = positions[index].placement;
            m_state.windowCarryGhostBox  = positions[index].ghostBox;
            m_state.windowCarryValid     = true;
        }

        const Vector2D origin    = positions[index].ghostBox.middle();
        const int      nextIndex = carryPositionInDirection(positions, origin, dx, dy, index);
        if (nextIndex >= 0) {
            m_state.windowCarryPlacement = positions[nextIndex].placement;
            m_state.windowCarryGhostBox  = positions[nextIndex].ghostBox;
            m_state.windowCarryValid     = true;
            activePlugin()->overview().damageHost();
            return;
        }

        const auto* neighbor = neighborCarryCard(*card, origin, dx, dy, carried, m_state.windowSourceCardID, m_state.windowSourceSpecial);
        if (!neighbor)
            return;

        const SWorkspaceCard targetCard = *neighbor;
        const WORKSPACEID   targetID        = targetCard.id;
        const bool          targetSpecial   = targetCard.special;
        const auto          targetPositions = carryPositionsForCard(targetCard, monitor);
        if (targetPositions.empty())
            return;

        const int targetIndex = carryPositionInDirection(targetPositions, origin, dx, dy);
        if (targetIndex < 0)
            return;

        const SWindowDropPlacement targetPlacement = targetPositions[targetIndex].placement;
        const CBox                 targetGhostBox  = targetPositions[targetIndex].ghostBox;

        m_state.selectedRow = targetSpecial ? ESelectedRow::SPECIAL : ESelectedRow::NORMAL;
        if (targetSpecial)
            m_state.selectedSpecialID = targetID;
        else
            m_state.selectedNormalID = targetID;

        if (!targetSpecial)
            activateNormalCardIfNative(targetCard, monitor);

        activePlugin()->layout().invalidate();
        activePlugin()->layout().recalculateCards(monitor);
        centerSelectedCard();

        m_state.windowCarryPlacement = targetPlacement;
        m_state.windowCarryGhostBox  = targetGhostBox;
        m_state.windowCarryValid     = true;
        activePlugin()->overview().damageHost();
    }

    bool CSelectionController::windowCarryValid() const {
        return m_state.windowCarryValid;
    }

    const SWindowDropPlacement& CSelectionController::windowCarryPlacement() const {
        return m_state.windowCarryPlacement;
    }

    CBox CSelectionController::windowCarryGhostBox() const {
        if (!m_state.windowCarryValid)
            return m_state.windowCarryGhostBox;

        const SWorkspaceCard* card = m_state.selectedRow == ESelectedRow::SPECIAL ? selectedSpecialCard() : selectedNormalCard();
        if (!card || !activePlugin()->overview().selectedMonitor())
            return m_state.windowCarryGhostBox;

        const auto positions = carryPositionsForCard(*card, activePlugin()->overview().selectedMonitor());
        const int  index     = carryPositionIndex(positions, m_state.windowCarryPlacement, m_state.windowCarryGhostBox);
        return index >= 0 ? positions[index].ghostBox : m_state.windowCarryGhostBox;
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

    bool CSelectionController::dropCarriedWindow(const PHLMONITOR& monitor) {
        if (m_state.windowMode != EWindowKeyboardMode::CARRY)
            return false;

        const auto window = m_state.carriedWindow.lock();
        if (!window) {
            leaveWindowMode();
            return false;
        }

        activePlugin()->layout().recalculateCards(monitor);
        const SWorkspaceCard* card = m_state.selectedRow == ESelectedRow::SPECIAL ? selectedSpecialCard() : selectedNormalCard();
        if (!card)
            return false;

        const auto sourceWorkspace = window->m_workspace;
        const auto targetCard     = *card;
        if (isNewSpecialCard(targetCard)) {
            const auto workspace = moveWindowToNewSpecial(window, monitor);
            if (!workspace)
                return false;

            const auto newID = activePlugin()->workspaces().specialWorkspaceId(workspace);
            if (newID == WORKSPACE_INVALID)
                return false;

            m_state.windowMode           = EWindowKeyboardMode::WINDOW;
            m_state.selectedWindow       = window;
            m_state.carriedWindow.reset();
            m_state.selectedRow          = ESelectedRow::SPECIAL;
            m_state.selectedSpecialID    = newID;
            m_state.windowSourceCardID   = newID;
            m_state.windowSourceSpecial  = true;
            m_state.windowCarryPlacement = SWindowDropPlacement{};
            m_state.windowCarryGhostBox  = {};
            m_state.windowCarryValid     = false;
            m_state.newSpecialTarget     = false;

            refreshAfterWindowChange(monitor, sourceWorkspace, workspace);
            activePlugin()->animations().startSpecialCardAppearance(newID, activePlugin()->overview().hostMonitor());
            centerSelectedCard();
            activePlugin()->overview().damageHost();
            return true;
        }

        const bool sameSourceCard = sameCardIdentity(targetCard, m_state.windowSourceCardID, m_state.windowSourceSpecial);
        const bool placementValid = m_state.windowCarryValid;
        const auto placement      = m_state.windowCarryPlacement;
        bool       dropped        = false;

        if (sameSourceCard && (activePlugin()->hyprland().windowIsPinned(window) || window->isFloating()))
            dropped = true; // Pinned and floating windows cannot be repositioned by keyboard carry; accept the no-op drop.
        else if (sameSourceCard && placementValid && placement.mode == SWindowDropPlacement::EMode::DEFAULT)
            dropped = true; // Dropping on the source workspace background keeps the window where it is.
        else if (sameSourceCard && placementValid && placement.mode == SWindowDropPlacement::EMode::TILE) {
            const auto swapWindow = placement.swapWindow.lock();
            if (!swapWindow || activePlugin()->workspacePreviewRenderer().sameWindowUnit(swapWindow, window))
                dropped = true; // Dropping back on its own tile is a no-op.
            else
                dropped = dropWindowOnCard(targetCard, window, m_state.windowSourceCardID, m_state.windowSourceSpecial, monitor, nullptr, nullptr, nullptr, &placement);
        } else
            dropped = dropWindowOnCard(targetCard, window, m_state.windowSourceCardID, m_state.windowSourceSpecial, monitor, nullptr, nullptr, nullptr,
                                       placementValid ? &placement : nullptr);
        if (!dropped)
            return false;

        m_state.newSpecialTarget = false;
        if (!targetCard.special) {
            activePlugin()->layout().invalidate();
            activePlugin()->layout().recalculateCards(monitor);
            if (const auto* droppedCard = selectedNormalCard()) {
                const auto cardCopy = *droppedCard;
                activateNormalCardIfNative(cardCopy, monitor);
            }
        }

        m_state.windowMode           = EWindowKeyboardMode::WINDOW;
        m_state.selectedWindow       = window;
        m_state.carriedWindow.reset();
        m_state.windowSourceCardID   = targetCard.id;
        m_state.windowSourceSpecial  = targetCard.special;
        m_state.windowCarryPlacement = SWindowDropPlacement{};
        m_state.windowCarryGhostBox  = {};
        m_state.windowCarryValid     = false;
        refreshAfterWindowChange(monitor, sourceWorkspace, window->m_workspace);
        return true;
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
