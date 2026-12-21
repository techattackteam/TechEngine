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
        writer.write(forwardShader);
        writer.write(shapeShader);
        writer.write(gridShader);
        writer.write(finalShader);
        writer.write(dfgShader);
        writer.write(skyShader);
        writer.write(skyCubeShader);
        writer.write(skyPrefilterShader);
        writer.write(skyShShader);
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
        AssetRef<Shader> readForwardShader;
        AssetRef<Shader> readShapeShader;
        AssetRef<Shader> readGridShader;
        AssetRef<Shader> readFinalShader;
        AssetRef<Shader> readDfgShader;
        AssetRef<Shader> readSkyShader;
        AssetRef<Shader> readSkyCubeShader;
        AssetRef<Shader> readSkyPrefilterShader;
        AssetRef<Shader> readSkyShShader;
        std::uint8_t readTonemap = 0;
        std::uint8_t readAntiAliasing = 0;
        reader.read(readId);
        reader.read(readForwardShader);
        reader.read(readShapeShader);
        reader.read(readGridShader);
        reader.read(readFinalShader);
        reader.read(readDfgShader);
        reader.read(readSkyShader);
        reader.read(readSkyCubeShader);
        reader.read(readSkyPrefilterShader);
        reader.read(readSkyShShader);
        reader.read(readTonemap);
        reader.read(readAntiAliasing);

        if (!reader.ok()) {
            return reader.error();
        }

        if (readId == 0 || reader.remaining() != 0 || readTonemap >= TONEMAP_COUNT || readAntiAliasing >= ANTI_ALIASING_COUNT) {
            return ReadError::Malformed;
        }

        id = ResourceId(readId);
        forwardShader = readForwardShader;
        shapeShader = readShapeShader;
        gridShader = readGridShader;
        finalShader = readFinalShader;
        dfgShader = readDfgShader;
        skyShader = readSkyShader;
        skyCubeShader = readSkyCubeShader;
        skyPrefilterShader = readSkyPrefilterShader;
        skyShShader = readSkyShShader;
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

        if (settings->forwardShader.id != ResourceId{}) {
            dependencies.push_back(settings->forwardShader.id);
        }
        if (settings->shapeShader.id != ResourceId{}) {
            dependencies.push_back(settings->shapeShader.id);
        }
        if (settings->gridShader.id != ResourceId{}) {
            dependencies.push_back(settings->gridShader.id);
        }
        if (settings->finalShader.id != ResourceId{}) {
            dependencies.push_back(settings->finalShader.id);
        }
        if (settings->dfgShader.id != ResourceId{}) {
            dependencies.push_back(settings->dfgShader.id);
        }
        if (settings->skyShader.id != ResourceId{}) {
            dependencies.push_back(settings->skyShader.id);
        }
        if (settings->skyCubeShader.id != ResourceId{}) {
            dependencies.push_back(settings->skyCubeShader.id);
        }
        if (settings->skyPrefilterShader.id != ResourceId{}) {
            dependencies.push_back(settings->skyPrefilterShader.id);
        }
        if (settings->skyShShader.id != ResourceId{}) {
            dependencies.push_back(settings->skyShShader.id);
        }
        return {};
    }
}
