/* vklayerprobe.c: does the engine's vulkan-1.dll load Vulkan layers?
 *
 * Steam draws its overlay in a Vulkan game through a layer it registers under
 * HKLM\Software\Khronos\Vulkan\ImplicitLayers and switches on with an
 * environment variable. Wine's own vulkan-1.dll hands every call straight to
 * winevulkan and loads no layers, so the overlay never opened in a Vulkan
 * game; the engine ships the Khronos loader in its place (build-d3d9.sh).
 *
 * This lists the layers the loader offers, makes an instance and a device,
 * with no window, and names the Vulkan modules in the process. smoke-test.sh
 * registers vklayerprobe-layer.c the way Steam registers its overlay and
 * expects to find it listed, loaded, and the device made through it.
 */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>

static void modules(const char *when)
{
    HMODULE mods[512];
    DWORD needed = 0;
    if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &needed)) return;
    printf("modules %s:", when);
    for (DWORD i = 0; i < needed / sizeof(HMODULE) && i < 512; i++) {
        char name[MAX_PATH];
        if (!GetModuleFileNameA(mods[i], name, sizeof(name))) continue;
        const char *base = strrchr(name, '\\');
        base = base ? base + 1 : name;
        if (strstr(base, "vulkan") || strstr(base, "layer")) printf(" %s", base);
    }
    printf("\n");
}

int main(void)
{
    HMODULE lib = LoadLibraryA("vulkan-1.dll");
    char path[MAX_PATH] = "";
    if (!lib) { printf("RESULT FAIL LoadLibrary vulkan-1.dll: %lu\n", GetLastError()); return 1; }
    GetModuleFileNameA(lib, path, sizeof(path));
    printf("loader: %s\n", path);

    PFN_vkEnumerateInstanceLayerProperties enum_layers = (void *)GetProcAddress(lib, "vkEnumerateInstanceLayerProperties");
    PFN_vkCreateInstance create_instance = (void *)GetProcAddress(lib, "vkCreateInstance");
    PFN_vkGetInstanceProcAddr gipa = (void *)GetProcAddress(lib, "vkGetInstanceProcAddr");
    if (!enum_layers || !create_instance || !gipa) { printf("RESULT FAIL missing exports\n"); return 1; }

    uint32_t count = 0;
    VkLayerProperties layers[64];
    VkResult r = enum_layers(&count, NULL);
    printf("layers: result %d count %u\n", (int)r, count);
    if (count > 64) count = 64;
    if (count) enum_layers(&count, layers);
    for (uint32_t i = 0; i < count; i++) printf("  layer %s (%s)\n", layers[i].layerName, layers[i].description);

    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "vklayerprobe", .apiVersion = VK_API_VERSION_1_1 };
    VkInstanceCreateInfo info = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance instance = NULL;
    r = create_instance(&info, NULL, &instance);
    printf("vkCreateInstance: %d\n", (int)r);
    if (r != VK_SUCCESS) { printf("RESULT FAIL instance\n"); return 1; }
    modules("after instance");

    PFN_vkEnumeratePhysicalDevices enum_devices = (void *)gipa(instance, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties get_props = (void *)gipa(instance, "vkGetPhysicalDeviceProperties");
    PFN_vkCreateDevice create_device = (void *)gipa(instance, "vkCreateDevice");
    PFN_vkDestroyDevice destroy_device = (void *)gipa(instance, "vkDestroyDevice");
    PFN_vkDestroyInstance destroy_instance = (void *)gipa(instance, "vkDestroyInstance");

    VkPhysicalDevice devices[8];
    uint32_t device_count = 8;
    r = enum_devices(instance, &device_count, devices);
    printf("vkEnumeratePhysicalDevices: %d count %u\n", (int)r, device_count);
    if (r < 0 || !device_count) { printf("RESULT FAIL no device\n"); return 1; }
    for (uint32_t i = 0; i < device_count; i++) {
        VkPhysicalDeviceProperties props;
        get_props(devices[i], &props);
        printf("  device %s, Vulkan %u.%u.%u\n", props.deviceName, VK_VERSION_MAJOR(props.apiVersion),
               VK_VERSION_MINOR(props.apiVersion), VK_VERSION_PATCH(props.apiVersion));
    }

    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &priority };
    VkDeviceCreateInfo device_info = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue };
    VkDevice device = NULL;
    r = create_device(devices[0], &device_info, NULL, &device);
    printf("vkCreateDevice: %d\n", (int)r);
    modules("after device");
    if (r == VK_SUCCESS) destroy_device(device, NULL);
    destroy_instance(instance, NULL);
    printf(r == VK_SUCCESS ? "RESULT PASS\n" : "RESULT FAIL device\n");
    return r != VK_SUCCESS;
}
