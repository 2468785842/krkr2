#pragma once

// 环境变量开关的统一解析。
//
// 语义（docs/subsystems/render-presentation.md 与 docs/guides/game-testing.md
// 的开关表按这份定义写）：
//   * 未设置、空串、纯空白            → Unset，按各开关自己的默认值；
//   * 0 / false / off / no           → Off，大小写不敏感，允许首尾空白；
//   * 其他任何非空值（含 1/true/on）  → On。
//
// 以前每个开关各自解析，`KRKR2_GPU_COPY=false` 会被当成"已设置"而开启合成，
// 与文档承诺相反。所有布尔开关都从这里读，避免再分叉。

#include <cctype>
#include <cstdlib>
#include <string>

namespace krkr::sdl {
    enum class EnvSwitchState { Unset, Off, On };

    // 只做字符串归一化，方便单测逐值断言；空值/空白算 Unset。
    inline EnvSwitchState ParseEnvSwitch(const char *value) {
        if(!value)
            return EnvSwitchState::Unset;
        std::string text(value);
        std::size_t begin = 0;
        std::size_t end = text.size();
        const auto space = [](char ch) {
            return std::isspace(static_cast<unsigned char>(ch)) != 0;
        };
        while(begin < end && space(text[begin]))
            ++begin;
        while(end > begin && space(text[end - 1]))
            --end;
        if(begin == end)
            return EnvSwitchState::Unset;
        text = text.substr(begin, end - begin);
        for(auto &ch : text)
            ch =
                static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if(text == "0" || text == "false" || text == "off" || text == "no")
            return EnvSwitchState::Off;
        return EnvSwitchState::On;
    }

    inline EnvSwitchState ReadEnvSwitch(const char *name) {
        return ParseEnvSwitch(std::getenv(name));
    }

    // 直接回答"这个功能现在是否启用"：Unset 取 fallback，Off/On 覆盖 fallback。
    inline bool EnvSwitchEnabled(const char *name, bool fallback) {
        switch(ReadEnvSwitch(name)) {
            case EnvSwitchState::On:
                return true;
            case EnvSwitchState::Off:
                return false;
            default:
                return fallback;
        }
    }
} // namespace krkr::sdl
