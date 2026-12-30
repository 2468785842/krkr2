# EmotePlayer 触摸模式缺少 contains/hitTest 绑定

Status: implemented

## 问题

右上角开启触摸后点击人物，游戏抛出：

`affinesourcemotion.tjs(1043)[(function) checkTouch] Member "contains" does not exist`

调用点为 `if (_player.contains("hit_" + name, x2, y2))`，`_player` 是 `Motion.EmotePlayer`。

## 定位

[main.cpp](../../../../cpp/plugins/motionplayer/main.cpp) 的 `EmotePlayer` 注册块只保留了
`setCoord` 等成员，`contains`/`hitTest` 只注册在 `Player` 与 `D3DEmotePlayer` 上；
`EmotePlayer::containsCompat` 与 `contains` 实现已存在，但 TJS 类上没有成员。
游戏脚本对 EmotePlayer 直接调用 `contains`，因此触摸命中检查中断。

## 修复

在 `NCB_REGISTER_SUBCLASS_DELAY(EmotePlayer)` 中补回
`NCB_METHOD_RAW_CALLBACK(contains, &EmotePlayer::containsCompat, 0)` 与
`hitTest`（复用同一分发），与 `Player`/`D3DEmotePlayer` 一致；`containsCompat` 支持
`(x, y)` 与 `(label, x, y)` 两种签名。移除原先“retail EmotePlayer 不注册 contains”的过时注释。

## 验证

- Release/Debug `krkr2` 构建通过。
- 公开 SLA 夹具中 TJS 求值：`typeof player.contains == "Object"`、
  `typeof player.hitTest == "Object"`，`player.contains("hit_bust", 0, 0)` 返回 0 而非异常。
- 未取得该游戏副本做完整触摸点击复测；其余触摸模式脚本若还调用其他缺失成员需再按日志补。
