/* GPU test: many threads creating graphics pipelines at once, each with a fragment shader of its own (a copy of
 * pipestress.frag, and of pipestress.vert, with its constant patched), as a game's loading threads do. MoltenVK compiles each fragment shader
 * alongside its vertex shader (MVK_CONFIG_PARALLEL_STAGE_COMPILE); this checks that nothing stalls or deadlocks and
 * that each pipeline draws its own value. Each pipeline draws one pixel of a row, read back and compared. */
#include "vkcommon.h"
#include <pthread.h>
#include <time.h>

#define MAX_THREADS 12
#define COUNT 288
static uint32_t THREADS = MAX_THREADS;	/* PIPESTRESS_THREADS: 1 measures one thread's pipelines one after another */
#define PER_THREAD (COUNT / THREADS)
#define MARK 0x5EED0000u
#define VS_MARK 0x5EED1111u

static struct vkctx c;
static VkPipelineLayout layout;
static uint32_t *vert_code, *frag_code;
static size_t vert_size, frag_size;
static VkPipeline pipelines[COUNT];

/* Seeded per run, so that Metal's own shader cache can't make the compiles free. */
static uint32_t seed;
static uint32_t value_of(uint32_t i) { return (seed + i * 7919u) | 1u; }

/* A copy of a shader with its marker constant replaced by value. */
static VkShaderModule patched_shader(const uint32_t *src, size_t size, uint32_t mark, uint32_t value)
{
    uint32_t *code = malloc(size), patched = 0;
    memcpy(code, src, size);
    for (size_t w = 5; w < size / 4; w++)
        if (code[w] == mark) { code[w] = value; patched++; }
    if (patched != 1) { fprintf(stderr, "constant 0x%x not found once (%u)\n", mark, patched); exit(2); }
    VkShaderModuleCreateInfo smci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, size, code };
    VkShaderModule m;
    CHECK(vkCreateShaderModule(c.device, &smci, NULL, &m));
    free(code);
    return m;
}

static void *create_pipelines(void *arg)
{
    uint32_t t = (uint32_t)(uintptr_t)arg;
    for (uint32_t k = 0; k < PER_THREAD; k++)
    {
        uint32_t i = t * PER_THREAD + k;
        VkShaderModule vs = patched_shader(vert_code, vert_size, VS_MARK, value_of(i) ^ 0x40000000u);
        VkShaderModule fs = patched_shader(frag_code, frag_size, MARK, value_of(i));
        VkPipelineColorBlendAttachmentState ba = { 0 };
        ba.colorWriteMask = 0xf;
        VkPipelineColorBlendStateCreateInfo blend = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, VK_FALSE, 0, 1, &ba };
        pipelines[i] = vkctx_graphics_pipeline(&c, layout, vs, fs, VK_FORMAT_R32_UINT, &blend, NULL);
        vkDestroyShaderModule(c.device, vs, NULL);
        vkDestroyShaderModule(c.device, fs, NULL);
    }
    return NULL;
}

static uint32_t *read_spirv(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    fseek(f, 0, SEEK_END);
    *size = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint32_t *code = malloc(*size);
    if (fread(code, 1, *size, f) != *size) { perror(path); exit(2); }
    fclose(f);
    return code;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    char path[1024];
    vkctx_init(&c, NULL, NULL, 0);

    VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    CHECK(vkCreatePipelineLayout(c.device, &pli, NULL, &layout));
    snprintf(path, sizeof(path), "%s/pipestress_vert.spv", dir);
    vert_code = read_spirv(path, &vert_size);
    snprintf(path, sizeof(path), "%s/pipestress_frag.spv", dir);
    frag_code = read_spirv(path, &frag_size);

    struct timespec t0, t1;
    clock_gettime(CLOCK_REALTIME, &t0);
    seed = (uint32_t)(t0.tv_nsec ^ (t0.tv_sec << 20)) & 0x7ffff000u;
    if (getenv("PIPESTRESS_SEED")) seed = (uint32_t)strtoul(getenv("PIPESTRESS_SEED"), NULL, 0);	/* the same shaders again */
    clock_gettime(CLOCK_MONOTONIC, &t0);
    if (getenv("PIPESTRESS_THREADS")) THREADS = (uint32_t)atoi(getenv("PIPESTRESS_THREADS"));
    if (THREADS < 1 || THREADS > MAX_THREADS || COUNT % THREADS) THREADS = MAX_THREADS;
    pthread_t threads[MAX_THREADS];
    for (uint32_t t = 0; t < THREADS; t++)
        pthread_create(&threads[t], NULL, create_pipelines, (void *)(uintptr_t)t);
    for (uint32_t t = 0; t < THREADS; t++)
        pthread_join(threads[t], NULL);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double ms = (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;

    struct vkimg img = vkctx_image(&c, VK_FORMAT_R32_UINT, COUNT, 1,
                                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    VkCommandBuffer cb = vkctx_begin(&c);
    vkctx_barrier(cb, img.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    vkctx_begin_rendering(cb, &img);
    for (uint32_t i = 0; i < COUNT; i++)
    {
        VkViewport v = { (float)i, 0, 1, 1, 0, 1 };
        VkRect2D s = { { (int32_t)i, 0 }, { 1, 1 } };
        vkCmdSetViewport(cb, 0, 1, &v);
        vkCmdSetScissor(cb, 0, 1, &s);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines[i]);
        vkCmdDraw(cb, 3, 1, 0, 0);
    }
    vkCmdEndRendering(cb);
    vkctx_barrier(cb, img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    struct vkbuf rb = vkctx_readback(&c, cb, &img, 4);
    vkctx_submit(&c, cb);

    const uint32_t *px = rb.map;
    for (uint32_t i = 0; i < COUNT; i++)
    {
        char name[64];
        snprintf(name, sizeof(name), "pipeline %u", i);
        EXPECT_EQ(name, px[i], value_of(i));
    }
    printf("%u pipelines on %u threads in %.0f ms\n", COUNT, THREADS, ms);
    printf("%s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
