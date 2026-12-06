#pragma once

#include <memory>

#include <spdlog/formatter.h>

// 默认日志行的多色渲染：时间、级别、线程、类别分别上色。无法上色时输出与
// TVPDefaultLogPattern() 完全相同的纯文本。
class TVPLogFormatter final : public spdlog::formatter {
public:
    std::unique_ptr<spdlog::formatter> clone() const override;
    void format(const spdlog::details::log_msg &msg,
                spdlog::memory_buf_t &dest) override;
};
