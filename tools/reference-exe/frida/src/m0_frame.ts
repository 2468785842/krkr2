// 在 IDirect3DDevice9::Present 之前把后备缓冲读出来，拿到引擎真实的帧缓冲
// （1280x720，不受 Windows DPI 放大影响），供与 krkr2 headless 帧做像素比对。

import { emit } from './lib';

declare const __CFG__: Record<string, unknown> | undefined;

send({ kind: 'log', msg: 'm0_frame loaded' });
const GRAB_AT = (__CFG__ && typeof __CFG__.grabAtFrame === 'number' ? (__CFG__.grabAtFrame as number) : 0);
const GRAB_AFTER_MS = (__CFG__ && typeof __CFG__.grabAfterMs === 'number' ? (__CFG__.grabAfterMs as number) : 8000);
const startMs = Date.now();
const ps = Process.pointerSize;

// IDirect3DDevice9 方法序号（IUnknown 0-2 之后）
const IDX_PRESENT = 17;
const IDX_GET_BACK_BUFFER = 18;
// IDirect3DSurface9 方法序号
const IDX_GET_DESC = 12;
const IDX_LOCK_RECT = 13;
const IDX_UNLOCK_RECT = 14;

let presentCount = 0;
let grabbed = false;
let devicePtr: NativePointer | null = null;

function hookDevice(device: NativePointer): void {
  if (device.isNull() || devicePtr !== null) return;
  devicePtr = device;
  const vtbl = device.readPointer();
  const present = vtbl.add(IDX_PRESENT * ps).readPointer();
  emit({ t: 'device_hooked', device: device.toString(), present: present.toString() });

  // 静态画面下引擎可能长时间不再 Present，改为定时直接读后备缓冲。
  if (GRAB_AFTER_MS > 0) {
    const timer = setInterval(() => {
      if (grabbed) {
        clearInterval(timer);
        return;
      }
      if (Date.now() - startMs < GRAB_AFTER_MS) return;
      grabbed = true;
      clearInterval(timer);
      try {
        grabBackBuffer(device);
      } catch (e) {
        emit({ t: 'frame_error', error: String(e) });
      }
    }, 250);
  }
  Interceptor.attach(present, {
    onEnter() {
      presentCount++;
      if (presentCount <= 3) emit({ t: 'present_called', n: presentCount, atMs: Date.now() - startMs });
      if (grabbed) return;
      const byTime = GRAB_AFTER_MS > 0 && Date.now() - startMs >= GRAB_AFTER_MS;
      const byCount = GRAB_AT > 0 && presentCount >= GRAB_AT;
      if (!byTime && !byCount) return;
      grabbed = true;
      try {
        grabBackBuffer(device);
      } catch (e) {
        emit({ t: 'frame_error', error: String(e), presentCount: presentCount });
      }
    }
  });
}

const IDX_RELEASE = 2;
const IDX_GET_RENDER_TARGET_DATA = 32;
const IDX_CREATE_OFFSCREEN_PLAIN_SURFACE = 36;
const D3DFMT_A8R8G8B8 = 21;
const D3DPOOL_SYSTEMMEM = 2;

function grabBackBuffer(device: NativePointer): void {
  const devVtbl = device.readPointer();
  const vfn = (index: number) => devVtbl.add(index * ps).readPointer();

  const getBackBuffer = new NativeFunction(vfn(IDX_GET_BACK_BUFFER), 'int',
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
  new NativeFunction(surfVtbl.add(IDX_GET_DESC * ps).readPointer(), 'int', ['pointer', 'pointer'], 'stdcall')(back, desc);
  const format = desc.readU32();
  const width = desc.add(24).readU32();
  const height = desc.add(28).readU32();
  emit({ t: 'backbuffer_desc', format: format, width: width, height: height });

  // 默认后备缓冲不可锁：先建一块系统内存面，再用 GetRenderTargetData 拷过去。
  const sysOut = Memory.alloc(ps);
  sysOut.writePointer(NULL);
  const createHr = new NativeFunction(vfn(IDX_CREATE_OFFSCREEN_PLAIN_SURFACE), 'int',
    ['pointer', 'uint', 'uint', 'int', 'int', 'pointer', 'pointer'], 'stdcall')(
    device, width, height, format, D3DPOOL_SYSTEMMEM, sysOut, NULL);
  const sys = sysOut.readPointer();
  if (createHr !== 0 || sys.isNull()) {
    emit({ t: 'frame_error', error: 'CreateOffscreenPlainSurface hr=' + createHr });
    return;
  }

  const copyHr = new NativeFunction(vfn(IDX_GET_RENDER_TARGET_DATA), 'int',
    ['pointer', 'pointer', 'pointer'], 'stdcall')(device, back, sys);
  if (copyHr !== 0) {
    emit({ t: 'frame_error', error: 'GetRenderTargetData hr=' + copyHr });
    return;
  }

  const sysVtbl = sys.readPointer();
  const locked = Memory.alloc(8);
  locked.writeS32(0);
  locked.add(ps).writePointer(NULL);
  const lockHr = new NativeFunction(
    sysVtbl.add(IDX_LOCK_RECT * ps).readPointer(),
    'int',
    ['pointer', 'pointer', 'pointer', 'uint'],
    'stdcall'
  )(sys, locked, NULL, 0x10 /* D3DLOCK_READONLY */);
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
  new NativeFunction(sysVtbl.add(IDX_RELEASE * ps).readPointer(), 'uint', ['pointer'], 'stdcall')(sys);
  new NativeFunction(surfVtbl.add(IDX_RELEASE * ps).readPointer(), 'uint', ['pointer'], 'stdcall')(back);

  emit({ t: 'frame_meta', width: width, height: height, pitch: pitch, presentCount: presentCount });
  send({ t: 'frame', kind: 'frame', width: width, height: height }, buffer.readByteArray(rowBytes * height));
}

const hookedExports = new Set<string>();

function hookOne(exportName: string): boolean {
  if (hookedExports.has(exportName)) return true;
  let create: NativePointer | null = null;
  for (const m of ['d3d9.dll']) {
    try {
      create = Process.getModuleByName(m).getExportByName(exportName);
    } catch {
      continue;
    }
  }
  if (create === null || create.isNull()) return false;
  emit({ t: 'creator_hooked', exportName: exportName, addr: create.toString() });
  hookedExports.add(exportName);
  Interceptor.attach(create, {
    onEnter() {
      emit({ t: 'creator_called', exportName: exportName });
    },
    onLeave(retval) {
      const id3d9 = retval;
      emit({ t: 'creator_ret', ret: id3d9.toString() });
      if (id3d9.isNull()) return;
      const vtbl = id3d9.readPointer();

      // 打出前 24 项，确认每个槽位落在哪个模块，避免再猜索引。
      const entries: string[] = [];
      for (let i = 0; i < 24; i++) {
        const fn = vtbl.add(i * ps).readPointer();
        let owner = '?';
        try {
          const mod = Process.findModuleByAddress(fn);
          owner = mod ? mod.name : '?';
        } catch {
          owner = '?';
        }
        entries.push(i + ':' + fn.toString() + '@' + owner);
      }
      emit({ t: 'factory_vtbl', id3d9: id3d9.toString(), entries: entries });

      // IDirect3D9::CreateDevice(16) 与 IDirect3D9Ex::CreateDeviceEx(20)：
      // 后者比前者多一个 pFullscreenDisplayMode 参数，设备指针在最后。
      const attempts: Array<[string, number, number]> = [
        ['CreateDevice', 16, 6],
        ['CreateDeviceEx', 20, 7]
      ];
      for (const [label, index, ppIndex] of attempts) {
        const fnAddr = vtbl.add(index * ps).readPointer();
        if (fnAddr.isNull()) continue;
        Interceptor.attach(fnAddr, {
          onEnter(args) {
            (this as Record<string, unknown>).ppDevice = args[ppIndex];
          },
          onLeave(retval) {
            const ctx = this as Record<string, unknown>;
            const pp = ctx.ppDevice as NativePointer | undefined;
            emit({ t: 'device_create_ret', api: label, hr: retval.toInt32() });
            if (!pp || pp.isNull()) return;
            const dev = pp.readPointer();
            if (!dev.isNull()) hookDevice(dev);
          }
        });
      }
    }
  });
  return true;
}

function hookFactory(): boolean {
  const a = hookOne('Direct3DCreate9');
  const b = hookOne('Direct3DCreate9Ex');
  return a || b;
}

if (!hookFactory()) {
  // d3d9.dll 可能还没加载，等模块出现
  const timer = setInterval(() => {
    if (hookFactory()) {
      emit({ t: 'd3d9_late_hooked' });
      clearInterval(timer);
    }
  }, 200);
}

// d3d9.dll 通常在引擎初始化早期被 LoadLibrary 载入，紧接着就调用
// Direct3DCreate9；只在“模块已加载”时轮询会晚一步，所以在加载器返回处立刻挂钩。
function hookLoaders(): void {
  for (const name of ['LoadLibraryExW', 'LoadLibraryW', 'LoadLibraryExA', 'LoadLibraryA']) {
    for (const mod of ['kernelbase.dll', 'kernel32.dll']) {
      let addr: NativePointer | null = null;
      try {
        addr = Process.getModuleByName(mod).getExportByName(name);
      } catch {
        continue;
      }
      if (addr === null || addr.isNull()) continue;
      Interceptor.attach(addr, {
        onLeave() {
          if (devicePtr !== null) return;
          try {
            Process.getModuleByName('d3d9.dll');
          } catch {
            return;
          }
          if (hookFactory()) emit({ t: 'd3d9_hooked_at_load' });
        }
      });
      break;
    }
  }
}
hookLoaders();