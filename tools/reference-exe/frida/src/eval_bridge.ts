// E1–E5: a TJS eval bridge that only ever calls the engine from the main thread.
//
// The engine's message pump is the hook point: jobs queued from RPC are drained
// inside PeekMessageW, which runs on the game's main thread. Pause/resume also
// lives there, so "paused" really means the main thread is parked inside the
// hook and the game cannot advance.

import { announce, emit } from './lib';
import { installExporterCapture, makeTtstr, onExporterReady, queryExport } from './krkr';

declare const __CFG__: Record<string, unknown> | undefined;

const CFG_LIST: string[] = (typeof __CFG__ === 'object' && __CFG__ && (__CFG__ as any).evalList) || [];
const CFG_DELAY: number = (typeof __CFG__ === 'object' && __CFG__ && (__CFG__ as any).evalDelayMs) || 9000;
const Q_EXPR = 'void ::TVPExecuteExpression(const ttstr &,tTJSVariant *)';
const Q_SCRIPT = 'void ::TVPExecuteScript(const ttstr &,tTJSVariant *)';

// tTJSVariant_S (x86): union { Object; Integer; Real; String; Octet; } then vt.
const VT_VOID = 0;
const VT_OBJECT = 1;
const VT_STRING = 2;
const VT_OCTET = 3;
const VT_INTEGER = 4;
const VT_REAL = 5;

interface Job {
  id: string;
  expr: string;
  mode: 'expr' | 'script' | 'wrapped' | 'safe';
}

const jobs: Job[] = [];
const results: Record<string, unknown> = Object.create(null);
let execExpr: NativePointer | null = null;
let execScript: NativePointer | null = null;
let paused = false;
let pumpHook: InvocationListener | null = null;
let pumpCount = 0;
let mainTid = 0;
let postThreadMessage: NativeFunction<number, [number, number, number, number]> | null = null;

function readVariant(p: NativePointer): unknown {
  const vt = p.add(8).readS32();
  switch (vt) {
    case VT_VOID:
      return null;
    case VT_INTEGER:
      return p.readS64().toString();
    case VT_REAL:
      return p.readDouble();
    case VT_STRING: {
      const vs = p.readPointer();
      if (vs.isNull()) return '';
      const long = vs.add(4).readPointer();
      return long.isNull() ? vs.add(8).readUtf16String() : long.readUtf16String();
    }
    case VT_OBJECT:
      return '<object>';
    case VT_OCTET:
      return '<octet>';
    default:
      return '<vt=' + vt + '>';
  }
}

function runJob(job: Job): void {
  const fn = job.mode === 'script' ? execScript : execExpr;
  if (fn === null) {
    results[job.id] = { error: 'executor not resolved' };
    return;
  }
  try {
    const variant = Memory.alloc(32);
    variant.writeByteArray(new Uint8Array(32).buffer);

    if (job.mode === 'safe') {
      // Exceptions must never cross the Frida call boundary: a thrown TJS error
      // unwinds through the native stub and leaves the engine unusable for the
      // next call. So run the expression as a statement with an internal
      // try/catch, park the value in a global, then read the global back.
      if (execScript === null || execExpr === null) {
        results[job.id] = { error: 'executors not resolved' };
        return;
      }
      const script =
        "try { global.__zz_eval_result = (" + job.expr + "); } catch(e) { global.__zz_eval_result = 'ERR:' + e.message; }";
      const body = new NativeFunction(execScript, 'void', ['pointer', 'pointer'], 'stdcall');
      body(makeTtstr(script).ttstr, NULL);
      const read = new NativeFunction(execExpr, 'void', ['pointer', 'pointer'], 'stdcall');
      read(makeTtstr('global.__zz_eval_result').ttstr, variant);
    } else {
      const text =
        job.mode === 'wrapped'
          ? "(function(){ try { return (" + job.expr + "); } catch(e) { return 'ERR:' + e.message; } })()"
          : job.expr;
      const call = new NativeFunction(fn, 'void', ['pointer', 'pointer'], 'stdcall');
      call(makeTtstr(text).ttstr, variant);
    }
    results[job.id] = { ok: true, value: readVariant(variant), vt: variant.add(8).readS32() };
  } catch (e) {
    results[job.id] = { error: String(e) };
  }
}

function wake(): void {
  // A queued job only runs when the main thread pumps; poke it with WM_NULL.
  if (postThreadMessage !== null && mainTid !== 0) {
    try {
      postThreadMessage(mainTid, 0, 0, 0);
    } catch (e) {
      emit({ t: 'pump_error', kind: 'event', error: String(e) });
    }
  }
}

let listDone = false;
let armed = false;

function runConfiguredList(): void {
  if (listDone || CFG_LIST.length === 0) return;
  listDone = true;
  const variant = Memory.alloc(32);
  for (let i = 0; i < CFG_LIST.length; i++) {
    const expr = CFG_LIST[i];
    variant.writeByteArray(new Uint8Array(32).buffer);
    try {
      const call = new NativeFunction(execExpr as NativePointer, 'void', ['pointer', 'pointer'], 'stdcall');
      call(makeTtstr(expr).ttstr, variant);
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
function drain(): void {
  while (jobs.length > 0) {
    const job = jobs.shift() as Job;
    runJob(job);
  }
}

function installMainThreadPump(): void {
  if (pumpHook !== null) return;
  let user32: Module | null = null;
  try {
    user32 = Process.getModuleByName('user32.dll');
    postThreadMessage = new NativeFunction(user32.getExportByName('PostThreadMessageW'), 'int', [
      'uint', 'uint', 'uint', 'uint'
    ], 'stdcall');
  } catch {
    emit({ t: 'pump_error', kind: 'event', error: 'no user32' });
    return;
  }

  // GetMessageW/PeekMessageW are the two places the game's main thread touches
  // its queue. Draining in both means a queued job runs on the next message.
  for (const name of ['GetMessageW', 'PeekMessageW']) {
    let addr: NativePointer | null = null;
    try {
      addr = user32.getExportByName(name);
    } catch {
      continue;
    }
    if (addr === null || addr.isNull()) continue;
    const hook = Interceptor.attach(addr, {
      onEnter() {
        pumpCount++;
        mainTid = Process.getCurrentThreadId();
        if (pumpCount === 1) {
          emit({ t: 'pump_seen', kind: 'event', api: name, tid: mainTid });
        }
        if (paused) {
          emit({ t: 'pause_enter', kind: 'event', tid: mainTid });
          recv('resume', () => undefined).wait();
          emit({ t: 'pause_leave', kind: 'event', tid: mainTid });
        }
        if (jobs.length > 0) drain();
        if (CFG_LIST.length > 0 && armed) runConfiguredList();
      }
    });
    if (pumpHook === null) pumpHook = hook;
    emit({ t: 'pump_hook', kind: 'event', api: name, addr: addr.toString() });
  }
  setTimeout(() => {
    armed = true;
    emit({ t: 'eval_list_armed', kind: 'event', count: CFG_LIST.length });
    wake();
  }, CFG_DELAY);
}
onExporterReady((exporter) => {
  execExpr = queryExport(exporter, Q_EXPR);
  execScript = queryExport(exporter, Q_SCRIPT);
  emit({
    t: 'exec_resolved',
    kind: 'event',
    expr: execExpr === null ? 'null' : execExpr.toString(),
    script: execScript === null ? 'null' : execScript.toString()
  });
  installMainThreadPump();
});

installExporterCapture(['LoadLibraryW', 'LoadLibraryExW', 'LoadLibraryA', 'LoadLibraryExA']);

rpc.exports = {
  // queue an eval for the main thread; poll `result` for the answer
  evalexpr(id: string, expr: string): boolean {
    jobs.push({ id: id, expr: expr, mode: 'expr' });
    wake();
    return true;
  },
  evalsafe(id: string, expr: string): boolean {
    jobs.push({ id: id, expr: expr, mode: 'safe' });
    wake();
    return true;
  },
  evalwrapped(id: string, expr: string): boolean {
    jobs.push({ id: id, expr: expr, mode: 'wrapped' });
    wake();
    return true;
  },
  evalstore(id: string, expr: string): boolean {
    jobs.push({ id: id, expr: expr, mode: 'script' });
    wake();
    return true;
  },
  result(id: string): unknown {
    return results[id] === undefined ? null : results[id];
  },
  pause(): boolean {
    paused = true;
    return true;
  },
  resume(): boolean {
    paused = false;
    return true;
  },
  state(): unknown {
    return { paused: paused, pending: jobs.length, pumpCount: pumpCount, mainTid: Process.getCurrentThreadId() };
  }
};

announce('eval_bridge');
