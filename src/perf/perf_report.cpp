// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The page is one HTML file: the style, the empty page and the script are fixed texts below, and to_html puts the numbers between
// them. The browser draws the heatmaps. summarise does the same calculation here, for programs.
#include "perf_report.hpp"

#include <algorithm>
#include <cstdio>

namespace cad::perf {
namespace {

constexpr const char *kStyle = R"html(<style>
:root{color-scheme:light;--surface:#fff;--ink:#191919;--ink2:#666;--line:#e4e4e4;--empty:#f4f4f4;
--h1:#cce3fd;--h2:#9dc8f7;--h3:#6aabf1;--h4:#338ced;--h5:#2370cd;--h6:#1757ac;--h7:#0e3d7e}
@media (prefers-color-scheme:dark){:root{color-scheme:dark;--surface:#191919;--ink:#efefef;--ink2:#9c9c9c;--line:#333;--empty:#222;
--h1:#0e3d7e;--h2:#1757ac;--h3:#2370cd;--h4:#338ced;--h5:#6aabf1;--h6:#9dc8f7;--h7:#cce3fd}}
*{box-sizing:border-box}
body{margin:0;background:var(--surface);color:var(--ink);font:14px/1.45 system-ui,"Segoe UI",sans-serif}
main{max-width:1160px;margin:0 auto;padding:28px 24px 48px}
h1{font-size:22px;margin:0 0 4px}h2{font-size:16px;margin:36px 0 2px}p{margin:0 0 12px;color:var(--ink2)}
.tiles{display:flex;flex-wrap:wrap;gap:36px;margin:20px 0 0}.tiles b{display:block;font-size:24px;font-weight:600}
.tiles span{color:var(--ink2)}
.scroll{overflow-x:auto}.grid{display:grid;gap:2px;align-items:center;min-width:640px}
.label{padding-right:12px;white-space:nowrap;text-align:right}.head{color:var(--ink2);font-size:12px;text-align:center;line-height:1.2;padding:0 2px 4px;align-self:end}
.value{padding-left:10px;text-align:right;font-variant-numeric:tabular-nums;white-space:nowrap}
.cell{height:22px;border-radius:2px;background:var(--empty)}.cell:hover,.cell:focus{outline:2px solid var(--ink);outline-offset:0}
.l1{background:var(--h1)}.l2{background:var(--h2)}.l3{background:var(--h3)}.l4{background:var(--h4)}.l5{background:var(--h5)}.l6{background:var(--h6)}.l7{background:var(--h7)}
.axis{display:flex;justify-content:space-between;color:var(--ink2);font-size:12px}
.legend{display:flex;align-items:center;gap:2px;color:var(--ink2);font-size:12px;margin:10px 0 0}.legend i{width:26px;height:10px;border-radius:2px}
.legend span:first-child{margin-right:6px}.legend span:last-child{margin-left:6px}
#tip{position:fixed;pointer-events:none;background:var(--ink);color:var(--surface);padding:6px 9px;border-radius:4px;font-size:13px;display:none;max-width:280px;z-index:9}
details{margin-top:32px}summary{cursor:pointer}table{border-collapse:collapse;margin-top:10px}
th,td{padding:4px 14px 4px 0;text-align:left;border-bottom:1px solid var(--line)}td+td,th+th{text-align:right;font-variant-numeric:tabular-nums}
</style>)html";

constexpr const char *kBody = R"html(<main><h1 id="title"></h1><p id="sub"></p><div class="tiles" id="tiles"></div>
<h2>Activity over time</h2><p>How busy each part of the program was in each time slice. Time spent inside a nested operation counts only once, for the inner one.</p>
<div class="scroll"><div class="grid" id="activity"></div></div><div class="legend" id="legend1"></div>
<h2>Cost per feature</h2><p id="featurenote"></p>
<div class="scroll"><div class="grid" id="features"></div></div><div class="legend" id="legend2"></div>
<details><summary>Show as a table</summary><div class="scroll"><table id="table"></table></div></details></main><div id="tip" role="status"></div>)html";

constexpr const char *kScript = R"html(<script>
"use strict";
const $=id=>document.getElementById(id),el=(tag,cls,text)=>{const e=document.createElement(tag);if(cls)e.className=cls;if(text!==undefined)e.textContent=text;return e};
const ms=v=>v>=1000?(v/1000).toFixed(2)+" s":v>=10?v.toFixed(0)+" ms":v>=0.1?v.toFixed(1)+" ms":v>0?(v*1000).toFixed(0)+" \u00b5s":"0";
// Event: [start, duration, feature, thread, subsystem, result], times in nanoseconds.
const ev=DATA.events.map(e=>({s:e[0]/1e6,e:(e[0]+e[1])/1e6,f:e[2],t:e[3],sub:e[4],r:e[5],kids:[]}));
const end=Math.max(1e-6,...ev.map(e=>e.e));
// Find nested operations on each thread, so that an outer operation keeps only its own time.
const stacks={};
[...ev].sort((a,b)=>a.s-b.s||b.e-a.e).forEach(e=>{const st=stacks[e.t]??=[];while(st.length&&st.at(-1).e<=e.s)st.pop();if(st.length&&e.e<=st.at(-1).e)st.at(-1).kids.push(e);st.push(e)});
const own=e=>{const out=[];let at=e.s;for(const k of e.kids){if(k.s>at)out.push([at,k.s]);at=Math.max(at,k.e)}if(e.e>at)out.push([at,e.e]);return out};
const bins=60,width=end/bins,act={},feat={},subTotal={};let total=0;
for(const e of ev)for(const[a,b]of own(e)){
 const d=b-a;total+=d;subTotal[e.sub]=(subTotal[e.sub]||0)+d;
 const f=feat[e.f]??={total:0,by:{},failed:0};f.total+=d;f.by[e.sub]=(f.by[e.sub]||0)+d;
 const row=act[e.sub]??=new Array(bins).fill(0);
 for(let i=Math.floor(a/width);i<bins&&i*width<b;i++)row[i]+=Math.max(0,Math.min(b,(i+1)*width)-Math.max(a,i*width))}
for(const e of ev)if(e.r===1)feat[e.f].failed++;
const subs=Object.keys(subTotal).map(Number).sort((a,b)=>subTotal[b]-subTotal[a]);
const level=x=>x<=0?0:Math.min(7,1+Math.floor(x*7*0.9999));
const tip=$("tip");
function cell(share,text){const c=el("div","cell l"+level(share));c.tabIndex=0;c.setAttribute("aria-label",text);
 const show=(x,y)=>{tip.textContent=text;tip.style.display="block";tip.style.left=Math.min(x+14,innerWidth-tip.offsetWidth-8)+"px";tip.style.top=Math.min(y+14,innerHeight-tip.offsetHeight-8)+"px"};
 c.onmousemove=ev=>show(ev.clientX,ev.clientY);c.onfocus=()=>{const r=c.getBoundingClientRect();show(r.left,r.bottom)};c.onmouseleave=c.onblur=()=>tip.style.display="none";return c}
function legend(node,low,high){node.append(el("span","",low));for(let i=1;i<=7;i++)node.append(el("i","l"+i));node.append(el("span","",high))}
const name=f=>f===0?"Not tied to a feature":DATA.features[f]??"Feature "+f;
$("title").textContent=DATA.title;$("sub").textContent=ev.length+" operations recorded over "+ms(end)+(DATA.lost?"; "+DATA.lost+" could not be recorded":"");
const tile=(v,l)=>{const d=el("div");d.append(el("b","",v),el("span","",l));$("tiles").append(d)};
const ranked=Object.entries(feat).map(([f,v])=>({f:+f,...v})).sort((a,b)=>b.total-a.total);
if(ev.length){
 tile(ms(total),"working time");tile(DATA.names[subs[0]],Math.round(100*subTotal[subs[0]]/total)+"% of working time, the most");
 const top=ranked.find(r=>r.f!==0);if(top)tile(name(top.f),ms(top.total)+", the most expensive feature");
 const g=$("activity");g.style.gridTemplateColumns="max-content repeat("+bins+",minmax(6px,1fr)) max-content";
 for(const s of subs){g.append(el("div","label",DATA.names[s]));act[s].forEach((v,i)=>g.append(cell(v/width,DATA.names[s]+", "+ms(i*width)+" to "+ms((i+1)*width)+": busy "+Math.round(100*v/width)+"%")));g.append(el("div","value",ms(subTotal[s])))}
 const axis=el("div","axis");axis.style.gridColumn="2 / span "+bins;[0,.25,.5,.75,1].forEach(p=>axis.append(el("span","",ms(end*p))));g.append(el("div"),axis,el("div"));
 legend($("legend1"),"idle","busy all the time (or more, with several threads)");
 const shown=ranked.slice(0,25),rest=ranked.slice(25);
 $("featurenote").textContent=rest.length?"The 25 most expensive of "+ranked.length+" features. The others add up to "+ms(rest.reduce((a,r)=>a+r.total,0))+".":"Most expensive first.";
 const h=$("features"),max=Math.max(...ranked.flatMap(r=>Object.values(r.by)));
 h.style.gridTemplateColumns="max-content repeat("+subs.length+",minmax(56px,1fr)) max-content";
 h.append(el("div"));subs.forEach(s=>h.append(el("div","head",DATA.names[s])));h.append(el("div","head","Total"));
 for(const r of shown){h.append(el("div","label",name(r.f)+(r.failed?" \u26a0 failed":"")));for(const s of subs)h.append(cell((r.by[s]||0)/max,name(r.f)+", "+DATA.names[s]+": "+ms(r.by[s]||0)));h.append(el("div","value",ms(r.total)))}
 legend($("legend2"),"0",ms(max));
 const t=$("table"),head=el("tr");["Feature",...subs.map(s=>DATA.names[s]),"Total"].forEach(x=>head.append(el("th","",x)));t.append(head);
 for(const r of ranked){const tr=el("tr");tr.append(el("td","",name(r.f)));subs.forEach(s=>tr.append(el("td","",ms(r.by[s]||0))));tr.append(el("td","",ms(r.total)));t.append(tr)}
}
</script>)html";

std::string json_text(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        // "<" is escaped too, so a file name can never end the script block.
        if (c == '"' || c == '\\' || c == '<' || static_cast<unsigned char>(c) < 0x20) {
            char code[8];
            std::snprintf(code, sizeof code, "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
            out += code;
        } else out += c;
    }
    return out + "\"";
}

} // namespace

std::string to_html(const std::vector<Event> &events, std::string_view title, const std::map<std::uint32_t, std::string> &feature_names) {
    std::string data = "<script>const DATA={title:" + json_text(title) +
                       ",lost:" + std::to_string(Recorder::instance().lost()) + ",names:[";
    for (const std::string_view name : kSubsystemNames) data += json_text(name) + ",";
    data += "],features:{";
    for (const auto &[id, name] : feature_names) data += std::to_string(id) + ":" + json_text(name) + ",";
    data += "},events:[";
    const std::uint64_t origin = events.empty() ? 0 : events.front().start_ns;
    for (const Event &e : events) {
        char line[128];
        // Exact nanoseconds: with rounded times, a nested operation can seem to end after the one around it.
        std::snprintf(line, sizeof line, "[%llu,%llu,%u,%u,%u,%u],", static_cast<unsigned long long>(e.start_ns - origin),
                      static_cast<unsigned long long>(e.duration_ns), unsigned{e.feature}, unsigned{e.thread},
                      static_cast<unsigned>(e.subsystem), static_cast<unsigned>(e.result));
        data += line;
    }
    data += "]};</script>";
    std::string page = "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\">"
                       "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Performance report</title>";
    return page + kStyle + "</head><body>" + kBody + data + kScript + "</body></html>\n";
}

int heat_level(double share) { return share <= 0 ? 0 : std::min(7, 1 + static_cast<int>(share * 7 * 0.9999)); }

// Goes through the events in the order of time and calls visit(event, the one around it or null).
template <class F> static std::vector<const Event *> nested(const std::vector<Event> &events, F &&visit) {
    std::vector<const Event *> order;
    for (const Event &e : events) order.push_back(&e);
    std::sort(order.begin(), order.end(), [](const Event *a, const Event *b) { return a->start_ns != b->start_ns ? a->start_ns < b->start_ns : a->duration_ns > b->duration_ns; });
    std::map<std::uint16_t, std::vector<const Event *>> open; // for every thread, the operations that are running
    for (const Event *e : order) {
        auto &stack = open[e->thread];
        while (!stack.empty() && stack.back()->start_ns + stack.back()->duration_ns <= e->start_ns) stack.pop_back();
        visit(*e, stack.empty() ? nullptr : stack.back());
        stack.push_back(e);
    }
    return order;
}

std::vector<std::vector<double>> activity(const std::vector<Event> &events, std::uint64_t from_ns, std::uint64_t slice_ns, std::size_t slices) {
    std::vector<std::vector<double>> out(kSubsystemNames.size(), std::vector<double>(slices));
    const std::uint64_t end = from_ns + slice_ns * slices;
    const auto add = [&](Subsystem row, const Event &e, double sign) {
        const std::uint64_t first = std::max(e.start_ns, from_ns), last = std::min(e.start_ns + e.duration_ns, end);
        for (std::uint64_t at = first; at < last;) {
            const std::size_t slice = (at - from_ns) / slice_ns;
            const std::uint64_t next = std::min(last, from_ns + (slice + 1) * slice_ns);
            out[static_cast<std::size_t>(row)][slice] += sign * static_cast<double>(next - at) / 1e6;
            at = next;
        }
    };
    nested(events, [&](const Event &e, const Event *around) {
        add(e.subsystem, e, 1);
        if (around) add(around->subsystem, e, -1);
    });
    return out;
}

Summary summarise(const std::vector<Event> &events, const std::map<std::uint32_t, std::string> &feature_names) {
    std::map<const Event *, double> own;
    const std::vector<const Event *> order = nested(events, [&](const Event &e, const Event *around) {
        if (around) own[around] -= static_cast<double>(e.duration_ns) / 1e6;
        own[&e] += static_cast<double>(e.duration_ns) / 1e6;
    });
    std::map<std::string, Cost> subsystems, features;
    Summary out;
    for (const Event *e : order) {
        const double ms = own[e];
        const auto known = feature_names.find(e->feature);
        const std::string feature = e->feature == 0 ? "not tied to a feature" : known == feature_names.end() ? "a removed feature" : known->second;
        out.total_ms += ms;
        for (Cost *c : {&subsystems[std::string(kSubsystemNames[static_cast<std::size_t>(e->subsystem)])], &features[feature]}) c->ms += ms, ++c->count;
    }
    const auto ranked = [](const std::map<std::string, Cost> &costs) {
        std::vector<Cost> list;
        for (const auto &[name, cost] : costs) list.push_back({name, cost.ms, cost.count});
        std::stable_sort(list.begin(), list.end(), [](const Cost &a, const Cost &b) { return a.ms > b.ms; });
        return list;
    };
    out.subsystems = ranked(subsystems), out.features = ranked(features);
    return out;
}

} // namespace cad::perf
