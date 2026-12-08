// r2_psbprobe.ts — 证明原版 emoteplayer.dll 不需要外部 seed 就能解 PSB
//
// 背景：patch.tjs 里那行 `Motion.ResourceManager.setEmotePSBDecryptSeed(742877301)`
// 在原版上是**不可调用**的（DLL 里没有这个 API，运行时 typeof 为 undefined），
// 而且原版 exe 根本不加载 patch.tjs（实测）。所以"原版必须设 seed"是个伪条件。
//
// 本探针给出正面证据：
//   1. 解析 psbfile.dll 的导出/全局类，确认 PSBFile 可用；
//   2. 用原版自己的 Motion.ResourceManager 读一个 psb，
//      成功即证明 DLL 内建的 StructCryptFilter/PSBFilter 解开了它；
//   3. 打印 root 的成员名，证明拿到的是**有内容**的树，不是空壳。
//
// 只在主线程（消息泵线程）里执行，理由与 probe_eval.ts 一致。

import { emit } from './lib';
import { installExporterCapture, onExporterReady, queryExport } from './krkr';

declare const __CFG__: Record<string, unknown> | undefined;

const Q_EXEC_EXPR = 'void ::TVPExecuteExpression(const ttstr &,tTJSVariant *)';
const Q_ALLOC_STR = 'tTJSVariantString * ::TJSAllocVariantString(const tjs_char *)';

let pumpTid = 0;
let armed = false;
let fired = false;
let execExpr: NativePointer | null = null;
let allocStr: NativePointer | null = null;

function cfgStr(key: string, def: string): string {
  const cfg = (typeof __CFG__ === 'object' && __CFG__ ? __CFG__ : {}) as Record<string, unknown>;
  const v = cfg[key];
  return typeof v === 'string' ? v : def;
}

function makeStr(text: string): NativePointer {
  if (allocStr === null) throw new Error('TJSAllocVariantString unavailable');
  const chars = Memory.allocUtf16String(text);
  const alloc = new NativeFunction(allocStr, 'pointer', ['pointer'], 'stdcall');
  const vs = alloc(chars) as NativePointer;
  if (vs.isNull()) throw new Error('alloc returned null');
  const tt = Memory.alloc(Process.pointerSize);
  tt.writePointer(vs);
  return tt;
}

/** 求值并返回 (vt, 描述串)。原版对不少表达式会抛，所以异常单独报。 */
function evalExpr(expr: string): { ok: boolean; vt: number; value: unknown; error?: string } {
  if (execExpr === null) return { ok: false, vt: -1, value: null, error: 'execExpr unavailable' };
  try {
    const tt = makeStr(expr);
    const variant = Memory.alloc(32);
    variant.writeByteArray(new Uint8Array(32).buffer);
    new NativeFunction(execExpr, 'void', ['pointer', 'pointer'], 'stdcall')(tt, variant);
    const vt = variant.add(8).readS32();
    let value: unknown = null;
    if (vt === 4) value = variant.readS32();
    else if (vt === 5) value = variant.readDouble();
    else if (vt === 2) {
      const vs = variant.readPointer();
      if (!vs.isNull()) {
        const long = vs.add(4).readPointer();
        value = long.isNull() ? vs.add(8).readUtf16String() : long.readUtf16String();
      }
    } else if (vt === 1) {
      const obj = variant.readPointer();
      value = obj.isNull() ? null : obj.toString();
    }
    return { ok: true, vt, value };
  } catch (e) {
    return { ok: false, vt: -1, value: null, error: String(e) };
  }
}

function run(): void {
  emit({ t: 'psbprobe_thread', tid: Process.getCurrentThreadId() });

  const path = cfgStr('psbPath', 'アズキ/dxlow_e-mote3.0アズキ私服a_test.psb');

  // --- 1. PSBFile 类本身是否可用 -----------------------------------------
  for (const expr of ['typeof PSBFile', 'typeof Motion.ResourceManager']) {
    const r = evalExpr(expr);
    emit({ t: 'psbprobe_typeof', expr, ...r });
  }

  // --- 2. seed API 是否存在（预期不存在） --------------------------------
  for (const expr of [
    'typeof Motion.ResourceManager.setEmotePSBDecryptSeed',
    'typeof Motion.ResourceManager.setEmotePSBDecryptFunc'
  ]) {
    const r = evalExpr(expr);
    emit({ t: 'psbprobe_seedapi', expr, ...r });
  }

  // --- 3. 用原版 PSBFile 真解一个 psb ------------------------------------
  // PSBFile 的构造器签名未知，先用不带参数的探测拿到错误类型，
  // 再用 TJS 侧 try/catch 包成单个表达式（TVPExecuteExpression 只吃表达式）。
  const probeExpr =
    '(function(){try{var f=new PSBFile(' + JSON.stringify(path) + ');' +
    'var r=f.root;' +
    'if(r===void 0||r===null)return "NOPROP";' +
    'var s="";var n=0;for(var k in r){if(n<12)s+=k+",";n++;}return "OK members="+n+" ["+s+"]";' +
    '}catch(e){return "THROW:"+e.message;}})()';
  const r3 = evalExpr(probeExpr);
  emit({ t: 'psbprobe_psbfile', expr: probeExpr, ...r3 });

  // --- 4. 走 Motion.ResourceManager 读同一个 psb --------------------------
  // 原版 ctor 需要 (kag, cacheSize)；先试 (null, size)，失败则只报错不猜。
  const rmExpr =
    '(function(){try{var rm=new Motion.ResourceManager(null, 8*1024*1024);' +
    'if(rm===void 0||rm===null)return "NOCTOR";' +
    'var o=rm.load(' + JSON.stringify(path) + ');' +
    'if(o===void 0||o===null)return "NULLLOAD";' +
    'return "OK load type="+(typeof o);' +
    '}catch(e){return "THROW:"+e.message;}})()';
  const r4 = evalExpr(rmExpr);
  emit({ t: 'psbprobe_rm', expr: rmExpr, ...r4 });

  // --- 5. 用 PSBFile 读一个"确定存在"的小 psb 再确认一次 -----------------
  const smallPath = cfgStr('psbPathSmall', 'アズキ/e-mote3.0アズキ私服a.psb');
  const r5 = evalExpr(
    '(function(){try{var f=new PSBFile(' + JSON.stringify(smallPath) + ');' +
    'return "OK root="+(typeof f.root);}catch(e){return "THROW:"+e.message;}})()'
  );
  emit({ t: 'psbprobe_psbfile2', expr: smallPath, ...r5 });
}

function wake(): void {
  try {
    const user32 = Process.getModuleByName('user32.dll');
    if (pumpTid !== 0) {
      new NativeFunction(user32.getExportByName('PostThreadMessageW'), 'int', [
        'uint', 'uint', 'uint', 'uint'
      ], 'stdcall')(pumpTid, 0, 0, 0);
    }
  } catch (e) {
    emit({ t: 'psbprobe_error', what: 'wake', error: String(e) });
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
          run();
        }
      });
    } catch (e) {
      emit({ t: 'psbprobe_error', what: 'hook ' + name, error: String(e) });
    }
  }
  setTimeout(() => {
    armed = true;
    emit({ t: 'psbprobe_armed', tid: pumpTid });
    wake();
  }, 7000);
}

onExporterReady((exporter) => {
  execExpr = queryExport(exporter, Q_EXEC_EXPR);
  allocStr = queryExport(exporter, Q_ALLOC_STR);
  emit({
    t: 'psbprobe_resolved',
    execExpr: execExpr === null ? 'null' : execExpr.toString(),
    allocStr: allocStr === null ? 'null' : allocStr.toString()
  });
  installPumpHook();
});

installExporterCapture(['LoadLibraryW', 'LoadLibraryExW', 'LoadLibraryA', 'LoadLibraryExA']);
