// r21_emote_drive.js — 自驱动 + 记录。
// 1) 捕获插件导出表，取 TVPExecuteExpression / TJSAllocVariantString
// 2) 在消息泵线程上按阶段执行 TJS：设解密种子 -> kag.process -> 反复 trigger("click")
// 3) hook emoteplayer.dll RVA 0x2ECD0，按 emote-schema.md 输出 kind=S
var MOD = 'emoteplayer.dll';
var STRIDE = 0x8A0, RVA_ENTRY = 0x2ECD0, PARAM_VEC = 0x2E8, ENTRY_SIZE = 0x30;
var MAX_ENTRIES = 64, MAX_FRAMES = 400;

var st = { frames: 0, seq: 0, hooked: false, clicks: 0, stage: 0 };
function emit(o){ try{ o.ts=Date.now(); send(o);}catch(e){} }
function safe(fn,d){ try{ return fn(); }catch(e){ return d; } }
function f64(p){ return p.readDouble(); }

// ---------- 导出表捕获 ----------
var exporter = null, fns = { exec: null, alloc: null };
var hookedLoaders = {};
function hookPluginEntry(h){
  if (!h || h.isNull() || exporter) return;
  var mod = Process.findModuleByAddress(h); if (!mod) return;
  var v2 = null;
  try { mod.enumerateExports().forEach(function(e){ if(e.name==='V2Link') v2=e.address; }); } catch(e){ return; }
  if (!v2) return;
  var k = v2.toString(); if (hookedLoaders[k]) return; hookedLoaders[k]=1;
  Interceptor.attach(v2, { onEnter: function(a){
    if (exporter) return;
    exporter = a[0];
    emit({t:'exporter', ptr: exporter.toString()});
    fns.exec  = q('void ::TVPExecuteExpression(const ttstr &,tTJSVariant *)');
    fns.alloc = q('tTJSVariantString * ::TJSAllocVariantString(const tjs_char *)');
    emit({t:'exporter_fns', exec:String(fns.exec), alloc:String(fns.alloc)});
  }});
}
function q(name){
  try {
    var vtbl = exporter.readPointer();
    var qfn = new NativeFunction(vtbl.add(Process.pointerSize).readPointer(),
      'bool', ['pointer','pointer','pointer','uint']);
    var nameBuf = Memory.allocUtf8String(name);
    var names = Memory.alloc(Process.pointerSize); names.writePointer(nameBuf);
    var out = Memory.alloc(Process.pointerSize); out.writePointer(NULL);
    var ok = qfn(exporter, names, out, 1);
    var fn = out.readPointer();
    return (ok && !fn.isNull()) ? fn : null;
  } catch(e) { emit({t:'qerr', name:name, e:String(e)}); return null; }
}
['kernelbase.dll','kernel32.dll'].forEach(function(m){
  try {
    var a = Process.getModuleByName(m).getExportByName('LoadLibraryW');
    Interceptor.attach(a, { onLeave: function(r){ hookPluginEntry(r); } });
  } catch(e){}
});

// ---------- TJS 调用（仅消息泵线程） ----------
function makeStr(text){
  var chars = Memory.alloc((text.length+1)*2); chars.writeUtf16String(text);
  var vs = new NativeFunction(fns.alloc,'pointer',['pointer'],'stdcall')(chars);
  var tt = Memory.alloc(Process.pointerSize); tt.writePointer(vs); return tt;
}
function evalOne(expr){
  try {
    var tt = makeStr(expr);
    var v = Memory.alloc(32); v.writeByteArray(new Uint8Array(32).buffer);
    new NativeFunction(fns.exec,'void',['pointer','pointer'],'stdcall')(tt,v);
    emit({t:'tjs', expr:expr, vt:v.add(8).readS32()});
  } catch(e){ emit({t:'tjs_err', expr:expr, e:String(e)}); }
}

var pumpTid = 0, pending = null;
['GetMessageW','PeekMessageW'].forEach(function(n){
  try {
    Interceptor.attach(Process.getModuleByName('user32.dll').getExportByName(n), {
      onEnter: function(){
        pumpTid = Process.getCurrentThreadId();
        if (pending) { var p = pending; pending = null; p(); }
      }
    });
  } catch(e){}
});
function wake(){
  if (!pumpTid) return;
  try {
    new NativeFunction(Process.getModuleByName('user32.dll').getExportByName('PostThreadMessageW'),
      'int',['uint','uint','uint','uint'],'stdcall')(pumpTid,0,0,0);
  } catch(e){}
}
function runOnPump(fn){ pending = fn; wake(); }

// 阶段：0 等启动，1 设种子，2 kag.process，3+ 逐次点击
setTimeout(function(){
  runOnPump(function(){ evalOne('typeof Motion;'); });
}, 15000);
setTimeout(function(){
  runOnPump(function(){ evalOne('kag.process("start.ks","*start");'); });
}, 18000);
for (var i = 0; i < 160; i++) {
  (function(idx){
    setTimeout(function(){
      runOnPump(function(){
        st.clicks = idx + 1;
        evalOne('kag.conductor.trigger("click");');
      });
    }, 20000 + idx * 400);
  })(i);
}

// ---------- emote 记录 ----------
function readable(p, len){
  if (!p || p.isNull()) return false;
  try { return Process.findRangeByAddress(p) !== null; } catch(e){ return false; }
}
function safeReadPtr(base, off){
  try {
    if (!readable(base, 8)) return null;
    var q2 = base.add(off).readPointer();
    return readable(q2, 8) ? q2 : null;
  } catch(e){ return null; }
}
function safeF64(base, off){
  try { if (!readable(base.add(off), 8)) return null; return base.add(off).readDouble(); }
  catch(e){ return null; }
}
function tjsStr(p){
  if (!p || p.isNull()) return null;
  var len = safe(function(){ return p.add(52).readS32(); }, -1);
  if (len <= 0 || len > 128) return null;
  var longp = safe(function(){ return p.add(4).readPointer(); }, null);
  var chars = (longp && !longp.isNull()) ? longp : p.add(8);
  var s = safe(function(){ return chars.readUtf16String(len+1); }, null);
  return s;
}
function sample(player){
  var begin = safeReadPtr(player, PARAM_VEC);
  var end   = safeReadPtr(player, PARAM_VEC+4);
  if (!begin || !end) return null;
  var bytes = end.sub(begin).toInt32(), count = bytes / ENTRY_SIZE;
  if (!(count >= 1 && count <= MAX_ENTRIES)) return null;
  var params = [];
  for (var i=0;i<count;i++){
    var e = begin.add(i*ENTRY_SIZE);
    var id = tjsStr(safe(function(){ return e.readPointer(); }, null));
    var v = safeF64(e, 0x20);
    if (id !== null && v !== null) params.push([id, v]);
  }
  var nb = safeReadPtr(player, 0x64);
  var ne = safeReadPtr(player, 0x68);
  if (!nb || !ne) return null;
  var n = (ne.sub(nb).toInt32()/STRIDE)|0;
  if (n < 1 || n > 4096) return null;
  var nodes = [];
  for (var k=0;k<n;k++){
    var node = nb.add(k*STRIDE);
    var px = safeF64(node, 0x4D8);
    var py = safeF64(node, 0x4E0);
    var pz = safeF64(node, 0x4E8);
    if (px===null||py===null) continue;
    nodes.push({ i:k, pos:[px,py,pz===null?0:pz], m:[
      safe(function(){ return f64(node.add(0x68)); }, null),
      safe(function(){ return f64(node.add(0x70)); }, null),
      safe(function(){ return f64(node.add(0x78)); }, null),
      safe(function(){ return f64(node.add(0x80)); }, null)]});
  }
  return {params:params, nodes:nodes};
}
var hooked = false;
function installEmote(){
  if (hooked) return;
  var m = safe(function(){ return Process.findModuleByName(MOD); }, null);
  if (!m) { setTimeout(installEmote, 500); return; }
  Interceptor.attach(m.base.add(RVA_ENTRY), { onEnter: function(args){
    try {
      var a0 = args[0]; if (!a0) return;
      st.frames++;
      if (st.frames < 2) return;
      var s = sample(a0); if (!s || s.nodes.length < 2) return;
      st.seq++;
      emit({ t:'emote', ev:{ seq:st.seq, kind:'S', frame:st.frames, clicks:st.clicks,
                             params:s.params, nodes:s.nodes }});
    } catch(e){ emit({t:'emote_err', e:String(e)}); }
  }});
  hooked = true; emit({t:'emote_hooked', base:m.base.toString()});
}
setTimeout(installEmote, 500);
