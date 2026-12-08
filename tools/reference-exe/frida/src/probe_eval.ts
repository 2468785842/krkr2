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
// 晚执行批次：evalList 在 armed 后第一次消息泵入口就一次性跑完（约 7s），
// 对"场景要 200s 才到"的探针太早。evalLateList 用独立定时器 + 独立 fired 标记，
// 在 cfg.evalLateDelayMs 时刻再由消息泵线程执行一次。
// 注意：必须留在消息泵线程上调 TVPExecuteExpression，不能从 timer 线程直接调。
let lateArmed = false;
let lateFired = false;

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

function cfgNumber(key: string, dflt: number): number {
  const cfg = typeof __CFG__ === 'object' && __CFG__ ? (__CFG__ as Record<string, unknown>) : null;
  if (cfg === null) return dflt;
  const v = cfg[key];
  return typeof v === 'number' && isFinite(v) ? v : dflt;
}

function cfgList(key: string): string[] {
  const cfg = typeof __CFG__ === 'object' && __CFG__ ? (__CFG__ as Record<string, unknown>) : null;
  if (cfg === null) return [];
  const v = cfg[key];
  return Array.isArray(v) ? (v as string[]) : [];
}

function evalOne(expr: string, phase: string): void {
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
    emit({ t: 'eval_result', phase, expr, ok: true, vt, value });
  } catch (e) {
    emit({ t: 'eval_result', phase, expr, ok: false, error: String(e) });
  }
}

function runProbes(): void {
  emit({ t: 'probe_thread', tid: Process.getCurrentThreadId() });
  for (const expr of cfgList('evalList')) evalOne(expr, 'early');
}

function runLateProbes(): void {
  emit({ t: 'probe_thread_late', tid: Process.getCurrentThreadId() });
  for (const expr of cfgList('evalLateList')) evalOne(expr, 'late');
}
function installPumpHook(): void {
  const user32 = Process.getModuleByName('user32.dll');
  for (const name of ['GetMessageW', 'PeekMessageW']) {
    try {
      Interceptor.attach(user32.getExportByName(name), {
        onEnter() {
          pumpTid = Process.getCurrentThreadId();
          if (armed && !fired) {
            fired = true;
            runProbes();
          } else if (lateArmed && !lateFired) {
            lateFired = true;
            runLateProbes();
          }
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
  }, cfgNumber('evalDelayMs', 7000));
  // 晚批次：到点后把泵线程叫醒，由消息泵钩子执行（不能从 timer 线程直接调 TVPExecuteExpression）。
  const lateMs = cfgNumber('evalLateDelayMs', 0);
  if (lateMs > 0) {
    setTimeout(() => {
      lateArmed = true;
      emit({ t: 'probe_late_armed', kind: 'event', tid: pumpTid, delayMs: lateMs });
      wake();
    }, lateMs);
  }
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
