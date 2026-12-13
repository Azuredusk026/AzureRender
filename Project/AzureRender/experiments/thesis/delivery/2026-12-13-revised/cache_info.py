"""Optional Windows device inventory. No rendering or timing work."""
import ctypes as c
import json
import subprocess
gpu=c.WinDLL('nvcuda.dll')
def check(code):
    if code:
        raise RuntimeError('CUDA error %s' % code)
check(gpu.cuInit(0))
dev,capacity=c.c_int(),c.c_int()
check(gpu.cuDeviceGet(c.byref(dev),0))
name=c.create_string_buffer(256)
check(gpu.cuDeviceGetName(name,len(name),dev))
check(gpu.cuDeviceGetAttribute(c.byref(capacity),38,dev))  # CU_DEVICE_ATTRIBUTE_L2_CACHE_SIZE
print(json.dumps(dict(name=name.value.decode(),L2Bytes=capacity.value,
    driverInventory=subprocess.check_output(['nvidia-smi','--query-gpu=name,driver_version','--format=csv,noheader'],text=True).strip(),
    purpose='Capacity only. Separate from Vulkan timings.',MiB=[
    dict(width=w,height=h,albedo=w*h*4/2**20,packed=w*h*8/2**20,toon=w*h*4/2**20,
         threeImages=w*h*16/2**20,fiveImages=w*h*24/2**20) for w,h in [(1920,1080),(2560,1440)]]),indent=2))
