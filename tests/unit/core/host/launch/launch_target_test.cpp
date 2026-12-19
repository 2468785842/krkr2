#include "launch/LaunchTarget.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace krkr::launch;
namespace fs = std::filesystem;

namespace {
    void append16(std::vector<unsigned char> &out, std::uint16_t value) {
        out.push_back(static_cast<unsigned char>(value & 255));
        out.push_back(static_cast<unsigned char>((value >> 8) & 255));
    }
    void append32(std::vector<unsigned char> &out, std::uint32_t value) {
        for(int i = 0; i < 4; ++i)
            out.push_back(static_cast<unsigned char>((value >> (i * 8)) & 255));
    }
    void append64(std::vector<unsigned char> &out, std::uint64_t value) {
        for(int i = 0; i < 8; ++i)
            out.push_back(static_cast<unsigned char>((value >> (i * 8)) & 255));
    }
    std::vector<unsigned char> chunk(const std::string &tag,
                                     const std::vector<unsigned char> &body) {
        std::vector<unsigned char> result(tag.begin(), tag.end());
        append64(result, body.size());
        result.insert(result.end(), body.begin(), body.end());
        return result;
    }

    struct Project {
        fs::path root = fs::temp_directory_path() /
            ("krkr2-launch-" +
             std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()));
        Project() {
            if(!fs::create_directory(root))
                throw std::runtime_error(
                    "Cannot create isolated launch fixture");
        }
        ~Project() {
            std::error_code error;
            fs::remove_all(root, error);
        }
        void file(const fs::path &name) {
            std::ofstream(root / name) << "fixture";
        }
        void archive(const fs::path &name,
                     const std::string &entry = "startup.tjs") {
            std::vector<unsigned char> info;
            append32(info, 0);
            append64(info, 1);
            append64(info, 1);
            append16(info, static_cast<std::uint16_t>(entry.size()));
            for(unsigned char c : entry) {
                info.push_back(c);
                info.push_back(0);
            }
            auto file = chunk("File", chunk("info", info));
            std::vector<unsigned char> index(1, 0);
            append64(index, file.size());
            index.insert(index.end(), file.begin(), file.end());
            std::ofstream out(root / name, std::ios::binary);
            out.write("XP3\r\n \n\x1a\x8b\x67\x01", 11);
            std::vector<unsigned char> offset;
            append64(offset, 19);
            out.write(reinterpret_cast<const char *>(offset.data()), 8);
            out.write(reinterpret_cast<const char *>(index.data()),
                      static_cast<std::streamsize>(index.size()));
        }
    };
} // namespace

TEST_CASE("desktop directory launch finds XP3 archives containing startup",
          "[launch]") {
    Project project;
    REQUIRE_THROWS_AS(ResolveTarget(project.root), std::invalid_argument);
    project.archive("other.xp3", "nested/startup.tjs");
    REQUIRE_THROWS_AS(ResolveTarget(project.root), std::invalid_argument);
    project.archive("game.xp3");
    REQUIRE(ResolveTarget(project.root) == project.root / "game.xp3");
    project.archive("data.xp3", "nested/startup.tjs");
    REQUIRE(ResolveTarget(project.root) == project.root / "game.xp3");
    project.archive("data.xp3");
    REQUIRE(ResolveTarget(project.root) == project.root / "data.xp3");
    project.file("startup.tjs");
    REQUIRE(fs::equivalent(ResolveTarget(project.root), project.root));
    REQUIRE(ResolveTarget(project.root).generic_u8string().back() == '/');
    REQUIRE(ResolveTarget(project.root / "data.xp3") ==
            project.root / "data.xp3");
    REQUIRE_THROWS_AS(ResolveTarget(project.root / "missing"),
                      std::invalid_argument);
    REQUIRE_THROWS_AS(ResolveTarget({}), std::invalid_argument);
}

TEST_CASE("desktop resolution handles Unicode and rejects directories named "
          "like scripts",
          "[launch]") {
    Project project;
    const auto game = project.root / fs::u8path("测试 游戏");
    fs::create_directory(game);
    fs::create_directory(game / "startup.tjs");
    fs::create_directory(game / "data.xp3");
    REQUIRE_THROWS_AS(ResolveTarget(game), std::invalid_argument);
    const auto archive = game / fs::u8path("测试.xp3");
    std::ofstream(archive) << "archive content is validated by runtime";
    REQUIRE(ResolveTarget(archive) == archive);
    REQUIRE(ResolveTarget(archive.parent_path() / "." / archive.filename()) ==
            archive);
}
