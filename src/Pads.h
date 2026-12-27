#pragma once

#include <cmath>
#include <iterator>
#include <vector>

namespace pads {

/// Attack helicopter pad at a military base and the faction that owns it once the base is completed.
struct PadHelicopter
{
    float x, y, z;
    float baseX, baseZ;
    int faction;
    const char* base;
};

inline std::vector<PadHelicopter> padHelicopters;

/// Returns the pad a spawn set position belongs to, or -1.
inline int FindPad(float x, float y, float z)
{
    constexpr float tolerance = 2.0f;
    for (int i = 0; i < static_cast<int>(std::size(padHelicopters)); ++i)
    {
        const auto& pad = padHelicopters[i];
        if (std::fabs(pad.x - x) < tolerance && std::fabs(pad.y - y) < tolerance && std::fabs(pad.z - z) < tolerance)
            return i;
    }
    return -1;
}

/// True when a downward ray over the pad hits something standing on it.
/// <param name="hitY">Height of the first hit, or NaN without a hit.</param>
inline bool Occupied(float padY, float hitY)
{
    constexpr float clearance = 1.5f;
    return std::isfinite(hitY) && hitY > padY + clearance;
}

enum class Action { None, Wait, Respawn };

/// Pad state of one loaded spawn set. A set that has just streamed in counts as an arrival.
struct Pad
{
    /// Player distance beyond which the pad counts as left.
    static constexpr float leaveDistance = 400.0f;

    bool away{true};

    /// Advances once a second for a pad at a completed base.
    /// <param name="enabled">The spawn set is enabled, so the stock spawner handles the pad.</param>
    /// <param name="distance">Horizontal player distance from the pad in metres.</param>
    /// <param name="occupied">Something stands on the pad.</param>
    Action Step(bool enabled, float distance, bool occupied)
    {
        if (enabled)
        {
            away = false;
            return Action::None;
        }
        if (!(distance <= leaveDistance))
        {
            away = true;
            return Action::None;
        }
        if (!away)
            return Action::None;
        return occupied ? Action::Wait : Action::Respawn;
    }
};

}
