declare const __CFG__: Record<string, unknown> | undefined;
// E1 acceptance: A) TVPIsExistentStorage, B) TVPNormalizeStorageName round trip,
// C) TVPExecuteExpression on constants.
//
// Strings are built by the engine itself via `TJSAllocVariantString`, because a
// hand-filled tTJSVariantString needs Length/HeapFlag/Hint as well (see README).

import { emit } from './lib';
import { installExporterCapture, onExporterReady, queryExport, ttstrName } from './krkr';

let pumpTid = 0;
let armed = false;
let fired = false;

interface Fns {
  isExist: NativePointer | null;
  normalize: NativePointer | null;
  execExpr: NativePointer | null;
  allocStr: NativePointer | null;
}
const fns: Fns = { isExist: null, normalize: null, execExpr: null, allocStr: null };

function wake(): void {
  try {
    const user32 = Process.getModuleByName('user32.dll');
    if (pumpTid !== 0) {
      new NativeFunction(user32.getExportByName('PostThreadMessageW'), 'int', [
        'uint', 'uint', 'uint', 'uint'
      ], 'stdcall')(pumpTid, 0, 0, 0);
    }
  } catch (e) {
    emit({ t: 'probe_error', what: 'wake', error: String(e) });
  }
}

// Build a ttstr the way the engine does: let TJSAllocVariantString own the string.
function makeStr(text: string): NativePointer {
  if (fns.allocStr === null) throw new Error('TJSAllocVariantString unavailable');
  const chars = Memory.allocUtf16String(text);
  const alloc = new NativeFunction(fns.allocStr, 'pointer', ['pointer'], 'stdcall');
  const vs = alloc(chars) as NativePointer;
  if (vs.isNull()) throw new Error('alloc returned null');
  const tt = Memory.alloc(Process.pointerSize);
  tt.writePointer(vs);
  return tt;
}

function attempt(label: string, fn: () => unknown): void {
  try {
    emit({ t: 'probe_result', label: label, ok: true, value: String(fn()) });
  } catch (e) {
    const err = e as Error;
    emit({
      t: 'probe_result',
      label: label,
      ok: false,
      error: String(err),
      errorName: err.name,
      errorMessage: err.message,
      stack: err.stack
    });
  }
}

function callIsExist(name: string): number {
  const tt = makeStr(name);
  return new NativeFunction(fns.isExist as NativePointer, 'bool', ['pointer'], 'stdcall')(tt) as number;
}

function callNormalize(name: string): string | null {
  const tt = makeStr(name);
  const out = Memory.alloc(Process.pointerSize);
  out.writePointer(NULL);
  new NativeFunction(fns.normalize as NativePointer, 'void', ['pointer', 'pointer'], 'stdcall')(out, tt);
  return ttstrName(out);
}

function callExpr(expr: string): string {
  const tt = makeStr(expr);
  const variant = Memory.alloc(32);
  variant.writeByteArray(new Uint8Array(32).buffer);
  new NativeFunction(fns.execExpr as NativePointer, 'void', ['pointer', 'pointer'], 'stdcall')(
    tt,
    variant
  );
  const vt = variant.add(8).readS32();
  if (vt === 4) return 'vt=integer value=' + variant.readS64().toString();
  if (vt === 5) return 'vt=real value=' + variant.readDouble();
  if (vt === 2) {
    const vs = variant.readPointer();
    const long = vs.add(4).readPointer();
    return 'vt=string value=' + (long.isNull() ? vs.add(8).readUtf16String() : long.readUtf16String());
  }
  return 'vt=' + vt;
}

function runProbes(): void {
  emit({ t: 'probe_thread', tid: Process.getCurrentThreadId() });
  const list: string[] = (typeof __CFG__ === 'object' && __CFG__ && (__CFG__ as any).evalList) || [];
  for (let i = 0; i < list.length; i++) {
    const expr = list[i];
    try {
      const tt = makeStr(expr);
      const variant = Memory.alloc(32);
      variant.writeByteArray(new Uint8Array(32).buffer);
      new NativeFunction(fns.execExpr as NativePointer, 'void', ['pointer', 'pointer'], 'stdcall')(tt, variant);
      const vt = variant.add(8).readS32();
      let value: unknown = null;
      if (vt === 4) value = variant.readS64().toString();
      else if (vt === 5) value = variant.readDouble();
      else if (vt === 2) {
        const vs = variant.readPointer();
        const long = vs.add(4).readPointer();
        value = long.isNull() ? vs.add(8).readUtf16String() : long.readUtf16String();
      }
      emit({ t: 'eval_result', expr: expr, ok: true, vt: vt, value: value });
    } catch (e) {
      emit({ t: 'eval_result', expr: expr, ok: false, error: String(e) });
    }
  }
}
function installPumpHook(): void {
  const user32 = Process.getModuleByName('user32.dll');
  for (const name of ['GetMessageW', 'PeekMessageW']) {
    try {
      Interceptor.attach(user32.getExportByName(name), {
        onEnter() {
          pumpTid = Process.getCurrentThreadId();
          if (!armed || fired) return;
          fired = true;
          runProbes();
        }
      });
    } catch (e) {
      emit({ t: 'probe_error', what: 'hook ' + name, error: String(e) });
    }
  }
  setTimeout(() => {
    armed = true;
    emit({ t: 'probe_armed', kind: 'event', tid: pumpTid });
    wake();
  }, 7000);
}

onExporterReady((exporter) => {
  fns.isExist = queryExport(exporter, 'bool ::TVPIsExistentStorage(const ttstr &)');
  fns.normalize = queryExport(exporter, 'ttstr ::TVPNormalizeStorageName(const ttstr &)');
  fns.execExpr = queryExport(exporter, 'void ::TVPExecuteExpression(const ttstr &,tTJSVariant *)');
  fns.allocStr = queryExport(exporter, 'tTJSVariantString * ::TJSAllocVariantString(const tjs_char *)');
  emit({
    t: 'probe_resolved',
    isExist: String(fns.isExist),
    normalize: String(fns.normalize),
    execExpr: String(fns.execExpr),
    allocStr: String(fns.allocStr)
  });
  installPumpHook();
});

installExporterCapture(['LoadLibraryW', 'LoadLibraryExW', 'LoadLibraryA', 'LoadLibraryExA']);
