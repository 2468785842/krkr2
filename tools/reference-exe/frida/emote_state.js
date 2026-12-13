// r20_emote_state.js — 按 emote-schema.md 输出 kind=S 帧状态（参数表 + 节点几何）。
// 只读；每帧一次，来自 vol0 emoteplayer.dll 的顶点遍历入口 RVA 0x2ECD0。
// 字段：params=[[id,value]]，nodes=[{i,pos:[x,y,z],m:[m11,m12,m21,m22]}]。
var MOD = 'emoteplayer.dll';
var STRIDE = 0x8A0;
var RVA_ENTRY = 0x2ECD0;
var PARAM_VEC = 0x2E8;
var ENTRY_SIZE = 0x30;
var MAX_ENTRIES = 64;
var MAX_FRAMES = 240;

var st = { hooked: false, frames: 0, seq: 0, done: false };

function emit(o) { try { send(o); } catch (e) { } }
function safe(fn, def) { try { return fn(); } catch (e) { return def; } }
function f64(p) { return p.readDouble(); }

function tjsStr(p) {
  if (!p || p.isNull()) return null;
  var len = safe(function () { return p.add(52).readS32(); }, -1);
  if (len <= 0 || len > 128) return null;
  var longp = safe(function () { return p.add(4).readPointer(); }, null);
  var chars = (longp && !longp.isNull()) ? longp : p.add(8);
  var s = safe(function () { return chars.readUtf16String(len + 1); }, null);
  if (!s) return null;
  for (var i = 0; i < s.length; i++) {
    var c = s.charCodeAt(i);
    if (c < 0x20 || c === 0x7f) return null;
  }
  return s;
}

function sample(player) {
  var begin = safe(function () { return player.add(PARAM_VEC).readPointer(); }, null);
  var end = safe(function () { return player.add(PARAM_VEC + 4).readPointer(); }, null);
  if (!begin || !end || begin.isNull() || end.isNull()) return null;
  var bytes = end.sub(begin).toInt32();
  var count = bytes / ENTRY_SIZE;
  if (!(count >= 1 && count <= MAX_ENTRIES)) return null;

  var params = [];
  for (var i = 0; i < count; i++) {
    var e = begin.add(i * ENTRY_SIZE);
    var id = tjsStr(safe(function () { return e.readPointer(); }, null));
    var v = safe(function () { return f64(e.add(0x20)); }, null);
    if (id !== null && v !== null) params.push([id, v]);
  }

  var nb = safe(function () { return player.add(0x64).readPointer(); }, null);
  var nend = safe(function () { return player.add(0x68).readPointer(); }, null);
  if (!nb || !nend || nb.isNull() || nend.isNull()) return null;
  var n = (nend.sub(nb).toInt32() / STRIDE) | 0;
  if (n < 1 || n > 4096) return null;

  var nodes = [];
  for (var k = 0; k < n; k++) {
    var node = nb.add(k * STRIDE);
    var px = safe(function () { return f64(node.add(0x4D8)); }, null);
    var py = safe(function () { return f64(node.add(0x4E0)); }, null);
    var pz = safe(function () { return f64(node.add(0x4E8)); }, null);
    var m11 = safe(function () { return f64(node.add(0x68)); }, null);
    var m12 = safe(function () { return f64(node.add(0x70)); }, null);
    var m21 = safe(function () { return f64(node.add(0x78)); }, null);
    var m22 = safe(function () { return f64(node.add(0x80)); }, null);
    if (px === null || py === null || pz === null) continue;
    nodes.push({ i: k, pos: [px, py, pz], m: [m11, m12, m21, m22] });
  }
  return { params: params, nodes: nodes };
}

function onFrame(player) {
  if (st.done) return;
  st.frames += 1;
  st.calls = (st.calls || 0) + 1;
  if (st.calls <= 5 || (st.calls % 200) === 0) {
    var nb = safe(function () { return player.add(0x64).readPointer(); }, null);
    var ne = safe(function () { return player.add(0x68).readPointer(); }, null);
    emit({ t: 'emote_dbg', call: st.calls, frame: st.frames,
           player: player.toString(),
           nodeBytes: safe(function () { return ne.sub(nb).toInt32(); }, -1),
           pb: safe(function () { return player.add(PARAM_VEC).readPointer().toString(); }, null),
           pe: safe(function () { return player.add(PARAM_VEC + 4).readPointer().toString(); }, null) });
  }
  if (st.frames < 2) return;                       // 第 1 帧树还没建完
  var s = sample(player);
  if (!s || s.nodes.length < 2) return;
  st.seq += 1;
  emit({ t: 'emote', ev: { seq: st.seq, kind: 'S', frame: st.frames,
                           params: s.params, nodes: s.nodes } });
  if (st.frames >= MAX_FRAMES) st.done = true;
}

function install() {
  if (st.hooked) return;
  var m = null;
  try { m = Process.findModuleByName(MOD); } catch (e) { }
  if (!m) { setTimeout(install, 250); return; }
  try {
    Interceptor.attach(m.base.add(RVA_ENTRY), {
      onEnter: function (args) {
        try {
          var a0 = safe(function () { return args[0]; }, null);
          if (a0) onFrame(a0);
        } catch (e) { emit({ t: 'emote_err', e: String(e) }); }
      }
    });
  } catch (e) { emit({ t: 'emote_hookerr', e: String(e) }); return; }
  st.hooked = true;
  emit({ t: 'emote_hooked', base: m.base.toString() });
}
setTimeout(install, 300);
