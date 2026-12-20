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

/// Government heat level 0-5. Level N covers heat values in (N-1, N].
inline int HeatLevel(float heat)
{
    if (!(heat > 0))
        return 0;
    return std::clamp(static_cast<int>(std::ceil(heat)), 1, 5);
}

/// Ambient density under government heat. Parked vehicles are unchanged.
/// <remarks>JC3 settings/heat.gadfc: 50% at heat 1-3, 30% at heat 4-5.</remarks>
inline Mix HeatMix(int level)
{
    const float factor = level <= 0 ? 1.0f : level <= 3 ? 0.5f : 0.3f;
    return {factor, factor, factor, factor, 1.0f};
}

/// Ambient density under rain or snow. Parked vehicles are unchanged.
/// <param name="intensity">Precipitation intensity, clamped to 0-1.</param>
/// <param name="snowShare">Share of the intensity falling as snow, clamped to 0-1.</param>
/// <remarks>JC4 ai/worldsim.aisystunec: tropical storm 0.4-0.5, blizzard 0.3-0.5. Pedestrians thin most.</remarks>
inline Mix WeatherMix(float intensity, float snowShare)
{
    if (!std::isfinite(intensity) || !std::isfinite(snowShare))
        return {};
    const float i = std::clamp(intensity, 0.0f, 1.0f);
    const float s = std::clamp(snowShare, 0.0f, 1.0f);
    constexpr Mix storm{0.3f, 0.5f, 0.4f, 0.4f, 1.0f};
    constexpr Mix blizzard{0.3f, 0.4f, 0.3f, 0.3f, 1.0f};
    const auto at = [i, s](float rain, float snow) { return 1 + ((rain + (snow - rain) * s) - 1) * i; };
    return {at(storm.people, blizzard.people), at(storm.road, blizzard.road), at(storm.air, blizzard.air),
            at(storm.sea, blizzard.sea), at(storm.parked, blizzard.parked)};
}

/// Density by hour of day, interpolated between keys.
/// <remarks>Night follows JC4 ai/worldsim.aisystunec (60% of the day budget, air 50%). Road traffic peaks at
/// 08:00 and 17:00, pedestrians around midday. More cars stay parked at night.</remarks>
inline Mix DayMix(float hour)
{
    struct Key
    {
        float hour;
        Mix mix;
    };
    static constexpr Key keys[]{
        {0, {0.6f, 0.6f, 0.5f, 0.6f, 1.25f}},   {4, {0.5f, 0.5f, 0.5f, 0.6f, 1.25f}},
        {6, {0.75f, 0.85f, 0.8f, 0.8f, 1.15f}}, {8, {1.0f, 1.15f, 1.0f, 1.0f, 1.0f}},
        {12, {1.15f, 1.0f, 1.0f, 1.0f, 1.0f}},  {17, {1.1f, 1.15f, 1.0f, 1.0f, 1.0f}},
        {20, {0.85f, 0.85f, 0.8f, 0.8f, 1.1f}}, {22, {0.7f, 0.7f, 0.6f, 0.7f, 1.2f}},
        {24, {0.6f, 0.6f, 0.5f, 0.6f, 1.25f}},
    };
    if (!std::isfinite(hour))
        return {};
    hour = std::fmod(hour, 24.0f);
    if (hour < 0)
        hour += 24;
    for (size_t i = 1; i < std::size(keys); ++i)
    {
        if (hour > keys[i].hour)
            continue;
        const auto& a = keys[i - 1];
        const auto& b = keys[i];
        const float t = (hour - a.hour) / (b.hour - a.hour);
        const auto lerp = [t](float x, float y) { return x + (y - x) * t; };
        return {lerp(a.mix.people, b.mix.people), lerp(a.mix.road, b.mix.road), lerp(a.mix.air, b.mix.air),
                lerp(a.mix.sea, b.mix.sea), lerp(a.mix.parked, b.mix.parked)};
    }
    return keys[0].mix;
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
/// height at max. The first six are metres; speed is m/s and height metres. Front and back despawn are distances
/// from the camera along its forward axis. The engine despawns outside the smallest circle holding both that span
/// and the outer spawn circle, so they only matter where they reach past the spawn circle.</remarks>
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
    float night{1};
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
    float night{1};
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
    t.night = base.night;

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

/// Extra spawn ring factor for boats and aircraft, which are seen from further away than road traffic.
/// <remarks>JC4 rings: land 75-300 m, sea 100-400 m, air 300-750 m. JC3 civilian planes spawn out to 800 m.</remarks>
constexpr float distantAirSea = 1.5f;

inline void ExtendAirSea(Targets& t)
{
    t.seaRing = ScaleRing(t.seaRing, distantAirSea);
    t.airRing = ScaleRing(t.airRing, distantAirSea);
}

/// Camera for the spawn visibility test, in JC2's row-vector layout.
struct View
{
    float right[3], up[3], back[3], origin[3];
    float tanHalfWidth, tanHalfHeight;
};

/// True when a point within range lies inside the view frustum, widened by a vehicle-sized margin.
inline bool InView(const View& view, const float (&point)[3], float range)
{
    constexpr float margin = 6.0f, widen = 1.1f;
    const float d[3]{point[0] - view.origin[0], point[1] - view.origin[1], point[2] - view.origin[2]};
    const auto dot = [&d](const float (&axis)[3]) { return d[0] * axis[0] + d[1] * axis[1] + d[2] * axis[2]; };
    if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > range * range)
        return false;
    const float depth = -dot(view.back);
    if (depth < -margin)
        return false;
    const float reach = std::max(depth, 0.0f);
    return std::fabs(dot(view.right)) - margin < reach * view.tanHalfWidth * widen &&
           std::fabs(dot(view.up)) - margin < reach * view.tanHalfHeight * widen;
}

/// Camera ray to the top of a spawn spot for the occlusion test.
/// <remarks>The ray starts clear of the player and their vehicle and stops short of the spot, so neither counts as
/// cover. A hit anywhere on the span means geometry hides the spot.</remarks>
struct SightLine
{
    static constexpr float skip = 20.0f;            // m from the camera before the ray starts
    static constexpr float endMargin = 1.5f;        // m short of the spot top
    static constexpr float vehicleHeight = 2.0f;    // m above a road point
    static constexpr float pedestrianHeight = 1.8f; // m above a pedestrian position

    float origin[3]{}, direction[3]{};
    float start{}, length{};
};

/// Builds the camera ray to a spot top. Returns false when the spot is too close to test, so it counts as visible.
inline bool MakeSightLine(const float (&eye)[3], const float (&point)[3], float height, SightLine& line)
{
    const float d[3]{point[0] - eye[0], point[1] + height - eye[1], point[2] - eye[2]};
    const float distance = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!std::isfinite(distance) || distance < SightLine::skip + SightLine::endMargin + 5)
        return false;
    for (int i = 0; i < 3; ++i)
    {
        line.origin[i] = eye[i];
        line.direction[i] = d[i] / distance;
    }
    line.start = SightLine::skip;
    line.length = distance - SightLine::endMargin;
    return true;
}

/// Occlusion rays allowed per frame across road and pedestrian spawn checks.
struct RayBudget
{
    static constexpr int perFrame = 8;
    int left{perFrame};

    void Reset() { left = perFrame; }
    bool Take() { return left > 0 && left-- > 0; }
};

/// Despawn ranges for the player's speed.
/// <param name="bias">Grow the front range and shrink the back range with speed, as JC4's relocate range does.</param>
/// <param name="persist">Raise the back range to the front range at low speed, so traffic stays when the camera turns.</param>
/// <remarks>Full effect at 30 m/s and above. Only the front and back despawn ranges change.</remarks>
inline Ring Despawn(Ring ring, float speed, bool bias, bool persist)
{
    constexpr float fullSpeed = 30.0f, frontGain = 0.5f, backLoss = 0.4f;
    const float s = std::clamp(speed / fullSpeed, 0.0f, 1.0f);
    float& front = ring.values[4];
    float& back = ring.values[5];
    const float baseFront = front;
    if (persist && back < baseFront)
        back += (baseFront - back) * (1 - s);
    if (bias)
    {
        front *= 1 + frontGain * s;
        back *= 1 - backLoss * s;
    }
    return ring;
}

/// Moves written ring ranges toward a target: growth is immediate, shrinking is limited per second.
/// <remarks>Keeps traffic the player just passed when prewarm ends or the surroundings get quieter. rate is the
/// share of the current range lost per second.</remarks>
inline Ring Settle(const Ring& current, const Ring& target, float dt, float rate)
{
    Ring result = target;
    for (int i = 0; i < 6; ++i)
    {
        const float floor = current.values[i] * (1 - std::min(rate * dt, 1.0f));
        if (target.values[i] < floor)
            result.values[i] = floor;
    }
    return result;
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
