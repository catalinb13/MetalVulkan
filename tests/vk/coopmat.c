/* GPU test: VK_KHR_cooperative_matrix and VK_KHR_shader_bfloat16 on Metal's SIMD-group matrices.
 * Checks the reported matrix types (8x8x8, subgroup scope: FP16, FP32 and BF16 inputs) and runs D = A * B + C on one
 * subgroup's matrices for FP16, FP32 and BF16 inputs with FP32 accumulation, and for FP32 with the dimensions given as
 * specialization constants whose defaults Metal can't compile (the library is compiled only once specialized).
 * The products of the small integers used are exact in every type, so results are compared exactly.
 *   coopmat <dir with coopmat_{f16,f32,bf16,spec}_comp.spv> */
#include "vkcommon.h"

#define DIM 8

static int has_extension(struct vkctx *c, const char *name)
{
    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(c->physical, NULL, &n, NULL);
    VkExtensionProperties *e = calloc(n, sizeof(*e));
    vkEnumerateDeviceExtensionProperties(c->physical, NULL, &n, e);
    int found = 0;
    for (uint32_t i = 0; i < n; i++)
        found |= !strcmp(e[i].extensionName, name);
    free(e);
    return found;
}

static uint16_t to_half(float f) { _Float16 h = (_Float16)f; uint16_t u; memcpy(&u, &h, 2); return u; }
static uint16_t to_bf16(float f) { uint32_t u; memcpy(&u, &f, 4); return (uint16_t)(u >> 16); }   /* exact here */

enum elem { F32, F16, BF16 };

/* Runs one shader on a and b (stored as elem) and c; returns how many of d's elements are wrong. */
static int run(struct vkctx *c, VkPipelineLayout pl, VkDescriptorSetLayout dsl, const char *dir, const char *shader,
               const VkSpecializationInfo *spec, enum elem elem, const float *a, const float *b, const float *cm, const float *want)
{
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", dir, shader);
    VkShaderModule cs = vkctx_shader(c, path);
    VkComputePipelineCreateInfo cpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, NULL, 0,
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_COMPUTE_BIT, cs, "main", spec }, pl };
    VkPipeline p;
    VkResult r = vkCreateComputePipelines(c->device, VK_NULL_HANDLE, 1, &cpi, NULL, &p);
    if (r != VK_SUCCESS) {
        printf("%s: vkCreateComputePipelines = %d\n", shader, r);
        return DIM * DIM;
    }
    struct vkbuf ba = vkctx_buffer(c, DIM * DIM * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    struct vkbuf bb = vkctx_buffer(c, DIM * DIM * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    struct vkbuf bc = vkctx_buffer(c, DIM * DIM * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    struct vkbuf bd = vkctx_buffer(c, DIM * DIM * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    for (int i = 0; i < DIM * DIM; i++) {
        if (elem == F32) {
            ((float *)ba.map)[i] = a[i];
            ((float *)bb.map)[i] = b[i];
        } else {
            ((uint16_t *)ba.map)[i] = elem == F16 ? to_half(a[i]) : to_bf16(a[i]);
            ((uint16_t *)bb.map)[i] = elem == F16 ? to_half(b[i]) : to_bf16(b[i]);
        }
        ((float *)bc.map)[i] = cm[i];
        ((float *)bd.map)[i] = -12345.0f;
    }
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 };
    VkDescriptorPoolCreateInfo dpi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &ps };
    VkDescriptorPool dp;
    CHECK(vkCreateDescriptorPool(c->device, &dpi, NULL, &dp));
    VkDescriptorSetAllocateInfo dai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl };
    VkDescriptorSet ds;
    CHECK(vkAllocateDescriptorSets(c->device, &dai, &ds));
    VkDescriptorBufferInfo bi[4] = { { ba.buffer, 0, VK_WHOLE_SIZE }, { bb.buffer, 0, VK_WHOLE_SIZE },
                                     { bc.buffer, 0, VK_WHOLE_SIZE }, { bd.buffer, 0, VK_WHOLE_SIZE } };
    VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, bi };
    vkUpdateDescriptorSets(c->device, 1, &w, 0, NULL);
    VkCommandBuffer cb = vkctx_begin(c);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(cb, 1, 1, 1);
    vkctx_submit(c, cb);
    int wrong = 0, first = -1;
    for (int i = 0; i < DIM * DIM; i++)
        if (((float *)bd.map)[i] != want[i]) { wrong++; if (first < 0) first = i; }
    printf("%s: %d of %d elements wrong", shader, wrong, DIM * DIM);
    if (first >= 0)
        printf(" (d[%d][%d] = %g, want %g)", first / DIM, first % DIM, ((float *)bd.map)[first], want[first]);
    printf("\n");
    vkDestroyPipeline(c->device, p, NULL);
    vkDestroyShaderModule(c->device, cs, NULL);
    vkDestroyDescriptorPool(c->device, dp, NULL);
    return wrong;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    struct vkctx probe;
    vkctx_init(&probe, NULL, NULL, 0);
    int coopmat = has_extension(&probe, VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME);
    int bf16 = has_extension(&probe, VK_KHR_SHADER_BFLOAT16_EXTENSION_NAME);
    printf("VK_KHR_cooperative_matrix %d, VK_KHR_shader_bfloat16 %d\n", coopmat, bf16);
    EXPECT_EQ("VK_KHR_cooperative_matrix is offered", coopmat, 1);
    EXPECT_EQ("VK_KHR_shader_bfloat16 is offered", bf16, 1);
    if (!coopmat || !bf16) {
        printf("FAIL (%d failures)\n", failures);
        return 1;
    }

    VkPhysicalDeviceShaderBfloat16FeaturesKHR fbf = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_BFLOAT16_FEATURES_KHR };
    VkPhysicalDeviceCooperativeMatrixFeaturesKHR fcm = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR, &fbf };
    VkPhysicalDeviceFeatures2 query = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fcm };
    vkGetPhysicalDeviceFeatures2(probe.physical, &query);
    printf("cooperativeMatrix %u, shaderBFloat16Type %u, shaderBFloat16CooperativeMatrix %u\n",
           fcm.cooperativeMatrix, fbf.shaderBFloat16Type, fbf.shaderBFloat16CooperativeMatrix);
    EXPECT_EQ("cooperativeMatrix", fcm.cooperativeMatrix, 1);
    EXPECT_EQ("shaderBFloat16CooperativeMatrix", fbf.shaderBFloat16CooperativeMatrix, 1);

    VkPhysicalDeviceCooperativeMatrixPropertiesKHR cmp = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_PROPERTIES_KHR };
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &cmp };
    vkGetPhysicalDeviceProperties2(probe.physical, &p2);
    EXPECT_EQ("cooperativeMatrixSupportedStages", cmp.cooperativeMatrixSupportedStages, VK_SHADER_STAGE_COMPUTE_BIT);
    PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR getProps = (PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR)
        vkGetInstanceProcAddr(probe.instance, "vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR");
    EXPECT_EQ("vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR is exported", getProps != NULL, 1);
    int types = 0;   /* bit 0: FP16 in, FP32 acc; 1: FP32; 2: BF16 in, FP32 acc */
    if (getProps) {
        uint32_t n = 0;
        CHECK(getProps(probe.physical, &n, NULL));
        VkCooperativeMatrixPropertiesKHR props[16];
        for (uint32_t i = 0; i < 16; i++) props[i] = (VkCooperativeMatrixPropertiesKHR){ VK_STRUCTURE_TYPE_COOPERATIVE_MATRIX_PROPERTIES_KHR };
        if (n > 16) n = 16;
        CHECK(getProps(probe.physical, &n, props));
        for (uint32_t i = 0; i < n; i++) {
            const VkCooperativeMatrixPropertiesKHR *p = &props[i];
            printf("  %ux%ux%u A %d B %d C %d result %d scope %d\n", p->MSize, p->NSize, p->KSize, p->AType, p->BType, p->CType, p->ResultType, p->scope);
            if (p->MSize != DIM || p->NSize != DIM || p->KSize != DIM || p->scope != VK_SCOPE_SUBGROUP_KHR ||
                p->CType != VK_COMPONENT_TYPE_FLOAT32_KHR || p->ResultType != VK_COMPONENT_TYPE_FLOAT32_KHR || p->AType != p->BType)
                continue;
            if (p->AType == VK_COMPONENT_TYPE_FLOAT16_KHR) types |= 1;
            if (p->AType == VK_COMPONENT_TYPE_FLOAT32_KHR) types |= 2;
            if (p->AType == VK_COMPONENT_TYPE_BFLOAT16_KHR) types |= 4;
        }
    }
    EXPECT_EQ("8x8x8 FP16, FP32 and BF16 inputs with FP32 accumulation are reported", types, 7);
    vkDestroyCommandPool(probe.device, probe.pool, NULL);
    vkDestroyDevice(probe.device, NULL);
    vkDestroyInstance(probe.instance, NULL);

    struct vkctx c;
    VkPhysicalDeviceShaderBfloat16FeaturesKHR ebf = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_BFLOAT16_FEATURES_KHR };
    ebf.shaderBFloat16Type = VK_TRUE;
    ebf.shaderBFloat16CooperativeMatrix = VK_TRUE;
    VkPhysicalDeviceCooperativeMatrixFeaturesKHR ecm = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR, &ebf };
    ecm.cooperativeMatrix = VK_TRUE;
    VkPhysicalDeviceVulkan12Features f12 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &ecm };
    f12.shaderFloat16 = VK_TRUE;
    f12.vulkanMemoryModel = VK_TRUE;
    VkPhysicalDeviceVulkan11Features f11 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &f12 };
    f11.storageBuffer16BitAccess = VK_TRUE;
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f11 };
    f2.features.shaderInt16 = VK_TRUE;
    const char *exts[] = { VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME, VK_KHR_SHADER_BFLOAT16_EXTENSION_NAME };
    vkctx_init(&c, &f2, exts, 2);

    VkDescriptorSetLayoutBinding b[4];
    for (int i = 0; i < 4; i++)
        b[i] = (VkDescriptorSetLayoutBinding){ i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo dli = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 4, b };
    VkDescriptorSetLayout dsl;
    CHECK(vkCreateDescriptorSetLayout(c.device, &dli, NULL, &dsl));
    VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl };
    VkPipelineLayout pl;
    CHECK(vkCreatePipelineLayout(c.device, &pli, NULL, &pl));

    float a[DIM * DIM], bm[DIM * DIM], cm[DIM * DIM], want[DIM * DIM];
    for (int i = 0; i < DIM; i++)
        for (int j = 0; j < DIM; j++) {
            a[i * DIM + j] = (float)((i + 2 * j) % 5 - 2);
            bm[i * DIM + j] = (float)((3 * i + j) % 7 - 3);
            cm[i * DIM + j] = (float)(i - j);
        }
    for (int i = 0; i < DIM; i++)
        for (int j = 0; j < DIM; j++) {
            float s = cm[i * DIM + j];
            for (int k = 0; k < DIM; k++)
                s += a[i * DIM + k] * bm[k * DIM + j];
            want[i * DIM + j] = s;
        }

    EXPECT_EQ("FP16 inputs, FP32 accumulation", run(&c, pl, dsl, dir, "coopmat_f16_comp.spv", NULL, F16, a, bm, cm, want), 0);
    EXPECT_EQ("FP32", run(&c, pl, dsl, dir, "coopmat_f32_comp.spv", NULL, F32, a, bm, cm, want), 0);
    EXPECT_EQ("BF16 inputs, FP32 accumulation", run(&c, pl, dsl, dir, "coopmat_bf16_comp.spv", NULL, BF16, a, bm, cm, want), 0);
    uint32_t dims[3] = { DIM, DIM, DIM };
    VkSpecializationMapEntry me[3] = { { 0, 0, 4 }, { 1, 4, 4 }, { 2, 8, 4 } };
    VkSpecializationInfo si = { 3, me, sizeof(dims), dims };
    EXPECT_EQ("FP32, dimensions specialized", run(&c, pl, dsl, dir, "coopmat_spec_comp.spv", &si, F32, a, bm, cm, want), 0);

    printf("%s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
