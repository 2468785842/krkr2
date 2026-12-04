#pragma once

#include <string>
#include <vector>

struct ITVDialogBackend {
    virtual int showMessage(const std::string &text, const std::string &caption,
                            const std::vector<std::string> &buttons) = 0;
    virtual int showYesNo(const std::string &text,
                          const std::string &caption) = 0;
    virtual ~ITVDialogBackend() = default;
};

void TVPSetDialogBackend(ITVDialogBackend *backend);
ITVDialogBackend *TVPGetDialogBackend();

// Returns backend result, or 0 when backend is nullptr (headless default).
int TVPShowDialogMessage(const std::string &text, const std::string &caption,
                         const std::vector<std::string> &buttons = {});

int TVPShowDialogYesNo(const std::string &text, const std::string &caption);

// 无头宿主（--rpc 控制通道）里没有人能关掉原生模态框：置位后消息改落日志并直接
// 返回默认按钮，进程不再卡在窗口里。窗口宿主不受影响——即使 stdout/stderr 被
// 重定向（smoke 脚本、CI 就是这种），对话框仍要照常弹出。
void TVPSetModalDialogsSuppressed(bool suppressed);
bool TVPModalDialogsSuppressed();
