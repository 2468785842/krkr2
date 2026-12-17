#pragma once
#include "TVPLog.h"
#include <filesystem>
#include <spdlog/details/log_msg.h>
#include <vector>

struct TVPFileLogOptions {
    size_t maxBytes = 10 * 1024 * 1024;
    size_t backups = 5;
};

bool TVPStartFileLog(const std::filesystem::path &directory, bool clear,
                     TVPFileLogOptions options = {});
void TVPWriteFileLog(TVPLogLevel level, const char *category,
                     const std::string &message);
// 按记录自身的时间、线程、级别和类别写入，供内存日志回放。
void TVPWriteFileLogRecord(const spdlog::details::log_msg &message);
void TVPFlushFileLog();
void TVPStopFileLog();
bool TVPIsFileLogEnabled();
// 关闭写入后返回本次会话的轮转文件，供退出时归档。
std::vector<std::filesystem::path> TVPFinishFileLog();
