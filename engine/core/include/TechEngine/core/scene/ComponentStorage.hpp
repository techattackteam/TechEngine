#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace TechEngine {
    template<typename T>
    concept ComponentValue = std::default_initializable<T> && std::copyable<T> && std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T>;

    template<typename T>
    concept ComponentType = ComponentValue<T> && requires {
        { T::tag } -> std::convertible_to<std::string_view>;
    };

    class IComponentStorage {
    public:
        virtual ~IComponentStorage() = default;

        virtual std::size_t size() const = 0;

        virtual void appendDefault() = 0;

        virtual void setCopy(std::size_t destination, const IComponentStorage& source, std::size_t sourceIndex) = 0;

        virtual void setCopyFromRaw(std::size_t destination, const void* source) = 0;

        virtual void* element(std::size_t index) = 0;

        virtual const void* element(std::size_t index) const = 0;

        virtual void popBack() noexcept = 0;

        virtual void eraseSwap(std::size_t index) = 0;

        virtual void markChanged(std::uint64_t tick) = 0;

        virtual std::uint64_t getChangeTick() const = 0;
    };

    template<ComponentValue T>
    class ComponentStorage final : public IComponentStorage {
    private:
        std::vector<T> m_values;
        std::uint64_t m_changeTick = 0;

    public:
        std::size_t size() const override {
            return m_values.size();
        }

        void appendDefault() override {
            m_values.emplace_back();
        }

        void setCopy(const std::size_t destination, const IComponentStorage& source, const std::size_t sourceIndex) override {
            const auto& typedSource = static_cast<const ComponentStorage<T>&>(source);
            m_values[destination] = typedSource.m_values[sourceIndex];
        }

        void setCopyFromRaw(const std::size_t destination, const void* source) override {
            m_values[destination] = *static_cast<const T*>(source);
        }

        void* element(const std::size_t index) override {
            return &m_values.at(index);
        }

        const void* element(const std::size_t index) const override {
            return &m_values.at(index);
        }

        void popBack() noexcept override {
            m_values.pop_back();
        }

        void markChanged(const std::uint64_t tick) override {
            m_changeTick = tick;
        }

        std::uint64_t getChangeTick() const override {
            return m_changeTick;
        }

        void eraseSwap(const std::size_t index) override {
            if (index + 1U < m_values.size()) {
                std::destroy_at(&m_values[index]);
                std::construct_at(&m_values[index], std::move(m_values.back()));
            }
            m_values.pop_back();
        }

        std::span<T> values() {
            return m_values;
        }

        std::span<const T> values() const {
            return m_values;
        }

        void set(const std::size_t index, const T& value) {
            m_values[index] = value;
        }
    };

    template<ComponentValue T>
    std::unique_ptr<IComponentStorage> createComponentStorage() {
        return std::make_unique<ComponentStorage<T>>();
    }
}
