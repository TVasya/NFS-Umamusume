"""Disassemble a Uma shader's DX11 programs (DXBC in the Shader's compressed blob) with Windows d3dcompiler_47.
python dump_shader.py <shader bundle file> <shader name> <out.txt>  (bundle: meta asset 'shader', decrypted)"""
import ctypes, sys
import lz4.block, UnityPy

d3d = ctypes.WinDLL("d3dcompiler_47")


def disasm(code):
    blob = ctypes.c_void_p()
    if d3d.D3DDisassemble(code, len(code), 0, None, ctypes.byref(blob)):
        return None
    vt = ctypes.cast(ctypes.cast(blob, ctypes.POINTER(ctypes.c_void_p))[0], ctypes.POINTER(ctypes.c_void_p))
    ptr = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)(vt[3])(blob)
    size = ctypes.CFUNCTYPE(ctypes.c_size_t, ctypes.c_void_p)(vt[4])(blob)
    return ctypes.string_at(ptr, size).decode("latin-1")


def main(bundle, name, out):
    env = UnityPy.load(bundle)
    s = next(o.read() for o in env.objects if o.type.name == "Shader" and o.read().m_ParsedForm.m_Name == name)
    blob = bytes(s.compressedBlob)
    progs = []
    for pi in range(len(s.platforms)):
        offs, clen, dlen = s.offsets[pi], s.compressedLengths[pi], s.decompressedLengths[pi]
        for o, c, d in zip(offs if isinstance(offs, list) else [offs], clen if isinstance(clen, list) else [clen],
                           dlen if isinstance(dlen, list) else [dlen]):
            raw = lz4.block.decompress(blob[o:o + c], uncompressed_size=d)
            i = 0
            while (i := raw.find(b"DXBC", i)) >= 0:
                size = int.from_bytes(raw[i + 24:i + 28], "little")
                txt = disasm(raw[i:i + size])
                if txt: progs.append(txt)
                i += 4
    with open(out, "w", encoding="utf-8") as f:
        for k, t in enumerate(progs):
            f.write(f"\n===== program {k}\n{t}")
    print(len(progs), "programs ->", out)


if __name__ == "__main__":
    main(*sys.argv[1:4])
