#pragma once

#include <TechEngine/base/math/Math.hpp>

#include <limits>

namespace TechEngine {
    // An axis-aligned box. A new one is empty: its corners are inside out, so joining it to another box changes nothing.
    struct Bounds {
        Vec3 min = Vec3(std::numeric_limits<float>::infinity());
        Vec3 max = Vec3(-std::numeric_limits<float>::infinity());

        void extend(const Vec3& point);

        void extend(const Bounds& other);

        bool isEmpty() const;

        // False for an empty box, and for one with an infinite or NaN corner.
        bool isFinite() const;

        // Of the box, which must not be empty.
        Vec3 getCenter() const;

        // Of the sphere through the box's corners. The box must not be empty.
        float getRadius() const;

        // The box around this one's corners after world moves them. An empty box stays empty.
        Bounds transformedBy(const Mat4& world) const;

        bool operator==(const Bounds&) const = default;
    };
}
