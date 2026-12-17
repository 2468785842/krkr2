#pragma once

#include "settings/Settings.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace krkr::launch {
    // 一项设置的单一事实来源：argparse 注册、Settings 构造、--list-settings
    // 和 Android schema 都从这张表读取，避免参数名/默认值/帮助文本漂移。
    struct SettingSpec {
        std::string_view id;
        std::string_view flag;
        std::string_view valueName;
        std::string_view accepted;
        std::string_view help;
        std::function<void(settings::Settings &, std::string_view)> apply;
        std::function<std::string(const settings::Settings &)> read;
        // presence-only 的布尔开关：不接受 =值，schema 的 accepted 输出 bool。
        bool booleanFlag = false;
    };

    const std::vector<SettingSpec> &SettingSpecs();
} // namespace krkr::launch
