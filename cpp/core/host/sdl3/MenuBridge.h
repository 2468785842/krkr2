#pragma once

#include <cstdint>
#include <optional>
#include <nlohmann/json.hpp>

class tTJSNI_Window;
class tTJSNI_MenuItem;

namespace krkr::menu {
    // 所有操作仅限引擎线程。UI 只能持有值快照和标识，不能持有脚本对象。
    // 传入当前前台脚本窗口，无窗口时传 nullptr。没有变更时不遍历菜单树。
    std::optional<nlohmann::json> Poll(tTJSNI_Window *window,
                                       bool force = false);
    bool Click(tTJSNI_Window *window, std::uint64_t session,
               std::uint64_t windowId, std::uint64_t version, std::uint64_t id);

    // 脚本同步 popup 可以从子菜单开始，与常驻菜单共享节点格式及点击验证。
    nlohmann::json PopupItems(tTJSNI_MenuItem *root);
    bool ClickPopup(tTJSNI_MenuItem *root, std::uint64_t id);
} // namespace krkr::menu
