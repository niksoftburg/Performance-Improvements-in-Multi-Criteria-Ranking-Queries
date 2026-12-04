#!/usr/bin/env python3
"""Build an offline Turkish report from the benchmark CSV files."""

import argparse
import csv
import html
import json
import math
import statistics
from collections import defaultdict
from pathlib import Path


def read_csv(path):
    with path.open(newline="", encoding="utf-8") as source:
        return list(csv.DictReader(source))


def number(value, field):
    result = float(value)
    if not math.isfinite(result):
        raise ValueError(f"{field}: expected a finite number, got {value!r}")
    return result


def truth(value):
    return str(value).strip().lower() in {"1", "true", "yes", "ok", "passed"}


def aggregate(rows):
    groups = defaultdict(list)
    for row in rows:
        key = (row["distribution"], int(row["n"]), row["query"], row["method"])
        groups[key].append(row)
    result = []
    for (distribution, n, query, method), samples in sorted(groups.items()):
        item = {"distribution": distribution, "n": n, "query": query,
                "method": method, "samples": len(samples),
                "verified": all(truth(row["verified"]) for row in samples)}
        for field in ("ms", "page_reads", "page_writes", "cache_hits",
                      "cache_misses", "result_count"):
            item[field] = statistics.median(number(row[field], field) for row in samples)
        result.append(item)
    return result


def make_report(run_dir):
    rows = read_csv(run_dir / "results.csv")
    if not rows:
        raise ValueError("results.csv contains no measurements")
    with (run_dir / "metadata.json").open(encoding="utf-8") as source:
        metadata = json.load(source)
    methods = {
        "sql_scan", "sql_index", "bdb_sort", "bdb_heap", "bdb_score_index",
        "sql_not_exists", "sql_not_exists_index", "bdb_bnl", "bdb_dc",
        "bdb_mway", "bdb_btree", "bdb_rtree_bbs",
    }
    expected = {
        (distribution, int(n), method, repeat)
        for distribution in metadata["distributions"] for n in metadata["sizes"]
        for method in methods for repeat in range(1, int(metadata["repeats"]) + 1)
    }
    actual = {(row["distribution"], int(row["n"]), row["method"], int(row["repeat"]))
              for row in rows}
    if actual != expected or len(rows) != len(expected):
        raise ValueError("Incomplete benchmark: finish all methods and repetitions before reporting")
    builds = []
    for row in read_csv(run_dir / "build.csv"):
        builds.append({"distribution": row["distribution"], "n": int(row["n"]),
                       "component": row["component"], "ms": number(row["ms"], "ms"),
                       "bytes": number(row["bytes"], "bytes")})
    points = []
    for row in read_csv(run_dir / "points.csv"):
        points.append({"distribution": row["distribution"], "n": int(row["n"]),
                       "id": int(row["id"]), "x": number(row["x"], "x"),
                       "y": number(row["y"], "y"), "topk": truth(row["topk"]),
                       "skyline": truth(row["skyline"])})
    data = {"results": aggregate(rows), "builds": builds, "points": points,
            "metadata": metadata, "raw_count": len(rows),
            "verified_count": sum(truth(row["verified"]) for row in rows)}
    payload = json.dumps(data, ensure_ascii=False, allow_nan=False)
    payload = payload.replace("<", "\\u003c").replace(">", "\\u003e").replace("&", "\\u0026")
    report = TEMPLATE.replace("__DATA__", payload).replace("__RUN__", html.escape(run_dir.name))
    destination = run_dir / "report.html"
    destination.write_text(report, encoding="utf-8")
    return destination


TEMPLATE = r'''<!doctype html>
<html lang="tr">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>TOP-K ve Skyline deney sonuçları</title>
<style>
*{box-sizing:border-box}
body{max-width:1200px;margin:24px auto;padding:0 20px;color:#222;background:white;font:14px/1.5 Arial,sans-serif}
h1{font-size:23px;line-height:1.4;margin:0 0 12px}h2{font-size:18px;margin:20px 0 10px}p{margin:8px 0}
select,input{font:inherit}select{padding:3px}label{white-space:nowrap}
.filters{display:flex;gap:16px;flex-wrap:wrap;border-top:1px solid #ccc;border-bottom:1px solid #ccc;padding:12px 0;margin:18px 0}
.charts{display:grid;grid-template-columns:1.4fr 1fr;gap:28px}.charts>div{min-width:0}.chart{display:block;width:100%;height:300px}
.legend{display:flex;flex-wrap:wrap;gap:5px 12px;font-size:12px}.legend span{display:inline-flex;align-items:center;gap:5px}.dot{display:inline-block;width:8px;height:8px;border-radius:50%}
.caption{font-size:12px;color:#555}.axis-label,.tick,.empty{fill:#555;font-size:11px}
.table-wrap{overflow-x:auto}table{border-collapse:collapse;width:100%;font-size:13px;text-align:right;white-space:nowrap}
th,td{padding:6px 9px;border:1px solid #ddd}th{background:#f3f3f3}th:first-child,td:first-child{text-align:left}.group-start td{border-top:2px solid #aaa}
.bad{color:#b00020;font-weight:bold}details{margin:18px 0}summary{cursor:pointer;font-weight:bold}pre{overflow:auto;background:#f5f5f5;padding:12px;font-size:12px}
.files a{margin-right:16px}a{color:#165da8}
@media(max-width:800px){.charts{grid-template-columns:1fr}body{margin:16px auto}.filters{gap:10px}h1{font-size:20px}}
</style>
</head>
<body>
<h1>ÇOK-KRİTER SIRALAMA SORGULARINDA PERFORMANS İYİLEŞTİRMELERİ</h1>
<p id="parameters"></p>
<p id="verification"></p>
<div class="filters">
<label>Dağılım: <select id="distribution"></select></label>
<label>Sorgu: <select id="query"><option value="topk">TOP-K</option><option value="skyline">Skyline</option></select></label>
<label>Ölçüt: <select id="metric"><option value="ms">Süre (ms)</option><option value="page_reads">Sayfa okuması</option></select></label>
<label><input type="checkbox" id="log"> Logaritmik ölçek</label>
</div>
<div class="charts">
<div>
<h2>Performans</h2>
<p id="chart-subtitle" class="caption"></p>
<svg id="performance" class="chart" role="img" aria-label="Sorgu performansı"></svg>
<div id="performance-legend" class="legend"></div>
</div>
<div>
<h2>Veri ve sorgu sonuçları</h2>
<label>Veri sayısı: <select id="scatter-size"></select></label>
<svg id="scatter" class="chart" role="img" aria-label="TOP-K ve Skyline noktaları"></svg>
<div class="legend"><span><i class="dot" style="background:#bcc6bc"></i>Diğer</span><span><i class="dot" style="background:#c39233"></i>TOP-K</span><span><i class="dot" style="background:#277b93"></i>Skyline</span><span><i class="dot" style="background:#8b5b9d"></i>Her ikisi</span></div>
<p id="scatter-caption" class="caption"></p>
</div>
</div>
<h2>Ölçüm sonuçları</h2>
<p class="caption">Süreler tekrarların medyanıdır; indeks oluşturma süresi dahil değildir. Sayfa okumaları fiziksel SSD erişimi değildir, işletim sistemi önbelleği korunur.</p>
<div class="table-wrap"><table><thead><tr><th>Yöntem</th><th>N</th><th>Süre (ms)</th><th>Okunan sayfa</th><th>Sonuç sayısı</th><th>Hızlanma</th><th>Kontrol</th></tr></thead><tbody id="result-table"></tbody></table></div>
<p class="caption">Hızlanma: SQL için indekssiz sorguya, Berkeley DB için TOP-K sıralamasına veya Skyline BNL yöntemine göre.</p>
<details>
<summary>Bulunan kayıtlar (ilk 20)</summary>
<p id="preview-caption" class="caption"></p>
<div class="table-wrap"><table><thead><tr><th>#</th><th>ID</th><th>Fiyat (x)</th><th>Uzaklık (y)</th><th>Skor</th><th>TOP-K</th><th>Skyline</th></tr></thead><tbody id="preview-table"></tbody></table></div>
</details>
<details>
<summary>Veri yükleme ve indeks oluşturma</summary>
<p class="caption">İndeks boyutları ek depolama alanını gösterir.</p>
<div class="table-wrap"><table><thead><tr><th>İşlem</th><th>N</th><th>Süre (ms)</th><th>Boyut (bayt)</th></tr></thead><tbody id="build-table"></tbody></table></div>
</details>
<details>
<summary>SQL sorguları</summary>
<p>TOP-K</p>
<pre>SELECT id, x, y FROM hotels
ORDER BY (:weight * x + (1 - :weight) * y), id
LIMIT :k;</pre>
<p>Skyline</p>
<pre>SELECT p.id, p.x, p.y FROM hotels AS p
WHERE NOT EXISTS (
  SELECT 1 FROM hotels AS q
  WHERE q.x &lt;= p.x AND q.y &lt;= p.y
    AND (q.x &lt; p.x OR q.y &lt; p.y)
);</pre>
</details>
<details>
<summary>Deney bilgileri ve dosyalar</summary>
<p>Çalışma: __RUN__</p>
<p id="environment"></p>
<p>Berkeley DB ve R-tree okumaları st_page_in, SQLite okumaları CACHE_MISS sayacından alınır. Her ölçümde veritabanı bağlantısı yeniden açılır. BNL penceresi, D&amp;C bölümleri ve SQLite geçici hesaplamaları bellektedir. TOP-K indeksi seçilen ağırlığa bağlıdır.</p>
<p class="files"><a href="results.csv" download>Ölçümler (CSV)</a><a href="build.csv" download>İndeksler (CSV)</a><a href="points.csv" download>Noktalar (CSV)</a><a href="metadata.json" download>Ayarlar (JSON)</a></p>
</details>
<script id="benchmark-data" type="application/json">__DATA__</script>
<script>
"use strict";
const data = JSON.parse(document.getElementById("benchmark-data").textContent);
const $ = id => document.getElementById(id);
const nf = new Intl.NumberFormat("tr-TR", {maximumFractionDigits:2});
const num = value => nf.format(value);
const precise = value => new Intl.NumberFormat("tr-TR", {maximumFractionDigits:6}).format(value);
const esc = value => String(value).replace(/[&<>"']/g, c => ({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[c]));
const distNames = {independent:"Bağımsız",correlated:"Korelasyonlu",anti_correlated:"Ters korelasyonlu",anticorrelated:"Ters korelasyonlu","anti-correlated":"Ters korelasyonlu"};
const methods = {
  sql_scan:{name:"SQL · tam tarama",color:"#839486"},
  sql_index:{name:"SQL · skor indeksi",color:"#277b93"},
  bdb_sort:{name:"BDB · tam sıralama",color:"#bd7763"},
  bdb_heap:{name:"BDB · K elemanlık heap",color:"#c39233"},
  bdb_score_index:{name:"BDB · skor indeksi",color:"#245d48"},
  sql_not_exists:{name:"SQL · NOT EXISTS",color:"#839486"},
  sql_not_exists_index:{name:"SQL · indeksli NOT EXISTS",color:"#277b93"},
  bdb_bnl:{name:"BDB · BNL",color:"#bd7763"},
  bdb_dc:{name:"BDB · Divide & Conquer",color:"#c39233"},
  bdb_mway:{name:"BDB · M-way D&C",color:"#8b5b9d"},
  bdb_btree:{name:"BDB · B-tree",color:"#245d48"},
  bdb_rtree_bbs:{name:"BDB · R-tree BBS",color:"#4b67a3"}
};
const components = {sqlite_load:"SQLite · veri yükleme",sqlite_score_index:"SQLite · skor indeksi",sqlite_xy_index:"SQLite · (x, y) indeksi",bdb_load:"Berkeley DB · veri yükleme",bdb_score_index:"Berkeley DB · skor indeksi",bdb_xy_index:"Berkeley DB · (x, y) indeksi",bdb_rtree:"Berkeley DB · libspatialindex R-tree"};
const method = key => methods[key] || {name:key,color:"#687b75"};
const baselineMethod = row => row.query === "topk" ? (row.method.startsWith("sql_") ? "sql_scan" : "bdb_sort") : (row.method.startsWith("sql_") ? "sql_not_exists" : "bdb_bnl");
const baseline = row => data.results.find(r => r.distribution === row.distribution && r.n === row.n && r.query === row.query && r.method === baselineMethod(row));
const speedup = row => {const base=baseline(row);return base && base.verified && row.verified && row.ms > 0 ? base.ms / row.ms : null;};
const distributions = data.metadata.distributions;
$("distribution").innerHTML = distributions.map(d => `<option value="${esc(d)}">${esc(distNames[d] || d)}</option>`).join("");
const queries = [...new Set(data.results.map(r => r.query))];
for (const option of [...$("query").options]) if (!queries.includes(option.value)) option.remove();
const allVerified = data.raw_count === data.verified_count;
$("verification").textContent = allVerified ? `${num(data.verified_count)} / ${num(data.raw_count)} ölçümün sonucu doğrulandı` : `DOĞRULAMA HATASI: ${num(data.raw_count - data.verified_count)} ölçüm başarısız`;
$("verification").classList.toggle("bad", !allVerified);
$("parameters").textContent = `K = ${num(data.metadata.k)}, fiyat ağırlığı = ${num(data.metadata.weight)}, uzaklık ağırlığı = ${num(1-data.metadata.weight)}. Her sorgu ${num(data.metadata.repeats)} kez çalıştırıldı.`;
$("environment").textContent = `Berkeley DB ${data.metadata.berkeley_db}; SQLite ${data.metadata.sqlite}; libspatialindex ${data.metadata.spatialindex}. ${data.metadata.platform}. Seed: ${data.metadata.seed}, önbellek: ${data.metadata.cache_kib} KiB, sayfa: ${data.metadata.page_size} bayt.`;

function setSVG(id, width, height, content) {
  const svg=$(id);svg.setAttribute("viewBox",`0 0 ${width} ${height}`);svg.innerHTML=content;
}
function emptyChart(id, message) {
  setSVG(id, 600, 320, `<text x="300" y="160" text-anchor="middle" class="empty">${esc(message)}</text>`);
}
function chart(rows) {
  const metric=$("metric").value;
  const metricName=$("metric").selectedOptions[0].textContent;
  const log=$("log").checked;
  $("chart-subtitle").textContent=`${distNames[$("distribution").value] || $("distribution").value} · ${metricName}${log ? " · log10(1 + değer)" : ""}`;
  if (!rows.length) {emptyChart("performance","Bu seçim için ölçüm yok.");$("performance-legend").textContent="";return;}
  const width=760,height=330,left=70,right=24,top=18,bottom=52;
  const sizes=[...new Set(rows.map(r=>r.n))].sort((a,b)=>a-b);
  const minN=sizes[0],maxN=sizes[sizes.length-1];
  const transform=v=>log ? Math.log10(1+v) : v;
  const topValue=Math.max(...rows.map(r=>transform(r[metric]))) || 1;
  const x=n=>left+(maxN===minN ? .5 : (n-minN)/(maxN-minN))*(width-left-right);
  const y=v=>height-bottom-transform(v)/topValue*(height-top-bottom);
  let svg="";
  for(let i=0;i<=4;i++) {
    const ty=height-bottom-i/4*(height-top-bottom),tv=log ? Math.pow(10,topValue*i/4)-1 : topValue*i/4;
    svg+=`<line x1="${left}" y1="${ty}" x2="${width-right}" y2="${ty}" stroke="#ddd"/><text x="${left-10}" y="${ty+4}" text-anchor="end" class="tick">${esc(num(tv))}</text>`;
  }
  const maxTicks=6;
  const shownSizes=sizes.filter((_,i)=>sizes.length<=maxTicks || i===0 || i===sizes.length-1 || i%Math.ceil((sizes.length-1)/(maxTicks-1))===0);
  for(const n of shownSizes)svg+=`<text x="${x(n)}" y="${height-bottom+23}" text-anchor="middle" class="tick">${esc(num(n))}</text>`;
  svg+=`<text x="${(left+width-right)/2}" y="${height-7}" text-anchor="middle" class="axis-label">Veri kümesi büyüklüğü (N)</text>`;
  const names=[...new Set(rows.map(r=>r.method))];
  for(const name of names) {
    const selected=rows.filter(r=>r.method===name).sort((a,b)=>a.n-b.n),style=method(name);
    svg+=`<polyline fill="none" stroke="${style.color}" stroke-width="2.3" points="${selected.map(r=>`${x(r.n)},${y(r[metric])}`).join(" ")}"/>`;
    for(const r of selected)svg+=`<circle cx="${x(r.n)}" cy="${y(r[metric])}" r="4.4" fill="${r.verified?style.color:"#a73435"}" stroke="#fff" stroke-width="1.5"><title>${esc(style.name)} · N=${num(r.n)} · ${esc(metricName)}: ${num(r[metric])}${r.verified?"":" · DOĞRULAMA HATASI"}</title></circle>`;
  }
  setSVG("performance",width,height,svg);
  $("performance-legend").innerHTML=names.map(name=>`<span><i class="dot" style="background:${method(name).color}"></i>${esc(method(name).name)}</span>`).join("");
}
function scatterSizes() {
  const old=$("scatter-size").value;
  const sizes=[...new Set(data.points.filter(p=>p.distribution===$("distribution").value).map(p=>p.n))].sort((a,b)=>a-b);
  $("scatter-size").innerHTML=sizes.map(n=>`<option value="${n}">N = ${num(n)}</option>`).join("");
  if(sizes.length)$("scatter-size").value=sizes.includes(Number(old)) ? old : String(sizes[sizes.length-1]);
}
function scatter() {
  const n=Number($("scatter-size").value);
  const points=data.points.filter(p=>p.distribution===$("distribution").value && p.n===n);
  if(!points.length){emptyChart("scatter","Bu seçim için nokta verisi yok.");$("scatter-caption").textContent="";return;}
  const width=520,height=330,left=59,right=20,top=16,bottom=51;
  const maxX=points.reduce((maximum,p)=>Math.max(maximum,p.x),1),maxY=points.reduce((maximum,p)=>Math.max(maximum,p.y),1);
  const x=v=>left+v/maxX*(width-left-right),y=v=>height-bottom-v/maxY*(height-top-bottom);
  let svg="";
  for(let i=0;i<=4;i++) {
    const value=i/4,px=x(value*maxX),py=y(value*maxY);
    svg+=`<line x1="${left}" y1="${py}" x2="${width-right}" y2="${py}" stroke="#ddd"/><line x1="${px}" y1="${top}" x2="${px}" y2="${height-bottom}" stroke="#ddd"/><text x="${px}" y="${height-bottom+22}" class="tick" text-anchor="middle">${num(value*maxX)}</text><text x="${left-9}" y="${py+4}" class="tick" text-anchor="end">${num(value*maxY)}</text>`;
  }
  svg+=`<text x="${(left+width-right)/2}" y="${height-7}" class="axis-label" text-anchor="middle">Normalize fiyat (x)</text><text x="15" y="${height/2}" class="axis-label" text-anchor="middle" transform="rotate(-90 15 ${height/2})">Normalize uzaklık (y)</text>`;
  const ordered=[...points].sort((a,b)=>(Number(a.topk)+Number(a.skyline))-(Number(b.topk)+Number(b.skyline)));
  for(const point of ordered) {
    const highlight=point.topk||point.skyline,color=point.topk&&point.skyline?"#8b5b9d":point.topk?"#c39233":point.skyline?"#277b93":"#bcc6bc";
    svg+=`<circle cx="${x(point.x)}" cy="${y(point.y)}" r="${highlight?4.2:2}" fill="${color}" opacity="${highlight?1:.45}"${highlight?' stroke="#fff" stroke-width="1"':""}><title>ID ${point.id} · x=${num(point.x)}, y=${num(point.y)}${point.topk?" · TOP-K":""}${point.skyline?" · Skyline":""}</title></circle>`;
  }
  setSVG("scatter",width,height,svg);
  $("scatter-caption").textContent=`${num(n)} nesneden ${num(points.length)} nokta gösteriliyor${points.length<n?" (görselleştirme örneklemi)":""}. İşaretli noktalar: TOP-K ${num(points.filter(p=>p.topk).length)}, Skyline ${num(points.filter(p=>p.skyline).length)}. Ağırlık: x için ${num(data.metadata.weight)}, y için ${num(1-data.metadata.weight)}.`;
}
function preview() {
  const n=Number($("scatter-size").value),query=$("query").value;
  const score=point=>data.metadata.weight*point.x+(1-data.metadata.weight)*point.y;
  const selected=data.points.filter(p=>p.distribution===$("distribution").value && p.n===n && p[query]);
  selected.sort(query==="topk" ? (a,b)=>score(a)-score(b)||a.id-b.id : (a,b)=>a.x-b.x||a.y-b.y||a.id-b.id);
  $("preview-caption").textContent=`${query==="topk"?"TOP-K":"Skyline"} · N = ${num(n)} · CSV'deki ${num(selected.length)} işaretli sonuçtan ${num(Math.min(20,selected.length))} nesne gösteriliyor. ${query==="topk"?"Skora göre artan sıra.":"Fiyat ve uzaklığa göre artan sıra; Skyline bir sıralama fonksiyonu kullanmaz."}`;
  $("preview-table").innerHTML=selected.slice(0,20).map((p,i)=>`<tr><td>${i+1}</td><td>${p.id}</td><td>${precise(p.x)}</td><td>${precise(p.y)}</td><td>${precise(score(p))}</td><td>${p.topk?"✓":"—"}</td><td>${p.skyline?"✓":"—"}</td></tr>`).join("") || '<tr><td colspan="7">Bu seçim için sonuç noktası yok.</td></tr>';
}
function tables(rows) {
  let lastN=null;
  $("result-table").innerHTML=[...rows].sort((a,b)=>a.n-b.n||a.method.localeCompare(b.method)).map(row=>{
    const ratio=speedup(row),base=baselineMethod(row),newGroup=lastN!==null&&lastN!==row.n;lastN=row.n;
    const ratioText=row.method===base ? "Temel" : ratio===null ? "—" : `${num(ratio)}×`;
    return `<tr${newGroup?' class="group-start"':""}><td><span title="${esc(row.method)}">${esc(method(row.method).name)}</span></td><td>${num(row.n)}</td>${["ms","page_reads","result_count"].map(key=>`<td>${key==="ms"?precise(row[key]):num(row[key])}</td>`).join("")}<td>${ratioText}</td><td class="${row.verified?"ok":"bad"}">${row.verified?"OK":"HATA"}</td></tr>`;
  }).join("");
  const selected=data.builds.filter(row=>row.distribution===$("distribution").value).sort((a,b)=>a.n-b.n||a.component.localeCompare(b.component));
  $("build-table").innerHTML=selected.map(row=>`<tr><td>${esc(components[row.component]||row.component)}</td><td>${num(row.n)}</td><td>${num(row.ms)}</td><td>${num(row.bytes)}</td></tr>`).join("");
}
function render() {
  const rows=data.results.filter(r=>r.distribution===$("distribution").value && r.query===$("query").value);
  chart(rows);tables(rows);scatter();preview();
}
$("distribution").addEventListener("change",()=>{scatterSizes();render();});
for(const id of ["query","metric","log"])$(id).addEventListener("change",render);
$("scatter-size").addEventListener("change",()=>{scatter();preview();});
scatterSizes();render();
</script>
</body>
</html>
'''


def main():
    parser = argparse.ArgumentParser(description="Generate an offline Turkish benchmark report.")
    parser.add_argument("run_dir", type=Path, help="Directory containing benchmark CSV files and metadata.json")
    args = parser.parse_args()
    try:
        destination = make_report(args.run_dir.resolve())
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f"report: {error}\n")
    print(destination)


if __name__ == "__main__":
    main()
