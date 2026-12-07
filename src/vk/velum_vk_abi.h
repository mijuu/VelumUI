/* Minimal Vulkan ABI declarations for VelumUI.
 *
 * WHY THIS FILE EXISTS
 *
 * `src/vk/` must never include <vulkan/vulkan.h> and never link -lvulkan. A ported game may run
 * behind AdrenoTools / Turnip / a vendor driver loaded into its own linker namespace, where the
 * system loader is not the one that served the game's instance. Every Vulkan entry point therefore
 * arrives through the host's vkGetInstanceProcAddr / vkGetDeviceProcAddr, and the library only
 * needs the *shape* of the handful of structs it fills in, not the headers.
 *
 * WHAT IS HERE
 *
 * The exact subset of Vulkan 1.0 plus VK_KHR_dynamic_rendering that the backend and the macOS
 * preview harness use: handles, flags, enums (as int32_t aliases, so a struct field is a plain
 * 32-bit word), structs in Khronos declaration order, and function pointer types.
 *
 * CORRECTNESS RULE
 *
 * A struct here is a drop-in binary match only if its field order and field types match Khronos
 * exactly. Nothing is reordered, nothing is omitted from the middle of a struct, and nothing is
 * "simplified". `tools/check_vk_abi.py` compares sizeof/offsetof of every struct in this header
 * against the real vulkan_core.h; run it after any edit here.
 *
 * HANDLE REPRESENTATION
 *
 * Dispatchable handles (instance, physical device, device, queue, command buffer) are pointers,
 * because a loader or a layer may dereference them. Every non-dispatchable handle is a uint64_t,
 * which is what a 64-bit Vulkan build uses; this library supports 64-bit targets only (all four
 * shipping Android ABIs except armeabi-v7a, plus macOS/Linux/Windows).
 */
#ifndef VELUM_VK_ABI_H
#define VELUM_VK_ABI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------------------------------------
 * Platform calling convention (mirrors Khronos vk_platform.h)
 * ------------------------------------------------------------------------------------------- */

#if defined(_WIN32)
#  define VKAPI_ATTR
#  define VKAPI_CALL __stdcall
#  define VKAPI_PTR  VKAPI_CALL
#elif defined(__ANDROID__) && defined(__ARM_ARCH) && __ARM_ARCH >= 7 && defined(__ARM_32BIT_STATE)
/* 32-bit ARM Android uses the hard-float calling convention even though the rest of the app
 * passes floats on the stack. Getting this wrong corrupts every argument after the first float. */
#  define VKAPI_ATTR __attribute__((pcs("aapcs-vfp")))
#  define VKAPI_CALL
#  define VKAPI_PTR  VKAPI_ATTR
#else
#  define VKAPI_ATTR
#  define VKAPI_CALL
#  define VKAPI_PTR
#endif

/* ---------------------------------------------------------------------------------------------
 * Scalar aliases
 * ------------------------------------------------------------------------------------------- */

typedef uint32_t VkBool32;
typedef uint32_t VkFlags;
typedef uint64_t VkDeviceSize;
typedef uint64_t VkDeviceAddress;
typedef int32_t  VkResult;

#define VK_NULL_HANDLE 0
#define VK_WHOLE_SIZE (~0ull)
#define VK_ATTACHMENT_UNUSED (~0u)
#define VK_SUBPASS_EXTERNAL (~0u)
#define VK_QUEUE_FAMILY_IGNORED (~0u)
#define VK_TRUE 1u
#define VK_FALSE 0u

#define VK_MAX_MEMORY_TYPES 32u
#define VK_MAX_MEMORY_HEAPS 16u
#define VK_MAX_EXTENSION_NAME_SIZE 256u
#define VK_UUID_SIZE 16u
#define VK_LUID_SIZE 8u
#define VK_MAX_PHYSICAL_DEVICE_NAME_SIZE 256u

/* ---------------------------------------------------------------------------------------------
 * Handles
 * ------------------------------------------------------------------------------------------- */

#define VELUM_VK_DEFINE_DISPATCHABLE(name) typedef struct name##_T *name
#define VELUM_VK_DEFINE_NON_DISPATCHABLE(name) typedef uint64_t name

VELUM_VK_DEFINE_DISPATCHABLE(VkInstance);
VELUM_VK_DEFINE_DISPATCHABLE(VkPhysicalDevice);
VELUM_VK_DEFINE_DISPATCHABLE(VkDevice);
VELUM_VK_DEFINE_DISPATCHABLE(VkQueue);
VELUM_VK_DEFINE_DISPATCHABLE(VkCommandBuffer);

VELUM_VK_DEFINE_NON_DISPATCHABLE(VkBuffer);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkBufferView);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkDescriptorPool);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkDescriptorSet);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkDescriptorSetLayout);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkDeviceMemory);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkFence);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkFramebuffer);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkImage);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkImageView);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkPipeline);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkPipelineCache);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkPipelineLayout);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkRenderPass);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkSampler);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkSemaphore);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkShaderModule);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkCommandPool);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkQueryPool);
VELUM_VK_DEFINE_NON_DISPATCHABLE(VkEvent);

/* ---------------------------------------------------------------------------------------------
 * Result codes
 * ------------------------------------------------------------------------------------------- */

#define VK_SUCCESS                       0
#define VK_NOT_READY                     1
#define VK_TIMEOUT                       2
#define VK_INCOMPLETE                    5
#define VK_SUBOPTIMAL_KHR                1000001003
#define VK_ERROR_OUT_OF_HOST_MEMORY      (-1)
#define VK_ERROR_OUT_OF_DEVICE_MEMORY    (-2)
#define VK_ERROR_INITIALIZATION_FAILED   (-3)
#define VK_ERROR_DEVICE_LOST             (-4)
#define VK_ERROR_MEMORY_MAP_FAILED       (-5)
#define VK_ERROR_LAYER_NOT_PRESENT       (-6)
#define VK_ERROR_EXTENSION_NOT_PRESENT   (-7)
#define VK_ERROR_FEATURE_NOT_PRESENT     (-8)
#define VK_ERROR_INCOMPATIBLE_DRIVER     (-9)
#define VK_ERROR_TOO_MANY_OBJECTS        (-10)
#define VK_ERROR_FORMAT_NOT_SUPPORTED    (-11)
#define VK_ERROR_SURFACE_LOST_KHR        (-1000000000)

/* ---------------------------------------------------------------------------------------------
 * Structure types
 * ------------------------------------------------------------------------------------------- */

typedef int32_t VkStructureType;

#define VK_STRUCTURE_TYPE_APPLICATION_INFO                             0
#define VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO                         1
#define VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO                     2
#define VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO                           3
#define VK_STRUCTURE_TYPE_SUBMIT_INFO                                  4
#define VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO                         5
#define VK_STRUCTURE_TYPE_FENCE_CREATE_INFO                            8
#define VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO                           12
#define VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO                            14
#define VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO                       15
#define VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO                    16
#define VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO            18
#define VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO      19
#define VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO    20
#define VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO          22
#define VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO     23
#define VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO       24
#define VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO     25
#define VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO       26
#define VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO           27
#define VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO                28
#define VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO                  30
#define VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO                          31
#define VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO            32
#define VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO                  33
#define VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO                 34
#define VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET                         35
#define VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO                      37
#define VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO                      38
#define VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO                     39
#define VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO                 40
#define VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO                    42
#define VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER                         45
#define VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE                           6
#define VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO                       43

/* Promoted from VK_KHR_dynamic_rendering; the numbers are fixed by the extension spec. */
#define VK_STRUCTURE_TYPE_RENDERING_INFO                               1000044000
#define VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO                    1000044001
#define VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO               1000044002
#define VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES   1000044003

/* ---------------------------------------------------------------------------------------------
 * Enumerations (int32_t aliases: a field is exactly one 32-bit word)
 * ------------------------------------------------------------------------------------------- */

typedef int32_t VkImageLayout;
#define VK_IMAGE_LAYOUT_UNDEFINED                        0
#define VK_IMAGE_LAYOUT_GENERAL                          1
#define VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL          2
#define VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL          5
#define VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL              6
#define VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL              7
#define VK_IMAGE_LAYOUT_PREINITIALIZED                    8
#define VK_IMAGE_LAYOUT_PRESENT_SRC_KHR                   1000001002

typedef int32_t VkImageType;
#define VK_IMAGE_TYPE_1D 0
#define VK_IMAGE_TYPE_2D 1
#define VK_IMAGE_TYPE_3D 2

typedef int32_t VkImageViewType;
#define VK_IMAGE_VIEW_TYPE_1D 0
#define VK_IMAGE_VIEW_TYPE_2D 1
#define VK_IMAGE_VIEW_TYPE_3D 2

typedef int32_t VkFormat;
#define VK_FORMAT_UNDEFINED                    0
#define VK_FORMAT_R8_UNORM                     9
#define VK_FORMAT_R8G8B8A8_UNORM              37
#define VK_FORMAT_R8G8B8A8_SRGB               43
#define VK_FORMAT_B8G8R8A8_UNORM              44
#define VK_FORMAT_B8G8R8A8_SRGB               50
#define VK_FORMAT_R16G16B16A16_SFLOAT         97
#define VK_FORMAT_R32G32_SFLOAT              103
#define VK_FORMAT_R32G32B32A32_SFLOAT        109

typedef int32_t VkSampleCountFlagBits;
#define VK_SAMPLE_COUNT_1_BIT 1
#define VK_SAMPLE_COUNT_2_BIT 2
#define VK_SAMPLE_COUNT_4_BIT 4
#define VK_SAMPLE_COUNT_8_BIT 8
typedef VkFlags VkSampleCountFlags;

typedef VkFlags VkImageCreateFlags;
#define VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT 0x00000008u

typedef VkFlags VkImageUsageFlags;
#define VK_IMAGE_USAGE_TRANSFER_SRC_BIT     0x00000001u
#define VK_IMAGE_USAGE_TRANSFER_DST_BIT     0x00000002u
#define VK_IMAGE_USAGE_SAMPLED_BIT          0x00000004u
#define VK_IMAGE_USAGE_STORAGE_BIT          0x00000008u
#define VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT 0x00000010u
#define VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT 0x00000080u

typedef int32_t VkImageTiling;
#define VK_IMAGE_TILING_OPTIMAL 0
#define VK_IMAGE_TILING_LINEAR  1

typedef int32_t VkSharingMode;
#define VK_SHARING_MODE_EXCLUSIVE  0
#define VK_SHARING_MODE_CONCURRENT 1

typedef VkFlags VkImageAspectFlags;
#define VK_IMAGE_ASPECT_COLOR_BIT   0x00000001u
#define VK_IMAGE_ASPECT_DEPTH_BIT   0x00000002u
#define VK_IMAGE_ASPECT_STENCIL_BIT 0x00000004u

typedef int32_t VkComponentSwizzle;
#define VK_COMPONENT_SWIZZLE_IDENTITY 0
#define VK_COMPONENT_SWIZZLE_ZERO     1
#define VK_COMPONENT_SWIZZLE_ONE      2

typedef VkFlags VkBufferUsageFlags;
#define VK_BUFFER_USAGE_TRANSFER_SRC_BIT    0x00000001u
#define VK_BUFFER_USAGE_TRANSFER_DST_BIT    0x00000002u
#define VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT  0x00000010u
#define VK_BUFFER_USAGE_STORAGE_BUFFER_BIT  0x00000020u
#define VK_BUFFER_USAGE_INDEX_BUFFER_BIT    0x00000040u
#define VK_BUFFER_USAGE_VERTEX_BUFFER_BIT   0x00000080u

typedef VkFlags VkMemoryPropertyFlags;
#define VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT  0x00000001u
#define VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT  0x00000002u
#define VK_MEMORY_PROPERTY_HOST_COHERENT_BIT 0x00000004u
#define VK_MEMORY_PROPERTY_HOST_CACHED_BIT   0x00000008u

typedef VkFlags VkMemoryHeapFlags;

typedef VkFlags VkAccessFlags;
#define VK_ACCESS_INDIRECT_COMMAND_READ_BIT      0x00000001u
#define VK_ACCESS_SHADER_READ_BIT                0x00000020u
#define VK_ACCESS_SHADER_WRITE_BIT               0x00000040u
#define VK_ACCESS_COLOR_ATTACHMENT_READ_BIT      0x00000080u
#define VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT     0x00000100u
#define VK_ACCESS_TRANSFER_READ_BIT              0x00000800u
#define VK_ACCESS_TRANSFER_WRITE_BIT             0x00001000u
#define VK_ACCESS_HOST_READ_BIT                  0x00002000u
#define VK_ACCESS_HOST_WRITE_BIT                 0x00004000u
#define VK_ACCESS_MEMORY_READ_BIT                0x00008000u
#define VK_ACCESS_MEMORY_WRITE_BIT               0x00010000u

typedef VkFlags VkPipelineStageFlags;
#define VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT                0x00000001u
#define VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT              0x00000002u
#define VK_PIPELINE_STAGE_VERTEX_INPUT_BIT               0x00000004u
#define VK_PIPELINE_STAGE_VERTEX_SHADER_BIT              0x00000008u
#define VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT            0x00000080u
#define VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT       0x00000100u
#define VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT        0x00000200u
#define VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT    0x00000400u
#define VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT             0x00000800u
#define VK_PIPELINE_STAGE_TRANSFER_BIT                   0x00001000u
#define VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT             0x00002000u
#define VK_PIPELINE_STAGE_HOST_BIT                       0x00004000u
#define VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT               0x00008000u
#define VK_PIPELINE_STAGE_ALL_COMMANDS_BIT               0x00010000u

typedef VkFlags VkShaderStageFlags;
#define VK_SHADER_STAGE_VERTEX_BIT   0x00000001u
#define VK_SHADER_STAGE_FRAGMENT_BIT 0x00000010u

typedef VkFlags VkDependencyFlags;
#define VK_DEPENDENCY_BY_REGION_BIT 0x00000001u

typedef int32_t VkDescriptorType;
#define VK_DESCRIPTOR_TYPE_SAMPLER                0
#define VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER 1
#define VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER         6
#define VK_DESCRIPTOR_TYPE_STORAGE_BUFFER         7

typedef int32_t VkFilter;
#define VK_FILTER_NEAREST 0
#define VK_FILTER_LINEAR  1

typedef int32_t VkSamplerMipmapMode;
#define VK_SAMPLER_MIPMAP_MODE_NEAREST 0
#define VK_SAMPLER_MIPMAP_MODE_LINEAR  1

typedef int32_t VkSamplerAddressMode;
#define VK_SAMPLER_ADDRESS_MODE_REPEAT          0
#define VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE   2
#define VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER 3

typedef int32_t VkBorderColor;
#define VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK 0
#define VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK      2
#define VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE      4

typedef int32_t VkPipelineBindPoint;
#define VK_PIPELINE_BIND_POINT_GRAPHICS 0

typedef int32_t VkPrimitiveTopology;
#define VK_PRIMITIVE_TOPOLOGY_POINT_LIST     0
#define VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST  3
#define VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP 4

typedef int32_t VkPolygonMode;
#define VK_POLYGON_MODE_FILL 0

typedef VkFlags VkCullModeFlags;
#define VK_CULL_MODE_NONE      0x00000000u
#define VK_CULL_MODE_FRONT_BIT 0x00000001u
#define VK_CULL_MODE_BACK_BIT  0x00000002u

typedef int32_t VkFrontFace;
#define VK_FRONT_FACE_COUNTER_CLOCKWISE 0
#define VK_FRONT_FACE_CLOCKWISE        1

typedef int32_t VkBlendFactor;
#define VK_BLEND_FACTOR_ZERO                0
#define VK_BLEND_FACTOR_ONE                 1
#define VK_BLEND_FACTOR_SRC_ALPHA           6
#define VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA 7
#define VK_BLEND_FACTOR_DST_ALPHA           8
#define VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA 9

typedef int32_t VkBlendOp;
#define VK_BLEND_OP_ADD             0
#define VK_BLEND_OP_SUBTRACT        1
#define VK_BLEND_OP_REVERSE_SUBTRACT 2

typedef VkFlags VkColorComponentFlags;
#define VK_COLOR_COMPONENT_R_BIT 0x00000001u
#define VK_COLOR_COMPONENT_G_BIT 0x00000002u
#define VK_COLOR_COMPONENT_B_BIT 0x00000004u
#define VK_COLOR_COMPONENT_A_BIT 0x00000008u

typedef int32_t VkDynamicState;
#define VK_DYNAMIC_STATE_VIEWPORT 0
#define VK_DYNAMIC_STATE_SCISSOR  1

typedef int32_t VkAttachmentLoadOp;
#define VK_ATTACHMENT_LOAD_OP_LOAD      0
#define VK_ATTACHMENT_LOAD_OP_CLEAR     1
#define VK_ATTACHMENT_LOAD_OP_DONT_CARE 2

typedef int32_t VkAttachmentStoreOp;
#define VK_ATTACHMENT_STORE_OP_STORE      0
#define VK_ATTACHMENT_STORE_OP_DONT_CARE  1

typedef int32_t VkCommandBufferLevel;
#define VK_COMMAND_BUFFER_LEVEL_PRIMARY 0

/* VkSubpassContents, passed to vkCmdBeginRenderPass. */
typedef int32_t VkSubpassContents;
#define VK_SUBPASS_CONTENTS_INLINE                    0
#define VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS 1

typedef VkFlags VkCommandBufferUsageFlags;
#define VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT      0x00000001u
#define VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT 0x00000002u

typedef VkFlags VkCommandPoolCreateFlags;
#define VK_COMMAND_POOL_CREATE_TRANSIENT_BIT            0x00000001u
#define VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT 0x00000002u

typedef VkFlags VkFenceCreateFlags;
#define VK_FENCE_CREATE_SIGNALED_BIT 0x00000001u

typedef VkFlags VkQueueFlags;
#define VK_QUEUE_GRAPHICS_BIT 0x00000001u
#define VK_QUEUE_COMPUTE_BIT  0x00000002u
#define VK_QUEUE_TRANSFER_BIT 0x00000004u

typedef int32_t VkVertexInputRate;
#define VK_VERTEX_INPUT_RATE_VERTEX 0

typedef int32_t VkResolveModeFlagBits;
#define VK_RESOLVE_MODE_NONE 0

typedef VkFlags VkInstanceCreateFlags;
#define VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR 0x00000001u

typedef VkFlags VkDeviceCreateFlags;
typedef VkFlags VkDeviceQueueCreateFlags;
typedef VkFlags VkBufferCreateFlags;
typedef VkFlags VkImageViewCreateFlags;
typedef VkFlags VkSamplerCreateFlags;
typedef VkFlags VkDescriptorSetLayoutCreateFlags;
typedef VkFlags VkDescriptorPoolCreateFlags;
#define VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT 0x00000001u
typedef VkFlags VkPipelineLayoutCreateFlags;
typedef VkFlags VkShaderModuleCreateFlags;
typedef VkFlags VkPipelineCreateFlags;
typedef VkFlags VkPipelineShaderStageCreateFlags;
typedef VkFlags VkPipelineVertexInputStateCreateFlags;
typedef VkFlags VkPipelineInputAssemblyStateCreateFlags;
typedef VkFlags VkPipelineViewportStateCreateFlags;
typedef VkFlags VkPipelineRasterizationStateCreateFlags;
typedef VkFlags VkPipelineTessellationStateCreateFlags;
typedef VkFlags VkPipelineMultisampleStateCreateFlags;
typedef VkFlags VkPipelineDepthStencilStateCreateFlags;
typedef VkFlags VkPipelineColorBlendStateCreateFlags;
typedef VkFlags VkPipelineDynamicStateCreateFlags;
typedef VkFlags VkRenderPassCreateFlags;
typedef VkFlags VkFramebufferCreateFlags;
typedef VkFlags VkAttachmentDescriptionFlags;
typedef VkFlags VkSubpassDescriptionFlags;
typedef VkFlags VkRenderingFlags;

/* ---------------------------------------------------------------------------------------------
 * Small structs
 * ------------------------------------------------------------------------------------------- */

typedef struct VkExtent2D { uint32_t width; uint32_t height; } VkExtent2D;
typedef struct VkExtent3D { uint32_t width; uint32_t height; uint32_t depth; } VkExtent3D;
typedef struct VkOffset2D { int32_t x; int32_t y; } VkOffset2D;
typedef struct VkOffset3D { int32_t x; int32_t y; int32_t z; } VkOffset3D;
typedef struct VkRect2D { VkOffset2D offset; VkExtent2D extent; } VkRect2D;
typedef struct VkViewport {
    float x, y, width, height, minDepth, maxDepth;
} VkViewport;

typedef struct VkComponentMapping {
    VkComponentSwizzle r, g, b, a;
} VkComponentMapping;

typedef struct VkImageSubresourceRange {
    VkImageAspectFlags aspectMask;
    uint32_t baseMipLevel;
    uint32_t levelCount;
    uint32_t baseArrayLayer;
    uint32_t layerCount;
} VkImageSubresourceRange;

typedef struct VkImageSubresourceLayers {
    VkImageAspectFlags aspectMask;
    uint32_t mipLevel;
    uint32_t baseArrayLayer;
    uint32_t layerCount;
} VkImageSubresourceLayers;

typedef struct VkBufferImageCopy {
    VkDeviceSize bufferOffset;
    uint32_t bufferRowLength;
    uint32_t bufferImageHeight;
    VkImageSubresourceLayers imageSubresource;
    VkOffset3D imageOffset;
    VkExtent3D imageExtent;
} VkBufferImageCopy;

typedef struct VkClearDepthStencilValue { float depth; uint32_t stencil; } VkClearDepthStencilValue;

typedef union VkClearColorValue {
    float float32[4];
    int32_t int32[4];
    uint32_t uint32[4];
} VkClearColorValue;

typedef union VkClearValue {
    VkClearColorValue color;
    VkClearDepthStencilValue depthStencil;
} VkClearValue;

typedef VkFlags VkFormatFeatureFlags;

/* Only the bits the backend probes: whether a format can be sampled with linear filtering, and
 * whether it can be a blended colour attachment. */
#define VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT                 0x00000001u
#define VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT               0x00000080u
#define VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT         0x00000100u
#define VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT    0x00001000u

typedef struct VkFormatProperties {
    VkFormatFeatureFlags linearTilingFeatures;
    VkFormatFeatureFlags optimalTilingFeatures;
    VkFormatFeatureFlags bufferFeatures;
} VkFormatProperties;

typedef struct VkMemoryType {
    VkMemoryPropertyFlags propertyFlags;
    uint32_t heapIndex;
} VkMemoryType;

typedef struct VkMemoryHeap {
    VkDeviceSize size;
    VkMemoryHeapFlags flags;
} VkMemoryHeap;

typedef struct VkPhysicalDeviceMemoryProperties {
    uint32_t memoryTypeCount;
    VkMemoryType memoryTypes[VK_MAX_MEMORY_TYPES];
    uint32_t memoryHeapCount;
    VkMemoryHeap memoryHeaps[VK_MAX_MEMORY_HEAPS];
} VkPhysicalDeviceMemoryProperties;

typedef struct VkMemoryRequirements {
    VkDeviceSize size;
    VkDeviceSize alignment;
    uint32_t memoryTypeBits;
} VkMemoryRequirements;

typedef struct VkExtensionProperties {
    char extensionName[VK_MAX_EXTENSION_NAME_SIZE];
    uint32_t specVersion;
} VkExtensionProperties;

typedef struct VkQueueFamilyProperties {
    VkQueueFlags queueFlags;
    uint32_t queueCount;
    uint32_t timestampValidBits;
    VkExtent3D minImageTransferGranularity;
} VkQueueFamilyProperties;

typedef struct VkSpecializationInfo {
    uint32_t mapEntryCount;
    const void *pMapEntries;
    size_t dataSize;
    const void *pData;
} VkSpecializationInfo;

/* ---------------------------------------------------------------------------------------------
 * Instance and device creation
 * ------------------------------------------------------------------------------------------- */

typedef struct VkApplicationInfo {
    VkStructureType sType;
    const void *pNext;
    const char *pApplicationName;
    uint32_t applicationVersion;
    const char *pEngineName;
    uint32_t engineVersion;
    uint32_t apiVersion;
} VkApplicationInfo;

typedef struct VkInstanceCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkInstanceCreateFlags flags;
    const VkApplicationInfo *pApplicationInfo;
    uint32_t enabledLayerCount;
    const char *const *ppEnabledLayerNames;
    uint32_t enabledExtensionCount;
    const char *const *ppEnabledExtensionNames;
} VkInstanceCreateInfo;

typedef struct VkDeviceQueueCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkDeviceQueueCreateFlags flags;
    uint32_t queueFamilyIndex;
    uint32_t queueCount;
    const float *pQueuePriorities;
} VkDeviceQueueCreateInfo;

typedef struct VkDeviceCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkDeviceCreateFlags flags;
    uint32_t queueCreateInfoCount;
    const VkDeviceQueueCreateInfo *pQueueCreateInfos;
    uint32_t enabledLayerCount;
    const char *const *ppEnabledLayerNames;
    uint32_t enabledExtensionCount;
    const char *const *ppEnabledExtensionNames;
    const void *pEnabledFeatures;   /* const VkPhysicalDeviceFeatures*; never used here */
} VkDeviceCreateInfo;

/* ---------------------------------------------------------------------------------------------
 * Resources
 * ------------------------------------------------------------------------------------------- */

typedef struct VkImageCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkImageCreateFlags flags;
    VkImageType imageType;
    VkFormat format;
    VkExtent3D extent;
    uint32_t mipLevels;
    uint32_t arrayLayers;
    VkSampleCountFlagBits samples;
    VkImageTiling tiling;
    VkImageUsageFlags usage;
    VkSharingMode sharingMode;
    uint32_t queueFamilyIndexCount;
    const uint32_t *pQueueFamilyIndices;
    VkImageLayout initialLayout;
} VkImageCreateInfo;

typedef struct VkImageViewCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkImageViewCreateFlags flags;
    VkImage image;
    VkImageViewType viewType;
    VkFormat format;
    VkComponentMapping components;
    VkImageSubresourceRange subresourceRange;
} VkImageViewCreateInfo;

typedef struct VkBufferCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkBufferCreateFlags flags;
    VkDeviceSize size;
    VkBufferUsageFlags usage;
    VkSharingMode sharingMode;
    uint32_t queueFamilyIndexCount;
    const uint32_t *pQueueFamilyIndices;
} VkBufferCreateInfo;

typedef struct VkMemoryAllocateInfo {
    VkStructureType sType;
    const void *pNext;
    VkDeviceSize allocationSize;
    uint32_t memoryTypeIndex;
} VkMemoryAllocateInfo;

typedef struct VkMappedMemoryRange {
    VkStructureType sType;
    const void *pNext;
    VkDeviceMemory memory;
    VkDeviceSize offset;
    VkDeviceSize size;
} VkMappedMemoryRange;

typedef struct VkSamplerCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkSamplerCreateFlags flags;
    VkFilter magFilter;
    VkFilter minFilter;
    VkSamplerMipmapMode mipmapMode;
    VkSamplerAddressMode addressModeU;
    VkSamplerAddressMode addressModeV;
    VkSamplerAddressMode addressModeW;
    float mipLodBias;
    VkBool32 anisotropyEnable;
    float maxAnisotropy;
    VkBool32 compareEnable;
    int32_t compareOp;          /* VkCompareOp */
    float minLod;
    float maxLod;
    VkBorderColor borderColor;
    VkBool32 unnormalizedCoordinates;
} VkSamplerCreateInfo;

typedef struct VkImageMemoryBarrier {
    VkStructureType sType;
    const void *pNext;
    VkAccessFlags srcAccessMask;
    VkAccessFlags dstAccessMask;
    VkImageLayout oldLayout;
    VkImageLayout newLayout;
    uint32_t srcQueueFamilyIndex;
    uint32_t dstQueueFamilyIndex;
    VkImage image;
    VkImageSubresourceRange subresourceRange;
} VkImageMemoryBarrier;

/* ---------------------------------------------------------------------------------------------
 * Descriptors
 * ------------------------------------------------------------------------------------------- */

typedef struct VkDescriptorSetLayoutBinding {
    uint32_t binding;
    VkDescriptorType descriptorType;
    uint32_t descriptorCount;
    VkShaderStageFlags stageFlags;
    const VkSampler *pImmutableSamplers;
} VkDescriptorSetLayoutBinding;

typedef struct VkDescriptorSetLayoutCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkDescriptorSetLayoutCreateFlags flags;
    uint32_t bindingCount;
    const VkDescriptorSetLayoutBinding *pBindings;
} VkDescriptorSetLayoutCreateInfo;

typedef struct VkDescriptorPoolSize {
    VkDescriptorType type;
    uint32_t descriptorCount;
} VkDescriptorPoolSize;

typedef struct VkDescriptorPoolCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkDescriptorPoolCreateFlags flags;
    uint32_t maxSets;
    uint32_t poolSizeCount;
    const VkDescriptorPoolSize *pPoolSizes;
} VkDescriptorPoolCreateInfo;

typedef struct VkDescriptorSetAllocateInfo {
    VkStructureType sType;
    const void *pNext;
    VkDescriptorPool descriptorPool;
    uint32_t descriptorSetCount;
    const VkDescriptorSetLayout *pSetLayouts;
} VkDescriptorSetAllocateInfo;

typedef struct VkDescriptorImageInfo {
    VkSampler sampler;
    VkImageView imageView;
    VkImageLayout imageLayout;
} VkDescriptorImageInfo;

typedef struct VkDescriptorBufferInfo {
    VkBuffer buffer;
    VkDeviceSize offset;
    VkDeviceSize range;
} VkDescriptorBufferInfo;

typedef struct VkWriteDescriptorSet {
    VkStructureType sType;
    const void *pNext;
    VkDescriptorSet dstSet;
    uint32_t dstBinding;
    uint32_t dstArrayElement;
    uint32_t descriptorCount;
    VkDescriptorType descriptorType;
    const VkDescriptorImageInfo *pImageInfo;
    const VkDescriptorBufferInfo *pBufferInfo;
    const VkBufferView *pTexelBufferView;
} VkWriteDescriptorSet;

/* ---------------------------------------------------------------------------------------------
 * Pipelines
 * ------------------------------------------------------------------------------------------- */

typedef struct VkPushConstantRange {
    VkShaderStageFlags stageFlags;
    uint32_t offset;
    uint32_t size;
} VkPushConstantRange;

typedef struct VkPipelineLayoutCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineLayoutCreateFlags flags;
    uint32_t setLayoutCount;
    const VkDescriptorSetLayout *pSetLayouts;
    uint32_t pushConstantRangeCount;
    const VkPushConstantRange *pPushConstantRanges;
} VkPipelineLayoutCreateInfo;

typedef struct VkShaderModuleCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkShaderModuleCreateFlags flags;
    size_t codeSize;
    const uint32_t *pCode;
} VkShaderModuleCreateInfo;

typedef struct VkPipelineShaderStageCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineShaderStageCreateFlags flags;
    VkShaderStageFlags stage;       /* VkShaderStageFlagBits */
    VkShaderModule module;
    const char *pName;
    const VkSpecializationInfo *pSpecializationInfo;
} VkPipelineShaderStageCreateInfo;

typedef struct VkVertexInputBindingDescription {
    uint32_t binding;
    uint32_t stride;
    VkVertexInputRate inputRate;
} VkVertexInputBindingDescription;

typedef struct VkVertexInputAttributeDescription {
    uint32_t location;
    uint32_t binding;
    VkFormat format;
    uint32_t offset;
} VkVertexInputAttributeDescription;

typedef struct VkPipelineVertexInputStateCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineVertexInputStateCreateFlags flags;
    uint32_t vertexBindingDescriptionCount;
    const VkVertexInputBindingDescription *pVertexBindingDescriptions;
    uint32_t vertexAttributeDescriptionCount;
    const VkVertexInputAttributeDescription *pVertexAttributeDescriptions;
} VkPipelineVertexInputStateCreateInfo;

typedef struct VkPipelineInputAssemblyStateCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineInputAssemblyStateCreateFlags flags;
    VkPrimitiveTopology topology;
    VkBool32 primitiveRestartEnable;
} VkPipelineInputAssemblyStateCreateInfo;

typedef struct VkPipelineViewportStateCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineViewportStateCreateFlags flags;
    uint32_t viewportCount;
    const VkViewport *pViewports;
    uint32_t scissorCount;
    const VkRect2D *pScissors;
} VkPipelineViewportStateCreateInfo;

typedef struct VkPipelineRasterizationStateCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineRasterizationStateCreateFlags flags;
    VkBool32 depthClampEnable;
    VkBool32 rasterizerDiscardEnable;
    VkPolygonMode polygonMode;
    VkCullModeFlags cullMode;
    VkFrontFace frontFace;
    VkBool32 depthBiasEnable;
    float depthBiasConstantFactor;
    float depthBiasClamp;
    float depthBiasSlopeFactor;
    float lineWidth;
} VkPipelineRasterizationStateCreateInfo;

typedef struct VkPipelineMultisampleStateCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineMultisampleStateCreateFlags flags;
    VkSampleCountFlagBits rasterizationSamples;
    VkBool32 sampleShadingEnable;
    float minSampleShading;
    const uint32_t *pSampleMask;    /* const VkSampleMask* */
    VkBool32 alphaToCoverageEnable;
    VkBool32 alphaToOneEnable;
} VkPipelineMultisampleStateCreateInfo;

typedef struct VkStencilOpState {
    int32_t failOp;
    int32_t passOp;
    int32_t depthFailOp;
    int32_t compareOp;
    uint32_t compareMask;
    uint32_t writeMask;
    uint32_t reference;
} VkStencilOpState;

typedef struct VkPipelineDepthStencilStateCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineDepthStencilStateCreateFlags flags;
    VkBool32 depthTestEnable;
    VkBool32 depthWriteEnable;
    int32_t depthCompareOp;         /* VkCompareOp */
    VkBool32 depthBoundsTestEnable;
    VkBool32 stencilTestEnable;
    VkStencilOpState front;
    VkStencilOpState back;
    float minDepthBounds;
    float maxDepthBounds;
} VkPipelineDepthStencilStateCreateInfo;

typedef struct VkPipelineColorBlendAttachmentState {
    VkBool32 blendEnable;
    VkBlendFactor srcColorBlendFactor;
    VkBlendFactor dstColorBlendFactor;
    VkBlendOp colorBlendOp;
    VkBlendFactor srcAlphaBlendFactor;
    VkBlendFactor dstAlphaBlendFactor;
    VkBlendOp alphaBlendOp;
    VkColorComponentFlags colorWriteMask;
} VkPipelineColorBlendAttachmentState;

typedef struct VkPipelineColorBlendStateCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineColorBlendStateCreateFlags flags;
    VkBool32 logicOpEnable;
    int32_t logicOp;                /* VkLogicOp */
    uint32_t attachmentCount;
    const VkPipelineColorBlendAttachmentState *pAttachments;
    float blendConstants[4];
} VkPipelineColorBlendStateCreateInfo;

typedef struct VkPipelineDynamicStateCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineDynamicStateCreateFlags flags;
    uint32_t dynamicStateCount;
    const VkDynamicState *pDynamicStates;
} VkPipelineDynamicStateCreateInfo;

typedef struct VkPipelineTessellationStateCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineTessellationStateCreateFlags flags;
    uint32_t patchControlPoints;
} VkPipelineTessellationStateCreateInfo;

typedef struct VkPipelineRenderingCreateInfo {
    VkStructureType sType;
    const void *pNext;
    uint32_t viewMask;
    uint32_t colorAttachmentCount;
    const VkFormat *pColorAttachmentFormats;
    VkFormat depthAttachmentFormat;
    VkFormat stencilAttachmentFormat;
} VkPipelineRenderingCreateInfo;

/* The pNext chain entry that switches dynamic rendering on at device creation. */
typedef struct VkPhysicalDeviceDynamicRenderingFeatures {
    VkStructureType sType;
    void *pNext;
    VkBool32 dynamicRendering;
} VkPhysicalDeviceDynamicRenderingFeatures;

typedef struct VkGraphicsPipelineCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkPipelineCreateFlags flags;
    uint32_t stageCount;
    const VkPipelineShaderStageCreateInfo *pStages;
    const VkPipelineVertexInputStateCreateInfo *pVertexInputState;
    const VkPipelineInputAssemblyStateCreateInfo *pInputAssemblyState;
    const VkPipelineTessellationStateCreateInfo *pTessellationState;
    const VkPipelineViewportStateCreateInfo *pViewportState;
    const VkPipelineRasterizationStateCreateInfo *pRasterizationState;
    const VkPipelineMultisampleStateCreateInfo *pMultisampleState;
    const VkPipelineDepthStencilStateCreateInfo *pDepthStencilState;
    const VkPipelineColorBlendStateCreateInfo *pColorBlendState;
    const VkPipelineDynamicStateCreateInfo *pDynamicState;
    VkPipelineLayout layout;
    VkRenderPass renderPass;
    uint32_t subpass;
    VkPipeline basePipelineHandle;
    int32_t basePipelineIndex;
} VkGraphicsPipelineCreateInfo;

/* ---------------------------------------------------------------------------------------------
 * Render passes and dynamic rendering
 * ------------------------------------------------------------------------------------------- */

typedef struct VkAttachmentDescription {
    VkAttachmentDescriptionFlags flags;
    VkFormat format;
    VkSampleCountFlagBits samples;
    VkAttachmentLoadOp loadOp;
    VkAttachmentStoreOp storeOp;
    VkAttachmentLoadOp stencilLoadOp;
    VkAttachmentStoreOp stencilStoreOp;
    VkImageLayout initialLayout;
    VkImageLayout finalLayout;
} VkAttachmentDescription;

typedef struct VkAttachmentReference {
    uint32_t attachment;
    VkImageLayout layout;
} VkAttachmentReference;

typedef struct VkSubpassDescription {
    VkSubpassDescriptionFlags flags;
    VkPipelineBindPoint pipelineBindPoint;
    uint32_t inputAttachmentCount;
    const VkAttachmentReference *pInputAttachments;
    uint32_t colorAttachmentCount;
    const VkAttachmentReference *pColorAttachments;
    const VkAttachmentReference *pResolveAttachments;
    const VkAttachmentReference *pDepthStencilAttachment;
    uint32_t preserveAttachmentCount;
    const uint32_t *pPreserveAttachments;
} VkSubpassDescription;

typedef struct VkSubpassDependency {
    uint32_t srcSubpass;
    uint32_t dstSubpass;
    VkPipelineStageFlags srcStageMask;
    VkPipelineStageFlags dstStageMask;
    VkAccessFlags srcAccessMask;
    VkAccessFlags dstAccessMask;
    VkDependencyFlags dependencyFlags;
} VkSubpassDependency;

typedef struct VkRenderPassCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkRenderPassCreateFlags flags;
    uint32_t attachmentCount;
    const VkAttachmentDescription *pAttachments;
    uint32_t subpassCount;
    const VkSubpassDescription *pSubpasses;
    uint32_t dependencyCount;
    const VkSubpassDependency *pDependencies;
} VkRenderPassCreateInfo;

typedef struct VkFramebufferCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkFramebufferCreateFlags flags;
    VkRenderPass renderPass;
    uint32_t attachmentCount;
    const VkImageView *pAttachments;
    uint32_t width;
    uint32_t height;
    uint32_t layers;
} VkFramebufferCreateInfo;

typedef struct VkRenderPassBeginInfo {
    VkStructureType sType;
    const void *pNext;
    VkRenderPass renderPass;
    VkFramebuffer framebuffer;
    VkRect2D renderArea;
    uint32_t clearValueCount;
    const VkClearValue *pClearValues;
} VkRenderPassBeginInfo;

typedef struct VkRenderingAttachmentInfo {
    VkStructureType sType;
    const void *pNext;
    VkImageView imageView;
    VkImageLayout imageLayout;
    VkResolveModeFlagBits resolveMode;
    VkImageView resolveImageView;
    VkImageLayout resolveImageLayout;
    VkAttachmentLoadOp loadOp;
    VkAttachmentStoreOp storeOp;
    VkClearValue clearValue;
} VkRenderingAttachmentInfo;

typedef struct VkRenderingInfo {
    VkStructureType sType;
    const void *pNext;
    VkRenderingFlags flags;
    VkRect2D renderArea;
    uint32_t layerCount;
    uint32_t viewMask;
    uint32_t colorAttachmentCount;
    const VkRenderingAttachmentInfo *pColorAttachments;
    const VkRenderingAttachmentInfo *pDepthAttachment;
    const VkRenderingAttachmentInfo *pStencilAttachment;
} VkRenderingInfo;

/* ---------------------------------------------------------------------------------------------
 * Command buffers and submission
 * ------------------------------------------------------------------------------------------- */

typedef struct VkCommandPoolCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkCommandPoolCreateFlags flags;
    uint32_t queueFamilyIndex;
} VkCommandPoolCreateInfo;

typedef struct VkCommandBufferAllocateInfo {
    VkStructureType sType;
    const void *pNext;
    VkCommandPool commandPool;
    VkCommandBufferLevel level;
    uint32_t commandBufferCount;
} VkCommandBufferAllocateInfo;

typedef struct VkCommandBufferInheritanceInfo VkCommandBufferInheritanceInfo;   /* never filled */

typedef struct VkCommandBufferBeginInfo {
    VkStructureType sType;
    const void *pNext;
    VkCommandBufferUsageFlags flags;
    const VkCommandBufferInheritanceInfo *pInheritanceInfo;
} VkCommandBufferBeginInfo;

typedef struct VkSubmitInfo {
    VkStructureType sType;
    const void *pNext;
    uint32_t waitSemaphoreCount;
    const VkSemaphore *pWaitSemaphores;
    const VkPipelineStageFlags *pWaitDstStageMask;
    uint32_t commandBufferCount;
    const VkCommandBuffer *pCommandBuffers;
    uint32_t signalSemaphoreCount;
    const VkSemaphore *pSignalSemaphores;
} VkSubmitInfo;

typedef struct VkFenceCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkFenceCreateFlags flags;
} VkFenceCreateInfo;

/* ---------------------------------------------------------------------------------------------
 * Entry points
 *
 * Only the functions this library actually calls. Every one is resolved through the host, so no
 * symbol here is ever referenced by the linker.
 * ------------------------------------------------------------------------------------------- */

typedef void (VKAPI_PTR *PFN_vkVoidFunction)(void);
typedef PFN_vkVoidFunction (VKAPI_PTR *PFN_vkGetInstanceProcAddr)(VkInstance, const char *);
typedef PFN_vkVoidFunction (VKAPI_PTR *PFN_vkGetDeviceProcAddr)(VkDevice, const char *);

typedef VkResult (VKAPI_PTR *PFN_vkEnumerateInstanceExtensionProperties)(const char *, uint32_t *, VkExtensionProperties *);
typedef VkResult (VKAPI_PTR *PFN_vkCreateInstance)(const VkInstanceCreateInfo *, const void *, VkInstance *);
typedef void     (VKAPI_PTR *PFN_vkDestroyInstance)(VkInstance, const void *);
typedef VkResult (VKAPI_PTR *PFN_vkEnumeratePhysicalDevices)(VkInstance, uint32_t *, VkPhysicalDevice *);
typedef void     (VKAPI_PTR *PFN_vkGetPhysicalDeviceQueueFamilyProperties)(VkPhysicalDevice, uint32_t *, VkQueueFamilyProperties *);
typedef void     (VKAPI_PTR *PFN_vkGetPhysicalDeviceMemoryProperties)(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties *);
typedef void     (VKAPI_PTR *PFN_vkGetPhysicalDeviceFormatProperties)(VkPhysicalDevice, VkFormat, VkFormatProperties *);
typedef VkResult (VKAPI_PTR *PFN_vkEnumerateDeviceExtensionProperties)(VkPhysicalDevice, const char *, uint32_t *, VkExtensionProperties *);
typedef VkResult (VKAPI_PTR *PFN_vkCreateDevice)(VkPhysicalDevice, const VkDeviceCreateInfo *, const void *, VkDevice *);
typedef void     (VKAPI_PTR *PFN_vkDestroyDevice)(VkDevice, const void *);
typedef void     (VKAPI_PTR *PFN_vkGetDeviceQueue)(VkDevice, uint32_t, uint32_t, VkQueue *);

typedef VkResult (VKAPI_PTR *PFN_vkCreateCommandPool)(VkDevice, const VkCommandPoolCreateInfo *, const void *, VkCommandPool *);
typedef void     (VKAPI_PTR *PFN_vkDestroyCommandPool)(VkDevice, VkCommandPool, const void *);
typedef VkResult (VKAPI_PTR *PFN_vkResetCommandPool)(VkDevice, VkCommandPool, VkFlags);
typedef VkResult (VKAPI_PTR *PFN_vkAllocateCommandBuffers)(VkDevice, const VkCommandBufferAllocateInfo *, VkCommandBuffer *);
typedef VkResult (VKAPI_PTR *PFN_vkBeginCommandBuffer)(VkCommandBuffer, const VkCommandBufferBeginInfo *);
typedef VkResult (VKAPI_PTR *PFN_vkEndCommandBuffer)(VkCommandBuffer);

typedef VkResult (VKAPI_PTR *PFN_vkQueueSubmit)(VkQueue, uint32_t, const VkSubmitInfo *, VkFence);
typedef VkResult (VKAPI_PTR *PFN_vkQueueWaitIdle)(VkQueue);
typedef VkResult (VKAPI_PTR *PFN_vkDeviceWaitIdle)(VkDevice);
typedef VkResult (VKAPI_PTR *PFN_vkCreateFence)(VkDevice, const VkFenceCreateInfo *, const void *, VkFence *);
typedef void     (VKAPI_PTR *PFN_vkDestroyFence)(VkDevice, VkFence, const void *);
typedef VkResult (VKAPI_PTR *PFN_vkWaitForFences)(VkDevice, uint32_t, const VkFence *, VkBool32, uint64_t);
typedef VkResult (VKAPI_PTR *PFN_vkResetFences)(VkDevice, uint32_t, const VkFence *);

typedef VkResult (VKAPI_PTR *PFN_vkCreateBuffer)(VkDevice, const VkBufferCreateInfo *, const void *, VkBuffer *);
typedef void     (VKAPI_PTR *PFN_vkDestroyBuffer)(VkDevice, VkBuffer, const void *);
typedef void     (VKAPI_PTR *PFN_vkGetBufferMemoryRequirements)(VkDevice, VkBuffer, VkMemoryRequirements *);
typedef VkResult (VKAPI_PTR *PFN_vkBindBufferMemory)(VkDevice, VkBuffer, VkDeviceMemory, VkDeviceSize);
typedef VkResult (VKAPI_PTR *PFN_vkCreateImage)(VkDevice, const VkImageCreateInfo *, const void *, VkImage *);
typedef void     (VKAPI_PTR *PFN_vkDestroyImage)(VkDevice, VkImage, const void *);
typedef void     (VKAPI_PTR *PFN_vkGetImageMemoryRequirements)(VkDevice, VkImage, VkMemoryRequirements *);
typedef VkResult (VKAPI_PTR *PFN_vkBindImageMemory)(VkDevice, VkImage, VkDeviceMemory, VkDeviceSize);
typedef VkResult (VKAPI_PTR *PFN_vkAllocateMemory)(VkDevice, const VkMemoryAllocateInfo *, const void *, VkDeviceMemory *);
typedef void     (VKAPI_PTR *PFN_vkFreeMemory)(VkDevice, VkDeviceMemory, const void *);
typedef VkResult (VKAPI_PTR *PFN_vkMapMemory)(VkDevice, VkDeviceMemory, VkDeviceSize, VkDeviceSize, VkFlags, void **);
typedef void     (VKAPI_PTR *PFN_vkUnmapMemory)(VkDevice, VkDeviceMemory);
typedef VkResult (VKAPI_PTR *PFN_vkFlushMappedMemoryRanges)(VkDevice, uint32_t, const VkMappedMemoryRange *);
typedef VkResult (VKAPI_PTR *PFN_vkInvalidateMappedMemoryRanges)(VkDevice, uint32_t, const VkMappedMemoryRange *);

typedef VkResult (VKAPI_PTR *PFN_vkCreateImageView)(VkDevice, const VkImageViewCreateInfo *, const void *, VkImageView *);
typedef void     (VKAPI_PTR *PFN_vkDestroyImageView)(VkDevice, VkImageView, const void *);
typedef VkResult (VKAPI_PTR *PFN_vkCreateSampler)(VkDevice, const VkSamplerCreateInfo *, const void *, VkSampler *);
typedef void     (VKAPI_PTR *PFN_vkDestroySampler)(VkDevice, VkSampler, const void *);
typedef VkResult (VKAPI_PTR *PFN_vkCreateShaderModule)(VkDevice, const VkShaderModuleCreateInfo *, const void *, VkShaderModule *);
typedef void     (VKAPI_PTR *PFN_vkDestroyShaderModule)(VkDevice, VkShaderModule, const void *);

typedef VkResult (VKAPI_PTR *PFN_vkCreateDescriptorSetLayout)(VkDevice, const VkDescriptorSetLayoutCreateInfo *, const void *, VkDescriptorSetLayout *);
typedef void     (VKAPI_PTR *PFN_vkDestroyDescriptorSetLayout)(VkDevice, VkDescriptorSetLayout, const void *);
typedef VkResult (VKAPI_PTR *PFN_vkCreatePipelineLayout)(VkDevice, const VkPipelineLayoutCreateInfo *, const void *, VkPipelineLayout *);
typedef void     (VKAPI_PTR *PFN_vkDestroyPipelineLayout)(VkDevice, VkPipelineLayout, const void *);
typedef VkResult (VKAPI_PTR *PFN_vkCreateDescriptorPool)(VkDevice, const VkDescriptorPoolCreateInfo *, const void *, VkDescriptorPool *);
typedef void     (VKAPI_PTR *PFN_vkDestroyDescriptorPool)(VkDevice, VkDescriptorPool, const void *);
typedef VkResult (VKAPI_PTR *PFN_vkAllocateDescriptorSets)(VkDevice, const VkDescriptorSetAllocateInfo *, VkDescriptorSet *);
typedef void     (VKAPI_PTR *PFN_vkUpdateDescriptorSets)(VkDevice, uint32_t, const VkWriteDescriptorSet *, uint32_t, const void *);

typedef VkResult (VKAPI_PTR *PFN_vkCreateRenderPass)(VkDevice, const VkRenderPassCreateInfo *, const void *, VkRenderPass *);
typedef void     (VKAPI_PTR *PFN_vkDestroyRenderPass)(VkDevice, VkRenderPass, const void *);
typedef VkResult (VKAPI_PTR *PFN_vkCreateFramebuffer)(VkDevice, const VkFramebufferCreateInfo *, const void *, VkFramebuffer *);
typedef void     (VKAPI_PTR *PFN_vkDestroyFramebuffer)(VkDevice, VkFramebuffer, const void *);
typedef VkResult (VKAPI_PTR *PFN_vkCreateGraphicsPipelines)(VkDevice, VkPipelineCache, uint32_t, const VkGraphicsPipelineCreateInfo *, const void *, VkPipeline *);
typedef void     (VKAPI_PTR *PFN_vkDestroyPipeline)(VkDevice, VkPipeline, const void *);

typedef void (VKAPI_PTR *PFN_vkCmdPipelineBarrier)(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, uint32_t, const void *, uint32_t, const void *, uint32_t, const VkImageMemoryBarrier *);
typedef void (VKAPI_PTR *PFN_vkCmdCopyBufferToImage)(VkCommandBuffer, VkBuffer, VkImage, VkImageLayout, uint32_t, const VkBufferImageCopy *);
typedef void (VKAPI_PTR *PFN_vkCmdCopyImageToBuffer)(VkCommandBuffer, VkImage, VkImageLayout, VkBuffer, uint32_t, const VkBufferImageCopy *);
typedef void (VKAPI_PTR *PFN_vkCmdClearColorImage)(VkCommandBuffer, VkImage, VkImageLayout, const VkClearColorValue *, uint32_t, const VkImageSubresourceRange *);
typedef void (VKAPI_PTR *PFN_vkCmdBeginRenderPass)(VkCommandBuffer, const VkRenderPassBeginInfo *, VkSubpassContents);
typedef void (VKAPI_PTR *PFN_vkCmdEndRenderPass)(VkCommandBuffer);
typedef void (VKAPI_PTR *PFN_vkCmdSetViewport)(VkCommandBuffer, uint32_t, uint32_t, const VkViewport *);
typedef void (VKAPI_PTR *PFN_vkCmdSetScissor)(VkCommandBuffer, uint32_t, uint32_t, const VkRect2D *);
typedef void (VKAPI_PTR *PFN_vkCmdBindPipeline)(VkCommandBuffer, VkPipelineBindPoint, VkPipeline);
typedef void (VKAPI_PTR *PFN_vkCmdBindDescriptorSets)(VkCommandBuffer, VkPipelineBindPoint, VkPipelineLayout, uint32_t, uint32_t, const VkDescriptorSet *, uint32_t, const uint32_t *);
typedef void (VKAPI_PTR *PFN_vkCmdBindVertexBuffers)(VkCommandBuffer, uint32_t, uint32_t, const VkBuffer *, const VkDeviceSize *);
typedef void (VKAPI_PTR *PFN_vkCmdPushConstants)(VkCommandBuffer, VkPipelineLayout, VkShaderStageFlags, uint32_t, uint32_t, const void *);
typedef void (VKAPI_PTR *PFN_vkCmdDraw)(VkCommandBuffer, uint32_t, uint32_t, uint32_t, uint32_t);
typedef void (VKAPI_PTR *PFN_vkCmdBeginRendering)(VkCommandBuffer, const VkRenderingInfo *);
typedef void (VKAPI_PTR *PFN_vkCmdEndRendering)(VkCommandBuffer);

/* ---------------------------------------------------------------------------------------------
 * Version helpers
 * ------------------------------------------------------------------------------------------- */

#define VELUM_VK_MAKE_VERSION(major, minor, patch) \
    ((((uint32_t)(major)) << 22) | (((uint32_t)(minor)) << 12) | ((uint32_t)(patch)))
#define VK_API_VERSION_1_0 VELUM_VK_MAKE_VERSION(1, 0, 0)
#define VK_API_VERSION_1_1 VELUM_VK_MAKE_VERSION(1, 1, 0)
#define VK_API_VERSION_1_2 VELUM_VK_MAKE_VERSION(1, 2, 0)
#define VK_API_VERSION_1_3 VELUM_VK_MAKE_VERSION(1, 3, 0)

#ifdef __cplusplus
}
#endif

#endif /* VELUM_VK_ABI_H */