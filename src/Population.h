#pragma once

#include <algorithm>
#include <cmath>
#include <iterator>

namespace population {

enum class SettlementKind { Civilian, Commercial, CityDistrict, Military, Airport, Harbour, Station };

struct Settlement
{
    float x, z;
    SettlementKind kind;
    int objects;
};

#include "Settlements.inc"

/// Surroundings that set the population mix, from busiest to emptiest.
enum class Place { City, Town, Village, Harbour, Airport, Military, Rural, Sea, Count };

/// Climate band from the stock climate map, in its own numbering.
enum class Climate { Other, Arctic, Desert, Jungle };

inline const char* PlaceName(Place place)
{
    constexpr const char* names[]{"City", "Town", "Village", "Harbour", "Airport", "Military", "Rural", "Sea"};
    return names[static_cast<int>(place)];
}

inline const char* ClimateName(Climate climate)
{
    constexpr const char* names[]{"Temperate", "Snow", "Desert", "Jungle"};
    return names[static_cast<int>(climate)];
}

/// Density multipliers for each ambient category.
struct Mix
{
    float people{1}, road{1}, air{1}, sea{1}, parked{1};
};

/// Returns the multipliers for a place.
/// <remarks>Ocean and biome ratios follow JC4 ai/worldsim.aisystunec; settlement ratios follow its
/// village, city and harbour spawn tags.</remarks>
inline Mix PlaceMix(Place place)
{
    switch (place)
    {
    case Place::City: return {1.75f, 1.5f, 1.0f, 1.0f, 1.75f};
    case Place::Town: return {1.35f, 1.2f, 1.0f, 1.0f, 1.4f};
    case Place::Village: return {1.1f, 0.9f, 1.0f, 1.0f, 1.0f};
    case Place::Harbour: return {1.2f, 1.0f, 1.0f, 1.75f, 1.25f};
    case Place::Airport: return {0.8f, 1.0f, 2.0f, 1.0f, 1.25f};
    case Place::Military: return {0.4f, 0.8f, 1.25f, 1.0f, 0.75f};
    case Place::Sea: return {0.25f, 0.1f, 1.0f, 1.5f, 0.5f};
    default: return {0.6f, 1.0f, 1.0f, 1.0f, 0.6f};
    }
}

/// Returns the climate multipliers applied outside cities and towns.
/// <remarks>JC4 desert and alpine values; JC4 rainforest road traffic (0.4) is raised to 0.75 because
/// Panau's jungle holds most of its road network.</remarks>
inline Mix ClimateMix(Climate climate)
{
    switch (climate)
    {
    case Climate::Desert: return {0.75f, 0.5f, 0.5f, 0.75f, 0.5f};
    case Climate::Arctic: return {0.5f, 0.5f, 0.5f, 0.25f, 0.5f};
    case Climate::Jungle: return {1.0f, 0.75f, 1.0f, 0.5f, 0.75f};
    default: return {};
    }
}

inline Mix Combine(Mix a, Mix b)
{
    return {a.people * b.people, a.road * b.road, a.air * b.air, a.sea * b.sea, a.parked * b.parked};
}

inline float Distance(float x, float z, const Settlement& settlement)
{
    return std::hypot(x - settlement.x, z - settlement.z);
}

/// Classifies a world position by the nearest settlements.
/// <param name="water">True when no ground lies above sea level under the position.</param>
inline Place PlaceAt(float x, float z, bool water)
{
    float city = 1e9f, airport = 1e9f, military = 1e9f, harbour = 1e9f, town = 1e9f, village = 1e9f;
    for (const auto& settlement : settlements)
    {
        const float d = Distance(x, z, settlement);
        switch (settlement.kind)
        {
        case SettlementKind::CityDistrict: city = std::min(city, d); break;
        case SettlementKind::Airport: airport = std::min(airport, d); break;
        case SettlementKind::Military: military = std::min(military, d); break;
        case SettlementKind::Harbour: harbour = std::min(harbour, d); break;
        case SettlementKind::Commercial: town = std::min(town, d); break;
        case SettlementKind::Civilian:
        {
            // Saved object counts run 1-20; ten or more marks a town.
            float& nearest = settlement.objects >= 10 ? town : village;
            nearest = std::min(nearest, d);
            break;
        }
        default: break;
        }
    }
    if (city < 700) return Place::City;
    if (airport < 800) return Place::Airport;
    if (military < 450) return Place::Military;
    if (harbour < 500) return Place::Harbour;
    if (town < 350) return Place::Town;
    if (village < 300) return Place::Village;
    return water ? Place::Sea : Place::Rural;
}

/// Density mix for a place and climate.
inline Mix Surroundings(Place place, Climate climate)
{
    const bool built = place == Place::City || place == Place::Town;
    return built ? PlaceMix(place) : Combine(PlaceMix(place), ClimateMix(climate));
}

/// Player settings as percentages of the deployed worldsim values.
struct Levels
{
    int population{100}, traffic{100}, airSea{100}, parked{100}, distance{100};
};

enum class Preset { Stock, Lively, Busy, Custom };

inline Levels PresetLevels(Preset preset, Levels custom)
{
    switch (preset)
    {
    case Preset::Stock: return {};
    case Preset::Lively: return {175, 150, 150, 200, 125};
    case Preset::Busy: return {250, 200, 200, 300, 150};
    default: return custom;
    }
}

/// Spawn ring of one ambient category: the eight distances after the xz flag.
/// <remarks>Order: min inner, max inner, min outer, max outer, front despawn, back despawn, speed at max,
/// height at max. The first six are metres; speed is m/s and height metres.</remarks>
struct Ring
{
    float values[8]{};
};

/// Deployed worldsim and spawnsettings values, read once the world has loaded.
struct Baseline
{
    int people{}, road{}, sea{}, air{}, parked{};
    Ring peopleRing, roadRing, seaRing, airRing;
    float parkedMin{}, parkedMax{};
    int characters{}, vehicles{};
};

/// Engine ceilings. Ambient counts never exceed these unless the deployed data already does.
/// <remarks>JC3 spawn_budget_pools.bin: civilians 50, ground vehicles 30, aircraft 12, boats 12, combatants 25.
/// Enhanced Edition Improved AI runs 75 characters and 50 vehicles.</remarks>
struct Limits
{
    static constexpr int people = 45, road = 32, sea = 10, air = 6, parked = 16;
    static constexpr int characters = 100, vehicles = 64;
    // Vehicle slots kept free for heat responders, mission and player vehicles.
    static constexpr int vehicleReserve = 14;
    // Character slots kept free beyond pedestrians and drivers.
    static constexpr int characterReserve = 20;
};

struct Targets
{
    int people{}, road{}, sea{}, air{}, parked{};
    Ring peopleRing, roadRing, seaRing, airRing;
    float parkedMin{}, parkedMax{};
    int characters{}, vehicles{};
};

inline int Scale(int value, float factor, int ceiling)
{
    if (factor <= 0)
        return 0;
    const int scaled = static_cast<int>(std::lround(value * factor));
    return std::clamp(scaled, std::min(value, 1), std::max(ceiling, value));
}

inline Ring ScaleRing(const Ring& ring, float factor)
{
    Ring result = ring;
    for (int i = 0; i < 6; ++i)
        result.values[i] *= factor;
    return result;
}

/// Computes the values to write for a set of levels and surroundings.
/// <param name="distanceBoost">Extra spawn distance factor while prewarm is active.</param>
inline Targets Compute(const Baseline& base, const Levels& levels, const Mix& mix, float distanceBoost)
{
    Targets t;
    t.people = Scale(base.people, levels.population * 0.01f * mix.people, Limits::people);
    t.road = Scale(base.road, levels.traffic * 0.01f * mix.road, Limits::road);
    t.sea = Scale(base.sea, levels.airSea * 0.01f * mix.sea, Limits::sea);
    t.air = Scale(base.air, levels.airSea * 0.01f * mix.air, Limits::air);
    t.parked = Scale(base.parked, levels.parked * 0.01f * mix.parked, Limits::parked);

    // Keep the heat reserve free: shrink moving road traffic and parked cars until the total fits.
    const int stockTotal = base.road + base.sea + base.air + base.parked;
    const int room = std::max(Limits::vehicles - Limits::vehicleReserve, stockTotal);
    while (t.road + t.sea + t.air + t.parked > room && (t.road > base.road || t.parked > base.parked))
    {
        const bool parked = t.parked > base.parked && (t.parked * 2 > t.road || t.road <= base.road);
        --(parked ? t.parked : t.road);
    }

    const float distance = levels.distance * 0.01f * distanceBoost;
    t.peopleRing = ScaleRing(base.peopleRing, distance);
    t.roadRing = ScaleRing(base.roadRing, distance);
    t.seaRing = ScaleRing(base.seaRing, distance);
    t.airRing = ScaleRing(base.airRing, distance);
    t.parkedMin = base.parkedMin * distance;
    t.parkedMax = base.parkedMax * distance;

    // JC2 caps ambient pedestrians at half the free character slots, and drivers share the same pool.
    const int vehicles = t.road + t.sea + t.air + t.parked;
    t.vehicles = std::clamp(vehicles + Limits::vehicleReserve, base.vehicles, std::max(Limits::vehicles, base.vehicles));
    t.characters = std::clamp(2 * t.people + t.road + t.sea + t.air + Limits::characterReserve, base.characters,
                              std::max(Limits::characters, base.characters));
    if (levels.population == 100 && levels.traffic == 100 && levels.airSea == 100 && levels.parked == 100 &&
        mix.people == 1 && mix.road == 1 && mix.air == 1 && mix.sea == 1 && mix.parked == 1)
    {
        t.vehicles = base.vehicles;
        t.characters = base.characters;
    }
    return t;
}

/// Tracks prewarm bursts after fast travel, teleports and high-speed movement.
struct Prewarm
{
    static constexpr float fastSpeed = 20.0f;   // m/s: fast car, plane, helicopter, long grapple chains
    static constexpr float jumpDistance = 150.0f; // m in one frame: fast travel, respawn, load
    static constexpr float settleTime = 4.0f;   // s of bursts after the last fast frame
    static constexpr int passes = 3;            // extra spawn passes per frame while active
    static constexpr float distanceBoost = 1.35f;

    float remaining{};
    bool fast{};

    /// Advances by one frame. Returns the extra spawn passes to run this frame.
    int Update(float moved, float dt)
    {
        const float speed = dt > 0 ? moved / dt : 0;
        fast = moved > jumpDistance || speed > fastSpeed;
        if (fast)
            remaining = settleTime;
        else
            remaining = std::max(0.0f, remaining - dt);
        return remaining > 0 ? passes : 0;
    }

    float Boost() const { return fast ? distanceBoost : 1.0f; }
};

}
