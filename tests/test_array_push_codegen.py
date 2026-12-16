"""Codegen-lock test: verify Array<u32>::push and emplace fill loops keep len in a register."""

import argparse
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parents[1]

PROBE_SOURCE = r"""
#include "base/array.h"
#include <stddef.h>

static_assert(offsetof(iw::Array<iw::u32>, data) == 0, "expected data at offset 0");
static_assert(offsetof(iw::Array<iw::u32>, len) == 8, "expected len at offset 8");
static_assert(offsetof(iw::Array<iw::u32>, cap) == 12, "expected cap at offset 12");

extern "C" IW_NOINLINE void iw_codegen_array_push_fill(iw::Array<iw::u32>* a, iw::u32 n) {
  a->clear();
  for (iw::u32 i = 0; i < n; i++) a->push(i * 3);
}

extern "C" IW_NOINLINE void iw_codegen_array_emplace_fill(iw::Array<iw::u32>* a, iw::u32 n) {
  a->clear();
  for (iw::u32 i = 0; i < n; i++) a->emplace(i * 3);
}

extern "C" IW_NOINLINE void iw_codegen_array_push_append(iw::Array<iw::u32>* a, iw::u32 n) {
  for (iw::u32 i = 0; i < n; i++) a->push(i * 3);
}

// Negative control: the old post-increment pattern writes len before the element store,
// forcing a reload of a->len on every iteration because data[n] (u32) may alias a->len (u32).
extern "C" IW_NOINLINE void iw_codegen_broken_postinc_fill(iw::Array<iw::u32>* a, iw::u32 n) {
  a->clear();
  for (iw::u32 i = 0; i < n; i++) {
    if (a->len == a->cap) a->grow_for(a->len + 1);
    IW_NEW(a->data + a->len++) iw::u32(i * 3);
  }
}
"""

POSITIVE_FUNCS = (
    "iw_codegen_array_push_fill",
    "iw_codegen_array_emplace_fill",
    "iw_codegen_array_push_append",
)
NEGATIVE_FUNC = "iw_codegen_broken_postinc_fill"


def discover_compiler(explicit):
    if explicit:
        return explicit
    if os.name == "nt":
        found = shutil.which("clang-cl")
        if found:
            return found
        candidates = []
        local = os.environ.get("LOCALAPPDATA")
        if local:
            for d in sorted(Path(local, "Programs").glob("clang+llvm-*"), reverse=True):
                candidates.append(d / "bin" / "clang-cl.exe")
        prog = os.environ.get("ProgramFiles")
        if prog:
            candidates.append(Path(prog) / "LLVM" / "bin" / "clang-cl.exe")
        for c in candidates:
            if c.is_file():
                return str(c)
        return "clang-cl"
    return os.environ.get("CXX") or shutil.which("clang++-23") or shutil.which("clang++") or "clang++"


def discover_objdump(compiler):
    resolved = shutil.which(compiler) if Path(compiler).parent == Path(".") else compiler
    comp_path = Path(resolved or compiler)
    suffix = ".exe" if os.name == "nt" else ""
    ver_match = re.search(r"-(\d+)$", comp_path.stem)
    names = []
    if ver_match:
        names.append(f"llvm-objdump-{ver_match.group(1)}")
    for name in ("llvm-objdump-23", "llvm-objdump"):
        if name not in names:
            names.append(name)
    if comp_path.parent != Path(".") or comp_path.is_file():
        for name in names:
            sibling = comp_path.parent / f"{name}{suffix}"
            if sibling.is_file():
                return str(sibling)
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    return None


def is_arm64_host():
    m = platform.machine().lower()
    return m in ("arm64", "aarch64")


def parse_objdump_functions(text, arm64=False):
    """Map probe C function name -> list of (label_or_addr, mnemonic, operands)."""
    funcs = {}
    current = None
    wanted = set(POSITIVE_FUNCS) | {NEGATIVE_FUNC}
    for line in text.splitlines():
        m = re.match(r"^[0-9a-fA-F]+\s+<([^>]+)>:\s*$", line)
        if m:
            raw_sym = m.group(1)
            bare = raw_sym[1:] if raw_sym.startswith("_") else raw_sym
            if bare in wanted:
                current = bare
                funcs[current] = []
            else:
                current = None
            continue
        if current is None:
            continue
        ins = re.match(r"^\s*([0-9a-fA-F]+):\s+(?:[0-9a-fA-F]{2}\s+)+([a-zA-Z][a-zA-Z0-9._]*)(?:\s+(.*))?$", line)
        if not ins:
            # ARM64 llvm-objdump prints 32-bit hex word instead of byte pairs.
            ins = re.match(r"^\s*([0-9a-fA-F]+):\s+[0-9a-fA-F]{8}\s+([a-zA-Z][a-zA-Z0-9._]*)(?:\s+(.*))?$", line)
        if ins:
            addr = ins.group(1).lower()
            mnem = ins.group(2).lower()
            ops = (ins.group(3) or "").split("//")[0].split(";")[0]
            if not arm64:
                ops = ops.split("#")[0]
            ops = ops.strip().lower()
            funcs[current].append((addr, mnem, ops))
    return funcs


def parse_asm_functions(text, arm64=False):
    """Parse clang -S output into {func_name: [(label, mnemonic, operands)]}."""
    funcs = {}
    current = None
    pending_label = None
    wanted = set(POSITIVE_FUNCS) | {NEGATIVE_FUNC}
    for raw in text.splitlines():
        line = raw.split(";")[0].split("//")[0].strip()
        if not line:
            continue
        if not arm64:
            if line.startswith("#"):
                continue
            if "#" in line:
                line = line.split("#", 1)[0].strip()
                if not line:
                    continue
        lbl = re.match(r'^"?([^"\s:]+)"?:$', line)
        if lbl:
            name = lbl.group(1)
            bare = name[1:] if name.startswith("_") else name
            if bare in wanted:
                current = bare
                funcs[current] = []
                pending_label = None
            elif current is not None and (name.startswith(".") or name.startswith("LBB") or name.startswith("$L")):
                if pending_label is None or name.startswith((".LBB", "LBB", "$LBB")):
                    pending_label = name.lower()
            elif current is not None and name.startswith(("Ltmp", "Lfunc_", "Leh_")):
                pass
            else:
                current = None
                pending_label = None
            continue
        if current is None or line.startswith("."):
            continue
        parts = line.split(None, 1)
        mnem = parts[0].lower()
        ops = parts[1].strip().lower() if len(parts) > 1 else ""
        funcs[current].append((pending_label or "", mnem, ops))
        pending_label = None
    return funcs


def x86_target_index(insns, target_str, is_objdump):
    if is_objdump:
        m = re.search(r"0x([0-9a-f]+)", target_str)
        if not m:
            return None
        want = m.group(1).lstrip("0") or "0"
        for idx, (addr, _, _) in enumerate(insns):
            if (addr.lstrip("0") or "0") == want:
                return idx
        return None
    want = target_str.strip()
    for idx, (lbl, _, _) in enumerate(insns):
        if lbl == want:
            return idx
    return None


def split_operands(ops):
    out = []
    depth = 0
    cur = []
    for ch in ops:
        if ch == "[":
            depth += 1
        elif ch == "]":
            depth -= 1
        if ch == "," and depth == 0:
            out.append("".join(cur).strip())
            cur = []
        else:
            cur.append(ch)
    if cur:
        out.append("".join(cur).strip())
    return out


def analyze_x86_64(func_name, insns, is_objdump):
    """Return list of invariant violations for the hot inner fill loop on x86-64."""
    branch_mnems = {"jne", "jnz", "jb", "jl", "jae", "jge", "jbe", "jle", "ja", "jg", "je", "jz", "jmp"}
    len_store_re = re.compile(r"dword ptr \[([a-z0-9]+)\s*\+\s*(?:0x8|8)\]$")
    mem_re = re.compile(r"\[([^\]]+)\]")

    candidates = []
    for end_idx, (_, mnem, ops) in enumerate(insns):
        if mnem not in branch_mnems:
            continue
        start_idx = x86_target_index(insns, ops, is_objdump)
        if start_idx is None or start_idx >= end_idx:
            continue
        body = insns[start_idx:end_idx + 1]
        if any(m == "call" for _, m, _ in body):
            continue
        base_reg = None
        len_store_pos = None
        for i, (_, m, o) in enumerate(body):
            if m != "mov":
                continue
            parts = split_operands(o)
            if len(parts) == 2:
                lm = len_store_re.match(parts[0])
                if lm:
                    base_reg = lm.group(1)
                    len_store_pos = i
                    break
        if base_reg is not None:
            candidates.append((len(body), start_idx, end_idx, body, base_reg, len_store_pos))

    if not candidates:
        return [f"{func_name}: could not locate call-free hot fill loop writing Array::len ([reg + 0x8])"]

    # Pick the tightest call-free loop containing the len store.
    candidates.sort(key=lambda item: item[0])
    _, _, _, body, base_reg, len_store_pos = candidates[0]

    len_mem_re = re.compile(rf"\[\s*{re.escape(base_reg)}\s*\+\s*(?:0x8|8)\s*\]")
    elem_store_pos = None
    reloads = []

    for i, (addr, m, o) in enumerate(body):
        parts = split_operands(o)
        if m == "mov" and len(parts) == 2:
            dst, src = parts
            if len_mem_re.search(src):
                reloads.append(f"{addr}: {m} {o}")
            if dst.startswith("dword ptr [") and not len_mem_re.search(dst):
                mm = mem_re.search(dst)
                if mm and not re.match(rf"^{re.escape(base_reg)}\b", mm.group(1).strip()):
                    if elem_store_pos is None:
                        elem_store_pos = i
        else:
            # Any non-mov instruction referencing [base + 0x8] reads len from memory.
            if any(len_mem_re.search(p) for p in parts):
                reloads.append(f"{addr}: {m} {o}")

    errors = []
    if reloads:
        errors.append(f"{func_name}: hot loop reloads Array::len from memory: {'; '.join(reloads)}")
    if elem_store_pos is None:
        errors.append(f"{func_name}: hot loop missing element store to data[n]")
    elif len_store_pos < elem_store_pos:
        errors.append(f"{func_name}: hot loop stores Array::len before element store (store-forwarding hazard)")
    return errors


def analyze_arm64(func_name, insns, is_objdump):
    """Return list of invariant violations for the hot inner fill loop on ARM64."""
    branch_re = re.compile(r"^(?:b(?:\.[a-z]+)?|cbn?z|tbn?z)$")
    len_store_re = re.compile(r"^w[0-9]+,\s*\[(x[0-9]+|sp),\s*#(?:8|0x8)\]$")
    candidates = []
    for end_idx, (_, mnem, ops) in enumerate(insns):
        if not branch_re.match(mnem):
            continue
        target = split_operands(ops)[-1]
        start_idx = x86_target_index(insns, target, is_objdump)
        if start_idx is None or start_idx >= end_idx:
            continue
        body = insns[start_idx:end_idx + 1]
        if any(m in ("bl", "blr") for _, m, _ in body):
            continue
        base_reg = None
        len_store_pos = None
        for i, (_, m, o) in enumerate(body):
            if m in ("str", "stur"):
                lm = len_store_re.match(o)
                if lm:
                    base_reg = lm.group(1)
                    len_store_pos = i
                    break
        if base_reg is not None:
            candidates.append((len(body), start_idx, end_idx, body, base_reg, len_store_pos))

    if not candidates:
        return [f"{func_name}: could not locate call-free hot fill loop writing Array::len ([reg, #8])"]

    candidates.sort(key=lambda item: item[0])
    _, _, _, body, base_reg, len_store_pos = candidates[0]

    len_load_re = re.compile(rf"\[{re.escape(base_reg)},\s*#(?:8|0x8)\]")
    ldp_base_re = re.compile(rf"\[{re.escape(base_reg)}\]")
    elem_store_pos = None
    reloads = []
    for i, (addr, m, o) in enumerate(body):
        if m in ("ldr", "ldur", "ldp") and len_load_re.search(o):
            reloads.append(f"{addr}: {m} {o}")
        elif m == "ldp" and ldp_base_re.search(o):
            # ldp xA, xB, [base] loads bytes [0..15], covering len at offset 8.
            parts = split_operands(o)
            if parts and parts[0].startswith("x"):
                reloads.append(f"{addr}: {m} {o}")
        if m in ("str", "stur") and not len_load_re.search(o):
            if o.startswith("w") and f"[{base_reg}" not in o:
                if elem_store_pos is None:
                    elem_store_pos = i

    errors = []
    if reloads:
        errors.append(f"{func_name}: hot loop reloads Array::len from memory: {'; '.join(reloads)}")
    if elem_store_pos is None:
        errors.append(f"{func_name}: hot loop missing element store to data[n]")
    elif len_store_pos < elem_store_pos:
        errors.append(f"{func_name}: hot loop stores Array::len before element store (store-forwarding hazard)")
    return errors


def compile_and_disassemble(compiler, objdump, use_asm, tmpdir):
    src = Path(tmpdir) / "probe.cpp"
    src.write_text(PROBE_SOURCE, encoding="utf-8")
    cl = Path(compiler).stem.lower() == "clang-cl"
    arm64 = is_arm64_host()

    if objdump and not use_asm:
        obj = Path(tmpdir) / ("probe.obj" if cl else "probe.o")
        if cl:
            cmd = [compiler, "/nologo", "/c", "/std:c++20", "/O2", "/DNDEBUG", "/utf-8",
                   "/Isrc", "/DIW_DEBUG=0", str(src), f"/Fo{obj}"]
        else:
            cmd = [compiler, "-c", "-std=c++20", "-O2", "-DNDEBUG", "-fno-exceptions", "-fno-rtti",
                   "-Isrc", "-DIW_DEBUG=0", str(src), "-o", str(obj)]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            sys.exit(f"compile failed:\n{res.stdout}\n{res.stderr}")
        od_cmd = [objdump, "-d"]
        if not arm64:
            od_cmd.append("--x86-asm-syntax=intel")
        od_cmd.append(str(obj))
        od = subprocess.run(od_cmd, capture_output=True, text=True)
        if od.returncode != 0:
            sys.exit(f"objdump failed:\n{od.stdout}\n{od.stderr}")
        return parse_objdump_functions(od.stdout, arm64=arm64), True, arm64

    asm = Path(tmpdir) / "probe.s"
    if cl:
        cmd = [compiler, "/nologo", "/std:c++20", "/O2", "/DNDEBUG", "/utf-8",
               "/Isrc", "/DIW_DEBUG=0", "/clang:-S", f"/clang:-o{asm}"]
        if not arm64:
            cmd.append("/clang:-masm=intel")
        cmd.append(str(src))
    else:
        cmd = [compiler, "-S", "-std=c++20", "-O2", "-DNDEBUG", "-fno-exceptions", "-fno-rtti",
               "-Isrc", "-DIW_DEBUG=0", str(src), "-o", str(asm)]
        if not arm64:
            cmd.append("-masm=intel")
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        sys.exit(f"compile (-S) failed:\n{res.stdout}\n{res.stderr}")
    return parse_asm_functions(asm.read_text(encoding="utf-8"), arm64=arm64), False, arm64


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", default=None)
    parser.add_argument("--objdump", default=None)
    parser.add_argument("--asm", action="store_true", help="inspect compiler -S output instead of objdump")
    args = parser.parse_args()

    os.chdir(ROOT)
    compiler = discover_compiler(args.compiler)
    objdump = args.objdump or discover_objdump(compiler)
    Path("build").mkdir(exist_ok=True)
    with TemporaryDirectory(prefix="array-push-codegen-", dir="build") as tmpdir:
        funcs, is_objdump, arm64 = compile_and_disassemble(compiler, objdump, args.asm, tmpdir)

    analyze = analyze_arm64 if arm64 else analyze_x86_64
    failures = []
    for name in POSITIVE_FUNCS:
        if name not in funcs:
            failures.append(f"{name}: function missing from disassembly")
            continue
        failures.extend(analyze(name, funcs[name], is_objdump))

    if NEGATIVE_FUNC not in funcs:
        failures.append(f"{NEGATIVE_FUNC}: negative control missing from disassembly")
    else:
        neg_errors = analyze(NEGATIVE_FUNC, funcs[NEGATIVE_FUNC], is_objdump)
        if not neg_errors:
            failures.append(f"{NEGATIVE_FUNC}: negative control unexpectedly passed; codegen lock is vacuous")

    if failures:
        sys.exit("array push codegen lock failed:\n  " + "\n  ".join(failures))

    mode = "llvm-objdump" if (objdump and not args.asm) else "asm"
    print(f"{len(POSITIVE_FUNCS)} Array<u32> fill loops keep len in a register ({mode}); "
          "post-increment regression rejected")


if __name__ == "__main__":
    main()
