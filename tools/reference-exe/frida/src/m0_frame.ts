// 在 IDirect3DDevice9::Present 之前把后备缓冲读出来，拿到引擎真实的帧缓冲
// （1280x720，不受 Windows DPI 放大影响），供与 krkr2 headless 帧做像素比对。

import { emit } from './lib';

declare const __CFG__: Record<string, unknown> | undefined;

send({ kind: 'log', msg: 'm0_frame loaded' });
const GRAB_AT = (__CFG__ && typeof __CFG__.grabAtFrame === 'number' ? (__CFG__.grabAtFrame as number) : 60);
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
  Interceptor.attach(present, {
    onEnter() {
      presentCount++;
      if (grabbed || presentCount < GRAB_AT) return;
      grabbed = true;
      try {
        grabBackBuffer(device);
      } catch (e) {
        emit({ t: 'frame_error', error: String(e), presentCount: presentCount });
      }
    }
  });
}

function grabBackBuffer(device: NativePointer): void {
  const devVtbl = device.readPointer();
  const getBackBuffer = new NativeFunction(
    devVtbl.add(IDX_GET_BACK_BUFFER * ps).readPointer(),
    'int',
    ['pointer', 'uint', 'uint', 'int', 'pointer'],
    'stdcall'
  );
  const surfOut = Memory.alloc(ps);
  surfOut.writePointer(NULL);
  const hr = getBackBuffer(device, 0, 0, 0, surfOut);
  const surf = surfOut.readPointer();
  if (hr !== 0 || surf.isNull()) {
    emit({ t: 'frame_error', error: 'GetBackBuffer hr=' + hr });
    return;
  }

  const surfVtbl = surf.readPointer();
  const desc = Memory.alloc(32);
  new NativeFunction(surfVtbl.add(IDX_GET_DESC * ps).readPointer(), 'int', ['pointer', 'pointer'], 'stdcall')(surf, desc);
  const width = desc.add(24).readU32();
  const height = desc.add(28).readU32();

  const locked = Memory.alloc(8);
  locked.writeS32(0);
  locked.add(ps).writePointer(NULL);
  const lockHr = new NativeFunction(
    surfVtbl.add(IDX_LOCK_RECT * ps).readPointer(),
    'int',
    ['pointer', 'pointer', 'pointer', 'uint'],
    'stdcall'
  )(surf, locked, NULL, 0);
  if (lockHr !== 0) {
    emit({ t: 'frame_error', error: 'LockRect hr=' + lockHr });
    return;
  }

  const pitch = locked.readS32();
  const bits = locked.add(ps).readPointer();
  const rowBytes = width * 4;
  const buffer = Memory.alloc(rowBytes * height);
  for (let y = 0; y < height; y++) {
    const src = bits.add(y * pitch);
    const row = src.readByteArray(rowBytes);
    if (row === null) break;
    buffer.add(y * rowBytes).writeByteArray(row);
  }

  new NativeFunction(surfVtbl.add(IDX_UNLOCK_RECT * ps).readPointer(), 'int', ['pointer'], 'stdcall')(surf);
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
      const createDevice = vtbl.add(16 * ps).readPointer(); // IDirect3D9::CreateDevice
      emit({ t: 'factory_hooked', id3d9: id3d9.toString() });
      Interceptor.attach(createDevice, {
        onEnter(args) {
          (this as Record<string, unknown>).ppDevice = args[5];
        },
        onLeave() {
          const pp = (this as Record<string, unknown>).ppDevice as NativePointer | undefined;
          if (!pp || pp.isNull()) return;
          const dev = pp.readPointer();
          if (!dev.isNull()) hookDevice(dev);
        }
      });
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