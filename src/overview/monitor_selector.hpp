#pragma once

#include "runtime_types.hpp"

#include <desktop/DesktopTypes.hpp>
#include <helpers/math/Math.hpp>

#include <string>
#include <utility>
#include <vector>

namespace hyprdeck {

    struct SMonitorSelectorEntry {
        MONITORID monitorID = MONITOR_INVALID;
        CBox      box;
    };

    class CMonitorSelector {
      public:
        std::vector<SMonitorSelectorEntry> entries(const PHLMONITOR& hostMonitor) const;
        MONITORID                         monitorAt(const Vector2D& position, const PHLMONITOR& hostMonitor) const;
        void                              render(const PHLMONITOR& hostMonitor) const;

      private:
        struct SCache {
            MONITORID                                       hostMonitorID = MONITOR_INVALID;
            std::vector<std::pair<MONITORID, std::string>> monitors;
            std::string                                     fontFamily;
            std::vector<SMonitorSelectorEntry>              entries;
        };

        const std::vector<SMonitorSelectorEntry>& cachedEntries(const PHLMONITOR& hostMonitor) const;

        mutable SCache m_cache;
    };

} // namespace hyprdeck
