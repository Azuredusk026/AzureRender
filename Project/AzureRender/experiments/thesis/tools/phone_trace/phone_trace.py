"""Separate Perfetto diagnosis. Never resume, write or append to either sphere baseline."""
import argparse
import csv
from datetime import datetime, timezone
import gzip
import hashlib
import io
import json
from pathlib import Path
import re
import secrets
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
THESIS = HERE.parents[1]
EVIDENCE = THESIS/"evidence"
DEVICE = {
    "pixel6": ("Pixel 6","CP2A.260705.006","Mali-G78",4210993,226500608,("true","false","false")),
    "pixel7": ("Pixel 7","CP3A.261005.002.A1","Mali-G710",4211031,226504704,("false","true","false")),
}
PATHS = ("subpasses","drlr","traditional")
DURATION = 30
sys.path.insert(0,str(HERE.parent))
from archive_audit import summarize


def require(value, message):
    if not value:
        raise ValueError(message)


def read(file):
    return json.loads(file.read_bytes())


def digest(blob):
    return hashlib.sha256(blob).hexdigest()


def save(file, item):
    with file.open("x", encoding="utf8") as stream:
        json.dump(item,stream,indent=2,allow_nan=False)
        stream.write("\n")


def utc():
    return datetime.now(timezone.utc).isoformat()


def payload():
    resume = read(EVIDENCE/"2026-11-25-checkpoint-report/resume-inputs.json")
    old = read(EVIDENCE/"2026-11-12-pixel6/formal-plan.json")
    recent = read(EVIDENCE/"2026-12-19-pixel7/plan.json")
    artifacts = resume["checkedArtifacts"]
    desktop = Path(artifacts["desktopBenchmark"]["path"])
    mobile = Path(artifacts["mobileBenchmark"]["path"])
    files = {"benchmark":mobile, "qualification":mobile.parent/"qualification"}
    for key in resume["shaderSha256"]:
        require(re.fullmatch(r"[a-z0-9.-]+\.spv",key), "Invalid shader filename")
        files[key] = desktop.parent/"shaders"/key
    expected = dict(benchmark=old["artifacts"]["binaries"]["pixel6"],
                    qualification=read(EVIDENCE/"mobile-native/manifest.json")["binarySha256"],
                    **old["artifacts"]["shaders"])
    measured = {k:digest(p.read_bytes()) for k,p in files.items()}
    require(measured==expected and len(files)==9, "Common archived binary or SPIR-V unavailable")
    shader7 = {Path(k).name:h for h,k in (line.split() for line in recent["payload"].splitlines()
                                          if line.strip()) if k.startswith("shaders/")}
    require(shader7==old["artifacts"]["shaders"], "Different mobile shaders")
    block = next(b for b in recent["blocks"] if b["block"]==32)
    require((block["width"],block["height"],block["complexity"],tuple(block["paths"]))==
            (1920,1080,"low",PATHS), "Block 32 changed")
    index = read(EVIDENCE/"2026-12-19-pixel7/index.json")
    images = {item["image"] for g in index if g["block"]==32 and g["accepted"] for item in g["runs"]}
    require(len(images)==1, "Missing reference image")
    return files, dict(workload=block, commonHashes=measured, imageSha256=images.pop(),
                       durationSeconds=DURATION, configSha256=digest((HERE/"phone.pbtxt").read_bytes()),
                       querySha256=digest((HERE/"process.sql").read_bytes()))


def qualify(cap, phone):
    _,_,gpu,api,driver,_ = DEVICE[phone]
    matches = [d for d in cap["devices"] if (d["name"],d["apiVersion"],d["driverVersion"])==(gpu,api,driver)]
    require(len(matches)==1, "Device, API or driver differs from the archived device")
    d = matches[0]
    require(d["dynamicRenderingLocalRead"] and d["localReadDeviceCreationResult"]==0 and
            any(q["graphics"] and q["timestampValidBits"] for q in d["queues"]), "Unsupported timestamp or DRLR")


def check_sample(raw, image, phone, path, spec):
    data = json.loads(raw)
    _,_,gpu,api,driver,_ = DEVICE[phone]
    require(path in PATHS and data["device"]==gpu and data["apiVersion"]==api and data["driverVersion"]==driver
            and data["dynamicRenderingLocalReadEnabled"]==(path=="drlr") and not data["presentationWorkMs"]
            and image==spec["imageSha256"], "Diagnostic identity, image or device mismatch")
    summary = summarize(gzip.compress(raw,mtime=0),digest(raw),path,image)
    require(summary["condition"]==[1920,1080,"low"], "Unexpected workload")
    return summary


def analyze(trace, pid, processor, output):
    require(isinstance(pid,int) and pid>0, "Need a verified benchmark PID")
    sql = (HERE/"process.sql").read_text(encoding="utf8").replace("$PID",str(pid))
    result = subprocess.run([str(processor),"query","--format","csv",str(trace)],
                            input=sql.encode(),capture_output=True,timeout=120,check=True)
    with output.open("xb") as stream:
        stream.write(result.stdout)
    events = list(csv.DictReader(io.StringIO(result.stdout.decode("utf8"))))
    groups = {k:[v for v in events if v["kind"]==k] for k in ("process","quality","scheduled","frequency")}
    processes = groups["process"]
    found = len(processes)==1 and int(processes[0]["value"])==1 and bool(groups["scheduled"])
    labels = sorted({x["label"] for x in groups["frequency"]})
    return dict(targetObserved=found, slices=len(groups["scheduled"]), frequencyLabels=labels,
                gpuFrequencyLabelObserved=any("gpu" in x.lower() for x in labels),
                frequencyEvents=len(groups["frequency"]), qualityFlags=groups["quality"],
                processorSha256=digest(processor.read_bytes()), traceSha256=digest(trace.read_bytes()),
                csvSha256=digest(result.stdout))


class Phone:
    def __init__(self, phone, serial):
        self.phone = phone
        self.spec = DEVICE[phone]
        devices = subprocess.check_output(["adb","devices"],timeout=12,text=True).splitlines()
        authorized = {parts[0] for line in devices if len(parts:=line.split())==2 and parts[1]=="device"}
        require(serial in authorized, "Named device is unavailable or unauthorized")
        self.adb = ["adb","-s",serial]
        require(self.shell("getprop ro.product.model")==self.spec[0] and
                self.shell("getprop ro.build.id")==self.spec[1], "Unexpected phone model or OS build")
        require("--background-wait" in self.shell("perfetto --help 2>&1 || true"), "Check the on-device Perfetto version")

    def shell(self, command, timeout=15, data=None):
        return subprocess.run([*self.adb,"shell","-T",command],input=data,capture_output=True,check=True,
                              timeout=timeout).stdout.decode("utf8").strip()

    def pull(self, remote, local):
        with local.open("xb") as stream:
            subprocess.run([*self.adb,"exec-out","cat",remote],check=True,stdout=stream,timeout=120)
        require(local.stat().st_size and digest(local.read_bytes())==self.sha(remote), "Incomplete copy")

    def sha(self, file):
        return self.shell("sha256sum "+file,timeout=45).split()[0]

    def environment(self):
        power = self.shell("dumpsys battery")
        supplies = re.findall(r"(?:AC|USB|Wireless) powered:\s*(true|false)",power)
        temp = int(re.search(r"temperature:\s*(-?\d+)",power)[1])
        thermal = int(re.search(r"Thermal Status:\s*(\d+)",self.shell("dumpsys thermalservice"))[1])
        return dict(utc=utc(), power=supplies, batteryTenthsC=temp, thermal=thermal,
                    qualified=tuple(supplies)==self.spec[-1] and thermal==0)


def capture(phone, serial, out, processor):
    files, spec = payload()
    dev = Phone(phone, serial)
    first = dev.environment()
    require(first["qualified"], "Initial thermal or supply state differs from the phone baseline")
    token = "azure-npr-"+secrets.token_hex(8)
    remote = "/data/local/tmp/"+token
    out.mkdir(parents=True,exist_ok=False)
    save(out/"session.json",dict(kind="perfetto-diagnostic", phone=phone, started=utc(), remote=remote,
                                 before=first, plan=spec))
    dev.shell("mkdir "+remote)
    for name, local in files.items():
        target = remote+"/"+name
        subprocess.run([*dev.adb,"push",str(local),target],check=True,timeout=45)
        require(dev.sha(target)==spec["commonHashes"][name], "Device payload mismatch")
    dev.shell(f"cd {remote} && chmod 700 qualification benchmark && ./qualification cap.json --attempt-local-read")
    dev.pull(remote+"/cap.json",out/"cap.json")
    qualify(read(out/"cap.json"),phone)
    config = (HERE/"phone.pbtxt").read_bytes()
    require(f"duration_ms: {1000*DURATION}" in config.decode("utf8"), "Trace duration mismatch")
    results = {}
    for path in PATHS:
        folder = out/path
        folder.mkdir()
        before = dev.environment()
        save(folder/"before.json",before)
        require(before["qualified"], "Thermal or supply gate before process")
        trace = f"/data/misc/perfetto-traces/{token}-{path}.pftrace"
        require(dev.shell("test ! -e "+trace+" && echo unused")=="unused", "Trace name collision")
        dev.shell("perfetto --txt --background-wait -c - -o "+trace,timeout=40,data=config)
        start = time.monotonic()
        command = (f"cd {remote} && echo $$ > {path}.pid && exec ./benchmark --gpu {dev.spec[2]} "
                   f"--shaders {remote} --output {remote}/{path} --path {path} "
                   "--width 1920 --height 1080 --complexity low --warmup 300 --frames 1000")
        save(folder/"request.json",dict(command=command, trace=trace, startedUtc=utc()))
        dev.shell(command,timeout=90)
        seconds = time.monotonic()-start
        after = dev.environment()
        save(folder/"after.json",after)
        pid = int(dev.shell(f"cat {remote}/{path}.pid"))
        source = remote+"/"+path
        dev.pull(source+"/run.json", folder/"run.json")
        image = dev.sha(source+"/image.rgba")
        save(folder/"process.json",dict(pid=pid, image=image, elapsedSeconds=seconds))
        time.sleep(max(0,DURATION+3-(time.monotonic()-start)))
        dev.pull(trace,folder/"trace.pftrace")
        analysis = analyze(folder/"trace.pftrace",pid,processor,folder/"events.csv")
        save(folder/"quality.json",analysis)
        # Only unlink files created in this session after successful verified local copies.
        dev.shell(f"rm {trace} {source}/run.json {source}/image.rgba {remote}/{path}.pid && rmdir {source}")
        result = check_sample((folder/"run.json").read_bytes(),image,phone,path,spec)
        require(after["qualified"] and seconds<DURATION-2 and analysis["targetObserved"],
                "Changed boundary or missing process coverage. Keep this diagnostic separate")
        results[path] = dict(summary=result, trace=analysis)
    dev.shell("cd "+remote+" && rm cap.json "+" ".join(files)+" && cd .. && rmdir "+token)
    save(out/"diagnostic.json",dict(kind="process-level-only", paths=results, completed=utc(),
                                     requiresQualityReview=any(x["trace"]["qualityFlags"] for x in results.values())))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode",choices=["inspect","capture","analyze"])
    parser.add_argument("--device",choices=list(DEVICE))
    parser.add_argument("--serial")
    parser.add_argument("--output",type=Path)
    parser.add_argument("--processor",type=Path)
    parser.add_argument("--trace",type=Path)
    parser.add_argument("--pid",type=int)
    args = parser.parse_args()
    if args.mode=="inspect":
        print(json.dumps(payload()[1],indent=2))
        return
    if not args.processor or not args.processor.is_file() or not args.output:
        parser.error("Use --processor and an exclusive --output")
    out = args.output.resolve()
    require(not out.is_relative_to(EVIDENCE.resolve()), "Keep diagnostic captures outside the evidence archives")
    if args.mode=="capture":
        if not args.device or not args.serial:
            parser.error("Use a specific --device and authorized --serial")
        capture(args.device,args.serial,out,args.processor.resolve())
    else:
        if not args.trace or not args.pid:
            parser.error("Use --trace and --pid")
        print(json.dumps(analyze(args.trace,args.pid,args.processor.resolve(),out),indent=2))


if __name__=="__main__":
    main()
