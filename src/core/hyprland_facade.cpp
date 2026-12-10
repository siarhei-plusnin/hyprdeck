#include "hyprland_facade.hpp"

#include <desktop/state/FocusState.hpp>
#include <desktop/state/ViewState.hpp>
#include <desktop/history/WorkspaceHistoryTracker.hpp>
#include <desktop/view/window/Window.hpp>
#include <config/shared/actions/ConfigActions.hpp>
#include <config/supplementary/propRefresher/PropRefresher.hpp>
#include <devices/IKeyboard.hpp>
#include <event/EventBus.hpp>
#include <hyprutils/memory/UniquePtr.hpp>
#include <ipc/s2/S2.hpp>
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

using Hyprutils::Memory::makeUnique;

namespace hyprdeck {
    namespace {

        const std::vector<PHLWINDOW>& emptyWindows() {
            static const std::vector<PHLWINDOW> EMPTY;
            return EMPTY;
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
