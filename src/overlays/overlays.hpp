#pragma once

#include <desktop/DesktopTypes.hpp>

namespace hyprdeck {

    // "Overlay" means a layer-shell surface drawn above the overview: the
    // layer-shell overlay layer, or a top layer that requests exclusive
    // keyboard input. Bars, docks, and other top/bottom surfaces stay in the
    // workspace previews.
    class COverlayPolicy {
      public:
        bool layerShouldRenderAsOverlay(const PHLLS& layer) const;
        bool overlayBlocksOverviewInput(const PHLMONITOR& monitor) const;
        bool pointerOverOverlay(const PHLMONITOR& monitor) const;
    };

} // namespace hyprdeck
