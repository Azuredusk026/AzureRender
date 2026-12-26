"""Execute the project dataset and director with the Lua shared library used by Player."""
import argparse
import ctypes as c
import json
from pathlib import Path


def lua_literal(value):
    if isinstance(value, dict):
        return "{" + ",".join("[" + lua_literal(k) + "]=" + lua_literal(v) for k,v in value.items()) + "}"
    if isinstance(value, list):
        return "{" + ",".join(map(lua_literal,value)) + "}"
    if isinstance(value, str):
        return '"' + "".join(f"\\{b:03}" for b in value.encode()) + '"'
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, (int, float)):
        return repr(value)
    raise ValueError("Unsupported dataset value")


def run(library, source):
    lua = c.CDLL(str(library.resolve()))
    def api(name, restype, *args):
        fn = getattr(lua,name)
        fn.restype,fn.argtypes = restype,args
        return fn
    ptr, raw = c.c_void_p, c.c_char_p
    state = api("luaL_newstate",ptr)()
    if not state:
        raise MemoryError("Cannot create Lua state")
    try:
        api("luaL_openlibs",None,ptr)(state)
        load = api("luaL_loadbufferx",c.c_int,ptr,raw,c.c_size_t,raw,raw)
        execute = api("lua_pcallk",c.c_int,ptr,c.c_int,c.c_int,c.c_int,c.c_ssize_t,ptr)
        if load(state,source,len(source),b"@director_test.lua",b"t") or execute(state,0,0,0,0,None):
            error = api("lua_tolstring",raw,ptr,c.c_int,ptr)(state,-1,None)
            raise RuntimeError(error.decode("utf-8","replace"))
    finally:
        api("lua_close",None,ptr)(state)


if __name__ == "__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("library",type=Path)
    args=parser.parse_args()
    here=Path(__file__).resolve().parent
    director=(here.parents[2]/"assets_public/visual-novel/director.lua").read_text(encoding="utf8")
    fixture=json.loads((here/"panel.azluadata").read_text(encoding="utf8"))["value"]
    harness=(here/"director_test.lua").read_text(encoding="utf8")
    run(args.library,("director="+lua_literal(director)+"\nfixture="+lua_literal(fixture)+"\n"+harness).encode())
    print("Visual novel director contracts passed.")
