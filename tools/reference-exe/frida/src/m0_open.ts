// M0b: log the files the engine opens. CreateFileW is the route KiriKiri itself
// uses; CreateFileA and CreateFile2 are covered in case a plugin or the CRT
// takes one of those instead.

import { AgentCfg, announce, hexOfBytes, hexOfUtf16, hookApi, readCfg } from './lib';

interface Cfg extends AgentCfg {}
const CFG = readCfg<Cfg>({ log: true, logLimit: 200000, fake: false });

const counts: Record<string, number> = Object.create(null);

function report(
  api: string,
  name: string | null,
  rawHex: string | null,
  extra: Record<string, unknown>
): void {
  counts[api] = (counts[api] || 0) + 1;
  if (!CFG.log) return;
  if (counts[api] > CFG.logLimit) return;
  send(
    Object.assign(
      {
        t: 'file_open',
        kind: 'event',
        api: api,
        name: name,
        raw_hex: rawHex,
        seq: counts[api]
      },
      extra
    )
  );
}

function caller(self: unknown): string | null {
  const addr = (self as { returnAddress?: NativePointer }).returnAddress;
  if (!addr) return null;
  try {
    const m = Process.findModuleByAddress(addr);
    return m ? m.name : null;
  } catch {
    return null;
  }
}

hookApi(
  'CreateFileW',
  {
    onEnter(args) {
      const ctx = this as Record<string, unknown>;
      const p = args[0];
      ctx.path = null;
      ctx.raw = null;
      if (!p.isNull()) {
        try {
          const s = p.readUtf16String();
          ctx.path = s;
          ctx.raw = s === null ? null : hexOfUtf16(s);
        } catch {
          // unreadable buffer
        }
      }
      ctx.access = args[1].toInt32();
      ctx.share = args[2].toInt32();
      ctx.disp = args[4].toInt32();
    },
    onLeave(this, retval) {
      const ctx = this as Record<string, unknown>;
      report('CreateFileW', ctx.path as string | null, ctx.raw as string | null, {
        access: ctx.access,
        share: ctx.share,
        display: ctx.disp,
        ok: retval.toInt32() !== -1,
        handle: retval.toString(),
        from: caller(this)
      });
    }
  },
);

hookApi(
  'CreateFileA',
  {
    onEnter(args) {
      const ctx = this as Record<string, unknown>;
      const p = args[0];
      ctx.path = null;
      ctx.raw = null;
      if (!p.isNull()) {
        try {
          const s = p.readAnsiString();
          ctx.path = s;
          ctx.raw = s === null ? null : hexOfBytes(p, s.length);
        } catch {
          // unreadable buffer
        }
      }
    },
    onLeave(this, retval) {
      const ctx = this as Record<string, unknown>;
      report('CreateFileA', ctx.path as string | null, ctx.raw as string | null, {
        ok: retval.toInt32() !== -1,
        from: caller(this)
      });
    }
  },
);

hookApi(
  'CreateFile2',
  {
    onEnter(args) {
      const ctx = this as Record<string, unknown>;
      const p = args[0];
      ctx.path = null;
      ctx.raw = null;
      if (!p.isNull()) {
        try {
          const s = p.readUtf16String();
          ctx.path = s;
          ctx.raw = s === null ? null : hexOfUtf16(s);
        } catch {
          // unreadable buffer
        }
      }
    },
    onLeave(this, retval) {
      const ctx = this as Record<string, unknown>;
      report('CreateFile2', ctx.path as string | null, ctx.raw as string | null, {
        ok: retval.toInt32() !== -1,
        from: caller(this)
      });
    }
  },
);

announce('m0_open');
