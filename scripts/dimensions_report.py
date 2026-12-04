#!/usr/bin/env python3
"""create an offline report from verified multidimensional BBS measurements"""

import argparse
import csv
import html
import math
import statistics
from collections import defaultdict
from pathlib import Path


def read_csv(path):
    with path.open(newline="", encoding="utf-8") as source:
        return list(csv.DictReader(source))


def nonnegative(value):
    result = float(value)
    if not math.isfinite(result) or result < 0:
        raise ValueError(f"Expected a finite nonnegative measurement, got {value!r}")
    return result


def chart(rows, field, label):
    sizes = sorted({row["n"] for row in rows})
    dimensions = sorted({row["dimensions"] for row in rows})
    maximum = max(row[field] for row in rows) or 1
    colors = ["#1359a0", "#b52c2c", "#267438", "#7845a0", "#a46000", "#087a85"]
    x = lambda d: 60 + 660 * (d - dimensions[0]) / (dimensions[-1] - dimensions[0]) if len(dimensions) > 1 else 390
    y = lambda value: 240 - 210 * value / maximum
    parts = [f'<svg viewBox="0 0 760 290" role="img" aria-label="{label} by dimension">',
             f'<title>{label} by dimension</title>']
    for tick in range(5):
        value = maximum * tick / 4
        parts.append(f'<line x1="60" y1="{y(value)}" x2="720" y2="{y(value)}" stroke="#ddd"/>')
        parts.append(f'<text x="52" y="{y(value) + 4}" text-anchor="end">{value:.3g}</text>')
    parts.append('<path d="M60 30V240H720" fill="none" stroke="black"/>')
    parts.append(f'<text x="60" y="17">{label}</text>')
    for d in dimensions:
        parts.append(f'<text x="{x(d)}" y="260" text-anchor="middle">{d}</text>')
    parts.append('<text x="390" y="284" text-anchor="middle">Dimensions</text>')
    legend = []
    for i, n in enumerate(sizes):
        color = colors[i % len(colors)]
        selected = sorted((r for r in rows if r["n"] == n), key=lambda r: r["dimensions"])
        points = " ".join(f'{x(r["dimensions"])},{y(r[field])}' for r in selected)
        parts.append(f'<polyline points="{points}" fill="none" stroke="{color}" stroke-width="2"/>')
        for row in selected:
            parts.append(f'<circle cx="{x(row["dimensions"])}" cy="{y(row[field])}" r="3" fill="{color}"/>')
        legend.append(f'<span style="color:{color}">N = {n:,}</span>')
    return "".join(parts) + "</svg><p>" + " &nbsp; ".join(legend) + "</p>"


def make_report(directory):
    metadata_text = (directory / "metadata.txt").read_text(encoding="utf-8")
    metadata = dict(line.split("=", 1) for line in metadata_text.splitlines() if "=" in line)
    repeats = int(metadata["repeats"])
    sizes = {int(value) for value in metadata["sizes"].split(",")}
    dimensions = {int(value) for value in metadata["dimensions"].split(",")}
    if repeats < 1:
        raise ValueError("metadata repeats must be positive")
    groups, builds = defaultdict(list), {}
    for row in read_csv(directory / "dimensions.csv"):
        key = (int(row["n"]), int(row["dimensions"]))
        if key[0] < 1 or key[1] < 2 or row["verified"].strip().lower() != "true":
            raise ValueError(f"Invalid or unverified measurement for N,d={key}")
        for field in ("repeat", "page_reads", "page_writes", "node_reads", "result_count"):
            row[field] = int(row[field])
            if row[field] < 0:
                raise ValueError(f"Negative {field} for N,d={key}")
        if row["page_writes"] != 0 or row["result_count"] > key[0]:
            raise ValueError(f"Unexpected writes or result count for N,d={key}")
        row["ms"] = nonnegative(row["ms"])
        groups[key].append(row)
    for row in read_csv(directory / "build.csv"):
        key = (int(row["n"]), int(row["dimensions"]))
        if key in builds:
            raise ValueError(f"Duplicate build measurement for N,d={key}")
        builds[key] = (nonnegative(row["ms"]), nonnegative(row["bytes"]))
    expected = {(n, d) for n in sizes for d in dimensions}
    if not expected or set(groups) != expected or set(builds) != expected:
        raise ValueError("Incomplete N by dimension matrix in query or build measurements")
    rows = []
    for (n, d), samples in sorted(groups.items()):
        if len(samples) != repeats or {s["repeat"] for s in samples} != set(range(1, repeats + 1)):
            raise ValueError(f"Missing or duplicate repetitions for N={n}, d={d}")
        if len({s["result_count"] for s in samples}) != 1:
            raise ValueError(f"Skyline result counts differ between repetitions for N={n}, d={d}")
        item = {"n": n, "dimensions": d}
        for field in ("ms", "page_reads", "node_reads", "result_count"):
            item[field] = statistics.median(s[field] for s in samples)
        rows.append(item)
    query_rows = "".join(
        f'<tr><td>{r["n"]:,}</td><td>{r["dimensions"]}</td><td>{r["result_count"]:,.0f}</td>'
        f'<td>{r["ms"]:.3f}</td><td>{r["page_reads"]:g}</td><td>{r["node_reads"]:g}</td><td>PASS</td></tr>'
        for r in rows)
    build_rows = "".join(f'<tr><td>{n:,}</td><td>{d}</td><td>{ms:.3f}</td><td>{size:,.0f}</td></tr>'
                         for (n, d), (ms, size) in sorted(builds.items()))
    document = f'''<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>BBS performance by dimension</title>
<style>body{{font:16px Arial,sans-serif;color:#111;background:white;margin:32px;max-width:1100px}}
h1{{font-size:28px}}h2{{font-size:21px;margin-top:30px}}p{{line-height:1.5}}
table{{border-collapse:collapse}}th,td{{border:1px solid #aaa;padding:7px 12px;text-align:right}}
svg{{display:block;width:100%;max-width:800px}}svg text{{font:13px Arial,sans-serif}}
pre{{white-space:pre-wrap;overflow-wrap:anywhere}}a{{color:#1359a0}}</style>
<h1>BBS performance by dimension</h1>
<p>Query values are medians of {repeats} verified repetitions per N and dimension.
The same general BBS implementation is used for every dimension. Correctness is checked
against a full pairwise skyline oracle outside query timing.</p>
<p><strong>Database page reads are not physical SSD reads.</strong> Each query opens a fresh
Berkeley DB cache; the operating system cache is retained. R-tree node visits and database
page transfers are separate measurements. Node capacity is fixed at 64 entries, so serialized
nodes grow with dimension and can occupy multiple database pages.</p>
<p>Independent data uses the first d coordinates of the same generated 8D tuples for each N.
This is one distribution and one seed; measured trends do not imply universal monotonic degradation.</p>
<h2>Query results</h2>
<table><thead><tr><th>N</th><th>Dimensions</th><th>Skyline size</th><th>Time (ms)</th>
<th>Page reads</th><th>Node reads</th><th>Check</th></tr></thead><tbody>{query_rows}</tbody></table>
<h2>Query time</h2>{chart(rows, "ms", "Time (ms)")}
<h2>Database page reads</h2>{chart(rows, "page_reads", "Page reads")}
<h2>Index preparation</h2><p>One build per N and dimension, measured separately from queries.</p>
<table><thead><tr><th>N</th><th>Dimensions</th><th>Build time (ms)</th><th>File bytes</th></tr></thead>
<tbody>{build_rows}</tbody></table>
<h2>Files and experiment settings</h2>
<p><a href="example/input.csv">Example input</a> · <a href="example/bbs.csv">Example BBS result</a> ·
<a href="dimensions.csv">Raw query measurements</a> · <a href="build.csv">Build measurements</a> ·
<a href="metadata.txt">Metadata</a></p><pre>{html.escape(metadata_text)}</pre></html>'''
    path = directory / "report.html"
    path.write_text(document, encoding="utf-8")
    return path


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run_directory", type=Path)
    args = parser.parse_args()
    try:
        print(make_report(args.run_directory))
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f"Error: {error}\n")
