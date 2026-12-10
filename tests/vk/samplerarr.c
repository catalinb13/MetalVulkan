/* GPU test: a runtime array of combined image samplers, sized by its descriptor set layout binding and passed down
 * through function calls. SPIRV-Cross passes the sampler array by reference: copied per call, Quake II RTX's
 * 4096 samplers took 32 KB of stack per call level and its ray tracing pipelines ran out of stack. Even elements
 * clamp and odd ones repeat, so a wrong sampler shows as well as a wrong texture. */
#include "vkcommon.h"

int main(int argc, char **argv)
{
    const char *spv = argc > 1 ? argv[1] : "samplerarr_comp.spv";
    enum { N = 256, COUNT = 8 };
    struct vkctx c;
    VkPhysicalDeviceVulkan12Features f12 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
    f12.runtimeDescriptorArray = VK_TRUE;
    f12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f12 };
    static const char *const de[] = { "VK_KHR_portability_subset" };
    vkctx_init(&c, &f2, de, 1);

    struct vkimg img[COUNT];
    VkSampler samplers[COUNT];
    struct vkbuf texels = vkctx_buffer(&c, COUNT * 2 * sizeof(float), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    for (int k = 0; k < COUNT; k++)
    {
        img[k] = vkctx_image(&c, VK_FORMAT_R32_SFLOAT, 2, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        ((float *)texels.map)[2 * k] = 100.0f * k;
        ((float *)texels.map)[2 * k + 1] = 100.0f * k + 1.0f;
        VkSamplerAddressMode mode = k & 1 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VkSamplerCreateInfo sci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, NULL, 0, VK_FILTER_NEAREST, VK_FILTER_NEAREST,
                                    VK_SAMPLER_MIPMAP_MODE_NEAREST, mode, mode, mode };
        CHECK(vkCreateSampler(c.device, &sci, NULL, &samplers[k]));
    }
    struct vkbuf out = vkctx_buffer(&c, N * sizeof(float), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);

    VkDescriptorSetLayoutBinding b[2] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, COUNT, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
    };
    VkDescriptorSetLayoutCreateInfo dli = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 2, b };
    VkDescriptorSetLayout dsl;
    CHECK(vkCreateDescriptorSetLayout(c.device, &dli, NULL, &dsl));
    VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl, 0, NULL };
    VkPipelineLayout pl;
    CHECK(vkCreatePipelineLayout(c.device, &pli, NULL, &pl));
    VkComputePipelineCreateInfo cpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cpi.stage = (VkPipelineShaderStageCreateInfo){ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_COMPUTE_BIT,
                                                   vkctx_shader(&c, spv), "main", NULL };
    cpi.layout = pl;
    VkPipeline pipe;
    CHECK(vkCreateComputePipelines(c.device, VK_NULL_HANDLE, 1, &cpi, NULL, &pipe));
    VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, COUNT }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
    VkDescriptorPoolCreateInfo dpi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 2, ps };
    VkDescriptorPool dp;
    CHECK(vkCreateDescriptorPool(c.device, &dpi, NULL, &dp));
    VkDescriptorSetAllocateInfo dsa = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl };
    VkDescriptorSet set;
    CHECK(vkAllocateDescriptorSets(c.device, &dsa, &set));
    VkDescriptorImageInfo ii[COUNT];
    for (int k = 0; k < COUNT; k++)
        ii[k] = (VkDescriptorImageInfo){ samplers[k], img[k].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorBufferInfo oi = { out.buffer, 0, VK_WHOLE_SIZE };
    VkWriteDescriptorSet w[2] = {
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, set, 0, 0, COUNT, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, ii, NULL, NULL },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, set, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &oi, NULL },
    };
    vkUpdateDescriptorSets(c.device, 2, w, 0, NULL);

    VkCommandBuffer cb = vkctx_begin(&c);
    for (int k = 0; k < COUNT; k++)
    {
        vkctx_barrier(cb, img[k].image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy r = { 2 * k * sizeof(float), 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 }, { 2, 1, 1 } };
        vkCmdCopyBufferToImage(cb, texels.buffer, img[k].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        vkctx_barrier(cb, img[k].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set, 0, NULL);
    vkCmdDispatch(cb, N / 64, 1, 1);
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT };
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    vkctx_submit(&c, cb);

    /* u = 1.25 and 2.25: clamping reads the last texel both times, repeating reads the first. */
    uint32_t bad = 0;
    const float *o = out.map;
    for (uint32_t i = 0; i < N; i++)
    {
        uint32_t k = i % COUNT;
        float want = k & 1 ? 200.0f * k : 200.0f * k + 2.0f;
        if (o[i] != want)
        {
            if (bad++ < 4)
                fprintf(stderr, "o[%u] = %g, want %g\n", i, o[i], want);
        }
    }
    EXPECT_EQ("wrong samples", bad, 0);
    printf("%s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
