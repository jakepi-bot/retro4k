#!/usr/bin/env python3
"""Audit a Mach-O binary's load commands.

Prints the architectures, the rpaths and every dependency, classifying each as
resolvable or as a portability bug. An absolute path from the build machine
(Homebrew, MacPorts, /Users/...) means the binary dies at launch on any Mac
that does not have that exact file — which is invisible from `file`, from a
valid signature, and from a green CI run on the build host.

This is the check that catches "works on the runner, dies on the user's Mac".

Usage:
  verify-macho.py <macho> [<macho> ...]
  verify-macho.py --bundle "/path/Retro 4K.app" <macho> ...
  verify-macho.py --list <macho>          # just the dependencies, one per line

Exit status is non-zero if any dependency is unresolvable.
"""
import os
import struct
import sys

LC_REQ_DYLD = 0x80000000
LC_SEGMENT_64 = 0x19
LC_LOAD_DYLIB = 0x0C
LC_ID_DYLIB = 0x0D
LC_LOAD_WEAK_DYLIB = 0x18 | LC_REQ_DYLD
LC_RPATH = 0x1C | LC_REQ_DYLD
LC_REEXPORT_DYLIB = 0x1F | LC_REQ_DYLD
LC_LOAD_UPWARD_DYLIB = 0x23 | LC_REQ_DYLD

DYLIB_CMDS = (LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB, LC_REEXPORT_DYLIB,
              LC_LOAD_UPWARD_DYLIB, LC_ID_DYLIB)

CPU_TYPES = {0x0100000C: "arm64", 0x01000007: "x86_64", 7: "i386", 12: "arm"}

SYSTEM_PREFIXES = ("/usr/lib/", "/System/")


def parse(path):
    d = open(path, "rb").read()
    magic = struct.unpack("<I", d[:4])[0]
    if magic != 0xFEEDFACF:
        raise ValueError(f"not a 64-bit little-endian Mach-O (magic {magic:#x})")
    cputype, _sub, _ft, ncmds, _sz, _flags, _res = struct.unpack("<IIIIIII", d[4:32])
    off = 32
    deps, rpaths, ident = [], [], None
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack("<II", d[off:off + 8])
        if cmd in DYLIB_CMDS:
            nameoff = struct.unpack("<I", d[off + 8:off + 12])[0]
            name = d[off + nameoff:off + cmdsize].split(b"\0")[0].decode("utf-8", "replace")
            if cmd == LC_ID_DYLIB:
                ident = name
            else:
                deps.append(name)
        elif cmd == LC_RPATH:
            nameoff = struct.unpack("<I", d[off + 8:off + 12])[0]
            rpaths.append(d[off + nameoff:off + cmdsize].split(b"\0")[0]
                          .decode("utf-8", "replace"))
        off += cmdsize
    return CPU_TYPES.get(cputype, hex(cputype)), deps, rpaths, ident


def resolve(dep, rpaths, exec_dir):
    """Return the on-disk path a dependency resolves to, or None."""
    if dep.startswith("@rpath/"):
        tail = dep[len("@rpath/"):]
        for rp in rpaths:
            base = rp.replace("@executable_path", exec_dir) \
                     .replace("@loader_path", exec_dir)
            cand = os.path.normpath(os.path.join(base, tail))
            if os.path.exists(cand):
                return cand
        return None
    if dep.startswith(("@executable_path/", "@loader_path/")):
        return os.path.normpath(os.path.join(exec_dir, dep.split("/", 1)[1]))
    return dep if os.path.exists(dep) else None


def main():
    args = sys.argv[1:]
    bundle = None
    list_only = False
    if "--bundle" in args:
        i = args.index("--bundle")
        bundle = args[i + 1]
        del args[i:i + 2]
    if "--list" in args:
        list_only = True
        args.remove("--list")
    if not args:
        raise SystemExit(__doc__)

    if bundle:
        macos_dir = os.path.join(bundle, "Contents", "MacOS")
        exec_dir = macos_dir
    else:
        exec_dir = os.path.dirname(os.path.abspath(args[0]))

    bad = 0
    for path in args:
        try:
            arch, deps, rpaths, ident = parse(path)
        except (ValueError, struct.error) as e:
            print(f"  {path}: {e}")
            bad += 1
            continue

        if list_only:
            for dep in deps:
                print(dep)
            continue

        print(f"  {os.path.basename(path)}  [{arch}]")
        if ident:
            print(f"    id: {ident}")
        for rp in rpaths:
            print(f"    rpath: {rp}")
        if not deps:
            print("    (no dynamic dependencies)")
        for dep in deps:
            resolved = resolve(dep, rpaths, exec_dir)
            if dep.startswith(SYSTEM_PREFIXES):
                verdict = "system"
            elif resolved is None:
                verdict = "UNRESOLVABLE"
            elif bundle and os.path.abspath(resolved).startswith(os.path.abspath(bundle) + os.sep):
                verdict = "bundled"
            elif dep.startswith("@rpath/") or dep.startswith("@executable_path/"):
                verdict = "bundled"
            elif dep.startswith("/"):
                # an absolute path that exists here but lives outside the bundle:
                # it will not exist on the user's machine
                verdict = "NOT PORTABLE"
            else:
                verdict = "ok"
            if verdict in ("UNRESOLVABLE", "NOT PORTABLE"):
                bad += 1
            print(f"    {verdict:>12}  {dep}")

    if list_only:
        return 0
    if bad:
        print(f"\nFAIL: {bad} unresolvable or non-portable dependency(ies)")
        return 1
    print("\nOK: every dependency is a system library or inside the bundle")
    return 0


if __name__ == "__main__":
    sys.exit(main())
