#pragma once

#include <render/device/RenderHandle.hpp>

#include <cstddef>
#include <span>
#include <string_view>
#include <system_error>

namespace TechEngine {
    class IRenderDevice;

    struct FrameStreamBuffer {
        BufferHandle buffer;
        std::size_t capacity = 0;
        std::string_view debugName{};

        // Replaces the buffer when it holds fewer than size bytes, and what it held is lost.
        std::error_code reserve(IRenderDevice& device, std::size_t size);

        // Grows the buffer when data does not fit.
        std::error_code write(IRenderDevice& device, std::span<const std::byte> data);

        void destroy(IRenderDevice& device);
    };
}
