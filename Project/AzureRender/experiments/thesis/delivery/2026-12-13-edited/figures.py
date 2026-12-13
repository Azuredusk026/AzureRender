"""Build all ten dissertation figures using files in an extracted copy of the evidence."""
from collections import defaultdict
from itertools import product
from pathlib import Path
import csv
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from PIL import Image

PATHS = ("traditional", "subpasses", "drlr")
LABELS = ("Conventional", "Subpasses", "DRLR")
DEVICES = {"pixel6": "Pixel 6", "rtx4060": "RTX 4060 Laptop"}
LOADS = tuple(product((1920, 2560), ("low", "high")))
COLORS = ("#61728a", "#007871", "#ab4925")


def save(fig, output, stem):
    fig.savefig(output / f"{stem}.png", dpi=320, facecolor="white")
    fig.savefig(output / f"{stem}.pdf", metadata={"CreationDate": None})
    plt.close(fig)


def panels(by_load, output, stem, column, ylabel, logarithmic=False):
    fig, axes = plt.subplots(4, 2, figsize=(7.5, 8.1), layout="constrained")
    for row_axes, device in zip(axes.T, DEVICES):
        for ax, (width, complexity) in zip(row_axes, LOADS):
            blocks = by_load[device, width, complexity]
            for block in blocks:
                values = [block[p][column] for p in PATHS]
                ax.plot(range(3), values, color="#9b9dac", alpha=.58, lw=.9, zorder=1)
                ax.scatter(range(3), values, c=COLORS, s=19, edgecolor="white", lw=.35, zorder=2)
            height = 1080 if width == 1920 else 1440
            ax.set_title(f"{DEVICES[device]} · {height}p {complexity} · n={len(blocks)}", fontsize=11)
            ax.set_xticks(range(3), ["Conv.", "Subp.", "DRLR"])
            if logarithmic:
                ax.set_yscale("log")
            ax.set_xlim(-.3, 2.3)
            ax.grid(axis="y", alpha=.22)
    fig.supylabel(ylabel, fontsize=12)
    fig.supxlabel("Each line joins one block. Vertical scales vary by panel.", fontsize=11)
    save(fig, output, stem)


def figures(by_load, contrasts, output):
    plt.rcParams.update({"font.size": 11, "axes.spines.top": False, "axes.spines.right": False,
                         "pdf.fonttype": 42, "axes.titleweight": "semibold"})
    fig, ax = plt.subplots(figsize=(7.3, 4.2), layout="constrained")
    pixels = np.array([1920 * 1080, 2560 * 1440])
    x = np.arange(2)
    ax.bar(x - .18, 80*pixels/2**20, .34, color=COLORS[0], label="Baseline (all attachment accesses)")
    ax.bar(x + .18, 64*pixels/2**20, .34, color=COLORS[1], label="Pixel-local reads (subpasses and DRLR)")
    ax.set_xticks(x, ["1920 × 1080", "2560 × 1440"])
    ax.set_ylabel("Estimated traffic (MiB/frame)")
    ax.set_ylim(0, 400)
    ax.legend(loc="upper left", frameon=False)
    ax.grid(axis="y", alpha=.2)
    ax.set_axisbelow(True)
    save(fig, output, "01_attachment_model")
    panels(by_load, output, "02_gpu_mean", "gpuMs_mean", "Mean GPU time (ms)")
    panels(by_load, output, "03_gpu_p95", "gpuMs_p95", "GPU time, P95 (ms)")
    panels(by_load, output, "04_cpu_recording", "cpuRecordingMs_mean", "Mean CPU command recording time (ms)")
    fig, axes = plt.subplots(2, 2, figsize=(7.6, 5.6), layout="constrained")
    for ax, (width, complexity) in zip(axes.flat, LOADS):
        ticks = []
        for pos, device in enumerate(DEVICES):
            points = [r["drlrVsSubpassesGpuMeanPct"] for r in contrasts
                      if (r["device"], r["width"], r["complexity"]) == (device, width, complexity)]
            ticks.append(f"{DEVICES[device]}\n(n={len(points)})")
            ax.scatter(pos + np.linspace(-.074,.074,len(points)), points, c=COLORS[pos+1],
                       edgecolor="white", lw=.6, s=35)
            ax.hlines(np.median(points), pos-.19, pos+.19, colors="#162331", lw=1.6)
        ax.axhline(0, color="#9b9dac", linestyle="--", lw=1)
        ax.set_xticks(range(2), ticks)
        ax.set_xlim(-.35, 1.35)
        ax.set_title(f"{'1080p' if width == 1920 else '1440p'} · {complexity}")
        ax.grid(axis="y", alpha=.18)
    fig.supylabel("Mean GPU time, DRLR relative to subpasses (%)")
    fig.supxlabel("Each point is one block. Horizontal marks show medians.", fontsize=11)
    save(fig, output, "05_cross_device_contrast")
    fig, axes = plt.subplots(4, 2, figsize=(7.5, 8.1), layout="constrained")
    for row_axes, device in zip(axes.T, DEVICES):
        for ax, (width, complexity) in zip(row_axes, LOADS):
            blocks = by_load[device, width, complexity]
            model_x = sorted({r["reuseModelBytes"] / 2**20 for block in blocks for r in block.values()})
            for path, label, color, marker in zip(PATHS, LABELS, COLORS, ("o", "s", "^")):
                rows = [block[path] for block in blocks]
                ax.scatter([r["reuseModelBytes"] / 2**20 for r in rows],
                           [r["gpuMs_variance"] for r in rows], label=label, c=color, marker=marker,
                           s=30, alpha=.78, edgecolor="white", lw=.45)
            ax.set_xticks(model_x, [f"{v:.1f}" for v in model_x])
            ax.set_title(f"{DEVICES[device]} · {'1080p' if width == 1920 else '1440p'} {complexity} · n={len(blocks)}", fontsize=11)
            ax.set_yscale("log")
            ax.grid(axis="y", alpha=.22)
    fig.supylabel("Within-run GPU time variance (ms²)", fontsize=12)
    handles, labels = axes[0, 0].get_legend_handles_labels()
    fig.legend(handles, labels, loc="outside upper center", ncols=3, frameon=False)
    fig.supxlabel("Estimated traffic (MiB/frame). Vertical scales are logarithmic.", fontsize=11)
    save(fig, output, "06_variance_model")


def structure_figures(output):
    for stem,headers,entries in [
        ("07_system_architecture", ["One block", "Three launches", "Run summaries"], [
        ["Device and driver\nResolution and mesh", "Geometry, toon\nand contour", "GPU timestamps\nCPU command recording"],
        ["Randomised order\nOne run per path","300 warm-up frames\n1,000 timed frames","Final RGBA hash\nPaired comparisons"]]),
        ("08_synchronization", ["Path", "Geometry to toon", "Toon to contour"], [
        ["Conventional\nSeparate passes","External dependency\nSampled images","External dependency\nSampled images"],
        ["Subpasses\nOne render pass","Regional dependency\nInput attachments","External dependency\nSampled images"],
        ["DRLR\nOne dynamic scope","Regional barrier\nInput attachments","Image barriers\nSampled images"]])]:
        n=len(entries)
        fig, ax=plt.subplots(figsize=(7.6, .65+n*.91),layout="constrained")
        ax.set(xlim=(0,3),ylim=(0,n+.55))
        ax.axis("off")
        for c,h in enumerate(headers):
            ax.text(c+.5,n+.25,h,fontsize=12,weight="bold",ha="center",va="center")
        for r, row in enumerate(entries):
            for c,cell in enumerate(row):
                color=COLORS[r if n==3 else c]
                y=n-r-.5
                ax.add_patch(plt.Rectangle((c+.045,y-.415),.91,.83,fc=color,alpha=.09))
                ax.text(c+.5,y,cell,fontsize=11.3,linespacing=1.45,ha="center",va="center",color="#162331")
                if c:
                    ax.annotate("",(c+.053,y),(c-.053,y),arrowprops=dict(arrowstyle="->",color=color))
        save(fig,output,stem)
    fig, axes = plt.subplots(2,3,figsize=(7.5,3.45),layout="constrained")
    for row, size in enumerate(("1920x1080","2560x1440")):
        for c,path in enumerate(PATHS):
            ax=axes[row,c]
            with Image.open(ROOT / "images" / size / (path+".png")) as im:
                ax.imshow(im)
            ax.set_xticks([])
            ax.set_yticks([])
            for edge in ax.spines.values(): edge.set_visible(False)
            if row==0: ax.set_title(LABELS[c])
            if c==0: ax.set_ylabel(size.split("x")[1]+"p",fontsize=12)
    save(fig,output,"10_high_mesh")


def low_mesh(output):
    fig, axes = plt.subplots(1, 3, figsize=(7.5, 3.3), layout="constrained")
    for ax, path, label in zip(axes, PATHS, LABELS):
        with Image.open(ROOT / "images/128x128" / f"npr_960_{path}_native.png") as frame:
            ax.imshow(frame, interpolation="nearest")
        ax.set_title(label)
        ax.set_axis_off()
    fig.suptitle("NPR sphere · 960 triangles · RTX 4060 Laptop GPU", fontsize=13)
    fig.supxlabel("128 × 128 hardware readbacks. RGBA bytes match across paths.", fontsize=11)
    save(fig, output, "09_npr_sphere_960_hardware")


def rebuild(archive, output):
    global ROOT
    ROOT = archive.resolve()
    if output.resolve().is_relative_to(ROOT):
        raise ValueError("Choose a separate output folder.")
    output.mkdir(parents=True, exist_ok=False)
    with (ROOT/"expected/runs.csv").open(encoding="utf-8-sig", newline="") as file:
        blocks = defaultdict(dict)
        for row in csv.DictReader(file):
            for key in ("gpuMs_mean", "gpuMs_p95", "cpuRecordingMs_mean", "gpuMs_variance", "reuseModelBytes"):
                row[key]=float(row[key])
            blocks[int(row["block"])][row["path"]]=row
    by_load=defaultdict(list)
    for key,b in sorted(blocks.items()):
        if set(b)!=set(PATHS):
            raise ValueError(key)
        r=b["drlr"]
        by_load[r["device"],int(r["width"]),r["complexity"]].append(b)
    with (ROOT/"expected/block_contrasts.csv").open(encoding="utf-8-sig", newline="") as file:
        ratios=list(csv.DictReader(file))
        for r in ratios:
            r["width"]=int(r["width"])
            r["drlrVsSubpassesGpuMeanPct"]=float(r["drlrVsSubpassesGpuMeanPct"])
    if len(blocks)!=30 or len(ratios)!=30:
        raise ValueError("Expected 30 complete blocks.")
    figures(by_load, ratios, output)
    structure_figures(output)
    low_mesh(output)


if __name__=="__main__":
    rebuild(Path(sys.argv[1]),Path(sys.argv[2]))
