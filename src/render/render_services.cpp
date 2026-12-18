#include "render_services.hpp"

#include "plugin.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace hyprdeck {
    namespace {

        CBox snapClipBox(const CBox& box) {
            if (box.empty())
                return {};

            const double x1 = std::ceil(box.x - 0.5);
            const double y1 = std::ceil(box.y - 0.5);
            const double x2 = std::ceil(box.x + box.w - 0.5);
            const double y2 = std::ceil(box.y + box.h - 0.5);
            return CBox{x1, y1, std::max(0.0, x2 - x1), std::max(0.0, y2 - y1)};
        }

    }

    CBox CRenderServices::expandedBox(CBox box, const double amount) const {
        box.x -= amount;
        box.y -= amount;
        box.w += amount * 2.0;
        box.h += amount * 2.0;
        return box;
    }

    float CRenderServices::effectiveOpacity() const {
        float opacity = 1.0F;
        for (const auto value : m_opacityStack)
            opacity *= value;

        return std::clamp(opacity, 0.0F, 1.0F);
    }

    void CRenderServices::addRect(const CBox& box, const CHyprColor& color, const int rounding, const CBox& clipBox) {
        CRectPassElement::SRectData data;
        data.box     = box;
        data.color   = color.modifyA(color.a * effectiveOpacity());
        data.round   = rounding;
        data.clipBox = snapClipBox(clipBox);

        activePlugin()->hyprland().addRectPass(std::move(data));
    }

    void CRenderServices::addOutline(const CBox& box, const double thickness, const CHyprColor& color, const CBox& clipBox) {
        if (box.w <= 0.0 || box.h <= 0.0 || thickness <= 0.0)
            return;

        const double t = std::min(thickness, std::min(box.w, box.h) / 2.0);
        addRect(CBox{box.x, box.y, box.w, t}, color, 0, clipBox);
        addRect(CBox{box.x, box.y + box.h - t, box.w, t}, color, 0, clipBox);
        addRect(CBox{box.x, box.y, t, box.h}, color, 0, clipBox);
        addRect(CBox{box.x + box.w - t, box.y, t, box.h}, color, 0, clipBox);
    }

    void CRenderServices::addTexture(const SP<Render::ITexture>& texture, const CBox& box, const float alpha, const int rounding, const CBox& clipBox) {
        if (!texture || !texture->ok())
            return;

        CTexPassElement::SRenderData data;
        data.tex     = texture;
        data.box     = box;
        data.a       = alpha * effectiveOpacity();
        data.round   = rounding;
        data.clipBox = snapClipBox(clipBox);

        activePlugin()->hyprland().addTexturePass(std::move(data));
    }

    void CRenderServices::pushOpacity(const float opacity) {
        m_opacityStack.push_back(std::clamp(opacity, 0.0F, 1.0F));
    }

    void CRenderServices::popOpacity() {
        if (!m_opacityStack.empty())
            m_opacityStack.pop_back();
    }

    SP<Render::ITexture> CRenderServices::textTexture(std::string_view scope, const std::string& text, const CHyprColor& color, const int fontSize, const int weight,
                                                      const ETextCacheMode cacheMode) {
        const auto fontFamily = activePlugin()->config().fontFamily();
        if (cacheMode == ETextCacheMode::NONE)
            return activePlugin()->hyprland().renderText(text, color, fontSize, fontFamily, weight);

        const auto key = std::string{scope} + "#" + fontFamily + "#" + std::to_string(fontSize) + "#" + std::to_string(weight) + "#" + text;
        if (const auto it = m_cache.labelTextures.find(key); it != m_cache.labelTextures.end())
            return it->second;

        auto texture = activePlugin()->hyprland().renderText(text, color, fontSize, fontFamily, weight);
        m_cache.labelTextures.emplace(key, texture);
        return texture;
    }

    void CRenderServices::clearTextTextureCache() {
        m_cache.labelTextures.clear();
    }

    void CRenderServices::clearTextTextureCache(const std::string_view scope) {
        const auto prefix = std::string{scope} + "#";
        std::erase_if(m_cache.labelTextures, [&](const auto& entry) { return entry.first.starts_with(prefix); });
    }

} // namespace hyprdeck
