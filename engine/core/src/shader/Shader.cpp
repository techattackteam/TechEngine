#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/base/diagnostics/Profile.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/serialization/Reader.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/core/shader/Shader.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace TechEngine {
    void Shader::write(std::vector<std::byte>& out) const {
        TE_PROFILER_FUNCTION();
        Writer writer{out};
        importBlock.writeAssetPrologue(writer, SHADER_KIND, id);
        const bool stageCountFits = TE_ENSURE(stages.size() <= SHADER_STAGE_COUNT, "Shader has {0} stages, more than there are; writing none", stages.size());
        writer.write(stageCountFits ? static_cast<std::uint32_t>(stages.size()) : static_cast<std::uint32_t>(0));
        if (!stageCountFits) {
            return;
        }
        for (const ShaderStageSource& stage: stages) {
            writer.write(static_cast<std::uint8_t>(stage.stage));
            writer.write(stage.sourcePath);
            const bool includeCountFits = TE_ENSURE(stage.includePaths.size() <= BLOB_MAX_COUNT, "Shader stage of {0} includes exceeds the u32 count prefix; writing no includes", stage.includePaths.size());
            writer.write(includeCountFits ? static_cast<std::uint32_t>(stage.includePaths.size()) : static_cast<std::uint32_t>(0));
            if (includeCountFits) {
                for (const std::string& path: stage.includePaths) {
                    writer.write(path);
                }
            }
            writer.write(stage.source);
        }
    }

    std::error_code Shader::read(const std::span<const std::byte> bytes) {
        TE_PROFILER_FUNCTION();
        Reader reader{bytes};
        ResourceId readId;
        ImportBlock readImportBlock;
        const std::error_code prologueError = readImportBlock.readAssetPrologue(reader, SHADER_KIND, readId);
        if (prologueError) {
            return prologueError;
        }

        std::uint32_t stageCount = 0;
        reader.read(stageCount);
        if (!reader.ok()) {
            return reader.error();
        }
        if (stageCount == 0 || stageCount > SHADER_STAGE_COUNT) {
            return ReadError::Malformed;
        }

        std::vector<ShaderStageSource> readStages(stageCount);
        for (std::uint32_t i = 0; i < stageCount; i++) {
            ShaderStageSource& stage = readStages[i];
            std::uint8_t stageValue = 0;
            reader.read(stageValue);
            reader.read(stage.sourcePath);
            std::uint32_t includeCount = 0;
            reader.read(includeCount);
            if (!reader.ok()) {
                return reader.error();
            }

            if (stageValue >= SHADER_STAGE_COUNT || (i > 0 && stageValue <= static_cast<std::uint8_t>(readStages[i - 1].stage)) || (stageValue == static_cast<std::uint8_t>(ShaderStage::Compute) && stageCount > 1)) {
                return ReadError::Malformed;
            }

            if (reader.remaining() / sizeof(std::uint32_t) < includeCount) {
                return ReadError::Truncated;
            }

            stage.stage = static_cast<ShaderStage>(stageValue);

            stage.includePaths.resize(includeCount);
            for (std::uint32_t include = 0; include < includeCount; include++) {
                reader.read(stage.includePaths[include]);
            }

            reader.read(stage.source);
            if (!reader.ok()) {
                return reader.error();
            }
        }
        if (reader.remaining() != 0) {
            return ReadError::Malformed;
        }

        id = readId;
        importBlock = std::move(readImportBlock);
        stages = std::move(readStages);
        return {};
    }

    const ShaderStageSource* Shader::findStage(const ShaderStage stage) const {
        const auto it = std::ranges::find(stages, stage, &ShaderStageSource::stage);
        return it == stages.end() ? nullptr : &*it;
    }

    std::error_code Shader::loadPayload(const std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies) {
        Shader* shader = static_cast<Shader*>(payload);
        dependencies.clear();
        return shader->read(bytes);
    }
}
