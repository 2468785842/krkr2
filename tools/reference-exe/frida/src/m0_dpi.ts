// 让原版进程在创建窗口前变成 DPI-aware，这样窗口内容就是引擎真实的
// 1280x720 帧缓冲，PrintWindow 抓到的不再是 Windows 1.2x 放大后的结果。
// 只影响窗口呈现，不改变游戏逻辑；用于与 krkr2 headless 的 1280x720 帧对比。

const names = ['SetProcessDpiAwarenessContext', 'SetProcessDpiAware', 'SetProcessDPIAware'];
for (const name of names) {
  try {
    const addr = Module.getGlobalExportByName(name);
    if (addr === null) continue;
    const fn = new NativeFunction(addr, 'int', ['pointer']);
    // PER_MONITOR_AWARE_V2 = -4 for the context variant; 1 for the bool variant.
    const arg = name === 'SetProcessDpiAwarenessContext' ? ptr('-4') : ptr(1);
    const rc = fn(arg);
    send({ kind: 'log', msg: `dpi: ${name} -> ${rc}` });
  } catch (e) {
    send({ kind: 'log', msg: `dpi: ${name} failed: ${String(e)}` });
  }
}
