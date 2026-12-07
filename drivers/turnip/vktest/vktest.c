/*
 * vktest.c - headless Vulkan test of Turnip (vulkan_freedreno.dll) on ruanwddm, without a Vulkan loader.
 * SPDX-License-Identifier: MIT. llvm-mingw (aarch64-w64-mingw32); build: windows/drivers/turnip/build.sh vktest.
 * Usage: vktest.exe [path\to\vulkan_freedreno.dll] [fill]   (default: the DLL next to the exe; "fill" skips the compute case)
 * TU_DEBUG defaults to "sysmem,noubwc,nolrz,startup" unless already set (it must be set before the DLL loads).
 *  1 vk_icdNegotiateLoaderICDInterfaceVersion, vkCreateInstance (1.3), the physical device: name, apiVersion, driver, memory types
 *  2 device + queue, a 64 KiB HOST_VISIBLE|HOST_COHERENT (not CACHED) buffer, prefilled 0xDEADBEEF through the mapping
 *  3 vkCmdFillBuffer 0x600DF111 + barrier to HOST, submit, fence wait (5 s), every dword checked
 *  4 compute: d[i] = i ^ 0xC0DE0000 (fill.comp, 256 x 64 invocations), submit, fence wait, every dword checked
 * Exit 0 = RESULT: PASS. One line per step. After a failed submit or fence timeout it prints RESULT: FAIL and exits without teardown.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include "fill_spv.h"

typedef VkResult (VKAPI_PTR *PFN_negotiate)(uint32_t *);
static PFN_vkGetInstanceProcAddr gipa;
static PFN_vkGetDeviceProcAddr gdpa;
static VkInstance inst;
static VkDevice dev;

#define FN(name) static PFN_##name name;
#define INST_FNS(X) X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties2) \
    X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr)
#define DEV_FNS(X) X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) \
    X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory) X(vkMapMemory) X(vkCreateCommandPool) X(vkDestroyCommandPool) \
    X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkResetCommandBuffer) X(vkCmdFillBuffer) \
    X(vkCmdPipelineBarrier) X(vkCreateFence) X(vkDestroyFence) X(vkResetFences) X(vkWaitForFences) X(vkQueueSubmit) \
    X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) \
    X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateComputePipelines) X(vkDestroyPipeline) \
    X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) \
    X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdDispatch) X(vkDeviceWaitIdle)
INST_FNS(FN)
DEV_FNS(FN)
#define LOAD_I(name) if (!(name = (PFN_##name)gipa(inst, #name))) { printf("missing %s\n", #name); return 0; }
#define LOAD_D(name) if (!(name = (PFN_##name)gdpa(dev, #name))) { printf("missing %s\n", #name); return 0; }
static int load_inst(void) { INST_FNS(LOAD_I) gdpa = vkGetDeviceProcAddr; return 1; }
static int load_dev(void) { DEV_FNS(LOAD_D) return 1; }

#define N_WORDS (65536u / 4u)
#define CHECK(what, call) do { VkResult r_ = (call); printf("%s = %d\n", what, r_); if (r_ != VK_SUCCESS) goto fail; } while (0)

static VkQueue queue;
static VkCommandBuffer cmd;
static VkFence fence;
static volatile uint32_t *map;
static int stuck;   /* a submit or fence wait failed: the GPU may still be busy, skip WaitIdle/teardown (each would block) */

static int submit_and_wait(const char *what)
{
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
    ULONGLONG t0 = GetTickCount64();
    VkResult r = vkQueueSubmit(queue, 1, &si, fence);
    printf("%s: vkQueueSubmit = %d\n", what, r);
    if (r != VK_SUCCESS) { stuck = 1; return 0; }
    r = vkWaitForFences(dev, 1, &fence, VK_TRUE, 5000000000ull);
    printf("%s: vkWaitForFences = %d (%llu ms)%s\n", what, r, GetTickCount64() - t0, r == VK_TIMEOUT ? "  TIMEOUT: GPU did not finish" : "");
    if (r != VK_SUCCESS) stuck = 1;
    return r == VK_SUCCESS;
}

static int check(const char *what, int compute)
{
    unsigned bad = 0, first = ~0u;
    for (unsigned i = 0; i < N_WORDS; i++) {
        uint32_t want = compute ? (i ^ 0xC0DE0000u) : 0x600DF111u;
        if (map[i] != want) { if (!bad++) first = i; }
    }
    printf("%s: d[0] = %08x d[1] = %08x d[%u] = %08x, mismatches %u%s", what, map[0], map[1], N_WORDS - 1, map[N_WORDS - 1], bad,
           bad ? "" : "\n");
    if (bad) printf(" (first at %u: %08x)\n", first, map[first]);
    return !bad;
}

int main(int argc, char **argv)
{
    char dll[MAX_PATH];
    int fill_only = 0, ok = 0, pass_fill = 0, pass_comp = 0;
    VkBuffer buf = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; VkCommandPool pool = VK_NULL_HANDLE;
    VkShaderModule sm = VK_NULL_HANDLE; VkDescriptorSetLayout dsl = VK_NULL_HANDLE; VkPipelineLayout pl = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE; VkDescriptorPool dp = VK_NULL_HANDLE;

    setvbuf(stdout, NULL, _IONBF, 0);
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "fill")) fill_only = 1;
    if (argc > 1 && strcmp(argv[1], "fill")) snprintf(dll, sizeof dll, "%s", argv[1]);
    else {
        DWORD n = GetModuleFileNameA(NULL, dll, sizeof dll); char *s = strrchr(dll, '\\');
        if (!n || !s) return 2;
        snprintf(s + 1, sizeof dll - (size_t)(s + 1 - dll), "vulkan_freedreno.dll");
    }
    if (!getenv("TU_DEBUG")) _putenv_s("TU_DEBUG", "sysmem,noubwc,nolrz,startup");   /* UCRT getenv table, read at DLL init */
    printf("vktest: dll %s, TU_DEBUG=%s\n", dll, getenv("TU_DEBUG"));

    HMODULE h = LoadLibraryA(dll);
    if (!h) { printf("LoadLibrary failed: %lu\n", GetLastError()); goto fail; }
    PFN_negotiate negotiate = (PFN_negotiate)(void *)GetProcAddress(h, "vk_icdNegotiateLoaderICDInterfaceVersion");
    gipa = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(h, "vk_icdGetInstanceProcAddr");
    if (!negotiate || !gipa) { printf("ICD exports missing\n"); goto fail; }
    uint32_t icdv = 7;
    CHECK("vk_icdNegotiateLoaderICDInterfaceVersion", negotiate(&icdv));
    printf("ICD interface version %u\n", icdv);

    /* 1 instance + physical device */
    PFN_vkCreateInstance pCreateInstance = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    if (!pCreateInstance) { printf("no vkCreateInstance\n"); goto fail; }
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.pApplicationName = "vktest"; app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ici.pApplicationInfo = &app;
    CHECK("vkCreateInstance", pCreateInstance(&ici, NULL, &inst));
    if (!load_inst()) goto fail;
    uint32_t npd = 1; VkPhysicalDevice pd;
    VkResult r = vkEnumeratePhysicalDevices(inst, &npd, &pd);
    printf("vkEnumeratePhysicalDevices = %d, count %u\n", r, npd);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || !npd) goto fail;
    VkPhysicalDeviceDriverProperties drv = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &drv };
    vkGetPhysicalDeviceProperties2(pd, &p2);
    VkPhysicalDeviceProperties *p = &p2.properties;
    printf("GPU: %s (vendor %04x device %08x) api %u.%u.%u driver %08x\n", p->deviceName, p->vendorID, p->deviceID,
           VK_API_VERSION_MAJOR(p->apiVersion), VK_API_VERSION_MINOR(p->apiVersion), VK_API_VERSION_PATCH(p->apiVersion), p->driverVersion);
    printf("driver: %s / %s (conformance %u.%u.%u.%u), timestampPeriod %.3f ns\n", drv.driverName, drv.driverInfo,
           drv.conformanceVersion.major, drv.conformanceVersion.minor, drv.conformanceVersion.subminor, drv.conformanceVersion.patch,
           p->limits.timestampPeriod);

    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    uint32_t mt = ~0u;
    const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (uint32_t i = 0; i < mp.memoryHeapCount; i++) printf("heap %u: %llu MiB flags %x\n", i, mp.memoryHeaps[i].size >> 20, mp.memoryHeaps[i].flags);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        VkMemoryPropertyFlags f = mp.memoryTypes[i].propertyFlags;
        printf("memory type %u: heap %u flags %x\n", i, mp.memoryTypes[i].heapIndex, f);
        if (mt == ~0u && (f & want) == want && !(f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) mt = i;
    }
    if (mt == ~0u) { printf("no HOST_VISIBLE|HOST_COHERENT uncached memory type\n"); goto fail; }
    printf("using memory type %u\n", mt);

    /* 2 device, queue, buffer */
    uint32_t nq = 0; vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, NULL);
    VkQueueFamilyProperties qf[8]; if (nq > 8) nq = 8; vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, qf);
    uint32_t fam = ~0u;
    for (uint32_t i = 0; i < nq; i++) if ((qf[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) == (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) { fam = i; break; }
    if (fam == ~0u) { printf("no graphics+compute queue family\n"); goto fail; }
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    qci.queueFamilyIndex = fam; qci.queueCount = 1; qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    CHECK("vkCreateDevice", vkCreateDevice(pd, &dci, NULL, &dev));
    if (!load_dev()) goto fail;
    vkGetDeviceQueue(dev, fam, 0, &queue);

    VkBufferCreateInfo bci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bci.size = 65536; bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    CHECK("vkCreateBuffer", vkCreateBuffer(dev, &bci, NULL, &buf));
    VkMemoryRequirements mr; vkGetBufferMemoryRequirements(dev, buf, &mr);
    if (!(mr.memoryTypeBits & (1u << mt))) { printf("buffer cannot use memory type %u (bits %x)\n", mt, mr.memoryTypeBits); goto fail; }
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    mai.allocationSize = mr.size; mai.memoryTypeIndex = mt;
    CHECK("vkAllocateMemory", vkAllocateMemory(dev, &mai, NULL, &mem));
    CHECK("vkBindBufferMemory", vkBindBufferMemory(dev, buf, mem, 0));
    void *pmap = NULL;
    CHECK("vkMapMemory", vkMapMemory(dev, mem, 0, VK_WHOLE_SIZE, 0, &pmap));
    map = (volatile uint32_t *)pmap;
    for (unsigned i = 0; i < N_WORDS; i++) map[i] = 0xDEADBEEFu;
    printf("buffer mapped at %p, prefilled deadbeef\n", pmap);

    VkCommandPoolCreateInfo cpci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; cpci.queueFamilyIndex = fam;
    CHECK("vkCreateCommandPool", vkCreateCommandPool(dev, &cpci, NULL, &pool));
    VkCommandBufferAllocateInfo cbai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    cbai.commandPool = pool; cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cbai.commandBufferCount = 1;
    CHECK("vkAllocateCommandBuffers", vkAllocateCommandBuffers(dev, &cbai, &cmd));
    VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    CHECK("vkCreateFence", vkCreateFence(dev, &fci, NULL, &fence));

    VkBufferMemoryBarrier bmb = { VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER };
    bmb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    bmb.srcQueueFamilyIndex = bmb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; bmb.buffer = buf; bmb.size = VK_WHOLE_SIZE;
    VkCommandBufferBeginInfo cbbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    /* 3 vkCmdFillBuffer */
    CHECK("fill: vkBeginCommandBuffer", vkBeginCommandBuffer(cmd, &cbbi));
    vkCmdFillBuffer(cmd, buf, 0, VK_WHOLE_SIZE, 0x600DF111u);
    bmb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1, &bmb, 0, NULL);
    CHECK("fill: vkEndCommandBuffer", vkEndCommandBuffer(cmd));
    if (!submit_and_wait("fill")) goto fail;
    pass_fill = check("fill", 0);
    printf("fill: %s\n", pass_fill ? "PASS" : "FAIL");

    /* 4 compute dispatch */
    if (!fill_only) {
        VkShaderModuleCreateInfo smci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        smci.codeSize = sizeof fill_spv; smci.pCode = fill_spv;
        CHECK("compute: vkCreateShaderModule", vkCreateShaderModule(dev, &smci, NULL, &sm));
        VkDescriptorSetLayoutBinding b = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
        VkDescriptorSetLayoutCreateInfo dslci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        dslci.bindingCount = 1; dslci.pBindings = &b;
        CHECK("compute: vkCreateDescriptorSetLayout", vkCreateDescriptorSetLayout(dev, &dslci, NULL, &dsl));
        VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        plci.setLayoutCount = 1; plci.pSetLayouts = &dsl;
        CHECK("compute: vkCreatePipelineLayout", vkCreatePipelineLayout(dev, &plci, NULL, &pl));
        VkComputePipelineCreateInfo cpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        cpi.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; cpi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cpi.stage.module = sm; cpi.stage.pName = "main"; cpi.layout = pl;
        ULONGLONG t0 = GetTickCount64();
        CHECK("compute: vkCreateComputePipelines", vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, NULL, &pipe));
        printf("compute: pipeline compiled in %llu ms\n", GetTickCount64() - t0);
        VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
        VkDescriptorPoolCreateInfo dpci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        dpci.maxSets = 1; dpci.poolSizeCount = 1; dpci.pPoolSizes = &ps;
        CHECK("compute: vkCreateDescriptorPool", vkCreateDescriptorPool(dev, &dpci, NULL, &dp));
        VkDescriptorSet ds;
        VkDescriptorSetAllocateInfo dsai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        dsai.descriptorPool = dp; dsai.descriptorSetCount = 1; dsai.pSetLayouts = &dsl;
        CHECK("compute: vkAllocateDescriptorSets", vkAllocateDescriptorSets(dev, &dsai, &ds));
        VkDescriptorBufferInfo dbi = { buf, 0, VK_WHOLE_SIZE };
        VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        w.dstSet = ds; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w.pBufferInfo = &dbi;
        vkUpdateDescriptorSets(dev, 1, &w, 0, NULL);

        CHECK("compute: vkResetFences", vkResetFences(dev, 1, &fence));
        CHECK("compute: vkResetCommandBuffer", vkResetCommandBuffer(cmd, 0));
        CHECK("compute: vkBeginCommandBuffer", vkBeginCommandBuffer(cmd, &cbbi));
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
        vkCmdDispatch(cmd, N_WORDS / 64, 1, 1);
        bmb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1, &bmb, 0, NULL);
        CHECK("compute: vkEndCommandBuffer", vkEndCommandBuffer(cmd));
        if (!submit_and_wait("compute")) goto fail;
        pass_comp = check("compute", 1);
        printf("compute: %s\n", pass_comp ? "PASS" : "FAIL");
    }
    ok = pass_fill && (fill_only || pass_comp);

fail:
    if (stuck) {   /* WaitIdle would wait forever and every GEM_CLOSE ~2 s on the hung fence: exit, the KMD's process-exit hook unmaps */
        printf("GPU work did not complete: skipping teardown\nRESULT: FAIL\n");
        fflush(stdout);
        TerminateProcess(GetCurrentProcess(), 1);   /* no DLL detach: nothing in Mesa may wait on the GPU */
    }
    if (dev) {   /* teardown exercises MUNMAP / GEM_CLOSE / SUBMITQUEUE_CLOSE */
        if (vkDeviceWaitIdle) printf("vkDeviceWaitIdle = %d\n", vkDeviceWaitIdle(dev));
        if (dp) vkDestroyDescriptorPool(dev, dp, NULL);
        if (pipe) vkDestroyPipeline(dev, pipe, NULL);
        if (pl) vkDestroyPipelineLayout(dev, pl, NULL);
        if (dsl) vkDestroyDescriptorSetLayout(dev, dsl, NULL);
        if (sm) vkDestroyShaderModule(dev, sm, NULL);
        if (fence) vkDestroyFence(dev, fence, NULL);
        if (pool) vkDestroyCommandPool(dev, pool, NULL);
        if (buf) vkDestroyBuffer(dev, buf, NULL);
        if (mem) vkFreeMemory(dev, mem, NULL);
        if (vkDestroyDevice) vkDestroyDevice(dev, NULL);
    }
    if (inst && vkDestroyInstance) vkDestroyInstance(inst, NULL);
    printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
