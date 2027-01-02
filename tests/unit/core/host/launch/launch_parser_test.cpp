#include "TVPPlatform.h"
#include "launch/LaunchTarget.h"
#include "launch/cli/LaunchParser.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <stdexcept>
#include <vector>

using namespace krkr::launch;

TEST_CASE("desktop launch accepts explicit and positional UTF-8 paths",
          "[launch]") {
    const std::string path = "游戏 folder/data.xp3";
    for(const auto &args :
        std::vector<std::vector<std::string>>{ { path },
                                               { "--game", path },
                                               { "--game=" + path },
                                               { "--xp3", path },
                                               { "--xp3=" + path } }) {
        const auto settings = Parse(args);
        REQUIRE(settings.launch.game->u8string() == path);
        REQUIRE_FALSE(settings.launch.help);
    }
    REQUIRE_FALSE(Parse({}).launch.game);
    REQUIRE(Parse({ "--help" }).launch.help);
    REQUIRE(Parse({ "-h" }).launch.help);
    REQUIRE(Parse({ "--build-info" }).launch.buildInfo);
    REQUIRE(Parse({ "--version" }).launch.version);
}

TEST_CASE("desktop launch rejects ambiguous and malformed arguments",
          "[launch]") {
    for(const auto &args : std::vector<std::vector<std::string>>{
            { "--game" },
            { "--game", "--help" },
            { "--game=" },
            { "" },
            { "a", "b" },
            { "a", "--game", "b" },
            { "--config", "a" },
            { "--unknown" },
            { "-" },
            { "--", "path" },
            { "--", "--game" },
            { "--", "-=x" },
            { "--loglevel" },
            { "--set", "renderer=software" } })
        REQUIRE_THROWS_AS(Parse(args), std::invalid_argument);
}

TEST_CASE("desktop engine options preserve values and order", "[launch]") {
    const auto settings =
        Parse({ "-loglevel", "warn", "--game", "game", "--", "-debug",
                "-name=a=b", "-empty=", "-debug=no" });
    REQUIRE(settings.launch.engineOptions.size() == 6);
    REQUIRE(settings.launch.engineOptions[0].name == "-loglevel");
    REQUIRE(settings.launch.engineOptions[0].value == "warn");
    REQUIRE(settings.launch.engineOptions[1].value == "yes");
    REQUIRE(settings.launch.engineOptions[2].value == "a=b");
    REQUIRE(settings.launch.engineOptions[3].value.empty());
    REQUIRE(settings.launch.engineOptions[4].value == "no");
    REQUIRE(settings.launch.engineOptions[5].name == "-forcelog");
    REQUIRE(settings.launch.engineOptions[5].value == "yes");
    REQUIRE(Parse({ "--loglevel=error" }).launch.engineOptions[1].value ==
            "error");
}

TEST_CASE("desktop launch has no host selector", "[launch]") {
    for(const char *removed :
        { "--host", "--host=sdl3", "--host=cocos", "--host=unknown" })
        REQUIRE_THROWS_AS(Parse({ removed, "demo" }), std::invalid_argument);
    REQUIRE(HelpText().find("--host") == std::string::npos);
    REQUIRE(HelpText().find("--build-info") != std::string::npos);
    REQUIRE(HelpText().find("--version") != std::string::npos);
}

TEST_CASE("desktop settings are first-class typed options", "[launch]") {
    const auto parsed =
        Parse({ "--default-font=initial.ttf", "--default-font=字体=a.ttf",
                "--force-default-font=1", "--memory-usage=high",
                "--user-language=zh_cn", "game", "--", "-renderer=legacy" });
    REQUIRE(parsed.font.defaultFont == "字体=a.ttf");
    REQUIRE(parsed.font.forceDefaultFont);
    REQUIRE(parsed.performance.memoryUsage ==
            krkr::settings::MemoryUsage::High);
    REQUIRE(parsed.launch.engineOptions.size() == 2);
    REQUIRE(parsed.launch.engineOptions.front().value == "legacy");
    REQUIRE(parsed.launch.engineOptions.back().name == "-forcelog");
    REQUIRE(parsed.launch.engineOptions.back().value == "yes");
    REQUIRE(Parse({ "--list-settings" }).launch.listSettings);
    REQUIRE(Parse({ "--default-font=" }).font.defaultFont.empty());

    for(const char *invalid :
        { "--renderer", "--renderer=vulkan", "--force-default-font=2",
          "--memory-usage=zero", "--software-draw-thread=2",
          "--software-texture=none", "--user-language" })
        REQUIRE_THROWS_AS(Parse({ "game", invalid }), std::invalid_argument);
}

TEST_CASE("desktop launch parses headless, control and deterministic modes",
          "[launch]") {
    REQUIRE_FALSE(Parse({ "demo" }).run.headless);
    REQUIRE_FALSE(Parse({ "demo" }).run.control);
    REQUIRE(Parse({ "demo" }).run.frames == -1);
    REQUIRE_FALSE(Parse({ "demo" }).run.seed.has_value());

    const auto headless = Parse({ "demo", "--headless" });
    REQUIRE(headless.run.headless);
    REQUIRE_FALSE(headless.run.control);
    REQUIRE(headless.run.frames == -1);

    const auto control = Parse({ "demo", "--rpc=stdio" });
    REQUIRE(control.run.control);
    REQUIRE_FALSE(control.run.headless);

    const auto both = Parse({ "demo", "--headless", "--rpc=stdio" });
    REQUIRE(both.run.headless);
    REQUIRE(both.run.control);

    const auto budget = Parse({ "demo", "--frames", "120" });
    REQUIRE_FALSE(budget.run.headless);
    REQUIRE(budget.run.frames == 120);
    REQUIRE(Parse({ "demo", "--frames=0" }).run.frames == 0);

    const auto seeded = Parse({ "demo", "--seed=7" });
    REQUIRE_FALSE(seeded.run.headless);
    REQUIRE(seeded.run.seed.value() == 7u);
    REQUIRE(Parse({ "demo", "--seed", "42" }).run.seed.value() == 42u);
    REQUIRE_FALSE(Parse({ "demo", "--headless" }).run.seed.has_value());
    REQUIRE_FALSE(Parse({ "demo" }).run.virtualClock);
    REQUIRE(Parse({ "demo", "--virtual-clock" }).run.virtualClock);

    for(const char *invalid :
        { "--rpc=http", "--rpc=", "--frames=", "--frames=-1", "--frames=abc",
          "--frames", "--seed=", "--seed=-1", "--seed=abc", "--seed=4294967296",
          "--seed" })
        REQUIRE_THROWS_AS(Parse({ "demo", invalid }), std::invalid_argument);
}

TEST_CASE("dialog selection preserves independent game and clock settings",
          "[launch][dialog]") {
    using krkr::settings::DialogMode;
    const auto defaults = Parse({ "demo" });
    CHECK(defaults.launch.dialog == DialogMode::Auto);
    CHECK_FALSE(defaults.launch.dialogResult);
    CHECK(Parse({ "demo", "--dialog=auto" }).launch.dialog == DialogMode::Auto);
    CHECK(Parse({ "demo", "--dialog=native" }).launch.dialog ==
          DialogMode::Native);
#ifdef KRKR2_ENABLE_TGUI_DIALOG
    CHECK(Parse({ "demo", "--dialog=tgui" }).launch.dialog == DialogMode::Tgui);
    CHECK(HelpText().find("tgui") != std::string::npos);
#else
    CHECK_THROWS_AS(Parse({ "demo", "--dialog=tgui" }), std::invalid_argument);
#endif
    CHECK_THROWS_AS(Parse({ "demo", "--dialog=tgui", "--headless" }),
                    std::invalid_argument);
    const auto memory = Parse({ "demo", "--dialog", "headless" });
    const auto remote = Parse({ "demo", "--dialog=stdio" });
    const auto shared =
        Parse({ "demo", "--dialog=stdio", "--launcher-events=dialog" });
    CHECK(shared.launch.dialog == DialogMode::Stdio);
    CHECK(shared.launch.launcherEvents);
    CHECK(memory.launch.dialog == DialogMode::Headless);
    CHECK(remote.launch.dialog == DialogMode::Stdio);
    for(const auto *game : { &memory, &remote }) {
        CHECK_FALSE(game->run.headless);
        CHECK_FALSE(game->run.control);
        CHECK_FALSE(game->run.virtualClock);
        CHECK_FALSE(game->run.seed);
        CHECK(game->launch.engineOptions.size() ==
              defaults.launch.engineOptions.size());
    }
    const auto controlled =
        Parse({ "demo", "--headless", "--rpc=stdio", "--dialog=headless",
                "--dialog-result=57" });
    CHECK(controlled.run.headless);
    CHECK(controlled.run.control);
    CHECK(controlled.launch.dialogResult == 57);
    CHECK(Parse({ "demo", "--dialog=headless", "--dialog-result", "-23" })
              .launch.dialogResult == -23);
    CHECK(Parse({ "demo", "--dialog=headless", "--dialog-result=0" })
              .launch.dialogResult == 0);
    CHECK(HelpText().find("--dialog") != std::string::npos);
    CHECK(HelpText().find("--dialog-result") != std::string::npos);
}

TEST_CASE("dialog options reject invalid results and conflicting stdio owners",
          "[launch][dialog]") {
    for(auto arg : { "--dialog=", "--dialog=unknown", "--dialog-result=1" })
        CHECK_THROWS_AS(Parse({ "demo", arg }), std::invalid_argument);
    for(auto value : { "", "abc", "4.5", "23a", "2147483648", "-2147483649" })
        CHECK_THROWS_AS(Parse({ "demo", "--dialog=headless",
                                std::string("--dialog-result=") + value }),
                        std::invalid_argument);
    for(auto conflict :
        { "--headless", "--rpc=stdio", "--launcher-events=stdio", "--probe",
          "--probe-image=1", "--help", "--list-settings", "--build-info",
          "--version", "--dialog-result=2" })
        CHECK_THROWS_AS(Parse({ "demo", "--dialog=stdio", conflict }),
                        std::invalid_argument);
    CHECK_THROWS_AS(Parse({ "--dialog=stdio" }), std::invalid_argument);
    CHECK_THROWS_AS(Parse({ "demo", "--launcher-events=dialog" }),
                    std::invalid_argument);
    CHECK_THROWS_AS(
        Parse({ "demo", "--launcher-events=dialog", "--dialog=native" }),
        std::invalid_argument);
    CHECK_THROWS_AS(Parse({ "demo", "--launcher-events=dialog",
                            "--dialog=stdio", "--rpc=stdio" }),
                    std::invalid_argument);
}

TEST_CASE("desktop launch forwards the script backend choice", "[launch]") {
    const auto ciallang =
        Parse({ "demo", "--script-backend=ciallang", "--", "-debug" });
    REQUIRE(ciallang.launch.engineOptions.size() == 3);
    REQUIRE(ciallang.launch.engineOptions.front().name == "-debug");
    REQUIRE(ciallang.launch.engineOptions[1].name == "-scriptbackend");
    REQUIRE(ciallang.launch.engineOptions[1].value == "ciallang");
    REQUIRE(ciallang.launch.engineOptions.back().name == "-forcelog");
    REQUIRE(ciallang.launch.engineOptions.back().value == "yes");
    REQUIRE(ciallang.launch.scriptBackend ==
            krkr::settings::ScriptBackend::Ciallang);

    const auto tjs2 = Parse({ "--script-backend", "tjs2", "demo" });
    REQUIRE(tjs2.launch.engineOptions.size() == 2);
    REQUIRE(tjs2.launch.engineOptions[0].value == "tjs2");
    REQUIRE(tjs2.launch.engineOptions[1].name == "-forcelog");
    REQUIRE(tjs2.launch.engineOptions[1].value == "yes");

    REQUIRE(Parse({ "demo" }).launch.engineOptions.size() == 1);
    REQUIRE(Parse({ "demo" }).launch.engineOptions[0].name == "-forcelog");

    for(const char *invalid :
        { "--script-backend", "--script-backend=", "--script-backend=java",
          "--script-backend=Ciallang" })
        REQUIRE_THROWS_AS(Parse({ "demo", invalid }), std::invalid_argument);
}

TEST_CASE("help and schema are generated from the same parser", "[launch]") {
    const auto help = HelpText();
    // t5：渲染后端只有 GPU，`--renderer` 已经从选项表删除。
    REQUIRE(help.find("--renderer") == std::string::npos);
    REQUIRE(help.find("--default-font") != std::string::npos);
    REQUIRE(help.find("--set") == std::string::npos);
    const auto schema = ListSettings();
    REQUIRE(schema.find("renderer\t--renderer") == std::string::npos);
    // 传进来必须按"未知选项"失败，而不是被静默忽略。
    REQUIRE_THROWS_AS(Parse({ "game", "--renderer=hardware" }),
                      std::invalid_argument);
#if defined(TVP_PLATFORM_ANDROID)
    REQUIRE(schema.find("fps_limit\t--fps-limit") != std::string::npos);
#endif
}

TEST_CASE("show fps is a cross-platform boolean render flag", "[launch]") {
    const auto schema = ListSettings();
    REQUIRE(schema.find("show_fps\t--show-fps\tbool\tfalse") !=
            std::string::npos);
    const auto help = HelpText();
    REQUIRE(help.find("--show-fps") != std::string::npos);

    REQUIRE_FALSE(Parse({ "demo" }).render.showFps);
    REQUIRE(Parse({ "demo", "--show-fps" }).render.showFps);
    REQUIRE(Parse({ "--show-fps", "demo" }).render.showFps);

    for(const char *invalid :
        { "--show-fps=0", "--show-fps=1", "--show-fps=false", "--show-fps=true",
          "--show-fps=" })
        REQUIRE_THROWS_AS(Parse({ "demo", invalid }), std::invalid_argument);
    REQUIRE_THROWS_AS(Parse({ "demo", "--show-fps", "1" }),
                      std::invalid_argument);
}

TEST_CASE("super resolution and frame interpolation settings validate values",
          "[launch]") {
    const auto defaults = Parse({ "demo" });
    REQUIRE(defaults.render.superResolution ==
            krkr::settings::SuperResolutionMode::Off);
    REQUIRE(defaults.render.srSharpness == 0.5f);
    REQUIRE(defaults.render.frameInterpolation ==
            krkr::settings::FrameInterpolationMode::Off);
    REQUIRE(defaults.render.fiTarget == 60);

    const auto fsr = Parse({ "demo", "--sr-mode=fsr1", "--sr-sharpness=0.75",
                             "--fi-mode=blend", "--fi-target=60" });
    REQUIRE(fsr.render.superResolution ==
            krkr::settings::SuperResolutionMode::Fsr1);
    REQUIRE(fsr.render.srSharpness == 0.75f);
    REQUIRE(fsr.render.frameInterpolation ==
            krkr::settings::FrameInterpolationMode::Blend);

    const auto lanczos =
        Parse({ "demo", "--sr-mode", "lanczos", "--fi-mode", "flow" });
    REQUIRE(lanczos.render.superResolution ==
            krkr::settings::SuperResolutionMode::Lanczos);
    REQUIRE(lanczos.render.frameInterpolation ==
            krkr::settings::FrameInterpolationMode::Flow);

    for(const char *invalid :
        { "--sr-mode=anime4k", "--sr-mode=", "--sr-sharpness=1.5",
          "--sr-sharpness=-0.1", "--fi-mode=offf", "--fi-target=120" })
        REQUIRE_THROWS_AS(Parse({ "demo", invalid }), std::invalid_argument);

    const auto schema = ListSettings();
    REQUIRE(schema.find("sr_mode\t--sr-mode\toff|fsr1|lanczos\toff") !=
            std::string::npos);
    REQUIRE(schema.find("sr_sharpness\t--sr-sharpness\t") != std::string::npos);
    REQUIRE(schema.find("fi_mode\t--fi-mode\toff|blend|flow\toff") !=
            std::string::npos);
    REQUIRE(schema.find("fi_target\t--fi-target\t60\t60") != std::string::npos);
}

TEST_CASE("desktop language alias wins over user language", "[launch][i18n]") {
    const auto parsed = Parse(
        { "--game", "demo", "--language", "zh-CN", "--user-language=en_us" });
    REQUIRE(parsed.locale.userLanguage == "zh-CN");
    REQUIRE(Parse({ "--language=ja_jp" }).locale.userLanguage == "ja_jp");
    REQUIRE_THROWS_AS(Parse({ "--language" }), std::invalid_argument);
    REQUIRE_THROWS_AS(Parse({ "--language=" }), std::invalid_argument);
    REQUIRE_THROWS_AS(Parse({ "--language=zh cn" }), std::invalid_argument);
}

TEST_CASE("desktop log options validate rotation and enable capture",
          "[launch]") {
    const auto settings =
        Parse({ "--log-dir=日志", "--log-max-size=2", "--log-max-files=4",
                "--export-logs=run.zip", "game" });
    REQUIRE(settings.launch.logArchive->filename() == "run.zip");
    const auto &opts = settings.launch.engineOptions;
    REQUIRE(opts.size() == 4);
    REQUIRE(opts[0].name == "-log-dir");
    REQUIRE(std::filesystem::u8path(opts[0].value).is_absolute());
    REQUIRE(opts[1].value == "2");
    REQUIRE(opts[2].value == "4");
    REQUIRE(opts[3].name == "-forcelog");
    REQUIRE(opts[3].value == "yes");
    REQUIRE(Parse({ "--log-file", "-forcelog=clear" })
                .launch.engineOptions.back()
                .value == "clear");
    const auto defaults = Parse({ "game" });
    REQUIRE(defaults.launch.engineOptions.size() == 1);
    REQUIRE(defaults.launch.engineOptions.front().name == "-forcelog");
    REQUIRE(defaults.launch.engineOptions.front().value == "yes");
    const auto explicitLog = Parse({ "--log-file", "game" });
    REQUIRE(explicitLog.launch.engineOptions.size() == 1);
    REQUIRE(explicitLog.launch.engineOptions.front().name == "-forcelog");
    REQUIRE(explicitLog.launch.engineOptions.front().value == "yes");
    for(auto arg :
        { "--log-max-files=0", "--log-max-files=101", "--log-max-size=1025",
          "--log-max-size=foo", "--export-logs=game.xp3" })
        REQUIRE_THROWS_AS(Parse({ arg }), std::invalid_argument);
}

TEST_CASE("desktop launcher modes preserve realtime defaults", "[launch]") {
    auto events = Parse({ "--game", "fixture", "--launcher-events=stdio" });
    REQUIRE(events.launch.launcherEvents);
    CHECK_FALSE(events.run.control);
    CHECK_FALSE(events.run.virtualClock);
    CHECK_FALSE(events.run.headless);
    CHECK(Parse({ "--game", "fixture", "--probe" }).launch.probe);
    CHECK(Parse({ "--game", "fixture", "--probe", "--probe-images" })
              .launch.probeImages);
    CHECK_THROWS_AS(Parse({ "--game", "fixture", "--probe-images" }),
                    std::invalid_argument);
    CHECK_THROWS_AS(
        Parse({ "--game", "fixture", "--probe-images", "--probe-image=1" }),
        std::invalid_argument);
    CHECK(Parse({ "--game", "fixture", "--probe-image=2" }).launch.probeImage ==
          2);
    for(auto mode : { "--rpc=stdio", "--launcher-events=stdio", "--headless",
                      "--seed=1", "--probe-image=1" })
        CHECK_THROWS_AS(Parse({ "--game", "fixture", "--probe", mode }),
                        std::invalid_argument);
    CHECK_THROWS_AS(Parse({ "--game", "fixture", "--launcher-events=stdio",
                            "--rpc=stdio" }),
                    std::invalid_argument);
    CHECK_THROWS_AS(Parse({ "--game", "fixture", "--probe-image=10" }),
                    std::invalid_argument);
}
