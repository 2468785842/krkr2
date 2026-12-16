#pragma once

#include <string>
#include <string_view>
#include <unordered_map>

namespace krkr::locale {
    using Values = std::unordered_map<std::string, std::string>;

    // 语言资源是 locale/<code>.json 的字符串字典；不是用户偏好配置。
    Values ReadLocale(std::string_view json);
} // namespace krkr::locale
