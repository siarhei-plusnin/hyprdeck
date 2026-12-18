#pragma once

#include <cstdint>
#include <limits>

namespace hyprdeck {

    // Hyprland 0.57 workspace identities are no longer uniformly numeric.
    // Keep a compact runtime key for card layout and selection state.
    using WORKSPACEID = int64_t;

    inline constexpr WORKSPACEID WORKSPACE_INVALID     = -1;
    inline constexpr WORKSPACEID WORKSPACE_NEW_SPECIAL = std::numeric_limits<WORKSPACEID>::min();

} // namespace hyprdeck
