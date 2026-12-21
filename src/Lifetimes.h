#pragma once

#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace lifetimes {

/// How a tracked spawn ended: the despawn check removed it for range or for its state, or it left the checks
/// without a despawn decision.
enum class End { Range, State, Gone, Count };

/// Ends of one kind over a period.
/// <remarks>Ages fall in four bands: under 5 s, 5-15 s, 15-60 s, 60 s and over. Distances are metres from the player,
/// summed for averages.</remarks>
struct Tally
{
    int count{};
    int ages[4]{};
    float spawnDistance{}, endDistance{};

    void Add(float age, float spawn, float end)
    {
        ++count;
        ++ages[age < 5 ? 0 : age < 15 ? 1 : age < 60 ? 2 : 3];
        spawnDistance += spawn;
        endDistance += end;
    }
};

/// Spawn lifetimes of one ambient kind, keyed by the object the game's despawn check receives.
/// <remarks>Age counts from the first despawn check, which the game runs on every live spawn each frame. An object
/// missing from the checks for goneAfter ms has left the world.</remarks>
class Tracker
{
public:
    static constexpr uint64_t goneAfter = 3000;

    /// Tallies by steady play (index 1) or unsettled play (index 0), then by End.
    Tally tallies[2][static_cast<int>(End::Count)]{};

    /// Records one despawn check. reason is the game's despawn reason: 0 out of range, anything else a state.
    void Check(const void* object, uint64_t now, float distance, bool despawn, int reason, bool steady)
    {
        auto [it, added] = entries.try_emplace(object, Entry{now, now, distance, distance, false});
        Entry& e = it->second;
        e.last = now;
        e.distance = distance;
        if (despawn && !e.ended)
        {
            Finish(e, reason == 0 ? End::Range : End::State, now, steady);
            e.ended = true;
        }
    }

    /// Ends objects missing from the checks.
    void Prune(uint64_t now, bool steady)
    {
        for (auto it = entries.begin(); it != entries.end();)
        {
            if (now - it->second.last < goneAfter)
            {
                ++it;
                continue;
            }
            if (!it->second.ended)
                Finish(it->second, End::Gone, it->second.last, steady);
            it = entries.erase(it);
        }
    }

    /// Clears the tallies, keeping tracked objects.
    void ResetTallies()
    {
        for (auto& row : tallies)
            for (auto& tally : row)
                tally = {};
    }

    int Tracked() const
    {
        int live{};
        for (const auto& [object, e] : entries)
            live += !e.ended;
        return live;
    }

private:
    struct Entry
    {
        uint64_t first, last;
        float spawnDistance, distance;
        bool ended;
    };
    std::unordered_map<const void*, Entry> entries;

    void Finish(const Entry& e, End end, uint64_t now, bool steady)
    {
        tallies[steady ? 1 : 0][static_cast<int>(end)].Add(static_cast<float>(now - e.first) * 0.001f, e.spawnDistance,
                                                           e.distance);
    }
};

/// Hours the clock moved between two readings, in -12 to 12, across midnight.
inline float HourStep(float from, float to)
{
    return std::fmod(to - from + 36.0f, 24.0f) - 12.0f;
}

} // namespace lifetimes
