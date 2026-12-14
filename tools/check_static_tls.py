#!/usr/bin/env python3
"""Fail if a built plugin (.so) needs static TLS (offline, a check of the file only).

MPC loads plugins with dlopen into a running process. A thread-local variable with the initial-exec model makes the
loader put the plugin's WHOLE TLS block in the static TLS reserve, which glibc keeps small (a few KB) for dlopen. Mod
Runner's TLS block is 32 KB, so its dlopen failed on the device (2026-12-01, kit patch 07 had an initial-exec
variable): the journal showed "Attempting to load VST" and no "Creating VST instance". The offline tests link the
wrapper into the test program, where this cannot happen, so they did not catch it.

The linked .so shows it in two ways, and this checks both:
  - DT_FLAGS has DF_STATIC_TLS (some linkers set it, aarch64 ld 2.40 does not), and
  - a dynamic relocation of the initial-exec kind: R_AARCH64_TLS_TPREL64 (aarch64), R_X86_64_TPOFF64 / TPOFF32.
    (R_AARCH64_TLSIE_* in object code become these in a shared object.) TLS descriptors (R_AARCH64_TLSDESC) and the
    general-dynamic model are fine: the loader allocates those blocks per thread.
It also prints the PT_TLS size, for the record.

usage: check_static_tls.py <plugin.so>...      exit 1 if any file fails; one "ok" or "FAIL" line per file
"""
import struct
import sys

PT_LOAD, PT_DYNAMIC, PT_TLS = 1, 2, 7
DT_NULL, DT_PLTRELSZ, DT_RELA, DT_RELASZ, DT_RELAENT, DT_JMPREL, DT_FLAGS = 0, 2, 7, 8, 9, 23, 30
DF_STATIC_TLS = 0x10
EM_AARCH64, EM_X86_64 = 183, 62
IE_RELOCS = {EM_AARCH64: {1030: "R_AARCH64_TLS_TPREL64"},
             EM_X86_64: {18: "R_X86_64_TPOFF64", 23: "R_X86_64_TPOFF32"}}


def check(path):
    """-> (ok, text)"""
    b = open(path, "rb").read()
    if b[:4] != b"\x7fELF" or b[4] != 2 or b[5] != 1:
        return False, "not a 64-bit little-endian ELF file"
    machine = struct.unpack_from("<H", b, 18)[0]
    if machine not in IE_RELOCS:
        return False, f"machine {machine} is not aarch64 or x86-64"
    phoff, = struct.unpack_from("<Q", b, 32)
    phentsize, phnum = struct.unpack_from("<HH", b, 54)
    loads, dyn, tls = [], None, None
    for i in range(phnum):
        ptype, _flags, off, vaddr, _pa, filesz, memsz, _al = struct.unpack_from("<IIQQQQQQ", b, phoff + i * phentsize)
        if ptype == PT_LOAD:
            loads.append((vaddr, off, filesz))
        elif ptype == PT_DYNAMIC:
            dyn = (off, filesz)
        elif ptype == PT_TLS:
            tls = memsz

    def file_off(va):
        for v, o, n in loads:
            if v <= va < v + n:
                return o + va - v
        raise ValueError(f"address {va:#x} is in no PT_LOAD segment")

    d = {}
    if dyn:
        for k in range(dyn[1] // 16):
            tag, val = struct.unpack_from("<qQ", b, dyn[0] + 16 * k)
            if tag == DT_NULL:
                break
            d[tag] = val
    static_flag = bool(d.get(DT_FLAGS, 0) & DF_STATIC_TLS)
    ent = d.get(DT_RELAENT, 24) or 24
    ie = {}
    for at, size in ((DT_RELA, DT_RELASZ), (DT_JMPREL, DT_PLTRELSZ)):
        if at not in d or not d.get(size):
            continue
        o = file_off(d[at])
        for k in range(d[size] // ent):
            _off, info, _add = struct.unpack_from("<QQq", b, o + k * ent)
            name = IE_RELOCS[machine].get(info & 0xFFFFFFFF)
            if name:
                ie[name] = ie.get(name, 0) + 1
    tls_text = f"PT_TLS memsz {tls}" if tls is not None else "no PT_TLS"
    iet = ", ".join(f"{n} x{c}" for n, c in sorted(ie.items())) or "none"
    text = f"{tls_text}, DF_STATIC_TLS {'set' if static_flag else 'not set'}, initial-exec TLS relocations: {iet}"
    return not static_flag and not ie, text


def main(argv):
    if not argv:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        return 2
    bad = 0
    for p in argv:
        ok, text = check(p)
        if ok:
            print(f"ok   static TLS: {p}: {text}")
        else:
            bad += 1
            print(f"FAIL static TLS: {p}: {text} (MPC's dlopen can fail: no initial-exec TLS in a plugin)")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
