"""从已核验的本地原件导出匿名测量和数值表。仅写入新目录。"""
import argparse
from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

import review
from review import HERE, STEM, prior, check


def encode(value):
    return (json.dumps(value, ensure_ascii=False, indent=2) + "\n").encode()


def select(row, keys):
    return {key: row[key] for key in keys.split()}


def measurements(source):
    """只导出球体实验的复算输入。抓帧仅保留 Vulkan 命令名。"""
    with ZipFile(source) as original:
        prior.inputs(original)
        files = {name: original.read(name) for name in (
            "frozen/formal-plan.json", "frozen/pause-checkpoint.json",
            "expected/runs.csv", "expected/block_contrasts.csv",
            "experiments/thesis/src/benchmark.cpp",
        )}
        pilot = json.loads(original.read("frozen/pilot-index.json"))
        files["frozen/pilot-index.json"] = encode({"cases": [
            select(row, "device width complexity path imageSha256") for row in pilot["cases"]
        ]})
        index = json.loads(original.read("frozen/formal-index.json"))
        accepted = []
        for row in index["accepted"]:
            key = row["raw"]
            check(re.fullmatch(r"formal/[\w-]+\.json\.gz", key, re.ASCII), "raw name")
            name = "frozen/" + key
            check(name not in files, "duplicate launch")
            files[name] = original.read(name)
            accepted.append(select(row, "block device width height complexity repeat path position "
                                        "startedUtc deviceName raw rawSha256 imageSha256"))
        files["frozen/formal-index.json"] = encode({"planSha256": index["planSha256"], "accepted": accepted})
        for path in prior.PATHS:
            name = f"evidence-inputs/pilot/capture-{path}/capture.xml"
            commands = ET.fromstring(original.read(name)).find("chunks")
            root = ET.Element("rdc")
            chunks = ET.SubElement(root, "chunks")
            for command in commands:
                entry = command.attrib["name"]
                if re.fullmatch(r"vkCmd[A-Za-z0-9_]+", entry):
                    ET.SubElement(chunks, "chunk", name=entry)
            files[name] = ET.tostring(root, encoding="utf-8")
    check(len(files) == 100, "unexpected public inventory")
    buffer = BytesIO()
    with ZipFile(buffer, "w") as dest:
        for name, raw in sorted(files.items()):
            entry = ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            dest.writestr(entry, raw, compress_type=ZIP_DEFLATED, compresslevel=9)
    return buffer.getvalue()


def numeric_extract():
    with ZipFile(HERE / (STEM + ".docx")) as doc, review.pymupdf.open(HERE / (STEM + ".pdf")) as pdf:
        tables, _, abstract, _ = review.check_pdf(doc, pdf, review.BASE / (STEM + ".docx"))
    keys = ["3.1", "3.4"] + [f"4.{i}" for i in range(1, 16)]
    metrics = re.findall(r"[+−]?\d+\.\d+(?:%| ms)", " ".join(abstract.split()))
    check(len(metrics) == 8, "abstract metric count")
    return {"tables": {key: tables[key] for key in keys}, "abstractMetrics": metrics}


def export(output):
    # 只允许导出这一版已核对过发布范围的输入。
    record = review.read(HERE / "verification.json")
    check(record["sourceSha256"] == "5c5a4964bb3deec1d5d0e4c6a7a813b22a7e5c58285150e8e0aa45a7cb549f82",
          "unreviewed archive")
    check(record["sha256"][STEM + ".docx"] == "37fb70d78c8114cb287f05f1ee76957f8d30d61b4d817aaee9b16fa15870a4fb",
          "unreviewed manuscript")
    check(review.verify() == record, "manuscript verification")
    archive = measurements(prior.ARCHIVE)
    data = numeric_extract()
    data["measurementsSha256"] = sha256(archive).hexdigest()
    output.mkdir(exist_ok=False)
    (output / "measurements.zip").write_bytes(archive)
    (output / "review-data.json").write_bytes(encode(data))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    export(parser.parse_args().output)
