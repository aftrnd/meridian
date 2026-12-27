// An older Mac's graphics chip, pretended: a library inserted into every
// program of the engine. OLDER_CHIP is the Apple GPU family to be (7 = M1,
// 8 = M2, 9 = M3 and M4) and OLDER_CHIP_LOG the file that gets one line for
// each thing Metal is asked for that this family doesn't have, by Apple's
// feature table (developer.apple.com/metal/Metal-Feature-Set-Tables.pdf).
//
// The processor is an older one too: Wine asks the Hypervisor framework for
// the registers that say what it can do (patch 0001), and FEX writes its code
// by them. OLDER_CHIP_SILENT=1 has the framework answer nothing, as in a
// virtual Mac.
//
// Everything here ran on an M5 until Dec 26 2026, and engine 5.0.0 drew every
// Unreal game black on an M3: it asked for the macOS version, not the chip.
// The picture can still be right in this pretence, since the real chip draws
// it; the log is the answer.
#import <Hypervisor/Hypervisor.h>
#import <Metal/Metal.h>
#include <dlfcn.h>
#import <objc/runtime.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static long family = 9;
static long memory;                 // OLDER_CHIP_MEMORY: the Mac's memory in GB, 0 for this Mac's

static void missing(const char *what) {
    static struct { const char *what; } seen[64];
    static _Atomic int count;
    for (int i = 0; i < count && i < 64; i++) if (seen[i].what == what) return;
    int slot = atomic_fetch_add(&count, 1);
    if (slot < 64) seen[slot].what = what;
    const char *path = getenv("OLDER_CHIP_LOG");
    FILE *f = path ? fopen(path, "a") : stderr;
    if (!f) return;
    fprintf(f, "%s\t%d\tApple%ld\t%s\n", getprogname(), getpid(), family, what);
    if (path) fclose(f);
}

// Puts `make(old)` in place of every class's own answer to `name`.
static void replace(SEL name, id (^make)(IMP old)) {
    unsigned n = 0;
    Class *all = objc_copyClassList(&n);
    for (unsigned i = 0; i < n; i++) {
        unsigned m = 0;
        Method *own = class_copyMethodList(all[i], &m);
        for (unsigned j = 0; j < m; j++)
            if (method_getName(own[j]) == name)
                method_setImplementation(own[j], imp_implementationWithBlock(make(method_getImplementation(own[j]))));
        free(own);
    }
    free(all);
}

static void become(void) {
    replace(@selector(supportsFamily:), ^id(IMP old) {
        return [^BOOL(id me, MTLGPUFamily f) {
            if (f > 1000 && f < 2000 && f > 1000 + family) return NO;
            return ((BOOL (*)(id, SEL, MTLGPUFamily))old)(me, @selector(supportsFamily:), f);
        } copy];
    });
    replace(@selector(supportsTextureSampleCount:), ^id(IMP old) {
        return [^BOOL(id me, NSUInteger n) {
            if (n > 4) return NO;
            return ((BOOL (*)(id, SEL, NSUInteger))old)(me, @selector(supportsTextureSampleCount:), n);
        } copy];
    });
    if (memory) replace(@selector(recommendedMaxWorkingSetSize), ^id(IMP old) {
        return [^uint64_t(id me) { return (uint64_t)memory * 1024 * 1024 * 1024 * 2 / 3; } copy];
    });
    if (memory) replace(@selector(maxBufferLength), ^id(IMP old) {
        return [^NSUInteger(id me) { return (NSUInteger)memory * 1024 * 1024 * 1024 / 2; } copy];
    });

    // Apple10
    replace(@selector(setDepthTestMinBound:maxBound:), ^id(IMP old) {
        return [^void(id me, float low, float high) {
            if (family < 10 && (low != 0 || high != 1)) missing("depth bounds test");
            ((void (*)(id, SEL, float, float))old)(me, @selector(setDepthTestMinBound:maxBound:), low, high);
        } copy];
    });
    replace(@selector(newSamplerStateWithDescriptor:), ^id(IMP old) {
        return [^id(id me, MTLSamplerDescriptor *d) {
            if (family < 10 && d.lodBias != 0) missing("sampler LOD bias");
            if (family < 10 && d.reductionMode != MTLSamplerReductionModeWeightedAverage) missing("sampler min/max reduction");
            return ((id (*)(id, SEL, id))old)(me, @selector(newSamplerStateWithDescriptor:), d);
        } copy];
    });
    replace(@selector(newTextureWithDescriptor:), ^id(IMP old) {
        return [^id(id me, MTLTextureDescriptor *d) {
            if (family < 10 && (d.width > 16384 || d.height > 16384)) missing("texture over 16384");
            if (family < 10 && d.sampleCount > 4) missing("8 samples");
            return ((id (*)(id, SEL, id))old)(me, @selector(newTextureWithDescriptor:), d);
        } copy];
    });
    // Apple9
    SEL mesh = @selector(drawMeshThreadgroupsWithIndirectBuffer:indirectBufferOffset:threadsPerObjectThreadgroup:threadsPerMeshThreadgroup:);
    replace(mesh, ^id(IMP old) {
        return [^void(id me, id buffer, NSUInteger offset, MTLSize object, MTLSize threads) {
            if (family < 9) missing("indirect mesh draw");
            ((void (*)(id, SEL, id, NSUInteger, MTLSize, MTLSize))old)(me, mesh, buffer, offset, object, threads);
        } copy];
    });
}

static NSArray *devices(void) {
    NSArray *all = MTLCopyAllDevices();
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        if (getenv("OLDER_CHIP")) family = atol(getenv("OLDER_CHIP"));
        if (getenv("OLDER_CHIP_MEMORY")) memory = atol(getenv("OLDER_CHIP_MEMORY"));
        // the encoders' classes come with the driver, which is loaded now
        become();
        missing("pretending");      // so that an empty log is never taken for a pass
    });
    return all;
}
// What M1 to M3 lack (ARMv8.5 and 8.6), taken out of this Mac's answers.
#ifdef __arm64__
static hv_return_t (*real_feature_reg)(hv_vcpu_config_t, hv_feature_reg_t, uint64_t *);
static hv_return_t feature_reg(hv_vcpu_config_t config, hv_feature_reg_t reg, uint64_t *value) {
    #define FIELD(low) (15ull << (low))
    hv_return_t ret;
    if (getenv("OLDER_CHIP_SILENT")) return HV_UNSUPPORTED;
    if ((ret = real_feature_reg(config, reg, value))) return ret;
    switch (reg) {
    case HV_FEATURE_REG_ID_AA64PFR0_EL1:  *value &= ~FIELD(32); break;                  // SVE
    case HV_FEATURE_REG_ID_AA64PFR1_EL1:  *value &= ~(FIELD(8) | FIELD(24)); break;     // MTE, SME
    case HV_FEATURE_REG_ID_AA64ZFR0_EL1:
    case HV_FEATURE_REG_ID_AA64SMFR0_EL1: *value = 0; break;
    case HV_FEATURE_REG_ID_AA64ISAR1_EL1:                                               // BF16, I8MM: from M2 on
        if (!getenv("OLDER_CHIP") || atol(getenv("OLDER_CHIP")) < 8) *value &= ~(FIELD(44) | FIELD(52));
        break;
    case HV_FEATURE_REG_ID_AA64ISAR2_EL1: *value = 0; break;                            // WFxT, RPRES, MOPS, CSSC
    case HV_FEATURE_REG_ID_AA64MMFR0_EL1: *value &= ~FIELD(60); break;                  // ECV
    case HV_FEATURE_REG_ID_AA64MMFR1_EL1: *value &= ~FIELD(44); break;                  // AFP
    default: break;
    }
    return ret;
}
static void *lookup(void *handle, const char *name) {
    void *found = dlsym(handle, name);
    if (!found || !name || strcmp(name, "hv_vcpu_config_get_feature_reg")) return found;
    real_feature_reg = found;
    return feature_reg;
}
#endif
__attribute__((used, section("__DATA,__interpose"))) static struct { const void *new, *old; } swap[] = {
    { (const void *)devices, (const void *)MTLCopyAllDevices },
#ifdef __arm64__
    { (const void *)lookup, (const void *)dlsym },
#endif
};
