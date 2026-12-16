// Flame graphs (perf/flame.h).
#include "perf/flame.h"
#include "perf/sort.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace iw::perf {

namespace flame_impl {

Str keep(Flame* f, Str s) {
  char* p = arena_array<char>(f->mem, s.len() + 1);
  if (s.len()) memcpy(p, s.ptr, s.len());
  p[s.len()] = 0;
  return Str(p, s.len());
}

u32 name_id(Flame* f, Str s) {
  if (const u32* id = f->ids.find(s)) return *id;
  Str k = keep(f, s);
  u32 id = f->names.len;
  f->names.push(k);
  f->ids.set(k, id);
  return id;
}

Str trim(Str s) {
  while (s.len() && (s.ptr[0] == ' ' || s.ptr[0] == '\t')) s = sub(s, 1);
  while (s.len() && (s.ptr[s.len() - 1] == ' ' || s.ptr[s.len() - 1] == '\t' || s.ptr[s.len() - 1] == '\r')) s = {s.ptr, s.len() - 1};
  return s;
}

f64 parse_num(Str s, bool* ok) {
  char z[64];
  if (!s.len() || s.len() >= sizeof z || (u8)s.ptr[0] <= ' ' || s.ptr[0] == '-') {
    *ok = false;
    return 0;
  }
  memcpy(z, s.ptr, s.len());
  z[s.len()] = 0;
  char* end = nullptr;
  f64 v = strtod(z, &end);
  *ok = end == z + s.len() && isfinite(v) && v >= 0;
  return *ok ? v : 0;
}

void json_str(String* o, Str s) {
  o->append('"');
  for (usize i = 0; i < s.len(); i++) {
    char c = s.ptr[i];
    if (c == '"' || c == '\\') {
      o->append('\\');
      o->append(c);
    } else if (c == '<') {
      o->append("\\u003c");  // no "</script>" inside the data block
    } else if ((u8)c < 0x20) {
      o->appendf("\\u%04x", (unsigned)(u8)c);
    } else {
      o->append(c);
    }
  }
  o->append('"');
}

// Children of node i sorted by name (the graph's left to right order).
void sorted_children(const Flame& f, u32 i, Array<u32>* out) {
  out->clear();
  for (u32 c = f.nodes[i].first_child; c; c = f.nodes[c].next) out->push(c);
  sort(out->data, out->len, [&](u32 a, u32 b) { return str_less(f.names[f.nodes[a].name], f.names[f.nodes[b].name]); });
}

void emit_nodes(const Flame& f, u32 i, u32 depth, String* o, bool* first) {
  const FlameNode& n = f.nodes[i];
  if (n.value <= 0 && n.base_value <= 0) return;
  if (!*first) o->append(',');
  *first = false;
  o->appendf("%u,%.6g,%.6g,%.6g,%.6g,%u", n.name, n.value, n.self, n.base_value, n.base_self, depth);
  if (n.value <= 0) return;  // only in the baseline: drawn nowhere (the tables list it)
  Array<u32> kids;
  sorted_children(f, i, &kids);
  for (u32 c : kids) emit_nodes(f, c, depth + 1, o, first);
}

void functions_walk(const Flame& f, u32 i, Array<u32>& active, Array<FlameEntry>& rows) {
  const FlameNode& n = f.nodes[i];
  FlameEntry& e = rows[n.name];
  e.self += n.self;
  e.base_self += n.base_self;
  if (!active[n.name]) {
    e.total += n.value;
    e.base_total += n.base_value;
  }
  active[n.name]++;
  for (u32 c = n.first_child; c; c = f.nodes[c].next) functions_walk(f, c, active, rows);
  active[n.name]--;
}

}  // namespace flame_impl


bool flame_add(Flame* f, Str folded, bool base) {
  using namespace flame_impl;
  if (f->nodes.empty()) {
    f->nodes.push({});
    f->nodes[0].name = name_id(f, "all");
  }
  if (base) f->diff = true;
  f->finished = false;
  bool ok = true;
  HashMap<u64, u32> child_of;  // (parent, name) -> node
  for (u32 i = 1; i < f->nodes.len; i++) child_of.set((u64)f->nodes[i].parent << 32 | f->nodes[i].name, i);
  for (usize at = 0; at < folded.len();) {
    isize nl = find(folded, '\n', at);
    Str line = trim(sub(folded, at, nl < 0 ? folded.len() - at : (usize)nl - at));
    at = nl < 0 ? folded.len() : (usize)nl + 1;
    if (!line.len()) continue;
    if (line.ptr[0] == '#') {
      Str kv = trim(sub(line, 1));
      isize sp = find(kv, ' ');
      if (sp > 0) {
        Str k = sub(kv, 0, (usize)sp), v = trim(sub(kv, (usize)sp + 1));
        if (k == "ns_per_iteration") {
          bool num_ok = false;
          f64 num = parse_num(v, &num_ok);
          if (num_ok) (base ? f->base_ns_per_iteration : f->ns_per_iteration) = num;
          else ok = false;
        }
      }
      String m;
      if (base) m.append("base: ");
      m.append(kv);
      f->meta.push(keep(f, m.str()));
      continue;
    }
    isize sp = -1;
    for (usize i = line.len(); i-- > 0;)
      if (line.ptr[i] == ' ') {
        sp = (isize)i;
        break;
      }
    bool num_ok = false;
    f64 count = sp > 0 ? parse_num(sub(line, (usize)sp + 1), &num_ok) : 0;
    if (!num_ok || !isfinite(count) || count < 0) {
      ok = false;
      continue;
    }
    Str stack = sub(line, 0, (usize)sp);
    u32 node = 0;
    FlameNode* root = &f->nodes[0];
    (base ? root->base_value : root->value) += count;
    for (usize s = 0; s <= stack.len();) {
      isize semi = find(stack, ';', s);
      usize e = semi < 0 ? stack.len() : (usize)semi;
      Str frame = sub(stack, s, e - s);
      s = e + 1;
      if (!frame.len()) continue;
      u32 nm = name_id(f, frame);
      u64 key = (u64)node << 32 | nm;
      u32* c = child_of.find(key);
      u32 child;
      if (c) {
        child = *c;
      } else {
        child = f->nodes.len;
        FlameNode nn;
        nn.name = nm;
        nn.parent = node;
        nn.next = f->nodes[node].first_child;
        f->nodes.push(nn);
        f->nodes[node].first_child = child;
        child_of.set(key, child);
      }
      node = child;
      (base ? f->nodes[node].base_value : f->nodes[node].value) += count;
    }
    (base ? f->nodes[node].base_self : f->nodes[node].self) += count;
    (base ? f->base_samples : f->samples) += count;
  }
  return ok;
}

void flame_finish(Flame* f) {
  using namespace flame_impl;
  if (f->finished) return;
  f->finished = true;
  if (f->nodes.empty()) {
    f->nodes.push({});
    f->nodes[0].name = name_id(f, "all");
  }
  f64 k = 1, kb = 1;
  bool per_iter = f->ns_per_iteration > 0 && f->samples > 0 &&
                  (!f->diff || (f->base_ns_per_iteration > 0 && f->base_samples > 0));
  if (per_iter) {
    f->unit = "ms/iter";
    k = f->ns_per_iteration * 1e-6 / f->samples;
    kb = f->diff ? f->base_ns_per_iteration * 1e-6 / f->base_samples : 1;
  } else if (f->diff) {
    f->unit = "%";
    k = f->samples > 0 ? 100.0 / f->samples : 0;
    kb = f->base_samples > 0 ? 100.0 / f->base_samples : 0;
  }
  for (FlameNode& n : f->nodes) {
    n.value *= k;
    n.self *= k;
    n.base_value *= kb;
    n.base_self *= kb;
  }
}

void flame_functions(Flame& f, Array<FlameEntry>* out) {
  using namespace flame_impl;
  flame_finish(&f);
  Array<FlameEntry> rows;
  rows.resize(f.names.len);
  for (u32 i = 0; i < f.names.len; i++) rows[i].name = f.names[i];
  Array<u32> active;
  active.resize(f.names.len);
  for (u32& a : active) a = 0;
  functions_walk(f, 0, active, rows);
  out->clear();
  for (u32 i = 0; i < rows.len; i++)
    if (i != f.nodes[0].name && (rows[i].self > 0 || rows[i].base_self > 0 || rows[i].total > 0)) out->push(rows[i]);
  if (f.diff)
    sort(out->data, out->len, [](const FlameEntry& a, const FlameEntry& b) { return a.self - a.base_self > b.self - b.base_self; });
  else
    sort(out->data, out->len, [](const FlameEntry& a, const FlameEntry& b) { return a.self > b.self; });
}

void flame_top(String* out, Flame& f, u32 top) {
  using namespace flame_impl;
  Array<FlameEntry> fns;
  flame_functions(f, &fns);
  f64 all = f.nodes[0].value, base_all = f.nodes[0].base_value;
  if (!f.diff) {
    out->appendf("  %7s %12s %7s  function (%.*s)\n", "self%", "self", "total%", (int)f.unit.len(), f.unit.ptr);
    for (u32 i = 0; i < fns.len && i < top; i++) {
      const FlameEntry& e = fns[i];
      f64 sp = all > 0 ? 100 * e.self / all : 0.0, tp = all > 0 ? 100 * e.total / all : 0.0;
      if (f.unit == "samples") out->appendf("  %6.2f%% %12.0f %6.2f%%  %.*s\n", sp, e.self, tp, (int)e.name.len(), e.name.ptr);
      else out->appendf("  %6.2f%% %12.4f %6.2f%%  %.*s\n", sp, e.self, tp, (int)e.name.len(), e.name.ptr);
    }
    return;
  }
  out->appendf("  total: base %.4f -> new %.4f %.*s (%+.1f%%)\n", base_all, all, (int)f.unit.len(), f.unit.ptr,
               base_all > 0 ? 100 * (all - base_all) / base_all : 0.0);
  auto row = [&](const FlameEntry& e) {
    f64 d = e.self - e.base_self;
    out->appendf("  %+10.4f self (%.4f -> %.4f), total %.4f -> %.4f  %.*s\n", d, e.base_self, e.self, e.base_total, e.total,
                 (int)e.name.len(), e.name.ptr);
  };
  out->append("  more time (self, largest first):\n");
  for (u32 i = 0; i < fns.len && i < top && fns[i].self - fns[i].base_self > 0; i++) row(fns[i]);
  out->append("  less time:\n");
  for (u32 i = 0, k = fns.len; k-- > 0 && i < top && fns[k].self - fns[k].base_self < 0; i++) row(fns[k]);
}

void flame_html(String* out, Flame& f, Str title) {
  using namespace flame_impl;
  flame_finish(&f);
  String data;
  data.append("{\"title\":");
  json_str(&data, title);
  data.appendf(",\"diff\":%s,\"unit\":", f.diff ? "true" : "false");
  json_str(&data, f.unit);
  data.append(",\"meta\":[");
  for (u32 i = 0; i < f.meta.len; i++) {
    if (i) data.append(',');
    json_str(&data, f.meta[i]);
  }
  data.append("],\"names\":[");
  for (u32 i = 0; i < f.names.len; i++) {
    if (i) data.append(',');
    json_str(&data, f.names[i]);
  }
  data.append("],\"nodes\":[");
  bool first = true;
  emit_nodes(f, 0, 0, &data, &first);
  data.append("],\"top\":[");
  Array<FlameEntry> fns;
  flame_functions(f, &fns);
  u32 shown = 0;
  auto add_row = [&](const FlameEntry& e) {
    if (shown++) data.append(',');
    data.append('[');
    json_str(&data, e.name);
    data.appendf(",%.6g,%.6g,%.6g,%.6g]", e.self, e.total, e.base_self, e.base_total);
  };
  for (u32 i = 0; i < fns.len && i < 60; i++) add_row(fns[i]);
  if (f.diff)  // the largest decreases too
    for (u32 i = 0, k = fns.len; k-- > 60 && i < 40; i++) add_row(fns[k]);
  data.append("]}");

  static const char kHead[] = R"html(<!doctype html>
<html><head><meta charset="utf-8"><title>flame graph</title>
<style>
body{margin:0;font:12px system-ui,-apple-system,"Segoe UI",sans-serif;color:#1c1c1c;background:#fff}
header{position:sticky;top:0;z-index:2;background:#fafafa;padding:8px 12px;border-bottom:1px solid #ddd;display:flex;gap:10px;align-items:center;flex-wrap:wrap}
h1{font-size:14px;margin:0;font-weight:600}
#meta{color:#666;font:11px ui-monospace,Consolas,monospace}
#search{width:260px;padding:3px 6px;font:inherit}
#matched{color:#a0a;font-weight:600}
button{font:inherit;padding:2px 8px;cursor:pointer}
canvas{display:block;width:100%;cursor:pointer}
#tip{position:fixed;z-index:3;pointer-events:none;background:#fffff4;border:1px solid #999;padding:5px 7px;display:none;max-width:760px;white-space:pre-wrap;word-break:break-all;font:12px ui-monospace,Consolas,monospace;box-shadow:0 2px 8px rgba(0,0,0,.2)}
h2{font-size:13px;margin:14px 12px 4px}
table{border-collapse:collapse;margin:0 12px 16px;font:12px ui-monospace,Consolas,monospace}
td,th{padding:1px 10px;text-align:right;white-space:nowrap}td:last-child,th:last-child{text-align:left}
th{border-bottom:1px solid #ccc;font-weight:600}tbody tr:hover{background:#f0f0ff;cursor:pointer}
.legend{font:11px ui-monospace,Consolas,monospace;color:#555}
</style></head><body>
<header><h1 id="title"></h1><input id="search" placeholder="search: regex, Enter (/ to focus, Esc clears)"><span id="matched"></span>
<button id="reset">reset zoom</button><button id="flip">flip</button><span class="legend" id="legend"></span></header>
<div id="meta"></div>
<canvas id="c"></canvas><div id="tip"></div><div id="tables"></div>
<script type="application/json" id="data">)html";
  static const char kTail[] = R"html(</script>
<script>
(function(){
"use strict";
const D=JSON.parse(document.getElementById("data").textContent);
const names=D.names,R=D.nodes,n=R.length/6,FH=17;
const nm=new Int32Array(n),val=new Float64Array(n),slf=new Float64Array(n),bval=new Float64Array(n),bslf=new Float64Array(n),
  dep=new Int32Array(n),par=new Int32Array(n),x=new Float64Array(n),end=new Int32Array(n),cur=new Float64Array(n);
let maxDepth=0;const st=[];
for(let i=0;i<n;i++){nm[i]=R[i*6];val[i]=R[i*6+1];slf[i]=R[i*6+2];bval[i]=R[i*6+3];bslf[i]=R[i*6+4];dep[i]=R[i*6+5];
  while(st.length&&dep[st[st.length-1]]>=dep[i])end[st.pop()]=i;
  const p=st.length?st[st.length-1]:-1;par[i]=p;
  if(p>=0){x[i]=x[p]+cur[p];cur[p]+=val[i];}
  if(dep[i]>maxDepth)maxDepth=dep[i];st.push(i);}
while(st.length)end[st.pop()]=n;
const unit=D.unit,diff=D.diff,all=n?val[0]:0,ball=n?bval[0]:0;
function fmt(v){if(unit==="samples")return Math.round(v)+" samples";if(unit==="%")return v.toFixed(3)+"%";
  return(v>=1?v.toFixed(3):v>=0.01?v.toFixed(4):v.toPrecision(3))+" ms/iter";}
function pct(v,t){return t>0?(100*v/t).toFixed(2)+"%":"-";}
document.title=D.title;document.getElementById("title").textContent=D.title;
document.getElementById("meta").textContent=D.meta.join("  |  ");
document.getElementById("legend").textContent=diff?"red: more time than the baseline, blue: less (color: change of the frame's total)":"click: zoom, color: module";
function hash(s){let h=2166136261;for(let i=0;i<s.length;i++){h^=s.charCodeAt(i);h=Math.imul(h,16777619);}return h>>>0;}
const hues={ui:22,text:48,gpu:205,model:275,format:300,platform:180,gfx:330,codec:90,perf:150,base:0,bench:120,test:110};
const colors=new Array(n);
function nameColor(s){
  if(s.charAt(0)==="[")return"hsl(0,0%,78%)";
  const h=hash(s),parts=s.split("::");let key=parts.length>2&&parts[0]==="iw"?parts[1]:parts.length>1&&parts[0]==="iw"?"base":"";
  let hue=key in hues?hues[key]:(h%50);if(!(key in hues)&&parts[0]==="iw")hue=10;
  return"hsl("+hue+","+(55+h%25)+"%,"+(58+(h>>>8)%18)+"%)";}
function diffColor(i){const v=val[i],b=bval[i],m=Math.max(v,b);if(m<=0)return"hsl(0,0%,90%)";
  const r=(v-b)/m;const t=Math.min(1,Math.abs(r)*2);if(Math.abs(r)<0.02)return"rgb(238,238,238)";
  const c=Math.round(235-185*t);return r>0?"rgb(255,"+c+","+c+")":"rgb("+c+","+c+",255)";}
for(let i=0;i<n;i++)colors[i]=diff?diffColor(i):nameColor(names[nm[i]]);
const cv=document.getElementById("c"),ctx=cv.getContext("2d"),tip=document.getElementById("tip");
let focus=0,flip=false,match=null,W=0,H=0,charW=7;
function isAnc(a,b){for(let p=b;p>=0;p=par[p])if(p===a)return true;return false;}
function geom(i){if(i<focus&&isAnc(i,focus))return[0,W];if(i<focus||i>=end[focus])return null;
  const s=W/(val[focus]||1);return[(x[i]-x[focus])*s,val[i]*s];}
function rowY(d){return flip?H-(d+1)*FH:d*FH;}
function draw(){const dpr=window.devicePixelRatio||1;W=cv.clientWidth;H=(maxDepth+1)*FH;
  cv.width=Math.round(W*dpr);cv.height=Math.round(H*dpr);cv.style.height=H+"px";ctx.setTransform(dpr,0,0,dpr,0,0);
  ctx.clearRect(0,0,W,H);ctx.font="11px ui-monospace,Consolas,monospace";ctx.textBaseline="middle";charW=ctx.measureText("M").width||7;
  for(let p=focus;p>=0;p=par[p])box(p,0,W);
  const s=W/(val[focus]||1);
  for(let i=focus+1;i<end[focus];i++){const w=val[i]*s;if(w<0.4){i=end[i]-1;continue;}box(i,(x[i]-x[focus])*s,w);}}
function box(i,px,w){const y=rowY(dep[i]);ctx.fillStyle=match&&match[i]?"rgb(225,40,225)":colors[i];
  ctx.fillRect(px,y,Math.max(w-0.6,0.4),FH-1);
  if(w>4*charW){const s=names[nm[i]],k=Math.floor((w-6)/charW);ctx.fillStyle=i<focus?"#555":"#111";
    ctx.fillText(s.length<=k?s:".."+s.slice(s.length-(k-2)),px+3,y+FH/2);}}
function hit(ev){const r=cv.getBoundingClientRect(),mx=ev.clientX-r.left,my=ev.clientY-r.top;
  let d=Math.floor(my/FH);if(flip)d=maxDepth-d;if(d<0)return-1;
  for(let p=focus;p>=0;p=par[p])if(dep[p]===d)return p;
  const s=W/(val[focus]||1);
  for(let i=focus+1;i<end[focus];i++){const w=val[i]*s;if(w<0.4){i=end[i]-1;continue;}
    const px=(x[i]-x[focus])*s;if(mx<px){i=end[i]-1;continue;}if(mx>=px+w){i=end[i]-1;continue;}if(dep[i]===d)return i;}
  return-1;}
cv.addEventListener("mousemove",function(ev){const i=hit(ev);if(i<0){tip.style.display="none";return;}
  let t=names[nm[i]]+"\n"+fmt(val[i])+"  ("+pct(val[i],all)+" of all, "+pct(val[i],val[focus])+" of zoom)\nself "+fmt(slf[i])+" ("+pct(slf[i],all)+")";
  if(diff){const d=val[i]-bval[i];t+="\nbaseline "+fmt(bval[i])+", change "+(d>=0?"+":"")+fmt(d)+(bval[i]>0?" ("+(d>=0?"+":"")+(100*d/bval[i]).toFixed(1)+"%)":"")+
    "\nself baseline "+fmt(bslf[i])+", change "+(slf[i]-bslf[i]>=0?"+":"")+fmt(slf[i]-bslf[i]);}
  tip.textContent=t;tip.style.display="block";
  const tx=Math.min(ev.clientX+14,window.innerWidth-tip.offsetWidth-8),ty=ev.clientY+16+tip.offsetHeight>window.innerHeight?ev.clientY-tip.offsetHeight-8:ev.clientY+16;
  tip.style.left=Math.max(4,tx)+"px";tip.style.top=ty+"px";});
cv.addEventListener("mouseleave",function(){tip.style.display="none";});
cv.addEventListener("click",function(ev){const i=hit(ev);if(i<0)return;focus=i===focus&&par[i]>=0?par[i]:i;draw();});
document.getElementById("reset").onclick=function(){focus=0;draw();};
document.getElementById("flip").onclick=function(){flip=!flip;draw();};
const search=document.getElementById("search"),matched=document.getElementById("matched");
function doSearch(){const q=search.value;if(!q){match=null;matched.textContent="";draw();return;}
  let re=null;try{re=new RegExp(q,"i");}catch(e){re=null;}const ql=q.toLowerCase();
  match=new Uint8Array(n);for(let i=0;i<n;i++){const s=names[nm[i]];match[i]=re?re.test(s):s.toLowerCase().indexOf(ql)>=0;}
  let tot=0;for(let i=0;i<n;i++){if(match[i]){tot+=val[i];i=end[i]-1;}}
  matched.textContent="matched "+pct(tot,all)+" ("+fmt(tot)+")";draw();}
search.addEventListener("keydown",function(ev){if(ev.key==="Enter")doSearch();if(ev.key==="Escape"){search.value="";doSearch();}});
search.addEventListener("input",function(){if(search.value==="")doSearch();});
document.addEventListener("keydown",function(ev){if(ev.target===search)return;
  if(ev.key==="/"||(ev.key==="f"&&(ev.ctrlKey||ev.metaKey))){ev.preventDefault();search.focus();}
  if(ev.key==="Escape"){focus=0;search.value="";doSearch();}});
function esc(s){return s.replace(/[.*+?^${}()|[\]\\]/g,"\\$&");}
function table(title,rows){if(!rows.length)return;const h=document.createElement("h2");h.textContent=title;
  const t=document.createElement("table");const head=diff?["self","base self","change","total","base total",""]:["self","self %","total","total %",""];
  t.innerHTML="<thead><tr>"+head.map(function(c){return"<th>"+c+"</th>";}).join("")+"<th>function</th></tr></thead>";
  const b=document.createElement("tbody");
  rows.forEach(function(r){const tr=document.createElement("tr");
    const cells=diff?[fmt(r[1]),fmt(r[3]),(r[1]-r[3]>=0?"+":"")+fmt(r[1]-r[3]),fmt(r[2]),fmt(r[4]),""]:[fmt(r[1]),pct(r[1],all),fmt(r[2]),pct(r[2],all),""];
    cells.push(r[0]);cells.forEach(function(c,k){const td=document.createElement("td");td.textContent=c;tr.appendChild(td);});
    tr.onclick=function(){search.value="^"+esc(r[0])+"$";doSearch();window.scrollTo(0,0);};b.appendChild(tr);});
  t.appendChild(b);const host=document.getElementById("tables");host.appendChild(h);host.appendChild(t);}
if(diff){table("More time than the baseline (self)",D.top.filter(function(r){return r[1]-r[3]>0;}).slice(0,40));
  table("Less time than the baseline (self)",D.top.filter(function(r){return r[1]-r[3]<0;}).sort(function(a,b){return(a[1]-a[3])-(b[1]-b[3]);}).slice(0,40));}
else table("Self time by function (click: highlight)",D.top.slice(0,60));
window.addEventListener("resize",draw);draw();
})();
</script></body></html>
)html";
  out->append(Str(kHead, sizeof kHead - 1));
  out->append(data.str());
  out->append(Str(kTail, sizeof kTail - 1));
}

}  // namespace iw::perf
