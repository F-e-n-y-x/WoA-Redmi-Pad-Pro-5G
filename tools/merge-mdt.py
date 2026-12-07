#!/usr/bin/env python3
"""Merge a split Qualcomm PIL image (name.mdt + name.bNN) into one flat ELF (name.mbn), pil-squasher style.

usage: merge-mdt.py <dir>/wpss.mdt <out>/wpss.mbn
Each program header with p_filesz > 0 is copied from name.bNN (NN = its index, hex digits as pil-squasher uses %02d)
to p_offset in the output; the ELF + program headers come from the .mdt. Ends with a read-back self-check.
"""
import os, struct, sys


def phdrs(blob):
    if blob[:4] != b"\x7fELF":
        sys.exit("not an ELF")
    if blob[4] == 1:  # ELF32
        phoff, phentsize, phnum = struct.unpack_from("<I", blob, 28)[0], *struct.unpack_from("<HH", blob, 42)
        fmt = "<IIIIIIII"  # type offset vaddr paddr filesz memsz flags align
        return [struct.unpack_from(fmt, blob, phoff + i * phentsize) for i in range(phnum)], (1, 4)
    phoff, phentsize, phnum = struct.unpack_from("<Q", blob, 32)[0], *struct.unpack_from("<HH", blob, 54)
    out = []
    for i in range(phnum):
        t, f, off, va, pa, fs, ms, al = struct.unpack_from("<IIQQQQQQ", blob, phoff + i * phentsize)
        out.append((t, off, va, pa, fs, ms, f, al))
    return out, (1, 4)


def main(mdt_path, out_path):
    mdt = open(mdt_path, "rb").read()
    table, (o_off, o_fs) = phdrs(mdt)
    base = mdt_path[:-4]
    size = max([len(mdt)] + [p[o_off] + p[o_fs] for p in table if p[o_fs]])
    out = bytearray(size)
    out[: len(mdt)] = mdt
    used = []
    for i, p in enumerate(table):
        off, fs = p[o_off], p[o_fs]
        if not fs:
            continue
        seg = "%s.b%02d" % (base, i)
        if os.path.exists(seg):
            data = open(seg, "rb").read()
            used.append(os.path.basename(seg))
        elif off + fs <= len(mdt):  # hash/headers segment already inside the .mdt
            data = mdt[off : off + fs]
        else:
            sys.exit("missing %s" % seg)
        if len(data) != fs:
            sys.exit("%s: %d bytes, phdr says %d" % (seg, len(data), fs))
        out[off : off + fs] = data
    with open(out_path, "wb") as f:
        f.write(out)
    # self-check: re-read, every segment equals its source
    back = open(out_path, "rb").read()
    hdr = table[0][o_off] if table else len(mdt)
    assert back[: min(hdr, len(mdt))] == mdt[: min(hdr, len(mdt))], "ELF/phdr header"
    for i, p in enumerate(table):
        off, fs = p[o_off], p[o_fs]
        seg = "%s.b%02d" % (base, i)
        if fs and os.path.exists(seg):
            assert back[off : off + fs] == open(seg, "rb").read(), seg
    print("%s: %d bytes, %d phdrs, segments from %s" % (out_path, len(back), len(table), " ".join(used)))


if __name__ == "__main__":
    main(*sys.argv[1:3])
