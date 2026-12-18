#include "confirmation.hpp"

#include "colors.hpp"
#include "layout.hpp"
#include "navigation.hpp"
#include "plugin.hpp"
#include "runtime_types.hpp"
#include "selection.hpp"
#include "ui_helpers.hpp"
#include "workspaces.hpp"

#include <desktop/view/window/Window.hpp>
#include <output/Monitor.hpp>
#include <render/Renderer.hpp>
#include <render/Texture.hpp>
#include <workspace/HLWorkspace.hpp>

#include <algorithm>
#include <linux/input-event-codes.h>
#include <string>
#include <wayland-server-protocol.h>

namespace hyprdeck {
    namespace {

        void damageConfirmation(const PHLMONITOR& monitor) {
            activePlugin()->overview().damageHost();
        }

        SP<Render::ITexture> confirmationTexture(const std::string& text, const int fontSize, const int weight, const CHyprColor& color = colors::textPrimary()) {
            return ui::labelTexture("confirmation", text, color, fontSize, weight, ETextCacheMode::NONE);
        }

        void renderButton(const CBox& box, const std::string& key, const std::string& label) {
            activePlugin()->renderServices().addRect(box, colors::componentSurface());

            const auto keyTexture   = confirmationTexture(key, 17, 750);
            const auto labelTexture = ui::labelTexture("confirmation", label, colors::textSecondary(), 17, 600, ETextCacheMode::NONE);
            if (!keyTexture || !keyTexture->ok() || !labelTexture || !labelTexture->ok())
                return;

            const double gap      = 8.0;
            const double contentW = keyTexture->m_size.x + gap + labelTexture->m_size.x;
            const double x        = box.x + ((box.w - contentW) / 2.0);
            activePlugin()->renderServices().addTexture(keyTexture, CBox{x, box.y + ((box.h - keyTexture->m_size.y) / 2.0), keyTexture->m_size.x, keyTexture->m_size.y});
            activePlugin()->renderServices().addTexture(
                labelTexture, CBox{x + keyTexture->m_size.x + gap, box.y + ((box.h - labelTexture->m_size.y) / 2.0), labelTexture->m_size.x, labelTexture->m_size.y});
        }

    } // namespace

    bool CConfirmationController::promptOpen() const {
        return m_state.open;
    }

    void CConfirmationController::openCloseNormalWorkspaceConfirmation(const WORKSPACEID workspaceID, const PHLMONITOR& monitor) {
        if (workspaceID == WORKSPACE_INVALID)
            return;

        auto& confirmation             = m_state;
        confirmation.open              = true;
        confirmation.action            = EConfirmationAction::CLOSE_NORMAL_WORKSPACE;
        confirmation.normalWorkspaceID = workspaceID;
        confirmation.window.reset();
        damageConfirmation(monitor);
    }

    void CConfirmationController::openCloseWindowConfirmation(const PHLWINDOW& window, const PHLMONITOR& monitor) {
        if (!window)
            return;

        auto& confirmation             = m_state;
        confirmation.open              = true;
        confirmation.action            = EConfirmationAction::CLOSE_WINDOW;
        confirmation.normalWorkspaceID = WORKSPACE_INVALID;
        confirmation.window            = window;
        damageConfirmation(monitor);
    }

    void CConfirmationController::closePrompt(const PHLMONITOR& monitor) {
        if (!m_state.open)
            return;

        resetState();
        damageConfirmation(monitor);
    }

    void CConfirmationController::resetState() {
        auto& confirmation             = m_state;
        confirmation.action            = EConfirmationAction::NONE;
        confirmation.open              = false;
        confirmation.normalWorkspaceID = WORKSPACE_INVALID;
        confirmation.window.reset();
    }

    void CConfirmationController::handleKey(const IKeyboard::SKeyEvent event, const PHLMONITOR& monitor) {
        if (!m_state.open || event.state != WL_KEYBOARD_KEY_STATE_PRESSED)
            return;

        if (event.keycode == KEY_ESC) {
            closePrompt(monitor);
            return;
        }

        if (event.keycode == KEY_ENTER || event.keycode == KEY_KPENTER)
            confirmAction(monitor);
    }

    void CConfirmationController::confirmAction(const PHLMONITOR& monitor) {
        switch (m_state.action) {
            case EConfirmationAction::CLOSE_NORMAL_WORKSPACE: confirmCloseNormalWorkspace(monitor); break;
            case EConfirmationAction::CLOSE_WINDOW: confirmCloseWindow(monitor); break;
            case EConfirmationAction::NONE: resetState(); damageConfirmation(monitor); break;
        }
    }

    void CConfirmationController::confirmCloseNormalWorkspace(const PHLMONITOR& monitor) {
        auto& confirmation = m_state;
        if (!confirmation.open)
            return;

        const auto workspace        = activePlugin()->workspaces().workspaceById(confirmation.normalWorkspaceID);
        const auto workspaceMonitor = activePlugin()->workspaces().workspaceMonitor(workspace);
        resetState();

        if (!activePlugin()->workspaces().isNormalWorkspace(workspace) || !workspaceMonitor) {
            damageConfirmation(monitor);
            return;
        }

        activePlugin()->navigator().closeWorkspaceWindows(workspace, workspaceMonitor);
        activePlugin()->layout().invalidate();
        damageConfirmation(monitor);
    }

    void CConfirmationController::confirmCloseWindow(const PHLMONITOR& monitor) {
        const auto window = m_state.window.lock();
        resetState();

        if (!window || !window->mapped()) {
            activePlugin()->selection().handleClosedWindow(window, monitor);
            damageConfirmation(monitor);
            return;
        }

        window->sendClose();
        activePlugin()->selection().handleClosedWindow(window, monitor);
        activePlugin()->layout().invalidate();
        damageConfirmation(monitor);
    }

    void CConfirmationController::render(const PHLMONITOR& monitor) {
        const auto& confirmation = m_state;
        if (!confirmation.open)
            return;

        std::string titleText;
        std::string subtitleText;
        switch (confirmation.action) {
            case EConfirmationAction::CLOSE_NORMAL_WORKSPACE: {
                const auto workspace = activePlugin()->workspaces().workspaceById(confirmation.normalWorkspaceID);
                const auto label = activePlugin()->workspaces().isNormalWorkspace(workspace) ? activePlugin()->workspaces().normalWorkspaceLabel(workspace) :
                                                                                                   std::to_string(confirmation.normalWorkspaceID);
                titleText    = "Close all windows?";
                subtitleText = "Normal workspace " + label;
                break;
            }
            case EConfirmationAction::CLOSE_WINDOW: {
                const auto window = confirmation.window.lock();
                std::string label;
                if (window) {
                    label = window->metadata().title();
                    if (label.empty())
                        label = window->metadata().appID();
                }
                if (label.empty())
                    label = "selected window";
                titleText    = "Close window?";
                subtitleText = label;
                break;
            }
            case EConfirmationAction::NONE: return;
        }

        const auto title    = confirmationTexture(titleText, 22, 750);
        const auto subtitle = confirmationTexture(subtitleText, 18, 600, colors::textSecondary());
        if (!title || !title->ok() || !subtitle || !subtitle->ok())
            return;

        const auto   viewSize = monitor->m_transformedSize;
        const double boxW     = std::min(460.0, viewSize.x - 48.0);
        const double boxH     = 150.0;
        const CBox   box{(viewSize.x - boxW) / 2.0, (viewSize.y - boxH) / 2.0, boxW, boxH};
        ui::renderComponentBox(box);

        activePlugin()->renderServices().addTexture(title, CBox{box.x + 24.0, box.y + 22.0, title->m_size.x, title->m_size.y});
        activePlugin()->renderServices().addTexture(subtitle, CBox{box.x + 24.0, box.y + 56.0, subtitle->m_size.x, subtitle->m_size.y});

        const double buttonW = (box.w - 58.0) / 2.0;
        const double buttonH = 36.0;
        const double buttonY = box.y + box.h - buttonH - 22.0;
        renderButton(CBox{box.x + 24.0, buttonY, buttonW, buttonH}, "Enter", "Close");
        renderButton(CBox{box.x + 34.0 + buttonW, buttonY, buttonW, buttonH}, "Esc", "Cancel");
    }

} // namespace hyprdeck
