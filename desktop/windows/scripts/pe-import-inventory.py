"""Inventory ordinary PE imports without executing package binaries (CI Python only)."""
import hashlib
import json
import pathlib
import struct
import sys

def pe_imports(data):
    def read(fmt, off):
        if off < 0 or off + struct.calcsize(fmt) > len(data):
            raise ValueError("truncated PE")
        return struct.unpack_from(fmt, data, off)
    def ascii_z(off):
        end = data.find(b"\0", off, min(off + 1024, len(data)))
        if off < 0 or end < 0 or end == off:
            raise ValueError("invalid PE import name")
        return data[off:end].decode("ascii")
    if data[:2] != b"MZ": raise ValueError("invalid MZ")
    pe, = read("<I", 60)
    if data[pe:pe+4] != b"PE\0\0": raise ValueError("invalid PE")
    machine, count, _, _, _, opt_size, _ = read("<HHIIIHH", pe+4)
    if count > 96: raise ValueError("too many PE sections")
    opt = pe+24
    magic, = read("<H", opt)
    if magic == 0x20b: width, fmt, dirs, n_dirs = 8, "<Q", 112, 108
    elif magic == 0x10b: width, fmt, dirs, n_dirs = 4, "<I", 96, 92
    else: raise ValueError("unknown optional header")
    if opt_size < dirs or opt+opt_size > len(data): raise ValueError("invalid optional header")
    major, minor = read("<HH", opt+48)
    header_size, = read("<I", opt+60)
    sections = []
    for i in range(count):
        virtual_size, va, raw_size, raw = read("<IIII", opt+opt_size+i*40+8)
        sections.append((va, virtual_size, raw, raw_size))
    def offset(rva):
        if 0 < rva < min(header_size, len(data)): return rva
        for va, vs, raw, size in sections:
            if va <= rva < va+max(vs,size) and rva-va < size and raw+rva-va < len(data):
                return raw+rva-va
        raise ValueError("unmapped import RVA")
    imports = []
    directory_count, = read("<I", opt+n_dirs)
    if directory_count > 1:
        if opt_size < dirs+16: raise ValueError("invalid import directory")
        rva, size = read("<II", opt+dirs+8)
        if rva:
            if size < 20 or size > 4*1024*1024: raise ValueError("invalid import table size")
            for i in range(min(size//20+1, 4096)):
                original, stamp, chain, name, first = read("<IIIII", offset(rva+i*20))
                if not any((original, stamp, chain, name, first)): break
                dll = ascii_z(offset(name)).lower()
                if not dll.endswith(".dll") or any(x in dll for x in "/\\:"):
                    raise ValueError("unsafe import DLL name")
                symbols = []
                flag = 1 << (width*8-1)
                for j in range(100000):
                    thunk, = read(fmt, offset((original or first)+j*width))
                    if not thunk: break
                    symbols.append({"ordinal": thunk & 0xffff} if thunk & flag else {"name":ascii_z(offset(thunk)+2)})
                else: raise ValueError("unterminated import thunks")
                imports.append({"dll":dll,"symbols":symbols})
            else: raise ValueError("unterminated import table")
    return {"machine":machine,"subsystem_version":[major,minor],"imports":imports}

def inventory(root):
    root = pathlib.Path(root).resolve()
    result = []
    for f in sorted(root.rglob("*")):
        if f.is_file() and f.suffix.lower() in (".exe",".dll"):
            data = f.read_bytes()
            result.append({"path":f.relative_to(root).as_posix(),"sha256":hashlib.sha256(data).hexdigest(),**pe_imports(data)})
    if not {"Contour.exe","ContourRouteHost.exe","ContourQrCameraHost.exe"} <= {x["path"] for x in result}:
        raise ValueError("missing native executables")
    return {"schema":1,"scope":"ordinary direct PE imports; not delay-load, dynamic APIs, driver or runtime compatibility","binaries":result}

def self_test():
    # Owned minimal PE64 fixture with two direct imports, name and ordinal.
    b=bytearray(0x600)
    b[:2]=b"MZ"
    struct.pack_into("<I",b,60,0x80)
    b[0x80:0x84]=b"PE\0\0"
    struct.pack_into("<HHIIIHH",b,0x84,0x8664,1,0,0,0,240,0)
    o=0x98
    struct.pack_into("<H",b,o,0x20b)
    struct.pack_into("<HH",b,o+48,6,3)
    struct.pack_into("<I",b,o+60,0x200)
    struct.pack_into("<I",b,o+108,16)
    struct.pack_into("<II",b,o+120,0x1000,40)
    struct.pack_into("<IIII",b,o+240+8,0x400,0x1000,0x400,0x200)
    struct.pack_into("<IIIII",b,0x200,0x1050,0,0,0x1040,0x1050)
    b[0x240:0x24d]=b"kernel32.dll\0"
    struct.pack_into("<QQQ",b,0x250,0x1080,(1<<63)|23,0)
    b[0x282:0x28c]=b"TestName\0\0"
    got=pe_imports(bytes(b))
    assert got["machine"]==0x8664 and got["subsystem_version"]==[6,3]
    assert got["imports"]==[{"dll":"kernel32.dll","symbols":[{"name":"TestName"},{"ordinal":23}]}]
    struct.pack_into("<II",b,o+120,0,0)
    assert pe_imports(bytes(b))["imports"]==[]
    for invalid in (b"", b"MZ", bytes(b[:150])):
        try: pe_imports(invalid)
        except ValueError: pass
        else: raise AssertionError("accepted malformed PE")
    print("PE inventory fixture passed (named, ordinal, empty, malformed)")

if __name__=="__main__":
    if sys.argv[1:]==["--self-test"]:
        self_test()
        sys.exit(0)
    root, output = sys.argv[1:]
    pathlib.Path(output).write_text(json.dumps(inventory(root),ensure_ascii=True,indent=2)+"\n",encoding="utf-8")
