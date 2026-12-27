// SPDX-License-Identifier: MIT
//
// FEX's Unix helper for Wine, for macOS on Apple Silicon.
//
// FEX's emulator modules are Windows (PE) code. The few things they need from
// the host kernel go through this library, which Wine loads beside them by
// name (libarm64ecfex.so, libwow64fex.so). FEX's own version of this file
// (Source/Windows/UnixLib/FEXUnixLib.cpp) is written for Linux: it reaches
// the kernel through prctl(), which macOS does not have. This is the same
// interface on macOS. The argument structs and the number of functions come
// from FEX's FEXUnixLib.h, so a function added or a struct changed there
// fails this build. A change of order would not: the table at the end is
// read against that header's enum at every new FEX version.
//
// What macOS offers, and what it does not:
//   - x86's memory ordering (TSO) in hardware: thread_set_x86_64_compat(),
//     per thread, not inherited by new threads. Needs the cross-architecture
//     entitlement on the process.
//   - Memory that is writable and executable at once, but for each thread only
//     one of the two at a time: JIT memory (MAP_JIT), which Wine hands out when
//     FEX asks for it (patches/wine/0009). FEX switches the thread that writes
//     new code through SetJITWriteProtect; other threads go on running theirs.
//   - No kernel handling of unaligned atomics, no naming of memory regions,
//     no transparent huge pages, no CPU index in TPIDRRO_EL0 that FEX may
//     rely on: each is answered "not supported" and FEX takes its fallback.
//   - FEX's statistics region (read by its Linux tools) is not provided.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <type_traits>
#include <mach/kern_return.h>
#include <mach/mach_traps.h>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>

#include "FEXUnixLib.h"

using NTSTATUS = int32_t;
using unixlib_entry_t = NTSTATUS (*)(void*);

constexpr NTSTATUS STATUS_SUCCESS = 0;
constexpr NTSTATUS STATUS_NOT_SUPPORTED = 0xC00000BB;
constexpr NTSTATUS STATUS_INTERNAL_ERROR = 0xC00000E5;

// FEX_UNIXLIB_TRACE=1 in the environment prints what the kernel answered.
static const bool Trace = getenv("FEX_UNIXLIB_TRACE") != nullptr;

static NTSTATUS SetHardwareTSOControl(void* _Args) {
  auto Args = reinterpret_cast<const FEXUnixLib_SetHardwareTSOControlArgs*>(_Args);
  const kern_return_t Result = thread_set_x86_64_compat(Args->Enable ? 1 : 0);
  if (Trace) {
    fprintf(stderr, "fexunixlib: hardware TSO %s: %s (0x%x)\n", Args->Enable ? "on" : "off",
            Result == KERN_SUCCESS ? "ok" : "refused", Result);
  }
  return Result == KERN_SUCCESS ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
}

static NTSTATUS SetKernelUnalignedAtomicControl(void*) {
  return STATUS_NOT_SUPPORTED;
}

// FEX only asks for Linux's huge-page advice here (MADV_HUGEPAGE and
// MADV_NOHUGEPAGE), which has no macOS counterpart. Nothing to do; FEX does
// not read the result.
static NTSTATUS Madvise(void*) {
  return STATUS_NOT_SUPPORTED;
}

static NTSTATUS SetVMAName(void*) {
  return STATUS_NOT_SUPPORTED;
}

static NTSTATUS GetSHMStatsVMA(void*) {
  return STATUS_NOT_SUPPORTED;
}

static NTSTATUS DeleteSHMStatsFile(void*) {
  return STATUS_SUCCESS;
}

static NTSTATUS MapFile(void* _Args) {
  auto Args = reinterpret_cast<FEXUnixLib_MapFile*>(_Args);
  // Wine duplicated the descriptor for this call; it is ours to close.
  Args->Result = mmap(nullptr, Args->MapSize, PROT_READ, MAP_SHARED, Args->FD, 0);
  close(Args->FD);
  if (Args->Result == MAP_FAILED) {
    Args->Result = nullptr;
    return STATUS_INTERNAL_ERROR;
  }
  return STATUS_SUCCESS;
}

static NTSTATUS GetPID(void* _Args) {
  auto Args = reinterpret_cast<FEXUnixLib_GetPID*>(_Args);
  Args->Result = static_cast<uint32_t>(getpid());
  return STATUS_SUCCESS;
}

// 1 means supported; anything else sends FEX to its fallback.
static NTSTATUS CheckSupportsTPIDRRO_CPU(void* _Args) {
  auto Args = reinterpret_cast<FEXUnixLib_CheckSupportsTPIDRRO_CPU*>(_Args);
  Args->Result = 0;
  return STATUS_SUCCESS;
}

static NTSTATUS SetJITWriteProtect(void* _Args) {
  auto Args = reinterpret_cast<const FEXUnixLib_SetJITWriteProtect*>(_Args);
  if (!pthread_jit_write_protect_supported_np()) {
    return STATUS_NOT_SUPPORTED;
  }
  pthread_jit_write_protect_np(Args->Protect);
  return STATUS_SUCCESS;
}

extern "C" __attribute__((visibility("default"))) const unixlib_entry_t __wine_unix_call_funcs[] = {
  SetHardwareTSOControl,
  SetKernelUnalignedAtomicControl,
  Madvise,
  SetVMAName,
  GetSHMStatsVMA,
  DeleteSHMStatsFile,
  MapFile,
  GetPID,
  CheckSupportsTPIDRRO_CPU,
  SetJITWriteProtect,
};

static_assert(sizeof(__wine_unix_call_funcs) / sizeof(__wine_unix_call_funcs[0]) ==
              static_cast<std::underlying_type_t<FEXUnixLibFunctions>>(FEXUnixLibFunctions::MAX));
