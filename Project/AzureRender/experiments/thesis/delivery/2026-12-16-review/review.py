"""Offline review for the 30-block thesis. No network, hardware or Word access."""
from hashlib import sha256
from math import sqrt
from pathlib import Path
from statistics import median
from zipfile import ZipFile
import argparse
import gzip
import json
import re
import sys
import xml.etree.ElementTree as ET
import pymupdf

HERE = Path(__file__).resolve().parent
BASE = HERE.parents[1] / "evidence/2026-12-13-manuscript"
sys.path.insert(0, str(BASE))
import trace as evidence
from trace import check

STEM = "DMT2309242_FYP2_Thesis"
BASELINE = HERE.parent / "2026-12-13-proof/verification.json"


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def coefficient(run):
    check(run[0] > 0 and run[3] >= 0, "invalid time or variance")
    return sqrt(run[3]) / run[0]


def relative_spread(blocks):
    result = {}
    for device in evidence.DEVICES:
        sample = [b for b in blocks if b.device == device]
        result[device] = {}
        for k in (1, 2):
            delta = {b.number: coefficient(b.runs[k])-coefficient(b.runs[0]) for b in sample}
            result[device][evidence.PATHS[k]] = {
                "lower": sum(d < 0 for d in delta.values()), "total": len(delta),
                "exceptions": [n for n, d in delta.items() if d >= 0],
                "medianDeltaPercentagePoints": round(100 * median(delta.values()), 6)}
    return result


def verify_claims(text, blocks, versions):
    stats = relative_spread(blocks)
    phone, laptop = [list(group.values()) for group in stats.values()]
    check(phone[0]['lower'] == phone[1]['lower'], "phone CV counts differ")
    count = lambda item: f"{item['lower']} of {item['total']}"
    by_id = {b.number: b for b in blocks}
    case = by_id[29]
    check(case.load == "1080p high" and case.device == "pixel6", "case 29")
    check(all(case.runs[k][0] > case.runs[0][0] and case.runs[k][3] < case.runs[0][3]
              for k in (1, 2)), "counterexample 29")
    a, b = by_id[18], by_id[28]
    check(a.load == b.load == "1440p low" and a.device == b.device == "pixel6", "order loads")
    check(a.order.index("drlr") < a.order.index("subpasses") and
          b.order.index("drlr") > b.order.index("subpasses"), "order cases")
    subset = [r for r in blocks if r.device == 'pixel6' and r.load == '1080p low']
    check(len(subset) == 3 and all(r.order.index("drlr") < r.order.index("subpasses")
                                    for r in subset), "coarse mesh imbalance")
    means = [f"{r[0]:.3f}" for r in case.runs]
    variances = [f"{r[3]:.3f}" for r in case.runs]
    t = evidence.tables_from_runs(blocks)
    ratios = t["4.7"]
    cpu = median((r.runs[2][2]-r.runs[1][2])*1000 for r in blocks if r.device == 'pixel6')
    phrases = {
        "abstract": ["30 of 40 planned blocks",
                     f"{ratios[0][1]}% for subpasses and {ratios[1][1]}% for DRLR",
                     f"{ratios[0][2]}% and {ratios[1][2]}% on the laptop",
                     f"{ratios[2][1]}% and added {cpu:.2f} µs"],
        18: [f"Vulkan {v}" for v in versions] + [
             f"All {len(versions['1.4.305'])} phone and {len(versions['1.4.325'])} laptop DRLR runs"],
        38: [f"from {means[0]} ms to {means[1]} ms with subpasses and {means[2]} ms with DRLR",
             f"from {variances[0]} ms² to {variances[1]} and {variances[2]} ms²",
             f"lower coefficient of variation than conventional rendering in {count(phone[0])} phone blocks",
             f"{count(laptop[0])} for subpasses and {count(laptop[1])} for DRLR"],
        39: [f"block 18 and took {a.percent(2, 1):.2f}% longer",
             f"block 28 it followed subpasses and took {-b.percent(2, 1):.2f}% less time"],
    }
    for page, items in phrases.items():
        for phrase in items:
            check(phrase in text[page], (page, phrase))
    return stats, sum(map(len, phrases.values()))


def navigation(pdf):
    labels = ["", "i", "ii", "iii", "iv", "v", "vi", "vii", "viii", "ix", "x", "xi"]
    labels.extend(str(n) for n in range(1, 51))
    check(len(pdf) == len(labels), "page count")
    targets, visited = set(), 0
    for i, page in enumerate(pdf):
        text = page.get_text().strip()
        check(len(text) > 40, ("blank", i+1))
        if i >= 2:
            check(text.split()[0] == labels[i], ("footer", i+1))
        if 7 <= i <= 10:
            layout = page.get_textpage()
            for link in page.get_links():
                label = page.get_textbox(link["from"], textpage=layout).strip(" .\r\n")
                check(link.get("page", -1) >= 0 and label == labels[link["page"]], ("link", i+1, label))
                visited += 1
        for link in page.get_links():
            if "uri" in link:
                targets.add(link["uri"])
    check(visited == 84 and len(targets) == 31, "navigation")
    check("Wilcoxon, F. (1945)" in pdf[60].get_text() and
          "APPENDIX B" in pdf[61].get_text(), "appendices")
    return visited, targets


def document_counts(doc, pdf, targets):
    body = ET.fromstring(doc.read("word/document.xml")).find("{*}body")
    paras = body.findall("./{*}p")
    content = evidence.content
    boundaries = [i for i, para in enumerate(paras) if content(para).startswith(("CHAPTER ", "APPENDIX "))]
    check(len(boundaries) == 8, "chapters")
    counts = [sum(len(content(p).split()) for p in paras[a:b] if p.find("./{*}pPr/{*}pStyle") is None)
              for a, b in zip(boundaries[:6], boundaries[1:7])]
    abstract = content(paras[26])
    check(evidence.compact(abstract) in evidence.compact(pdf[6].get_text()), "abstract differs")
    check(10000 <= sum(counts) <= 30000 and len(abstract.split()) <= 200, "word limits")
    refs = [content(p) for p in paras[boundaries[6]+1:boundaries[7]] if content(p)]
    check(len(refs) == 32, "reference count")
    links = {el.attrib["Target"] for el in ET.fromstring(doc.read("word/_rels/document.xml.rels"))
             if el.get("TargetMode") == "External"}
    check(links == targets, ("URL mismatch", links ^ targets))
    return counts, len(abstract.split())


def review():
    original = json.loads(BASELINE.read_bytes())
    source = evidence.ARCHIVE
    check(digest(source) == original["originalEvidenceSha256"], "source archive")
    paths = [HERE / (STEM + ext) for ext in (".docx", ".pdf")]
    hashes = {p.name: digest(p) for p in paths}
    with ZipFile(paths[0]) as doc, pymupdf.open(paths[1]) as pdf:
        links, targets = navigation(pdf)
        counts, abstract = document_counts(doc, pdf, targets)
        tables = evidence.compare_documents(doc, pdf)
        text = {n: " ".join(pdf[n+11].get_text().split()) for n in range(1, 51)}
        text["abstract"] = " ".join(pdf[6].get_text().split())
    with ZipFile(source) as z:
        blocks = evidence.inputs(z)
        evidence.check_capture(z, tables["3.1"][1:])
        versions = {}
        for row in json.loads(z.read("frozen/formal-index.json"))["accepted"]:
            if row["path"] == "drlr":
                data = json.loads(gzip.decompress(z.read("frozen/" + row["raw"])))
                v = data["apiVersion"]
                version = f"{v >> 22 & 127}.{v >> 12 & 1023}.{v & 4095}"
                check(version == {"pixel6":"1.4.305", "rtx4060":"1.4.325"}[row["device"]], "Vulkan")
                versions.setdefault(version, []).append(row["block"])
    expected = evidence.tables_from_runs(blocks)
    for number, rows in expected.items():
        evidence.compare_cells(number, tables[number][1:], rows)
    evidence.check_passages(text, blocks, proof=True)
    cv, extra = verify_claims(text, blocks, versions)
    check(hashes == {p.name: digest(p) for p in paths}, "files changed during check")
    return dict(sourceSha256=original["originalEvidenceSha256"], sha256=hashes, bodyWords=sum(counts),
                chapterWords=counts, abstractWords=abstract, navigationLinks=links,
                referenceURLs=len(targets), pages=62, figures=10, tables=15, references=32,
                dataRows=sum(map(len, expected.values())), additionalChecks=extra, drlrBlocks=versions,
                exploratoryCV=cv, status="unsigned, Turnitin report pending", newMeasurements=0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--record", action="store_true", help="create the initial verified manifest once")
    args = parser.parse_args()
    result = review()
    manifest = HERE / "verification.json"
    if args.record:
        with manifest.open("x", encoding="utf-8") as output:
            json.dump(result, output, indent=2)
            output.write("\n")
    else:
        check(json.loads(manifest.read_bytes()) == result, "manifest differs")
    print("Verified", result["dataRows"], "rows,", result["additionalChecks"], "additional passages")
