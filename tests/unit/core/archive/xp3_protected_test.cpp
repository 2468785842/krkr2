//
// 受保护 XP3 条目的可诊断性（方案 B+：索引保留保护位 + 无解码器时按归档提示
// 一次 + KRKR2_XP3_PROTECTED=reject|warn|silent）。
//
// 背景见
// .agents/notes/proposed/architecture/2026-12-12-protected-xp3-silent-extract.md：
// 以前 TVP_XP3_FILE_PROTECTED 只在建索引时被读一次、然后丢掉，读路径拿到的
// "存储字节"可能是密文却没有任何日志。这些用例锁住三件事：
//   1. 索引里保留 IsProtected；
//   2. 无解码器时按归档去重打一行 `[archive] protected xp3 entry served as
//      stored (no decoder): <archive> > <name> (+N more)`，有解码器时不打；
//   3. 三种模式：reject 抛（消息含归档名与条目名）、warn 一行、silent 不打；
//      未受保护归档三种模式都不产生新日志。
//
// 夹具由 make_fixtures.py 生成（flags=0x80000000 的明文与密文各一份）。
//

#include "TVPPlatform.h"
#include <catch2/catch_test_macros.hpp>

#include "headless_runtime.h"
#if defined(KRKR2_ARCHIVE_TEST_XP3)
#include "archive/xp3/XP3Archive.h"
#include "log/TVPLog.h"
#include "ArchiveRegistry.h"
#endif

#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#if defined(KRKR2_ARCHIVE_TEST_XP3)

namespace {

    constexpr const char *kPrefix =
        "[archive] protected xp3 entry served as stored (no decoder):";

    // 只收警告及以上级别：引擎的 info 行（"Reading XP3 ..."）不算诊断行。
    class CaptureSink final : public ITVPSink {
    public:
        void write(TVPLogLevel level, const char *,
                   const std::string &message) override {
            if(level == TVPLogLevel::Warn || level == TVPLogLevel::Error ||
               level == TVPLogLevel::Fatal) {
                lines.push_back(message);
            }
        }
        std::vector<std::string> lines;
    };

    struct LogCapture {
        LogCapture() {
            auto sink = std::make_unique<CaptureSink>();
            sink_ = sink.get();
            TVPRegisterLogSink(std::move(sink));
        }
        ~LogCapture() { TVPUnregisterAllLogSinks(); }
        LogCapture(const LogCapture &) = delete;
        LogCapture &operator=(const LogCapture &) = delete;

        [[nodiscard]] size_t count() const {
            size_t found = 0;
            for(const auto &line : sink_->lines) {
                if(line.find(kPrefix) != std::string::npos)
                    ++found;
            }
            return found;
        }
        [[nodiscard]] std::string first() const {
            for(const auto &line : sink_->lines) {
                if(line.find(kPrefix) != std::string::npos)
                    return line;
            }
            return {};
        }

    private:
        CaptureSink *sink_ = nullptr;
    };

    // 打开夹具前把 XP3 造档器装上；析构时清空，避免影响别的测试文件。
    struct Xp3Registry {
        Xp3Registry() {
            TVPClearArchiveCreators();
            TVPRegisterArchiveCreator(tTVPXP3Archive::Create);
        }
        ~Xp3Registry() { TVPClearArchiveCreators(); }
    };

    void setMode(const char *value) {
#if defined(TVP_PLATFORM_WINDOWS)
        _putenv_s(TVP_XP3_PROTECTED_ENV, value ? value : "");
#else
        if(value)
            setenv(TVP_XP3_PROTECTED_ENV, value, 1);
        else
            unsetenv(TVP_XP3_PROTECTED_ENV);
#endif
    }

    struct OpenArchive {
        // tTVPArchive 是引用计数对象：只能用 Release() 归还，不能 delete。
        tTVPXP3Archive *xp3 = nullptr;

        explicit OpenArchive(const char *filename) {
            const std::string path =
                std::string(KRKR2_ARCHIVE_TEST_DATA) + "/" + filename;
            xp3 = static_cast<tTVPXP3Archive *>(
                TVPOpenArchive(ttstr(path), true));
        }
        ~OpenArchive() {
            if(xp3)
                xp3->Release();
        }
        [[nodiscard]] tjs_uint indexOf(const char *name) const {
            for(tjs_uint i = 0; i < xp3->ItemVector.size(); ++i) {
                if(xp3->ItemVector[i].Name == ttstr(name))
                    return i;
            }
            return static_cast<tjs_uint>(-1);
        }
        std::string read(tjs_uint index) const {
            std::unique_ptr<tTJSBinaryStream> stream{ xp3->CreateStreamByIndex(
                index) };
            std::string text(stream->GetSize(), '\0');
            if(!text.empty())
                stream->ReadBuffer(text.data(),
                                   static_cast<tjs_uint>(text.size()));
            return text;
        }
    };

} // namespace

TEST_CASE("protected xp3 entries keep their protection bit in the index",
          "[archive][xp3-protected]") {
    Xp3Registry registry;
    OpenArchive open("protected-plain.xp3");
    REQUIRE(open.xp3);
    REQUIRE(open.xp3->ItemVector.size() == 2);
    CHECK(open.xp3->ItemVector[0].IsProtected);
    CHECK(open.xp3->ItemVector[1].IsProtected);
    CHECK(open.xp3->GetProtectedItemCount() == 2);

    OpenArchive plain("plain.xp3");
    REQUIRE(plain.xp3);
    REQUIRE(plain.xp3->ItemVector.size() == 1);
    CHECK_FALSE(plain.xp3->ItemVector[0].IsProtected);
    CHECK(plain.xp3->GetProtectedItemCount() == 0);
}

TEST_CASE("warn mode logs one line per archive and serves the stored bytes",
          "[archive][xp3-protected]") {
    Xp3Registry registry;
    setMode("warn");
    LogCapture capture;
    OpenArchive open("protected-plain.xp3");
    REQUIRE(open.xp3);

    const tjs_uint index = open.indexOf("protected.txt");
    REQUIRE(index != static_cast<tjs_uint>(-1));
    // 明文夹具：按存储字节返回，内容原样可读。
    CHECK(open.read(index) == "protected-plain-body");
    CHECK(capture.count() == 1);
    const std::string line = capture.first();
    CHECK(line.find("protected-plain.xp3") != std::string::npos);
    CHECK(line.find("protected.txt") != std::string::npos);
    // 该归档共 2 条受保护条目 → 另一条计数为 (+1 more)。
    CHECK(line.find("(+1 more)") != std::string::npos);

    // 再读同一条目、以及第二条受保护条目：按归档去重，仍然只有一行。
    CHECK(open.read(index) == "protected-plain-body");
    const tjs_uint second = open.indexOf("protected2.txt");
    REQUIRE(second != static_cast<tjs_uint>(-1));
    CHECK(open.read(second) == "protected-second-body");
    CHECK(capture.count() == 1);
}

TEST_CASE("a ciphertext protected entry is served verbatim in warn mode",
          "[archive][xp3-protected]") {
    Xp3Registry registry;
    setMode("warn");
    LogCapture capture;
    OpenArchive open("protected-cipher.xp3");
    REQUIRE(open.xp3);
    const tjs_uint index = open.indexOf("cipher.bin");
    REQUIRE(index != static_cast<tjs_uint>(-1));
    const std::string body = open.read(index);
    CHECK(body.size() == 16);
    CHECK(static_cast<unsigned char>(body[0]) == 0x9f);
    CHECK(capture.count() == 1);
    CHECK(capture.first().find("cipher.bin") != std::string::npos);
}

TEST_CASE("silent mode serves the bytes without logging",
          "[archive][xp3-protected]") {
    Xp3Registry registry;
    setMode("silent");
    LogCapture capture;
    OpenArchive open("protected-plain.xp3");
    REQUIRE(open.xp3);
    CHECK(open.read(open.indexOf("protected.txt")) == "protected-plain-body");
    CHECK(capture.count() == 0);
}

TEST_CASE("reject mode throws with the archive and entry name",
          "[archive][xp3-protected]") {
    Xp3Registry registry;
    setMode("reject");
    LogCapture capture;
    OpenArchive open("protected-plain.xp3");
    REQUIRE(open.xp3);
    const tjs_uint index = open.indexOf("protected.txt");
    REQUIRE(index != static_cast<tjs_uint>(-1));

    bool thrown = false;
    try {
        open.read(index);
    } catch(const std::exception &error) {
        thrown = true;
        const std::string what = error.what();
        CHECK(what.find("protected-plain.xp3") != std::string::npos);
        CHECK(what.find("protected.txt") != std::string::npos);
    }
    CHECK(thrown);
    // reject 不落警告行（宁可抛，不静默也不刷日志）。
    CHECK(capture.count() == 0);
}

TEST_CASE("an installed decoder suppresses the warning and the rejection",
          "[archive][xp3-protected]") {
    Xp3Registry registry;
    setMode("reject");
    LogCapture capture;
    struct FilterGuard {
        ~FilterGuard() { TVPSetXP3ArchiveExtractionFilter(nullptr); }
    } guard;
    // 只是"存在解码器"；内容改写与否不影响诊断判据。
    TVPSetXP3ArchiveExtractionFilter(
        [](tTVPXP3ExtractionFilterInfo *, tTJSVariant *) {});

    OpenArchive open("protected-plain.xp3");
    REQUIRE(open.xp3);
    // 有解码器时连 reject 都不生效（解密由解码器负责）。
    CHECK(open.read(open.indexOf("protected.txt")) == "protected-plain-body");
    CHECK(capture.count() == 0);
}

TEST_CASE("unprotected archives never log in any mode",
          "[archive][xp3-protected]") {
    Xp3Registry registry;
    for(const char *mode : { "reject", "warn", "silent" }) {
        setMode(mode);
        LogCapture capture;
        OpenArchive open("plain.xp3");
        REQUIRE(open.xp3);
        CHECK(open.read(0) == "plain-body");
        CHECK(capture.count() == 0);
    }
    setMode(nullptr);
}

TEST_CASE("repack drops the protection bit instead of pretending to keep it",
          "[archive][xp3-protected]") {
    // 重打包换成 7z 容器，File 条目没有保护位；决定是"丢弃 + 提示一次"。
    // 与 XP3ArchiveRepack.cpp 里的 static_assert 是同一条决定。
    STATIC_REQUIRE(TVPXP3RepackDropsProtectionBit);
}

#endif // KRKR2_ARCHIVE_TEST_XP3
