# Prints what threads_lldb.py wrote down, with function names:
#   threads_show.py <json> <folder of Wine's DLLs> <llvm-symbolizer> [thread id]...

import json
import os
import re
import struct
import subprocess
import sys

data = json.load(open(sys.argv[1]))
folder, symbolizer = sys.argv[2:4]
wanted = [int(tid, 16) for tid in sys.argv[4:]]
names = {}


def place(address):
    for base, size, module in data["modules"]:
        if base <= address < base + size:
            return module, address - base
    return None


def resolve(addresses):
    """Ask for all the names at once, one run per DLL."""
    missing = {}
    for address in addresses:
        found = place(address)
        if found and found not in names:
            missing.setdefault(found[0], set()).add(found[1])
    for module, offsets in missing.items():
        offsets, path = sorted(offsets), os.path.join(folder, module.lower())
        lines = []
        if os.path.exists(path):
            run = subprocess.run([symbolizer, "--relative-address", "--no-inlines", "--functions=short", "-e", path],
                                 input="\n".join(hex(o) for o in offsets) + "\n", capture_output=True, text=True)
            lines = [block.split("\n") for block in run.stdout.strip().split("\n\n")]
        for index, offset in enumerate(offsets):
            name = lines[index][0] if index < len(lines) else "??"
            name = re.sub(r"\(.*", "", name) if name != "??" else ""
            names[(module, offset)] = f"{module}!{name}" if name else f"{module}+{offset:#x}"


def show(address):
    found = place(address)
    return names.get(found, hex(address)) if found else hex(address)


threads = [t for t in data["threads"] if not wanted or t.get("tid") in wanted]
for thread in threads:
    if "pc" in thread:
        raw = bytes.fromhex(thread["stack"])
        thread["trail"] = [v for (v,) in struct.iter_unpack("<Q", raw[:len(raw) // 8 * 8]) if place(v)]
resolve([a for t in threads if "pc" in t
         for a in [t["pc"], t["lr"], *t["chain"], *(t["trail"] if wanted else t["trail"][:12])]])

for thread in threads:
    label = f"{thread['tid']:04x}" if "tid" in thread else "----"
    state = "".join([" running x86 code" if thread.get("simulating") else "", " in an emulator callback" if thread.get("in_callback") else ""])
    print(f"thread {label} {thread['name']}{state}")
    if "pc" not in thread:
        print("    macOS side only:", " < ".join(thread["unix"][:3]))
        continue
    calls = [show(a) for a in [thread["pc"], thread["lr"], *thread["chain"]] if place(a)]
    print("    " + " < ".join(calls[:10]))
    if wanted or len(calls) < 4:
        trail = []
        for address in thread["trail"][: None if wanted else 12]:
            name = show(address)
            if not trail or trail[-1] != name:
                trail.append(name)
        print("    on the stack: " + ("\n        " if wanted else ", ").join(trail[:120]))
