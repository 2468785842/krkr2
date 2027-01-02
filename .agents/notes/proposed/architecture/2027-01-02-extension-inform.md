# 内置示例：启动期间暂时静音普通提示
Status: proposed

## 目标与边界

按[插件总体提案](2027-01-02-startup-extensions.md)在前置入口临时替换 `System.inform`，无需为该功能新增原生拦截 API。
随 APK 安装，不提供卸载按钮，默认关闭。用户可对单个游戏启用，设置时长；开关沿用插件管理器，避免两个开关相互矛盾。
界面提示「时间内所有普通提示都会被隐藏，可能包含重要说明」。不分析广告内容，不记录消息正文。

```json
{
  "schema": 1,
  "api": 1,
  "id": "official.startup-quiet",
  "name": "启动提示静音",
  "version": "1.0.0",
  "beforeStartup": "main.tjs",
  "settings": {
    "durationMs": { "type": "integer", "label": "静音时长（毫秒）", "default": 1000, "min": 100, "max": 30000 },
    "logCount": { "type": "boolean", "label": "记录隐藏条数", "default": false }
  }
}
```

启动器由清单生成整数输入框和布尔开关，校验范围，合并单游戏覆盖。插件入口用 `extension.config.get("durationMs")`
和 `extension.config.get("logCount")` 读取快照。下面仅展示核心替换逻辑，不含提案中尚未实现的配置及计数日志。

```tjs
class InformGuard {
    var original, hook, timer, deadline;
    function InformGuard(ms) {
        original = System.inform;
        deadline = System.getTickCount() + ms;
        hook = filter incontextof this;
        System.inform = hook;
        timer = new Timer(restore incontextof this, "");
        timer.interval = ms;
        timer.enabled = true;
    }
    function filter(text, caption, buttons) {
        if (text !== void && buttons === void && System.getTickCount() < deadline)
            return;
        return original(...);
    }
    function restore() {
        timer.enabled = false;
        if (System.inform === hook) System.inform = original;
    }
}
var guard = new InformGuard(1000);
```

## 行为与风险

- 计时从插件安装包装函数时开始，包含后续插件和游戏初始化耗时。Timer 经事件队列分发，回调可能推迟。
  到期后即使未收到定时事件也透传。只在当前方法仍是自身包装时恢复，不覆盖后续游戏或插件的修改。
- [SystemImpl.cpp](../../../../cpp/core/system/impl/SystemImpl.cpp) 对第三参数非 void 的调用返回按钮结果，单按钮也须透传。
  [TimerIntf.cpp](../../../../cpp/core/utils/TimerIntf.cpp) 第二构造参数为动作名。时间单位为毫秒，间隔通过属性设置。
- 游戏能看到被替换的函数。包装函数的绑定对象不得保存私有 extension 句柄。其他插件或游戏提前保存的原函数无法拦截。
  只覆盖脚本调用的这个方法，不影响引擎错误弹窗、插件异常 UI 或其他对话框。缓存的包装函数到期后仍转发。

## 已有证据与下一步

2027-01-02 dirty working tree，使用已有 Windows Debug 二进制和合成启动脚本，未重建。
命令为 `krkr2 --game <PROBE> --headless --virtual-clock --frames 180 --dialog=headless --dialog-result=1`。
普通提示进入静音分支。按钮基线与包装后均为 0，未观察到参数指定的 1，不能据此断言模拟按钮配置生效。
1000 ms 定时器于 1008 ms 回调并恢复。替换原函数为返回 42 的探针后，带按钮调用和手动推进截止条件均返回 42，
随后改写的函数未被旧计时器覆盖。探针位于忽略的 `out/extension-inform-check/`。
下一步在真实插件上下文验证设置读取、计数、定时器及绑定对象释放、无参错误透传、引擎时钟回绕、Android 暂停恢复和多插件叠加。
上述条件和 Android 实测通过后再交付内置版本。
