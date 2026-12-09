/* GPU test: a draw after vkCmdClearAttachments in a render pass still reads descriptor set 0, and a 32-bit integer
 * attachment is cleared to the exact values (they reach the clear shader as bits, not floats).
 * The clear is a helper draw that leaves its colors at buffer 0 of the vertex and fragment stages, where
 * set 0 is bound: the next draw has to bind the set again, whether or not the application binds it again. */
#include "vkcommon.h"

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    char path[1024];
    struct vkctx c;
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    VkPhysicalDeviceVulkan13Features v13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
    v13.dynamicRendering = VK_TRUE;
    f2.pNext = &v13;
    static const char *const de[] = { "VK_KHR_portability_subset" };
    vkctx_init(&c, &f2, de, 1);

    VkDescriptorSetLayoutBinding binding = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo sli = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &binding };
    VkDescriptorSetLayout sl;
    CHECK(vkCreateDescriptorSetLayout(c.device, &sli, NULL, &sl));
    VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &sl, 0, NULL };
    VkPipelineLayout pl;
    CHECK(vkCreatePipelineLayout(c.device, &pli, NULL, &pl));
    VkDescriptorPoolSize size = { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1 };
    VkDescriptorPoolCreateInfo dpi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &size };
    VkDescriptorPool pool;
    CHECK(vkCreateDescriptorPool(c.device, &dpi, NULL, &pool));
    VkDescriptorSetAllocateInfo dai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, pool, 1, &sl };
    VkDescriptorSet set;
    CHECK(vkAllocateDescriptorSets(c.device, &dai, &set));

    /* The draws write 0x19, 0x5a, 0xf0, 0x0f; the clear writes 0x33, 0x66, 0x99, 0xcc. */
    static const uint8_t drawn[4] = { 0x19, 0x5a, 0xf0, 0x0f }, cleared[4] = { 0x33, 0x66, 0x99, 0xcc };
    struct vkbuf ubo = vkctx_buffer(&c, 32, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    float *u = ubo.map;
    for (int i = 0; i < 4; i++)
        u[i] = drawn[i] / 255.0f;
    u[4] = u[5] = u[6] = u[7] = 1.0f;
    VkDescriptorBufferInfo dbi = { ubo.buffer, 0, 32 };
    VkWriteDescriptorSet write = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, set, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NULL, &dbi, NULL };
    vkUpdateDescriptorSets(c.device, 1, &write, 0, NULL);

    snprintf(path, sizeof(path), "%s/clearatt_vert.spv", dir);
    VkShaderModule vs = vkctx_shader(&c, path);
    snprintf(path, sizeof(path), "%s/clearatt_frag.spv", dir);
    VkShaderModule fs = vkctx_shader(&c, path);
    VkPipelineColorBlendAttachmentState att = { 0 };
    att.colorWriteMask = 0xf;
    VkPipelineColorBlendStateCreateInfo blend = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, VK_FALSE, 0, 1, &att };
    VkPipeline pipe = vkctx_graphics_pipeline(&c, pl, vs, fs, VK_FORMAT_R8G8B8A8_UNORM, &blend, NULL);

    /* rebind: the application binds the same set again after the clear, which must not be needed and must not hurt. */
    for (int rebind = 0; rebind < 2; rebind++)
    {
        struct vkimg img = vkctx_image(&c, VK_FORMAT_R8G8B8A8_UNORM, 16, 16, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        VkCommandBuffer cb = vkctx_begin(&c);
        vkctx_barrier(cb, img.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearColorValue black = { { 0, 0, 0, 0 } };
        VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCmdClearColorImage(cb, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
        vkctx_barrier(cb, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        vkctx_begin_rendering(cb, &img);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &set, 0, NULL);
        vkCmdDraw(cb, 3, 1, 0, 0);
        VkClearAttachment ca = { VK_IMAGE_ASPECT_COLOR_BIT, 0 };
        for (int i = 0; i < 4; i++)
            ca.clearValue.color.float32[i] = cleared[i] / 255.0f;
        VkClearRect cr = { { { 0, 0 }, { 16, 16 } }, 0, 1 };
        vkCmdClearAttachments(cb, 1, &ca, 1, &cr);
        if (rebind)
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &set, 0, NULL);
        /* The right half only, so the left half shows that the clear ran. */
        VkRect2D right = { { 8, 0 }, { 8, 16 } };
        vkCmdSetScissor(cb, 0, 1, &right);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRendering(cb);
        vkctx_barrier(cb, img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        struct vkbuf rb = vkctx_readback(&c, cb, &img, 4);
        vkctx_submit(&c, cb);
        char what[96];
        for (int x = 2; x < 16; x += 8)
        {
            for (int i = 0; i < 4; i++)
            {
                snprintf(what, sizeof(what), "%s x %d channel %d", rebind ? "set bound again" : "set kept", x, i);
                EXPECT_EQ(what, ((uint8_t *)rb.map)[(8 * 16 + x) * 4 + i], x < 8 ? cleared[i] : drawn[i]);
            }
        }
    }

    /* A 32-bit integer attachment is cleared to the exact values asked for, which a float (24 bits of mantissa)
     * cannot all hold: 16777217 passed through a float becomes 16777216. */
    static const VkFormat int_formats[2] = { VK_FORMAT_R32G32B32A32_UINT, VK_FORMAT_R32G32B32A32_SINT };
    static const uint32_t int_values[2][4] = {
        { 16777217u, 0xffffffffu, 0x80000001u, 3u },
        { (uint32_t)-16777217, 0x80000001u /* INT32_MIN + 1 */, 0x7fffffffu, (uint32_t)-1 },
    };
    for (int f = 0; f < 2; f++)
    {
        struct vkimg img = vkctx_image(&c, int_formats[f], 16, 16, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        VkCommandBuffer cb = vkctx_begin(&c);
        vkctx_barrier(cb, img.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        vkctx_begin_rendering(cb, &img);
        VkClearAttachment ca = { VK_IMAGE_ASPECT_COLOR_BIT, 0 };
        memcpy(ca.clearValue.color.uint32, int_values[f], sizeof(int_values[f]));
        VkClearRect cr = { { { 0, 0 }, { 16, 16 } }, 0, 1 };
        vkCmdClearAttachments(cb, 1, &ca, 1, &cr);
        vkCmdEndRendering(cb);
        vkctx_barrier(cb, img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        struct vkbuf rb = vkctx_readback(&c, cb, &img, 16);
        vkctx_submit(&c, cb);
        char what[96];
        for (int i = 0; i < 4; i++)
        {
            snprintf(what, sizeof(what), "%s clear channel %d", f ? "SINT" : "UINT", i);
            EXPECT_EQ(what, ((uint32_t *)rb.map)[(8 * 16 + 5) * 4 + i], int_values[f][i]);
        }
    }
    printf("%s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
