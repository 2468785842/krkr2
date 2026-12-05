#include "tjsCommHead.h"

#include "CharacterSet.h"
#include "StorageIntf.h"
#include "StorageEngineAccess.h"
#include "MsgIntf.h"
#include "DebugIntf.h"

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

namespace {
    // L1 差分用的存储访问轨迹：设 KRKR2_TRACE_STORAGE=<输出文件> 即逐行写出
    // {"t":"storage_open","name":"..."}，schema 与 tools/reference-exe/frida
    // 下原版侧的 JSONL 一致。未设置时完全空转（不做转换、不加锁）。
    class tTVPStorageTrace {
    public:
        tTVPStorageTrace() {
            const char *path = std::getenv("KRKR2_TRACE_STORAGE");
            if(path == nullptr || *path == '\0')
                return;
            const char *limit = std::getenv("KRKR2_TRACE_STORAGE_LIMIT");
            if(limit != nullptr && *limit != '\0')
                limit_ = std::strtoull(limit, nullptr, 10);
            fp_ = std::fopen(path, "wb");
            enabled_ = fp_ != nullptr;
        }

        ~tTVPStorageTrace() {
            if(fp_ != nullptr)
                std::fclose(fp_);
        }

        void log(const ttstr &name, bool write) {
            if(!enabled_)
                return;
            std::lock_guard<std::mutex> lock(mutex_);
            if(!enabled_ || seq_ >= limit_)
                return;
            ++seq_;
            std::fputs("{\"t\":\"storage_open\",\"name\":\"", fp_);
            writeEscaped(toUtf8(name));
            std::fputs(write ? "\",\"write\":true}\n" : "\",\"write\":false}\n",
                       fp_);
            std::fflush(fp_);
        }

    private:
        static std::string toUtf8(const ttstr &name) {
            const tjs_char *src = name.c_str();
            if(src == nullptr || *src == 0)
                return std::string();
            tjs_int len = TVPWideCharToUtf8String(src, nullptr);
            if(len <= 0)
                return std::string();
            std::string out;
            out.resize(static_cast<size_t>(len));
            TVPWideCharToUtf8String(src, &out[0]);
            return out;
        }

        void writeEscaped(const std::string &text) {
            for(unsigned char ch : text) {
                switch(ch) {
                    case '"':
                        std::fputs("\\\"", fp_);
                        break;
                    case '\\':
                        std::fputs("\\\\", fp_);
                        break;
                    case '\n':
                        std::fputs("\\n", fp_);
                        break;
                    case '\r':
                        std::fputs("\\r", fp_);
                        break;
                    case '\t':
                        std::fputs("\\t", fp_);
                        break;
                    default:
                        if(ch < 0x20)
                            std::fprintf(fp_, "\\u%04x", ch);
                        else
                            std::fputc(ch, fp_);
                }
            }
        }

        std::mutex mutex_;
        FILE *fp_ = nullptr;
        bool enabled_ = false;
        unsigned long long seq_ = 0;
        unsigned long long limit_ = 100000ULL;
    };

    tTVPStorageTrace &storageTrace() {
        static tTVPStorageTrace instance;
        return instance;
    }
} // namespace

void TVPTraceStorageOpen(const ttstr &name, bool write) {
    storageTrace().log(name, write);
}

//---------------------------------------------------------------------------
// 引擎版 TVPCreateStream（归档 + 存储介质）
//---------------------------------------------------------------------------
static tTJSBinaryStream *_TVPCreateStream(const ttstr &_name,
                                          tjs_uint32 flags) {
    tTJSCriticalSectionHolder cs_holder(TVP_GetCreateStreamCS());

    ttstr name;

    tjs_uint32 access = flags & TJS_BS_ACCESS_MASK;
    if(access == TJS_BS_WRITE)
        name = TVPNormalizeStorageName(_name);
    else
        name = TVPGetPlacedPath(_name);

    if(name.IsEmpty()) {
        if(access >= 1)
            TVPRemoveFromStorageCache(_name);
        TVPThrowExceptionMessage(TVPCannotOpenStorage, _name);
    }

    const tjs_char *sharp_pos = TJS_strchr(name.c_str(), TVPArchiveDelimiter);
    if(sharp_pos) {
        if((flags & TJS_BS_ACCESS_MASK) != TJS_BS_READ)
            TVPThrowExceptionMessage(TVPCannotWriteToArchive);

        ttstr arcname(name, (int)(sharp_pos - name.c_str()));

        tTVPArchive *arc;
        tTJSBinaryStream *stream;
        arc = TVP_ArchiveCacheGet(arcname);
        try {
            ttstr in_arc_name(sharp_pos + 1);
            tTVPArchive::NormalizeInArchiveStorageName(in_arc_name);
            stream = arc->CreateStream(in_arc_name);
        } catch(...) {
            arc->Release();
            if(access >= 1)
                TVPRemoveFromStorageCache(_name);
            throw;
        }
        if(access >= 1)
            TVPRemoveFromStorageCache(_name);
        arc->Release();
        return stream;
    }

    tTJSBinaryStream *stream;
    try {
        stream = TVP_StorageMediaOpen(name, flags);
    } catch(...) {
        if(access >= 1)
            TVPRemoveFromStorageCache(_name);
        throw;
    }
    if(access >= 1)
        TVPRemoveFromStorageCache(_name);
    return stream;
}

tTJSBinaryStream *TVPCreateStream(const ttstr &_name, tjs_uint32 flags) {
    try {
        return _TVPCreateStream(_name, flags);
    } catch(eTJSScriptException &e) {
        if(TJS_strchr(_name.c_str(), '#'))
            e.AppendMessage(
                TJS_W("[") +
                TVPFormatMessage(TVPFilenameContainsSharpWarn, _name) +
                TJS_W("]"));
        throw;
    } catch(eTJSScriptError &e) {
        if(TJS_strchr(_name.c_str(), '#'))
            e.AppendMessage(
                TJS_W("[") +
                TVPFormatMessage(TVPFilenameContainsSharpWarn, _name) +
                TJS_W("]"));
        throw;
    } catch(eTJSError &e) {
        if(TJS_strchr(_name.c_str(), '#'))
            e.AppendMessage(
                TJS_W("[") +
                TVPFormatMessage(TVPFilenameContainsSharpWarn, _name) +
                TJS_W("]"));
        throw;
    } catch(...) {
        if(TJS_strchr(_name.c_str(), '#'))
            TVPAddLog(TVPFormatMessage(TVPFilenameContainsSharpWarn, _name));
        throw;
    }
}
