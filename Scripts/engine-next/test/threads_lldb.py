# Run inside lldb by threads.sh: writes down each thread's Windows registers and
# stack, and where the program's DLLs are, as JSON.
#
# A thread inside a system call has its Windows registers in Wine's syscall
# frame, which is where the dispatcher's stack pointer points (x0 to x28, fp,
# lr, sp, pc). Any other thread's registers are its own. x18 holds the TEB.

import json
import os
import struct

import lldb

DISPATCHERS = ("__wine_syscall_dispatcher", "__wine_unix_call_dispatcher")


def __lldb_init_module(debugger, _):
    process = debugger.GetSelectedTarget().GetProcess()
    error = lldb.SBError()

    def read(address, size):
        data = process.ReadMemory(address, size, error) if address else None
        return data if error.Success() else None

    def quad(address):
        data = read(address, 8)
        return struct.unpack("<Q", data)[0] if data else 0

    def stack(address, limit):
        data = b""
        while len(data) < limit:
            part = read(address + len(data), 0x100)
            if not part:
                break
            data += part
        return data

    def chain(fp):
        found = []
        while len(found) < 60:
            pair = read(fp, 16)
            if not pair:
                break
            following, lr = struct.unpack("<QQ", pair)
            found.append(lr)
            if following <= fp:
                break
            fp = following
        return found

    threads, peb = [], 0
    for thread in process:
        unix = [frame.name for frame in thread if frame.name]
        entry = {"mach": thread.GetThreadID(), "name": thread.GetName() or "", "unix": unix[:4]}
        registers = None
        for frame in thread:
            if frame.name in DISPATCHERS:
                data = read(frame.GetSP(), 33 * 8)
                if data:
                    registers = struct.unpack("<33Q", data)
        if registers is None:
            top = thread.GetFrameAtIndex(0)
            names = ["x%d" % i for i in range(29)] + ["fp", "lr", "sp", "pc"]
            registers = [top.FindRegister(name).GetValueAsUnsigned() for name in names]
        teb = registers[18]
        if teb and quad(teb + 0x30) == teb:
            area = quad(teb + 0x1788)
            flags = read(area, 2) if area else None
            entry.update(
                tid=quad(teb + 0x48), x=list(registers[:29]), lr=registers[30], sp=registers[31], pc=registers[32],
                chain=chain(registers[29]), stack=stack(registers[31], 0x10000).hex(),
                simulating=bool(flags and flags[0]), in_callback=bool(flags and flags[1]))
            peb = quad(teb + 0x60)
        threads.append(entry)

    modules = []
    if peb:
        head = quad(peb + 0x18) + 0x10
        current = quad(head)
        while current and current != head and len(modules) < 1000:
            name = read(quad(current + 0x60), quad(current + 0x58) & 0xFFFF)
            modules.append((quad(current + 0x30), quad(current + 0x40) & 0xFFFFFFFF, name.decode("utf-16le") if name else "?"))
            current = quad(current)

    with open(os.environ["THREADS_OUT"], "w") as out:
        json.dump({"threads": threads, "modules": modules}, out)
