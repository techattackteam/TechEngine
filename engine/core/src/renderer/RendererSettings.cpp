#include <TechEngine/base/diagnostics/Profile.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/serialization/Reader.hpp>
#include <TechEngine/core/serialization/Writer.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <system_error>
#include <vector>

namespace TechEngine {
    void RendererSettings::write(std::vector<std::byte>& out) const {
        TE_PROFILER_FUNCTION();
        Writer writer(out);
        writer.writeHeader(RENDERER_SETTINGS_KIND);
        writer.write(id.value());
        writer.write(forwardVertexShader);
        writer.write(forwardFragmentShader);
    }

    std::error_code RendererSettings::read(const std::span<const std::byte> bytes) {
        TE_PROFILER_FUNCTION();
        Reader reader(bytes);

        BlobHeader header;
        reader.readHeader(RENDERER_SETTINGS_KIND, header);

        if (!reader.ok()) {
            return reader.error();
        }

        std::uint64_t readId = 0;
        AssetRef<Shader> readVertexShader;
        AssetRef<Shader> readFragmentShader;
        reader.read(readId);
        reader.read(readVertexShader);
        reader.read(readFragmentShader);

        if (!reader.ok()) {
            return reader.error();
        }

        if (readId == 0 || reader.remaining() != 0) {
            return ReadError::Malformed;
        }

        id = ResourceId(readId);
        forwardVertexShader = readVertexShader;
        forwardFragmentShader = readFragmentShader;
        return {};
    }

    std::error_code RendererSettings::loadPayload(const std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies) {
        RendererSettings* settings = static_cast<RendererSettings*>(payload);
        dependencies.clear();
        const std::error_code error = settings->read(bytes);
        if (error) {
            return error;
        }

        if (settings->forwardVertexShader.id != ResourceId{}) {
            dependencies.push_back(settings->forwardVertexShader.id);
        }
        if (settings->forwardFragmentShader.id != ResourceId{}) {
            dependencies.push_back(settings->forwardFragmentShader.id);
        }
        return {};
    }
}
