#include "monitor_selector.hpp"

#include "colors.hpp"
#include "config.hpp"
#include "overview.hpp"
#include "plugin.hpp"
#include "render_services.hpp"
#include "ui_helpers.hpp"

#include <output/Monitor.hpp>

namespace hyprdeck {
    namespace {

        constexpr double     SELECTOR_MARGIN_X  = 24.0;
        constexpr double     SELECTOR_MARGIN_Y  = 24.0;
        constexpr double     SELECTOR_PADDING_X = 14.0;
        constexpr double     SELECTOR_PADDING_Y = 9.0;
        constexpr double     SELECTOR_GAP       = 8.0;

        SP<Render::ITexture> outputNameTexture(const std::string& name) {
            return ui::labelTexture("monitor-selector", name, colors::textPrimary(), 18, 700);
        }

    } // namespace

    const std::vector<SMonitorSelectorEntry>& CMonitorSelector::cachedEntries(const PHLMONITOR& hostMonitor) const {
        if (!hostMonitor) {
            m_cache = SCache{};
            return m_cache.entries;
        }

        std::vector<std::pair<MONITORID, std::string>> monitors;
        for (const auto& monitor : activePlugin()->hyprland().monitors()) {
            if (monitor)
                monitors.emplace_back(monitor->m_id, monitor->m_name);
        }

        const auto hostMonitorID = hostMonitor ? hostMonitor->m_id : MONITOR_INVALID;
        const auto fontFamily    = activePlugin()->config().fontFamily();
        if (m_cache.hostMonitorID == hostMonitorID && m_cache.monitors == monitors && m_cache.fontFamily == fontFamily)
            return m_cache.entries;

        m_cache.hostMonitorID = hostMonitorID;
        m_cache.monitors      = std::move(monitors);
        m_cache.fontFamily    = fontFamily;
        m_cache.entries.clear();

        double x = SELECTOR_MARGIN_X;
        for (const auto& [monitorID, name] : m_cache.monitors) {
            const auto texture = outputNameTexture(name);
            if (!texture || !texture->ok())
                continue;

            const CBox box{x, SELECTOR_MARGIN_Y, texture->m_size.x + (SELECTOR_PADDING_X * 2.0), texture->m_size.y + (SELECTOR_PADDING_Y * 2.0)};
            m_cache.entries.push_back(SMonitorSelectorEntry{.monitorID = monitorID, .box = box});
            x += box.w + SELECTOR_GAP;
        }

        return m_cache.entries;
    }

    std::vector<SMonitorSelectorEntry> CMonitorSelector::entries(const PHLMONITOR& hostMonitor) const {
        return cachedEntries(hostMonitor);
    }

    MONITORID CMonitorSelector::monitorAt(const Vector2D& position, const PHLMONITOR& hostMonitor) const {
        for (const auto& entry : cachedEntries(hostMonitor)) {
            if (entry.box.containsPoint(position))
                return entry.monitorID;
        }

        return MONITOR_INVALID;
    }

    void CMonitorSelector::render(const PHLMONITOR& hostMonitor) const {
        for (const auto& entry : cachedEntries(hostMonitor)) {
            const auto monitor = activePlugin()->hyprland().monitorFromID(entry.monitorID);
            if (!monitor)
                continue;

            const bool selected = entry.monitorID == activePlugin()->overview().selectedMonitorID();
            const auto border   = activePlugin()->config().outputColor(monitor->m_name);
            const auto texture  = outputNameTexture(monitor->m_name);
            if (!texture || !texture->ok())
                continue;

            activePlugin()->renderServices().addRect(activePlugin()->renderServices().expandedBox(entry.box, 2.0), border);
            activePlugin()->renderServices().addRect(entry.box, selected ? colors::componentSelected() : colors::componentBackground());
            activePlugin()->renderServices().addTexture(texture, CBox{entry.box.x + SELECTOR_PADDING_X, entry.box.y + SELECTOR_PADDING_Y, texture->m_size.x, texture->m_size.y});
        }
    }

} // namespace hyprdeck
