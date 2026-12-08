// r1_surface.ts — 原版 emoteplayer.dll 的 TJS 注册面 / 调用面采集器
//
// 目标：把“插件注册了哪些类/成员/种类/flags”和“运行期按名调用了什么”变成
// 结构化事件，不靠特征码或猜测。全部依据 external/krkrz 源码：
//
//  A. 直连型：ncbRegistNativeClass::RegistBegin 调
//     TJSCreateNativeClassForPlugin 建类，RegistItem 调
//     TJSNativeClassRegisterNCM(cls, name, dsp, classname, type, flags)
//     （ncbind.hpp:1857-1890）。type ∈ {nitClass=0,nitMethod=1,nitProperty=2}
//     （tjsNative.h:28-33）；flags 见 tjsInterface.h:25-33。
//  B. attach 型：ncbAttachTJS2Class 不建新类，而是把成员
//     PropSet(TJS_MEMBERENSURE|flg, name, ..., _tjs2ClassObj)
//     写进既有全局类（ncbind.hpp:2033-2048）。因此只钩 RegisterNCM 会漏掉
//     attach 的类。Retail DLL 里 LayerMeshSupport 就是这种
//     （RTTI: ncbAttachTJS2ClassAutoRegister<VLayerMeshSupport>）。
//     于是额外钩目标类对象（默认 Layer）的 vtable[6]=PropSet 与
//     vtable[10]=PropSetByVS，把 attach 写入的 名字/对象/flags 抓下来。
//  C. 调用面：iTJSDispatch2 vtable 顺序见 tjsInterface.h:114-202，
//     [2]=FuncCall，成员名 args[2]、numparams=args[5]、param=args[6]、
//     objthis=args[7]。插件 C++ 回调签名见 tjsNative.h:61-63。
//  D. tTJSVariant = { union; tTJSVariantType vt; }，#pragma pack(4)，
//     32 位下 vt 在 +8（tjsVariant.h:139-157）。

declare const __CFG__: Record<string, unknown> | undefined;

import { emit } from './lib';
import { installExporterCapture, onExporterReady, queryExport, ttstrName } from './krkr';

const Q_CLASS = 'tTJSNativeClassForPlugin * ::TJSCreateNativeClassForPlugin(const ttstr &,tTJSCreateNativeInstance)';
const Q_METHOD = 'tTJSNativeClassMethod * ::TJSCreateNativeClassMethod(tTJSNativeClassMethodCallback)';
const Q_PROPERTY =
  'tTJSNativeClassProperty * ::TJSCreateNativeClassProperty(tTJSNativeClassPropertyGetCallback,tTJSNativeClassPropertySetCallback)';
const Q_REGISTER =
  'void ::TJSNativeClassRegisterNCM(tTJSNativeClass *,const tjs_char *,iTJSDispatch2 *,const tjs_char *,tTJSNativeInstanceType,tjs_uint32)';
const Q_GLOBAL = 'iTJSDispatch2 * ::TVPGetScriptDispatch()';

/** 分派对象（方法/属性对象）-> 成员名 */
const memberByDispatch = new Map<string, string>();
const classByDispatch = new Map<string, string>();
/** 插件回调地址 -> 成员名（反查用） */
const memberByCallback = new Map<string, string>();
const callbackByDispatch = new Map<string, string>();
/** 类对象地址 -> 类名（ncbind 的 Variant 常量走 PropSet，靠这个归属） */
const classNameByObject = new Map<string, string>();
const hookedCallbacks = new Set<string>();
const hookedFuncCall = new Set<string>();
const hookedFuncCallLabel = new Map<string, string>();
const hookedPropGet = new Set<string>();
const hookedPropSet = new Set<string>();

let callCount = 0;
let dispatchCount = 0;
const CALL_LIMIT = 20000;
const DISPATCH_LIMIT = 200000;

// cfg.dispatchClasses：只记录这些类发起的按名分派（其余仍然计入限额但不落盘）。
// 用途：原版场景里 MenuItem/KAGParser/Array 的调用量极大，会把配额吃光，
// 真正关心的 Motion/EmotePlayer 调用就再也记不到。给空则全记。
const dispatchClasses = new Set<string>(
  (() => {
    const cfg = (typeof __CFG__ === 'object' && __CFG__ ? __CFG__ : {}) as Record<string, unknown>;
    const v = cfg.dispatchClasses;
    return Array.isArray(v) ? (v as string[]) : [];
  })()
);

// cfg.quietProps：不落盘 prop_get/prop_set。属性访问量极大（单轮 49.9 万条），
// 逐条 emit 会饿死 JS 线程，导致 probe_eval 的 setTimeout（晚执行批次）跑不动。
const quietProps = (() => {
  const cfg = (typeof __CFG__ === 'object' && __CFG__ ? __CFG__ : {}) as Record<string, unknown>;
  return cfg.quietProps === true;
})();

function wstr(p: NativePointer | null): string | null {
  if (p === null || p.isNull()) return null;
  try {
    return p.readUtf16String();
  } catch {
    return null;
  }
}

interface VInfo {
  vt: number;
  v?: unknown;
}

/** 读 tTJSVariant 的 vt（+8）与标量值。 */
function variantInfo(v: NativePointer | null): VInfo {
  if (v === null || v.isNull()) return { vt: -1 };
  try {
    const vt = v.add(8).readS32();
    if (vt === 4) return { vt, v: v.readS32() };
    if (vt === 5) return { vt, v: Number((v.readDouble() as number).toFixed(6)) };
    if (vt === 2) {
      const vs = v.readPointer();
      if (vs.isNull()) return { vt, v: null };
      const long = vs.add(4).readPointer();
      return { vt, v: long.isNull() ? vs.add(8).readUtf16String() : long.readUtf16String() };
    }
    if (vt === 1) {
      const obj = v.readPointer();
      return { vt, v: obj.isNull() ? null : obj.toString() };
    }
    return { vt };
  } catch {
    return { vt: -2 };
  }
}

function readParams(numparams: number, arr: NativePointer): { vts: number[]; vals: unknown[] } {
  const vts: number[] = [];
  const vals: unknown[] = [];
  const n = numparams > 0 && numparams < 24 ? numparams : 0;
  for (let i = 0; i < n; i++) {
    try {
      const info = variantInfo(arr.add(i * Process.pointerSize).readPointer());
      vts.push(info.vt);
      vals.push(info.v === undefined ? null : info.v);
    } catch {
      vts.push(-2);
      vals.push(null);
    }
  }
  return { vts, vals };
}

/** 地址所属模块名，用来把成员归到具体 DLL（本进程有 6 个插件都在注册类）。 */
function moduleOf(p: NativePointer | null): string | null {
  if (p === null || p.isNull()) return null;
  try {
    const m = Process.findModuleByAddress(p);
    return m === null ? null : m.name;
  } catch {
    return null;
  }
}

/**
 * ncbNativeClassMethod 的对象布局里回调在 +12
 * （vtable(0) + 计数/杂项(4,8) + Proc(12)）——本文件不靠它做主线，
 * 主线用 TJSCreateNativeClassMethod 的 args[0] 直接取（tjsNative.h:76-98）。
 */


// --- 插件 C++ 回调（调用面 A） ----------------------------------------------

function hookCallback(cb: NativePointer, kind: string): void {
  const key = cb.toString();
  if (hookedCallbacks.has(key)) return;
  hookedCallbacks.add(key);
  try {
    Interceptor.attach(cb, {
      onEnter(args) {
        if (callCount >= CALL_LIMIT) return;
        callCount++;
        const numparams = args[1].toInt32();
        const { vts, vals } = readParams(numparams, args[2]);
        emit({
          t: 'call_enter',
          kind,
          member: memberByCallback.get(key) ?? null,
          class: classByDispatch.get(key) ?? null,
          callback: key,
          numparams,
          vts,
          vals
        });
      },
      onLeave(retval) {
        emit({ t: 'call_leave', callback: key, member: memberByCallback.get(key) ?? null, hr: retval.toInt32() });
      }
    });
  } catch (e) {
    emit({ t: 'surface_error', where: 'hookCallback', kind, addr: key, error: String(e) });
  }
}

// --- 按名分派（调用面 B） ----------------------------------------------------

function hookFuncCall(obj: NativePointer, label: string): void {
  if (obj.isNull()) return;
  try {
    const vtbl = obj.readPointer();
    const fc = vtbl.add(2 * Process.pointerSize).readPointer();
    const key = fc.toString();
    // 整个进程的对象大多共用同一份实现（模板实例按签名合并），按函数地址去重后
    // 只会挂一次。为了仍能分辨"是哪一个成员"，在 onEnter 里用 args[0]（`this`，
    // 也就是被调用的那个分派对象自己）回查注册表。
    //
    // 这一点很关键：TJS 直接调用成员方法时 FuncCall 的 membername 是 NULL，
    // 所以早期版本"按 args[2] 取名字"对插件方法一律拿到 null，
    // 会得出"EmotePlayer 从未被调用"的**错误**结论。args[0] 才是可靠身份。
    if (hookedFuncCall.has(key)) {
      hookedFuncCallLabel.set(key, hookedFuncCallLabel.get(key) ?? label);
      return;
    }
    hookedFuncCall.add(key);
    hookedFuncCallLabel.set(key, label);
    emit({ t: 'surface_dispatch_hooked', label, obj: obj.toString(), funcCall: key });
    Interceptor.attach(fc, {
      onEnter(args) {
        if (dispatchCount >= DISPATCH_LIMIT) return;
        dispatchCount++;
        const numparams = args[5].toInt32();
        const { vts } = readParams(numparams, args[6]);
        // args[0] = 被调用的分派对象自身（方法对象/类对象），用它回查注册表，
        // 才拿得到"哪个类的哪个成员"。membername（args[2]）对直接方法调用是 NULL。
        const selfKey = args[0].isNull() ? null : args[0].toString();
        const selfMember = selfKey === null ? null : memberByDispatch.get(selfKey) ?? null;
        const selfClass = selfKey === null ? null : classByDispatch.get(selfKey) ?? null;
        // 过滤必须在 emit 之前：否则限额会被噪声类吃光。
        if (dispatchClasses.size > 0 && (selfClass === null || !dispatchClasses.has(selfClass))) return;
        const objthis = args[7];
        const otKey = objthis.isNull() ? null : objthis.toString();
        emit({
          t: 'dispatch_call',
          label: hookedFuncCallLabel.get(key) ?? label,
          member: wstr(args[2]),
          selfMember,
          selfClass,
          numparams,
          vts,
          objthis: otKey,
          objClass: otKey === null ? null : classNameByObject.get(otKey) ?? null,
          objMember: otKey === null ? null : memberByDispatch.get(otKey) ?? null,
          funcCall: key
        });
      }
    });
  } catch (e) {
    emit({ t: 'surface_error', where: 'hookFuncCall', label, error: String(e) });
  }
}

// --- 属性对象的 PropGet / PropSet -------------------------------------------

function hookPropertyAccess(obj: NativePointer, get: string, set: string, label: string): void {
  if (obj.isNull()) return;
  try {
    const vtbl = obj.readPointer();
    const pg = vtbl.add(4 * Process.pointerSize).readPointer();
    const ps = vtbl.add(6 * Process.pointerSize).readPointer();
    if (!hookedPropGet.has(pg.toString())) {
      hookedPropGet.add(pg.toString());
      Interceptor.attach(pg, {
        onEnter(args) {
          // cfg.quietProps：属性访问事件量极大（实测单轮 49.9 万条 prop_get），
          // 逐条 emit 会把 JS 线程饿死，连 setTimeout 都跑不动，晚执行批次因此不触发。
          // 只要调用面/PSB 序列时把它关掉。
          if (quietProps) return;
          emit({
            t: 'prop_get',
            label,
            member: wstr(args[2]),
            objthis: args[4].isNull() ? null : args[4].toString(),
            getter: get
          });
        }
      });
    }
    if (!hookedPropSet.has(ps.toString())) {
      hookedPropSet.add(ps.toString());
      Interceptor.attach(ps, {
        onEnter(args) {
          if (quietProps) return;
          const info = variantInfo(args[3]);
          emit({
            t: 'prop_set',
            label,
            member: wstr(args[1]),
            objthis: args[4].isNull() ? null : args[4].toString(),
            setter: set,
            vt: info.vt,
            value: info.v === undefined ? null : info.v
          });
        }
      });
    }
  } catch (e) {
    emit({ t: 'surface_error', where: 'hookPropertyAccess', label, error: String(e) });
  }
}

// --- attach 目标类：抓 PropSet / PropSetByVS 写入 ----------------------------

/**
 * 钩住既有类对象的成员写入。attach 型注册（ncbAttachTJS2Class::RegistVariant）
 * 走的就是这条路径，能拿到 名字 / flags / 分派对象地址。
 *
 * 参数下标（x86 32 位 __cdecl，`this` 占 args[0]，声明参数从 args[1] 起；
 * 与 m3_plugin 里 FuncCall 的 args[2]=membername 是同一条依据）：
 *   PropSet(flag, membername, hint, param, objthis)      -> args[1..5]
 *   PropSetByVS(flag, membername, param, objthis)        -> args[1..4]
 * 早期版本把 hint 当 param 读（多算了一位），拿到的是 vt=-1；已按
 * tjsInterface.h:157-172 / 189-195 修正。
 *
 * 注意：tTJSCustomObject::PropSet 是整个进程共享的同一个函数地址，
 * 全局对象与每个类对象的写入都会进来，所以必须按 objthis 过滤。
 */
function hookAttachTarget(global: NativePointer, name: string): void {
  try {
    // iTJSDispatch2::PropGet(flag, membername, hint, result, objthis)
    // 32 位 __cdecl，`this` 按栈传入、是第 0 个参数。
    const vtbl = global.readPointer();
    const propGet = new NativeFunction(vtbl.add(4 * Process.pointerSize).readPointer(), 'int', [
      'pointer',
      'uint',
      'pointer',
      'pointer',
      'pointer',
      'pointer'
    ]);
    const namePtr = Memory.allocUtf16String(name);
    const out = Memory.alloc(32);
    const er = propGet(global, 0, namePtr, NULL, out, global) as number;
    if (er !== 0) {
      emit({ t: 'attach_missing', class: name, er });
      return;
    }
    const info = variantInfo(out);
    if (info.vt !== 1 || typeof info.v !== 'string') {
      emit({ t: 'attach_missing', class: name, reason: 'not an object', vt: info.vt });
      return;
    }
    const obj = ptr(info.v as string);
    emit({ t: 'attach_target', class: name, obj: obj.toString() });
    const targetKey = obj.toString();

    const tv = obj.readPointer();
    const ps = tv.add(6 * Process.pointerSize).readPointer();
    const psvs = tv.add(10 * Process.pointerSize).readPointer();

    // 顺便记录 attach 目标类自身的 vtable 归属，便于报告引用。
    emit({ t: 'attach_target_vtable', class: name, obj: targetKey, propSet: ps.toString(), propSetByVS: psvs.toString() });

    if (!hookedPropSet.has(ps.toString())) {
      hookedPropSet.add(ps.toString());
      Interceptor.attach(ps, {
        onEnter(args) {
          const objthis = args[5];
          if (objthis.isNull() || objthis.toString() !== targetKey) return;
          const flag = args[1].toInt32();
          const member = wstr(args[2]);
          const val = variantInfo(args[4]);
          let dspStr: string | null = null;
          let cbModule: string | null = null;
          let cb: string | null = null;
          let vtableModule: string | null = null;
          if (val.vt === 1 && typeof val.v === 'string') {
            dspStr = val.v as string;
            if (member !== null) {
              memberByDispatch.set(dspStr, member);
              const known = callbackByDispatch.get(dspStr);
              if (known !== undefined) memberByCallback.set(known, member);
            }
            // ncbNativeClassMethod 的对象布局：vtable(0) + 计数/杂项(4,8) + Proc(12)。
            // 取 Proc 的所属模块即可判断这条成员是哪个 DLL 注册的。
            try {
              const p = ptr(dspStr).add(12).readPointer();
              if (!p.isNull()) {
                cb = p.toString();
                cbModule = moduleOf(p);
              }
            } catch {
              cbModule = null;
            }
            // 分派对象自身的 vtable 一定落在注册它的模块里（模板实例在同一 DLL），
            // 用它可以给每条 attach 成员归属模块，不依赖方法对象的内部布局。
            try {
              const vt = ptr(dspStr).readPointer();
              if (!vt.isNull()) vtableModule = moduleOf(vt);
            } catch {
              vtableModule = null;
            }
          }
          emit({
            t: 'attach_write',
            class: name,
            via: 'PropSet',
            flag,
            member,
            vt: val.vt,
            dsp: dspStr,
            callback: cb,
            callbackModule: cbModule,
            vtableModule
          });
        }
      });
    }
    if (!hookedPropSet.has(psvs.toString())) {
      hookedPropSet.add(psvs.toString());
      Interceptor.attach(psvs, {
        onEnter(args) {
          const objthis = args[4];
          if (objthis.isNull() || objthis.toString() !== targetKey) return;
          // PropSetByVS(flag, tTJSVariantString* name, const tTJSVariant* param, objthis)
          const flag = args[1].toInt32();
          let member: string | null = null;
          try {
            const vs = args[2];
            if (!vs.isNull()) {
              const long = vs.add(4).readPointer();
              member = long.isNull() ? vs.add(8).readUtf16String() : long.readUtf16String();
            }
          } catch {
            member = null;
          }
          const val = variantInfo(args[3]);
          emit({
            t: 'attach_write',
            class: name,
            via: 'PropSetByVS',
            flag,
            member,
            vt: val.vt,
            dsp: val.vt === 1 && typeof val.v === 'string' ? (val.v as string) : null
          });
        }
      });
    }
  } catch (e) {
    emit({ t: 'surface_error', where: 'hookAttachTarget', class: name, error: String(e) });
  }
}

// --- 类对象上的常量（ncbind::RegistVariant -> PropSet） ---------------------
//
// ncbind 的 Variant(name, value) 不是 RegisterNCM，而是
// _classobj->PropSet(TJS_MEMBERENSURE|flg, name, 0, &val, _classobj)
// （cpp/core/plugin/ncbind.hpp:1877-1879）。因此常量面只能从 PropSet 拿。
// PropSet 是整个进程共用的函数地址，按 objthis 过滤到本类对象。

let hookedClassPropSets = 0;

function hookClassPropSet(obj: NativePointer, name: string): void {
  if (obj.isNull()) return;
  try {
    const vtbl = obj.readPointer();
    const ps = vtbl.add(6 * Process.pointerSize).readPointer();
    const key = ps.toString();
    if (hookedPropSet.has('class:' + key + ':' + name)) return;
    hookedPropSet.add('class:' + key + ':' + name);
    hookedClassPropSets++;
    const self = obj.toString();
    Interceptor.attach(ps, {
      onEnter(args) {
        const objthis = args[5];
        if (objthis.isNull() || objthis.toString() !== self) return;
        const flag = args[1].toInt32();
        const member = wstr(args[2]);
        const val = variantInfo(args[4]);
        emit({
          t: 'class_constant',
          class: name,
          flag,
          member,
          vt: val.vt,
          value: val.v === undefined ? null : val.v
        });
      }
    });
  } catch (e) {
    emit({ t: 'surface_error', where: 'hookClassPropSet', class: name, error: String(e) });
  }
}

// --- 注册面 -----------------------------------------------------------------

onExporterReady((exporter) => {
  const createClass = queryExport(exporter, Q_CLASS);
  const createMethod = queryExport(exporter, Q_METHOD);
  const createProperty = queryExport(exporter, Q_PROPERTY);
  const register = queryExport(exporter, Q_REGISTER);
  const getGlobal = queryExport(exporter, Q_GLOBAL);
  emit({
    t: 'surface_hooks',
    createClass: createClass === null ? 'null' : createClass.toString(),
    createMethod: createMethod === null ? 'null' : createMethod.toString(),
    createProperty: createProperty === null ? 'null' : createProperty.toString(),
    register: register === null ? 'null' : register.toString(),
    global: getGlobal === null ? 'null' : getGlobal.toString()
  });

  // attach 目标：先挂目标类的写入，再去挂注册入口，保证不漏写入。
  if (getGlobal !== null) {
    try {
      const g = new NativeFunction(getGlobal, 'pointer', [])() as NativePointer;
      if (g.isNull()) {
        emit({ t: 'attach_missing', reason: 'TVPGetScriptDispatch returned null' });
      } else {
        const cfg = (typeof __CFG__ === 'object' && __CFG__ ? (__CFG__ as any) : {}) as Record<string, unknown>;
        const names = Array.isArray(cfg.attachClasses) ? (cfg.attachClasses as string[]) : ['Layer'];
        for (const n of names) hookAttachTarget(g, n);
      }
    } catch (e) {
      emit({ t: 'surface_error', where: 'TVPGetScriptDispatch', error: String(e) });
    }
  }

  if (createClass !== null) {
    Interceptor.attach(createClass, {
      onEnter(args) {
        (this as Record<string, unknown>).name = ttstrName(args[0]);
        (this as Record<string, unknown>).create = args[1];
      },
      onLeave(retval) {
        const ctx = this as Record<string, unknown>;
        const create = ctx.create as NativePointer;
        const name = String(ctx.name);
        // ncbind 的 Variant 常量（Motion.ShapeTypePoint 等）用 RegistVariant ->
        // PropSet(TJS_MEMBERENSURE|flg, ...) 写到类对象上，不经过 RegisterNCM
        // （cpp/core/plugin/ncbind.hpp:1877-1879），所以这里把类对象也挂上，
        // 才能拿到常量面。
        classNameByObject.set(retval.toString(), name);
        hookClassPropSet(retval, name);
        emit({
          t: 'surface_class',
          name,
          createInstance: create.toString(),
          createModule: moduleOf(create),
          obj: retval.toString()
        });
        hookFuncCall(retval, 'class:' + name);
      }
    });
  }

  if (createMethod !== null) {
    Interceptor.attach(createMethod, {
      onEnter(args) {
        (this as Record<string, unknown>).cb = args[0];
      },
      onLeave(retval) {
        const cb = (this as Record<string, unknown>).cb as NativePointer;
        callbackByDispatch.set(retval.toString(), cb.toString());
        const known = memberByDispatch.get(retval.toString());
        if (known !== undefined) memberByCallback.set(cb.toString(), known);
        hookCallback(cb, 'method');
        hookFuncCall(retval, 'method:' + cb.toString());
        emit({
          t: 'surface_method_obj',
          obj: retval.toString(),
          callback: cb.toString(),
          callbackModule: moduleOf(cb),
          member: known ?? null
        });
      }
    });
  }

  if (createProperty !== null) {
    Interceptor.attach(createProperty, {
      onEnter(args) {
        const ctx = this as Record<string, unknown>;
        ctx.get = args[0];
        ctx.set = args[1];
      },
      onLeave(retval) {
        const ctx = this as Record<string, unknown>;
        const get = (ctx.get as NativePointer).toString();
        const set = (ctx.set as NativePointer).toString();
        emit({ t: 'surface_property_obj', obj: retval.toString(), get, set });
        hookPropertyAccess(retval, get, set, 'property:' + retval.toString());
      }
    });
  }

  if (register !== null) {
    Interceptor.attach(register, {
      onEnter(args) {
        const cls = args[0];
        const memberName = wstr(args[1]);
        const dsp = args[2];
        const className = wstr(args[3]);
        const type = args[4].toInt32();
        const flags = args[5].toInt32();
        if (memberName !== null && !dsp.isNull()) {
          memberByDispatch.set(dsp.toString(), memberName);
          classByDispatch.set(dsp.toString(), className ?? '?');
          const cb = callbackByDispatch.get(dsp.toString());
          if (cb !== undefined) memberByCallback.set(cb, memberName);
          // 关键：把**每一个**成员分派对象的 FuncCall 都挂上。
          // 早期版本只挂了类对象和 CreateNativeClassMethod 的返回值，
          // 但插件方法对象多数不是经由那个入口创建的，于是 EmotePlayer
          // 的 71 个成员里只有 13 个被挂到，调用面因此**系统性漏采**。
          hookFuncCall(dsp, 'member:' + (className ?? '?') + '.' + memberName);
        }
        emit({
          t: 'surface_member',
          cls: cls.isNull() ? null : cls.toString(),
          className,
          member: memberName,
          type,
          flags,
          dsp: dsp.isNull() ? null : dsp.toString(),
          dspModule: moduleOf(dsp),
          caller: moduleOf(this.returnAddress)
        });
      }
    });
  }
});

installExporterCapture(['LoadLibraryW', 'LoadLibraryExW', 'LoadLibraryA', 'LoadLibraryExA']);
