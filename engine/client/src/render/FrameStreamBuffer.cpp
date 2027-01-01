#include <render/FrameStreamBuffer.hpp>
#include <render/device/IRenderDevice.hpp>
#include <render/device/buffer/Buffer.hpp>

#include <algorithm>
#include <cstddef>
#include <span>
#include <system_error>

namespace TechEngine {
    std::error_code FrameStreamBuffer::reserve(IRenderDevice& device, const std::size_t size) {
        if (size > capacity) {
            BufferDescription description;
            description.size = std::max(size, capacity * 2);
            description.usage = BufferUsage::Dynamic;
            description.debugName = debugName;
            BufferHandle grown;
            const std::error_code createError = device.createBuffer(description, grown);
            if (createError) {
                return createError;
            }
            // GL keeps a deleted buffer alive until the frames that bound it have finished.
            if (buffer.valid()) {
                device.destroyBuffer(buffer);
            }
            buffer = grown;
            capacity = description.size;
        }
        return {};
    }

    std::error_code FrameStreamBuffer::write(IRenderDevice& device, const std::span<const std::byte> data) {
        const std::error_code reserveError = reserve(device, data.size());
        if (reserveError) {
            return reserveError;
        }
        device.updateBuffer(buffer, 0, data);
        return {};
    }

    void FrameStreamBuffer::destroy(IRenderDevice& device) {
        if (buffer.valid()) {
            device.destroyBuffer(buffer);
            buffer = {};
        }
        capacity = 0;
    }
}
