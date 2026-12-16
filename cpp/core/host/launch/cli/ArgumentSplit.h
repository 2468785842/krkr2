#pragma once

#include "settings/EngineOption.h"

#include <string>
#include <vector>

namespace krkr::launch {
    struct SplitArguments {
        std::vector<std::string> parserArguments;
        std::vector<settings::EngineOption> engineOptions;
    };

    // 把 `--` 之后以及 `--` 之前的单横线引擎参数拆出来；其余 token
    // 保留给 argparse。顺序按原命令行出现顺序。
    SplitArguments SplitRawArguments(const std::vector<std::string> &arguments);
    settings::EngineOption ParseEngineOption(const std::string &argument);
} // namespace krkr::launch
