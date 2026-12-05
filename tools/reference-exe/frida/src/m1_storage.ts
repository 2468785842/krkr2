// M1: log the storage names the engine asks for.
//
// The exe exports nothing, so function addresses come from the engine's own
// function exporter: the engine passes it to every plugin through V2Link. We
// catch that call, then use the exporter's QueryFunctionsByNarrowString to
// resolve `TVPCreateIStream`. TVPCreateStream is not exported at all, but
// TVPCreateIStream's first statement is `stream0 = TVPCreateStream(name, flags)`,
// so its call targets are probed to find the real storage opener.
//
// ttstr layout (TJS2 2.4.x, x86): ttstr holds a tTJSVariantString*; that object
// is { tjs_int RefCount; tjs_char *LongString; tjs_char ShortString[22]; },
// so a name lives either at LongString or inline at +8.

import { AgentCfg, announce, emit, hexOfUtf16, hookApi, readCfg } from './lib';

interface Cfg extends AgentCfg {
  probeLimit: number;
}
const CFG = readCfg<Cfg>({ log: true, logLimit: 200000, fake: false, probeLimit: 50 });

const Q_IStream = 'IStream * ::TVPCreateIStream(const ttstr &,tjs_uint32)';
const Q_TextRead = 'iTJSTextReadStream * ::TVPCreateTextStreamForRead(const ttstr &,const ttstr &)';
const Q_TextReadEnc =
  'iTJSTextReadStream * ::TVPCreateTextStreamForReadByEncoding(const ttstr &,const ttstr &,const ttstr &)';
const Q_TextWrite = 'iTJSTextWriteStream * ::TVPCreateTextStreamForWrite(const ttstr &,const ttstr &)';

const resolved: Record<string, string> = {};
const probed = new Set<string>();
const probeCount: Record<string, number> = Object.create(null);
let exporterPtr: NativePointer | null = null;

function ttstrName(p: NativePointer): string | null {
  // p points at a ttstr (one pointer to tTJSVariantString).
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

function reportStorage(api: string, name: string | null, from: NativePointer | null, extra?: Record<string, unknown>): void {
  if (name === null) return;
  emit(
    Object.assign(
      {
        t: 'storage_open',
        kind: 'event',
        api: api,
        name: name,
        raw_hex: hexOfUtf16(name),
        from: from === null ? null : (Process.findModuleByAddress(from) || { name: null }).name
      },
      extra || {}
    )
  );
}

function queryExporter(exporter: NativePointer, name: string): NativePointer | null {
  try {
    const vtbl = exporter.readPointer();
    // TJS_INTF_METHOD is __cdecl, so `this` is the first stack argument.
    const qfn = new NativeFunction(vtbl.add(Process.pointerSize).readPointer(), 'bool', [
      'pointer', // this
      'pointer', // const char **name
      'pointer', // void **function
      'uint' // count
    ]);

    const nameBuf = Memory.allocUtf8String(name);
    const names = Memory.alloc(Process.pointerSize);
    names.writePointer(nameBuf);
    const out = Memory.alloc(Process.pointerSize);
    out.writePointer(NULL);

    const ok = qfn(exporter, names, out, 1);
    const fn = out.readPointer();
    if (!ok || fn.isNull()) return null;
    return fn;
  } catch (e) {
    emit({ t: 'exporter_error', kind: 'event', query: name, error: String(e) });
    return null;
  }
}

function probeCallsFrom(addr: NativePointer, limit: number): void {
  // Walk the prologue looking for `call rel32`; each target gets a probe so the
  // run itself tells us which callee receives real storage names.
  let cur = addr;
  for (let i = 0; i < limit; i++) {
    let insn: Instruction;
    try {
      insn = Instruction.parse(cur);
    } catch {
      break;
    }
    const mnemonic = insn.mnemonic;
    if (mnemonic === 'ret' || mnemonic === 'retn') break;
    if (mnemonic === 'call') {
      let target: NativePointer | null = null;
      try {
        const m = /^(?:0x)?([0-9a-f]+)$/i.exec(insn.opStr.trim());
        if (m !== null) target = ptr(m[1]);
      } catch {
        target = null;
      }
      if (target !== null && !target.isNull()) {
        const key = target.toString();
        if (!probed.has(key)) {
          probed.add(key);
          probeCount[key] = 0;
          const mod = Process.findModuleByAddress(target);
          emit({
            t: 'probe',
            kind: 'event',
            target: key,
            module: mod ? mod.name : null,
            rel: mod ? target.sub(mod.base).toString() : null,
            from_api: 'TVPCreateIStream'
          });
          Interceptor.attach(target, {
            onEnter(args) {
              probeCount[key] = (probeCount[key] || 0) + 1;
              if (probeCount[key] > CFG.probeLimit) return;
              const n = ttstrName(args[0]);
              reportStorage('probe:' + key, n, this as unknown as NativePointer);
            }
          });
        }
      }
    }
    cur = insn.next;
  }
}

function onExporter(exporter: NativePointer): void {
  if (exporterPtr !== null) return;
  exporterPtr = exporter;
  emit({ t: 'exporter', kind: 'event', ptr: exporter.toString() });

  for (const q of [Q_IStream, Q_TextRead, Q_TextReadEnc, Q_TextWrite]) {
    const fn = queryExporter(exporter, q);
    resolved[q] = fn === null ? 'null' : fn.toString();
    emit({ t: 'exporter_query', kind: 'event', query: q, addr: resolved[q] });
  }

  const isAddr = resolved[Q_IStream];
  if (isAddr !== 'null') {
    const addr = ptr(isAddr);
    Interceptor.attach(addr, {
      onEnter(args) {
        reportStorage('TVPCreateIStream', ttstrName(args[0]), (this as { returnAddress?: NativePointer }).returnAddress ?? null, { write: (args[1].toInt32() & 0x0f) !== 0 });
      }
    });
    probeCallsFrom(addr, 40);
  }

  // Text stream creation is exported and directly receives storage names.
  for (const q of [Q_TextRead, Q_TextReadEnc, Q_TextWrite]) {
    const a = resolved[q];
    if (a === 'null') continue;
    const label = q.split('::')[1].split('(')[0];
    Interceptor.attach(ptr(a), {
      onEnter(args) {
        reportStorage(label, ttstrName(args[0]), (this as { returnAddress?: NativePointer }).returnAddress ?? null, { write: label.indexOf('ForWrite') !== -1 });
      }
    });
  }
}

// The engine resolves plugin entry points without a GetProcAddress call we can
// observe, so instead hook the module load and grab V2Link from the fresh
// module's own export table. The engine calls V2Link right after loading, which
// is still after our onLeave runs.
function hookV2LinkIn(handle: NativePointer): void {
  if (handle.isNull()) return;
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
  const key = 'v2link:' + v2link.toString();
  if (probed.has(key)) return;
  probed.add(key);
  emit({ t: 'v2link_hook', kind: 'event', module: mod.name, addr: v2link.toString() });
  Interceptor.attach(v2link, {
    onEnter(args) {
      if (exporterPtr !== null) return;
      try {
        onExporter(args[0]);
      } catch (e) {
        emit({ t: 'exporter_error', kind: 'event', error: String(e) });
      }
    }
  });
}

for (const loader of ['LoadLibraryW', 'LoadLibraryExW', 'LoadLibraryA', 'LoadLibraryExA']) {
  hookApi(loader, {
    onLeave(retval) {
      hookV2LinkIn(retval);
    }
  });
}

announce('m1_storage');
