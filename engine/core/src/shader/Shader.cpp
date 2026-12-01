#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/base/diagnostics/Profile.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/serialization/Reader.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/core/shader/Shader.hpp>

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
        const bool countFits = TE_ENSURE(includePaths.size() <= BLOB_MAX_COUNT, "Shader of {0} includes exceeds the u32 count prefix; writing no includes", includePaths.size());
        writer.write(countFits ? static_cast<std::uint32_t>(includePaths.size()) : static_cast<std::uint32_t>(0));
        if (countFits) {
            for (const std::string& path: includePaths) {
                writer.write(path);
            }
        }
        writer.write(source);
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

        std::vector<std::string> readIncludePaths;
        std::string readSource;
        std::uint32_t includeCount = 0;
        reader.read(includeCount);

        if (!reader.ok()) {
            return reader.error();
        }

        if (reader.remaining() / sizeof(std::uint32_t) < includeCount) {
            return ReadError::Truncated;
        }

        readIncludePaths.resize(includeCount);
        for (std::uint32_t i = 0; i < includeCount; i++) {
            reader.read(readIncludePaths[i]);
        }
        if (!reader.ok()) {
            return reader.error();
        }

        reader.read(readSource);
        if (!reader.ok()) {
            return reader.error();
        }
        if (reader.remaining() != 0) {
            return ReadError::Malformed;
        }

        id = readId;
        importBlock = std::move(readImportBlock);
        includePaths = std::move(readIncludePaths);
        source = std::move(readSource);
        return {};
    }

    std::error_code Shader::loadPayload(const std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies) {
        Shader* shader = static_cast<Shader*>(payload);
        dependencies.clear();
        return shader->read(bytes);
    }
}
