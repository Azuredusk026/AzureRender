"""Generate the off-screen dispatch table and verify the supplied Mesa Android package."""
import hashlib
from pathlib import Path
import re
import sys
import zipfile

SOURCE = Path(__file__).resolve().parents[3] / "src"
PACKAGE = "e634db0f929e2205e95511c769071817d0390180ec72c8e690bc76375e813715"


def table():
    sources = "\n".join(f.read_text(encoding="utf8") for f in SOURCE.glob("*.cpp"))
    names = sorted(set(re.findall(r"\b(vk[A-Z]\w*)\s*\(", sources))
                   - {"vkCreateInstance", "vkGetInstanceProcAddr"})
    result = ["#pragma once", "#define VK_NO_PROTOTYPES", "#include <vulkan/vulkan.h>",
              "inline PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;"]
    result.extend(f"inline PFN_{name} {name};" for name in names)
    result.extend(['inline VkResult vkCreateInstance(const VkInstanceCreateInfo* ci,',
                   '    const VkAllocationCallbacks* allocator, VkInstance* instance) {',
                   '    auto create = (PFN_vkCreateInstance)vkGetInstanceProcAddr(nullptr,"vkCreateInstance");',
                   '    if (!create) return VK_ERROR_INITIALIZATION_FAILED;',
                   '    auto result = create(ci, allocator, instance);',
                   '    if (result != VK_SUCCESS) return result;'])
    result.extend(f'    {n} = (PFN_{n})vkGetInstanceProcAddr(*instance,"{n}");' for n in names)
    return "\n".join(result + ['    return VK_SUCCESS;', '}', ''])


if __name__ == "__main__":
    package = Path(sys.argv[1])
    if hashlib.sha256(package.read_bytes()).hexdigest() != PACKAGE:
        raise ValueError("unexpected driver package")
    with zipfile.ZipFile(package) as archive:
        Path("lib/arm64-v8a/libtu.so").write_bytes(archive.read("vulkan.ad07xx.so"))
    Path("api.h").write_text(table(), encoding="utf8")
