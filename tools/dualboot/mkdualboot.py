#!/usr/bin/env python3
"""Power-on dual boot for ruan (windows/research/dualboot.md): patch Android's boot.img so the kernel starts our shim first.

  mkdualboot.py <boot.img> <SILICIUM_UEFI.fd> <out.img> [--shim shim.bin] [--fd-base 0xA7100000]
  mkdualboot.py --unpatch <patched.img> <out.img>

Input: an Android boot image, header v4 (v3 works too), raw arm64 Image kernel (what boot_a holds, Magisk-patched or not).
Kernel becomes: original Image (one branch rewritten, image_size raised) | pad | shim.bin | pad | FD. Ramdisk and the v4
boot signature are copied byte for byte; the AVB footer of a partition dump is dropped (vbmeta flags 3 on this ROM).
An already patched input is unpatched first, so a new FD can be applied on top. The result is re-parsed and checked.
"""
import argparse, struct, sys
from pathlib import Path

PAGE = 4096
SHIM_MAGIC = b"RUANDBS1"
MZ_CODE0 = 0x91005A4D            # "MZ" / add x13, x18, #0x16 (EFI stub Image)
HDR = dict(android_off=0x10, shim_off=0x18, fd_off=0x20, fd_size=0x28, fd_base=0x30,
           orig_ksize=0x38, orig_isize=0x40, orig_insn=0x48, patch_at=0x4C)   # = shim.S header


def up(n, a): return (n + a - 1) // a * a
def u32(b, o): return struct.unpack_from("<I", b, o)[0]
def u64(b, o): return struct.unpack_from("<Q", b, o)[0]
def die(msg): sys.exit(f"mkdualboot: {msg}")


def b_target(insn, at):
    """Target of an AArch64 unconditional B at offset `at`, or None."""
    if insn & 0xFC000000 != 0x14000000:
        return None
    imm = insn & 0x03FFFFFF
    return at + ((imm - (1 << 26)) if imm & (1 << 25) else imm) * 4


def b_insn(at, target):
    d = (target - at) // 4
    assert (target - at) % 4 == 0 and -(1 << 25) <= d < (1 << 25)
    return 0x14000000 | (d & 0x03FFFFFF)


def parse_boot(img):
    """Returns (header page, kernel, ramdisk, signature) of a v3/v4 boot image."""
    if img[:8] != b"ANDROID!":
        die("not an Android boot image")
    ver = u32(img, 40)
    if ver not in (3, 4):
        die(f"boot header v{ver}: only v3/v4 handled")
    ks, rs = u32(img, 8), u32(img, 12)
    ss = u32(img, 1580) if ver == 4 else 0
    k0 = PAGE
    r0 = k0 + up(ks, PAGE)
    s0 = r0 + up(rs, PAGE)
    if s0 + ss > len(img):
        die("image shorter than its header says")
    return img[:PAGE], img[k0:k0 + ks], img[r0:r0 + rs], img[s0:s0 + ss]


def build_boot(hdr, kernel, ramdisk, sig):
    hdr = bytearray(hdr)
    struct.pack_into("<I", hdr, 8, len(kernel))
    out = bytearray(hdr)
    for part in (kernel, ramdisk, sig):
        out += part + bytes(up(len(part), PAGE) - len(part))
    return bytes(out)


def patch_site(k):
    """(offset of the branch to redirect, its original instruction, its target)."""
    if k[0x38:0x3C] != b"ARMd":
        die("kernel is not a raw arm64 Image (compressed kernels are not handled)")
    c0, c1 = u32(k, 0), u32(k, 4)
    at = 4 if c0 == MZ_CODE0 else 0
    insn = c1 if at == 4 else c0
    tgt = b_target(insn, at)
    if tgt is None:
        die(f"Image code{at // 4} is not a branch ({insn:#010x})")
    return at, insn, tgt


def find_shim(k):
    """Shim offset if this kernel is already patched, else None."""
    at, _, tgt = patch_site(k)
    return tgt if k[tgt + 8:tgt + 16] == SHIM_MAGIC else None


def unpatch(k):
    s = find_shim(k)
    if s is None:
        return k
    h = lambda f: u64(k, s + HDR[f]) if f not in ("orig_insn", "patch_at") else u32(k, s + HDR[f])
    orig = bytearray(k[:h("orig_ksize")])
    struct.pack_into("<I", orig, h("patch_at"), h("orig_insn"))
    struct.pack_into("<Q", orig, 0x10, h("orig_isize"))
    return bytes(orig)


def patch(k, shim, fd, fd_base):
    at, insn, tgt = patch_site(k)
    if shim[8:16] != SHIM_MAGIC or fd[0x28:0x2C] != b"_FVH" or len(fd) % 16:
        die("bad shim.bin or FD (needs _FVH at 0x28, size a multiple of 16)")
    shim_off = up(len(k), PAGE)                # shim.bin is linked at 0 with PC-relative code; 4 KiB keeps page offsets
    fd_off = up(len(shim), PAGE)
    s = bytearray(shim)
    for f, v in (("android_off", tgt), ("shim_off", shim_off), ("fd_off", fd_off), ("fd_size", len(fd)), ("fd_base", fd_base),
                 ("orig_ksize", len(k)), ("orig_isize", u64(k, 0x10))):
        struct.pack_into("<Q", s, HDR[f], v)
    struct.pack_into("<II", s, HDR["orig_insn"], insn, at)
    out = bytearray(k) + bytes(shim_off - len(k)) + s + bytes(fd_off - len(s)) + fd
    struct.pack_into("<I", out, at, b_insn(at, shim_off))
    # ABL refuses ImageSize > DTB - kernel and places DTB/ramdisk above that: cover the FD too
    struct.pack_into("<Q", out, 0x10, max(u64(k, 0x10), up(len(out), PAGE)))
    return bytes(out)


def check(orig_k, new_img, ramdisk, sig, fd, fd_base):
    """Re-parse the output: everything but the branch and image_size is the input, both paths decode as intended."""
    _, k, r, s = parse_boot(new_img)
    assert r == ramdisk and s == sig, "ramdisk/signature changed"
    at, _, tgt = patch_site(orig_k)
    so = find_shim(k)
    assert so == up(len(orig_k), PAGE), "branch does not reach the shim"
    for o in range(0, len(orig_k), 1 << 20):    # all bytes but the branch word and image_size
        a = bytearray(orig_k[o:o + (1 << 20)]); b = bytearray(k[o:o + len(a)])
        for x, n in ((at, 4), (0x10, 8)):
            if o <= x < o + len(a):
                a[x - o:x - o + n] = b[x - o:x - o + n] = bytes(n)
        assert a == b, f"kernel bytes changed near {o:#x}"
    assert u64(k, so + HDR["shim_off"]) == so and u64(k, so + HDR["android_off"]) == tgt, "Android path target"
    fo = so + u64(k, so + HDR["fd_off"])
    assert k[fo:fo + len(fd)] == fd and u64(k, so + HDR["fd_size"]) == len(fd) and u64(k, so + HDR["fd_base"]) == fd_base
    assert u64(k, 0x10) >= len(k) and unpatch(k) == orig_k, "image_size / unpatch round trip"
    return so, fo


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--unpatch", action="store_true", help="write the image with the original kernel back")
    ap.add_argument("--shim", default=str(Path(__file__).with_name("shim.bin")))
    ap.add_argument("--fd-base", default="0xA7100000")
    ap.add_argument("files", nargs="+", help="boot.img fd out.img  |  --unpatch patched.img out.img")
    a = ap.parse_args()
    if len(a.files) != (2 if a.unpatch else 3):
        ap.error("wrong number of files")
    hdr, k, r, s = parse_boot(Path(a.files[0]).read_bytes())
    k0 = unpatch(k)
    if k0 != k:
        print(f"input was patched: original kernel restored ({len(k0)} B)")
    if a.unpatch:
        Path(a.files[1]).write_bytes(build_boot(hdr, k0, r, s))
        print(f"wrote {a.files[1]} (unpatched)")
        return
    fd = Path(a.files[1]).read_bytes()
    fd_base = int(a.fd_base, 0)
    out = build_boot(hdr, patch(k0, Path(a.shim).read_bytes(), fd, fd_base), r, s)
    so, fo = check(k0, out, r, s, fd, fd_base)
    Path(a.files[2]).write_bytes(out)
    print(f"wrote {a.files[2]}: {len(out)} B, kernel {len(k0)} -> {u32(out, 8)} B, shim at Image+{so:#x}, FD at Image+{fo:#x} "
          f"({len(fd)} B -> {fd_base:#x}), image_size {u64(k0, 0x10):#x} -> {u64(out, PAGE + 0x10):#x}")


if __name__ == "__main__":
    main()
