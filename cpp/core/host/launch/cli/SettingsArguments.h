#pragma once

#include "SettingSpec.h"

#include <argparse/argparse.hpp>

#include <string>

namespace krkr::launch {
    void RegisterSettingsArguments(argparse::ArgumentParser &parser);
    void BuildSettings(const argparse::ArgumentParser &parser,
                       settings::Settings &settings);
    std::string ListSettingsSchema();
} // namespace krkr::launch
