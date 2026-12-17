#include "TVPPlatform.h"
#include "SettingsArguments.h"

#include <charconv>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>

namespace krkr::launch {
    namespace {
        std::invalid_argument invalidValue(std::string_view flag,
                                           std::string_view accepted) {
            return std::invalid_argument("Invalid value for " +
                                         std::string(flag) + ": expected " +
                                         std::string(accepted));
        }

        bool parseBool(std::string_view text, std::string_view flag) {
            if(text == "0")
                return false;
            if(text == "1")
                return true;
            throw invalidValue(flag, "0|1");
        }

        int parseInt(std::string_view text, std::string_view flag, int minimum,
                     int maximum, std::string_view accepted) {
            int value = 0;
            const auto end = text.data() + text.size();
            const auto parsed = std::from_chars(text.data(), end, value);
            if(parsed.ec != std::errc{} || parsed.ptr != end ||
               value < minimum || value > maximum)
                throw invalidValue(flag, accepted);
            return value;
        }

        float parseFraction(std::string_view text, std::string_view flag) {
            std::istringstream input{ std::string(text) };
            input.imbue(std::locale::classic());
            float value = 0;
            if(!(input >> std::noskipws >> value) || !input.eof() ||
               value < 0 || value > 1)
                throw invalidValue(flag, "number from 0 to 1");
            return value;
        }

        const char *textureName(settings::SoftwareTexture value) {
            switch(value) {
                case settings::SoftwareTexture::HalfLine:
                    return "halfline";
                case settings::SoftwareTexture::Lz4:
                    return "lz4";
                case settings::SoftwareTexture::Lz4Tlg5:
                    return "lz4+tlg5";
                default:
                    return "none";
            }
        }

        const char *memoryName(settings::MemoryUsage value) {
            switch(value) {
                case settings::MemoryUsage::High:
                    return "high";
                case settings::MemoryUsage::Medium:
                    return "medium";
                case settings::MemoryUsage::Low:
                    return "low";
                default:
                    return "unlimited";
            }
        }

        std::string boolText(bool value) { return value ? "1" : "0"; }

        std::string floatText(float value) {
            std::ostringstream output;
            output.imbue(std::locale::classic());
            output << value;
            return output.str();
        }

        void applyTexture(settings::Settings &settings, std::string_view text) {
            if(text == "none")
                settings.render.softwareTexture =
                    settings::SoftwareTexture::None;
            else if(text == "halfline")
                settings.render.softwareTexture =
                    settings::SoftwareTexture::HalfLine;
            else if(text == "lz4")
                settings.render.softwareTexture =
                    settings::SoftwareTexture::Lz4;
            else if(text == "lz4+tlg5")
                settings.render.softwareTexture =
                    settings::SoftwareTexture::Lz4Tlg5;
            else
                throw invalidValue("--software-texture",
                                   "none|halfline|lz4|lz4+tlg5");
        }

        void applyMemory(settings::Settings &settings, std::string_view text) {
            if(text == "unlimited")
                settings.performance.memoryUsage =
                    settings::MemoryUsage::Unlimited;
            else if(text == "high")
                settings.performance.memoryUsage = settings::MemoryUsage::High;
            else if(text == "medium")
                settings.performance.memoryUsage =
                    settings::MemoryUsage::Medium;
            else if(text == "low")
                settings.performance.memoryUsage = settings::MemoryUsage::Low;
            else
                throw invalidValue("--memory-usage",
                                   "unlimited|high|medium|low");
        }

        std::string readFont(const settings::Settings &settings) {
            return settings.font.defaultFont;
        }

        std::string readLanguage(const settings::Settings &settings) {
            return settings.locale.userLanguage;
        }

        std::vector<SettingSpec> makeSpecs() {
            std::vector<SettingSpec> specs{
                { "default_font", "--default-font", "PATH",
                  "font path or empty",
                  "Default font path; empty uses the "
                  "system default font",
                  [](settings::Settings &settings, std::string_view text) {
                      settings.font.defaultFont = std::string(text);
                  },
                  readFont },
                { "force_default_font", "--force-default-font", "0|1", "0|1",
                  "Ignore per-game font names and force the default font",
                  [](settings::Settings &settings, std::string_view text) {
                      settings.font.forceDefaultFont =
                          parseBool(text, "--force-default-font");
                  },
                  [](const settings::Settings &settings) {
                      return boolText(settings.font.forceDefaultFont);
                  } },
                { "memusage", "--memory-usage", "MODE",
                  "unlimited|high|medium|low",
                  "Attempt to limit engine memory "
                  "usage",
                  applyMemory,
                  [](const settings::Settings &settings) {
                      return std::string(
                          memoryName(settings.performance.memoryUsage));
                  } },
                { "user_language", "--user-language", "CODE",
                  "locale code or empty",
                  "UI language override; empty follows the system language",
                  [](settings::Settings &settings, std::string_view text) {
                      settings.locale.userLanguage = std::string(text);
                  },
                  readLanguage },
                { "software_draw_thread", "--software-draw-thread", "N",
                  "integer from 0 to 8",
                  "Software rendering worker threads; 0 means automatic",
                  [](settings::Settings &settings, std::string_view text) {
                      settings.performance.softwareDrawThread =
                          parseInt(text, "--software-draw-thread", 0, 8,
                                   "integer from 0 to 8");
                  },
                  [](const settings::Settings &settings) {
                      return std::to_string(
                          settings.performance.softwareDrawThread);
                  } },
                { "software_compress_tex", "--software-texture", "MODE",
                  "none|halfline|lz4|lz4+tlg5",
                  "Software texture storage/compression mode", applyTexture,
                  [](const settings::Settings &settings) {
                      return std::string(
                          textureName(settings.render.softwareTexture));
                  } },
                { "show_fps", "--show-fps", "", "bool",
                  "Show the frame rate overlay",
                  [](settings::Settings &settings, std::string_view text) {
                      settings.render.showFps = text == "true";
                  },
                  [](const settings::Settings &settings) {
                      return std::string(settings.render.showFps ? "true"
                                                                 : "false");
                  },
                  true },
            };

#if defined(TVP_PLATFORM_ANDROID)
            specs.insert(
                specs.end(),
                { { "fps_limit", "--fps-limit", "N", "positive integer",
                    "Frame rate limit in frames per second",
                    [](settings::Settings &settings, std::string_view text) {
                        settings.android.fpsLimit =
                            parseInt(text, "--fps-limit", 1,
                                     std::numeric_limits<int>::max(),
                                     "positive integer");
                    },
                    [](const settings::Settings &settings) {
                        return std::to_string(settings.android.fpsLimit);
                    } },
                  { "keep_screen_alive", "--keep-screen-alive", "0|1", "0|1",
                    "Keep the display awake while the game runs",
                    [](settings::Settings &settings, std::string_view text) {
                        settings.android.keepScreenAlive =
                            parseBool(text, "--keep-screen-alive");
                    },
                    [](const settings::Settings &settings) {
                        return boolText(settings.android.keepScreenAlive);
                    } },
                  { "virtual_mouse", "--virtual-mouse", "0|1", "0|1",
                    "Enable the virtual mouse controlled by keyboard/gamepad",
                    [](settings::Settings &settings, std::string_view text) {
                        settings.android.virtualMouse =
                            parseBool(text, "--virtual-mouse");
                    },
                    [](const settings::Settings &settings) {
                        return boolText(settings.android.virtualMouse);
                    } },
                  { "vcursor_scale", "--vcursor-scale", "FACTOR",
                    "number from 0 to 1", "Virtual mouse cursor scale",
                    [](settings::Settings &settings, std::string_view text) {
                        settings.android.cursorScale =
                            parseFraction(text, "--vcursor-scale");
                    },
                    [](const settings::Settings &settings) {
                        return floatText(settings.android.cursorScale);
                    } } });
#endif
            return specs;
        }
    } // namespace

    const std::vector<SettingSpec> &SettingSpecs() {
        static const std::vector<SettingSpec> specs = makeSpecs();
        return specs;
    }

    void RegisterSettingsArguments(argparse::ArgumentParser &parser) {
        for(const auto &spec : SettingSpecs()) {
            if(spec.booleanFlag) {
                parser.add_argument(std::string(spec.flag))
                    .nargs(0)
                    .implicit_value(true)
                    .default_value(false)
                    .help(std::string(spec.help));
                continue;
            }
            parser.add_argument(std::string(spec.flag))
                .append()
                .metavar(std::string(spec.valueName))
                .help(std::string(spec.help));
        }
    }

    void BuildSettings(const argparse::ArgumentParser &parser,
                       settings::Settings &settings) {
        for(const auto &spec : SettingSpecs()) {
            if(spec.booleanFlag) {
                spec.apply(settings,
                           parser.get<bool>(std::string(spec.flag)) ? "true"
                                                                    : "false");
                continue;
            }
            if(!parser.is_used(std::string(spec.flag)))
                continue;
            const auto values =
                parser.get<std::vector<std::string>>(std::string(spec.flag));
            spec.apply(settings, values.back());
        }
    }

    std::string ListSettingsSchema() {
        const settings::Settings defaults;
        std::string result;
        for(const auto &spec : SettingSpecs()) {
            result += spec.id;
            result += '\t';
            result += spec.flag;
            result += '\t';
            result += spec.accepted;
            result += '\t';
            result += spec.read(defaults);
            result += '\n';
        }
        return result;
    }
} // namespace krkr::launch
