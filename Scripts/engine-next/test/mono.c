/* Runs a C# program in a Unity game's own Mono runtime, without the game: no
 * window, no Steam. Then shuts Mono down the way a Unity game does when the
 * player quits.
 *
 *   mono <mono-2.0-bdwgc.dll> <folder of mscorlib.dll> <program.exe> [argument]...
 */
#include <windows.h>
#include <stdio.h>

typedef void MonoDomain, MonoAssembly;

#define LOAD(result, name, ...) \
    result (__cdecl *name)(__VA_ARGS__) = (void *)GetProcAddress(mono, #name); \
    if (!name) { printf("no %s in the runtime\n", #name); return 3; }

int main(int argc, char **argv)
{
    HMODULE mono;
    MonoDomain *domain;
    MonoAssembly *program;
    int code;

    if (argc < 4) return 2;
    if (!(mono = LoadLibraryA(argv[1]))) { printf("cannot load %s: %lu\n", argv[1], GetLastError()); return 3; }
    LOAD(void, mono_set_dirs, const char *, const char *)
    LOAD(void, mono_set_assemblies_path, const char *)
    LOAD(MonoDomain *, mono_jit_init_version, const char *, const char *)
    LOAD(MonoAssembly *, mono_domain_assembly_open, MonoDomain *, const char *)
    LOAD(int, mono_jit_exec, MonoDomain *, MonoAssembly *, int, char **)
    LOAD(void, mono_jit_cleanup, MonoDomain *)

    mono_set_dirs(argv[2], argv[2]);
    mono_set_assemblies_path(argv[2]);
    domain = mono_jit_init_version("test", "v4.0.30319");
    if (!domain || !(program = mono_domain_assembly_open(domain, argv[3]))) { printf("cannot open %s\n", argv[3]); return 3; }
    code = mono_jit_exec(domain, program, argc - 3, argv + 3);
    printf("main returned %d\n", code);
    fflush(stdout);
    mono_jit_cleanup(domain);
    printf("runtime shut down\n");
    return code;
}
