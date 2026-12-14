"""Opt-in first-use Vulkan pipeline seeding for local Player packages.

The caller pins a policy digest independently of the seed directory. No user
save path is needed. A used project or a declined seed always stays untouched.
"""
from concurrent.futures import ThreadPoolExecutor
import ctypes as ct
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import tempfile

if __package__:
    from .catalog_storage import publish_directory
else:
    from catalog_storage import publish_directory


def sha(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def require(test, message):
    if not test:
        raise ValueError(message)


def cache_identity(cache, device, profile, expected):
    """Verify the pinned native envelope and the embedded Vulkan v1 header."""
    require(cache.is_file() and not cache.is_symlink() and 84 <= cache.stat().st_size <= 128 * 1024**2,
            "Invalid pipeline file")
    require(sha(cache) == expected, "Pipeline bytes changed")
    with cache.open("rb") as stream:
        header = stream.read(84)
    magic, vendor, hardware, driver, uuid, length, _ = struct.unpack_from("<8sIII16sQQ", header)
    require(magic == b"AZVKPC01" and length == cache.stat().st_size - 52, "Bad cache envelope")
    require([vendor, hardware, driver] == [device[k] for k in ("vendor_id", "device_id", "driver_version")],
            "GPU or driver mismatch")
    require(struct.unpack_from("<IIII16s", header, 52) == (32, 1, vendor, hardware, uuid),
            "Vulkan cache identity mismatch")
    name = f"vk1-{vendor:x}-{hardware:x}-{driver:x}-{uuid.hex()}-{profile:016x}.azpc"
    require(cache.name == name, "Shader profile or UUID mismatch")
    return name


def vulkan_devices():
    """Query the system loader for vendor, device, driver and pipelineCacheUUID."""
    if os.name != "nt" or ct.sizeof(ct.c_void_p) != 8:
        return set()
    vk = ct.WinDLL("vulkan-1.dll", winmode=0x800)  # System32
    handle, uint = ct.c_void_p, ct.c_uint32

    class InstanceInfo(ct.Structure):
        _fields_ = [("sType", uint), ("next", handle), ("flags", uint), ("app", handle),
                    ("layers", uint), ("layerNames", handle), ("extensions", uint), ("names", handle)]

    create = vk.vkCreateInstance
    create.argtypes = [ct.POINTER(InstanceInfo), handle, ct.POINTER(handle)]
    destroy = vk.vkDestroyInstance
    destroy.argtypes, destroy.restype = [handle, handle], None
    enumerate_gpu = vk.vkEnumeratePhysicalDevices
    enumerate_gpu.argtypes = [handle, ct.POINTER(uint), ct.POINTER(handle)]
    properties = vk.vkGetPhysicalDeviceProperties
    properties.argtypes, properties.restype = [handle, handle], None
    instance, count = handle(), uint()
    require(create(ct.byref(InstanceInfo(sType=1)), None, ct.byref(instance)) == 0, "Vulkan unavailable")
    try:
        require(enumerate_gpu(instance, ct.byref(count), None) == 0 and 0 < count.value <= 64,
                "No Vulkan device")
        devices = (handle * count.value)()
        require(enumerate_gpu(instance, ct.byref(count), devices) == 0, "Device set changed")
        result = set()
        for gpu in devices[:count.value]:
            # VkPhysicalDeviceProperties starts with 5 uint32 values, deviceName[256], UUID[16].
            block = ct.create_string_buffer(4096)
            properties(gpu, block)
            driver, vendor, device, uuid = struct.unpack_from("<III260x16s", block, 4)
            result.add((vendor, device, driver, uuid.hex()))
        return result
    finally:
        destroy(instance, None)


def shader_digest(entries):
    """Stable SHA-256 identity of all shader file names and their SHA-256 values."""
    require(0 < len(entries) <= 1024, "Invalid shader inventory")
    return hashlib.sha256(json.dumps(entries, sort_keys=True).encode("utf8")).hexdigest()


def shader_tree(directory):
    require(directory.resolve() == directory, "Redirected shader directory")
    shaders = [p for p in directory.iterdir() if p.suffix == ".spv"]
    require(0 < len(shaders) <= 1024 and all(not p.is_symlink() and p.is_file() for p in shaders),
            "Invalid shaders")
    with ThreadPoolExecutor(max_workers=4) as pool:
        return shader_digest(dict(zip((p.name for p in shaders), pool.map(sha, shaders), strict=True)))


def publish_seed(project, cache, receipt):
    """Atomically create a private copy. Never replace any existing application state."""
    directory = project / ".azure"
    require(project.resolve() == project and directory.resolve() == directory and not directory.exists(),
            "Existing project cache is protected")
    with tempfile.TemporaryDirectory(dir=project) as temp:
        stage = Path(temp) / ".azure"
        output = stage / "cache/vulkan" / cache.name
        output.parent.mkdir(parents=True)
        shutil.copyfile(cache, output)
        require(sha(output) == receipt["sha256"], "Staged pipeline file changed")
        (stage / "installation.json").write_text(json.dumps(receipt, indent=2), encoding="utf8")
        publish_directory(stage, directory)
    return directory / "cache/vulkan" / cache.name


def check_files(root, entries):
    if len(entries) >= 256 and os.environ.get("AZURERENDER_PARALLEL_VERIFY") == "1":
        records = list(entries.items())
        with ThreadPoolExecutor(max_workers=5) as pool:
            list(pool.map(lambda batch: verify_files(root, batch),
                          (records[i:i + 32] for i in range(0, len(records), 32))))
    else:
        verify_files(root, entries.items())


def verify_files(root, records):
    for name, digest in records:
        path = root / name
        require(path.is_relative_to(root) and path.resolve() == path and sha(path) == digest,
                f"Runtime input mismatch: {name}")


def try_install(policy, digest, player, project, shaders, *, manifest=None):
    """Return (status, detail). A failed optional acceleration never blocks normal startup."""
    directory = project.parent / ".azure"
    try:
        if directory.exists() or directory.is_symlink():
            return "existing", "preserved"
        require(policy.resolve() == policy and 0 < policy.stat().st_size <= 1024**2, "Invalid seed policy")
        raw = policy.read_bytes()
        require(hashlib.sha256(raw).hexdigest() == digest, "Seed policy digest mismatch")
        data = json.loads(raw)
        require(data["schemaVersion"] == 1 and data["projectSHA256"] == sha(project), "Project mismatch")
        require(data["playerSHA256"] == sha(player), "Player mismatch")
        if "manifestSHA256" in data:
            require(manifest is not None and sha(manifest) == data["manifestSHA256"], "Manifest mismatch")
        parallel = os.environ.get("AZURERENDER_PARALLEL_VERIFY") == "1"
        if not parallel:
            check_files(project.parent, data["projectFiles"])
        check_files(player.parent.parent, data["runtimeFiles"])
        name = data["file"]
        require(re.fullmatch(r"vk1-[0-9a-f-]+\.azpc", name), "Invalid seed name")
        cache = policy.parent / name
        cache_identity(cache, data["device"], data["profile"], data["sha256"])
        gpu = data["device"]
        key = (gpu["vendor_id"], gpu["device_id"], gpu["driver_version"], name.split("-")[4])
        if parallel:
            with ThreadPoolExecutor(max_workers=2) as pool:
                identities = pool.submit(vulkan_devices)
                tree = pool.submit(shader_tree, shaders)
                check_files(project.parent, data["projectFiles"])
                require(key in identities.result(), "No compatible GPU and driver")
                require(tree.result() == data["shaderSHA256"], "Shader digest mismatch")
        else:
            require(key in vulkan_devices(), "No compatible GPU and driver")
            require(shader_tree(shaders) == data["shaderSHA256"], "Shader digest mismatch")
        publish_seed(project.parent, cache, data)
        return "installed", name
    except (OSError, ValueError, KeyError, TypeError, AttributeError, RuntimeError, struct.error, OverflowError) as exc:
        return "skipped", str(exc)
