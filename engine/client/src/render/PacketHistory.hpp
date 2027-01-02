#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/time/Clock.hpp>
#include <TechEngine/client/render/FramePacket.hpp>

#include <render/FrameView.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace TechEngine {
    class FramePacketPool;
    struct TransformValues;

    class PacketHistory {
    private:
        FramePacketPool* m_pool;
        std::unique_ptr<FramePacket> m_previous;
        std::unique_ptr<FramePacket> m_current;

        // FrameView::previousInstances for the two packets above.
        std::vector<std::uint32_t> m_previousInstances;
        bool m_isMatchStale = false;

        // By Entity::index: a position in the previous packet. It is never cleared, so check the entity there before using it.
        std::vector<std::uint32_t> m_previousPositions;

    public:
        // The pool must outlive the history, which returns its packets there when it dies.
        explicit PacketHistory(FramePacketPool& pool);

        ~PacketHistory();

        PacketHistory(const PacketHistory&) = delete;

        PacketHistory& operator=(const PacketHistory&) = delete;

        PacketHistory(PacketHistory&&) = delete;

        PacketHistory& operator=(PacketHistory&&) = delete;

        // The mailbox calls this under the lock that a publish waits on, so it only moves packets.
        void acquire(std::unique_ptr<FramePacket> packet);

        double alpha(Clock::TimePoint now) const;

        void prepareFrame(Clock::TimePoint now, const InputState& input, FrameView& out);

        // Previous, then current; either can be null. Valid until the next acquire.
        std::array<const FramePacket*, 2> getPackets() const;

    private:
        void matchInstances();

        void interpolateScene(float blend, FrameView& out) const;

        template<typename Record>
        static void interpolateWorlds(const std::vector<Record>* previous, const std::vector<Record>& current, float blend, std::vector<Mat4>& out);

        static bool continuesCamera(const PacketSceneCamera& previous, const PacketSceneCamera& current);

        static PacketCamera blendCamera(const PacketCamera& from, const PacketCamera& to, float blend);

        static TransformValues decomposeWorld(const Mat4& world);

        static Mat4 blendWorld(const Mat4& from, const Mat4& to, float blend);
    };
}
