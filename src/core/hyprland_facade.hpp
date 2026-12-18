#pragma once

#include "keyboard.hpp"
#include "workspace_key.hpp"

#include <SharedDefs.hpp>
#include <desktop/DesktopTypes.hpp>
#include <helpers/Color.hpp>
#include <helpers/math/Math.hpp>
#include <render/Texture.hpp>
#include <render/pass/RectPassElement.hpp>
#include <render/pass/RendererHintsPassElement.hpp>
#include <render/pass/TexPassElement.hpp>

#include <string>
#include <vector>

class CEventLoopTimer;

namespace Render {
    class CRenderContext;
}

namespace hyprdeck {

    class CHyprlandFacade {
      public:
        PHLMONITOR                    monitorFromID(MONITORID monitorID) const;
        PHLMONITOR                    monitorFromCursor() const;
        PHLMONITOR                    activeMonitor() const;
        PHLMONITOR                    renderMonitor() const;
        std::vector<PHLMONITOR>       monitors() const;

        void                          damageMonitor(const PHLMONITOR& monitor) const;
        void                          scheduleAnimationFrame(const PHLMONITOR& monitor) const;
        void                          unsuspendPreviewWindows(const std::vector<PHLWORKSPACE>& workspaces) const;
        void                          sendPreviewFrameEvents(const std::vector<PHLWORKSPACE>& workspaces) const;
        bool                          previewWorkspacesNeedRefresh(const std::vector<PHLWORKSPACE>& workspaces) const;
        void                          restoreWindowSuspension() const;
        void                          renderSoftwareCursor(Render::CRenderContext& context, const PHLMONITOR& monitor) const;
        void                          revealCursorOnMotion(const PHLMONITOR& fallbackMonitor) const;
        void                          refreshPointerFocus() const;
        bool                          windowIsPinned(const PHLWINDOW& window) const;

        Vector2D                      mouseCoords() const;

        const std::vector<PHLWINDOW>& windows() const;
        std::vector<PHLWORKSPACE>     workspacesCopy() const;
        PHLWORKSPACE                  numberedWorkspaceByID(WORKSPACEID id) const;
        PHLWORKSPACE                  workspaceByAddress(const std::string& address) const;
        PHLWORKSPACE                  createNumberedWorkspace(WORKSPACEID id, const PHLMONITOR& monitor, const std::string& displayName, bool isEmpty) const;
        PHLWORKSPACE                  createSpecialWorkspace(const std::string& address, const PHLMONITOR& monitor, bool isEmpty) const;
        bool                          renameSpecialWorkspace(const PHLWORKSPACE& workspace, const std::string& address) const;
        void                          moveWorkspaceToMonitor(const PHLWORKSPACE& workspace, const PHLMONITOR& monitor) const;
        void                          focusMonitor(const PHLMONITOR& monitor) const;
        bool                          moveWindowUnitToWorkspace(const PHLWINDOW& window, const PHLWORKSPACE& workspace) const;
        bool                          placeWindowUnitInWorkspace(const PHLWINDOW& window, const PHLWORKSPACE& workspace, const PHLWINDOW& anchorWindow,
                                                                 const Vector2D& anchorNormalized) const;
        bool                          moveFloatingWindowBy(const PHLWINDOW& window, const Vector2D& delta) const;

        SKeyboardModifiers            keyboardModifiers() const;
        int                           keyboardRepeatRate() const;
        int                           keyboardRepeatDelay() const;

        void                          addTimer(const SP<CEventLoopTimer>& timer) const;
        void                          removeTimer(const SP<CEventLoopTimer>& timer) const;

        void                          addRectPass(CRectPassElement::SRectData data) const;
        void                          addRendererHintsPass(CRendererHintsPassElement::SData data) const;
        void                          addTexturePass(CTexPassElement::SRenderData data) const;
        SP<Render::ITexture>          renderText(const std::string& text, const CHyprColor& color, int fontSize, const std::string& fontFamily, int weight) const;
    };

} // namespace hyprdeck
