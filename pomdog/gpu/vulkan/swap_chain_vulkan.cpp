// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/vulkan/swap_chain_vulkan.h"
#include "pomdog/gpu/vulkan/render_pass_vulkan.h"
#include "pomdog/gpu/vulkan/vulkan_format_helper.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/errors.h"
#include "pomdog/utility/string_format.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <algorithm>
#include <array>
#include <limits>
#include <optional>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu::detail::vulkan {
namespace {

[[nodiscard]] std::optional<u32>
findMemoryType(VkPhysicalDevice physicalDevice, u32 typeFilter, VkMemoryPropertyFlags propertyFlags) noexcept
{
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &props);
    for (u32 i = 0; i < props.memoryTypeCount; i++) {
        if ((typeFilter & (1 << i)) &&
            ((props.memoryTypes[i].propertyFlags & propertyFlags) == propertyFlags)) {
            return i;
        }
    }
    return std::nullopt;
}

[[nodiscard]] VkPresentModeKHR
choosePresentMode(PresentMode mode, const std::vector<VkPresentModeKHR>& available) noexcept
{
    const auto has = [&](VkPresentModeKHR m) {
        return std::find(available.begin(), available.end(), m) != available.end();
    };
    switch (mode) {
    case PresentMode::Immediate:
        // NOTE: IMMEDIATE allows tearing for the lowest latency / uncapped
        // frame rate. Do not fall back to MAILBOX here (that is the explicit
        // PresentMode::Mailbox); fall back to FIFO when IMMEDIATE is unavailable.
        if (has(VK_PRESENT_MODE_IMMEDIATE_KHR)) {
            return VK_PRESENT_MODE_IMMEDIATE_KHR;
        }
        break;
    case PresentMode::Adaptive:
        if (has(VK_PRESENT_MODE_FIFO_RELAXED_KHR)) {
            return VK_PRESENT_MODE_FIFO_RELAXED_KHR;
        }
        break;
    case PresentMode::Mailbox:
        // NOTE: MAILBOX is vblank-synced (no tearing) but replaces the queued
        // frame with the latest; keeps the GPU busy. Falls back to FIFO.
        if (has(VK_PRESENT_MODE_MAILBOX_KHR)) {
            return VK_PRESENT_MODE_MAILBOX_KHR;
        }
        break;
    case PresentMode::VSync:
        break;
    }
    // NOTE: FIFO is the only present mode guaranteed to be supported.
    return VK_PRESENT_MODE_FIFO_KHR;
}

[[nodiscard]] PresentMode
toPresentMode(VkPresentModeKHR presentMode) noexcept
{
    switch (presentMode) {
    case VK_PRESENT_MODE_IMMEDIATE_KHR:
        return PresentMode::Immediate;
    case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
        return PresentMode::Adaptive;
    case VK_PRESENT_MODE_MAILBOX_KHR:
        return PresentMode::Mailbox;
    default:
        // NOTE: FIFO and other tear-free modes map to `VSync`.
        return PresentMode::VSync;
    }
}

} // namespace

SwapChainVulkan::~SwapChainVulkan()
{
    shutdown();
}

std::unique_ptr<Error>
SwapChainVulkan::initialize(
    ::VkInstance instance,
    ::VkPhysicalDevice physicalDevice,
    ::VkDevice device,
    u32 graphicsQueueFamilyIndex,
    ::VkSurfaceKHR surface,
    i32 width,
    i32 height,
    gpu::PixelFormat depthStencilFormat)
{
    POMDOG_ASSERT(instance != nullptr);
    POMDOG_ASSERT(physicalDevice != nullptr);
    POMDOG_ASSERT(device != nullptr);
    POMDOG_ASSERT(surface != nullptr);

    instance_ = instance;
    physicalDevice_ = physicalDevice;
    device_ = device;
    graphicsQueueFamilyIndex_ = graphicsQueueFamilyIndex;
    surface_ = surface;
    depthStencilFormat_ = depthStencilFormat;

    // NOTE: Resolve the depth format via physical device query
    if (depthStencilFormat_ != gpu::PixelFormat::Invalid) {
        depthFormat_ = chooseDepthStencilFormat(physicalDevice_, depthStencilFormat_);
    }

    // NOTE: Verify that the graphics queue supports presentation
    VkBool32 presentSupport = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(
        physicalDevice_, graphicsQueueFamilyIndex_, surface_, &presentSupport);
    if (presentSupport != VK_TRUE) {
        return errors::make("graphics queue does not support presentation to this surface");
    }

    // NOTE: Create swap chain (determines surface format and extent)
    if (auto err = createSwapChain(width, height); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create swap chain");
    }

    // NOTE: Create depth buffer if requested
    if (depthFormat_ != VK_FORMAT_UNDEFINED) {
        if (auto err = createDepthResources(); err != nullptr) {
            return errors::wrap(std::move(err), "failed to create depth resources");
        }
    }

    // NOTE: Create image views for swap chain images
    if (auto err = createImageViews(); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create image views");
    }

    if (auto err = createSyncObjects(); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create sync objects");
    }

    return nullptr;
}

void SwapChainVulkan::shutdown()
{
    if (device_ == nullptr) {
        return;
    }

    vkDeviceWaitIdle(device_);

    destroySwapChainResources();
    destroySyncObjects();
    destroyDepthResources();

    if (surface_ != nullptr && instance_ != nullptr) {
        vkDestroySurfaceKHR(instance_, surface_, nullptr);
        surface_ = nullptr;
    }

    device_ = nullptr;
}

VkResult SwapChainVulkan::acquireNextImage()
{
    if (imageAcquired_) {
        return VK_SUCCESS;
    }

    POMDOG_ASSERT(device_ != nullptr);
    POMDOG_ASSERT(swapChain_ != nullptr);
    POMDOG_ASSERT(imageAvailableSemaphore_ != nullptr);

    auto result = vkAcquireNextImageKHR(
        device_,
        swapChain_,
        std::numeric_limits<u64>::max(),
        imageAvailableSemaphore_,
        nullptr, // fence
        &currentImageIndex_);

    if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR) {
        imageAcquired_ = true;
    }
    else if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        outOfDate_ = true;
    }
    else if (fatalError_ == nullptr) {
        fatalError_ = errors::make(pomdog::format(
            "vkAcquireNextImageKHR() failed with error code: {}", static_cast<i32>(result)));
    }

    return result;
}

bool SwapChainVulkan::isCurrentImageInitialized() const noexcept
{
    POMDOG_ASSERT(imageAcquired_);
    POMDOG_ASSERT(currentImageIndex_ < imageInitialized_.size());
    return imageInitialized_[currentImageIndex_];
}

void SwapChainVulkan::markCurrentImageInitialized() noexcept
{
    POMDOG_ASSERT(imageAcquired_);
    POMDOG_ASSERT(currentImageIndex_ < imageInitialized_.size());
    imageInitialized_[currentImageIndex_] = true;
}

bool SwapChainVulkan::isDepthInitialized() const noexcept
{
    return depthInitialized_;
}

void SwapChainVulkan::markDepthInitialized() noexcept
{
    POMDOG_ASSERT(depthImageView_ != nullptr);
    depthInitialized_ = true;
}

VkResult SwapChainVulkan::getCurrentFramebuffer(VkRenderPass renderPass, bool useDepthStencil, VkFramebuffer& framebuffer) noexcept
{
    POMDOG_ASSERT(imageAcquired_);
    POMDOG_ASSERT(currentImageIndex_ < framebuffers_.size());
    POMDOG_ASSERT(!useDepthStencil || (depthImageView_ != nullptr));

    // NOTE: Load and store operations do not affect render pass compatibility.
    auto& cached = framebuffers_[currentImageIndex_][useDepthStencil ? 1 : 0];
    if (cached == nullptr) {
        const std::array<VkImageView, 2> attachments = {imageViews_[currentImageIndex_], depthImageView_};
        VkFramebuffer created = nullptr;
        const auto result = createFramebuffer(device_, renderPass, extent_, std::span{attachments}.first(useDepthStencil ? 2 : 1), created);
        if (result != VK_SUCCESS) {
            return result;
        }
        cached = created;
    }
    framebuffer = cached;
    return VK_SUCCESS;
}

VkSemaphore SwapChainVulkan::getRenderWaitSemaphore() const noexcept
{
    POMDOG_ASSERT(imageAcquired_);
    if (renderingSubmitted_) {
        return getRenderFinishedSemaphore();
    }
    return imageAvailableSemaphore_;
}

VkSemaphore SwapChainVulkan::getRenderFinishedSemaphore() const noexcept
{
    POMDOG_ASSERT(imageAcquired_);
    POMDOG_ASSERT(currentImageIndex_ < renderFinishedSemaphores_.size());
    // NOTE: Reacquiring this image orders reuse after its previous presentation wait.
    return renderFinishedSemaphores_[currentImageIndex_];
}

VkSwapchainKHR SwapChainVulkan::getSwapChain() const noexcept
{
    return swapChain_;
}

u32 SwapChainVulkan::getCurrentImageIndex() const noexcept
{
    return currentImageIndex_;
}

VkExtent2D SwapChainVulkan::getExtent() const noexcept
{
    return extent_;
}

VkFormat SwapChainVulkan::getSurfaceFormat() const noexcept
{
    return surfaceFormat_;
}

VkFormat SwapChainVulkan::getDepthFormat() const noexcept
{
    return depthFormat_;
}

bool SwapChainVulkan::isRenderingSubmitted() const noexcept
{
    return renderingSubmitted_;
}

void SwapChainVulkan::markRenderingSubmitted() noexcept
{
    POMDOG_ASSERT(imageAcquired_);
    renderingSubmitted_ = true;
}

bool SwapChainVulkan::isOutOfDate() const noexcept
{
    return outOfDate_;
}

void SwapChainVulkan::markOutOfDate() noexcept
{
    outOfDate_ = true;
}

unsafe_ptr<const Error>
SwapChainVulkan::getFatalError() const noexcept
{
    return fatalError_.get();
}

void SwapChainVulkan::resetAcquiredState() noexcept
{
    imageAcquired_ = false;
    renderingSubmitted_ = false;
}

std::unique_ptr<Error>
SwapChainVulkan::recreate(i32 width, i32 height)
{
    POMDOG_ASSERT(device_ != nullptr);
    POMDOG_ASSERT(physicalDevice_ != nullptr);
    POMDOG_ASSERT(surface_ != nullptr);

    // NOTE: The surface reports a zero extent while the window is minimized,
    // and a swap chain cannot have a zero extent. Keep the current swap chain
    // and stay out of date until the surface has a drawable size again.
    VkSurfaceCapabilitiesKHR capabilities;
    if (auto result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice_, surface_, &capabilities); result != VK_SUCCESS) {
        return errors::make(pomdog::format(
            "vkGetPhysicalDeviceSurfaceCapabilitiesKHR() failed with error code: {}", static_cast<i32>(result)));
    }
    if ((capabilities.currentExtent.width == 0) || (capabilities.currentExtent.height == 0)) {
        outOfDate_ = true;
        return nullptr;
    }

    vkDeviceWaitIdle(device_);

    destroySwapChainResources();

    if (auto err = createSwapChain(width, height); err != nullptr) {
        return errors::wrap(std::move(err), "failed to recreate swap chain");
    }

    // NOTE: Recreate depth buffer for new extent
    destroyDepthResources();
    if (depthFormat_ != VK_FORMAT_UNDEFINED) {
        if (auto err = createDepthResources(); err != nullptr) {
            return errors::wrap(std::move(err), "failed to recreate depth resources");
        }
    }

    if (auto err = createImageViews(); err != nullptr) {
        return errors::wrap(std::move(err), "failed to recreate image views");
    }

    // NOTE: Recreate semaphores for the new image count
    destroySyncObjects();
    if (auto err = createSyncObjects(); err != nullptr) {
        return errors::wrap(std::move(err), "failed to recreate sync objects");
    }

    resetAcquiredState();
    outOfDate_ = false;
    return nullptr;
}

PresentMode
SwapChainVulkan::getPresentMode() const noexcept
{
    return toPresentMode(vkPresentMode_);
}

std::unique_ptr<Error>
SwapChainVulkan::setPresentMode(PresentMode mode)
{
    if (mode == presentMode_) {
        return nullptr;
    }
    presentMode_ = mode;
    // NOTE: The present mode is fixed at swap chain creation, so recreate the
    // swap chain to apply the new mode. createSwapChain() reads presentMode_.
    return recreate(static_cast<i32>(extent_.width), static_cast<i32>(extent_.height));
}

std::unique_ptr<Error>
SwapChainVulkan::createSwapChain(i32 width, i32 height)
{
    POMDOG_ASSERT(physicalDevice_ != nullptr);
    POMDOG_ASSERT(device_ != nullptr);
    POMDOG_ASSERT(surface_ != nullptr);

    // NOTE: Query surface capabilities
    VkSurfaceCapabilitiesKHR capabilities;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice_, surface_, &capabilities);

    // NOTE: Query supported surface formats
    u32 formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, surface_, &formatCount, nullptr);
    if (formatCount == 0) {
        return errors::make("no surface formats available");
    }
    std::vector<VkSurfaceFormatKHR> surfaceFormats(formatCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, surface_, &formatCount, surfaceFormats.data());

    // NOTE: Choose the best surface format (prefer B8G8R8A8_UNORM + sRGB)
    VkSurfaceFormatKHR chosenFormat = surfaceFormats[0];
    for (const auto& format : surfaceFormats) {
        if (format.format == VK_FORMAT_B8G8R8A8_UNORM &&
            format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosenFormat = format;
            break;
        }
    }
    surfaceFormat_ = chosenFormat.format;

    // NOTE: Query supported present modes
    u32 presentModeCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice_, surface_, &presentModeCount, nullptr);
    std::vector<VkPresentModeKHR> presentModes(presentModeCount);
    if (presentModeCount > 0) {
        vkGetPhysicalDeviceSurfacePresentModesKHR(
            physicalDevice_, surface_, &presentModeCount, presentModes.data());
    }

    // NOTE: Choose the present mode from the requested display-sync mode,
    // falling back to FIFO (the only guaranteed mode) when unavailable.
    const VkPresentModeKHR chosenPresentMode = choosePresentMode(presentMode_, presentModes);
    vkPresentMode_ = chosenPresentMode;

    // NOTE: Choose swap extent
    if (capabilities.currentExtent.width != std::numeric_limits<u32>::max()) {
        extent_ = capabilities.currentExtent;
    }
    else {
        extent_.width = std::clamp(
            static_cast<u32>(width),
            capabilities.minImageExtent.width,
            capabilities.maxImageExtent.width);
        extent_.height = std::clamp(
            static_cast<u32>(height),
            capabilities.minImageExtent.height,
            capabilities.maxImageExtent.height);
    }

    // NOTE: Choose image count (one more than minimum for triple buffering)
    u32 imageCount = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount > 0 && imageCount > capabilities.maxImageCount) {
        imageCount = capabilities.maxImageCount;
    }

    // NOTE: Create the swap chain
    VkSwapchainCreateInfoKHR createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    createInfo.surface = surface_;
    createInfo.minImageCount = imageCount;
    createInfo.imageFormat = surfaceFormat_;
    createInfo.imageColorSpace = chosenFormat.colorSpace;
    createInfo.imageExtent = extent_;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    createInfo.queueFamilyIndexCount = 0;
    createInfo.pQueueFamilyIndices = nullptr;
    createInfo.preTransform = capabilities.currentTransform;
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    createInfo.presentMode = chosenPresentMode;
    createInfo.clipped = VK_TRUE;
    createInfo.oldSwapchain = nullptr;

    auto result = vkCreateSwapchainKHR(device_, &createInfo, nullptr, &swapChain_);
    if (result != VK_SUCCESS) {
        return errors::make("failed to create Vulkan swap chain");
    }

    // NOTE: Get the swap chain images
    vkGetSwapchainImagesKHR(device_, swapChain_, &imageCount, nullptr);
    images_.resize(imageCount);
    vkGetSwapchainImagesKHR(device_, swapChain_, &imageCount, images_.data());

    // NOTE: Track per-image initialization state for layout transitions
    imageInitialized_.assign(imageCount, false);

    return nullptr;
}

std::unique_ptr<Error>
SwapChainVulkan::createImageViews()
{
    POMDOG_ASSERT(device_ != nullptr);

    imageViews_.resize(images_.size());
    framebuffers_.resize(images_.size());

    for (std::size_t i = 0; i < images_.size(); i++) {
        VkImageViewCreateInfo createInfo = {};
        createInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        createInfo.image = images_[i];
        createInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        createInfo.format = surfaceFormat_;
        createInfo.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
        createInfo.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
        createInfo.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
        createInfo.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
        createInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        createInfo.subresourceRange.baseMipLevel = 0;
        createInfo.subresourceRange.levelCount = 1;
        createInfo.subresourceRange.baseArrayLayer = 0;
        createInfo.subresourceRange.layerCount = 1;

        if (vkCreateImageView(device_, &createInfo, nullptr, &imageViews_[i]) != VK_SUCCESS) {
            return errors::make("failed to create swap chain image view");
        }
    }

    return nullptr;
}

void SwapChainVulkan::destroySwapChainResources()
{
    if (device_ == nullptr) {
        return;
    }

    for (const auto& variants : framebuffers_) {
        for (const auto framebuffer : variants) {
            if (framebuffer != nullptr) {
                vkDestroyFramebuffer(device_, framebuffer, nullptr);
            }
        }
    }
    framebuffers_.clear();

    for (auto& iv : imageViews_) {
        if (iv != nullptr) {
            vkDestroyImageView(device_, iv, nullptr);
        }
    }
    imageViews_.clear();

    images_.clear();

    if (swapChain_ != nullptr) {
        vkDestroySwapchainKHR(device_, swapChain_, nullptr);
        swapChain_ = nullptr;
    }
}

std::unique_ptr<Error>
SwapChainVulkan::createDepthResources()
{
    POMDOG_ASSERT(device_ != nullptr);
    POMDOG_ASSERT(physicalDevice_ != nullptr);
    POMDOG_ASSERT(depthFormat_ != VK_FORMAT_UNDEFINED);

    // NOTE: A new image starts in the undefined layout, so its first pass cannot load it.
    depthInitialized_ = false;

    // Create depth image
    VkImageCreateInfo imageInfo = {};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = depthFormat_;
    imageInfo.extent.width = extent_.width;
    imageInfo.extent.height = extent_.height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (vkCreateImage(device_, &imageInfo, nullptr, &depthImage_) != VK_SUCCESS) {
        return errors::make("failed to create swap chain depth image");
    }

    // NOTE: Allocate device-local memory
    VkMemoryRequirements memReqs;
    vkGetImageMemoryRequirements(device_, depthImage_, &memReqs);

    const auto memTypeIndex = findMemoryType(
        physicalDevice_, memReqs.memoryTypeBits,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (!memTypeIndex) {
        return errors::make("failed to find suitable memory type for depth image");
    }

    VkMemoryAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReqs.size;
    allocInfo.memoryTypeIndex = *memTypeIndex;

    if (vkAllocateMemory(device_, &allocInfo, nullptr, &depthMemory_) != VK_SUCCESS) {
        return errors::make("failed to allocate depth image memory");
    }

    if (vkBindImageMemory(device_, depthImage_, depthMemory_, 0) != VK_SUCCESS) {
        return errors::make("failed to bind depth image memory");
    }

    // NOTE: Determine aspect mask
    VkImageAspectFlags aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    if (depthFormat_ == VK_FORMAT_D24_UNORM_S8_UINT ||
        depthFormat_ == VK_FORMAT_D32_SFLOAT_S8_UINT) {
        aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
    }

    // NOTE: Create depth image view
    VkImageViewCreateInfo viewInfo = {};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = depthImage_;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = depthFormat_;
    viewInfo.subresourceRange.aspectMask = aspectMask;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    if (vkCreateImageView(device_, &viewInfo, nullptr, &depthImageView_) != VK_SUCCESS) {
        return errors::make("failed to create depth image view");
    }

    return nullptr;
}

void SwapChainVulkan::destroyDepthResources()
{
    if (device_ == nullptr) {
        return;
    }
    if (depthImageView_ != nullptr) {
        vkDestroyImageView(device_, depthImageView_, nullptr);
        depthImageView_ = nullptr;
    }
    if (depthImage_ != nullptr) {
        vkDestroyImage(device_, depthImage_, nullptr);
        depthImage_ = nullptr;
    }
    if (depthMemory_ != nullptr) {
        vkFreeMemory(device_, depthMemory_, nullptr);
        depthMemory_ = nullptr;
    }
}

std::unique_ptr<Error>
SwapChainVulkan::createSyncObjects()
{
    POMDOG_ASSERT(device_ != nullptr);
    POMDOG_ASSERT(!images_.empty());

    VkSemaphoreCreateInfo semaphoreInfo = {};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    // NOTE: The graphics queue waits for each submission, so one acquire semaphore is enough.
    if (vkCreateSemaphore(device_, &semaphoreInfo, nullptr, &imageAvailableSemaphore_) != VK_SUCCESS) {
        return errors::make("failed to create imageAvailable semaphore");
    }

    renderFinishedSemaphores_.resize(images_.size());
    for (auto& semaphore : renderFinishedSemaphores_) {
        if (vkCreateSemaphore(device_, &semaphoreInfo, nullptr, &semaphore) != VK_SUCCESS) {
            return errors::make("failed to create renderFinished semaphore");
        }
    }

    return nullptr;
}

void SwapChainVulkan::destroySyncObjects()
{
    if (device_ == nullptr) {
        return;
    }

    for (auto& sem : renderFinishedSemaphores_) {
        if (sem != nullptr) {
            vkDestroySemaphore(device_, sem, nullptr);
        }
    }
    renderFinishedSemaphores_.clear();

    if (imageAvailableSemaphore_ != nullptr) {
        vkDestroySemaphore(device_, imageAvailableSemaphore_, nullptr);
        imageAvailableSemaphore_ = nullptr;
    }
}

} // namespace pomdog::gpu::detail::vulkan
