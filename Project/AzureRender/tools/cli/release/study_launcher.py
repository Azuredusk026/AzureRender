"""Windows desktop entry points and opt-in, assessor-only study distribution."""

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile


if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.release"

SOURCE = Path(__file__).resolve().parents[2] / "StudyLauncher.cs"
ENTRIES = ("OpenStudy.exe", "OpenWorkbench.exe")
REVIEW_NOTICE = """AzureRender NPR Study | Wu Chenfeng | DMT2309242
Restricted FYP2 assessment copy. For the authorised examiners only.
Do not redistribute the project or extract its assets for other purposes.
Windows x64 with a compatible Vulkan graphics driver is required.
Open the submitted EXE to start the study. Choose Render Pipeline Workbench
in the toolbar for the graph. Click Live Timings, then Live Telemetry.
Original third-party notices are included in share/AzureRender/licenses.
Microsoft VC143 runtime files are subject to Microsoft's redistribution terms.
"""


def write_icon(path):
    """Rasterize the existing application mark from src/ui/BrandMark.cpp."""
    from PIL import Image, ImageDraw

    image = Image.new("RGBA", (256, 256))
    draw = ImageDraw.Draw(image)
    for shape in (((32, 4), (32, 24), (17, 60), (2, 60)),
                  ((32, 4), (62, 60), (47, 60), (32, 24)),
                  ((24, 40), (40, 40), (39, 45), (25, 45))):
        draw.polygon([(x * 4, y * 4) for x, y in shape], fill=(99, 179, 255, 255))
    image.save(path, sizes=[(n, n) for n in (16, 24, 32, 48, 64, 128, 256)])


def compile_entry(output, work, *, bundle=False):
    if os.environ.get("AZURE_DISPATCH_SERIAL") != "1":
        raise ValueError("Use dispatch for Windows launcher compilation")
    framework = Path(os.environ["SystemRoot"]) / "Microsoft.NET/Framework64/v4.0.30319"
    icon = work / "study.ico"
    write_icon(icon)
    command = [framework / "csc.exe", "/nologo", "/target:winexe", "/platform:x64",
               "/optimize+", "/debug-", "/warnaserror+", "/out:Study.exe", "/win32icon:study.ico",
               "/reference:System.IO.Compression.dll", "/reference:System.Windows.Forms.dll",
               "/reference:System.Drawing.dll"]
    if bundle:
        command += ["/resource:Study.zip,Study.zip", "/resource:Study.index,Study.index"]
    subprocess.run([*command, SOURCE.resolve()], cwd=work, check=True, timeout=100)
    (work / "Study.exe").rename(output)


def build_entries(stage, run, sources):
    with tempfile.TemporaryDirectory(dir=run) as folder:
        compile_entry(stage / ENTRIES[0], Path(folder))
    shutil.copyfile(stage / ENTRIES[0], stage / ENTRIES[1])
    for name in ENTRIES:
        sources[Path(name)] = "tools/StudyLauncher.cs"


def payload(stage, manifest, work):
    """Use only the verified application, licence, shader and project inventory."""
    from .package_render_workbench import relative

    names = set()
    rows = []
    with zipfile.ZipFile(work / "Study.zip", "x", zipfile.ZIP_DEFLATED, compresslevel=5) as package:
        def add(name, data):
            if name.casefold() in names:
                raise ValueError("Duplicate study resource")
            names.add(name.casefold())
            package.writestr(name, data)
            rows.append(sha256(data).hexdigest() + "\t" + name + "\n")

        for entry in manifest["files"]:
            name = entry["path"]
            if name in (*ENTRIES, "LOCAL-USE.txt", "OpenWorkbench.cmd"):
                continue
            path = relative(name)
            if path.parts[0] not in ("bin", "project", "share") or any(
                    part.lower() in (".azure", "captures") for part in path.parts):
                raise ValueError("Unexpected assessment resource: " + name)
            data = (stage / path).read_bytes()
            if sha256(data).hexdigest() != entry["sha256"]:
                raise ValueError("Resource changed before packing: " + name)
            add(name, data)
        add("ASSESSMENT.txt", REVIEW_NOTICE.encode("utf-8"))
    index = "".join(rows).encode("utf-8")
    (work / "Study.index").write_bytes(index)
    return dict(version=sha256(index).hexdigest()[:20], files=len(rows))


def assessor_copy(stage, run, authorized):
    if not authorized:
        raise ValueError("Private study resources require explicit examiner distribution rights")
    from . import package_render_workbench as wb

    run = wb.active_run(run)
    report = wb.verify_package(stage)
    manifest = wb.read_json(stage / wb.MANIFEST)
    if manifest.get("background") != "rdc-upright-line-space-2" or manifest["entry"] != ENTRIES[0]:
        raise ValueError("Expected the verified RDC study package")
    target = run / "Study.exe"
    if target.exists():
        raise ValueError("Refusing to replace an existing build")
    wb.budget(run, sum(row["size"] for row in manifest["files"]) * 3)
    with tempfile.TemporaryDirectory(dir=run) as folder:
        receipt = payload(stage, manifest, Path(folder))
        compile_entry(target, Path(folder), bundle=True)
    return dict(**receipt, source=report, bytes=target.stat().st_size, sha256=wb.digest(target))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--package", required=True, type=Path)
    parser.add_argument("--run", required=True, type=Path)
    parser.add_argument("--reviewer-authorized", action="store_true",
                        help="Confirm permission to provide this project and its assets to examiners.")
    args = parser.parse_args()
    result = assessor_copy(args.package.resolve(), args.run.resolve(), args.reviewer_authorized)
    summary = json.dumps(result, indent=2)
    (args.run / "assessor-copy.json").write_text(summary + "\n", encoding="utf-8")
    print(summary)
