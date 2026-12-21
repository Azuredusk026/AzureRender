"""离线复算球体实验。持有原稿时另核对文稿、插图和数值段落。"""
import argparse
from collections import Counter
import csv
from dataclasses import dataclass
import gzip
from hashlib import sha256
from io import BytesIO, StringIO
import json
from math import isclose
from pathlib import Path
import re
from statistics import mean, median, variance
import xml.etree.ElementTree as ET
from zipfile import ZipFile

from PIL import Image, ImageChops, ImageStat
import pymupdf

from ranks import friedman, holm, mann_whitney, signed_rank

HERE = Path(__file__).resolve().parent
DELIVERY = HERE.parents[1] / "delivery"
PAPER = DELIVERY / "2026-12-13-manuscript"
SOURCE = DELIVERY / "2026-12-13"
ARCHIVE = SOURCE / next(key for key in json.loads((SOURCE / "verification.json").read_bytes())["sha256"]
                        if key.endswith("_Evidence.zip"))
PUBLIC_ARCHIVE = HERE / "measurements.zip"
PUBLIC_SHA256 = "4d0fe7b6059c6fecedc4d69b13aca820d495823b8c93dd3c9dfada2a8f23fa6a"
DEVICES = {"pixel6": "Pixel 6", "rtx4060": "RTX 4060"}
PATHS = ("traditional", "subpasses", "drlr")
SHORT = ("Conv.", "Subp.", "DRLR")
PAIRS = ((1, 0), (2, 0), (2, 1))
LOADS = ("1080p low", "1080p high", "1440p low", "1440p high")
METRICS = ("GPU mean", "GPU P95", "CPU mean", "GPU variance")
FIELDS = ("gpuMs_mean", "gpuMs_p95", "cpuRecordingMs_mean", "gpuMs_variance")
PLAN = "140dfd0ced619d03b4d00ceccb9b9b67afe2961c21d8e8083e9ff98d2fa1c827"
TABLE_PAGES = {"2.1": 12, "3.1": 16, "3.2": 16, "3.3": 17, "5.1": 35,
               **{f"4.{i}": p for i, p in enumerate((22, 24, 24, 29, 30, 30, 31, 32, 33, 34), 1)}}
FIGURE_PAGES = {"3.1": 14, "3.2": 15, "3.3": 17, "3.4": 18,
                "4.1": 23, "4.2": 25, "4.3": 27, "4.4": 28, "4.5": 32, "4.6": 33}


def check(condition, message):
    if not condition:
        raise ValueError(message)


@dataclass
class Block:
    number: int
    device: str
    load: str
    repeat: int
    order: tuple
    runs: tuple

    def percent(self, a, b, metric=0):
        return 100 * (self.runs[a][metric] / self.runs[b][metric] - 1)


def archive_rows(z, name):
    stream = StringIO(z.read(f"expected/{name}.csv").decode("utf-8-sig"))
    return list(csv.DictReader(stream))


def inputs(z):
    """Join launches by block and path, with the schedule checked against actual UTC order."""
    plan_bytes = z.read("frozen/formal-plan.json")
    plan = json.loads(plan_bytes)
    index = json.loads(z.read("frozen/formal-index.json"))
    pause = json.loads(z.read("frozen/pause-checkpoint.json"))
    check(sha256(plan_bytes).hexdigest() == index["planSha256"] == pause["planSha256"] == PLAN, "plan")
    check((pause["status"], pause["nextBlock"], pause["remainingRuns"], pause["rejectedBlocks"]) ==
          ("paused", 31, 30, 0), "checkpoint")
    pilot = {(r["device"], r["width"], r["complexity"], r["path"]): r["imageSha256"]
             for r in json.loads(z.read("frozen/pilot-index.json"))["cases"]}
    chart = archive_rows(z, "runs")
    points = {(int(r["block"]), r["path"]): r for r in chart}
    ratios = archive_rows(z, "block_contrasts")
    changes = {int(r["block"]): r for r in ratios}
    check(b'pilot-environment-not-qualified' in z.read("experiments/thesis/src/benchmark.cpp"),
          "source status marker")
    accepted = index["accepted"]
    check(len(accepted) == len(points) == len(chart) == 90 and len(changes) == len(ratios) == 30,
          "missing or duplicated observations")
    blocks = []
    for spec in plan["blocks"][:30]:
        n = spec["block"]
        dev = spec["device"]
        label = f"{spec['height']}p {spec['complexity']}"
        launches = sorted((r for r in accepted if r["block"] == n), key=lambda r: r["startedUtc"])
        check([r["path"] for r in launches] == spec["paths"] and
              [r["position"] for r in launches] == [1, 2, 3] and
              len({r["startedUtc"] for r in launches}) == 3, f"block {n}: order")
        check(len({r["imageSha256"] for r in launches}) == 1, f"block {n}: image")
        runs = {}
        for row in launches:
            path = row["path"]
            point = points[n, path]
            key = f"{n}/{path}"
            for field in ("device", "width", "height", "complexity", "repeat"):
                check(spec[field] == row[field] and str(row[field]) == point[field], (key, field))
            data = gzip.decompress(z.read("frozen/" + row["raw"]))
            check(sha256(data).hexdigest() == row["rawSha256"] == point["rawSha256"], key)
            check(row["imageSha256"] == pilot[dev, row["width"], row["complexity"], path], key)
            raw = json.loads(data)
            check(raw["status"] == "pilot-environment-not-qualified" and
                  raw["measurementScope"] == "gbuffer-through-contour; readback-excluded" and
                  all(raw[k] == 1300 for k in ("geometryDraws", "toonDraws", "contourDraws")), key)
            gpu, cpu = raw["gpuMs"], raw["cpuRecordingMs"]
            check(len(gpu) == len(cpu) == 1000 and raw["warmup"] == 300 and
                  not raw["captureEnabled"] and raw["path"] == path and raw["device"] == row["deviceName"] and
                  raw["driverVersion"] == plan["devices"][dev]["driverVersion"], key)
            check((raw["nextSubpassCalls"], raw["beginRenderingCalls"], raw["dynamicRenderingLocalReadEnabled"]) ==
                  (1300 * (path == "subpasses"), 1300 * (path == "drlr"), path == "drlr"), key)
            pixels = spec["width"] * spec["height"]
            check(int(point["logicalBytes"]) == 80*pixels and point["hardwareMeasured"] == "False"
                  and int(point["reuseModelBytes"]) == pixels*(80 if path == PATHS[0] else 64), key)
            ordered = sorted(gpu)
            stats = (mean(gpu), .95*ordered[949] + .05*ordered[950], mean(cpu), variance(gpu))
            for field, value in zip(FIELDS, stats):
                check(isclose(value, float(point[field]), rel_tol=1e-11, abs_tol=1e-15), (key, field))
            runs[path] = stats
        block = Block(n, dev, label, spec["repeat"], tuple(spec["paths"]), tuple(runs[p] for p in PATHS))
        change = changes[n]
        for field in ("device", "width", "height", "complexity"):
            check(change[field] == str(spec[field]), (n, field))
        for pair, field in zip(PAIRS, ("subpassesVsTraditionalGpuMeanPct", "drlrVsTraditionalGpuMeanPct",
                                      "drlrVsSubpassesGpuMeanPct")):
            check(abs(block.percent(*pair)-float(change[field])) < 1e-10, (n, field))
        blocks.append(block)
    check([b.number for b in blocks] == list(range(1, 31)), "unexpected schedule")
    return blocks


def public_archive():
    data = PUBLIC_ARCHIVE.read_bytes()
    check(sha256(data).hexdigest() == PUBLIC_SHA256, "public measurements changed")
    return ZipFile(BytesIO(data))


def signed(x, digits):
    return f"{x:+.{digits}f}".replace("-", "−")


def display_p(x):
    if x >= .001:
        return f"{x:.4f}".removeprefix("0")
    mantissa, exponent = f"{x:.2e}".split("e")
    power = str(int(exponent)).translate(str.maketrans("-0123456789", "⁻⁰¹²³⁴⁵⁶⁷⁸⁹"))
    return mantissa + "×10" + power


def effect(x):
    return f"{x:.3f}".removeprefix("0").replace("-0.", "−.").replace("-", "−")


def compare_cells(title, actual, expected):
    check(len(actual) == len(expected), title)
    for i, (row, values) in enumerate(zip(actual, expected), 1):
        check(len(row) == len(values), (title, i))
        for j, (shown, value) in enumerate(zip(row, values), 1):
            if isinstance(value, str):
                ok = shown == value
            else:
                # Half of the final displayed decimal, allowing a rounding tie at 1.08485 µs.
                ok = bool(re.fullmatch(r"−?\d+\.\d{4}", shown)) and (
                    abs(float(shown.replace("−", "-"))-value) <= .000050000001)
            check(ok, (title, i, j, shown, value))


def tables_from_runs(blocks):
    expected = {f"4.{i}": [] for i in range(1, 11)}
    groups = [[b for b in blocks if b.device == dev] for dev in DEVICES]
    for load in LOADS:
        counts = [str(sum(b.load == load for b in group)) for group in groups]
        expected["4.1"].append([load, *counts, "5"])
        relative = [[b.percent(2, 1) for b in g if b.load == load] for g in groups]
        phone, laptop = map(median, relative)
        expected["4.8"].append([load, counts[0], signed(phone, 2), counts[1], signed(laptop, 2),
                                signed(phone-laptop, 2)])
    expected["4.1"].append(["Total", "14", "16", "20"])
    for i, group in enumerate(groups):
        label = DEVICES[group[0].device]
        var_scale = 1e6 if i else 1
        for load in LOADS:
            sample = [b for b in group if b.load == load]
            variance_row = [label, load, "µs²" if i else "ms²"]
            for k, path in enumerate(SHORT):
                gm, p95, cpu, var = map(median, zip(*(b.runs[k] for b in sample)))
                expected[f"4.{i+2}"].append([load, path, f"{gm:.4f}", f"{p95:.4f}",
                                            f"{var*var_scale:.3f}", f"{cpu*1000:.2f}"])
                if k:
                    diff = [b.runs[k][3]-b.runs[0][3] for b in sample]
                    variance_row.extend([signed(median(diff)*var_scale, 3),
                                         f"{sum(x < 0 for x in diff)}/{len(diff)}"])
            expected["4.9"].append(variance_row)

        omnibus = [friedman([[run[m] for run in b.runs] for b in group]) for m in range(4)]
        for m, adjusted in enumerate(holm([v[2] for v in omnibus])):
            q, w, p = omnibus[m]
            expected["4.4"].append([label, METRICS[m], f"{q:.3f}", effect(w), display_p(p), display_p(adjusted)])
            deltas = [[b.runs[a][m]-b.runs[c][m] for b in group] for a, c in PAIRS]
            tests = [signed_rank(d) for d in deltas]
            for pair, differences, result, adj in zip(PAIRS, deltas, tests, holm([v[2] for v in tests])):
                stat, r, raw = result
                scale = var_scale if m == 3 else 1000 if i else 1
                name = " − ".join(SHORT[k] for k in pair)
                expected[f"4.{5+i}"].append([METRICS[m], name, str(stat), median(differences)*scale,
                                             effect(r), display_p(raw), display_p(adj)])

        for a, c in PAIRS:
            def earlier(b):
                return b.order.index(PATHS[a]) < b.order.index(PATHS[c])
            subsets = [group, [b for b in group if b.repeat <= 3],
                       [b for b in group if earlier(b)], [b for b in group if not earlier(b)]]
            check(Counter(b.load for b in subsets[1]) == dict.fromkeys(LOADS, 3), "unbalanced rounds")
            stats = [signed(median(b.percent(a, c) for b in subset), 2) + f" ({len(subset)})"
                     for subset in subsets]
            expected["4.10"].append([label, f"{SHORT[a]} / {SHORT[c]}", *stats])

    ratios = [[[b.percent(*pair) for b in g] for g in groups] for pair in PAIRS]
    tests = [mann_whitney(*samples) for samples in ratios]
    for pair, samples, result, adjusted in zip(PAIRS, ratios, tests, holm([v[2] for v in tests])):
        u, r, raw = result
        name = " / ".join(SHORT[k] for k in pair)
        expected["4.7"].append([name, *(signed(median(s), 2) for s in samples),
                                str(u), effect(r), display_p(raw), display_p(adjusted)])
    return expected


def block_sheet(blocks):
    """Keep a lookup for the plotted points, with path positions independent of plotting order."""
    stream = StringIO()
    out = csv.writer(stream, lineterminator="\n")
    out.writerow(["block", "device", "load", "round", "order", "conv_ms", "subp_ms", "drlr_ms",
                  "subp_vs_conv_pct", "drlr_vs_conv_pct", "drlr_vs_subp_pct"])
    for b in blocks:
        out.writerow([b.number, DEVICES[b.device], b.load, b.repeat, " ".join(SHORT[PATHS.index(p)] for p in b.order),
                      *(f"{run[0]:.6f}" for run in b.runs), *(f"{b.percent(*p):.6f}" for p in PAIRS)])
    return stream.getvalue()


def content(el):
    return "".join(n.text or "" for n in el.findall(".//{*}t"))


def compact(text):
    return "".join(text.split())


def compare_documents(doc, pdf):
    """Locate each caption, compare table cells and check that each image survived PDF export."""
    body = ET.fromstring(doc.read("word/document.xml")).find("{*}body")
    rels = {r.attrib["Id"]: r.attrib["Target"] for r in ET.fromstring(doc.read("word/_rels/document.xml.rels"))}
    pages = {n: compact(pdf[n+11].get_text()) for n in range(1, 51)}
    tables, errors = {}, {}
    for i, node in enumerate(body):
        caption = content(node)
        match = re.match(r"^(Table|Figure) (\d\.\d+)\. ", caption)
        if not match:
            continue
        kind, number = match.groups()
        if kind == "Table" and body[i+1].tag.endswith("}tbl"):
            page = TABLE_PAGES[number]
            check(compact(caption+content(body[i+1])) in pages[page], (caption, page))
            tables[number] = [[content(cell) for cell in row.findall("./{*}tc")]
                               for row in body[i+1].findall("./{*}tr")]
        if kind == "Figure" and body[i-1].find(".//{*}blip") is not None:
            page = FIGURE_PAGES[number]
            check(compact(caption) in pages[page], (caption, page))
            blip = body[i-1].find(".//{*}blip")
            link = blip.get("{http://schemas.openxmlformats.org/officeDocument/2006/relationships}embed")
            original = Image.open(BytesIO(doc.read("word/" + rels[link]))).convert("RGB")
            image, = pdf[page+11].get_images()
            exported = Image.open(BytesIO(pdf.extract_image(image[0])["image"])).convert("RGB")
            aligned = original.resize(exported.size, Image.Resampling.LANCZOS)
            errors[number] = mean(ImageStat.Stat(ImageChops.difference(aligned, exported)).mean)
            check(errors[number] < 1., (number, errors[number]))
    check(tables.keys() == TABLE_PAGES.keys() and errors.keys() == FIGURE_PAGES.keys(), "incomplete page map")
    print(f"Located {len(tables)} tables and {len(errors)} figures. Maximum mean RGB error {max(errors.values()):.3f}/255.")
    return tables


def check_capture(z, rows):
    counts = []
    for path in PATHS:
        chunks = ET.fromstring(z.read(f"evidence-inputs/pilot/capture-{path}/capture.xml")).find("chunks")
        counts.append(Counter(c.attrib["name"] for c in chunks))
    for name, *numbers in rows:
        check([str(count["vkCmd" + name]) for count in counts] == numbers, name)



def check_passages(text, blocks, proof=False):
    """Match selected statements in the results, discussion and conclusion to run-level calculations."""
    phone, laptop = ([b for b in blocks if b.device == dev] for dev in DEVICES)
    sub, dyn = ([b.percent(k, 0) for b in phone] for k in (1, 2))
    s95, d95 = ([b.percent(k, 0, 1) for b in phone] for k in (1, 2))
    vs, vd = (median(b.runs[0][3]-b.runs[k][3] for b in phone) for k in (1, 2))
    direct, other = ([b.percent(2, 1) for b in group] for group in (phone, laptop))
    u, _, raw = mann_whitney(direct, other)
    tests = [mann_whitney(base, [b.percent(k, 0) for b in laptop])[2]
             for k, base in enumerate((sub, dyn), 1)]
    p = holm(tests + [raw])[2]
    cpu = median(b.runs[2][2]-b.runs[1][2] for b in phone)*1000
    fine = [median(b.runs[k][0] for b in laptop if b.load == "1440p high") for k in range(3)]
    fast = [sum(v < 0 for v in changes) for changes in (sub, dyn)]
    check(fast[0] == fast[1] and all(b.runs[k][3] < b.runs[0][3] for b in phone for k in (1, 2)),
          "counts in conclusion")
    by_order = [[b.percent(2, 1) for b in phone if (b.order.index("drlr") < b.order.index("subpasses")) == first]
                for first in (True, False)]
    check(median(by_order[0]) < 0 < median(by_order[1]), "order direction")
    check(sum(v < 0 for v in s95) == len(phone), "P95 direction")
    ratio = f"{signed(median(direct), 2)}% on the phone and {signed(median(other), 2)}% on the laptop"
    statements = {
        26: [f"{-median(sub):.2f}% for subpasses and {-median(dyn):.2f}% for DRLR",
             f"P95 in all {len(phone)} phone blocks and DRLR in {sum(v < 0 for v in d95)}",
             f"{signed(median(s95), 2)}% and {signed(median(d95), 2)}%"],
        31: [ratio, f"U = {u} (adjusted p = {effect(p)})"],
        34: [f"{-median(by_order[0]):.2f}% less time than subpasses when it ran earlier",
             f"{median(by_order[1]):.2f}% more when it ran later"],
        38: [f"U = {u}, adjusted p = {effect(p)}", f"{vs:.3f} ms² for subpasses and {vd:.3f} ms² for DRLR"],
        40: [ratio, f"mean GPU time in {fast[0]} of the {len(phone)} phone blocks",
             f"{cpu:.2f} µs longer than recording subpasses"],
        44: [f"{-median(sub):.2f}% and {-median(dyn):.2f}%", f"{cpu:.2f} µs longer on the CPU",
             f"only {signed(median(direct), 2)}%", f"variance in all {len(phone)} blocks",
             f"{min(fine):.4f} and {max(fine):.4f} ms, a spread of just {(max(fine)-min(fine))*1000:.1f} µs"],
    }
    if proof:
        tables = tables_from_runs(blocks)
        first = next(b for b in phone if b.number == 1)
        statements[31][1] = f"U = {u} (adjusted p = {display_p(p)})"
        statements[35] = [f"Holm-adjusted p of {display_p(p)}"]
        statements[37] = [f"U = {u}, adjusted p = {display_p(p)}"]
        statements[38] = statements[38][1:]
        statements[29] = [
            f"adjusted p = {tables['4.4'][6][-1]}",
            f"adjusted p value was {tables['4.4'][4][-1]}",
            f"Holm-adjusted p value of {tables['4.5'][0][-1]}",
            f"adjusted p = {tables['4.5'][2][-1]}",
        ]
        statements[30] = [
            f"adjusted p values of at least {min(row[-1] for row in tables['4.6'][:3])}",
            f"adjusted p = {tables['4.6'][7][-1]}",
            f"adjusted p = {tables['4.5'][8][-1]}",
        ]
        statements[41] = [
            f"first phone block ({first.load}), DRLR took {first.runs[2][0]:.3f} ms "
            f"against {first.runs[1][0]:.3f} ms for subpasses, a {first.percent(2, 1):.2f}% increase",
            f"median across all {len(phone)} paired changes was {signed(median(direct), 2)}%",
        ]
    for page, phrases in statements.items():
        for phrase in phrases:
            check(phrase in text[page], (page, phrase))
    print("Matched", sum(map(len, statements.values())), "numerical passages on pages", list(statements))
    print("Phone blocks slower for both local paths:",
          [b.number for b in phone if min(b.percent(1, 0), b.percent(2, 0)) > 0])
    for label, group in zip(("DRLR earlier", "Subpasses earlier"), by_order):
        print(label, "DRLR faster:", sum(v < 0 for v in group), "/", len(group))


def verify(proof=False):
    paper = DELIVERY / "2026-12-13-proof" if proof else PAPER
    manifest = json.loads((paper / "verification.json").read_bytes())
    for path, digest in manifest["sha256"].items():
        check(sha256((paper / path).read_bytes()).hexdigest() == digest, path)
    check(sha256(ARCHIVE.read_bytes()).hexdigest() == manifest["originalEvidenceSha256"], ARCHIVE)
    word, article = [paper / next(name for name in manifest["sha256"] if name.endswith(ext))
                     for ext in (".docx", ".pdf")]
    with ZipFile(word) as doc, pymupdf.open(article) as pdf:
        check(len(pdf) == 62, "pagination")
        tables = compare_documents(doc, pdf)
        text = {p: " ".join(pdf[p+11].get_text().split()) for p in range(1, 51)}
    with ZipFile(ARCHIVE) as z:
        check_capture(z, tables["3.1"][1:])
        blocks = inputs(z)
    expected = tables_from_runs(blocks)
    for number, rows in expected.items():
        compare_cells(number, tables[number][1:], rows)
    print(f"Verified {len(blocks)} blocks, 90 launches and {sum(map(len, expected.values()))} data rows in Chapter 4.")
    check_passages(text, blocks, proof)
    return blocks


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--public", action="store_true", help="只使用匿名测量包")
    mode.add_argument("--manuscript", action="store_true", help="要求本地成稿和原始证据包")
    mode.add_argument("--proof", action="store_true", help="要求本地校样和原始证据包")
    parser.add_argument("--create-sheet", action="store_true")
    args = parser.parse_args()
    local = [PAPER / name for name in json.loads((PAPER / "verification.json").read_bytes())["sha256"]]
    if args.public or not (args.proof or args.manuscript or any(p.exists() for p in local)):
        with public_archive() as archive:
            blocks = inputs(archive)
        print(f"Public data: {len(blocks)} blocks, 90 launches, 90000 measured frames. No manuscript check.")
    else:
        blocks = verify(args.proof)
    sheet = block_sheet(blocks)
    if args.create_sheet:
        with (HERE / "blocks.csv").open("x", encoding="utf8", newline="") as stream:
            stream.write(sheet)
    else:
        check(sheet == (HERE / "blocks.csv").read_text(encoding="utf8"), "lookup differs")
        print("Verified blocks.csv")
