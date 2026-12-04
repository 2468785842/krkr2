// Shared KiriKiri plumbing for the storage-level agents.
//
// The exe exports nothing, so stream functions are reached through the engine's
// own function exporter, which every plugin receives via V2Link.

import { emit } from './lib';

export interface StreamApi {
  name: string;
  addr: NativePointer;
}

const Q_IStream = 'IStream * ::TVPCreateIStream(const ttstr &,tjs_uint32)';
const Q_TextRead = 'iTJSTextReadStream * ::TVPCreateTextStreamForRead(const ttstr &,const ttstr &)';
const Q_TextReadEnc =
  'iTJSTextReadStream * ::TVPCreateTextStreamForReadByEncoding(const ttstr &,const ttstr &,const ttstr &)';
const Q_TextWrite = 'iTJSTextWriteStream * ::TVPCreateTextStreamForWrite(const ttstr &,const ttstr &)';

export const STREAM_QUERIES: Array<[string, string]> = [
  ['TVPCreateIStream', Q_IStream],
  ['TVPCreateTextStreamForRead', Q_TextRead],
  ['TVPCreateTextStreamForReadByEncoding', Q_TextReadEnc],
  ['TVPCreateTextStreamForWrite', Q_TextWrite]
];

// ttstr -> text. ttstr is one pointer to tTJSVariantString, which is
// { tjs_int RefCount; tjs_char *LongString; tjs_char ShortString[22]; }.
export function ttstrName(p: NativePointer): string | null {
  try {
    if (p.isNull()) return null;
    const vs = p.readPointer();
    if (vs.isNull()) return null;
    const long = vs.add(4).readPointer();
    if (!long.isNull()) return long.readUtf16String();
    return vs.add(8).readUtf16String();
  } catch {
    return null;
  }
}

let cachedExporter: NativePointer | null = null;
const resolved: Record<string, NativePointer | null> = Object.create(null);
const listeners: Array<(apis: StreamApi[]) => void> = [];
const hookedLoaders = new Set<string>();
let hookingLoaders = false;

function queryExporter(exporter: NativePointer, query: string): NativePointer | null {
  try {
    const vtbl = exporter.readPointer();
    // TJS_INTF_METHOD is __cdecl on Win32: the object pointer is argument 0.
    const qfn = new NativeFunction(vtbl.add(Process.pointerSize).readPointer(), 'bool', [
      'pointer',
      'pointer',
      'pointer',
      'uint'
    ]);
    const nameBuf = Memory.allocUtf8String(query);
    const names = Memory.alloc(Process.pointerSize);
    names.writePointer(nameBuf);
    const out = Memory.alloc(Process.pointerSize);
    out.writePointer(NULL);
    const ok = qfn(exporter, names, out, 1);
    const fn = out.readPointer();
    return ok && !fn.isNull() ? fn : null;
  } catch (e) {
    emit({ t: 'exporter_error', kind: 'event', query: query, error: String(e) });
    return null;
  }
}

export function onStreamApis(cb: (apis: StreamApi[]) => void): void {
  listeners.push(cb);
  if (cachedExporter !== null) cb(currentApis());
}

const exporterListeners: Array<(exporter: NativePointer) => void> = [];

export function onExporterReady(cb: (exporter: NativePointer) => void): void {
  exporterListeners.push(cb);
  if (cachedExporter !== null) cb(cachedExporter);
}

export function queryExport(exporter: NativePointer, query: string): NativePointer | null {
  return queryExporter(exporter, query);
}

function currentApis(): StreamApi[] {
  const out: StreamApi[] = [];
  for (const [label] of STREAM_QUERIES) {
    const a = resolved[label];
    if (a) out.push({ name: label, addr: a });
  }
  return out;
}

function onExporter(exporter: NativePointer): void {
  if (cachedExporter !== null) return;
  cachedExporter = exporter;
  emit({ t: 'exporter', kind: 'event', ptr: exporter.toString() });

  for (const [label, query] of STREAM_QUERIES) {
    const fn = queryExporter(exporter, query);
    resolved[label] = fn;
    emit({ t: 'exporter_query', kind: 'event', query: label, addr: fn === null ? 'null' : fn.toString() });
  }

  const apis = currentApis();
  for (const cb of listeners) {
    try {
      cb(apis);
    } catch (e) {
      emit({ t: 'exporter_error', kind: 'event', error: String(e) });
    }
  }
  for (const cb of exporterListeners) {
    try {
      cb(exporter);
    } catch (e) {
      emit({ t: 'exporter_error', kind: 'event', error: String(e) });
    }
  }
}

function hookPluginEntry(handle: NativePointer): void {
  if (handle.isNull() || cachedExporter !== null) return;
  const mod = Process.findModuleByAddress(handle);
  if (mod === null) return;
  let v2link: NativePointer | null = null;
  try {
    for (const e of mod.enumerateExports()) {
      if (e.name === 'V2Link') {
        v2link = e.address;
        break;
      }
    }
  } catch {
    return;
  }
  if (v2link === null) return;
  const key = v2link.toString();
  if (hookedLoaders.has(key)) return;
  hookedLoaders.add(key);
  Interceptor.attach(v2link, {
    onEnter(args) {
      if (cachedExporter !== null) return;
      try {
        onExporter(args[0]);
      } catch (e) {
        emit({ t: 'exporter_error', kind: 'event', error: String(e) });
      }
    }
  });
}

export function installExporterCapture(loaderNames: string[]): void {
  if (hookingLoaders) return;
  hookingLoaders = true;
  for (const name of loaderNames) {
    for (const m of ['kernelbase.dll', 'kernel32.dll']) {
      let a: NativePointer | null = null;
      try {
        a = Process.getModuleByName(m).getExportByName(name);
      } catch {
        continue;
      }
      if (a === null || a.isNull()) continue;
      Interceptor.attach(a, {
        onLeave(retval) {
          hookPluginEntry(retval);
        }
      });
      break;
    }
  }
}

// Build a ttstr that points at `text`. The RefCount is deliberately huge so an
// engine-side Release() cannot free memory we own.
export function makeTtstr(text: string): { ttstr: NativePointer; vs: NativePointer } {
  const chars = Memory.alloc((text.length + 1) * 2);
  chars.writeUtf16String(text);
  const vs = Memory.alloc(32);
  vs.writeS32(0x10000000);
  vs.writePointer(chars, 4);
  vs.add(8).writeUtf16String('');
  const ttstr = Memory.alloc(Process.pointerSize);
  ttstr.writePointer(vs);
  return { ttstr: ttstr, vs: vs };
}

export function fileUrl(absPath: string): string {
  // KiriKiri's local form, matching what the engine itself prints:
  //   D:\a\b.ks  ->  file://./d/a/b.ks
  const normalized = absPath.replace(/\\/g, '/').toLowerCase();
  const withoutColon = normalized.replace(/^([a-z]):/, '$1');
  return 'file://./' + withoutColon.replace(/^\/+/, '');
}
