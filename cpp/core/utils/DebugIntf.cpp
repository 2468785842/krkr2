//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// Utilities for Debugging
//---------------------------------------------------------------------------
#include "TVPPlatform.h"
#include "tjsCommHead.h"

#include <algorithm>
#include "DebugIntf.h"
#include "TVPLog.h"
#include "MsgIntf.h"
#include "TVPFileLog.h"
#include <mutex>
#include "TVPVersion.h"
#include "StorageIntf.h"
#include "SysInitIntf.h"
#include "SysInitImpl.h"

#ifdef ENABLE_DEBUGGER
#include "tjsDebug.h"
#endif // ENABLE_DEBUGGER

#include "Application.h"
#include "SystemControl.h"

//---------------------------------------------------------------------------
// global variables
//---------------------------------------------------------------------------
static tjs_uint TVPLogMaxLines = 2048;

bool TVPAutoLogToFileOnError = true;
bool TVPAutoClearLogOnError = false;
static std::recursive_mutex TVPLogMutex;
static tjs_uint TVPLogToFileRollBack = 100;
static ttstr TVPLogLocation;
ttstr TVPNativeLogLocation;
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
static bool TVPLogSystemShutdown = false;

static void TVPDestroyLogObjects() {
    std::lock_guard lock(TVPLogMutex);
    TVPStopFileLog();
    TVPClearLogHistory();
    TVPLogSystemShutdown = true;
}

//---------------------------------------------------------------------------
tTVPAtExit TVPDestroyLogObjectsAtExit(TVP_ATEXIT_PRI_CLEANUP,
                                      TVPDestroyLogObjects);
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
void (*TVPOnLog)(const ttstr &line) = nullptr;
// this function is invoked when a line is logged
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TVPSetOnLog
//---------------------------------------------------------------------------
void TVPSetOnLog(void (*func)(const ttstr &line)) { TVPOnLog = func; }

//---------------------------------------------------------------------------
static std::vector<tTJSVariantClosure> TVPLoggingHandlerVector;

static void TVPCleanupLoggingHandlerVector() {
    // eliminate empty
    std::vector<tTJSVariantClosure>::iterator i;
    for(i = TVPLoggingHandlerVector.begin(); i != TVPLoggingHandlerVector.end();
        i++) {
        if(!i->Object) {
            i->Release();
            i = TVPLoggingHandlerVector.erase(i);
        } else {
            i++;
        }
    }
}

static void TVPDestroyLoggingHandlerVector() {
    TVPSetOnLog(nullptr);
    std::vector<tTJSVariantClosure>::iterator i;
    for(i = TVPLoggingHandlerVector.begin(); i != TVPLoggingHandlerVector.end();
        i++) {
        i->Release();
    }
    TVPLoggingHandlerVector.clear();
}

static tTVPAtExit
    TVPDestroyLoggingHandlerAtExit(TVP_ATEXIT_PRI_PREPARE,
                                   TVPDestroyLoggingHandlerVector);
//---------------------------------------------------------------------------
static bool TVPInDeliverLoggingEvent = false;

static void _TVPDeliverLoggingEvent(const ttstr &line) // internal
{
    if(!TVPInDeliverLoggingEvent) {
        TVPInDeliverLoggingEvent = true;
        try {
            if(TVPLoggingHandlerVector.size()) {
                bool emptyflag = false;
                tTJSVariant vline(line);
                tTJSVariant *pvline[] = { &vline };
                for(auto &i : TVPLoggingHandlerVector) {
                    if(i.Object) {
                        tjs_error er;
                        try {
                            er = i.FuncCall(0, nullptr, nullptr, nullptr, 1,
                                            pvline, nullptr);
                        } catch(...) {
                            // failed
                            i.Release();
                            i.Object = i.ObjThis = nullptr;
                            throw;
                        }
                        if(TJS_FAILED(er)) {
                            // failed
                            i.Release();
                            i.Object = i.ObjThis = nullptr;
                            emptyflag = true;
                        }
                    } else {
                        emptyflag = true;
                    }
                }

                if(emptyflag) {
                    // the array has empty cell
                    TVPCleanupLoggingHandlerVector();
                }
            }

            if(TVPLoggingHandlerVector.empty()) {
                TVPSetOnLog(nullptr);
            }
        } catch(...) {
            TVPInDeliverLoggingEvent = false;
            throw;
        }
        TVPInDeliverLoggingEvent = false;
    }
}

//---------------------------------------------------------------------------
static void TVPAddLoggingHandler(tTJSVariantClosure clo) {
    std::vector<tTJSVariantClosure>::iterator i;
    i = std::find(TVPLoggingHandlerVector.begin(),
                  TVPLoggingHandlerVector.end(), clo);
    if(i == TVPLoggingHandlerVector.end()) {
        clo.AddRef();
        TVPLoggingHandlerVector.push_back(clo);
        TVPSetOnLog(&_TVPDeliverLoggingEvent);
    }
}

//---------------------------------------------------------------------------
static void TVPRemoveLoggingHandler(tTJSVariantClosure clo) {
    std::vector<tTJSVariantClosure>::iterator i;
    i = std::find(TVPLoggingHandlerVector.begin(),
                  TVPLoggingHandlerVector.end(), clo);
    if(i != TVPLoggingHandlerVector.end()) {
        i->Release();
        i->Object = i->ObjThis = nullptr;
    }

    if(!TVPInDeliverLoggingEvent) {
        TVPCleanupLoggingHandlerVector();
        if(TVPLoggingHandlerVector.empty()) {
            TVPSetOnLog(nullptr);
        }
    }
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TVPAddLog
//---------------------------------------------------------------------------
void TVPAddLog(const ttstr &line, bool appendtoimportant) {
    // add a line to the unified log.
    std::unique_lock lock(TVPLogMutex);
    if(TVPLogSystemShutdown)
        return; // log system is shuttingdown

    const auto level =
        appendtoimportant ? TVPLogLevel::Warn : TVPLogLevel::Info;
    // Debug 的文件记录与内存历史独立于控制台级别过滤。
    TVPLog(level, TVPEngineLog().category(), line.AsU8String(), true);
    lock.unlock();

    // 保留脚本和宿主控制台约定的前导空格，回调期间不持有缓存锁。
    const ttstr buf = ttstr(TJS_W(" ")) + line;
    if(TVPOnLog)
        TVPOnLog(buf);
    Application->PrintConsole(buf, appendtoimportant);
}

//---------------------------------------------------------------------------
void TVPAddLog(const ttstr &line) { TVPAddLog(line, false); }

//---------------------------------------------------------------------------
void TVPAddImportantLog(const ttstr &line) { TVPAddLog(line, true); }

//---------------------------------------------------------------------------
ttstr TVPGetImportantLog() {
    std::lock_guard lock(TVPLogMutex);
    if(TVPLogSystemShutdown)
        return {};
    return ttstr(TVPGetImportantLogText());
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TVPGetLastLog : get last n lines of the log ( each line is
// spearated with
// '\n'/'\r\n' )
//---------------------------------------------------------------------------
ttstr TVPGetLastLog(tjs_uint n) {
    std::lock_guard lock(TVPLogMutex);
    if(TVPLogSystemShutdown)
        return {};
    return ttstr(TVPGetRecentLogText(n));
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TVPStartLogToFile
//---------------------------------------------------------------------------
void TVPStartLogToFile(bool clear) {
    std::lock_guard lock(TVPLogMutex);
    if(TVPLogSystemShutdown)
        return; // log system is shuttingdown

    if(TVPIsFileLogEnabled() || TVPNativeLogLocation.IsEmpty())
        return;
    TVPFileLogOptions options;
    tTJSVariant value;
    if(TVPGetCommandLine(TJS_W("-log-max-size"), &value)) {
        const auto mb = static_cast<tjs_int>(value);
        if(mb > 0 && mb <= 1024)
            options.maxBytes = size_t(mb) * 1024 * 1024;
    }
    if(TVPGetCommandLine(TJS_W("-log-max-files"), &value)) {
        const auto count = static_cast<tjs_int>(value);
        if(count >= 0 && count <= 100)
            options.backups = count;
    }
    if(!TVPStartFileLog(
           std::filesystem::u8path(TVPNativeLogLocation.AsU8String()), clear,
           options))
        return;
    TVPReplayLogHistoryToFile(TVPLogToFileRollBack);
    TVPFlushFileLog();
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TVPOnError
//---------------------------------------------------------------------------
void TVPOnError() {
    if(TVPAutoLogToFileOnError)
        TVPStartLogToFile(TVPAutoClearLogOnError);
    TVPFlushFileLog();
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TVPStartFileLogAt
//---------------------------------------------------------------------------
namespace {
    bool TVPSameLogDirectory(const ttstr &left, const ttstr &right) {
        if(left.IsEmpty() || right.IsEmpty())
            return false;
        namespace fs = std::filesystem;
        const auto a = fs::u8path(left.AsU8String());
        const auto b = fs::u8path(right.AsU8String());
        std::error_code error;
        if(fs::exists(a, error) && fs::exists(b, error)) {
            error.clear();
            const bool equivalent = fs::equivalent(a, b, error);
            if(!error)
                return equivalent;
        }
        error.clear();
        const auto canonicalLeft = fs::weakly_canonical(a, error);
        if(error)
            return left == right;
        const auto canonicalRight = fs::weakly_canonical(b, error);
        if(error)
            return left == right;
        return canonicalLeft == canonicalRight;
    }
} // namespace

bool TVPStartFileLogAt(const std::filesystem::path &directory, bool clear,
                       const TVPFileLogOptions &options) {
    std::lock_guard lock(TVPLogMutex);
    if(TVPLogSystemShutdown || TVPIsFileLogEnabled() || directory.empty())
        return false;
    if(!TVPStartFileLog(directory, clear, options))
        return false;
    const auto absolute =
        std::filesystem::absolute(directory).lexically_normal();
    TVPNativeLogLocation = ttstr(absolute.u8string());
    TVPLogLocation = TVPNativeLogLocation;
    TVPReplayLogHistoryToFile(TVPLogToFileRollBack);
    TVPFlushFileLog();
    return true;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TVPSetLogLocation
//---------------------------------------------------------------------------
void TVPSetLogLocation(const ttstr &loc) {
    std::lock_guard lock(TVPLogMutex);
    const ttstr previousNative = TVPNativeLogLocation;
    const bool resume = TVPIsFileLogEnabled();
    TVPLogLocation = TVPNormalizeStorageName(loc);

    ttstr native = TVPGetLocallyAccessibleName(TVPLogLocation);
    if(native.IsEmpty()) {
        TVPNativeLogLocation.Clear();
        TVPLogLocation.Clear();
    } else {
        TVPNativeLogLocation = native;
        if(TVPNativeLogLocation[TVPNativeLogLocation.length() - 1] !=
           TJS_W('/'))
            TVPNativeLogLocation += TJS_W("/");
    }

    // 核心启动期已经初始化了同一目录的日志：不重复关闭/重开与回放历史，
    // 否则会重复写构建头和早期日志。
    if(!(resume && TVPSameLogDirectory(previousNative, TVPNativeLogLocation))) {
        TVPStopFileLog();
        // check force logging option
        tTJSVariant val;
        const ttstr force =
            TVPGetCommandLine(TJS_W("-forcelog"), &val) ? ttstr(val) : ttstr();
        if(resume || force == TJS_W("yes") || force == TJS_W("clear"))
            TVPStartLogToFile(force == TJS_W("clear"));
    }
    tTJSVariant val;
    if(TVPGetCommandLine(TJS_W("-logerror"), &val)) {
        ttstr str(val);
        if(str == TJS_W("no")) {
            TVPAutoClearLogOnError = false;
            TVPAutoLogToFileOnError = false;
        } else if(str == TJS_W("clear")) {
            TVPAutoClearLogOnError = true;
            TVPAutoLogToFileOnError = true;
        }
    }
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// tTJSNC_Debug
//---------------------------------------------------------------------------
tjs_uint32 tTJSNC_Debug::ClassID = -1;

tTJSNC_Debug::tTJSNC_Debug() : tTJSNativeClass(TJS_W("Debug")) {
    TJS_BEGIN_NATIVE_MEMBERS(Debug)
    TJS_DECL_EMPTY_FINALIZE_METHOD
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_CONSTRUCTOR_DECL_NO_INSTANCE(
        /*TJS class name*/ Debug) {
        return TJS_S_OK;
    }
    TJS_END_NATIVE_CONSTRUCTOR_DECL(/*TJS class name*/ Debug)
    //----------------------------------------------------------------------

    //-- methods

    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ message) {
        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;

        if(numparams == 1) {
            TVPAddLog(*param[0]);
        } else {
            // display the arguments separated with ", "
            ttstr args;
            for(int i = 0; i < numparams; i++) {
                if(i != 0)
                    args += TJS_W(", ");
                args += ttstr(*param[i]);
            }
            TVPAddLog(args);
        }

        return TJS_S_OK;
    }
    TJS_END_NATIVE_STATIC_METHOD_DECL(/*func. name*/ message)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ notice) {
        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;

        if(numparams == 1) {
            TVPAddImportantLog(*param[0]);
        } else {
            // display the arguments separated with ", "
            ttstr args;
            for(int i = 0; i < numparams; i++) {
                if(i != 0)
                    args += TJS_W(", ");
                args += ttstr(*param[i]);
            }
            TVPAddImportantLog(args);
        }

        return TJS_S_OK;
    }
    TJS_END_NATIVE_STATIC_METHOD_DECL(/*func. name*/ notice)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ startLogToFile) {
        bool clear = false;

        if(numparams >= 1)
            clear = param[0]->operator bool();

        TVPStartLogToFile(clear);

        return TJS_S_OK;
    }
    TJS_END_NATIVE_STATIC_METHOD_DECL(/*func. name*/ startLogToFile)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ logAsError) {
        TVPOnError();

        return TJS_S_OK;
    }
    TJS_END_NATIVE_STATIC_METHOD_DECL(/*func. name*/ logAsError)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ addLoggingHandler) {
        // add function to logging handler list

        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;

        tTJSVariantClosure clo = param[0]->AsObjectClosureNoAddRef();

        TVPAddLoggingHandler(clo);

        return TJS_S_OK;
    }
    TJS_END_NATIVE_STATIC_METHOD_DECL(
        /*func. name*/ addLoggingHandler)
    //---------------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(
        /*func. name*/ removeLoggingHandler) {
        // remove function from logging handler list

        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;

        tTJSVariantClosure clo = param[0]->AsObjectClosureNoAddRef();

        TVPRemoveLoggingHandler(clo);

        return TJS_S_OK;
    }
    TJS_END_NATIVE_STATIC_METHOD_DECL(
        /*func. name*/ removeLoggingHandler)
    //---------------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ getLastLog) {
        tjs_uint lines = TVPLogMaxLines + 100;

        if(numparams >= 1)
            lines = (tjs_uint)param[0]->AsInteger();

        if(result)
            *result = TVPGetLastLog(lines);

        return TJS_S_OK;
    }
    TJS_END_NATIVE_STATIC_METHOD_DECL(/*func. name*/ getLastLog)
    //---------------------------------------------------------------------------

    //-- properies

    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_PROP_DECL(logLocation){
        TJS_BEGIN_NATIVE_PROP_GETTER{ *result = TVPLogLocation;
    return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_BEGIN_NATIVE_PROP_SETTER {
    TVPSetLogLocation(*param);
    return TJS_S_OK;
}
TJS_END_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_STATIC_PROP_DECL(logLocation)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(logToFileOnError){
    TJS_BEGIN_NATIVE_PROP_GETTER{ *result = TVPAutoLogToFileOnError;
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_BEGIN_NATIVE_PROP_SETTER {
    TVPAutoLogToFileOnError = param->operator bool();
    return TJS_S_OK;
}
TJS_END_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_STATIC_PROP_DECL(logToFileOnError)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(clearLogFileOnError){
    TJS_BEGIN_NATIVE_PROP_GETTER{ *result = TVPAutoClearLogOnError;
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_BEGIN_NATIVE_PROP_SETTER {
    TVPAutoClearLogOnError = param->operator bool();
    return TJS_S_OK;
}
TJS_END_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_STATIC_PROP_DECL(clearLogFileOnError)
//----------------------------------------------------------------------

//----------------------------------------------------------------------
TJS_END_NATIVE_MEMBERS

// put version information to DMS
#if 0
    TVPAddImportantLog(TVPGetVersionInformation());
    TVPAddImportantLog(ttstr(TVPVersionInformation2));
#endif
} // end of tTJSNC_Debug::tTJSNC_Debug
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TJS2 Console Output Gateway
//---------------------------------------------------------------------------
class tTVPTJS2ConsoleOutputGateway : public iTJSConsoleOutput {
    void ExceptionPrint(const tjs_char *msg) override { TVPAddLog(msg); }

    void Print(const tjs_char *msg) override { TVPAddLog(msg); }
} static TVPTJS2ConsoleOutputGateway;
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TJS2 Dump Output Gateway
//---------------------------------------------------------------------------
static ttstr TVPDumpOutFileName;
static FILE *TVPDumpOutFile = nullptr; // use traditional output routine
//---------------------------------------------------------------------------
class tTVPTJS2DumpOutputGateway : public iTJSConsoleOutput {
    void ExceptionPrint(const tjs_char *msg) override { Print(msg); }

    void Print(const tjs_char *msg) override {
        if(TVPDumpOutFile) {
            fwrite(msg, 1, TJS_strlen(msg) * sizeof(tjs_char), TVPDumpOutFile);
#ifdef TJS_TEXT_OUT_CRLF
            fwrite(TJS_W("\r\n"), 1, 2 * sizeof(tjs_char), TVPDumpOutFile);
#else
            fwrite(TJS_W("\n"), 1, 1 * sizeof(tjs_char), TVPDumpOutFile);
#endif
        }
    }
} static TVPTJS2DumpOutputGateway;

//---------------------------------------------------------------------------
void TVPTJS2StartDump() {
#if 0
    ttstr filename = ExePath() + TJS_W(".dump.txt");
    TVPDumpOutFileName = filename;
    TVPDumpOutFile = _wfopen(filename.c_str(), TJS_W("wb+"));
    if(TVPDumpOutFile)
    {
        // TODO: 32-bit unicode support
        fwrite(TJS_N("\xff\xfe"), 1, 2, TVPDumpOutFile); // indicate unicode text
    }
#endif
}

//---------------------------------------------------------------------------
void TVPTJS2EndDump() {
#if 0
    if (TVPDumpOutFile)
    {
        fclose(TVPDumpOutFile), TVPDumpOutFile = nullptr;
        TVPAddLog(ttstr(TJS_W("Dumped to ")) + TVPDumpOutFileName);
    }
#endif
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// console interface retrieving functions
//---------------------------------------------------------------------------
iTJSConsoleOutput *TVPGetTJS2ConsoleOutputGateway() {
    return &TVPTJS2ConsoleOutputGateway;
}

//---------------------------------------------------------------------------
iTJSConsoleOutput *TVPGetTJS2DumpOutputGateway() {
    return &TVPTJS2DumpOutputGateway;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// Register important-log append hook for TVPGetAboutString (core_msg).
//---------------------------------------------------------------------------
namespace {
    struct TVPAboutLogAppenderInstaller {
        TVPAboutLogAppenderInstaller() {
            TVPSetAboutLogAppender(TVPGetImportantLog);
        }
    } TVPAboutLogAppenderInstallerInstance;
} // namespace
