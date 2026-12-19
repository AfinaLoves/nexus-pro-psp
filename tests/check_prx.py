"""Offline structural checks of the PRX after psp-fixup-imports and prxgen."""
from pathlib import Path
from struct import unpack_from, iter_unpack
from hashlib import sha256
import re

root = Path(__file__).resolve().parents[1]
header = (root / "src/core/nexus_bridge.h").read_text(encoding="utf-8")
bridge = [int(x, 16) for x in re.findall(
    r"^#define NID_NEXUS_EXT_\w+\s+(0x[0-9A-Fa-f]+)", header, re.M)]
assert bridge == [0x40518BE0,0x10E52BCE,0x560186ED,0x28826FF1,0xA1A936D1,0x5F784406]

def check(path, name, core):
    image = (root / path).read_bytes()
    assert image[:6] == b"\x7fELF\x01\x01"
    assert unpack_from("<HH",image,16) == (0xffa0,8)
    base, = unpack_from("<I",image,32)
    stride,count,index = unpack_from("<HHH",image,46)
    headers = [unpack_from("<10I",image,base+i*stride) for i in range(count)]
    def content(h):
        return image[h[4]:h[4]+h[5]]
    strings = content(headers[index])
    sec = {strings[h[0]:].split(b"\0",1)[0].decode():h for h in headers}
    def at(addr):
        for h in headers:
            if h[2]&2 and h[1]==1 and h[3]<=addr<h[3]+h[5]:
                return content(h)[addr-h[3]:]
        raise ValueError(f"unmapped address {addr:x}")
    module = content(sec[".rodata.sceModuleInfo"])
    assert module[4:32].split(b"\0",1)[0].decode()==name
    assert unpack_from("<H",module)[0]&0x1000
    code=content(sec[".text"])
    # COP1, LWC1, SWC1, LDC1, SDC1 (including transfers and branches).
    for i,(ins,) in enumerate(iter_unpack("<I",code)):
        assert ins>>26 not in (0x11,0x31,0x39,0x35,0x3d), f"COP1 at {4*i:x} in {name}"
    exports={}
    for ptr,version,attr,sz,nv,nf,table in iter_unpack("<IHHBBHI",content(sec[".lib.ent"])):
        lib=at(ptr).split(b"\0",1)[0].decode() if ptr else "syslib"
        n=nf+nv
        assert sz==4 and n
        data=unpack_from(f"<{2*n}I",at(table))
        exports[lib]=list(data[:n])
        assert all(pc<len(code) and not pc%4 for pc in data[n:n+nf])
    assert exports["syslib"]==[0xD632ACDB,0xCEE8593C,0x2F064FA6,0xF01D73A7]
    if core:
        assert exports["NexusBridge"]==bridge
        assert sorted(exports["NexusRuntime"])==sorted([0x3FB5A879, 0x85ABFB55, 0x09298312])
        print("NexusBridge", " ".join(f"{n:08X}" for n in bridge))
    imports={}
    for ptr,ver,attr,sz,nv,nf,table,stubs in iter_unpack("<IHHBBHII",content(sec[".lib.stub"])):
        lib=at(ptr).split(b"\0",1)[0].decode()
        assert sz==5 and nf and len(at(stubs))>=nf*8
        imports[lib]=set(unpack_from(f"<{nf}I",at(table)))
    cfw={0x159AF5CC}
    if core:
        cfw.update((0xF988C1DC,0xABA7F1B0,0xAF22D576))
    assert imports["SystemCtrlForKernel"]==cfw
    print(f"{path} OK   file={len(image)}  .bss={sec['.bss'][5]}  COP1=0")
    print("SHA256",sha256(image).hexdigest())

check("nexus_core.prx","ProjectNexusCore",True)
check("subplugins/ambient_fx/ambient_fx.prx","NexusAmbientFX",False)

mods=(root/"subplugins/Makefile").read_text().splitlines()[0].split()[3:]
assert len(mods)>=10
for mod in mods:
    path=Path("subplugins")/mod
    main=(root/path/"main.c").read_text(encoding="utf-8")
    module=re.search(r'NX_PLUGIN\(\s*"([^"]+)"',main)[1]
    check(path/(mod+".prx"),module,False)
