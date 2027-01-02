/* Included by the pinned SDL Vulkan backend. Never expose SDL internals or
 * device handles to the application. Each in-flight command owns a reference.
 */
#include <windows.h>
#include "../../video/khronos/vulkan/vulkan_win32.h"

typedef struct KRKR_VulkanPreview {
    VulkanRenderer *renderer;
    VkImage image;
    VkDeviceMemory memory;
    VkWin32KeyedMutexAcquireReleaseInfoKHR sync;
    SDL_AtomicInt refs;
    Uint32 width;
    Uint32 height;
    bool initialized;
    bool failed;
} KRKR_VulkanPreview;

static const void *KRKR_PreviewSubmission(void *preview) {
    return preview ? &((KRKR_VulkanPreview *)preview)->sync : NULL;
}

void KRKR_DestroyVulkanPreview(void *preview) {
    KRKR_VulkanPreview *p = (KRKR_VulkanPreview *)preview;
    if(p && SDL_AtomicDecRef(&p->refs)) {
        VulkanRenderer *r = p->renderer;
        r->vkDestroyImage(r->logicalDevice, p->image, NULL);
        r->vkFreeMemory(r->logicalDevice, p->memory, NULL);
        SDL_free(p);
    }
}

static bool KRKR_ImportPreview(KRKR_VulkanPreview *p, void *ntHandle,
                               Uint64 luid) {
    VulkanRenderer *r = p->renderer;
    const VkExternalMemoryHandleTypeFlagBits type =
        VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
    PFN_vkGetPhysicalDeviceProperties2 getProperties =
        (PFN_vkGetPhysicalDeviceProperties2)vkGetInstanceProcAddr(
            r->instance, "vkGetPhysicalDeviceProperties2");
    PFN_vkGetPhysicalDeviceImageFormatProperties2 getFormat =
        (PFN_vkGetPhysicalDeviceImageFormatProperties2)vkGetInstanceProcAddr(
            r->instance, "vkGetPhysicalDeviceImageFormatProperties2");
    PFN_vkGetMemoryWin32HandlePropertiesKHR getHandle =
        (PFN_vkGetMemoryWin32HandlePropertiesKHR)r->vkGetDeviceProcAddr(
            r->logicalDevice, "vkGetMemoryWin32HandlePropertiesKHR");
    VkPhysicalDeviceIDProperties id = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES
    };
    VkPhysicalDeviceProperties2 properties = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2
    };
    VkPhysicalDeviceExternalImageFormatInfo external = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO
    };
    VkPhysicalDeviceImageFormatInfo2 request = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2
    };
    VkExternalImageFormatProperties caps = {
        VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES
    };
    VkImageFormatProperties2 format = {
        VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2
    };
    VkExternalMemoryImageCreateInfo externalImage = {
        VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO
    };
    VkImageCreateInfo image = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    VkMemoryWin32HandlePropertiesKHR handle = {
        VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR
    };
    VkMemoryRequirements requirements;
    VkMemoryDedicatedAllocateInfo dedicated = {
        VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO
    };
    VkImportMemoryWin32HandleInfoKHR importInfo = {
        VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR
    };
    VkMemoryAllocateInfo allocation = {
        VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO
    };
    VkResult result;
    Uint32 bits;

    if(!getProperties || !getFormat || !getHandle) {
        return SDL_SetError(
            "Vulkan preview requires Vulkan 1.1 and Win32 external memory");
    }
    properties.pNext = &id;
    getProperties(r->physicalDevice, &properties);
    if(properties.properties.apiVersion < VK_API_VERSION_1_1 ||
       properties.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ||
       !id.deviceLUIDValid ||
       SDL_memcmp(id.deviceLUID, &luid, sizeof(luid)) != 0) {
        return SDL_SetError(
            "Vulkan preview requires a matching hardware adapter LUID");
    }

    external.handleType = type;
    request.pNext = &external;
    request.format = VK_FORMAT_R8G8B8A8_UNORM;
    request.type = VK_IMAGE_TYPE_2D;
    request.tiling = VK_IMAGE_TILING_OPTIMAL;
    request.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    format.pNext = &caps;
    result = getFormat(r->physicalDevice, &request, &format);
    if(result != VK_SUCCESS ||
       !(caps.externalMemoryProperties.externalMemoryFeatures &
         VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) ||
       !(caps.externalMemoryProperties.compatibleHandleTypes & type) ||
       !(format.imageFormatProperties.sampleCounts & VK_SAMPLE_COUNT_1_BIT) ||
       p->width > format.imageFormatProperties.maxExtent.width ||
       p->height > format.imageFormatProperties.maxExtent.height) {
        return SDL_SetError(
            "No compatible D3D11 RGBA8 transfer destination (VkResult %d)",
            (int)result);
    }

    result = getHandle(r->logicalDevice, type, ntHandle, &handle);
    if(result != VK_SUCCESS) {
        return SDL_SetError("vkGetMemoryWin32HandlePropertiesKHR failed (%d)",
                            (int)result);
    }
    externalImage.handleTypes = type;
    image.pNext = &externalImage;
    image.imageType = request.type;
    image.format = request.format;
    image.extent.width = p->width;
    image.extent.height = p->height;
    image.extent.depth = 1;
    image.mipLevels = 1;
    image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.tiling = request.tiling;
    image.usage = request.usage;
    image.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    result = r->vkCreateImage(r->logicalDevice, &image, NULL, &p->image);
    if(result != VK_SUCCESS) {
        return SDL_SetError("vkCreateImage for preview failed (%d)",
                            (int)result);
    }

    r->vkGetImageMemoryRequirements(r->logicalDevice, p->image, &requirements);
    bits = requirements.memoryTypeBits & handle.memoryTypeBits;
    if(!bits) {
        return SDL_SetError("No common Vulkan memory type for preview");
    }
    dedicated.image = p->image;
    importInfo.pNext = &dedicated;
    importInfo.handleType = type;
    importInfo.handle = ntHandle;
    allocation.pNext = &importInfo;
    allocation.allocationSize = requirements.size;
    while(!(bits & 1u)) {
        ++allocation.memoryTypeIndex;
        bits >>= 1;
    }
    result =
        r->vkAllocateMemory(r->logicalDevice, &allocation, NULL, &p->memory);
    if(result != VK_SUCCESS) {
        return SDL_SetError("Vulkan preview memory import failed (%d)",
                            (int)result);
    }
    result = r->vkBindImageMemory(r->logicalDevice, p->image, p->memory, 0);
    if(result != VK_SUCCESS) {
        return SDL_SetError("vkBindImageMemory for preview failed (%d)",
                            (int)result);
    }
    return true;
}

void *KRKR_CreateVulkanPreview(SDL_GPUDevice *device, void *ntHandle,
                               Uint64 luid, Uint32 width, Uint32 height) {
    static const uint64_t key = 0;
    static const uint32_t timeoutMs = 2000;
    KRKR_VulkanPreview *p;
    if(!device || !ntHandle || !width || !height ||
       SDL_strcmp(device->backend, "vulkan") != 0) {
        SDL_SetError("Invalid Vulkan preview device, NT handle or extent");
        return NULL;
    }
    if(!((VulkanRenderer *)device->driverData)->krkrPreviewEnabled) {
        SDL_SetError("Vulkan preview requires Vulkan 1.1, Win32 external "
                     "memory and keyed mutex extensions");
        return NULL;
    }
    p = SDL_calloc(1, sizeof(*p));
    if(!p) {
        return NULL;
    }
    SDL_SetAtomicInt(&p->refs, 1);
    p->renderer = (VulkanRenderer *)device->driverData;
    p->width = width;
    p->height = height;
    if(!KRKR_ImportPreview(p, ntHandle, luid)) {
        KRKR_DestroyVulkanPreview(p);
        return NULL;
    }
    p->sync.sType =
        VK_STRUCTURE_TYPE_WIN32_KEYED_MUTEX_ACQUIRE_RELEASE_INFO_KHR;
    p->sync.acquireCount = 1;
    p->sync.pAcquireSyncs = &p->memory;
    p->sync.pAcquireKeys = &key;
    p->sync.pAcquireTimeouts = &timeoutMs;
    p->sync.releaseCount = 1;
    p->sync.pReleaseSyncs = &p->memory;
    p->sync.pReleaseKeys = &key;
    return p;
}

static void KRKR_RecordPreview(KRKR_VulkanPreview *p, VulkanCommandBuffer *cmd,
                               VulkanTextureContainer *container) {
    VulkanRenderer *r = p->renderer;
    VulkanTextureSubresource *src;
    VkImageMemoryBarrier barrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    VkImageCopy copy = { 0 };

    SDL_LockRWLockForReading(r->defragLock);
    src = VULKAN_INTERNAL_FetchTextureSubresource(container, 0, 0);
    VULKAN_INTERNAL_TextureSubresourceTransitionFromDefaultUsage(
        r, cmd, VULKAN_TEXTURE_USAGE_MODE_COPY_SOURCE, src);

    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
    barrier.dstQueueFamilyIndex = r->queueFamilyIndex;
    barrier.oldLayout =
        p->initialized ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.image = p->image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    r->vkCmdPipelineBarrier(
        cmd->commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &barrier);

    copy.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.srcSubresource.layerCount = 1;
    copy.dstSubresource = copy.srcSubresource;
    copy.extent.width = p->width;
    copy.extent.height = p->height;
    copy.extent.depth = 1;
    r->vkCmdCopyImage(cmd->commandBuffer, src->parent->image,
                      VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, p->image,
                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

    barrier.srcQueueFamilyIndex = r->queueFamilyIndex;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = 0;
    r->vkCmdPipelineBarrier(cmd->commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0,
                            NULL, 1, &barrier);

    VULKAN_INTERNAL_TextureSubresourceTransitionToDefaultUsage(
        r, cmd, VULKAN_TEXTURE_USAGE_MODE_COPY_SOURCE, src);
    VULKAN_INTERNAL_TrackTexture(cmd, src->parent);
    VULKAN_INTERNAL_TrackTextureTransfer(cmd, src->parent);
    SDL_UnlockRWLock(r->defragLock);
}

bool KRKR_CopyVulkanPreview(void *preview, SDL_GPUTexture *source) {
    KRKR_VulkanPreview *p = (KRKR_VulkanPreview *)preview;
    VulkanTextureContainer *container = (VulkanTextureContainer *)source;
    const SDL_GPUTextureCreateInfo *info;
    VulkanRenderer *r;
    VulkanCommandBuffer *cmd;
    VulkanFenceHandle *fence;
    VkResult result;

    if(!p || p->failed || !container) {
        return SDL_SetError("Invalid or failed Vulkan preview");
    }
    r = p->renderer;
    info = &container->header.info;
    if(container->krkrOwner != (SDL_GPURenderer *)r ||
       info->type != SDL_GPU_TEXTURETYPE_2D ||
       info->layer_count_or_depth != 1 || info->width != p->width ||
       info->height != p->height ||
       info->sample_count != SDL_GPU_SAMPLECOUNT_1 ||
       info->format != SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM) {
        return SDL_SetError(
            "Vulkan preview requires a matching same-device RGBA8 2D texture");
    }
    cmd = (VulkanCommandBuffer *)VULKAN_AcquireCommandBuffer(
        (SDL_GPURenderer *)r);
    if(!cmd) {
        return false;
    }
    KRKR_RecordPreview(p, cmd, container);

    // Keep the command alive through fence retention. SDL's submit mutex is
    // recursive.
    SDL_LockMutex(r->submitLock);
    (void)SDL_AtomicIncRef(&p->refs);
    cmd->krkrPreview = p;
    cmd->inFlightFence = NULL;
    if(!VULKAN_Submit((SDL_GPUCommandBuffer *)cmd)) {
        if(cmd->inFlightFence) {
            VULKAN_ReleaseFence((SDL_GPURenderer *)r,
                                (SDL_GPUFence *)cmd->inFlightFence);
        }
        VULKAN_Cancel((SDL_GPUCommandBuffer *)cmd);
        SDL_UnlockMutex(r->submitLock);
        p->failed = true;
        return false;
    }
    fence = cmd->inFlightFence;
    (void)SDL_AtomicIncRef(&fence->referenceCount);
    SDL_UnlockMutex(r->submitLock);

    result = r->vkWaitForFences(r->logicalDevice, 1, &fence->fence, VK_TRUE,
                                5000000000ULL);
    VULKAN_ReleaseFence((SDL_GPURenderer *)r, (SDL_GPUFence *)fence);
    if(result != VK_SUCCESS) {
        // Only SDL's completion cleanup may retire the in-flight reference.
        p->failed = true;
        return SDL_SetError("Vulkan preview fence wait failed (%d)",
                            (int)result);
    }
    p->initialized = true;
    return true;
}
