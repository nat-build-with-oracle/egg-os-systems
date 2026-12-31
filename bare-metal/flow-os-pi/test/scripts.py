#!/usr/bin/env python3
"""Two things about our own scripts that a test noticed too late, or none at all.

1. None has the name of a module of Python: each script beside it would take the file for that module. A test ended at once then, and that counted as passed.
2. Python 3.10 can read them all. Since 3.12 the same quotation marks may stand again inside an f-string, and an older one says "SyntaxError"."""
import io, pathlib, sys, tokenize

LAB = pathlib.Path(__file__).resolve().parent.parent
scripts = sorted(p for d in ("test", "tools") for p in (LAB / d).rglob("*.py")) + [LAB / "run", LAB / "prove"]


def too_new(text):
    """The places that only Python 3.12 and later can read: (line, why)"""
    around, found = [], []                                      # the quotation marks of the f-strings that we are in
    for t in tokenize.generate_tokens(io.StringIO(text).readline):
        kind = tokenize.tok_name[t.type]
        if kind == "FSTRING_END": around.pop()
        elif not around and kind != "FSTRING_START": continue
        elif kind in ("STRING", "FSTRING_START") and any(a in t.string for a in around) or kind == "FSTRING_MIDDLE" and any(a in t.string for a in around[:-1]):
            found.append((t.start[0], "the same quotation marks again inside an f-string"))
        elif kind == "STRING" and "\\" in t.string: found.append((t.start[0], "a backslash inside the braces of an f-string"))
        elif kind in ("NL", "COMMENT") and any(len(a) == 1 for a in around): found.append((t.start[0], "a new line inside the braces of an f-string"))
        if kind == "FSTRING_START": around.append(t.string.lstrip("rRbBfF"))
    return found


bad = [f"{p.name} has the name of a module of Python" for p in scripts if p.stem in sys.stdlib_module_names]
if sys.version_info < (3, 12):                                  # it says so by itself
    for p in scripts:
        try: compile(p.read_text(encoding="utf-8"), p.name, "exec")
        except SyntaxError as e: bad.append(f"{p.relative_to(LAB)}, line {e.lineno}: {e.msg}")
else:
    new = '''f"{a["b"]}"\nf"{f"{a}"}"\nf"{'"'}"\nf"{a['\\n']}"\nf"{\na}"\n'''
    old = '''f"{a['b']} {{ \\n" "{}"\nf\'\'\'{a["b"]} {a['c']}\'\'\'\nf"{f'{a}'}"\n'''
    assert len(too_new(new)) == 5 and not too_new(old), (too_new(new), too_new(old))
    bad += [f"{p.relative_to(LAB)}, line {line}: {why}" for p in scripts for line, why in too_new(p.read_text(encoding="utf-8"))]
print("\n".join(f"FAILED {b}" for b in bad) or f"ok     {len(scripts)} scripts: none has the name of a module of Python, and Python 3.10 can read them")
sys.exit(bool(bad))
