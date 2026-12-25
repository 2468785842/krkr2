#pragma once
#include <filesystem>
#include <string>
#include <vector>

// 只接受已结束写入的轮转文件列表，调用方提供不含游戏路径的诊断信息。
void TVPExportLogArchive(const std::filesystem::path &output,
                         const std::vector<std::filesystem::path> &files,
                         const std::string &diagnostics,
                         bool allowEmpty = false);
