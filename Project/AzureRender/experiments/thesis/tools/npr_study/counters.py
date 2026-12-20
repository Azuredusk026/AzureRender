"""Collect pipeline counters and available DRAM byte counters from the three matched Vulkan replays."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import traceback


def digest(file):
    h = hashlib.sha256()
    with file.open("rb") as stream:
        for block in iter(lambda:stream.read(1024*1024),b""):
            h.update(block)
    return h.hexdigest()


def inspect(rd, file, expected, info, save, together):
    if digest(file)!=expected:
        raise ValueError("Capture fingerprint differs from replay")
    capture = rd.OpenCaptureFile()
    replay = None
    try:
        if capture.OpenFile(str(file),"",None)!=rd.ResultCode.Succeeded:
            raise RuntimeError("RDC open failed")
        result,replay = capture.OpenCapture(rd.ReplayOptions(),None)
        if result!=rd.ResultCode.Succeeded or replay.GetAPIProperties().pipelineType!=rd.GraphicsAPI.Vulkan:
            raise RuntimeError("No Vulkan replay")
        names = ("IAVertices","IAPrimitives","VSInvocations","PSInvocations","CSInvocations","SamplesPassed")
        chosen = {int(getattr(rd.GPUCounter,key)):key for key in names if hasattr(rd.GPUCounter,key)}
        wanted = []
        labels = {}
        for counter in replay.EnumerateCounters():
            d = replay.DescribeCounter(counter)
            labels[int(counter)] = dict(name=d.name,category=d.category,unit=str(d.unit),
                                        type=str(d.resultType),size=d.resultByteWidth)
            if int(counter) in chosen and d.resultType==rd.CompType.UInt and d.resultByteWidth in (4,8):
                wanted.append(counter)
            if d.name in ("dram__bytes_read.sum","dram__bytes_write.sum") and d.resultType==rd.CompType.Float:
                chosen[int(counter)] = d.name
                labels[int(counter)]["description"] = d.description
                wanted.append(counter)
        info.update(file=file.name,sha256=expected,available=labels,selected=chosen)
        save()
        if not wanted:
            raise RuntimeError("No integer pipeline statistics available")
        values = {}
        groups = [[c for c in wanted if chosen[int(c)].startswith("dram__")==vendor]
                  for vendor in (True,False)]
        if together:
            groups = [wanted]
        samples = []
        info["counts"] = {}
        for label,counters in zip(("combined",) if together else ("dram","pipeline"),groups):
            if counters:
                batch = list(replay.FetchCounters(counters))
                info["counts"][label] = len(batch)
                samples.extend(batch)
        for sample in samples:
            counter = int(sample.counter)
            event = int(sample.eventId)
            row = values.setdefault(event,{})
            name = chosen[counter]
            if name in row:
                raise ValueError("Repeated event/counter")
            if name.startswith("dram__"):
                row[name] = sample.value.d if labels[counter]["size"]==8 else sample.value.f
            else:
                row[name] = sample.value.u64 if labels[counter]["size"]==8 else sample.value.u32
        if together:
            dram = sum(name.startswith("dram__") for row in values.values() for name in row)
            info["counts"] = {"dram":dram, "pipeline":len(samples)-dram}
        info["values"] = values
        info["messages"] = [x.description for x in replay.GetDebugMessages()][:20]
        save()
    finally:
        if replay:
            replay.Shutdown()
        capture.Shutdown()


def worker():
    import renderdoc as rd
    request = json.loads(Path(os.environ["AZURE_NPR_COUNTER_REQUEST"]).read_text(encoding="utf8"))
    folder = Path(request["output"])
    os.chdir(folder)
    result = dict(status="running",version=rd.GetVersionString(),traces=[],nvperfSha256=request["nvperfSha256"],combined=request["combined"])
    def save():
        (folder/"counters.json").write_text(json.dumps(result,indent=2)+"\n",encoding="utf8")
    try:
        if hasattr(rd,"SetDebugLogFile"):
            rd.SetDebugLogFile(str(folder/"renderdoc.log"))
        result["logging"] = [k for k in dir(rd) if "log" in k.lower()]
        for item in request["files"]:
            result["traces"].append({})
            inspect(rd,Path(item["path"]),item["sha256"],result["traces"][-1],save,request["combined"])
            if hasattr(rd,"GetLogFile"):
                log = Path(rd.GetLogFile())
                if log.is_file() and log.resolve()!=(folder/"renderdoc.log").resolve():
                    (folder/"renderdoc.log").write_bytes(log.read_bytes())
        result["status"] = "passed"
    except Exception:
        result["status"] = "failed"
        result["error"] = traceback.format_exc()
    save()
    os._exit(0 if result["status"]=="passed" else 1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--renderdoc",type=Path,required=True)
    parser.add_argument("--captures",type=Path,required=True)
    parser.add_argument("--output",type=Path,required=True)
    parser.add_argument("--combined",action="store_true",help="Request DRAM and pipeline counters together")
    parser.add_argument("--nvperf",type=Path,help="Signed SDK nvperf_grfx_host.dll. Loaded only by the replay subprocess.")
    args = parser.parse_args()
    tool = args.renderdoc.resolve(strict=True)
    if tool.name.lower()!="qrenderdoc.exe":
        parser.error("Choose qrenderdoc.exe")
    source = args.captures.resolve(strict=True)
    data = json.loads((source/"replay.json").read_text(encoding="utf8"))
    files = [dict(path=str(source/f"editor_frame{n}.rdc"),sha256=t["sha256"])
             for n,t in zip((9,19,29),data["traces"],strict=True)]
    if data["status"]!="passed" or any(Path(f["path"]).name!=t["file"] for f,t in zip(files,data["traces"])):
        raise ValueError("Previous replay not verified")
    out = args.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    request = out/"request.json"
    sdk = None
    if args.nvperf:
        import shutil
        library = args.nvperf.resolve(strict=True)
        if library.name!="nvperf_grfx_host.dll":
            parser.error("Use the SDK host library")
        target = out/"plugins/nv"/library.name
        target.parent.mkdir(parents=True)
        shutil.copyfile(library,target)
        sdk = digest(library)
        if digest(target)!=sdk:
            raise ValueError("SDK copy mismatch")
    request.write_text(json.dumps(dict(output=str(out),files=files,nvperfSha256=sdk,combined=args.combined)),encoding="utf8")
    env = dict(os.environ,AZURE_NPR_COUNTER_REQUEST=str(request),VK_LOADER_LAYERS_DISABLE="~implicit~")
    env.pop("VK_INSTANCE_LAYERS",None)
    from run import startup
    with (out/"worker.log").open("w",encoding="utf8") as log:
        process = subprocess.run([str(tool),"--python",str(Path(__file__).resolve())],cwd=out,
                                 env=env,startupinfo=startup(True),timeout=360,stdout=log,stderr=log)
    receipt = json.loads((out/"counters.json").read_text(encoding="utf8"))
    if receipt["status"]!="passed" or process.returncode:
        raise RuntimeError(receipt.get("error","Counter replay failed"))
    for t in receipt["traces"]:
        print(t["file"],len(t["available"]),"enumerated",len(t["values"]),"events",t["counts"])
        if sdk and not t["counts"].get("dram"):
            print("DRAM samples unavailable")


if "AZURE_NPR_COUNTER_REQUEST" in os.environ:
    worker()
elif __name__=="__main__":
    main()
