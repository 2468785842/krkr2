#pragma once
#include "TVPLog.h"
#include <filesystem>
#include <vector>

struct TVPFileLogOptions {
    size_t maxBytes = 10 * 1024 * 1024;
    size_t backups = 5;
};

bool TVPStartFileLog(const std::filesystem::path &directory, bool clear,
                     TVPFileLogOptions options = {});
void TVPWriteFileLog(TVPLogLevel level, const char *category,
                     const std::string &message);
void TVPFlushFileLog();
void TVPStopFileLog();
bool TVPIsFileLogEnabled();
// 关闭写入后返回本次会话的轮转文件，供退出时归档。
std::vector<std::filesystem::path> TVPFinishFileLog();
