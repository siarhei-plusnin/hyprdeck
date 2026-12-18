#include "overview.hpp"

#include "confirmation.hpp"
#include "config.hpp"
#include "layout.hpp"
#include "naming.hpp"
#include "plugin.hpp"
#include "rendering.hpp"
#include "shortcuts.hpp"
#include "runtime_types.hpp"
#include "workspace_filter.hpp"
#include "workspaces.hpp"

#include <output/Monitor.hpp>
#include <render/Renderer.hpp>

#include <algorithm>
#include <cmath>

namespace hyprdeck {
    namespace {

        // Hidden-workspace clients need frame callbacks to commit resized previews. Keep refreshing
        // affected workspaces briefly: stop after geometry has matched for the settle period, or at
        // the budget cap even if a client never matches its layout box.
        constexpr double PREVIEW_REFRESH_BUDGET_MS = 800.0;
        constexpr double PREVIEW_REFRESH_SETTLE_MS = 350.0;

        int framesForDuration(const PHLMONITOR& monitor, const double milliseconds) {
            const double refreshRate = monitor && monitor->m_refreshRate > 0.0F ? monitor->m_refreshRate : 60.0;
            return std::max(1, static_cast<int>(std::lround((refreshRate * milliseconds) / 1000.0)));
        }

        void resetInteractionState() {
            activePlugin()->overviewPointer().resetState();
            activePlugin()->naming().resetPromptState();
            activePlugin()->workspaceFilter().resetPromptState();
            activePlugin()->confirmation().resetState();
            activePlugin()->shortcuts().resetState();
        }

        void resetSelectionState() {
            activePlugin()->selection().resetState();
        }

    } // namespace

    bool COverviewController::active() const {
        return m_session.active;
    }

    bool COverviewController::rendering() const {
        return m_session.rendering;
    }

    MONITORID COverviewController::hostMonitorID() const {
        return m_session.hostMonitorID;
    }

    MONITORID COverviewController::selectedMonitorID() const {
        return m_session.selectedMonitorID;
    }

    PHLMONITOR COverviewController::hostMonitor() const {
        if (m_session.hostMonitorID == MONITOR_INVALID)
            return nullptr;

        return activePlugin()->hyprland().monitorFromID(m_session.hostMonitorID);
    }

    PHLMONITOR COverviewController::selectedMonitor() const {
        if (m_session.selectedMonitorID == MONITOR_INVALID)
            return nullptr;

        return activePlugin()->hyprland().monitorFromID(m_session.selectedMonitorID);
    }

    double COverviewController::zoom() const {
        return m_session.zoom;
    }

    void COverviewController::setZoom(const double value) {
        m_session.zoom = std::clamp(value, MIN_ZOOM, MAX_ZOOM);
    }

    void COverviewController::damageHost() const {
        activePlugin()->hyprland().damageMonitor(hostMonitor());
    }

    std::vector<PHLWORKSPACE> COverviewController::previewRefreshWorkspaces() const {
        std::vector<PHLWORKSPACE> workspaces;
        workspaces.reserve(m_session.previewRefreshWorkspaces.size());
        for (const auto& workspace : m_session.previewRefreshWorkspaces) {
            if (const auto locked = workspace.lock())
                workspaces.push_back(locked);
        }
        return workspaces;
    }

    void COverviewController::requestPreviewRefresh(const PHLWORKSPACE& first, const PHLWORKSPACE& second) {
        if (!m_session.rendering)
            return;

        auto& refreshWorkspaces = m_session.previewRefreshWorkspaces;
        if (m_session.previewRefreshFramesRemaining <= 0)
            refreshWorkspaces.clear();
        else
            std::erase_if(refreshWorkspaces, [](const auto& workspace) { return workspace.expired(); });
        const auto addWorkspace = [&](const PHLWORKSPACE& workspace) {
            if (!workspace)
                return;
            if (std::ranges::any_of(refreshWorkspaces, [&](const auto& existing) { return existing.lock() == workspace; }))
                return;
            refreshWorkspaces.emplace_back(workspace);
        };
        addWorkspace(first);
        addWorkspace(second);

        auto&      hyprland   = activePlugin()->hyprland();
        const auto workspaces = previewRefreshWorkspaces();
        hyprland.unsuspendPreviewWindows(workspaces);
        hyprland.sendPreviewFrameEvents(workspaces);
        m_session.previewRefreshSettledFrames   = 0;
        m_session.previewRefreshFramesRemaining = framesForDuration(hostMonitor(), PREVIEW_REFRESH_BUDGET_MS);

        if (const auto host = hostMonitor()) {
            hyprland.damageMonitor(host);
            hyprland.scheduleAnimationFrame(host);
        }
    }

    void COverviewController::finishClose(const PHLMONITOR& monitor) {
        m_session.active                        = false;
        m_session.rendering                     = false;
        m_session.closing                       = false;
        m_session.hostMonitorID                 = MONITOR_INVALID;
        m_session.selectedMonitorID             = MONITOR_INVALID;
        m_session.previewRefreshFramesRemaining = 0;
        m_session.previewRefreshSettledFrames   = 0;
        m_session.previewRefreshWorkspaces.clear();
        activePlugin()->layout().clearCards();
        activePlugin()->layout().invalidate();
        resetSelectionState();
        activePlugin()->hyprland().restoreWindowSuspension();

        if (monitor)
            activePlugin()->hyprland().damageMonitor(monitor);
    }

    bool COverviewController::prepareWorkspaceCommit() {
        if (!m_session.active || !m_session.rendering)
            return false;

        // Stop intercepting Hyprland's focus-induced pointer update so navigation can complete.
        m_session.active = false;
        resetInteractionState();
        return true;
    }

    void COverviewController::close(const bool instant) {
        if (!m_session.rendering)
            return;

        const auto monitor = hostMonitor();

        m_session.active  = false;
        m_session.closing = true;
        resetInteractionState();

        if (monitor) {
            activePlugin()->hyprland().damageMonitor(monitor);
            activePlugin()->hyprland().scheduleAnimationFrame(monitor);
        }

        if (instant || !monitor || !activePlugin()->animations().startOverviewClose(monitor))
            finishClose(monitor);
    }

    void COverviewController::open() {
        const auto monitor = activePlugin()->hyprland().activeMonitor();
        if (!monitor)
            return;

        openOn(monitor);
    }

    void COverviewController::openOn(const PHLMONITOR& monitor) {
        if (!monitor)
            return;

        if (m_session.rendering)
            close(true);

        activePlugin()->animations().reset();

        if (!m_session.zoomInitialized) {
            m_session.zoom            = activePlugin()->config().defaultZoom();
            m_session.zoomInitialized = true;
        }

        m_session.active    = true;
        m_session.rendering = true;
        m_session.closing   = false;
        activePlugin()->layout().setResetCamera(true);
        m_session.hostMonitorID     = monitor->m_id;
        m_session.selectedMonitorID = monitor->m_id;
        activePlugin()->selection().setActiveSelection(activePlugin()->workspaces().activeNormalWorkspaceID(monitor),
                                                       activePlugin()->workspaces().activeSpecialWorkspaceID(monitor));
        resetInteractionState();
        activePlugin()->layout().invalidate();

        activePlugin()->layout().recalculateCards(monitor);
        activePlugin()->animations().startOverviewOpen(monitor);
        activePlugin()->hyprland().damageMonitor(monitor);
        activePlugin()->hyprland().scheduleAnimationFrame(monitor);
    }

    void COverviewController::selectMonitor(const PHLMONITOR& monitor) {
        if (!m_session.active || !monitor || monitor->m_id == m_session.selectedMonitorID)
            return;

        const auto monitors = activePlugin()->hyprland().monitors();
        const auto found    = std::ranges::find_if(monitors, [&](const auto& candidate) { return candidate && candidate->m_id == monitor->m_id; });
        if (found == monitors.end())
            return;

        activePlugin()->animations().reset();
        activePlugin()->overviewPointer().resetState();
        m_session.selectedMonitorID = monitor->m_id;
        activePlugin()->selection().setLastActiveNormalID(activePlugin()->workspaces().activeNormalWorkspaceID(monitor));
        activePlugin()->selection().setLastActiveSpecialID(activePlugin()->workspaces().activeSpecialWorkspaceID(monitor));
        activePlugin()->layout().setResetCamera(false);
        activePlugin()->layout().invalidate();
        activePlugin()->layout().recalculateCards(monitor);

        activePlugin()->selection().centerSelectedCard();

        damageHost();
    }

    void COverviewController::cycleMonitor(const int direction) {
        const auto monitors = activePlugin()->hyprland().monitors();
        if (monitors.size() < 2)
            return;

        const auto current = std::ranges::find_if(monitors, [&](const auto& monitor) { return monitor && monitor->m_id == m_session.selectedMonitorID; });
        const auto index   = current == monitors.end() ? 0 : static_cast<int>(std::distance(monitors.begin(), current));
        const auto count   = static_cast<int>(monitors.size());
        selectMonitor(monitors[(index + (direction < 0 ? -1 : 1) + count) % count]);
    }

    void COverviewController::handleStateChanged() {
        if (!m_session.rendering)
            return;

        const auto host = hostMonitor();
        if (!host) {
            finishClose(nullptr);
            return;
        }

        if (!selectedMonitor())
            selectMonitor(host);

        activePlugin()->layout().invalidate();
        activePlugin()->hyprland().damageMonitor(host);
    }

    void COverviewController::handleMonitorRemoved(const PHLMONITOR& monitor) {
        if (!monitor || !m_session.rendering)
            return;

        if (monitor->m_id == m_session.hostMonitorID) {
            resetInteractionState();
            activePlugin()->animations().reset();
            finishClose(monitor);
            return;
        }

        if (monitor->m_id != m_session.selectedMonitorID)
            return;

        resetInteractionState();
        const auto host = hostMonitor();
        if (host)
            selectMonitor(host);
        else if (const auto monitors = activePlugin()->hyprland().monitors(); !monitors.empty())
            selectMonitor(monitors.front());
    }

    void COverviewController::handleRenderStage(const Event::SRenderStageEvent& event) {
        if (!m_session.rendering || event.stage != RENDER_LAST_MOMENT || !event.context)
            return;

        const auto renderMonitor = event.monitor;
        const auto host          = hostMonitor();
        if (!renderMonitor || !host)
            return;

        if (renderMonitor->m_id != host->m_id) {
            if (m_session.active)
                activePlugin()->hyprland().damageMonitor(host);
            return;
        }

        activePlugin()->animations().update(renderMonitor);
        const bool dragScrolling = activePlugin()->overviewPointer().updateDragScrollFrame();
        activePlugin()->renderer().renderOverview(renderMonitor);
        if (m_session.active)
            activePlugin()->hyprland().renderSoftwareCursor(event.context->get(), renderMonitor);

        if (m_session.closing && !activePlugin()->animations().overviewAnimating()) {
            finishClose(renderMonitor);
            return;
        }

        const auto mode            = activePlugin()->inputRouter().activeInputMode();
        const bool refreshPreviews = m_session.previewRefreshFramesRemaining > 0;
        if (activePlugin()->animations().active() || refreshPreviews || dragScrolling) {
            if (refreshPreviews) {
                --m_session.previewRefreshFramesRemaining;
                const auto workspaces = previewRefreshWorkspaces();
                auto&      hyprland   = activePlugin()->hyprland();
                hyprland.sendPreviewFrameEvents(workspaces);
                bool refreshDone = m_session.previewRefreshFramesRemaining <= 0;
                if (hyprland.previewWorkspacesNeedRefresh(workspaces)) {
                    m_session.previewRefreshSettledFrames = 0;
                } else if (++m_session.previewRefreshSettledFrames >= framesForDuration(renderMonitor, PREVIEW_REFRESH_SETTLE_MS)) {
                    refreshDone = true;
                }
                if (refreshDone) {
                    m_session.previewRefreshFramesRemaining = 0;
                    m_session.previewRefreshSettledFrames   = 0;
                    m_session.previewRefreshWorkspaces.clear();
                }
            }
            activePlugin()->hyprland().damageMonitor(renderMonitor);
            activePlugin()->hyprland().scheduleAnimationFrame(renderMonitor);
        } else if (mode == EInputMode::NAMING || mode == EInputMode::FILTER || mode == EInputMode::SHORTCUTS)
            activePlugin()->hyprland().damageMonitor(renderMonitor);
    }

    SDispatchResult COverviewController::toggle(std::string) {
        const auto requestedMonitor = activePlugin()->hyprland().activeMonitor();
        if (m_session.active && requestedMonitor && requestedMonitor->m_id == m_session.hostMonitorID)
            close();
        else if (requestedMonitor)
            openOn(requestedMonitor);

        return SDispatchResult{.passEvent = false, .success = true};
    }

    SDispatchResult COverviewController::openOverview(std::string) {
        const auto requestedMonitor = activePlugin()->hyprland().activeMonitor();
        if (requestedMonitor && !(m_session.active && m_session.hostMonitorID == requestedMonitor->m_id))
            openOn(requestedMonitor);

        return SDispatchResult{.passEvent = false, .success = true};
    }

    SDispatchResult COverviewController::closeOverview(std::string) {
        if (m_session.rendering && !m_session.closing)
            close();

        return SDispatchResult{.passEvent = false, .success = true};
    }

    int COverviewController::luaToggle(lua_State*) {
        toggle("");
        return 0;
    }

    int COverviewController::luaOpen(lua_State*) {
        openOverview("");
        return 0;
    }

    int COverviewController::luaClose(lua_State*) {
        closeOverview("");
        return 0;
    }

} // namespace hyprdeck
