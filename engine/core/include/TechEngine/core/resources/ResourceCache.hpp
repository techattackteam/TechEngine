#pragma once

#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceTypeTag.hpp>
#include <TechEngine/core/resources/ResourceUploadRecord.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TechEngine {
    class AssetSource;
    class ResourceSlots;
    struct ResourceEntry;

    enum class ResourceState : std::uint8_t { Pending, Ready, Failed, AbsentForRole, Missing };

    // A loader appends the ids its payload references to dependencies instead of loading them:
    // the cache requests them as the next round of the loading phase.
    using ResourceLoadFn = std::error_code (*)(std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies);

    using ResourcePayloadDeleter = void (*)(void*);

    class ResourceCache {
    private:
        struct TypeRecord {
            BlobKind kind;
            StringId typeTag;
            ResourceLoadFn load = nullptr;
            void* (*createPayload)() = nullptr;
            void (*destroyPayload)(void*) = nullptr;
            bool uploaded = false;
        };

        struct LoadCompletion {
            ResourceSlotId slot;
            std::unique_ptr<void, ResourcePayloadDeleter> payload{nullptr, nullptr};
            StringId typeTag;
            std::vector<ResourceId> dependencies;
            std::error_code error;
            bool reload = false;
        };

        struct RetiredPayload {
            std::uint64_t token = 0;
            std::unique_ptr<void, ResourcePayloadDeleter> payload{nullptr, nullptr};
        };

        JobSystem* m_jobs = nullptr;
        const AssetSource* m_source = nullptr;
        std::unique_ptr<ResourceSlots> m_slots;
        std::unordered_map<ResourceId, ResourceSlotId> m_byId;
        std::vector<TypeRecord> m_types;
        std::vector<ResourceSlotId> m_pendingLoads;
        std::vector<ResourceSlotId> m_pendingFrees;
        std::vector<BatchId> m_inFlightBatches;
        std::mutex m_completionMutex;
        std::vector<LoadCompletion> m_completions;
        std::vector<ResourceUploadRecord> m_uploads;
        std::vector<RetiredPayload> m_retiredPayloads;
        std::uint64_t m_nextUploadToken = 1;
        bool m_loadersClosed = false;

    public:
        explicit ResourceCache(JobSystem& jobs);

        ~ResourceCache();

        ResourceCache(const ResourceCache&) = delete;

        ResourceCache& operator=(const ResourceCache&) = delete;

        void setSource(const AssetSource& source);

        template<typename T>
        void registerLoader(const BlobKind& kind, const StringId typeTag, const ResourceLoadFn load) {
            registerType(kind, typeTag, internal::g_resourceTypeTag<T>, load, &createResourcePayload<T>, &destroyResourcePayload<T>);
            internal::g_resourceTypeTag<T> = typeTag;
        }

        template<typename T>
        void markUploaded() {
            markUploadedType(resourceTypeTag<T>());
        }

        void closeLoaders();

        bool loadersClosed() const;

        template<typename T>
        std::error_code request(const ResourceId id, ResourceHandle<T>& out) {
            ResourceSlotId slot;
            const std::error_code requestError = requestEntry(id, resourceTypeTag<T>(), ResourceSlotId{}, slot);
            out = ResourceHandle<T>{slot.index, slot.generation};
            return requestError;
        }

        template<typename T>
        void release(const ResourceHandle<T> handle) {
            releaseEntry(handle.slot());
        }

        template<typename T>
        const T* resolve(const ResourceHandle<T> handle) const {
            return static_cast<const T*>(resolvePayload(handle.slot(), resourceTypeTag<T>()));
        }

        template<typename T>
        bool getState(const ResourceHandle<T> handle, ResourceState& out) const {
            return entryState(handle.slot(), out);
        }

        bool getState(const ResourceSlotId slot, ResourceState& out) const {
            return entryState(slot, out);
        }

        template<typename T>
        bool getAcquireCount(const ResourceHandle<T> handle, std::uint32_t& out) const {
            return entryAcquireCount(handle.slot(), out);
        }

        template<typename T>
        bool getError(const ResourceHandle<T> handle, std::error_code& out) const {
            return entryError(handle.slot(), out);
        }

        bool getError(const ResourceSlotId slot, std::error_code& out) const {
            return entryError(slot, out);
        }

        template<typename T>
        std::error_code addDependency(const ResourceHandle<T> holder, const ResourceId dependency, ResourceSlotId& out) {
            return addEntryDependency(holder.slot(), dependency, out);
        }

        template<typename T>
        bool takePayload(const ResourceHandle<T> handle, T& out) {
            T* payload = static_cast<T*>(resolvePayload(handle.slot(), resourceTypeTag<T>()));
            if (payload == nullptr) {
                return false;
            }
            out = std::move(*payload);
            *payload = T{};
            return true;
        }

        // Render finds a payload's dependencies by position, so they are listed in the order the type's loader lists them.
        // One the cache does not hold yet loads in the next loading phase.
        // isSamePixels promises that a texture's pixels are those of the payload it replaces: render does not compare them.
        template<typename T>
        std::error_code replace(const ResourceId id, T payload, const std::span<const ResourceId> dependencies, const bool isSamePixels = false) {
            return replaceEntry(id, resourceTypeTag<T>(), std::unique_ptr<void, ResourcePayloadDeleter>{new T(std::move(payload)), &destroyResourcePayload<T>}, dependencies, isSamePixels);
        }

        void submitLoads();

        std::error_code removeCompletions();

        std::error_code runLoadingPhase();

        // A reloaded entry keeps only the dependencies its loader names: one added with
        // addDependency is released.
        std::error_code reload(std::span<const ResourceId> ids);

        // Runs the loader for the bytes' kind on a payload it then drops, so nothing enters the cache.
        std::error_code listDependencies(std::span<const std::byte> bytes, std::vector<ResourceId>& out) const;

        void drainFrees();

        // Moves out every upload and release recorded since the last call, in the order they were made.
        void takeUploads(std::vector<ResourceUploadRecord>& out);

        // Destroys a retired payload at once, but a free that waited on one of these uploads runs
        // only in the next drainFrees.
        void finishUploads(std::span<const FinishedUpload> uploads);

        void shutdown();

    private:
        template<typename T>
        static void* createResourcePayload() {
            return new T{};
        }

        template<typename T>
        static void destroyResourcePayload(void* payload) {
            delete static_cast<T*>(payload);
        }

        void registerType(const BlobKind& kind, StringId typeTag, StringId existingTypeTag, ResourceLoadFn load, void* (*createPayload)(), void (*destroyPayload)(void*));

        void markUploadedType(StringId typeTag);

        bool isUploaded(StringId typeTag) const;

        void recordUpload(ResourceSlotId slot, ResourceEntry& entry, bool isSamePixels);

        void recordRelease(ResourceSlotId slot, const ResourceEntry& entry);

        void retirePayload(ResourceEntry& entry, std::unique_ptr<void, ResourcePayloadDeleter> previous);

        // With a holder, an id the source does not know gets a Missing entry instead of failing.
        std::error_code requestEntry(ResourceId id, StringId typeTag, ResourceSlotId holder, ResourceSlotId& out);

        void releaseEntry(ResourceSlotId slot);

        const void* resolvePayload(ResourceSlotId slot, StringId typeTag) const;

        void* resolvePayload(ResourceSlotId slot, StringId typeTag);

        std::error_code addEntryDependency(ResourceSlotId holder, ResourceId dependency, ResourceSlotId& out);

        std::error_code acquireDependency(ResourceSlotId holder, ResourceId dependency, ResourceSlotId& out);

        bool entryState(ResourceSlotId slot, ResourceState& out) const;

        bool entryAcquireCount(ResourceSlotId slot, std::uint32_t& out) const;

        bool entryError(ResourceSlotId slot, std::error_code& out) const;

        // Runs on a pool worker, so it may touch only `entry` and the completion queue. The
        // owner grows m_slots while tasks run, and looking any entry up from here races it.
        void runLoadTask(const ResourceEntry& entry, ResourceSlotId slot, bool reload);

        void waitForLoads();

        std::error_code publishCompletion(LoadCompletion& completion);

        std::error_code replaceEntry(ResourceId id, StringId typeTag, std::unique_ptr<void, ResourcePayloadDeleter> payload, std::span<const ResourceId> dependencies, bool isSamePixels);

        // Moves from `payload` only on success, because a reload refused as a cycle is published again.
        std::error_code replacePayload(ResourceSlotId slot, ResourceEntry& entry, StringId typeTag, std::unique_ptr<void, ResourcePayloadDeleter>& payload, std::span<const ResourceId> dependencies, bool isSamePixels);

        void freeEntry(ResourceSlotId slot);

        bool reaches(ResourceSlotId from, ResourceSlotId target) const;

        const TypeRecord* findTypeForBytes(std::span<const std::byte> bytes) const;
    };
}
