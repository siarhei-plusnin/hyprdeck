#include "ui_helpers.hpp"

#include "colors.hpp"
#include "plugin.hpp"

#include <output/Monitor.hpp>

#include <cmath>
#include <algorithm>

namespace hyprdeck::ui {

    CBox snappedBox(const CBox& box, const PHLMONITOR& monitor) {
        const double scale = std::max(1.0, monitor ? monitor->m_scale : 1.0);
        const double x1    = std::round(box.x * scale) / scale;
        const double y1    = std::round(box.y * scale) / scale;
        const double x2    = std::round((box.x + box.w) * scale) / scale;
        const double y2    = std::round((box.y + box.h) * scale) / scale;
        return CBox{x1, y1, x2 - x1, y2 - y1};
    }

    void renderClippedFill(const CBox& box, const CHyprColor& color) {
        auto& services = activePlugin()->renderServices();
        services.addRect(services.expandedBox(box, 4.0), color, 0, box);
    }

    void renderComponentBox(const CBox& box) {
        renderClippedFill(box, colors::componentBackground());

        constexpr double BORDER  = 2.0;
        constexpr double OVERLAP = 1.0;
        const CBox       top{box.x - BORDER, box.y - BORDER, box.w + (BORDER * 2.0), BORDER + OVERLAP};
        const CBox       bottom{box.x - BORDER, box.y + box.h - OVERLAP, box.w + (BORDER * 2.0), BORDER + OVERLAP};
        const CBox       left{box.x - BORDER, box.y - BORDER, BORDER + OVERLAP, box.h + (BORDER * 2.0)};
        const CBox       right{box.x + box.w - OVERLAP, box.y - BORDER, BORDER + OVERLAP, box.h + (BORDER * 2.0)};

        renderClippedFill(top, colors::componentBorder());
        renderClippedFill(bottom, colors::componentBorder());
        renderClippedFill(left, colors::componentBorder());
        renderClippedFill(right, colors::componentBorder());
    }

    SP<Render::ITexture> labelTexture(const std::string_view scope, const std::string& label, const CHyprColor& color, const int fontSize, const int weight,
                                      const ETextCacheMode cacheMode) {
        return activePlugin()->renderServices().textTexture(scope, label, color, fontSize, weight, cacheMode);
    }

} // namespace hyprdeck::ui
