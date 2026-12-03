# 交互场景素材

自制 TJS 场景（无 XP3、无 KAG、无游戏素材），验证菜单 checked 切换、`System.inform` 返回值、
文件选择确认/取消与 close 否决/接受。

| 文件 | 用途 |
|---|---|
| `startup.tjs` | 场景脚本：脚本菜单、消息框、文件选择、关闭回调 |
| `interaction-command.txt` | 由用例写入的单行请求（`inform`、`select-cancel`、`select-accept`、`menu-open`、`veto`、`accept`、`finish`） |
| `fixture.txt` | 文件选择要挑中的目标 |

## 运行

```sh
python tools/game-smoke/repros/interaction_smoke.py prepare out/ui-game-smoke/interaction-01
python tools/game-smoke/repros/interaction_smoke.py run <krkr2> out/ui-game-smoke/interaction-01 --seconds 300
```

另开一个终端往副本写请求，例如 `Set-Content -Encoding utf8 <目录>/interaction-command.txt inform`；
每次等 `interaction-events.txt` 出现对应事件再写下一条。报告 `interaction-report.json` 记录
exe/脚本哈希、退出码、`forced_stop` 与缺失证据。

## 边界

- 请求文件只"请求打开界面"，不代替用户或系统输入，也不直接调用 `MenuItem.onClick` 或伪造对话框返回值。
- 场景默认不验证像素、IME、多窗口、音视频或存读档；这些能力另行验收。
- 断言逻辑在 `repros/interaction_smoke.py`，本目录只有数据。

## 相关

平台原生操作（组件驱动、焦点/最小化、提交文本、双窗口、CDB 取证）见
[drivers/win32](../../../drivers/win32/README.md) 的"交互场景用法"一节。
