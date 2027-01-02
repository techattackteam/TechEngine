#include <TechEngine/base/diagnostics/Profile.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/serialization/Reader.hpp>
#include <TechEngine/core/serialization/Writer.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <system_error>
#include <vector>

namespace TechEngine {
    // The file's order. A new shader goes at the end, so a file with fewer still reads.
    static constexpr std::array<AssetRef<Shader> RendererSettings::*, 11> SHADER_FIELDS{
        &RendererSettings::forwardShader,
        &RendererSettings::shapeShader,
        &RendererSettings::gridShader,
        &RendererSettings::finalShader,
        &RendererSettings::dfgShader,
        &RendererSettings::skyShader,
        &RendererSettings::skyCubeShader,
        &RendererSettings::skyPrefilterShader,
        &RendererSettings::skyShShader,
        &RendererSettings::lightTilesShader,
        &RendererSettings::instanceWorldsShader,
    };

    void RendererSettings::write(std::vector<std::byte>& out) const {
        TE_PROFILER_FUNCTION();
        Writer writer(out);
        writer.writeHeader(RENDERER_SETTINGS_KIND);
        writer.write(id.value());
        writer.write(static_cast<std::uint32_t>(SHADER_FIELDS.size()));
        for (const auto field: SHADER_FIELDS) {
            writer.write(this->*field);
        }
        writer.write(static_cast<std::uint8_t>(tonemap));
        writer.write(static_cast<std::uint8_t>(antiAliasing));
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
        std::uint32_t shaderCount = 0;
        std::array<AssetRef<Shader>, SHADER_FIELDS.size()> readShaders{};
        std::uint8_t readTonemap = 0;
        std::uint8_t readAntiAliasing = 0;
        reader.read(readId);
        reader.read(shaderCount);
        if (shaderCount > SHADER_FIELDS.size()) {
            return ReadError::Malformed;
        }
        for (std::uint32_t i = 0; i < shaderCount; i++) {
            reader.read(readShaders[i]);
        }
        reader.read(readTonemap);
        reader.read(readAntiAliasing);

        if (!reader.ok()) {
            return reader.error();
        }

        if (readId == 0 || reader.remaining() != 0 || readTonemap >= TONEMAP_COUNT || readAntiAliasing >= ANTI_ALIASING_COUNT) {
            return ReadError::Malformed;
        }

        id = ResourceId(readId);
        for (std::size_t i = 0; i < SHADER_FIELDS.size(); i++) {
            this->*SHADER_FIELDS[i] = readShaders[i];
        }
        tonemap = static_cast<Tonemap>(readTonemap);
        antiAliasing = static_cast<AntiAliasing>(readAntiAliasing);
        return {};
    }

    std::error_code RendererSettings::loadPayload(const std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies) {
        RendererSettings* settings = static_cast<RendererSettings*>(payload);
        dependencies.clear();
        const std::error_code error = settings->read(bytes);
        if (error) {
            return error;
        }
        settings->collectDependencies(dependencies);
        return {};
    }

    void RendererSettings::collectDependencies(std::vector<ResourceId>& out) const {
        out.clear();
        for (const auto field: SHADER_FIELDS) {
            const ResourceId shader = (this->*field).id;
            if (shader.valid()) {
                out.push_back(shader);
            }
        }
    }
}
