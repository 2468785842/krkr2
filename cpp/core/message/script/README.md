# core_msg 消息与本地化

## 文件

| 文件 | 说明 |
|------|------|
| `catalog.json` | 稳定的 `symbol` + dotted `key` 清单，不含文本 |
| `locales/en_us.json` | 英文原文，和其他语言文件格式完全一致 |
| `locales/<lang>.json` | 各语言翻译（当前 `zh_cn`、`ja_jp`、`ko_kr`），key 与 `catalog.json` 一致 |
| `create_messages.py` | 生成 `TVPMessages.decl.h` 和 `TVPMessages.i18n.inc` |

## 生成产物

构建时写入构建目录（不提交）：

```
${CMAKE_CURRENT_BINARY_DIR}/gen/TVPMessages.decl.h
${CMAKE_CURRENT_BINARY_DIR}/gen/TVPMessages.i18n.inc
```

`TVPMessages.decl.h` 生成 `tTJSMessageHolder`，供现有 C++ 调用点使用。
`TVPMessages.i18n.inc` 是嵌入二进制的 `constexpr` 文本表，运行时不读 JSON。

## catalog.json

```json
{
  "version": 2,
  "messages": [
    {
      "symbol": "TVPCannotOpenStorage",
      "key": "err.storage.open_failed"
    }
  ]
}
```

- `symbol`：C++ 全局 holder 名，必须是合法 C++ 标识符。
- `key`：翻译 key，小写 + 点号分层。
- 不再保存英文文本；英文在 `locales/en_us.json`。

### key 约定

```
<audience>.<domain>.<subject>
```

- `audience`：
  - `err`：玩家可见错误，应翻译；
  - `ui`：界面文本，应翻译；
  - `log`：开发日志，保持英文，不要求翻译。
- `domain`：`storage`、`archive`、`graphics`、`audio`、`movie`、
  `font`、`plugin`、`script`、`input`、`system`、`render`、`core` 等。
- `subject`：小写 snake_case，例如 `open_failed`、`invalid_header`。

例子：

```
err.storage.open_failed
err.archive.xp3_invalid
err.graphics.format_unsupported
log.startup.data_path
ui.dialog.ok
```

## locales/<lang>.json

`en_us.json` 和其他语言文件格式相同：

```json
{
  "version": 2,
  "language": "en_us",
  "messages": {
    "err.storage.open_failed": "Cannot open storage \"{0}\""
  }
}
```

```json
{
  "version": 2,
  "language": "zh_cn",
  "messages": {
    "err.storage.open_failed": "无法打开存储 \"{0}\""
  }
}
```

规则：

- `en_us.json` 必须覆盖 `catalog.json` 的所有 key；
- 其他语言允许缺失，缺失时回退英文；
- key 必须存在于 `catalog.json`；
- `{N}` 参数个数必须与英文原文一致；
- 只允许数字位置参数，不允许 `{}` 自动编号；
- 未知 key、空文本、重复 key 都会让生成失败；
- 缺少 `err.*` / `ui.*` 翻译时打印 warning。

## 运行时

- `krkr::i18n::SetLanguage(code)` 选择语言表；
- `krkr::i18n::Get(key)` 返回当前语言文本，缺失时回退英文，再回退 key；
- `krkr::i18n::Format(key, args...)` 使用 fmt 格式化；
- `TVPThrowExceptionMessage(holder, args...)` 自动按 holder 的 key 查表。

命令行：

```bash
krkr2 --game ... --language zh_cn
# 等价于
krkr2 --game ... --set user_language=zh_cn
```

未指定时使用 `TVPGetCurrentLanguage()`。

## 重新生成

```bash
python3 create_messages.py \
  --decl /path/to/build/gen/TVPMessages.decl.h \
  --i18n /path/to/build/gen/TVPMessages.i18n.inc
```
