// M0a: make the process look like a ja-JP machine, the way Locale Emulator
// ends up presenting it to the app: ANSI/OEM code page 932, LCID 0x0411 and the
// Tokyo time zone. LE 2.x does that by rewriting TEB code page fields and NLS
// caches; from a Frida agent the equivalent surface is the Win32 export layer.

import {
  AgentCfg,
  announce,
  argsWrite,
  callerModule,
  ctxOf,
  emit,
  exportAddrs,
  hookApi,
  np,
  readCfg
} from './lib';

interface Cfg extends AgentCfg {}

const CFG = readCfg<Cfg>({ log: true, logLimit: 200, fake: true });

const LCID_JA = 0x0411;
const CP_JA = 932;

const counts: Record<string, number> = Object.create(null);
const logged: Record<string, number> = Object.create(null);

function note(api: string, detail: Record<string, unknown>): void {
  counts[api] = (counts[api] || 0) + 1;
  if (!CFG.log) return;
  const c = (logged[api] = (logged[api] || 0) + 1);
  if (c > CFG.logLimit) return;
  emit(Object.assign({ t: 'locale', kind: 'event', api: api, call: c, tag: CFG.tag }, detail));
}

function fixCp(v: number): number {
  return v === 0 || v === 1 ? CP_JA : v;
}

function isLead932(b: number): boolean {
  return (b >= 0x81 && b <= 0x9f) || (b >= 0xe0 && b <= 0xfc);
}

function readAnsi(p: NativePointer, maxLen: number): string | null {
  if (p.isNull()) return null;
  try {
    return p.readAnsiString(Math.min(maxLen > 0 ? maxLen : 260, 512));
  } catch {
    return null;
  }
}

function readWide(p: NativePointer, len: number): string | null {
  if (p.isNull() || len <= 0) return null;
  try {
    return p.readUtf16String(len);
  } catch {
    return null;
  }
}

// ---- code page -------------------------------------------------------------

for (const name of ['GetACP', 'GetOEMCP', 'GetConsoleCP', 'GetConsoleOutputCP']) {
  hookApi(name, {
    onEnter() {
      ctxOf(this).api = name;
    },
    onLeave(this, retval) {
      const ctx = ctxOf(this);
      const real = retval.toInt32();
      if (CFG.fake) retval.replace(np(CP_JA));
      note(String(ctx.api), {
        ret: real,
        forced: CFG.fake ? CP_JA : null,
        from: callerModule(ctxOf(this).returnAddress as NativePointer)
      });
    }
  });
}

for (const name of ['GetCPInfo', 'GetCPInfoExA', 'GetCPInfoExW']) {
  hookApi(name, {
    onEnter(args) {
      const ctx = ctxOf(this);
      ctx.api = name;
      const cp = args[0].toInt32();
      ctx.cp = cp;
      if (CFG.fake) argsWrite(args, 0, np(fixCp(cp)));
    },
    onLeave(this, retval) {
      const ctx = ctxOf(this);
      note(String(ctx.api), { cp: ctx.cp, ret: retval.toInt32() });
    }
  });
}

hookApi('IsDBCSLeadByte', {
  onEnter(args) {
    ctxOf(this).ch = args[0].toInt32() & 0xff;
  },
  onLeave(this, retval) {
    const ch = ctxOf(this).ch as number;
    if (CFG.fake) retval.replace(np(isLead932(ch) ? 1 : 0));
    note('IsDBCSLeadByte', { ch: ch, ret: retval.toInt32() });
  }
});

hookApi('IsDBCSLeadByteEx', {
  onEnter(args) {
    const ctx = ctxOf(this);
    ctx.cp = args[0].toInt32();
    ctx.ch = args[1].toInt32() & 0xff;
    if (CFG.fake) argsWrite(args, 0, np(fixCp(ctx.cp as number)));
  },
  onLeave(this, retval) {
    const ctx = ctxOf(this);
    note('IsDBCSLeadByteEx', { cp: ctx.cp, ch: ctx.ch, ret: retval.toInt32() });
  }
});

hookApi('MultiByteToWideChar', {
  onEnter(args) {
    const ctx = ctxOf(this);
    ctx.cp = args[0].toInt32();
    ctx.cb = args[3].toInt32();
    ctx.src = args[2];
    if (CFG.fake) argsWrite(args, 0, np(fixCp(ctx.cp as number)));
  },
  onLeave(this, retval) {
    const ctx = ctxOf(this);
    const cp = ctx.cp as number;
    if (cp !== 0 && cp !== 1) return;
    note('MultiByteToWideChar', {
      cp: cp,
      cb: ctx.cb,
      ret: retval.toInt32(),
      src_ansi: readAnsi(ctx.src as NativePointer, ctx.cb as number)
    });
  }
});

hookApi('WideCharToMultiByte', {
  onEnter(args) {
    const ctx = ctxOf(this);
    ctx.cp = args[0].toInt32();
    ctx.cch = args[3].toInt32();
    ctx.src = args[2];
    if (CFG.fake) argsWrite(args, 0, np(fixCp(ctx.cp as number)));
  },
  onLeave(this, retval) {
    const ctx = ctxOf(this);
    const cp = ctx.cp as number;
    if (cp !== 0 && cp !== 1) return;
    note('WideCharToMultiByte', {
      cp: cp,
      cch: ctx.cch,
      ret: retval.toInt32(),
      src_w: readWide(ctx.src as NativePointer, ctx.cch as number)
    });
  }
});

for (const name of ['LCMapStringA', 'LCMapStringW', 'CompareStringA', 'CompareStringW', 'GetStringTypeA']) {
  hookApi(name, {
    onEnter(args) {
      const ctx = ctxOf(this);
      ctx.api = name;
      const lcid = args[0].toInt32();
      ctx.lcid = lcid;
      if (CFG.fake && (lcid === 0 || lcid === 0x0400 || lcid === 0x0800)) argsWrite(args, 0, np(LCID_JA));
    },
    onLeave(this, retval) {
      const ctx = ctxOf(this);
      note(String(ctx.api), { lcid: ctx.lcid, ret: retval.toInt32() });
    }
  });
}

// ---- locale identity -------------------------------------------------------

for (const name of ['GetSystemDefaultLCID', 'GetUserDefaultLCID', 'GetThreadLocale']) {
  hookApi(name, {
    onEnter() {
      ctxOf(this).api = name;
    },
    onLeave(this, retval) {
      const ctx = ctxOf(this);
      const real = retval.toInt32();
      if (CFG.fake) retval.replace(np(LCID_JA));
      note(String(ctx.api), {
        ret: real,
        forced: CFG.fake ? LCID_JA : null,
        from: callerModule(ctx.returnAddress as NativePointer)
      });
    }
  });
}

hookApi('SetThreadLocale', {
  onEnter(args) {
    ctxOf(this).lcid = args[0].toInt32();
  },
  onLeave(this, retval) {
    const ctx = ctxOf(this);
    if (CFG.fake) retval.replace(np(1));
    note('SetThreadLocale', {
      lcid: ctx.lcid,
      ret: retval.toInt32(),
      from: callerModule(ctx.returnAddress as NativePointer)
    });
  }
});

for (const name of [
  'GetSystemDefaultUILanguage',
  'GetUserDefaultUILanguage',
  'GetSystemDefaultLangID',
  'GetUserDefaultLangID'
]) {
  hookApi(name, {
    onEnter() {
      ctxOf(this).api = name;
    },
    onLeave(this, retval) {
      const ctx = ctxOf(this);
      const real = retval.toInt32();
      if (CFG.fake) retval.replace(np(LCID_JA & 0xffff));
      note(String(ctx.api), {
        ret: real,
        forced: CFG.fake ? LCID_JA & 0xffff : null,
        from: callerModule(ctx.returnAddress as NativePointer)
      });
    }
  });
}

for (const name of ['GetUserDefaultLocaleName', 'GetSystemDefaultLocaleName']) {
  hookApi(name, {
    onEnter(args) {
      const ctx = ctxOf(this);
      ctx.buf = args[0];
      ctx.cch = args[1].toInt32();
    },
    onLeave(this, retval) {
      const ctx = ctxOf(this);
      const len = retval.toInt32();
      const buf = ctx.buf as NativePointer;
      if (CFG.fake && len > 0 && !buf.isNull()) {
        try {
          buf.writeUtf16String('ja-JP');
          retval.replace(np(6));
        } catch {
          // buffer too small or unreadable; leave the real value
        }
      }
      note(name, { cch: ctx.cch, ret: len });
    }
  });
}

for (const name of ['GetLocaleInfoA', 'GetLocaleInfoW']) {
  hookApi(name, {
    onEnter(args) {
      const ctx = ctxOf(this);
      ctx.api = name;
      const lcid = args[0].toInt32();
      ctx.lcid = lcid;
      ctx.type = args[1].toInt32();
      if (CFG.fake && (lcid === 0 || lcid === 0x0400 || lcid === 0x0800)) argsWrite(args, 0, np(LCID_JA));
    },
    onLeave(this, retval) {
      const ctx = ctxOf(this);
      note(String(ctx.api), {
        lcid: ctx.lcid,
        lctype: '0x' + (ctx.type as number).toString(16),
        ret: retval.toInt32(),
        from: callerModule(ctx.returnAddress as NativePointer)
      });
    }
  });
}

for (const name of ['IsValidLocale', 'IsValidLocaleName', 'EnumSystemLocalesA', 'EnumSystemLocalesW']) {
  hookApi(name, {
    onEnter() {
      ctxOf(this).api = name;
    },
    onLeave(this, retval) {
      note(String(ctxOf(this).api), { ret: retval.toInt32() });
    }
  });
}

// ---- time zone -------------------------------------------------------------
// TIME_ZONE_INFORMATION: Bias, StandardName[32], StandardDate, StandardBias,
// DaylightName[32], DaylightDate, DaylightBias -- 172 bytes on x86 and x64.

const TZI_SIZE = 172;

function writeWcharArray(p: NativePointer, str: string, chars: number): void {
  const bytes = chars * 2;
  const tmp = Memory.alloc(bytes);
  tmp.writeUtf16String(str);
  const data = tmp.readByteArray(bytes);
  if (data !== null) p.writeByteArray(data);
}

function fillTokyo(p: NativePointer): void {
  p.writeS32(-540); // UTC+9
  writeWcharArray(p.add(4), '東京 (標準時)', 32);
  p.add(68).writeByteArray(new Uint8Array(16).buffer); // StandardDate
  p.writeS32(0, 84); // StandardBias
  writeWcharArray(p.add(88), '東京 (夏時間)', 32);
  p.add(152).writeByteArray(new Uint8Array(16).buffer); // DaylightDate
  p.writeS32(-60, 168); // DaylightBias
}

hookApi('GetTimeZoneInformation', {
  onEnter(args) {
    ctxOf(this).p = args[0];
  },
  onLeave(this, retval) {
    const ctx = ctxOf(this);
    const real = retval.toInt32();
    const p = ctx.p as NativePointer;
    if (CFG.fake && !p.isNull() && real !== -1) {
      try {
        fillTokyo(p);
        retval.replace(np(1)); // TIME_ZONE_ID_STANDARD
      } catch (e) {
        note('GetTimeZoneInformation', { error: String(e) });
      }
    }
    note('GetTimeZoneInformation', {
      ret: real,
      forced: CFG.fake ? 1 : null,
      from: callerModule(ctx.returnAddress as NativePointer)
    });
  }
});

hookApi('GetDynamicTimeZoneInformation', {
  onEnter(args) {
    ctxOf(this).p = args[0];
  },
  onLeave(this, retval) {
    const ctx = ctxOf(this);
    const real = retval.toInt32();
    const p = ctx.p as NativePointer;
    if (CFG.fake && !p.isNull() && real !== -1) {
      try {
        fillTokyo(p);
        writeWcharArray(p.add(TZI_SIZE), 'Tokyo Standard Time', 128);
        p.add(TZI_SIZE + 256).writeU8(0);
        retval.replace(np(1));
      } catch (e) {
        note('GetDynamicTimeZoneInformation', { error: String(e) });
      }
    }
    note('GetDynamicTimeZoneInformation', { ret: real, forced: CFG.fake ? 1 : null });
  }
});

// LE patches the time zone at this NT layer; log it so M0L can show whether the
// engine reaches the struct through NtQuerySystemInformation instead.
hookApi('NtQuerySystemInformation', {
  onEnter(args) {
    ctxOf(this).cls = args[0].toInt32();
  },
  onLeave(this, retval) {
    const cls = ctxOf(this).cls as number;
    if (cls === 44) note('NtQuerySystemInformation', { cls: cls, ret: retval.toInt32() });
  }
});

// ---- CRT narrow/wide conversion -------------------------------------------
// The engine turns Shift_JIS script text into UTF-16 through TJS_mbstowcs,
// which is the CRT's mbstowcs (tjsConfig.h: TJS_mbstowcs -> mbstowcs). The CRT
// caches the ANSI code page while its DLL is initialized -- before a Frida agent
// can hook anything -- so with the system "UTF-8 beta" ACP of 65001 the
// conversion fails and the engine reports TJSNarrowToWideConversionError.
// Replacing the exported entry points is the only place early enough to matter.

interface CrtConv {
  module: string;
  name: string;
  wide: boolean;
}

const CRT_CONVS: CrtConv[] = [
  { module: 'msvcrt.dll', name: 'mbstowcs', wide: false },
  { module: 'msvcrt.dll', name: 'wcstombs', wide: true },
  { module: 'ucrtbase.dll', name: 'mbstowcs', wide: false },
  { module: 'ucrtbase.dll', name: 'wcstombs', wide: true }
];

type ConvFn = (...a: any[]) => number;

function win32Conv(type: 'narrow' | 'wide'): ConvFn {
  if (type === 'narrow') {
    const addr = exportAddrs('MultiByteToWideChar')[0];
    const fn = new NativeFunction(addr, 'int', ['uint', 'uint', 'pointer', 'int', 'pointer', 'int']);
    return fn as unknown as ConvFn;
  }
  const addr = exportAddrs('WideCharToMultiByte')[0];
  const fn = new NativeFunction(addr, 'int', [
    'uint', 'uint', 'pointer', 'int', 'pointer', 'int', 'pointer', 'pointer'
  ]);
  return fn as unknown as ConvFn;
}

const installedCrt: string[] = [];

for (const conv of CRT_CONVS) {
  let addr: NativePointer | null = null;
  try {
    addr = Process.getModuleByName(conv.module).getExportByName(conv.name);
  } catch {
    continue;
  }
  if (addr === null || addr.isNull()) continue;

  const kernel = win32Conv(conv.wide ? 'wide' : 'narrow');
  const cb = conv.wide
    ? new NativeCallback(
        (dest: NativePointer, src: NativePointer, count: number) => {
          if (src.isNull()) return 4294967295;
          const wc2mb = kernel;
          if (dest.isNull()) {
            const n = wc2mb(CP_JA, 0, src, -1, NULL, 0, NULL, NULL);
            return n > 0 ? n - 1 : 4294967295;
          }
          let n = wc2mb(CP_JA, 0, src, -1, dest, count, NULL, NULL);
          if (n > 0) return n - 1;
          n = wc2mb(CP_JA, 0, src, count, dest, count, NULL, NULL);
          return n > 0 ? n : 4294967295;
        },
        'uint',
        ['pointer', 'pointer', 'uint']
      )
    : new NativeCallback(
        (dest: NativePointer, src: NativePointer, count: number) => {
          if (src.isNull()) return 4294967295;
          const mb2wc = kernel;
          if (dest.isNull()) {
            const n = mb2wc(CP_JA, 0, src, -1, NULL, 0);
            return n > 0 ? n - 1 : 4294967295;
          }
          let n = mb2wc(CP_JA, 0, src, -1, dest, count);
          if (n > 0) return n - 1;
          n = mb2wc(CP_JA, 0, src, count, dest, count);
          return n > 0 ? n : 4294967295;
        },
        'uint',
        ['pointer', 'pointer', 'uint']
      );

  Interceptor.replace(addr, cb);
  installedCrt.push(`${conv.module}!${conv.name}`);
  note('crt:' + conv.module + '!' + conv.name, {
    installed: true,
    module: conv.module,
    symbol: conv.name
  });
}

// ---- diagnostics -----------------------------------------------------------
// The engine reports fatal problems through MessageBox and OutputDebugString;
// both are logged so a run that dies early explains itself.

for (const name of ['MessageBoxW', 'MessageBoxA']) {
  const wide = name === 'MessageBoxW';
  hookApi(name, {
    onEnter(args) {
      const ctx = ctxOf(this);
      ctx.api = name;
      ctx.text = null;
      ctx.caption = null;
      const tp = args[1];
      const cp = args[2];
      try {
        ctx.text = tp.isNull() ? null : wide ? tp.readUtf16String() : tp.readAnsiString();
        ctx.caption = cp.isNull() ? null : wide ? cp.readUtf16String() : cp.readAnsiString();
      } catch {
        // unreadable
      }
      ctx.type = args[3].toInt32();
    },
    onLeave(this, retval) {
      const ctx = ctxOf(this);
      emit({
        t: 'message_box',
        kind: 'event',
        api: ctx.api,
        text: ctx.text,
        caption: ctx.caption,
        mbox_type: ctx.type,
        ret: retval.toInt32()
      });
    }
  });
}

hookApi('OutputDebugStringW', {
  onEnter(args) {
    const p = args[0];
    let s: string | null = null;
    try {
      s = p.isNull() ? null : p.readUtf16String();
    } catch {
      // unreadable
    }
    if (s !== null) emit({ t: 'debug_string', kind: 'event', text: s });
  }
});

hookApi('ExitProcess', {
  onEnter(args) {
    emit({
      t: 'exit_process',
      kind: 'event',
      code: args[0].toInt32(),
      from: callerModule((this as { returnAddress?: NativePointer }).returnAddress ?? null)
    });
  }
});

announce('m0_locale', { fake: CFG.fake, crt: installedCrt });
