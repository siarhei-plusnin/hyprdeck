#include "hyprland_facade.hpp"

#include <desktop/state/FocusState.hpp>
#include <desktop/state/GlobalWindowController.hpp>
#include <desktop/state/ViewState.hpp>
#include <desktop/history/WorkspaceHistoryTracker.hpp>
#include <desktop/view/window/Window.hpp>
#include <config/shared/actions/ConfigActions.hpp>
#include <config/supplementary/propRefresher/PropRefresher.hpp>
#include <devices/IKeyboard.hpp>
#include <event/EventBus.hpp>
#include <hyprutils/memory/UniquePtr.hpp>
#include <ipc/s2/S2.hpp>
#include <layout/LayoutManager.hpp>
#include <layout/algorithm/Algorithm.hpp>
#include <layout/space/Space.hpp>
#include <layout/target/Target.hpp>
#include <managers/SeatManager.hpp>
#include <managers/eventLoop/EventLoopManager.hpp>
#include <managers/eventLoop/EventLoopTimer.hpp>
#include <managers/input/InputManager.hpp>
#include <output/Monitor.hpp>
#include <pointer/PointerManager.hpp>
#include <render/Renderer.hpp>
#include <state/MonitorState.hpp>
#include <state/WorkspacePlacementController.hpp>
#include <state/WorkspaceState.hpp>
#include <state/workspace/LifecyclePolicyAdapter.hpp>
#include <workspace/HLWorkspace.hpp>

#include <algorithm>
#include <cmath>

using Hyprutils::Memory::makeUnique;

namespace hyprdeck {
    namespace {

        const std::vector<PHLWINDOW>& emptyWindows() {
            static const std::vector<PHLWINDOW> EMPTY;
            return EMPTY;
        }

        bool workspaceInList(const PHLWORKSPACE& workspace, const std::vector<PHLWORKSPACE>& workspaces) {
            return workspace && std::ranges::any_of(workspaces, [&workspace](const auto& candidate) { return candidate == workspace; });
        }

        void applyModifiers(SKeyboardModifiers& modifiers, const Input::ModifierMask activeModifiers) {
            modifiers.ctrl  = modifiers.ctrl || static_cast<bool>(activeModifiers & Input::HL_MODIFIER_CTRL);
            modifiers.shift = modifiers.shift || static_cast<bool>(activeModifiers & Input::HL_MODIFIER_SHIFT);
            modifiers.super = modifiers.super || static_cast<bool>(activeModifiers & Input::HL_MODIFIER_META);
            modifiers.alt   = modifiers.alt || static_cast<bool>(activeModifiers & Input::HL_MODIFIER_ALT);
        }

    } // namespace

    PHLMONITOR CHyprlandFacade::monitorFromID(const MONITORID monitorID) const {
        return State::monitorState() ? State::monitorState()->query().id(monitorID).run() : nullptr;
    }

    PHLMONITOR CHyprlandFacade::monitorFromCursor() const {
        return State::monitorState() ? State::monitorState()->query().vec(mouseCoords()).run() : nullptr;
    }

    PHLMONITOR CHyprlandFacade::activeMonitor() const {
        if (const auto focusMonitor = Desktop::focusState() ? Desktop::focusState()->monitor() : nullptr; focusMonitor)
            return focusMonitor;

        return monitorFromCursor();
    }

    PHLMONITOR CHyprlandFacade::renderMonitor() const {
        return g_pHyprRenderer ? g_pHyprRenderer->context().m_data.pMonitor.lock() : nullptr;
    }

    std::vector<PHLMONITOR> CHyprlandFacade::monitors() const {
        if (!State::monitorState())
            return {};

        std::vector<PHLMONITOR> monitors;
        for (const auto& monitor : State::monitorState()->monitors()) {
            if (monitor && !monitor->m_mirrorOf.lock())
                monitors.push_back(monitor);
        }

        return monitors;
    }

    void CHyprlandFacade::damageMonitor(const PHLMONITOR& monitor) const {
        if (g_pHyprRenderer && monitor)
            g_pHyprRenderer->damageMonitor(monitor);
    }

    void CHyprlandFacade::scheduleAnimationFrame(const PHLMONITOR& monitor) const {
        if (monitor)
            monitor->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
    }

    void CHyprlandFacade::unsuspendPreviewWindows(const std::vector<PHLWORKSPACE>& workspaces) const {
        for (const auto& window : windows()) {
            if (window && window->mapped() && !window->isHidden() && workspaceInList(window->m_workspace, workspaces))
                window->setSuspended(false);
        }
    }

    void CHyprlandFacade::sendPreviewFrameEvents(const std::vector<PHLWORKSPACE>& workspaces) const {
        if (!g_pHyprRenderer)
            return;

        const auto now = Time::steadyNow();
        for (const auto& workspace : workspaces) {
            if (!workspace)
                continue;
            if (const auto monitor = workspace->m_monitor.lock())
                g_pHyprRenderer->sendFrameEventsToWorkspace(monitor, workspace, now);
        }
    }

    bool CHyprlandFacade::previewWorkspacesNeedRefresh(const std::vector<PHLWORKSPACE>& workspaces) const {
        for (const auto& window : windows()) {
            if (!window || !window->mapped() || window->isHidden() || !workspaceInList(window->m_workspace, workspaces))
                continue;

            const auto box = window->layoutBox();
            if (box.w <= 0.5 || box.h <= 0.5)
                continue;

            const auto surface = window->wlSurface() ? window->wlSurface()->resource() : nullptr;
            if (!surface || !surface->m_current.texture)
                continue;

            Vector2D logicalSize = surface->m_current.size;
            if (logicalSize.x <= 0.5 || logicalSize.y <= 0.5) {
                logicalSize = surface->m_current.bufferSize;
                if (surface->m_current.transform % 2 == 1)
                    std::swap(logicalSize.x, logicalSize.y);
                logicalSize = logicalSize / std::max(1, surface->m_current.scale);
            }
            if (logicalSize.x <= 0.5 || logicalSize.y <= 0.5)
                continue;

            const double layoutAspect  = box.w / box.h;
            const double surfaceAspect = logicalSize.x / logicalSize.y;
            if (std::abs(layoutAspect - surfaceAspect) > std::max(layoutAspect, surfaceAspect) * 0.02)
                return true;
        }

        return false;
    }

    void CHyprlandFacade::restoreWindowSuspension() const {
        if (Desktop::globalWindowController())
            Desktop::globalWindowController()->updateSuspendedStates();
    }

    void CHyprlandFacade::renderSoftwareCursor(Render::CRenderContext& context, const PHLMONITOR& monitor) const {
        if (!Pointer::mgr() || !monitor || !g_pHyprRenderer || !g_pHyprRenderer->shouldRenderCursor())
            return;

        if (Pointer::mgr()->hasVisibleHWCursor(monitor))
            return;

        // Hyprland already sent a frame during its own cursor pass; avoid a duplicate feedback frame.
        const bool blockedSurfaceFeedback = context.m_blockSurfaceFeedback;
        context.m_blockSurfaceFeedback    = true;
        Pointer::mgr()->renderSoftwareCursorsFor(context, monitor, Time::steadyNow(), context.m_data.damage);
        context.m_blockSurfaceFeedback = blockedSurfaceFeedback;
    }

    void CHyprlandFacade::revealCursorOnMotion(const PHLMONITOR& fallbackMonitor) const {
        if (!g_pInputManager || !g_pHyprRenderer || g_pHyprRenderer->shouldRenderCursor())
            return;

        // Hyprland resets this after mouseMoveUnified() returns, so its own unhide listener still sees the stale idle time during the event.
        g_pInputManager->m_lastCursorMovement.reset();
        g_pHyprRenderer->ensureCursorRenderingMode();

        if (!g_pHyprRenderer->shouldRenderCursor()) {
            g_pHyprRenderer->setCursorHidden(false);
            if (!g_pHyprRenderer->shouldRenderCursor())
                g_pHyprRenderer->setCursorFromName("left_ptr", true);
        }

        const auto pointerMonitor = monitorFromCursor();
        damageMonitor(pointerMonitor ? pointerMonitor : fallbackMonitor);
    }

    void CHyprlandFacade::refreshPointerFocus() const {
        if (g_pInputManager)
            g_pInputManager->simulateMouseMovement();
    }

    bool CHyprlandFacade::windowIsPinned(const PHLWINDOW& window) const {
        return window && static_cast<bool>(window->m_state & Desktop::View::WINDOW_STATE_PINNED);
    }

    Vector2D CHyprlandFacade::mouseCoords() const {
        return g_pInputManager ? g_pInputManager->getMouseCoordsInternal() : Vector2D{};
    }

    const std::vector<PHLWINDOW>& CHyprlandFacade::windows() const {
        return Desktop::viewState() ? Desktop::viewState()->windows() : emptyWindows();
    }

    std::vector<PHLWORKSPACE> CHyprlandFacade::workspacesCopy() const {
        return State::workspaceState() ? State::workspaceState()->workspacesCopy() : std::vector<PHLWORKSPACE>{};
    }

    PHLWORKSPACE CHyprlandFacade::numberedWorkspaceByID(const WORKSPACEID id) const {
        if (!State::workspaceState() || id <= 0)
            return nullptr;

        return State::workspaceState()->query().numbered(Workspace::SWorkspaceNumberedID{static_cast<Workspace::WorkspaceIDContainer>(id)}).run();
    }

    PHLWORKSPACE CHyprlandFacade::workspaceByAddress(const std::string& address) const {
        return State::workspaceState() ? State::workspaceState()->query().address(address).run() : nullptr;
    }

    PHLWORKSPACE CHyprlandFacade::createNumberedWorkspace(const WORKSPACEID id, const PHLMONITOR& monitor, const std::string& displayName, const bool isEmpty) const {
        if (!State::workspaceState() || !monitor || id <= 0)
            return nullptr;

        return State::workspaceState()->createNumbered(Workspace::SWorkspaceNumberedID{static_cast<Workspace::WorkspaceIDContainer>(id)}, monitor, displayName, isEmpty);
    }

    PHLWORKSPACE CHyprlandFacade::createSpecialWorkspace(const std::string& address, const PHLMONITOR& monitor, const bool isEmpty) const {
        return State::workspaceState() && monitor ? State::workspaceState()->createSpecial(address, monitor, isEmpty) : nullptr;
    }

    bool CHyprlandFacade::renameSpecialWorkspace(const PHLWORKSPACE& workspace, const std::string& address) const {
        if (!workspace || workspace->type() != Workspace::eWorkspaceType::SPECIAL || !address.starts_with("special:") || address.size() <= 8)
            return false;

        if (const auto existing = workspaceByAddress(address); existing && existing != workspace)
            return false;

        if (workspace->addressableName() == address)
            return true;

        const State::Workspace::SWorkspaceIdentity oldIdentity{workspace->id(), workspace->addressableName(), workspace->type()};
        auto                                       newAddress = address;
        auto                                       newName    = address;

        // Hyprland 0.57's rename() rejects specials. These getters reference mutable CHLWorkspace strings.
        // Update both names in place so the workspace, layout tree, targets, groups, and focus remain intact.
        const_cast<std::string&>(workspace->addressableName()).swap(newAddress);
        const_cast<std::string&>(workspace->displayName()).swap(newName);

        State::Workspace::workspaceIdentityChanged(oldIdentity, {workspace->id(), workspace->addressableName(), workspace->type()});
        Desktop::History::workspaceTracker()->workspaceIdentityChanged(workspace);

        for (const auto& window : windows()) {
            if (window && window->m_workspace == workspace)
                window->syncInitialWorkspaceToken(workspace);
        }

        Config::Supplementary::refresher()->scheduleRefresh(Config::Supplementary::REFRESH_WINDOW_STATES | Config::Supplementary::REFRESH_LAYOUTS);
        if (IPC::Socket2::sock())
            IPC::Socket2::sock()->postEvent({.event = "renameworkspace", .data = workspace->addressableName() + "," + workspace->displayName()});
        workspace->m_events.renamed.emit();
        Event::bus()->m_events.workspace.renamed.emit(workspace);
        return true;
    }

    void CHyprlandFacade::moveWorkspaceToMonitor(const PHLWORKSPACE& workspace, const PHLMONITOR& monitor) const {
        if (workspace && monitor && State::workspacePlacementController())
            State::workspacePlacementController()->moveWorkspaceToMonitor(workspace, monitor, true);
    }

    void CHyprlandFacade::focusMonitor(const PHLMONITOR& monitor) const {
        if (monitor)
            static_cast<void>(Config::Actions::focusMonitor(monitor));
    }


    bool CHyprlandFacade::moveWindowUnitToWorkspace(const PHLWINDOW& window, const PHLWORKSPACE& workspace) const {
        if (!window || !workspace || windowIsPinned(window) || window->m_workspace == workspace)
            return false;

        if (!Config::Actions::moveToWorkspace(workspace, true, window).has_value())
            return false;

        if (const auto monitor = workspace->m_monitor.lock()) {
            if (monitor->m_activeWorkspace == workspace || monitor->m_activeSpecialWorkspace == workspace)
                static_cast<void>(Config::Actions::focus(window));
            if (g_layoutManager)
                g_layoutManager->recalculateMonitor(monitor, Layout::CLayoutManager::RECALCULATE_MONITOR_REASON_UNKNOWN);
        }
        return true;
    }

    bool CHyprlandFacade::placeWindowUnitInWorkspace(const PHLWINDOW& window, const PHLWORKSPACE& workspace, const PHLWINDOW& anchorWindow,
                                                     const Vector2D& anchorNormalized) const {
        if (!window || !workspace || windowIsPinned(window))
            return false;

        const bool sameWorkspace = window->m_workspace == workspace;
        if (!sameWorkspace && !moveWindowUnitToWorkspace(window, workspace))
            return false;

        const auto target = window->layoutTarget();
        const auto space  = workspace->space();
        if (!target || !space)
            return false;

        if (window->isFloating() || target->floating())
            return true;

        const auto algorithm = space->algorithm();
        if (!algorithm)
            return true;

        const auto& tiled = algorithm->tiledAlgo();
        if (!tiled)
            return true;

        const auto anchorTarget = anchorWindow ? anchorWindow->layoutTarget() : nullptr;
        if (anchorTarget && anchorTarget->space() == space && anchorTarget == target)
            return true;

        const Vector2D normalized{std::clamp(anchorNormalized.x, 0.0, 1.0), std::clamp(anchorNormalized.y, 0.0, 1.0)};
        const auto     monitor = workspace->m_monitor.lock();

        space->remove(target);

        CBox anchorBox;
        if (anchorTarget && anchorTarget->space() == space) {
            const auto box = anchorTarget->position();
            if (box.w > 0.5 && box.h > 0.5)
                anchorBox = box;
        }

        if (anchorBox.w <= 0.5 || anchorBox.h <= 0.5)
            anchorBox = space->workArea();

        const Vector2D focalPoint{anchorBox.x + (anchorBox.w * normalized.x), anchorBox.y + (anchorBox.h * normalized.y)};
        space->move(target, focalPoint);

        if (monitor && g_layoutManager)
            g_layoutManager->recalculateMonitor(monitor, Layout::CLayoutManager::RECALCULATE_MONITOR_REASON_UNKNOWN);

        if (!sameWorkspace && monitor && (monitor->m_activeWorkspace == workspace || monitor->m_activeSpecialWorkspace == workspace))
            static_cast<void>(Config::Actions::focus(window));

        return true;
    }

    bool CHyprlandFacade::moveFloatingWindowBy(const PHLWINDOW& window, const Vector2D& delta) const {
        if (!window || !g_layoutManager)
            return false;

        const auto target = window->layoutTarget();
        if (!target || !target->floating())
            return false;

        g_layoutManager->moveTarget(delta, target);
        return true;
    }

    SKeyboardModifiers CHyprlandFacade::keyboardModifiers() const {
        SKeyboardModifiers modifiers;

        if (const auto keyboard = g_pSeatManager ? g_pSeatManager->m_keyboard.lock() : nullptr; keyboard)
            applyModifiers(modifiers, keyboard->getModifiers());

        if (g_pInputManager) {
            for (const auto& keyboard : g_pInputManager->m_keyboards) {
                if (keyboard)
                    applyModifiers(modifiers, keyboard->getModifiers());
            }
        }

        return modifiers;
    }

    int CHyprlandFacade::keyboardRepeatRate() const {
        if (const auto keyboard = g_pSeatManager ? g_pSeatManager->m_keyboard.lock() : nullptr; keyboard)
            return keyboard->m_repeatRate;

        return 25;
    }

    int CHyprlandFacade::keyboardRepeatDelay() const {
        if (const auto keyboard = g_pSeatManager ? g_pSeatManager->m_keyboard.lock() : nullptr; keyboard)
            return keyboard->m_repeatDelay;

        return 600;
    }

    void CHyprlandFacade::addTimer(const SP<CEventLoopTimer>& timer) const {
        if (g_pEventLoopManager && timer)
            g_pEventLoopManager->addTimer(timer);
    }

    void CHyprlandFacade::removeTimer(const SP<CEventLoopTimer>& timer) const {
        if (g_pEventLoopManager && timer)
            g_pEventLoopManager->removeTimer(timer);
    }

    void CHyprlandFacade::addRectPass(CRectPassElement::SRectData data) const {
        if (g_pHyprRenderer)
            g_pHyprRenderer->addPassElement(g_pHyprRenderer->context(), makeUnique<CRectPassElement>(std::move(data)));
    }

    void CHyprlandFacade::addRendererHintsPass(CRendererHintsPassElement::SData data) const {
        if (g_pHyprRenderer)
            g_pHyprRenderer->addPassElement(g_pHyprRenderer->context(), makeUnique<CRendererHintsPassElement>(std::move(data)));
    }

    void CHyprlandFacade::addTexturePass(CTexPassElement::SRenderData data) const {
        if (g_pHyprRenderer)
            g_pHyprRenderer->addPassElement(g_pHyprRenderer->context(), makeUnique<CTexPassElement>(std::move(data)));
    }

    SP<Render::ITexture> CHyprlandFacade::renderText(const std::string& text, const CHyprColor& color, const int fontSize, const std::string& fontFamily, const int weight) const {
        return g_pHyprRenderer ? g_pHyprRenderer->renderText(text, color, fontSize, false, fontFamily, 0, weight) : nullptr;
    }

} // namespace hyprdeck
