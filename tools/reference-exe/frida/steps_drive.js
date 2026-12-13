// steps_drive.js — 通用 steps.json 执行器（原版 exe 侧）。
//
// 同一个 steps.json 既驱动本仓库引擎（tools/game-smoke/core/run_steps.py），
// 也驱动原版 exe（tools/reference-exe/frida/steps_run.py）。本文件只做原版侧执行：
// 捕获插件导出表取 TVPExecuteExpression，在消息泵线程上按步骤跑 TJS。
//
// 配置（run.py --cfg）：
//   steps: [{action,...}]  与 run_steps.py 同格式
//   fps:   60               step 的帧→毫秒换算（原版按墙钟推进，近似）
//
// 支持：step / eval / text / click / quit / screenshot(marker) / checkpoint(marker)
// 其它 action 显式报 unsupported，不静默跳过。
var exporter = null, fns = { exec: null, alloc: null };
var pumpTid = 0, pending = null, hooking = {};
var cfg = (typeof __CFG__ === 'object' && __CFG__) ? __CFG__ : {};
var allSteps = Array.isArray(cfg.steps) ? cfg.steps : [];
// 步骤级过滤，与 tools/game-smoke/core/run_steps.py 同一字段语义：
// `only` 为 "engine" 的步骤只在仓库引擎执行（例如只有本引擎需要的 E-mote 解密种子），
// "reference" 的只在原版执行；缺省两侧都跑。
var steps = allSteps.filter(function(s){
  var only = s ? s.only : null;
  if (only === null || only === undefined) return true;
  var targets = (typeof only === 'string') ? [only] : only;
  if (!(targets instanceof Array)) return true;
  return targets.indexOf('reference') >= 0 || targets.indexOf('both') >= 0;
});
var fps = (typeof cfg.fps === 'number' && cfg.fps > 0) ? cfg.fps : 60;

function emit(o){ try{ o.ts=Date.now(); send(o);}catch(e){} }
function safe(fn,d){ try{ return fn(); }catch(e){ return d; } }

// ---- 导出表捕获：hook LoadLibraryW 返回值上的 V2Link ----
function hookPlugin(h){
  if (!h || h.isNull() || exporter) return;
  var mod = safe(function(){ return Process.findModuleByAddress(h); }, null); if (!mod) return;
  var v2 = null;
  try { mod.enumerateExports().forEach(function(e){ if(e.name==='V2Link') v2=e.address; }); } catch(e){ return; }
  if (!v2) return;
  var k = v2.toString(); if (hooking[k]) return; hooking[k] = 1;
  Interceptor.attach(v2, { onEnter: function(a){
    if (exporter) return;
    exporter = a[0];
    fns.exec  = q('void ::TVPExecuteExpression(const ttstr &,tTJSVariant *)');
    fns.alloc = q('tTJSVariantString * ::TJSAllocVariantString(const tjs_char *)');
    emit({t:'exporter', exec:String(fns.exec), alloc:String(fns.alloc)});
  }});
}
function q(name){
  try {
    var vtbl = exporter.readPointer();
    var qfn = new NativeFunction(vtbl.add(Process.pointerSize).readPointer(),
      'bool', ['pointer','pointer','pointer','uint']);
    var nb = Memory.allocUtf8String(name);
    var names = Memory.alloc(Process.pointerSize); names.writePointer(nb);
    var out = Memory.alloc(Process.pointerSize); out.writePointer(NULL);
    var ok = qfn(exporter, names, out, 1);
    var fn = out.readPointer();
    return (ok && !fn.isNull()) ? fn : null;
  } catch(e){ emit({t:'qerr', name:name, e:String(e)}); return null; }
}
['kernelbase.dll','kernel32.dll'].forEach(function(m){
  try { Interceptor.attach(Process.getModuleByName(m).getExportByName('LoadLibraryW'),
        { onLeave: function(r){ hookPlugin(r); } }); } catch(e){}
});

// ---- 消息泵 ----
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
function onPump(fn){ pending = fn; wake(); }

// ---- TJS ----
function makeStr(text){
  var chars = Memory.alloc((text.length+1)*2); chars.writeUtf16String(text);
  var vs = new NativeFunction(fns.alloc,'pointer',['pointer'],'stdcall')(chars);
  var tt = Memory.alloc(Process.pointerSize); tt.writePointer(vs); return tt;
}
function evalExpr(expr){
  var out = { ok:false, vt:-1, value:null, error:null };
  try {
    var tt = makeStr(expr);
    var v = Memory.alloc(32); v.writeByteArray(new Uint8Array(32).buffer);
    new NativeFunction(fns.exec,'void',['pointer','pointer'],'stdcall')(tt,v);
    var vt = v.add(8).readS32(); out.vt = vt; out.ok = true;
    if (vt === 4) out.value = Number(v.readS64());
    else if (vt === 5) out.value = v.readDouble();
    else if (vt === 2) {
      var vs = v.readPointer();
      var longp = safe(function(){ return vs.add(4).readPointer(); }, null);
      out.value = (longp && !longp.isNull()) ? longp.readUtf16String() : vs.add(8).readUtf16String();
    }
  } catch(e){ out.error = String(e); }
  return out;
}

// ---- 步骤执行 ----
var idx = 0;
function nextStep(){
  if (!fns.exec) { setTimeout(nextStep, 300); return; }
  if (idx >= steps.length) { emit({t:'steps_done', count: idx}); return; }
  var s = steps[idx] || {};
  var action = String(s.action || '');
  var myIdx = idx++;

  if (action === 'step') {
    var frames = Number(s.frames || 0);
    onPump(function(){
      emit({t:'step_result', index:myIdx, action:'step', frames:frames, ok:true});
    });
    setTimeout(nextStep, Math.max(1, Math.round(frames * 1000 / fps)));
    return;
  }
  if (action === 'eval') {
    onPump(function(){
      var r = evalExpr(String(s.script || ''));
      emit({t:'step_result', index:myIdx, action:'eval', ok:r.ok, vt:r.vt, value:r.value, error:r.error});
    });
    setTimeout(nextStep, 250);
    return;
  }
  if (action === 'text') {
    onPump(function(){
      var r = evalExpr('world_object.player ? (world_object.player.cur + "" ) : "n/a"');
      emit({t:'step_result', index:myIdx, action:'text', ok:r.ok, value:r.value});
    });
    setTimeout(nextStep, 250);
    return;
  }
  if (action === 'click') {
    onPump(function(){
      var r = evalExpr('kag.conductor.trigger("click")');
      emit({t:'step_result', index:myIdx, action:'click', ok:r.ok, value:r.value});
    });
    setTimeout(nextStep, 250);
    return;
  }
  if (action === 'screenshot' || action === 'checkpoint') {
    emit({t:'step_result', index:myIdx, action:action, ok:true,
          name:String(s.name || ''), marker:true,
          note:'原版侧只记账；截图由 run.py --gdi --shot-* 采集'});
    setTimeout(nextStep, 20);
    return;
  }
  if (action === 'quit') {
    emit({t:'step_result', index:myIdx, action:'quit', ok:true});
    emit({t:'steps_done', count: idx});
    return;
  }
  emit({t:'step_result', index:myIdx, action:action, ok:false,
        error:'unsupported action'});
  setTimeout(nextStep, 20);
}
setTimeout(function(){ emit({t:'steps_begin', count: steps.length, total: allSteps.length, fps: fps}); nextStep(); }, 8000);
