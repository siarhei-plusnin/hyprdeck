#include "rendering.hpp"

#include "colors.hpp"
#include "confirmation.hpp"
#include "config.hpp"
#include "layout.hpp"
#include "monitor_selector.hpp"
#include "naming.hpp"
#include "plugin.hpp"
#include "shortcuts.hpp"
#include "workspace_filter.hpp"
#include "workspace_preview_renderer.hpp"

#include <output/Monitor.hpp>

#include <algorithm>
#include <unordered_map>
#include <vector>

namespace hyprdeck {
    namespace {

        bool cardVisible(const std::vector<SWorkspaceCard>& cards, const WORKSPACEID id) {
            return std::ranges::any_of(cards, [&](const auto& card) { return card.id == id; });
        }

    } // namespace

    void COverviewRenderer::renderOverview(const PHLMONITOR& monitor) {
        const auto selectedMonitor = activePlugin()->overview().selectedMonitor();
        if (!selectedMonitor)
            return;

        activePlugin()->layout().recalculateCards(selectedMonitor);

        const auto viewSize     = monitor->m_transformedSize;
        const auto hostSnapshot = activePlugin()->workspacePreviewRenderer().buildSnapshot(monitor);
        if (!activePlugin()->config().activeWorkspaceBackground())
            activePlugin()->workspacePreviewRenderer().renderEmptyWorkspaceBackground(monitor, hostSnapshot);

        std::unordered_map<MONITORID, SWorkspacePreviewSnapshot> snapshots;
        const auto                                               snapshotFor = [&](const PHLMONITOR& sourceMonitor) -> const SWorkspacePreviewSnapshot& {
            if (sourceMonitor->m_id == monitor->m_id)
                return hostSnapshot;

            const auto [entry, inserted] = snapshots.try_emplace(sourceMonitor->m_id);
            if (inserted)
                entry->second = activePlugin()->workspacePreviewRenderer().buildSnapshot(sourceMonitor);
            return entry->second;
        };

        const auto sourceFor = [&](const SWorkspaceCard& card) {
            return activePlugin()->workspacePreviewRenderer().sourceMonitorForCard(card, selectedMonitor);
        };

        auto& renderServices = activePlugin()->renderServices();
        auto& animations     = activePlugin()->animations();

        renderServices.pushOpacity(animations.overviewOpacity());
        activePlugin()->renderServices().addRect(CBox{0, 0, viewSize.x, viewSize.y}, colors::overviewScrim());

        for (const auto& card : activePlugin()->layout().cards()) {
            const auto sourceMonitor = sourceFor(card);
            activePlugin()->workspacePreviewRenderer().renderCard(card, sourceMonitor, selectedMonitor, snapshotFor(sourceMonitor));
        }

        for (auto card : activePlugin()->layout().specialCards()) {
            const auto opacity = animations.specialCardOpacity(card.id);
            if (opacity <= 0.001F)
                continue;

            renderServices.pushOpacity(opacity);
            const auto sourceMonitor = sourceFor(card);
            activePlugin()->workspacePreviewRenderer().renderCard(card, sourceMonitor, selectedMonitor, snapshotFor(sourceMonitor));
            renderServices.popOpacity();
        }

        SWorkspaceCard closingCard;
        float          closingOpacity = 1.0F;
        if (animations.closingSpecialCard(closingCard, closingOpacity) && !cardVisible(activePlugin()->layout().specialCards(), closingCard.id)) {
            renderServices.pushOpacity(closingOpacity);
            const auto sourceMonitor = sourceFor(closingCard);
            activePlugin()->workspacePreviewRenderer().renderCard(closingCard, sourceMonitor, selectedMonitor, snapshotFor(sourceMonitor));
            renderServices.popOpacity();
        }

        const auto findCard = [&](const WORKSPACEID id, const bool special) -> const SWorkspaceCard* {
            const auto& cards = special ? activePlugin()->layout().specialCards() : activePlugin()->layout().cards();
            for (const auto& card : cards) {
                if (card.id == id)
                    return &card;
            }
            return nullptr;
        };

        const auto& windowDrag = activePlugin()->overviewPointer().windowDrag();
        if (windowDrag.active && windowDrag.targetValid) {
            if (const auto* target = findCard(windowDrag.targetCardID, windowDrag.targetCardSpecial))
                renderServices.addOutline(renderServices.expandedBox(target->box, 6.0), 3.0, colors::accentOpaque());
        }
        const auto& specialDrag = activePlugin()->overviewPointer().specialDrag();
        if (specialDrag.active && specialDrag.targetID != WORKSPACE_INVALID) {
            if (const auto* target = findCard(specialDrag.targetID, true))
                renderServices.addOutline(renderServices.expandedBox(target->box, 6.0), 3.0, colors::accentOpaque());
        }

        if (activePlugin()->selection().windowMode() == EWindowKeyboardMode::CARRY) {
            if (const auto carried = activePlugin()->selection().carriedWindow(); carried) {
                if (activePlugin()->selection().windowCarryValid()) {
                    const auto ghostBox = activePlugin()->selection().windowCarryGhostBox();
                    if (ghostBox.w > 1.0 && ghostBox.h > 1.0)
                        activePlugin()->workspacePreviewRenderer().renderDropGhost(carried, ghostBox);
                } else {
                    const bool special = activePlugin()->selection().selectedRow() == ESelectedRow::SPECIAL;
                    const WORKSPACEID id = special ? activePlugin()->selection().selectedSpecialID() : activePlugin()->selection().selectedNormalID();
                    if (const auto* target = findCard(id, special); target && activePlugin()->selection().canDropWindowOnCard(*target, carried,
                                                                                                                             activePlugin()->selection().windowSourceCardID(),
                                                                                                                             activePlugin()->selection().windowSourceSpecial()))
                        renderServices.addOutline(renderServices.expandedBox(target->box, 6.0), 3.0, colors::accentOpaque());
                }
            }
        }

        if (windowDrag.active) {
            if (const auto window = windowDrag.window.lock(); window) {
                if (windowDrag.targetValid && windowDrag.dropGhostBox.w > 1.0 && windowDrag.dropGhostBox.h > 1.0)
                    activePlugin()->workspacePreviewRenderer().renderDropGhost(window, windowDrag.dropGhostBox);

                double ghostW = std::clamp(windowDrag.sourceUnitBox.w * 0.7, 110.0, 300.0);
                double aspect = windowDrag.sourceUnitBox.h / std::max(1.0, windowDrag.sourceUnitBox.w);
                double ghostH = ghostW * aspect;
                if (ghostH > 210.0) {
                    ghostH = 210.0;
                    ghostW = ghostH / std::max(0.01, aspect);
                }
                const CBox ghostBox{windowDrag.pointerCurrent.x - ghostW / 2.0, windowDrag.pointerCurrent.y - ghostH / 2.0, ghostW, ghostH};
                activePlugin()->workspacePreviewRenderer().renderWindowGhost(window, ghostBox);
            }
        }

        activePlugin()->monitorSelector().render(monitor);
        activePlugin()->workspaceFilter().render(monitor);
        activePlugin()->shortcuts().renderFooter(monitor);
        activePlugin()->naming().render(monitor);
        activePlugin()->confirmation().render(monitor);
        activePlugin()->shortcuts().renderMenu(monitor);
        renderServices.popOpacity();

        activePlugin()->workspacePreviewRenderer().renderOverlayLayers(monitor, hostSnapshot);
    }

    void COverviewRenderer::clearCache() {
        activePlugin()->renderServices().clearTextTextureCache();
    }

} // namespace hyprdeck
