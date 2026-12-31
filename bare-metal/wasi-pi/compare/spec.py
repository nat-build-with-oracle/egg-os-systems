"""Puts an official test of WebAssembly (*.wast) into one file that spec.c can read without an operating system.

What one module alone cannot answer is left out and counted: modules that import something from another module or a memory, table or global of the test's
host, whatever is asked of a module after such a one had it in its hands, tests of the text format, names with a zero in them, and results where the
specification allows several. Of the tests for version 2.0 also: modules that it refuses and version 3.0 allows.
Each command: what (1 letter), the line in the test (4 bytes), then
  M I F L U   a module: slot, length, bytes. M has to open. I is invalid, F malformed, L cannot be linked, U fails when it starts: these must not open
  R T X A G   a call: slot, name, arguments, results. R returns this, T traps, X runs out of stack, A only has to come back, G is a global
  S           left out"""
import json, pathlib, struct, subprocess, sys

EXACT, NULL, SOME, CANONICAL, ARITHMETIC, LANES_F32, LANES_F64 = range(7)
TYPES = {"i32": 0x7f, "i64": 0x7e, "f32": 0x7d, "f64": 0x7c, "v128": 0x7b, "funcref": 0x70, "externref": 0x6f}
WIDTH = {"i8": 1, "i16": 2, "i32": 4, "i64": 8, "f32": 4, "f64": 8}


class LeftOut(Exception): pass


def number(text, size): return (int(text) & (1 << 8 * size) - 1).to_bytes(size, "little")


def wire(v):
    kind, lanes, bits, t = EXACT, bytes(4), b"", v.get("type")
    if t == "v128":
        size = WIDTH[v["lane_type"]]; out = []
        for i, lane in enumerate(v["value"]):
            if str(lane).startswith("nan"):
                kind = LANES_F32 if size == 4 else LANES_F64
                lanes = lanes[:i] + bytes([CANONICAL if lane == "nan:canonical" else ARITHMETIC]) + lanes[i + 1:]; out.append(bytes(size))
            else: out.append(number(lane, size))
        bits = b"".join(out)
    elif t in ("f32", "f64") and str(v["value"]).startswith("nan"): kind = CANONICAL if v["value"] == "nan:canonical" else ARITHMETIC
    elif t in WIDTH: bits = number(v["value"], WIDTH[t])
    elif t in ("funcref", "externref"):
        value = v.get("value")
        if value == "null": kind = NULL
        elif value is None: kind = SOME
        else: bits = number(value, 8)
    else: raise LeftOut(f"a value of type {t}")
    return struct.pack("<BB4s16s", TYPES[t], kind, lanes, bits.ljust(16, b"\0"))


def leb(b, at):
    value = shift = 0
    while True:
        value |= (b[at] & 127) << shift; shift += 7; at += 1
        if b[at - 1] < 128: return value, at


def imports(b):
    """(module, name, kind) of what a module imports. Nothing for a module that is broken before that"""
    at, found = 8, []
    try:
        while at < len(b):
            section = b[at]; size, at = leb(b, at + 1)
            if section == 2:
                n, p = leb(b, at)
                for _ in range(n):
                    words = []
                    for _ in range(2): k, p = leb(b, p); words.append(b[p:p + k].decode()); p += k
                    kind = b[p]; found.append((*words, kind))
                    if kind: break                             # not a function: what follows does not matter any more
                    _, p = leb(b, p + 1)
                return found
            at += size
    except (IndexError, UnicodeDecodeError): pass
    return found


HOST = {"print", "print_i32", "print_i64", "print_f32", "print_f64", "print_i32_f32", "print_f64_f64"}


def allowed_now(file): return not subprocess.run(["wasm-tools", "validate", "--features", "wasm3", file], capture_output=True).returncode


def script(wast, folder, old=False):
    folder.mkdir(parents=True, exist_ok=True)
    r = subprocess.run(["wasm-tools", "json-from-wast", wast, "--wasm-dir", folder, "-o", folder / "all.json"], capture_output=True, text=True)
    if r.returncode: raise LeftOut(r.stderr.strip().splitlines()[0])
    out, slots, current = [], {}, None                         # current: the slot of the last module, or None if that one was left out
    named, definitions, registered = 0, {}, {}                         # registered: a name for other modules, and the slot behind it

    def head(what, line): return what.encode() + struct.pack("<I", line)
    for c in json.loads((folder / "all.json").read_text())["commands"]:
        t, line = c["type"], c["line"]
        try:
            if t == "register": registered[c["as"]] = slots.get(c["name"]) if "name" in c else current; continue
            if t == "module_definition": definitions[c.get("name")] = c; continue
            if t == "module_instance": c = {**definitions[c.get("module")], "name": c.get("instance")}; t = "module"
            if "filename" in c:
                if t == "module" and "name" in c: slots[c["name"]] = None
                if t == "module": current = None
                if c.get("module_type") != "binary": raise LeftOut("the text format")
                b = (folder / c["filename"]).read_bytes()
                if t not in ("assert_malformed", "assert_invalid") and any(m != "spectest" or n not in HOST or k for m, n, k in imports(b)):
                    for m in {m for m, _, _ in imports(b)} & set(registered):          # it may write into their memories and tables
                        slot = registered[m]; registered[m] = None
                        slots = {n: None if s == slot else s for n, s in slots.items()}
                    raise LeftOut("it imports from another module")
                if old and t in ("assert_malformed", "assert_invalid") and allowed_now(folder / c["filename"]): raise LeftOut("version 3.0 allows it")
                what = {"module": "M", "assert_invalid": "I", "assert_malformed": "F", "assert_unlinkable": "L", "assert_uninstantiable": "U", "assert_trap": "U"}[t]
                slot = 23
                if t == "module":
                    slot = 0
                    if "name" in c:
                        named += 1; slot = named
                        if slot > 22: raise LeftOut("too many modules at once")
                        slots[c["name"]] = slot
                    current = slot
                out.append(head(what, line) + struct.pack("<BI", slot, len(b)) + b)
                continue
            a = c["action"]
            slot = slots.get(a["module"]) if "module" in a else current
            if slot is None: raise LeftOut("its module is left out")
            what = {"assert_return": "R", "assert_trap": "T", "assert_exhaustion": "X", "assert_exception": "T", "action": "A"}[t]
            if a["type"] == "get": what = "G"
            name = a["field"].encode()
            if len(name) > 255 or 0 in name: raise LeftOut("a name that C cannot say")
            args, results = [wire(v) for v in a.get("args", [])], [wire(v) for v in c.get("expected", [])]
            out.append(head(what, line) + struct.pack("<BI", slot, len(name)) + name + bytes([len(args)]) + b"".join(args) + bytes([len(results)]) + b"".join(results))
        except LeftOut: out.append(head("S", line))
    return b"".join(out)
