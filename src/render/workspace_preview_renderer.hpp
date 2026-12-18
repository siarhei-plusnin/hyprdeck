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

    struct SPreviewUnit {
        PHLWINDOW window;
        CBox      box;
        bool      pinned   = false;
        bool      floating = false;
        bool      tiled    = true;
    };

    struct SPreviewModel {
        bool                      wholeWorkspaceDropTarget = false;
        CBox                      contentBox;
        CBox                      viewportBox;
        std::vector<SPreviewUnit> units;
    };

    struct SWindowDropSlot {
        SWindowDropPlacement placement;
        CBox                 ghostBox;
    };

    struct SCardDropLayout {
        std::vector<SWindowDropSlot> unitSlots;
        SWindowDropSlot              defaultSlot;
    };

    class CWorkspacePreviewRenderer {
      public:
        SWorkspacePreviewSnapshot buildSnapshot(const PHLMONITOR& monitor) const;
        PHLMONITOR                sourceMonitorForCard(const SWorkspaceCard& card, const PHLMONITOR& fallback = nullptr) const;
        SPreviewModel             buildCardModel(const SWorkspaceCard& card, const PHLMONITOR& sourceMonitor, bool expanded) const;
        SPreviewModel             buildCardModelFor(const SWorkspaceCard& card, const PHLMONITOR& fallbackMonitor, bool expanded) const;
        SCardDropLayout           buildDropLayout(const SPreviewModel& model, const CBox& cardBox) const;
        const SPreviewUnit*       unitForWindow(const SPreviewModel& model, const PHLWINDOW& window) const;
        const SWindowDropSlot*    nearestUnitDropSlot(const SCardDropLayout& layout, const Vector2D& position) const;
        const SPreviewUnit*       hitTestUnit(const SPreviewModel& model, const Vector2D& position) const;
        bool                      sameWindowUnit(const PHLWINDOW& a, const PHLWINDOW& b) const;
        void                      renderCard(const SWorkspaceCard& card, const PHLMONITOR& sourceMonitor, const PHLMONITOR& selectedMonitor,
                                             const SWorkspacePreviewSnapshot& snapshot) const;
        void                      renderWindowGhost(const PHLWINDOW& window, const CBox& box) const;
        void                      renderDropGhost(const PHLWINDOW& window, const CBox& box) const;
        void                      renderEmptyWorkspaceBackground(const PHLMONITOR& monitor, const SWorkspacePreviewSnapshot& snapshot) const;
        void                      renderOverlayLayers(const PHLMONITOR& monitor, const SWorkspacePreviewSnapshot& snapshot) const;
    };

} // namespace hyprdeck
