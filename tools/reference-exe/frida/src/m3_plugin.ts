// 插件 I/O 探针（原版侧）
//
// 插件只导出 V2Link/V2Unlink，但注册原生类必须经过引擎导出的三件套：
//   TJSCreateNativeClassForPlugin(name, createInstance)   建类
//   TJSCreateNativeClassMethod(callback)                  建方法对象
//   TJSNativeClassRegisterNCM(class, cname, method, mname, type, flags)  注册方法名
// 回调签名（TJS_INTF_METHOD = __cdecl）：
//   tjs_error (tTJSVariant *result, tjs_int numparams, tTJSVariant **param, iTJSDispatch2 *objthis)
// 所以能在注册期拿到 类名/方法名，在调用期拿到参数个数与每个参数的变体类型（vt）。
//
// 输出：plugin_class / plugin_method（注册面）与 plugin_call（调用面）。

import { emit } from './lib';
import { installExporterCapture, onExporterReady, queryExport, ttstrName } from './krkr';

const Q_CLASS = 'tTJSNativeClassForPlugin * ::TJSCreateNativeClassForPlugin(const ttstr &,tTJSCreateNativeInstance)';
const Q_METHOD = 'tTJSNativeClassMethod * ::TJSCreateNativeClassMethod(tTJSNativeClassMethodCallback)';
const Q_REGISTER =
  'void ::TJSNativeClassRegisterNCM(tTJSNativeClass *,const tjs_char *,iTJSDispatch2 *,const tjs_char *,tTJSNativeInstanceType,tjs_uint32)';

const methodNameByObj = new Map<string, string>();
const callbackByObj = new Map<string, string>();
const nameByCallback = new Map<string, string>();
const attachedCallbacks = new Set<string>();
let callCount = 0;
const CALL_LOG_LIMIT = 4000;

function wstr(p: NativePointer | null): string | null {
  if (p === null || p.isNull()) return null;
  try {
    return p.readUtf16String();
  } catch {
    return null;
  }
}

function hookCallback(cb: NativePointer): void {
  const key = cb.toString();
  if (attachedCallbacks.has(key)) return;
  attachedCallbacks.add(key);
  Interceptor.attach(cb, {
    onEnter(args) {
      if (callCount >= CALL_LOG_LIMIT) return;
      callCount++;
      const numparams = args[1].toInt32();
      const paramArray = args[2];
      const vts: number[] = [];
      const limit = numparams > 0 && numparams < 32 ? numparams : 0;
      for (let i = 0; i < limit; i++) {
        try {
          const variant = paramArray.add(i * Process.pointerSize).readPointer();
          vts.push(variant.isNull() ? -1 : variant.add(8).readS32());
        } catch {
          vts.push(-2);
        }
      }
      emit({
        t: 'plugin_call',
        method: nameByCallback.get(key) ?? null,
        callback: key,
        numparams: numparams,
        vts: vts
      });
    },
    onLeave(retval) {
      if (callCount >= CALL_LOG_LIMIT) return;
      emit({ t: 'plugin_call_ret', callback: key, method: nameByCallback.get(key) ?? null, hr: retval.toInt32() });
    }
  });
}

onExporterReady((exporter) => {
  const createClass = queryExport(exporter, Q_CLASS);
  const createMethod = queryExport(exporter, Q_METHOD);
  const register = queryExport(exporter, Q_REGISTER);
  emit({
    t: 'plugin_hooks',
    createClass: createClass === null ? 'null' : createClass.toString(),
    createMethod: createMethod === null ? 'null' : createMethod.toString(),
    register: register === null ? 'null' : register.toString()
  });

  if (createClass !== null) {
    Interceptor.attach(createClass, {
      onEnter(args) {
        const ctx = this as Record<string, unknown>;
        ctx.name = ttstrName(args[0]);
        ctx.create = args[1];
      },
      onLeave(this, retval) {
        const ctx = this as Record<string, unknown>;
        emit({
          t: 'plugin_class',
          name: ctx.name,
          createInstance: (ctx.create as NativePointer).toString(),
          obj: retval.toString()
        });
      }
    });
  }

  if (createMethod !== null) {
    Interceptor.attach(createMethod, {
      onEnter(args) {
        (this as Record<string, unknown>).cb = args[0];
      },
      onLeave(this, retval) {
        const ctx = this as Record<string, unknown>;
        const cb = ctx.cb as NativePointer;
        methodNameByObj.set(retval.toString(), '?');
        callbackByObj.set(retval.toString(), cb.toString());
        try {
          hookCallback(cb);
        } catch (e) {
          emit({ t: 'plugin_error', where: 'hookCallback', error: String(e) });
        }
        emit({ t: 'plugin_method_obj', obj: retval.toString(), callback: cb.toString() });
      }
    });
  }

  if (register !== null) {
    Interceptor.attach(register, {
      onEnter(args) {
        const memberName = wstr(args[1]);
        const className = wstr(args[3]);
        const methodObj = args[2];
        const type = args[4].toInt32();
        const flags = args[5].toInt32();
        if (memberName !== null && methodObj !== null && !methodObj.isNull()) {
          methodNameByObj.set(methodObj.toString(), memberName);
          const cb = callbackByObj.get(methodObj.toString());
          if (cb !== undefined) nameByCallback.set(cb, memberName);
        }
        emit({
          t: 'plugin_method',
          className: className,
          method: memberName,
          type: type,
          flags: flags,
          methodObj: methodObj.toString()
        });
      }
    });
  }
});

installExporterCapture(['LoadLibraryW', 'LoadLibraryExW', 'LoadLibraryA', 'LoadLibraryExA']);
