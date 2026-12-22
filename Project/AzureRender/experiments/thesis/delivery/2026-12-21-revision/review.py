"""按仓库归档复核六章修订稿。检查期间不运行引擎，不写入实验目录。"""
import argparse
import csv
import gzip
import json
import re
import subprocess
import sys
import xml.etree.ElementTree as ET
from hashlib import sha256
from importlib.util import module_from_spec, spec_from_file_location
from io import BytesIO
from pathlib import Path
from statistics import mean, median, variance
from typing import NamedTuple
from zipfile import ZipFile

import pymupdf
from PIL import Image, ImageChops, ImageStat

HERE = Path(__file__).resolve().parent
THESIS = HERE.parents[1]
BASE = HERE.parent / "2026-12-16-review"
DATA = THESIS / "evidence"
NPR = THESIS / "tools/npr_study"
RUN = DATA / "2026-12-20-npr-rehearsal"
STEM = next(Path(name).stem for name in json.loads((BASE/"verification.json").read_bytes())["sha256"]
            if name.endswith(".docx"))
sys.path.insert(0, str(DATA / "2026-12-13-manuscript"))
import trace as prior
from trace import check, compact, content

PAIRS = ("S/T", "D/T", "D/S")
W = "{http://schemas.openxmlformats.org/wordprocessingml/2006/main}"
REL = "{http://schemas.openxmlformats.org/officeDocument/2006/relationships}"


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def read(path):
    data = path.read_bytes()
    return json.loads(gzip.decompress(data) if path.suffix == ".gz" else data)


def rows(path):
    with path.open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f))


def signed(n, digits=2):
    return f"{n:+.{digits}f}".replace("-", "−")


def expect(text, *items):
    for item in items:
        check(compact(item) in compact(text), ("missing", item))


def book(doc):
    return ET.fromstring(doc.read("word/document.xml")).find("{*}body")


def check_footer(page, label, centre=None):
    """按页底坐标识别页码。章首页的正文首行属于章节标题。"""
    words = page.get_text("words")
    bottom = page.rect.height - 76
    footer = [word for word in words if word[1] >= bottom]
    check([word[4] for word in footer] == ([label] if label else []),
          ("footer", page.number + 1, label, [word[4] for word in footer]))
    if label and centre is not None:
        x0, y0, x1, y1 = footer[0][:4]
        check(abs((x0 + x1) / 2 - centre) <= 1.5 and y1 <= page.rect.height - 30,
              ("footer position", page.number + 1, x0, x1))
        check(all(word[3] < y0 for word in words if word[1] < bottom),
              ("footer overlap", page.number + 1))


def section_layout(body, fields, labels):
    """早期审阅稿正文共用一节。独立参考文献版要求六个正文节连续计页。"""
    sections = list(body.iter(W+"sectPr"))
    separate = any(content(p) == "REFERENCES" for p in body.findall("./{*}p"))
    check(len(sections) == (8 if separate else 3), "section count")
    if not separate:
        return {0, 1}, [None] * len(labels)
    refs = dict(fields)
    chapters = [refs.get(f"chapter{number}") for number in range(1, 7)]
    check(all(label in labels[12:] for label in chapters), "chapter labels")
    starts = [labels.index(label) for label in chapters]
    check(starts[0] == 12 and starts == sorted(set(starts)), "chapter order")
    centres = [None] * len(labels)
    for i, (section, start) in enumerate(zip(sections[1:], [1, *starts])):
        number = section.find(W+"pgNumType")
        restart = number.get(W+"start") if number is not None else None
        check(restart == ("1" if i <= 1 else None), ("page restart", i))
        first = section.find(W+"titlePg")
        check(first is not None and first.get(W+"val", "1") in ("1", "true", "on"),
              ("different first page", i))
        size, margins = section.find(W+"pgSz"), section.find(W+"pgMar")
        centre = (int(size.get(W+"w")) + int(margins.get(W+"left")) -
                  int(margins.get(W+"right"))) / 40
        centres[start:] = [centre] * (len(labels) - start)
    return {0, 1, *starts}, centres


def check_footer_parts(doc, body, media):
    """逐节核对 Word 页脚的 PAGE 域、居中方式和空白首页页脚。"""
    for section in list(body.iter(W+"sectPr"))[1:]:
        refs = {ref.get(W+"type"): ref.get(REL+"id") for ref in section.findall(W+"footerReference")}
        check({"default", "first"} <= refs.keys(), "footer references")
        default, first = [ET.fromstring(doc.read("word/"+media[refs[key]]))
                          for key in ("default", "first")]
        check(not content(first) and not list(first.iter(W+"instrText")), "first footer")
        check([instr.text.strip() for instr in default.iter(W+"instrText")] == ["PAGE"], "PAGE field")
        align = default.find("./{*}p/{*}pPr/{*}jc")
        check(align is not None and align.get(W+"val") == "center", "Word footer alignment")


def navigation(pdf, body, rels):
    labels = ["", "i", "ii", "iii", "iv", "v", "vi", "vii", "viii", "ix", "x", "xi"]
    labels.extend(str(i) for i in range(1, len(pdf) - 11))
    targets = set()
    jumps, fields = [], []
    marks = {}
    for node in body.findall("./{*}p"):
        for mark in node.findall("./{*}bookmarkStart"):
            marks[mark.get(W+"name")] = content(node)
        for instr in node.findall(".//{*}instrText"):
            if "PAGEREF" in instr.text:
                fields.append((instr.text.split()[1], node.findall(".//{*}t")[-1].text))
    hidden, centres = section_layout(body, fields, labels)
    separate = len(hidden) == 8
    for i, page in enumerate(pdf):
        text = page.get_text().strip()
        check(len(text) > 40, ("page content", i+1))
        check_footer(page, "" if i in hidden else labels[i], centres[i])
        check(not re.search(r"Error!|错误!|�", text), ("field or encoding", i+1))
        layout = page.get_textpage()
        for link in page.get_links():
            if "uri" in link:
                targets.add(link["uri"])
            if link["kind"] == pymupdf.LINK_GOTO:
                label = page.get_textbox(link["from"], textpage=layout).strip(" .\r\n")
                target = link["page"]
                check(0 <= target < len(pdf) and label == labels[target], ("page link", i+1, label))
                jumps.append(label)
    check(len(fields) == len(jumps) == (104 if separate else 102), "navigation count")
    check([v for _, v in fields] == jumps, "Word/PDF page targets")
    if separate:
        check(len(dict(fields)) == len(fields) and {"refs", "scheduleCheck", "scheduleTests", "turnitin"}
              <= dict(fields).keys(), "appendix targets")
        check(marks["refs"] == "REFERENCES" and marks["scheduleCheck"].startswith("APPENDIX A")
              and marks["turnitin"].startswith("APPENDIX B"), "references and appendices")
    for key, label in fields:
        if (key.startswith(("sec", "chapter")) or re.match(r"^(Table|Figure) ", marks[key])
                or key in ("refs", "scheduleCheck", "turnitin")):
            expect(pdf[labels.index(label)].get_text(), marks[key])
    external = {r.get("Target") for r in rels if r.get("TargetMode") == "External"}
    check(targets == external and len(external) == 33, ("references", targets ^ external))
    return len(fields), len(targets)


def schedule_table():
    """由冻结原始测量重新计算表 A.1 的 32 项概率。"""
    folder = DATA/"2026-12-22-schedule"
    spec = spec_from_file_location("schedule_resample", folder/"resample.py")
    module = module_from_spec(spec)
    spec.loader.exec_module(module)
    result = module.calculate()
    check(result == read(folder/"results.json"), "schedule resampling")
    tests = {(r["device"], r["outcome"], r["contrast"]): r for r in result["tests"]}
    check(len(tests) == 32 and not any(r["thresholdChanged"] for r in tests.values()), "schedule tests")
    table = [["Device", "Outcome", "Overall", "S − T", "D − T", "D − S"]]
    for device, label in prior.DEVICES.items():
        for metric in prior.METRICS:
            table.append([label, metric, *(prior.display_p(tests[device, metric, key]["constrainedHolm"])
                                           for key in ("all", "S-T", "D-T", "D-S"))])
    return table


def check_schedule_table(rows, expected):
    check(len(rows) == len(expected) == 9, "Table A.1 row count")
    for n, (row, correct) in enumerate(zip(rows, expected)):
        check(row == correct, ("Table A.1", n, row, correct))


def check_pdf(doc, pdf, source):
    """确认题名、目标和问题，逐页定位图表并检查 Word 导出后的内容。"""
    body = book(doc)
    paras = body.findall("./{*}p")
    rels = ET.fromstring(doc.read("word/_rels/document.xml.rels"))
    media = {r.get("Id"): r.get("Target") for r in rels}
    links, urls = navigation(pdf, body, rels)
    with ZipFile(source) as old:
        original = book(old).findall("./{*}p")
        for i in [*range(26), 27, 148, 149, 150, 152, 153, 154, 425, 426]:
            check(any(content(p) == content(original[i]) for p in paras), ("original paragraph", i))
    separate = any(content(p) == "REFERENCES" for p in paras)
    if separate:
        check_footer_parts(doc, body, media)
    cuts = [i for i, p in enumerate(paras) if content(p).startswith(("CHAPTER ", "APPENDIX "))
            or content(p) == "REFERENCES"]
    check(len(cuts) == (9 if separate else 8), "chapter boundaries")
    check(all(content(paras[cuts[i]]).startswith("CHAPTER "+str(i+1)) for i in range(6)),
          "chapter sequence")
    words = [sum(len(content(p).split()) for p in paras[a:b] if p.find("./{*}pPr/{*}pStyle") is None)
             for a, b in zip(cuts[:6], cuts[1:7])]
    abstract = content(paras[26])
    expect(pdf[6].get_text(), abstract)
    check(10000 <= sum(words) <= 30000 and len(abstract.split()) <= 200, "length")
    refs = [content(p) for p in paras[cuts[6]+1:cuts[7]] if content(p)]
    check(len(refs) == 37, "references")
    pages = {i-11: compact(page.get_text()) for i, page in enumerate(pdf) if i >= 12}
    tables, positions = {}, {"Table": {}, "Figure": {}}
    used_images = {}
    for i, node in enumerate(body):
        style = node.find("./{*}pPr/{*}pStyle")
        if style is None or style.get(W+"val") != "ThesisCaption":
            continue
        caption = content(node)
        kind, num = re.match(r"^(Table|Figure) ([1-6A]\.\d+)\. ", caption).groups()
        matches = [k for k, page in pages.items() if compact(caption) in page]
        check(len(matches) == 1 and num not in positions[kind], ("caption", caption, matches))
        page = matches[0]
        positions[kind][num] = page
        if kind == "Table":
            table = body[i+1]
            check(table.tag == W+"tbl", caption)
            expect(pages[page], caption+content(table))
            tables[num] = [[content(c) for c in row.findall("./{*}tc")] for row in table.findall("./{*}tr")]
        else:
            key = body[i-1].find(".//{*}blip").get(REL+"embed")
            bitmap = sorted(pdf[page+11].get_image_info(xrefs=True), key=lambda x:x["bbox"][1])
            image = bitmap[used_images.get(page, 0)]
            used_images[page] = used_images.get(page, 0)+1
            source_rgb = Image.open(BytesIO(doc.read("word/"+media[key]))).convert("RGB")
            actual = Image.open(BytesIO(pdf.extract_image(image["xref"])["image"])).convert("RGB")
            aligned = source_rgb.resize(actual.size, Image.Resampling.LANCZOS)
            error = mean(ImageStat.Stat(ImageChops.difference(aligned, actual)).mean)
            check(error < 1.0, ("figure export", num, error))
    check(len(tables) == (22 if separate else 21) and len(positions["Figure"]) == 14,
          "table/figure count")
    info = dict(pages=len(pdf), chapterWords=words, bodyWords=sum(words), abstractWords=len(abstract.split()),
                navigationLinks=links, referenceURLs=urls, references=len(refs), pageMap=positions)
    if separate:
        check("A.1" in tables, "schedule appendix")
        check_schedule_table(tables["A.1"], schedule_table())
        info.update(scheduleRows=len(tables["A.1"])-1, scheduleComparisons=32, chapterOpeningNumbersHidden=6,
                    centredPageNumbers=len(pdf)-8)
    return tables, "".join(pages.values()), abstract, info


class Run(NamedTuple):
    gpu_ms: float
    cpu_us: float
    early_ms: float
    late_ms: float
    variance: float

    @property
    def cv(self):
        return self.variance**.5 / self.gpu_ms


def original_pairs(z, blocks):
    """沿用已核验的正式排程和整段统计，从同一归档取首尾各 200 帧。"""
    accepted = json.loads(z.read("frozen/formal-index.json"))["accepted"]
    files = {(row["block"], row["path"]): row["raw"] for row in accepted}
    result = {}
    for block in blocks:
        sample = {}
        for path in block.order:
            i = prior.PATHS.index(path)
            times = json.loads(gzip.decompress(z.read("frozen/"+files[block.number, path])))["gpuMs"]
            gpu, _, cpu, var = block.runs[i]
            sample["TSD"[i]] = Run(gpu, 1000*cpu, mean(times[:200]), mean(times[-200:]), var)
        task = tuple(block.load.replace("p ", " ").split())
        result[block.device, block.number] = task, sample
    return result


def mobile_pairs():
    """从每个正式进程的原始时间列计算统计量，试运行单列。"""
    folder = DATA / "2026-12-19-pixel7"
    sample = {}
    for block in read(folder/"index.json"):
        number = block["block"]
        check(block["accepted"] and number not in sample and len(block["runs"]) == 3, number)
        runs = {}
        images, tasks = set(), set()
        for launch in block["runs"]:
            raw = gzip.decompress((folder/launch["raw"]).read_bytes())
            record = json.loads(raw)
            check(launch["accepted"] and sha256(raw).hexdigest() == launch["sha256"], launch["raw"])
            check(record["path"] == launch["path"], launch["raw"])
            images.add(launch["image"])
            tasks.add((str(record["height"]), record["complexity"]))
            gpu, cpu = record["gpuMs"], record["cpuRecordingMs"]
            check(len(gpu) == len(cpu) == 1000, launch["raw"])
            runs[dict(zip(prior.PATHS, "TSD"))[launch["path"]]] = Run(
                mean(gpu), mean(cpu)*1000, mean(gpu[:200]), mean(gpu[-200:]), variance(gpu))
        check(len(images) == len(tasks) == 1 and len(runs) == 3, number)
        sample[number] = (tasks.pop(), runs)
    check(len(sample) == 20, "Pixel 7 block count")
    return sample


def check_pairs(pairs, original, phone):
    """逐行核对三种设备的区组、执行顺序、时间差、窗口和离散程度。"""
    series = {**original, **{("pixel7", n): item for n, item in phone.items()}}
    expected = {(dev, n, pair) for dev, n in series for pair in PAIRS}
    check(len(expected) == len(pairs) == 150, "sphere observations")
    widths = {"1080": "1920", "1440": "2560"}
    for row in pairs:
        key = row["device"], int(row["block"]), row["comparison"]
        check(key in expected, ("unexpected or repeated contrast", key))
        expected.remove(key)
        (height, mesh), sample = series[key[:2]]
        a, b = key[2].split("/")
        order = "".join(sample)
        x, y = sample[a], sample[b]
        early = 100*(x.early_ms/y.early_ms-1)
        late = 100*(x.late_ms/y.late_ms-1)
        labels = dict(width=widths[height], height=height, mesh=mesh, order=order,
                      numeratorFirst=order.index(a) < order.index(b), signReversed=early*late < 0,
                      lowerVariance=x.variance < y.variance, lowerCv=x.cv < y.cv)
        for field, value in labels.items():
            check(row[field] == str(value), (key, field))
        values = dict(gpuMs=x.gpu_ms-y.gpu_ms, gpuPercent=100*(x.gpu_ms/y.gpu_ms-1),
                      firstPercent=early, lastPercent=late, cpuUs=x.cpu_us-y.cpu_us)
        for field, value in values.items():
            check(abs(value-float(row[field])) < 1e-8, (key, field))

    results = {}
    for dev, count in (("pixel6", 14), ("rtx4060", 16), ("pixel7", 20)):
        runs = [group for (device, _), (_, group) in series.items() if device == dev]
        check(len(runs) == count, (dev, "blocks"))
        summary = {"drift": sum(abs(r.late_ms/r.early_ms-1) > .1 for g in runs for r in g.values())}
        for pair in PAIRS:
            a, b = pair.split("/")
            matched = [(g[a], g[b]) for g in runs]
            summary[pair] = dict(
                gpuMs=signed(median(x.gpu_ms-y.gpu_ms for x, y in matched), 3),
                variance=sum(x.variance < y.variance for x, y in matched),
                cv=sum(x.cv < y.cv for x, y in matched),
                flips=sum((x.early_ms-y.early_ms)*(x.late_ms-y.late_ms) < 0 for x, y in matched))
        results[dev] = summary
    coarse = [g for (dev, _), (task, g) in original.items()
              if dev == "pixel6" and task == ("1080", "low")]
    check(len(coarse) == 3, "1080p low repetitions")
    s, d = (median(g[path].gpu_ms for g in coarse) for path in "SD")
    results["pixel6"]["coarse1080GapMs"] = f"{abs(s-d):.3f}"
    return results


def check_sphere(tables, text, abstract, blocks, original_images, original=None):
    check(tables["4.12"][0][2:] == ["S/T (%)", "D/T (%)", "D/S (%)", "D − S (µs)"],
          "GPU percentages vs CPU recording differences")
    source = mobile_pairs()
    pairs = rows(DATA/"2026-12-20-review/pairs.csv")
    baseline = {b.number: b for b in blocks}
    check(len(baseline) == 30, "original blocks")
    if original is None:
        with prior.public_archive() as z:
            original = original_pairs(z, blocks)
    values = check_pairs(pairs, original, source)
    check(values["pixel7"]["D/T"]["gpuMs"] == "+0.571" and
          values["pixel6"]["coarse1080GapMs"] == "0.018", "unrounded changes")

    def by_pair(dev, subset=None):
        return [[r for r in pairs if r["device"] == dev and r["comparison"] == c and
                 (subset is None or int(r["block"]) in subset)] for c in PAIRS]

    def medians(groups):
        return [signed(median(float(r["gpuPercent"]) for r in g)) for g in groups]

    by_load = []
    for name in prior.LOADS:
        task = tuple(name.replace("p ", " ").split())
        subset = [n for n, (load, _) in source.items() if load == task]
        check(len(subset) == 5, task)
        times = [f"{median(source[n][1][k].gpu_ms for n in subset):.3f}" for k in "TSD"]
        by_load.append([name, *times, *medians(by_pair("pixel7", subset))])
    prior.compare_cells("4.11", tables["4.11"][1:], by_load)
    common = [n for n, x in baseline.items() if x.device == "pixel6"]
    followup = read(DATA/"2026-12-19-pixel7/index.json")
    images = {x["block"]: x["runs"][0]["image"] for x in followup}
    for n in common:
        check(original_images[n] == images[n], ("image mismatch", n))
        task, sample = source[n]
        check(task[0]+"p "+task[1] == baseline[n].load and
              tuple(prior.PATHS["TSD".index(k)] for k in sample) == tuple(baseline[n].order), ("match", n))
    across = []
    for label, dev, ids in [("Pixel 6","pixel6",None), ("Pixel 7","pixel7",None),
                            ("Pixel 7 matched","pixel7",common), ("RTX 4060","rtx4060",None)]:
        groups = by_pair(dev, ids)
        result = medians(groups)
        cpu = median(float(r["cpuUs"]) for r in groups[2])
        across.append([label, str(len(groups[0])), *result, signed(cpu)])
        if ids is None:
            expect(abstract, *(x+"%" for x in result[:2]))
    prior.compare_cells("4.12", tables["4.12"][1:], across)
    check(values["pixel7"]["D/S"]["flips"] == 9 and len(common) == 14, "window sensitivity")
    if text is not None:
        expect(text, "Nine lines crossed zero", "U = 89", "adjusted p = .3549", "2/35", "2/70",
               ".0125", "31 of 60 Pixel 7", "−55.16%", "14 Pixel 6 blocks", "12 of 14 Pixel 6")


def check_archives(archive):
    fixed = DATA/"2026-12-20-npr-blocks"
    switch = DATA/"2026-12-20-npr-switches"
    counters = DATA/"2026-12-20-npr-counters"
    live = DATA/"2026-12-20-npr-live"
    for script, args in [("fixed_results", [fixed]), ("switch_results", [switch]),
                         ("counter_results", [counters]), ("live_review", [live]),
                         ("rehearsal", ["audit", archive])]:
        subprocess.run([sys.executable, "-B", NPR/(script+".py"), *args], check=True,
                       stdout=subprocess.DEVNULL)

def check_collection(plan, pause, cache):
    """区分计划中的重试条件、实际暂停以及独立查询的缓存容量。"""
    check(plan["gates"]["retry"] == (
        "Preserve rejected observations. Retry one entire block for a thermal gate after recovery. "
        "Stop for repeated thermal gate or other failure."), "thermal retry rule")
    check(pause["reason"] == "user-requested device pause" and
          pause["pausedUtc"].startswith("2026-11-12T") and
          (pause["completedBlocks"], pause["acceptedRuns"], pause["rejectedBlocks"]) == (30, 90, 0),
          "pause record")
    laptop = plan["devices"]["rtx4060"]
    check(plan["devices"]["pixel6"]["deviceName"] == "Mali-G78" and
          laptop["deviceName"] == cache["name"] == "NVIDIA GeForce RTX 4060 Laptop GPU",
          "device identity")
    # 此处只对比 NVIDIA 的冻结驱动编码和独立查询所得的显示版本。
    check(laptop["driverVersion"] == (592 << 22 | 82 << 14) and
          cache["driverInventory"] == cache["name"] + ", 595.79" and
          cache["purpose"] == "Capacity only. Separate from Vulkan timings.", "cache provenance")
    check(cache["L2Bytes"] == 32 * 2**20, "L2 capacity")
    expected = []
    for width, height in [(1920, 1080), (2560, 1440)]:
        rgba = width * height * 4 / 2**20
        expected.append(dict(width=width, height=height, albedo=rgba, packed=2*rgba, toon=rgba,
                             threeImages=4*rgba, fiveImages=6*rgba))
    check(cache["MiB"] == expected, "uncompressed image sizes")


def check_counter_table(table, report):
    """按九份重放记录逐项核对表 4.13。片元调用数是绘制总量。"""
    stages = (("main", "Main materials"), ("lighting", "Lighting"),
              ("outline", "Outline"), ("aa", "Spatial AA"))
    fields = ("events", "IAPrimitives", "VSInvocations", "PSInvocations")
    check(len(table) == 5 and table[0] == ["Stage", "Draws", "Primitives", "Vertex calls", "Fragment calls"]
          and [row[0] for row in table[1:]] == [name for _, name in stages], "Table 4.13 labels")
    check(len(report["attempts"]) == 3, "three replay rounds")
    for attempt in report["attempts"]:
        check(set(attempt) == {"traditional", "subpasses", "dynamic"}, "three replay paths")
        for replay in attempt.values():
            for i, (part, _) in enumerate(stages, 1):
                group = replay["groups"][part]
                check(report["equalAcrossReplays"][part] is True, ("replay mismatch", part))
                if part != "main":
                    check(group["events"] == 1 and group["PSInvocations"] == 1920*1080,
                          ("full-screen draw total", part))
                values = [f"{group[key]:,}" for key in fields]
                check(table[i][1:] == values, (part, values))
            check(replay["byteSamples"] == {"dram__bytes_read.sum": 0, "dram__bytes_write.sum": 0},
                  "DRAM sample counts")


def editor_tables(tables, text, abstract, archive):
    fixed = DATA/"2026-12-20-npr-blocks"
    switch = DATA/"2026-12-20-npr-switches"
    counters = DATA/"2026-12-20-npr-counters"
    live = DATA/"2026-12-20-npr-live"
    check(tables["4.14"][0][2:] == ["Local (ms)", "Lower", "Frame (ms)", "CPU (µs)"],
          "local vs whole-frame timing and units")
    check(tables["4.15"][0][2:] == ["GPU P95", "Host P95", "Host max", ">33.33 ms"],
          "GPU time vs host interval")
    traces = read(live/"vulkan.json.gz")["replay"]["traces"]
    check(len(traces) == 3, "character traces")
    events = [{521:"vkCmdEndRenderPass", 522:"vkCmdBeginRenderPass"},
              {521:"vkCmdNextSubpass"}, {524:"vkCmdPipelineBarrier"}]
    for path, rec, calls, row in zip("TSD", traces, events, tables["3.4"][1:], strict=True):
        check(len(rec["draws"]) == 121 and row[0] == path, "character draws")
        for key, call in calls.items():
            check([key,call] in rec["operations"] and str(key) in row[1], (path, call))
        check(row[2:] == [str(s["event"]) for s in rec["stages"]], ("capture", path))
    for stage in range(3):
        check(len({item["stages"][stage]["pixelsSha256"] for item in traces}) == 1, stage)
    images = read(live/"visuals.json.gz")
    check(images["matrix"]["outlineChangedPixels"] == 73581 and len(images["matrix"]["cases"]) == 12,
          "outline or views")
    history = read(live/"validation.json.gz")
    failures = {k:sum(f["changed"] > 0 for f in v["frames"]) for k, v in history.items()}
    check(failures["valid"] == 10 and sum(failures.values()) == 10, "validation history")
    check(max(f["changed"] for f in history["valid"]["frames"]) == 18, "changed pixels")
    if text is not None:
        expect(text, "73,581 pixels", "ten of the first 40 frames", "18 pixels", "unresolved")

    report = read(counters/"summary.json")
    check_counter_table(tables["4.13"], report)
    if text is not None:
        expect(text, f"{report['deltaMiB']:.2f} MiB", "returned no samples")

    timing = []
    for label, path, keys, count in [
        ("Fresh process", fixed/"contrasts.csv", ["localGpu","frameGpu","cpuRecording"], 12),
        ("Interleaved", switch/"pairs.csv", ["localGpuMs","frameGpuMs","cpuUs"], 6)
    ]:
        sample = rows(path)
        for pair in PAIRS:
            group = [r for r in sample if r["contrast"] == pair]
            check(len(group) == count, (label,pair))
            local, frame, cpu = [[float(r[k+"_delta"]) for r in group] for k in keys]
            less = sum(x < 0 for x in local)
            timing.append([label, pair.replace("/", " − "), signed(median(local),4), f"{less}/{count}",
                           signed(median(frame),4), signed(median(cpu))])
            if pair == "D/S":
                check(sum(x < 0 for x in frame) == (7 if label == "Fresh process" else 3),
                      (label, "whole-frame direction"))
                if text is not None:
                    expect(text, signed(median(local),4).lstrip("+")+" ms", signed(min(local),4), signed(max(local),4))
                expect(abstract, f"{abs(median(local)):.4f} ms")
    prior.compare_cells("4.14", tables["4.14"][1:], timing)
    for path in "TSD":
        group = [r for r in rows(fixed/"runs.csv") if r["role"] != "reference" and r["path"] == path]
        check(len(group) == 12, ("reference exclusion", path))
        share = median(100*float(r["localGpu_mean"])/float(r["frameGpu_mean"]) for r in group)
        if text is not None:
            expect(text, f"{share:.2f}%")
    measured = read(archive/"results.json")
    incomplete = read(archive/"incomplete.json")["02"]["launch-live"]["scheduled"]
    check(incomplete["state"] == "budget-stopped", "incomplete rehearsal")
    if text is not None:
        expect(text, f"{incomplete['run_seconds']:.2f} s", "no complete frame report")
    rehearsal = []
    check(set(measured) == {"01","03"}, "monitored batches")
    for batch in sorted(measured):
        for mode, name in [("launch-live","Ordinary"), ("launch-screen","Query")]:
            record = measured[batch][mode]
            host = record["host"]
            check(record["monitor"]["isolated"] == (batch == "03"), "rehearsal selection")
            check(host["count"] == 7199 and record["presses"] == 126, "rehearsal completeness")
            rehearsal.append([batch,name,f"{record['gpu']['p95Ms']:.2f}",f"{host['p95Ms']:.2f}",
                              f"{host['maxMs']:,.2f}",str(host["over33_33ms"])])
    prior.compare_cells("4.15", tables["4.15"][1:], rehearsal)
    isolated = measured["03"]["launch-live"]
    output = measured["03"]["launch-screen"]["output"]
    if text is not None:
        expect(text, f"{isolated['maximumPathMs']:.2f} ms", f"{isolated['maximumSceneMs']:.2f} ms",
               f"{output['zeroCount']} zero", f"{output['adjacent']['count']:,} intervals",
               f"{output['adjacent']['p95Ms']:.2f} ms", f"{output['adjacent']['maxMs']:.2f} ms")
    return {name:digest(archive/name) for name in ("plan.json","results.json","incomplete.json")}


def verify_data(z, tables, text, abstract, archive):
    blocks = prior.inputs(z)
    check_collection(json.loads(z.read("frozen/formal-plan.json")),
                     json.loads(z.read("frozen/pause-checkpoint.json")),
                     read(HERE.parent/"2026-12-13-revised/cache_info.json"))
    original_images = {x["block"]: x["imageSha256"] for x in
                       json.loads(z.read("frozen/formal-index.json"))["accepted"]}
    prior.check_capture(z, tables["3.1"][1:])
    expected = prior.tables_from_runs(blocks)
    for number, data in expected.items():
        prior.compare_cells(number, tables[number][1:], data)
    check_sphere(tables, text, abstract, blocks, original_images, original_pairs(z, blocks))
    check_archives(archive)
    hashes = editor_tables(tables, text, abstract, archive)
    return dict(rehearsal=hashes, originalDataRows=sum(map(len, expected.values())),
                addedDataRows=sum(len(tables[n])-1 for n in ["3.4","4.11","4.12","4.13","4.14","4.15"]),
                sphereBlocks=dict(pixel6=14, rtx4060=16, pixel7=20), editorBlocks=12, editorLaunchPairs=6)


def published():
    data = read(HERE/"review-data.json")
    check(data["measurementsSha256"] == prior.PUBLIC_SHA256, "measurements source")
    check(set(data["tables"]) == {"3.1", "3.4", *(f"4.{i}" for i in range(1, 16))}, "public tables")
    check(len(data["abstractMetrics"]) == 8, "abstract metric count")
    return data["tables"], " ".join(data["abstractMetrics"])


def verify_public(archive=RUN):
    tables, metrics = published()
    with prior.public_archive() as z:
        result = verify_data(z, tables, None, metrics, archive)
    record = read(HERE/"verification.json")
    for key, value in result.items():
        check(value == record[key], ("public data", key))
    return result


def verify(directory=HERE, archive=RUN):
    original = read(BASE/"verification.json")
    for filename, value in original["sha256"].items():
        check(digest(BASE/filename) == value, "base manuscript changed")
    check(digest(prior.ARCHIVE) == original["sourceSha256"], "source archive")
    word, paper = (directory/(STEM+ext) for ext in (".docx",".pdf"))
    before = {p.name:digest(p) for p in [word, paper]}
    with ZipFile(word) as doc, pymupdf.open(paper) as pdf:
        tables, text, abstract, info = check_pdf(doc, pdf, BASE/word.name)
    with ZipFile(prior.ARCHIVE) as z:
        data = verify_data(z, tables, text, abstract, archive)
    check(before == {p.name:digest(p) for p in [word, paper]}, "manuscript changed during review")
    return dict(sha256=before, base=original["sha256"], sourceSha256=original["sourceSha256"],
                **info, **data, newMeasurements=0, status="unsigned, Turnitin report pending")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rehearsal", type=Path, default=RUN)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--directory", type=Path, help="核验指定目录的完整 Word 与 PDF")
    mode.add_argument("--public", action="store_true", help="仅核验匿名测量和数值表")
    mode.add_argument("--manuscript", action="store_true", help="必须核验本地完整文稿")
    parser.add_argument("--record", action="store_true", help="只为新副本首次创建核验记录")
    args = parser.parse_args()
    if args.public and args.record:
        parser.error("--record requires a manuscript")
    if args.public or not (args.directory or args.manuscript or args.record or
                           any((HERE/(STEM+ext)).exists() for ext in (".docx", ".pdf"))):
        result = verify_public(args.rehearsal)
        print("Public data:", result["originalDataRows"]+result["addedDataRows"],
              "data rows, 50 sphere blocks, 12 character blocks, 6 interleaved launches. No manuscript check.")
        sys.exit(0)
    directory = args.directory or HERE
    result = verify(directory, args.rehearsal)
    manifest = directory/"verification.json"
    if args.record:
        with manifest.open("x", encoding="utf-8", newline="\n") as out:
            json.dump(result, out, indent=2)
            out.write("\n")
    else:
        check(result == read(manifest), "manifest mismatch")
    print("Verified", result["pages"], "pages,", result["originalDataRows"]+result["addedDataRows"],
          "data rows,", result["bodyWords"], "body words,", result["abstractWords"], "abstract words")
    if "scheduleRows" in result:
        print("Appendix A:", result["scheduleRows"], "rows,", result["scheduleComparisons"],
              "adjusted probabilities.", result["navigationLinks"], "internal links,",
              result["centredPageNumbers"], "centred page numbers.")
