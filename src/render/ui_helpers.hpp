#pragma once

#include "render_services.hpp"

#include <desktop/DesktopTypes.hpp>

#include <string>
#include <string_view>

namespace hyprdeck::ui {

    CBox                 snappedBox(const CBox& box, const PHLMONITOR& monitor);
    void                 renderClippedFill(const CBox& box, const CHyprColor& color);
    void                 renderComponentBox(const CBox& box);
    SP<Render::ITexture> labelTexture(std::string_view scope, const std::string& label, const CHyprColor& color, int fontSize, int weight,
                                      ETextCacheMode cacheMode = ETextCacheMode::PERSISTENT);

} // namespace hyprdeck::ui
