// 在 IDirect3DDevice9::Present 之前把后备缓冲读出来，拿到原版真实的帧缓冲。
//
// 现状（2026-12-05）：**这条路径还没跑通**，抓帧改用 `run.py --gdi`（PrintWindow /
// 屏幕 BitBlt，见那边的注释）。本文件的改动修掉了之前的三个真实缺陷，但设备本身
// 在这套 d3d9 上仍然识别不出来：
//
//   1. 旧代码按文档序号 16/20 把 IDirect3D9 的槽当 CreateDevice/CreateDeviceEx，
//      实测这套 d3d9 的槽位和文档对不上（9/10/11 确实是 CheckDeviceType /
//      CheckDeviceFormat / CheckDeviceMultiSampleType，但带 D3DPRESENT_PARAMETERS
//      和 hFocusWindow 的那次调用落在 16 号槽），于是把栈上的残留值当设备指针。
//   2. 抓帧同时来自 Present 和定时器线程；D3D9 不是线程安全的，之前的定时器抓帧
//      与渲染线程并发 GetRenderTargetData 是隐患。现在只在 Present 里抓。
//   3. 游戏换屏幕模式时 Release 旧设备、重建新设备，旧指针被释放后每次抓帧都报
//      `access violation accessing 0xffd9001d`（约 46 s 起，长跑后半段全丢）。
//      现在不缓存设备：Present 从 args[0] 取，Reset/Release 都记录。
//
// 现在设备识别改成"行为验证"：把工厂对象 3..26 号槽全部挂上，任何一次调用返回后
// 把每个指针参数当设备出参试解引用，只有 vtable 落在 d3d9.dll 且 Present /
// GetBackBuffer 槽也在 d3d9.dll 才认。这样不必猜序号，设备重建也能跟上。在该标题
// 上仍未命中（游戏启动早期的 D3D 调用形态不稳定，注入本身也会让它偶发卡在创建
// 设备之前），所以 oracle 帧暂时由 `run.py --gdi` 产出，本脚本保留为待验证路径。
//
// 抓帧只在 Present 里（渲染线程）做；定时器只打点。

import { emit } from './lib';

declare const __CFG__: Record<string, unknown> | undefined;

send({ kind: 'log', msg: 'm0_frame loaded' });

const cfgNum = (k: string, d: number): number =>
  (__CFG__ && typeof __CFG__[k] === 'number' ? (__CFG__[k] as number) : d);

const GRAB_AT = cfgNum('grabAtFrame', 0);
const GRAB_AFTER_MS = cfgNum('grabAfterMs', 8000);
const GRAB_EVERY_MS = cfgNum('grabEveryMs', 0);
const GRAB_COUNT = cfgNum('grabCount', 1);
// 'game' = 只上报左上 1280x720；留空则上报整块后备缓冲。
const CROP = (__CFG__ && (__CFG__.crop as string)) || '';

const startMs = Date.now();
const ps = Process.pointerSize;

// IDirect3DDevice9 / IDirect3DSurface9 的方法序号（与工厂无关，见下方 lastDeviceSlots）
const IDX_DEVICE_RELEASE = 2;
const IDX_TEST_COOPERATIVE_LEVEL = 3;
const IDX_RESET = 16;
const IDX_PRESENT = 17;
const IDX_GET_BACK_BUFFER = 18;
const IDX_PRESENT_EX = 121;
const IDX_GET_DESC = 12;
const IDX_LOCK_RECT = 13;
const IDX_UNLOCK_RECT = 14;
const IDX_SURFACE_RELEASE = 2;

const IDX_GET_RENDER_TARGET_DATA = 32;
const IDX_CREATE_OFFSCREEN_PLAIN_SURFACE = 36;
const D3DPOOL_SYSTEMMEM = 2;

const GAME_W = 1280;
const GAME_H = 720;

let presentCount = 0;
let presentExCount = 0;
let resetCount = 0;
let grabbed = 0;
let lastGrabMs = 0;
let grabbing = false;
let currentDevice: NativePointer | null = null;
let deviceCount = 0;

const hookedAddrs = new Set<string>();

function moduleOf(name: string): Module | null {
  try {
    return Process.getModuleByName(name);
  } catch {
    return null;
  }
}

function inD3d9(addr: NativePointer): boolean {
  const m = moduleOf('d3d9.dll');
  if (m === null) return false;
  return addr.compare(m.base) >= 0 && addr.compare(m.base.add(m.size)) < 0;
}

function ownerOf(addr: NativePointer): string {
  try {
    const m = Process.findModuleByAddress(addr);
    return m ? m.name : '?';
  } catch {
    return 'unmapped';
  }
}

function vfn(obj: NativePointer, index: number): NativePointer {
  return obj.readPointer().add(index * ps).readPointer();
}

// 真设备的 vtable 一定在 d3d9.dll 里，且 Present / GetBackBuffer 槽也在 d3d9.dll。
function validDevice(dev: NativePointer | null): boolean {
  if (dev === null || dev.isNull()) return false;
  try {
    if (!inD3d9(dev.readPointer())) return false;
    return inD3d9(vfn(dev, IDX_PRESENT)) && inD3d9(vfn(dev, IDX_GET_BACK_BUFFER));
  } catch {
    return false;
  }
}

function hookOnce(addr: NativePointer, label: string, handlers: InvocationListenerCallbacks): boolean {
  const key = addr.toString();
  if (hookedAddrs.has(key)) return false;
  try {
    Interceptor.attach(addr, handlers);
    hookedAddrs.add(key);
    emit({ t: 'hook_attached', label: label, addr: key, atMs: Date.now() - startMs });
    return true;
  } catch (e) {
    emit({ t: 'hook_error', which: label, error: String(e) });
    return false;
  }
}

interface PresentParams {
  w: number;
  h: number;
  fmt: number;
  count: number;
  swap: number;
  windowed: number;
  interval: number;
}

function readPresentParams(p: NativePointer | null | undefined): PresentParams | null {
  if (!p || p.isNull()) return null;
  try {
    const w = p.readU32();
    const h = p.add(4).readU32();
    // 只看形状像 D3DPRESENT_PARAMETERS 的结构，避免把随机指针当参数打印
    if (w > 8192 || h > 8192) return null;
    return {
      w: w,
      h: h,
      fmt: p.add(8).readU32(),
      count: p.add(12).readU32(),
      swap: p.add(24).readU32(),
      windowed: p.add(32).readU32(),
      interval: p.add(52).readU32()
    };
  } catch {
    return null;
  }
}

// 在工厂方法的任一指针参数后面找设备：出参地址解引用后必须是合法设备。
function discoverDevice(argPtrs: NativePointer[], slot: number): boolean {
  for (let i = 1; i < argPtrs.length; i++) {
    let dev: NativePointer | null = null;
    try {
      const pp = argPtrs[i];
      if (pp.isNull()) continue;
      dev = pp.readPointer();
    } catch {
      continue;
    }
    if (!validDevice(dev)) continue;
    const params = readPresentParams(argPtrs[5]);
    emit({
      t: 'device_found',
      factorySlot: slot,
      ppIndex: i,
      dev: (dev as NativePointer).toString(),
      pp: params,
      atMs: Date.now() - startMs
    });
    hookDevice(dev as NativePointer, 'slot' + slot, params);
    return true;
  }
  return false;
}

function hookDevice(dev: NativePointer, api: string, pp: PresentParams | null): void {
  deviceCount++;
  currentDevice = dev;
  emit({
    t: 'device_ok',
    api: api,
    n: deviceCount,
    ptr: dev.toString(),
    vtbl: ownerOf(dev.readPointer()),
    pp: pp,
    atMs: Date.now() - startMs
  });

  // Present 是所有设备实例共用的 thunk：只挂一次，设备号从 args[0] 取。
  hookOnce(vfn(dev, IDX_PRESENT), 'Present', {
    onEnter(args) {
      presentCount++;
      const d = args[0];
      if (!validDevice(d)) return;
      currentDevice = d;
      if (presentCount <= 3) {
        emit({ t: 'present_called', n: presentCount, dev: d.toString(), atMs: Date.now() - startMs });
      }
      tryGrab(d);
    }
  });

  try {
    const pex = vfn(dev, IDX_PRESENT_EX);
    if (inD3d9(pex)) {
      hookOnce(pex, 'PresentEx', {
        onEnter(args) {
          presentExCount++;
          const d = args[0];
          if (!validDevice(d)) return;
          currentDevice = d;
          tryGrab(d);
        }
      });
    }
  } catch {
    /* 没有 PresentEx 槽 */
  }

  hookOnce(vfn(dev, IDX_RESET), 'Reset', {
    onEnter(args) {
      resetCount++;
      emit({ t: 'reset_called', n: resetCount, pp: readPresentParams(args[1]), atMs: Date.now() - startMs });
    },
    onLeave(retval) {
      emit({ t: 'reset_ret', hr: retval.toInt32(), atMs: Date.now() - startMs });
    }
  });

  hookOnce(vfn(dev, IDX_TEST_COOPERATIVE_LEVEL), 'TestCooperativeLevel', {
    onLeave(retval) {
      const hr = retval.toInt32();
      if (hr !== 0 && hr !== -2005532055 /* D3DERR_DEVICENOTRESET */) {
        emit({ t: 'coop_level', hr: hr, atMs: Date.now() - startMs });
      }
    }
  });

  hookOnce(vfn(dev, IDX_DEVICE_RELEASE), 'DeviceRelease', {
    onEnter(args) {
      emit({ t: 'device_release', dev: args[0].toString(), atMs: Date.now() - startMs });
    },
    onLeave(retval) {
      emit({ t: 'device_release_ret', refs: retval.toInt32(), atMs: Date.now() - startMs });
    }
  });
}

function tryGrab(device: NativePointer): void {
  if (GRAB_COUNT <= 0) return;
  if (grabbed >= GRAB_COUNT) return;
  const elapsed = Date.now() - startMs;
  const byTime = GRAB_AFTER_MS > 0 && elapsed >= GRAB_AFTER_MS;
  const byCount = GRAB_AT > 0 && presentCount >= GRAB_AT;
  if (!byTime && !byCount) return;
  if (GRAB_EVERY_MS > 0 && grabbed > 0 && elapsed - lastGrabMs < GRAB_EVERY_MS) return;
  if (grabbing) return;
  grabbing = true;
  try {
    grabBackBuffer(device, elapsed);
    grabbed++;
    lastGrabMs = elapsed;
  } catch (e) {
    emit({ t: 'frame_error', error: String(e), presentCount: presentCount, atMs: elapsed });
  } finally {
    grabbing = false;
  }
}

function grabBackBuffer(device: NativePointer, elapsed: number): void {
  const getBackBuffer = new NativeFunction(vfn(device, IDX_GET_BACK_BUFFER), 'int',
    ['pointer', 'uint', 'uint', 'int', 'pointer'], 'stdcall');
  const surfOut = Memory.alloc(ps);
  surfOut.writePointer(NULL);
  const hr = getBackBuffer(device, 0, 0, 0, surfOut);
  const back = surfOut.readPointer();
  if (hr !== 0 || back.isNull()) {
    emit({ t: 'frame_error', error: 'GetBackBuffer hr=' + hr });
    return;
  }

  const surfVtbl = back.readPointer();
  const desc = Memory.alloc(32);
  new NativeFunction(surfVtbl.add(IDX_GET_DESC * ps).readPointer(), 'int',
    ['pointer', 'pointer'], 'stdcall')(back, desc);
  const format = desc.readU32();
  const width = desc.add(24).readU32();
  const height = desc.add(28).readU32();

  // 默认后备缓冲不可锁：先建系统内存面，再 GetRenderTargetData 拷过去。
  const sysOut = Memory.alloc(ps);
  sysOut.writePointer(NULL);
  const createHr = new NativeFunction(vfn(device, IDX_CREATE_OFFSCREEN_PLAIN_SURFACE), 'int',
    ['pointer', 'uint', 'uint', 'int', 'int', 'pointer', 'pointer'], 'stdcall')(
    device, width, height, format, D3DPOOL_SYSTEMMEM, sysOut, NULL);
  const sys = sysOut.readPointer();
  if (createHr !== 0 || sys.isNull()) {
    emit({ t: 'frame_error', error: 'CreateOffscreenPlainSurface hr=' + createHr });
    return;
  }

  const copyHr = new NativeFunction(vfn(device, IDX_GET_RENDER_TARGET_DATA), 'int',
    ['pointer', 'pointer', 'pointer'], 'stdcall')(device, back, sys);
  if (copyHr !== 0) {
    emit({ t: 'frame_error', error: 'GetRenderTargetData hr=' + copyHr });
    return;
  }

  const sysVtbl = sys.readPointer();
  const locked = Memory.alloc(8);
  locked.writeS32(0);
  locked.add(ps).writePointer(NULL);
  const lockHr = new NativeFunction(sysVtbl.add(IDX_LOCK_RECT * ps).readPointer(), 'int',
    ['pointer', 'pointer', 'pointer', 'uint'], 'stdcall')(sys, locked, NULL, 0x10 /* READONLY */);
  if (lockHr !== 0) {
    emit({ t: 'frame_error', error: 'LockRect hr=' + lockHr });
    return;
  }

  const pitch = locked.readS32();
  const bits = locked.add(ps).readPointer();
  const rowBytes = width * 4;
  const buffer = Memory.alloc(rowBytes * height);
  for (let y = 0; y < height; y++) {
    const row = bits.add(y * pitch).readByteArray(rowBytes);
    if (row === null) break;
    buffer.add(y * rowBytes).writeByteArray(row);
  }

  new NativeFunction(sysVtbl.add(IDX_UNLOCK_RECT * ps).readPointer(), 'int', ['pointer'], 'stdcall')(sys);
  new NativeFunction(sysVtbl.add(IDX_SURFACE_RELEASE * ps).readPointer(), 'uint', ['pointer'], 'stdcall')(sys);
  new NativeFunction(surfVtbl.add(IDX_SURFACE_RELEASE * ps).readPointer(), 'uint', ['pointer'], 'stdcall')(back);

  // 原版画面固定落在缓冲左上，裁剪只减少传输量；尺寸口径以这里打印的缓冲为准。
  let outW = width;
  let outH = height;
  if (CROP === 'game' && width >= GAME_W && height >= GAME_H) {
    outW = GAME_W;
    outH = GAME_H;
  }
  let payload = buffer.readByteArray(rowBytes * height);
  if (outW !== width) {
    const cropped = Memory.alloc(outW * 4 * outH);
    for (let y = 0; y < outH; y++) {
      cropped.add(y * outW * 4).writeByteArray(buffer.add(y * rowBytes).readByteArray(outW * 4)!);
    }
    payload = cropped.readByteArray(outW * 4 * outH);
  }

  emit({
    t: 'frame_meta',
    width: width,
    height: height,
    pitch: pitch,
    outWidth: outW,
    outHeight: outH,
    dev: device.toString(),
    sequence: grabbed + 1,
    presentCount: presentCount,
    atMs: elapsed
  });
  send({ t: 'frame', kind: 'frame', width: outW, height: outH }, payload);
}

const factoryHooked = new Set<string>();

// 把工厂对象上所有落在 d3d9.dll 的槽挂上，用"出参验证"识别设备创建调用。
function hookFactoryMethods(id3d9: NativePointer): void {
  const slots: string[] = [];
  for (let slot = 3; slot <= 26; slot++) {
    let fn: NativePointer;
    try {
      fn = vfn(id3d9, slot);
    } catch {
      break;
    }
    if (fn.isNull() || !inD3d9(fn)) continue;
    slots.push(slot + ':' + fn.toString());
    hookOnce(fn, 'factory' + slot, {
      onEnter(args) {
        // onLeave 里拿不到 args，先把指针参数抓出来
        const keep: NativePointer[] = [];
        for (let i = 0; i < 8; i++) keep.push(args[i]);
        (this as Record<string, unknown>).argPtrs = keep;
      },
      onLeave() {
        const keep = (this as Record<string, unknown>).argPtrs as NativePointer[];
        discoverDevice(keep, slot);
      }
    });
  }
  emit({ t: 'factory_hooked', id3d9: id3d9.toString(), slots: slots.join(' '), atMs: Date.now() - startMs });
}

function hookFactoryExport(exportName: string): boolean {
  if (factoryHooked.has(exportName)) return true;
  const mod = moduleOf('d3d9.dll');
  if (mod === null) return false;
  let create: NativePointer | null = null;
  try {
    create = mod.getExportByName(exportName);
  } catch {
    return false;
  }
  if (create === null || create.isNull()) return false;
  factoryHooked.add(exportName);
  emit({ t: 'creator_hooked', exportName: exportName, addr: create.toString() });
  Interceptor.attach(create, {
    onEnter() {
      emit({ t: 'creator_called', exportName: exportName, atMs: Date.now() - startMs });
    },
    onLeave(retval) {
      const id3d9 = retval;
      if (id3d9.isNull()) return;
      hookFactoryMethods(id3d9);
    }
  });
  return true;
}

function hookFactories(): boolean {
  const a = hookFactoryExport('Direct3DCreate9');
  const b = hookFactoryExport('Direct3DCreate9Ex');
  return a || b;
}

if (!hookFactories()) {
  const timer = setInterval(() => {
    if (hookFactories()) {
      emit({ t: 'd3d9_late_hooked' });
      clearInterval(timer);
    }
  }, 200);
}

// d3d9.dll 通常在引擎初始化早期被载入，紧接着调用 Direct3DCreate9；在加载器返回处
// 立刻挂钩，避免"模块已加载"轮询晚一步。
function hookLoaders(): void {
  const names = ['LoadLibraryExW', 'LoadLibraryW', 'LoadLibraryExA', 'LoadLibraryA'];
  for (const name of names) {
    for (const modName of ['kernelbase.dll', 'kernel32.dll']) {
      let addr: NativePointer | null = null;
      try {
        const mod = Process.getModuleByName(modName);
        addr = mod.getExportByName(name);
      } catch {
        continue;
      }
      if (addr === null || addr.isNull()) continue;
      Interceptor.attach(addr, {
        onLeave() {
          if (factoryHooked.size > 0) return;
          hookFactories();
        }
      });
      break;
    }
  }
}
hookLoaders();

// 定时器只打点、不碰 D3D：D3D9 非线程安全，抓帧留在渲染线程（Present）里。
let lastPresent = -1;
let stallTicks = 0;
setInterval(() => {
  const elapsed = Date.now() - startMs;
  const stall = presentCount === lastPresent;
  if (stall) stallTicks++;
  else stallTicks = 0;
  lastPresent = presentCount;
  emit({
    t: 'tick',
    atMs: elapsed,
    presents: presentCount,
    presentEx: presentExCount,
    resets: resetCount,
    grabbed: grabbed,
    stallTicks: stallTicks,
    deviceCount: deviceCount,
    dev: currentDevice === null ? null : currentDevice.toString()
  });
}, 1000);
