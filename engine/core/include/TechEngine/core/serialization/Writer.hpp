#pragma once

#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>
#include <TechEngine/core/serialization/ReferenceVisitor.hpp>
#include <TechEngine/core/serialization/Visit.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace TechEngine {
    class Writer {
    private:
        std::vector<std::byte>& m_buffer;

    public:
        explicit Writer(std::vector<std::byte>& buffer);

        Writer(const Writer&) = delete;

        Writer& operator=(const Writer&) = delete;

        void writeHeader(const BlobKind& kind, std::uint16_t flags = 0);

        void write(bool value);

        void write(std::int8_t value);

        void write(std::uint8_t value);

        void write(std::int16_t value);

        void write(std::uint16_t value);

        void write(std::int32_t value);

        void write(std::uint32_t value);

        void write(std::int64_t value);

        void write(std::uint64_t value);

        void write(float value);

        void write(double value);

        void write(const Vec3& value);

        void write(std::string_view value);

        void write(const char* value);

        void write(StringId value);

        // Writes only the index. A live Entity must first be rewritten to Entity{row, 0} by the
        // scene writer's reference walk, or its slot index lands on disk as if it were a row.
        void write(Entity value);

        template<typename T>
        void write(const AssetRef<T>& value) {
            write(value.id.value());
        }

        void writeBytes(std::span<const std::byte> bytes);

        template<typename T>
        void writeSpan(std::span<const T> values) {
            static_assert(std::is_trivially_copyable_v<T>, "writeSpan is the bulk path; a non-trivially-copyable type must go through visit instead.");

            if (!TE_ENSURE(values.size() <= BLOB_MAX_COUNT, "Bulk span of {0} elements exceeds the u32 count prefix; writing an empty span", values.size())) {
                write(static_cast<std::uint32_t>(0));
                return;
            }

            write(static_cast<std::uint32_t>(values.size()));
            writeBytes(std::as_bytes(values));
        }

        template<typename T>
        void field(T& value) {
            if constexpr (requires(Writer& archive) { archive.write(value); }) {
                write(value);
            } else {
                static_assert(Visitable<T, Writer>, "No write overload and no visit(archive, value) for this type; give it a visit function in its own namespace.");
                visit(*this, value);
            }
        }

        template<typename T>
        void field(std::vector<T>& values) {
            if constexpr (Visitable<T, Writer>) {
                if (!TE_ENSURE(values.size() <= BLOB_MAX_COUNT, "Bulk vector of {0} elements exceeds the u32 count prefix; writing an empty vector", values.size())) {
                    write(static_cast<std::uint32_t>(0));
                    return;
                }
                write(static_cast<std::uint32_t>(values.size()));
                for (T& value: values) {
                    field(value);
                }
            } else {
                static_assert(!ReferenceField<T>, "A vector of Entity or AssetRef would bulk-copy live handles past the reference walk; hold a vector of a visited type instead.");
                writeSpan(std::span<const T>{values});
            }
        }

        template<typename T>
        void field(std::string_view, T& value, const FieldLabels& = {}) {
            field(value);
        }

    private:
        void appendRaw(const void* data, std::size_t byteCount);
    };
}
