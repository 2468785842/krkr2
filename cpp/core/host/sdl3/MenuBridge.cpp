#include "MenuBridge.h"
#include "tjsCommHead.h"
#include "MenuItemImpl.h"
#include "WindowIntf.h"
#include "SdlHost.h"

#include <chrono>

namespace krkr::menu {
    namespace {
        using Json = nlohmann::json;
        using Id = std::uint64_t;

        // 每个游戏独立进程。窗口和菜单均使用递增 ID，避免脚本对象地址重用。
        const Id sessionId =
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count();
        struct Published {
            Id windowId = 0;
            Id rootId = 0;
            Id revision = 0;
            Id version = 0;

            bool Matches(tTJSNI_Window *window, tTJSNI_MenuItem *root) const {
                return windowId == (window ? window->GetMenuWindowId() : 0) &&
                    rootId == (root ? root->GetMenuId() : 0) &&
                    revision == (root ? root->GetRevision() : 0);
            }
        };
        Published published;

        Json Items(tTJSNI_MenuItem *parent, bool enabled) {
            auto items = Json::array();
            for(auto *entry : parent->GetChildren()) {
                auto *item = static_cast<tTJSNI_MenuItem *>(entry);
                if(!item->GetVisible() || !item->GetOwnerNoAddRef())
                    continue;
                ttstr caption, shortcut;
                item->GetCaption(caption);
                item->GetShortcut(shortcut);
                const bool separator = item->IsSeparator();
                const bool allow = enabled && item->GetEnabled() && !separator;
                auto children = separator ? Json::array() : Items(item, allow);
                items.push_back({ { "id", item->GetMenuId() },
                                  { "caption", caption.AsU8String() },
                                  { "shortcut", shortcut.AsU8String() },
                                  { "enabled",
                                    allow &&
                                        (item->GetChildren().empty() ||
                                         !children.empty()) },
                                  { "checked", item->GetChecked() },
                                  { "radio", item->GetRadio() },
                                  { "group", item->GetGroup() },
                                  { "separator", separator },
                                  { "children", std::move(children) } });
            }
            return items;
        }

        tTJSNI_MenuItem *FindItem(tTJSNI_MenuItem *parent, Id id) {
            for(auto *entry : parent->GetChildren()) {
                auto *item = static_cast<tTJSNI_MenuItem *>(entry);
                if(item->GetMenuId() == id)
                    return item;
                if(auto *match = FindItem(item, id))
                    return match;
            }
            return nullptr;
        }

        // Invalidate 通过输入队列的 source 取消尚未交付的事件。交付时还要
        // 再检查窗口、菜单代次和祖先状态，防止前一个回调已经改变菜单。
        class MenuClick final : public tTVPOnMenuItemClickInputEvent {
            Id rootId;
            Id revision;
            Id version;

        public:
            MenuClick(tTJSNI_MenuItem *item, Id expectedVersion) :
                tTVPOnMenuItemClickInputEvent(item),
                rootId(item->GetRootMenuItem()->GetMenuId()),
                revision(item->GetRootMenuItem()->GetRevision()),
                version(expectedVersion) {}

            void Deliver() const override {
                auto *item = static_cast<tTJSNI_MenuItem *>(
                    static_cast<tTJSNI_BaseMenuItem *>(GetSource()));
                auto *root = item->GetRootMenuItem();
                auto *window = root->GetWindow();
                if(!window || (version && window != sdl::CurrentMenuWindow()) ||
                   root->GetMenuId() != rootId ||
                   root->GetRevision() != revision ||
                   (version && published.version != version) ||
                   !item->IsSelectable(version != 0))
                    return;
                item->OnClick();
            }
        };

        bool Post(tTJSNI_MenuItem *root, Id id, Id version) {
            if(!root || !root->GetWindow() ||
               !root->GetWindow()->CanDeliverEvents())
                return false;
            auto *item = FindItem(root, id);
            // 带版本的点击来自独立面板。脚本 popup（版本 0）仍检查整条路径。
            if(!item || !item->IsSelectable(version != 0))
                return false;
            TVPPostInputEvent(new MenuClick(item, version));
            return true;
        }
    } // namespace

    Json PopupItems(tTJSNI_MenuItem *root) {
        if(!root)
            return Json::array();
        bool enabled = true;
        for(auto *item = root; item;
            item = static_cast<tTJSNI_MenuItem *>(item->GetParent())) {
            if(!item->GetOwnerNoAddRef() || !item->GetVisible() ||
               item->IsSeparator())
                return Json::array();
            enabled = enabled && item->GetEnabled();
        }
        return Items(root, enabled);
    }

    bool ClickPopup(tTJSNI_MenuItem *root, Id id) { return Post(root, id, 0); }

    std::optional<Json> Poll(tTJSNI_Window *window, bool force) {
        auto *root = window ? window->GetMenuRoot() : nullptr;
        if(published.version && published.Matches(window, root)) {
            if(!force)
                return std::nullopt;
        } else {
            published = { window ? window->GetMenuWindowId() : 0,
                          root ? root->GetMenuId() : 0,
                          root ? root->GetRevision() : 0,
                          published.version + 1 };
        }
        // Window.menu.visible 只隐藏窗口菜单栏。悬浮球和启动器仍须能
        // 访问“显示菜单栏”等命令，子项的可见性和整树禁用状态照常生效。
        auto items = root && !root->IsSeparator()
            ? Items(root, root->GetEnabled())
            : Json::array();
        return Json{ { "session", sessionId },
                     { "window", published.windowId },
                     { "version", published.version },
                     { "items", std::move(items) } };
    }

    bool Click(tTJSNI_Window *window, Id session, Id windowId, Id version,
               Id id) {
        if(!window || session != sessionId || !version ||
           version != published.version || windowId != published.windowId)
            return false;
        auto *root = window->GetMenuRoot();
        return published.Matches(window, root) && Post(root, id, version);
    }
} // namespace krkr::menu
