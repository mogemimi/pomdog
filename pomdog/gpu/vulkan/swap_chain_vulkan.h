// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/types.h"
#include "pomdog/gpu/pixel_format.h"
#include "pomdog/gpu/present_mode.h"
#include "pomdog/gpu/vulkan/prerequisites_vulkan.h"
#include "pomdog/memory/unsafe_ptr.h"
#include "pomdog/utility/errors.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <array>
#include <memory>
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu::detail::vulkan {

class SwapChainVulkan final {
private:
    ::VkDevice device_ = nullptr;
    ::VkPhysicalDevice physicalDevice_ = nullptr;
    ::VkInstance instance_ = nullptr;
    ::VkSurfaceKHR surface_ = nullptr;
    ::VkSwapchainKHR swapChain_ = nullptr;

    // Depth buffer resources
    ::VkImage depthImage_ = nullptr;
    ::VkDeviceMemory depthMemory_ = nullptr;
    ::VkImageView depthImageView_ = nullptr;
    ::VkFormat depthFormat_ = VK_FORMAT_UNDEFINED;

    std::vector<::VkImage> images_;
    std::vector<::VkImageView> imageViews_;
    std::vector<std::array<::VkFramebuffer, 2>> framebuffers_;
    ::VkSemaphore imageAvailableSemaphore_ = nullptr;
    std::vector<::VkSemaphore> renderFinishedSemaphores_;
    std::vector<bool> imageInitialized_;

    ::VkFormat surfaceFormat_ = VK_FORMAT_B8G8R8A8_UNORM;
    ::VkExtent2D extent_ = {};
    gpu::PixelFormat depthStencilFormat_ = gpu::PixelFormat::Invalid;
    u32 graphicsQueueFamilyIndex_ = 0;
    u32 currentImageIndex_ = 0;
    bool imageAcquired_ = false;
    bool depthInitialized_ = false;
    bool renderingSubmitted_ = false;
    bool outOfDate_ = false;
    std::unique_ptr<Error> fatalError_;

    PresentMode presentMode_ = PresentMode::VSync;
    ::VkPresentModeKHR vkPresentMode_ = VK_PRESENT_MODE_FIFO_KHR;

public:
    SwapChainVulkan() = default;

    ~SwapChainVulkan();

    /// Initializes the swap chain.
    [[nodiscard]] std::unique_ptr<Error>
    initialize(
        ::VkInstance instance,
        ::VkPhysicalDevice physicalDevice,
        ::VkDevice device,
        u32 graphicsQueueFamilyIndex,
        ::VkSurfaceKHR surface,
        i32 width,
        i32 height,
        gpu::PixelFormat depthStencilFormat);

    /// Shuts down the swap chain and releases all resources.
    void shutdown();

    /// Acquires the next swap chain image. Idempotent within a frame.
    ///
    /// Marks the swap chain out of date on VK_ERROR_OUT_OF_DATE_KHR. On any
    /// other failure, the swap chain becomes unusable; see getFatalError().
    [[nodiscard]] ::VkResult
    acquireNextImage();

    /// Returns whether the current image has been transitioned for presentation.
    [[nodiscard]] bool
    isCurrentImageInitialized() const noexcept;

    /// Marks the acquired image as having a recorded pass that ends in the presentation layout.
    void markCurrentImageInitialized() noexcept;

    /// Returns whether the depth-stencil image has left its initial undefined layout.
    [[nodiscard]] bool
    isDepthInitialized() const noexcept;

    /// Marks the depth-stencil image as having a recorded pass that ends in the attachment layout.
    void markDepthInitialized() noexcept;

    /// Gets or creates a compatible framebuffer for the current image and depth mode.
    [[nodiscard]] ::VkResult
    getCurrentFramebuffer(::VkRenderPass renderPass, bool useDepthStencil, ::VkFramebuffer& framebuffer) noexcept;

    /// Gets the semaphore for the first or a subsequent submission to this image.
    [[nodiscard]] ::VkSemaphore
    getRenderWaitSemaphore() const noexcept;

    /// Gets the semaphore signaled when rendering is finished.
    [[nodiscard]] ::VkSemaphore
    getRenderFinishedSemaphore() const noexcept;

    /// Gets the swap chain handle.
    [[nodiscard]] ::VkSwapchainKHR
    getSwapChain() const noexcept;

    /// Gets the current image index.
    [[nodiscard]] u32
    getCurrentImageIndex() const noexcept;

    /// Gets the swap chain extent.
    [[nodiscard]] ::VkExtent2D
    getExtent() const noexcept;

    /// Gets the surface format.
    [[nodiscard]] ::VkFormat
    getSurfaceFormat() const noexcept;

    /// Gets the depth and stencil format, if present.
    [[nodiscard]] ::VkFormat
    getDepthFormat() const noexcept;

    /// Returns whether rendering to the acquired image has been submitted.
    [[nodiscard]] bool
    isRenderingSubmitted() const noexcept;

    /// Records a successful rendering submission to the acquired image.
    /// Enables presentation and makes further submissions wait on the render-finished semaphore.
    void markRenderingSubmitted() noexcept;

    /// Returns true when the swap chain no longer matches the surface and must
    /// be recreated before the next frame is rendered.
    [[nodiscard]] bool
    isOutOfDate() const noexcept;

    /// Marks the swap chain out of date, for example after vkQueuePresentKHR()
    /// returns VK_ERROR_OUT_OF_DATE_KHR.
    void markOutOfDate() noexcept;

    /// Returns the error that made the swap chain unusable, or nullptr while
    /// it is usable.
    ///
    /// After a failed image acquisition, such as on a lost surface or device,
    /// CommandQueueVulkan drops the frames until the host stops the game loop.
    [[nodiscard]] unsafe_ptr<const Error>
    getFatalError() const noexcept;

    /// Resets the acquired state after presentation.
    void resetAcquiredState() noexcept;

    /// Recreates the swap chain (e.g., on window resize).
    ///
    /// While the surface has a zero extent, such as while the window is
    /// minimized, keeps the current swap chain and leaves it out of date.
    /// A failure may leave the swap chain partially destroyed, so the caller
    /// must stop rendering with it.
    [[nodiscard]] std::unique_ptr<Error>
    recreate(i32 width, i32 height);

    /// Returns the effective display-sync (V-Sync) mode, derived from the
    /// swap chain's current present mode.
    [[nodiscard]] PresentMode
    getPresentMode() const noexcept;

    /// Sets the display-sync (V-Sync) mode by recreating the swap chain with a
    /// matching present mode. Falls back to FIFO (`VSync`) when the requested
    /// mode is unsupported.
    [[nodiscard]] std::unique_ptr<Error>
    setPresentMode(PresentMode mode);

private:
    [[nodiscard]] std::unique_ptr<Error>
    createSwapChain(i32 width, i32 height);

    [[nodiscard]] std::unique_ptr<Error>
    createImageViews();

    [[nodiscard]] std::unique_ptr<Error>
    createDepthResources();

    void destroyDepthResources();

    [[nodiscard]] std::unique_ptr<Error>
    createSyncObjects();

    void destroySyncObjects();

    void destroySwapChainResources();
};

} // namespace pomdog::gpu::detail::vulkan
