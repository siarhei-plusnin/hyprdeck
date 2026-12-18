#pragma once

#include "runtime_types.hpp"

#include <plugins/PluginAPI.hpp>

#include <functional>
#include <string>

namespace hyprdeck {

    class COverviewController {
      public:
        std::function<void(Event::SRenderStageEvent)> onRenderStage    = [this](const Event::SRenderStageEvent event) { handleRenderStage(event); };
        std::function<void()>                         onStateChanged   = [this]() { handleStateChanged(); };
        std::function<void(PHLMONITOR)>               onMonitorRemoved = [this](const PHLMONITOR& monitor) { handleMonitorRemoved(monitor); };

        bool                                          active() const;
        bool                                          rendering() const;
        MONITORID                                     hostMonitorID() const;
        MONITORID                                     selectedMonitorID() const;
        PHLMONITOR                                    hostMonitor() const;
        PHLMONITOR                                    selectedMonitor() const;
        double                                        zoom() const;

        void                                          setZoom(double value);
        void                                          open();
        bool                                          prepareWorkspaceCommit();
        void                                          close(bool instant = false);
        void                                          selectMonitor(const PHLMONITOR& monitor);
        void                                          cycleMonitor(int direction);
        void                                          damageHost() const;
        void                                          requestPreviewRefresh(const PHLWORKSPACE& first = {}, const PHLWORKSPACE& second = {});

        SDispatchResult                               toggle(std::string args);
        SDispatchResult                               openOverview(std::string args);
        SDispatchResult                               closeOverview(std::string args);
        int                                           luaToggle(lua_State* state);
        int                                           luaOpen(lua_State* state);
        int                                           luaClose(lua_State* state);

      private:
        void          openOn(const PHLMONITOR& monitor);
        void                           handleRenderStage(const Event::SRenderStageEvent& event);
        void                           handleStateChanged();
        void                           handleMonitorRemoved(const PHLMONITOR& monitor);
        void                           finishClose(const PHLMONITOR& monitor);
        std::vector<PHLWORKSPACE>      previewRefreshWorkspaces() const;

        SSessionState m_session;
    };

} // namespace hyprdeck
