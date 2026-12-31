#!/usr/bin/env python3
"""Does the test bite? Breaks ../src/rtc.c on purpose, in one place at a time, and looks whether fuzz.c catches it. Only in copies. First: ../build fuzz"""
import os, pathlib, subprocess, sys, tempfile
LAB = pathlib.Path(__file__).resolve().parents[1]; W = pathlib.Path(os.environ.get("RTC_WORK", LAB / ".work")); T = tempfile.TemporaryDirectory(prefix="bite-"); M = pathlib.Path(T.name); MBED = next(W.glob("mbedtls-*/include")).parent
for d in ("src", "test"): (M / d).mkdir()
(M / "src/rtc-mbedtls.h").write_text((LAB / "src/rtc-mbedtls.h").read_text())
faults = {
    "no fault": ("", ""),
    "a piece may be too long": ('if (n - 12 > sizeof s->data) return over(r, "a piece of a message is too long");', ""),
    "a message may be too long": ("if (r->message_n + s->n > RTC_MESSAGE) r->broken = true;", ""),
        "a label may be long": ("if (length > 63) length = 63;", "length = get16(m + 10) * 9000;"),
    "gaps are not counted": ("if (after(up_to, r->next - 1) || 12 + 4 * (size_t)gaps > n) return;", ""),
    "a chunk may be longer than its packet": ("if (length < 4 || at + length > n) return;", "if (length < 4) return;"),
    "an attribute may be longer than its packet": ("if (at + 4 + long_ > n) return NULL;", ""),
    "reports may be longer than their packet": ("if (at + length > n) return;\n        int what", "int what"),
    "an extension may be longer than its packet": ("if (at > n || !lock_turn", "if (!lock_turn"),
    "too many pieces wait": ("r->waiting + pieces > RTC_PIECES", "r->waiting + pieces > 3 * RTC_PIECES"),
    "a request to close may be longer than it is": ("|| get16(p + 2) > n) return;", ") return;"),
}
bad = 0
for name, (old, new) in faults.items():
    s = (LAB / "src/rtc.c").read_text()
    if old and s.count(old) != 1: print("?? not found:", name, s.count(old)); bad += 1; continue
    (M / "src/rtc.c").write_text(s.replace(old, new) if old else s); (M / "src/rtc.h").write_text((LAB / "src/rtc.h").read_text()); (M / "test/fuzz.c").write_text((LAB / "test/fuzz.c").read_text())
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-O1", "-g", '-DMBEDTLS_CONFIG_FILE="rtc-mbedtls.h"', f"-I{M}/src", f"-I{MBED}/include", f"-I{MBED}/library", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-w", "-o", M / "fuzz", M / "test/fuzz.c", W / "host/libmbed.a"], check=True)
    r = subprocess.run([M / "fuzz", "600000"], capture_output=True, text=True); caught = r.returncode != 0
    ok = caught == bool(old); bad += not ok
    print("ok " if ok else "BAD", name, "->", next((l.split("rtc.c:")[-1][:70] if "runtime error" in l else l[:90] for l in (r.stderr + r.stdout).splitlines() if "ERROR" in l or "runtime error" in l or "limits" in l), "nothing seen"), flush=True)
sys.exit(bool(bad))
