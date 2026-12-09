#pragma once

#include "runtime_types.hpp"

#include <array>
#include <unordered_map>
#include <vector>

namespace hyprdeck {

    struct SWorkspacePreviewSnapshot {
        std::array<std::vector<PHLLS>, 3>                       layers; // background, bottom, top chrome
        std::vector<PHLLS>                                      overlayLayers;
        std::unordered_map<WORKSPACEID, std::vector<PHLWINDOW>> workspaceWindows;
        std::vector<PHLWINDOW>                                  pinnedWindows;
        PHLWINDOW                                               focusedWindow;
    };

    class CWorkspacePreviewRenderer {
      public:
        SWorkspacePreviewSnapshot buildSnapshot(const PHLMONITOR& monitor) const;
        void renderCard(const SWorkspaceCard& card, const PHLMONITOR& sourceMonitor, const PHLMONITOR& selectedMonitor, const SWorkspacePreviewSnapshot& snapshot) const;
        void renderEmptyWorkspaceBackground(const PHLMONITOR& monitor, const SWorkspacePreviewSnapshot& snapshot) const;
        void renderOverlayLayers(const PHLMONITOR& monitor, const SWorkspacePreviewSnapshot& snapshot) const;
    };

} // namespace hyprdeck
