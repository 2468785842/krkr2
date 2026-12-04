// Shared helpers for the reference-exe Frida agents.
//
// Frida 17 removed the process-wide `Module.getExportByName`; exports are
// resolved per module now, and forwarders (kernel32 -> kernelbase) come back as
// the address of the real implementation.

export interface AgentCfg {
  log: boolean;
  logLimit: number;
  fake: boolean;
  [key: string]: unknown;
}

declare const __CFG__: Partial<AgentCfg> | undefined;

export function readCfg<T extends AgentCfg>(defaults: T): T {
  const raw = typeof __CFG__ === 'object' && __CFG__ ? __CFG__ : {};
  return Object.assign({}, defaults, raw) as T;
}

export function emit(event: Record<string, unknown>): void {
  send(Object.assign({ ts: Date.now() }, event));
}

export function logMsg(msg: string): void {
  send({ kind: 'log', msg: msg });
}

export function hexOfUtf16(str: string): string {
  const out: string[] = [];
  for (let i = 0; i < str.length; i++) {
    const c = str.charCodeAt(i);
    out.push((c & 0xff).toString(16).padStart(2, '0'), (c >> 8).toString(16).padStart(2, '0'));
  }
  return out.join('');
}

export function hexOfBytes(p: NativePointer, n: number): string | null {
  try {
    const buf = p.readByteArray(n);
    if (buf === null) return null;
    return Array.from(new Uint8Array(buf))
      .map((b) => b.toString(16).padStart(2, '0'))
      .join('');
  } catch {
    return null;
  }
}

export function callerModule(addr: NativePointer | null): string | null {
  if (addr === null) return null;
  try {
    const m = Process.findModuleByAddress(addr);
    return m ? m.name : null;
  } catch {
    return null;
  }
}

// Ordered by "owns the real implementation" first: kernel32 exports mostly
// forward into kernelbase, and hooking both produces two events per call.
const DEFAULT_MODULES = ['kernelbase.dll', 'kernel32.dll', 'user32.dll', 'ntdll.dll'];
const hooked = new Set<string>();
const missing: string[] = [];

export function exportAddrs(name: string, modules: string[] = DEFAULT_MODULES): NativePointer[] {
  for (const m of modules) {
    try {
      const mod = Process.getModuleByName(m);
      const a = mod.getExportByName(name);
      if (a !== null && !a.isNull()) return [a];
    } catch {
      // not exported by this module
    }
  }
  try {
    const a = Module.findGlobalExportByName(name);
    if (a !== null && !a.isNull()) return [a];
  } catch {
    // unknown export
  }
  return [];
}

export function hookApi(
  name: string,
  callbacks: InvocationListenerCallbacks,
  modules: string[] = DEFAULT_MODULES
): boolean {
  const addrs = exportAddrs(name, modules);
  if (addrs.length === 0) {
    if (!missing.includes(name)) missing.push(name);
    return false;
  }
  for (const a of addrs) {
    const key = a.toString();
    if (hooked.has(key)) continue;
    hooked.add(key);
    Interceptor.attach(a, callbacks);
  }
  return true;
}

export function hookStats(): { hooked: number; missing: string[] } {
  return { hooked: hooked.size, missing: missing.slice() };
}

export function announce(module: string, extra: Record<string, unknown> = {}): void {
  const stats = hookStats();
  send(
    Object.assign(
      {
        kind: 'ready',
        t: 'ready',
        module: module,
        hooked: stats.hooked,
        missing: stats.missing,
        pid: Process.id,
        arch: Process.arch
      },
      extra
    )
  );
}

// Frida hands hooks a `this` context; agents stash per-call values on it.
export type Ctx = Record<string, unknown>;

export function ctxOf(self: unknown): Ctx {
  return self as Ctx;
}

export function argsWrite(args: InvocationArguments, index: number, value: NativePointer): void {
  (args as unknown as NativePointer[])[index] = value;
}

export function np(v: number): NativePointer {
  return ptr(v.toString());
}
