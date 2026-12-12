#!/usr/bin/env python3
# File:        tools/kernel_reach.py
# Module:      tools
# Author:      SH
# Created:     2026-12-12
# License:     MIT
# Description: Kernel reachability report. Compares the line tables and function
#              symbols of the gc'd and non-gc'd wasm builds from the `web-reach`
#              preset and prints markdown tables (see docs/kernel-reachability.md).
#
# Usage:  python tools/kernel_reach.py [build/web-reach] [path/to/emsdk/upstream/bin] > report.md

import os
import re
import subprocess
import sys
from collections import defaultdict

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = sys.argv[1] if len(sys.argv) > 1 else os.path.join(REPO, "build", "web-reach")
LLVM = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.expanduser("~"), "emsdk", "upstream", "bin")
KERNEL = os.path.join(REPO, "kernel")


def norm(p):
    return os.path.normpath(p).replace("\\", "/")


def tool(name, *args):
    exe = os.path.join(LLVM, name)
    return subprocess.run([exe] + list(args), capture_output=True, text=True, errors="replace", check=True).stdout


def live_lines(wasm):
    """{file: set(lines)} for every source line that still has code in the linked wasm."""
    out = defaultdict(set)
    dirs, files = {}, {}
    cur_name = None
    in_rows = False
    for ln in tool("llvm-dwarfdump", "--debug-line", wasm).splitlines():
        if ln.startswith("debug_line["):
            dirs, files, in_rows = {0: ""}, {}, False
            continue
        m = re.match(r'include_directories\[\s*(\d+)\] = "(.*)"', ln)
        if m:
            dirs[int(m.group(1))] = m.group(2).replace("\\\\", "\\")
            continue
        m = re.match(r"file_names\[\s*(\d+)\]:", ln)
        if m:
            cur_name = int(m.group(1))
            continue
        m = re.match(r'\s+name: "(.*)"', ln)
        if m and cur_name is not None:
            files[cur_name] = [m.group(1).replace("\\\\", "\\"), 0]
            continue
        m = re.match(r"\s+dir_index: (\d+)", ln)
        if m and cur_name in files:
            files[cur_name][1] = int(m.group(1))
            continue
        if ln.startswith("Address"):
            in_rows = True
            continue
        if in_rows and ln.startswith("0x"):
            parts = ln.split()
            line, fidx = int(parts[1]), int(parts[3])
            if "is_stmt" in parts[7:] and line > 0 and fidx in files:
                name, di = files[fidx]
                path = name if os.path.isabs(name) or re.match(r"^[A-Za-z]:", name) else os.path.join(dirs.get(di, ""), name)
                out[norm(path).lower()].add(line)
    return out


def functions(wasm):
    """Set of demangled function symbols defined in the wasm."""
    s = set()
    for ln in tool("llvm-nm", "-C", wasm).splitlines():
        parts = ln.split(None, 2)
        if len(parts) == 3 and parts[1] in ("t", "T", "w", "W"):
            s.add(parts[2])
    return s


def mangled_sizes(wasm):
    """{demangled function symbol: code size in bytes} (llvm-nm -S; the wasm name section is already demangled)."""
    d = {}
    for ln in tool("llvm-nm", "-S", wasm).splitlines():
        parts = ln.split(None, 3)
        if len(parts) == 4 and parts[2] in ("t", "T", "w", "W"):
            d[parts[3]] = int(parts[1], 16)
    return d


def address_taken(build):
    """Demangled names of functions whose address is taken (vtable slots, callbacks) in the kernel objects."""
    s = set()
    for d, _, fs in os.walk(os.path.join(build, "CMakeFiles", "lc_kernel.dir")):
        for f in fs:
            if f.endswith(".o"):
                for ln in tool("llvm-objdump", "-r", os.path.join(d, f)).splitlines():
                    if "TABLE_INDEX" in ln:
                        s.add(re.sub(r"\+\d+$", "", ln.split()[-1]))
    demangled = subprocess.run([os.path.join(LLVM, "llvm-cxxfilt")], input="\n".join(sorted(s)), capture_output=True,
                               text=True, errors="replace", check=True).stdout.splitlines()
    return set(demangled)


def classify(path):
    """(total, blank, comment, code) physical line counts of a source file."""
    total = blank = comment = 0
    in_block = False
    with open(path, "r", errors="replace") as f:
        for ln in f:
            total += 1
            t = ln.strip()
            if in_block:
                comment += 1
                if "*/" in t:
                    in_block = False
                continue
            if not t:
                blank += 1
            elif t.startswith("//"):
                comment += 1
            elif t.startswith("/*"):
                comment += 1
                if "*/" not in t:
                    in_block = True
    return total, blank, comment, total - blank - comment


def group_of(path):
    base = os.path.splitext(os.path.basename(path))[0]
    base = re.sub(r"^(SmApi|Sm|NLI_|NL_|N_)", "", base)
    if base.startswith("BSpline"):
        return "BSpline"
    m = re.match(r"[A-Z][a-z0-9]*", base)
    return m.group(0) if m else base


def main():
    gc = live_lines(os.path.join(BUILD, "kernel_check.wasm"))
    nogc = live_lines(os.path.join(BUILD, "kernel_check_nogc.wasm"))
    kroot = norm(KERNEL).lower()
    real_of = {}  # lower-case relative path -> real path on disk (the line tables are lower-cased above)
    for d, _, fs in os.walk(KERNEL):
        for f in fs:
            full = norm(os.path.join(d, f))
            real_of[full[len(kroot) + 1:].lower()] = full
    rows = []
    # The non-gc link occasionally lacks line rows that the gc'd link has (wasm-opt DWARF rewriting), so the
    # universe of code-bearing lines is the union of both; "not linked" is what only the non-gc link has.
    for path in set(nogc) | set(gc):
        if not path.startswith(kroot):
            continue
        kept = gc.get(path, set())
        lines = nogc.get(path, set()) | kept
        rel = path[len(kroot) + 1:]
        real = real_of.get(rel)
        if not real:
            continue
        tot, blank, com, code = classify(real)
        rows.append(dict(path=real[len(norm(KERNEL)) + 1:], phys=tot, blank=blank, comment=com, code=code,
                         live_all=len(lines), live_kept=len(kept)))
    # source files with no code at all in the line tables (headers with only declarations etc.) are ignored.

    def tot(key, rs=rows):
        return sum(r[key] for r in rs)

    print("## Totals (kernel/ only)\n")
    print("| metric | lines |\n|---|---:|")
    print(f"| physical lines in files that contain compiled code | {tot('phys')} |")
    print(f"| of which blank | {tot('blank')} |")
    print(f"| of which comment-only | {tot('comment')} |")
    print(f"| of which code-ish (neither) | {tot('code')} |")
    print(f"| blank + comment share of physical lines | {100.0 * (tot('blank') + tot('comment')) / max(1, tot('phys')):.1f}% |")
    print(f"| code-bearing lines (have machine code at -O0; union of both links) | {tot('live_all')} |")
    print(f"| code-bearing lines kept in the gc'd link | {tot('live_kept')} |")
    print(f"| code-bearing lines NOT linked | {tot('live_all') - tot('live_kept')} "
          f"({100.0 * (tot('live_all') - tot('live_kept')) / max(1, tot('live_all')):.1f}%) |")
    fa, fg = functions(os.path.join(BUILD, "kernel_check_nogc.wasm")), functions(os.path.join(BUILD, "kernel_check.wasm"))
    print(f"| function symbols, whole archive / gc'd link | {len(fa)} / {len(fg)} ({100.0 * (len(fa) - len(fg)) / max(1, len(fa)):.1f}% removed) |")
    print()
    sz_all, sz_gc = mangled_sizes(os.path.join(BUILD, "kernel_check_nogc.wasm")), mangled_sizes(os.path.join(BUILD, "kernel_check.wasm"))
    at = address_taken(BUILD)
    kept_at = [n for n in sz_gc if n in at]
    print("## Kept only because their address is taken (vtables / callbacks), upper bound\n")
    print("| metric | value |\n|---|---:|")
    print(f"| functions in kernel objects whose address is taken | {len(at)} |")
    print(f"| of those, present in the gc'd link | {len(kept_at)} ({100.0 * len(kept_at) / max(1, len(sz_gc)):.0f}% of all kept functions) |")
    print(f"| code bytes of those | {sum(sz_gc[n] for n in kept_at)} of {sum(sz_gc.values())} kept code bytes "
          f"({100.0 * sum(sz_gc[n] for n in kept_at) / max(1, sum(sz_gc.values())):.0f}%) |")
    print(f"| total code bytes, whole archive -> gc'd (-O0) | {sum(sz_all.values())} -> {sum(sz_gc.values())} |")
    print()

    def table(title, keyf, rs, limit=None):
        g = defaultdict(lambda: [0, 0, 0, 0])
        for r in rs:
            k = keyf(r)
            g[k][0] += 1
            g[k][1] += r["live_all"]
            g[k][2] += r["live_kept"]
            g[k][3] += r["phys"]
        print(f"## {title}\n")
        print("| group | files | code lines | kept | not linked | % unused | physical lines |\n|---|---:|---:|---:|---:|---:|---:|")
        for k, v in sorted(g.items(), key=lambda kv: -(kv[1][1] - kv[1][2]))[:limit]:
            print(f"| {k} | {v[0]} | {v[1]} | {v[2]} | {v[1] - v[2]} | {100.0 * (v[1] - v[2]) / max(1, v[1]):.0f} | {v[3]} |")
        print()

    table("By folder", lambda r: "/".join(r["path"].split("/")[:2]), rows)
    table("By subsystem (file-name prefix, top 40 by unused lines)", lambda r: group_of(r["path"]), rows, 40)

    dead = sorted((r for r in rows if r["live_kept"] == 0), key=lambda r: -r["live_all"])
    print(f"## Files with NOTHING linked ({len(dead)} files, {sum(r['live_all'] for r in dead)} code lines, {sum(r['phys'] for r in dead)} physical lines)\n")
    print("| file | code lines | physical lines |\n|---|---:|---:|")
    for r in dead:
        print(f"| {r['path']} | {r['live_all']} | {r['phys']} |")
    print()
    part = sorted((r for r in rows if r["live_kept"] > 0), key=lambda r: -(r["live_all"] - r["live_kept"]))[:30]
    print("## Partly used files (top 30 by unused code lines)\n")
    print("| file | code lines | kept | not linked | physical lines |\n|---|---:|---:|---:|---:|")
    for r in part:
        print(f"| {r['path']} | {r['live_all']} | {r['live_kept']} | {r['live_all'] - r['live_kept']} | {r['phys']} |")


if __name__ == "__main__":
    main()
