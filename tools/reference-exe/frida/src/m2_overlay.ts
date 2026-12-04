// M2: when the engine asks for a storage name that also exists in overlay/,
// hand it the overlay file instead. Everything else passes through untouched.
//
// The override rewrites the incoming ttstr in place to a local `file://./...`
// name, calls the original function, then restores the caller's ttstr.

import { AgentCfg, announce, emit, hexOfUtf16, readCfg } from './lib';
import { hookApi, np } from './lib';
import { StreamApi, fileUrl, installExporterCapture, makeTtstr, onExporterReady, onStreamApis, queryExport, ttstrName } from './krkr';

interface Cfg extends AgentCfg {
  overlay?: Record<string, string>;
  overlayDir?: string;
  dump?: string[];
}

const CFG = readCfg<Cfg>({ log: true, logLimit: 200000, fake: false, overlay: {}, dump: [] });
const OVERLAY: Record<string, string> = CFG.overlay || {};
const ZZ_PREFIX = 'zz_out_';
const SINK_URL = CFG.overlayDir ? fileUrl(CFG.overlayDir + '\\m3_sink.ks') : null;
const DUMP = new Set<string>(CFG.dump || []);
const dumped = new Set<string>();

// Copy a text stream out to the host so an overlay can be produced from the
// real file instead of guessing its contents. iTJSTextReadStream is a plain
// C++ interface (TJS_INTF_METHOD = __cdecl, `this` is argument 0):
//   Destruct(0), Read(maxlen)(1), ReadBuffer(2), IsEOF(3)
function dumpTextStream(name: string, stream: NativePointer): void {
  if (stream.isNull() || dumped.has(name)) return;
  dumped.add(name);
  try {
    // tjs_uint Read(tTJSString &targ, tjs_uint size) -- the text comes back in targ.
    const vtbl = stream.readPointer();
    const read = new NativeFunction(vtbl.readPointer(), 'uint', ['pointer', 'pointer', 'uint']);
    let text = '';
    for (let i = 0; i < 4096; i++) {
      const targ = makeTtstr('').ttstr;
      const n = read(stream, targ, 65536);
      if (n === 0) break;
      const piece = ttstrName(targ);
      if (piece === null || piece.length === 0) break;
      text += piece;
    }
    send({ t: 'dump', kind: 'dump_text', name: name, text: text });
  } catch (e) {
    emit({ t: 'overlay_error', kind: 'event', name: name, error: String(e) });
  }
}
const hits: Record<string, number> = Object.create(null);
const misses: Record<string, number> = Object.create(null);
let installed = 0;

// OS-level result channel: the injected script writes files named
// `zz_probe_*` / `zz_out_<seq>_<hex>.txt` under savedata/, and CreateFileW sees
// them here even though every plugin-facing export stays silent.
hookApi('CreateFileW', {
  onEnter(args) {
    const p = args[0];
    if (p.isNull()) return;
    let path: string | null = null;
    try {
      path = p.readUtf16String();
    } catch {
      return;
    }
    if (path === null) return;
    const base = path.replace(/\\/g, '/').split('/').pop() || path;
    if (base.indexOf('zz_probe_') === 0) {
      emit({ t: 'script_probe', kind: 'event', name: base, path: path });
      return;
    }
    const m = /^zz_out_(\d+)_([0-9a-f]*)\.txt$/i.exec(base);
    if (m !== null) maybeScriptOut(base.replace(/\.txt$/i, ''));
  }
});
// Result channel: the overlaid script asks for a storage named
// `zz_out_<seq>_<hex>` and we decode the payload here, so a running TJS script
// can report text back without any writing API. 100-char cap on the whole name.
const zzParts: Record<number, string> = Object.create(null);
const zzSeen = new Set<string>();

function hexToUtf8(hex: string): string | null {
  if (hex.length % 2 !== 0) return null;
  const bytes: number[] = [];
  for (let i = 0; i < hex.length; i += 2) {
    const b = parseInt(hex.substr(i, 2), 16);
    if (isNaN(b)) return null;
    bytes.push(b);
  }
  let out = '';
  for (let i = 0; i < bytes.length; ) {
    const b = bytes[i];
    let cp = 0;
    let extra = 0;
    if (b < 0x80) { cp = b; extra = 0; }
    else if (b >= 0xc0 && b < 0xe0) { cp = b & 0x1f; extra = 1; }
    else if (b >= 0xe0 && b < 0xf0) { cp = b & 0x0f; extra = 2; }
    else if (b >= 0xf0 && b < 0xf8) { cp = b & 0x07; extra = 3; }
    else return null;
    if (i + extra >= bytes.length) return null;
    for (let k = 1; k <= extra; k++) cp = (cp << 6) | (bytes[i + k] & 0x3f);
    out += String.fromCodePoint(cp);
    i += extra + 1;
  }
  return out;
}

function maybeScriptOut(name: string): boolean {
  const m = /^zz_out_(\d+)_([0-9a-f]*)$/.exec(name);
  if (m === null) return false;
  if (zzSeen.has(name)) return true;
  zzSeen.add(name);
  const seq = parseInt(m[1], 10);
  const text = hexToUtf8(m[2]);
  zzParts[seq] = text === null ? '' : text;
  const ordered: string[] = [];
  for (let i = 0; zzParts[i] !== undefined; i++) ordered.push(zzParts[i]);
  emit({
    t: 'script_out',
    kind: 'event',
    seq: seq,
    chunk: text,
    assembled: ordered.join(''),
    name: name,
    raw_hex: hexOfUtf16(name)
  });
  return true;
}
function lookup(name: string): string | null {
  const key = name.replace(/\\/g, '/');
  // A qualified name (a scheme, or `archive>member`) must reach the archive or
  // local resolver untouched: that is how an overlay chains to the original
  // file instead of resolving to itself again.
  if (key.indexOf('://') !== -1 || key.indexOf('>') !== -1) return null;
  if (OVERLAY[key]) return OVERLAY[key];
  const base = key.split('/').pop();
  if (base && OVERLAY[base]) return OVERLAY[base];
  if (key.indexOf(ZZ_PREFIX) === 0) return SINK_URL;
  return null;
}


function attachOverride(api: StreamApi): void {
  installed++;
  emit({ t: 'overlay_install', kind: 'event', api: api.name, addr: api.addr.toString() });

  Interceptor.attach(api.addr, {
    onEnter(args) {
      const ctx = this as Record<string, unknown>;
      ctx.nameArg = args[0];
      ctx.saved = null;
      ctx.name = null;
      ctx.overridden = false;

      const name = ttstrName(args[0]);
      ctx.name = name;
      if (name === null) return;
      if (maybeScriptOut(name)) return;

      const local = lookup(name);
      if (local === null) {
        if (DUMP.has(name)) {
          ctx.dumpName = name;
          return; // let the real open happen, then dump it
        }
        misses[name] = (misses[name] || 0) + 1;
        emit({
          t: 'overlay_miss',
          kind: 'event',
          api: api.name,
          name: name,
          raw_hex: hexOfUtf16(name)
        });
        return;
      }

      try {
        const built = makeTtstr(local);
        ctx.saved = args[0].readPointer();
        args[0].writePointer(built.vs);
        ctx.overridden = true;
        hits[name] = (hits[name] || 0) + 1;
        emit({
          t: 'overlay_hit',
          kind: 'event',
          api: api.name,
          name: name,
          raw_hex: hexOfUtf16(name),
          local: local,
          ok: true
        });
      } catch (e) {
        emit({ t: 'overlay_error', kind: 'event', api: api.name, name: name, error: String(e) });
      }
    },
    onLeave(retval) {
      const ctx = this as Record<string, unknown>;
      if (ctx.dumpName) dumpTextStream(ctx.dumpName as string, retval);
      if (ctx.overridden && ctx.saved !== null) {
        try {
          (ctx.nameArg as NativePointer).writePointer(ctx.saved as NativePointer);
        } catch {
          // caller already gone; nothing to restore
        }
      }
      if (ctx.name !== null) {
        emit({
          t: 'storage_open',
          kind: 'event',
          api: api.name,
          name: ctx.name,
          raw_hex: hexOfUtf16(ctx.name as string),
          ok: !retval.isNull(),
          overridden: ctx.overridden === true
        });
      }
    }
  });
}

// TVPAddLog is in the engine's export table (`void ::TVPAddLog(const ttstr &)`),
// so engine log lines -- including any warning our overlaid script provokes --
// are readable from here. TJS itself cannot reach it (it is a plugin stub), so
// this only observes; it never produces the marker on its own.
// Storage-name resolution observability: log the first calls of every export
// that decides whether a name exists or where it maps, so a marker name that
// never reaches the hooks can still be traced to the path it took.
const CHECK_EXPORTS = [
  'bool ::TVPIsExistentStorage(const ttstr &)',
  'ttstr ::TVPGetPlacedPath(const ttstr &)',
  'bool ::TVPCheckExistentLocalFile(const ttstr &)',
  'bool ::TVPCheckExistentLocalFolder(const ttstr &)'
];
const CHECK_LIMIT = 50;
const checkCount: Record<string, number> = Object.create(null);

onExporterReady((exporter) => {
  for (const query of CHECK_EXPORTS) {
    const addr = queryExport(exporter, query);
    const label = query.split('::')[1].split('(')[0];
    if (addr === null) {
      emit({ t: 'check_hook_missing', kind: 'event', api: label });
      continue;
    }
    emit({ t: 'check_hook', kind: 'event', api: label, addr: addr.toString() });
    Interceptor.attach(addr, {
      onEnter(args) {
        const ctx = this as Record<string, unknown>;
        const name = ttstrName(args[0]);
        ctx.name = name;
        ctx.marker = name !== null && name.indexOf(ZZ_PREFIX) === 0;
        if (name !== null) {
          checkCount[label] = (checkCount[label] || 0) + 1;
          if (checkCount[label] <= CHECK_LIMIT) {
            emit({ t: 'check_call', kind: 'event', api: label, name: name, call: checkCount[label] });
          }
          if (maybeScriptOut(name)) emit({ t: 'script_out_seen_at', kind: 'event', api: label, name: name });
        }
      },
      onLeave(retval) {
        const ctx = this as Record<string, unknown>;
        if (ctx.marker === true && label === 'TVPIsExistentStorage') retval.replace(np(1));
      }
    });
  }
});
installExporterCapture(['LoadLibraryW', 'LoadLibraryExW', 'LoadLibraryA', 'LoadLibraryExA']);
onStreamApis((apis) => {
  for (const api of apis) {
    if (api.name === 'TVPCreateTextStreamForWrite') continue;
    attachOverride(api);
  }
});

announce('m2_overlay', { overlayKeys: Object.keys(OVERLAY).length, fileUrlSample: fileUrl('D:\\x\\y.ks') });
