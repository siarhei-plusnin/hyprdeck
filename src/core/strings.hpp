#pragma once

#include <string>
#include <string_view>

namespace hyprdeck::strings {

    std::string trim(std::string_view value);
    std::string lower(std::string_view value);
    std::string stripPrefix(std::string_view value, std::string_view prefix);
    std::string normalizeSpecialWorkspaceName(std::string_view value);
    bool        containsLowered(std::string_view value, std::string_view loweredQuery);
    bool        containsInsensitive(std::string_view value, std::string_view query);

} // namespace hyprdeck::strings
