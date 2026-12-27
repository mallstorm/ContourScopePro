# Bundle corresponding source of the actual modified replaceable LGPL DLL.
import pathlib, subprocess, sys, zipfile
root=pathlib.Path(sys.argv[1]).resolve();out=pathlib.Path(sys.argv[2]).resolve();patch=pathlib.Path(sys.argv[3]).resolve()
rev=subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()
if rev!="62a861a043fadb69ee375464efb17e94099f8f76":raise SystemExit("Incorrect SMB source revision")
paths=subprocess.check_output(["git","-C",str(root),"ls-files","-z"]).decode("utf-8").split("\0")
out.parent.mkdir(parents=True,exist_ok=True)
instructions="""Contour native SMB module: corresponding source
Upstream: sahlberg/libsmb2 7.0.0 at 62a861a043fadb69ee375464efb17e94099f8f76.
This archive contains the full upstream tracked source with Contour modifications
already applied. See COPYING and LICENCE-LGPL-2.1.txt. Contour modifications to
the library are also LGPL-2.1-or-later; patch tool included for provenance.
Build the DLL using a Visual Studio 2022 x64 developer prompt:
cmake -S . -B build -A x64 -DBUILD_SHARED_LIBS=ON -DENABLE_EXAMPLES=OFF -DENABLE_UTILS=OFF -DENABLE_LIBKRB5=OFF -DENABLE_GSSAPI=OFF -DENABLE_LIBDCERPC=OFF -DENABLE_LIBQUIC=OFF -DENABLE_RDMA=OFF -DENABLE_OPENSSL=OFF -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
cmake --build build --config Release --target smb2
Replace Modules/smb/smb2.dll in the portable application with your ABI-compatible
build. The application loads at a fixed path and checks 7.0.0 and Contour's
hardened ABI marker, not a binary hash, to permit compatible modified builds.
"""
with zipfile.ZipFile(out,"w",compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
    for name in sorted(p for p in paths if p):
        src=(root/name).resolve();src.relative_to(root)
        if not src.is_file():raise RuntimeError(f"Missing tracked file {name}")
        info=zipfile.ZipInfo(name,date_time=(2026,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED
        z.writestr(info,src.read_bytes())
    z.writestr("CONTOUR-BUILD.txt",instructions)
    z.writestr("CONTOUR-hardening.py",patch.read_bytes())
with zipfile.ZipFile(out) as z:
    assert z.testzip() is None
    assert "LICENCE-LGPL-2.1.txt" in z.namelist() and "lib/init.c" in z.namelist()
print("Corresponding modified LGPL source archive:",out.stat().st_size,"bytes")
