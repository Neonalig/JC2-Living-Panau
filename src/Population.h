#pragma once

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace population {

enum class SettlementKind { Civilian, Commercial, CityDistrict, Military, Airport, Harbour, Station };

struct Settlement
{
    float x, z;
    SettlementKind kind;
    int objects;
    const char* baseName{};
};

/// Faction stronghold. Factions: 1 Reapers, 2 Roaches, 3 Ular Boys.
struct Stronghold
{
    float x, z;
    int faction;
};

#include "Settlements.inc"

/// Surroundings that set the population mix, from busiest to emptiest.
enum class Place { City, Town, Village, Harbour, Airport, Military, Rural, Shore, Sea, Count };

/// Climate band from the stock climate map, in its own numbering.
enum class Climate { Other, Arctic, Desert, Jungle };

inline const char* PlaceName(Place place)
{
    constexpr const char* names[]{"City", "Town", "Village", "Harbour", "Airport", "Military", "Rural", "Shore", "Sea"};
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
    case Place::Shore: return {0.8f, 1.0f, 1.0f, 1.5f, 0.8f};
    case Place::Sea: return {0.25f, 0.1f, 1.0f, 1.5f, 0.5f};
    default: return {0.8f, 1.0f, 1.0f, 1.0f, 0.8f};
    }
}

/// Returns the climate multipliers applied outside cities and towns.
/// <remarks>JC4 desert and alpine values. JC4 rainforest road (0.4) and sea (0.5) traffic are raised because
/// Panau's jungle holds most of its roads and rivers.</remarks>
inline Mix ClimateMix(Climate climate)
{
    switch (climate)
    {
    case Climate::Desert: return {0.75f, 0.5f, 0.5f, 0.75f, 0.5f};
    case Climate::Arctic: return {0.5f, 0.5f, 0.5f, 0.25f, 0.5f};
    case Climate::Jungle: return {1.0f, 0.9f, 1.0f, 1.0f, 0.9f};
    default: return {};
    }
}

inline Mix Multiply(Mix a, float f)
{
    return {a.people * f, a.road * f, a.air * f, a.sea * f, a.parked * f};
}

/// Density level of one condition preset.
enum class Level { Stock, Quiet, LivedIn, Busy };

/// Areas with their own preset.
enum class Area { City, Village, RuralRoad, Coast, Wilderness, Count };

/// Times of day with their own preset.
enum class Period { Night, DawnDusk, Day, Count };

inline const char* LevelName(Level level)
{
    constexpr const char* names[]{"Stock", "Quiet", "Lived In", "Busy"};
    return names[static_cast<int>(level)];
}

inline const char* AreaName(Area area)
{
    constexpr const char* names[]{"City", "Village", "Rural Road", "Rivers and Coast", "Wilderness"};
    return names[static_cast<int>(area)];
}

inline const char* PeriodName(Period period)
{
    constexpr const char* names[]{"Night", "Dawn and Dusk", "Day"};
    return names[static_cast<int>(period)];
}

/// Area preset for a place. Towns count as villages; rural land in desert or snow is wilderness.
inline Area AreaOf(Place place, Climate climate)
{
    switch (place)
    {
    case Place::City: return Area::City;
    case Place::Town:
    case Place::Village: return Area::Village;
    case Place::Harbour:
    case Place::Shore:
    case Place::Sea: return Area::Coast;
    default: return climate == Climate::Desert || climate == Climate::Arctic ? Area::Wilderness : Area::RuralRoad;
    }
}

/// Density scale of an area level, as a share of the deployed values.
inline Mix LevelScale(Level level)
{
    switch (level)
    {
    case Level::Quiet: return {0.85f, 0.85f, 0.85f, 0.85f, 0.85f};
    case Level::LivedIn: return {1.5f, 1.4f, 1.3f, 1.4f, 1.75f};
    case Level::Busy: return {2.25f, 1.9f, 1.75f, 1.9f, 2.5f};
    default: return {};
    }
}

/// Least horizontal half-extent of a civilian smart object's trigger box at an area level, in metres. 0 keeps the
/// deployed box.
/// <remarks>Deployed boxes are mostly 1 m. A walker entering the box facing the object may start using it.</remarks>
inline float SmartReach(Level level)
{
    switch (level)
    {
    case Level::LivedIn: return 2.5f;
    case Level::Busy: return 4.0f;
    default: return 0.0f;
    }
}

/// Least density an area level keeps at any hour, as a share of the deployed values. Heat and weather still thin it.
inline Mix LevelFloor(Level level)
{
    switch (level)
    {
    case Level::Quiet: return {0.35f, 0.5f, 0.35f, 0.5f, 0.5f};
    case Level::LivedIn: return {0.6f, 0.8f, 0.5f, 0.8f, 0.75f};
    case Level::Busy: return {0.9f, 1.1f, 0.7f, 1.1f, 1.0f};
    default: return {0, 0, 0, 0, 0};
    }
}

/// Density of a time of day at a level. Stock leaves the hour to the deployed night factor.
/// <remarks>Night follows JC4 ai/worldsim.aisystunec (60% of the day budget, air 50%) with road traffic and
/// boats kept at 70-75% so roads and rivers never empty. More cars stay parked at night.</remarks>
inline Mix PeriodMix(Period period, Level level)
{
    static constexpr Mix shape[]{
        {0.6f, 0.7f, 0.5f, 0.75f, 1.25f},
        {0.85f, 0.95f, 0.85f, 0.95f, 1.1f},
        {1.1f, 1.05f, 1.0f, 1.0f, 1.0f},
    };
    switch (level)
    {
    case Level::Quiet: return Multiply(shape[static_cast<int>(period)], 0.85f);
    case Level::LivedIn: return shape[static_cast<int>(period)];
    case Level::Busy: return Multiply(shape[static_cast<int>(period)], 1.2f);
    default: return {};
    }
}

/// Share of each period at an hour. Night runs 20:30-04:30, day 07:30-17:30, with dawn and dusk blended between.
inline void PeriodWeights(float hour, float (&weights)[3])
{
    struct Key
    {
        float hour, night, dawnDusk, day;
    };
    static constexpr Key keys[]{
        {0, 1, 0, 0}, {4.5f, 1, 0, 0}, {6, 0, 1, 0}, {7.5f, 0, 0, 1},
        {17.5f, 0, 0, 1}, {19, 0, 1, 0}, {20.5f, 1, 0, 0}, {24, 1, 0, 0},
    };
    weights[0] = weights[1] = 0;
    weights[2] = 1;
    if (!std::isfinite(hour))
        return;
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
        weights[0] = a.night + (b.night - a.night) * t;
        weights[1] = a.dawnDusk + (b.dawnDusk - a.dawnDusk) * t;
        weights[2] = a.day + (b.day - a.day) * t;
        return;
    }
}

/// Condition presets: one level per area and per time of day.
struct Presets
{
    Level area[static_cast<int>(Area::Count)]{Level::LivedIn, Level::LivedIn, Level::LivedIn, Level::LivedIn,
                                              Level::LivedIn};
    Level period[static_cast<int>(Period::Count)]{Level::LivedIn, Level::LivedIn, Level::LivedIn};

    Level At(Area a) const { return area[static_cast<int>(a)]; }
    Level At(Period p) const { return period[static_cast<int>(p)]; }
};

/// Density for the time of day, blended between periods.
inline Mix TimeMix(float hour, const Presets& presets)
{
    float w[3];
    PeriodWeights(hour, w);
    Mix result{0, 0, 0, 0, 0};
    for (int i = 0; i < 3; ++i)
    {
        const Mix m = Multiply(PeriodMix(static_cast<Period>(i), presets.period[i]), w[i]);
        result = {result.people + m.people, result.road + m.road, result.air + m.air, result.sea + m.sea,
                  result.parked + m.parked};
    }
    return result;
}

inline Mix Max(Mix a, Mix b)
{
    return {std::max(a.people, b.people), std::max(a.road, b.road), std::max(a.air, b.air), std::max(a.sea, b.sea),
            std::max(a.parked, b.parked)};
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

inline float Distance(float x, float z, const Settlement& settlement)
{
    return std::hypot(x - settlement.x, z - settlement.z);
}

/// Classifies a world position by the nearest settlements.
/// <param name="water">True when no ground lies above sea level under the position.</param>
/// <param name="nearWater">True when a river, lake or the sea lies within reach of the position.</param>
inline Place PlaceAt(float x, float z, bool water, bool nearWater = false)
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
    if (water) return Place::Sea;
    return nearWater ? Place::Shore : Place::Rural;
}

/// Density for a place, climate and hour under the condition presets.
/// <remarks>The area preset scales the place and climate shape, the time presets scale the hour, and the area
/// level's floor keeps a minimum of life at every hour. A Stock area keeps the deployed density.</remarks>
inline Mix Density(Place place, Climate climate, float hour, const Presets& presets)
{
    const Level level = presets.At(AreaOf(place, climate));
    Mix area{};
    if (level != Level::Stock)
    {
        const bool built = place == Place::City || place == Place::Town;
        area = Combine(LevelScale(level), built ? PlaceMix(place) : Combine(PlaceMix(place), ClimateMix(climate)));
    }
    return Max(Combine(area, TimeMix(hour, presets)), LevelFloor(level));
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
    // Characters built from loaded models at once, across every spawn priority.
    int instances{};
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
    int instances{};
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

/// Boat spawn ring near the player, from JC4 ai/worldsim.aisystunec (sea 100-400 m).
/// <remarks>The deployed ring (300-600 m) puts boats on the open sea; a nearer ring reaches rivers and lakes.
/// The outer ring still widens to 600 m with speed.</remarks>
inline Ring NearBoats(Ring ring)
{
    ring.values[0] = 100;
    ring.values[1] = 200;
    ring.values[2] = 400;
    ring.values[3] = std::max(ring.values[3], 400.0f);
    return ring;
}

/// Computes the values to write for a density mix.
/// <param name="distance">Spawn distance as a factor of the deployed rings.</param>
/// <param name="distanceBoost">Extra spawn distance factor while prewarm is active.</param>
/// <param name="nearBoats">Use the near boat ring.</param>
/// <remarks>Counts grow with the square of the spawn distance, so a wider ring keeps the same density.</remarks>
inline Targets Compute(const Baseline& base, const Mix& mix, float distance, float distanceBoost, bool nearBoats)
{
    const float area = distance * distance;
    Targets t;
    t.people = Scale(base.people, mix.people * area, Limits::people);
    t.road = Scale(base.road, mix.road * area, Limits::road);
    t.sea = Scale(base.sea, mix.sea * area, Limits::sea);
    t.air = Scale(base.air, mix.air * area, Limits::air);
    t.parked = Scale(base.parked, mix.parked * area, Limits::parked);

    // Keep the heat reserve free. Moving road traffic is the most visible, so parked vehicles, aircraft and boats
    // give up their extra slots first.
    const int stockTotal = base.road + base.sea + base.air + base.parked;
    const int room = std::max(Limits::vehicles - Limits::vehicleReserve, stockTotal);
    const std::pair<int*, int> order[]{{&t.parked, base.parked}, {&t.air, base.air}, {&t.sea, base.sea},
                                       {&t.road, base.road}};
    for (const auto& [count, floor] : order)
        while (t.road + t.sea + t.air + t.parked > room && *count > floor)
            --*count;

    const float reach = distance * distanceBoost;
    t.peopleRing = ScaleRing(base.peopleRing, reach);
    t.roadRing = ScaleRing(base.roadRing, reach);
    t.seaRing = ScaleRing(nearBoats ? NearBoats(base.seaRing) : base.seaRing, reach);
    t.airRing = ScaleRing(base.airRing, reach);
    t.parkedMin = base.parkedMin * reach;
    t.parkedMax = base.parkedMax * reach;
    t.night = base.night;

    // JC2 caps ambient pedestrians at half the free character slots, and drivers share the same pool.
    const int vehicles = t.road + t.sea + t.air + t.parked;
    t.vehicles = std::clamp(vehicles + Limits::vehicleReserve, base.vehicles, std::max(Limits::vehicles, base.vehicles));
    t.characters = std::clamp(2 * t.people + t.road + t.sea + t.air + Limits::characterReserve, base.characters,
                              std::max(Limits::characters, base.characters));
    // The engine's character instance cap (35) sits below the deployed character cap, so it holds the character
    // list short of the cap whenever a city fills with pedestrians and drivers.
    t.instances = std::max(base.instances, t.characters);
    if (area == 1 && mix.people == 1 && mix.road == 1 && mix.air == 1 && mix.sea == 1 && mix.parked == 1)
    {
        t.vehicles = base.vehicles;
        t.characters = base.characters;
        t.instances = base.instances;
    }
    return t;
}

/// Extra spawn ring factor for aircraft, which are seen from further away than road traffic.
/// <remarks>JC4 air ring 300-750 m. JC3 civilian planes spawn out to 800 m.</remarks>
constexpr float distantAir = 1.5f;

inline void ExtendAir(Targets& t)
{
    t.airRing = ScaleRing(t.airRing, distantAir);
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

/// Share of the engine's outer spawn radius the despawn ranges reach past it.
constexpr float despawnMargin = 0.25f;

/// Raises the front and back despawn ranges past the spawn circle, so a spawn on its edge lives.
/// <param name="spawnRadius">The engine's current outer spawn radius, ring +0x40.</param>
/// <remarks>The engine despawns outside the smallest circle holding the spawn circle and the front and back span. With
/// both ranges at or inside the spawn radius that circle is the spawn circle itself.</remarks>
inline Ring Margin(Ring ring, float spawnRadius)
{
    const float reach = spawnRadius * (1 + despawnMargin);
    ring.values[4] = std::max(ring.values[4], reach);
    ring.values[5] = std::max(ring.values[5], reach);
    return ring;
}

/// Ambient vehicle budget of the vehicle model registry that lets the vehicle cap fill with its costliest loaded model.
/// <param name="deployed">Budget the game set.</param>
/// <param name="vehicleCap">Vehicle cap as written.</param>
/// <param name="costliest">Largest per-vehicle cost among loaded vehicle models.</param>
/// <remarks>The registry charges each built vehicle its model's cost and holds back ambient spawns past the budget.
/// Never below the deployed budget.</remarks>
inline int VehicleBudget(int deployed, int vehicleCap, int costliest)
{
    return std::max(deployed, vehicleCap * costliest);
}

constexpr float pi = 3.14159265f;
/// Walking and road speeds a new spawn leaves its spot at, in m/s.
constexpr float walkSpeed = 1.4f, driveSpeed = 14.0f;

/// Least distance between new pedestrians: half their even spacing over the spawn circle.
inline float PedestrianSpacing(float spawnRadius, int target)
{
    return target > 0 && spawnRadius > 0 ? 0.5f * std::sqrt(pi * spawnRadius * spawnRadius / target) : 0;
}

/// Least distance between new road vehicles: half their even spacing around the spawn circle.
inline float RoadSpacing(float spawnRadius, int target)
{
    return target > 0 && spawnRadius > 0 ? 0.5f * 2 * pi * spawnRadius / target : 0;
}

/// Recent spawn positions of one kind, for keeping new spawns apart.
struct SpawnSpacing
{
    static constexpr int capacity = 64;
    struct Spot
    {
        float x, z;
        double time;
    };
    Spot spots[capacity]{};
    int next{}, count{};

    void Add(float x, float z, double time)
    {
        spots[next] = {x, z, time};
        next = (next + 1) % capacity;
        count = std::min(count + 1, capacity);
    }

    /// Distance to the nearest spawn added at or after since, or -1 when there is none.
    float Nearest(float x, float z, double since) const
    {
        float nearest = -1;
        for (int i = 0; i < count; ++i)
            if (spots[i].time >= since)
            {
                const float d = std::hypot(spots[i].x - x, spots[i].z - z);
                if (nearest < 0 || d < nearest)
                    nearest = d;
            }
        return nearest;
    }

    /// True when a spawn landed within spacing of the point while it could still be walking or driving away.
    /// <param name="speed">How fast a new spawn leaves its spot; it holds the spacing for spacing / speed seconds.</param>
    bool Crowded(float x, float z, double now, float spacing, float speed) const
    {
        if (spacing <= 0 || speed <= 0)
            return false;
        const float d = Nearest(x, z, now - spacing / speed);
        return d >= 0 && d < spacing;
    }
};

/// Weighted selection among the road category's ready vehicle entries.
struct RoadVariety
{
    static constexpr int capacity = 8;
    static constexpr double cooldown = 20;
    struct Candidate
    {
        const void* entry;
        bool ready;
    };
    struct History
    {
        const void* entry;
        double lastSpawn, coolingUntil;
    };
    History entries[capacity]{};
    const void* recent[2]{};
    unsigned resets{};

    const void* Pick(const Candidate* candidates, int count, double now, double draw)
    {
        History previous[capacity];
        std::copy(std::begin(entries), std::end(entries), previous);
        std::fill(std::begin(entries), std::end(entries), History{});
        bool ready{}, outsideCooldown{};
        for (int i = 0; i < count; ++i)
        {
            if (!candidates[i].entry)
                continue;
            auto& entry = entries[i];
            entry = {candidates[i].entry, now - cooldown, 0};
            for (const auto& old : previous)
                if (old.entry == entry.entry)
                    entry = old;
            ready |= candidates[i].ready;
            outsideCooldown |= candidates[i].ready && entry.coolingUntil <= now;
        }
        if (!ready)
            return nullptr;
        if (!outsideCooldown)
        {
            for (auto& entry : entries)
                entry.coolingUntil = 0;
            ++resets;
        }

        double weights[capacity]{}, total{};
        for (int i = 0; i < count; ++i)
        {
            const auto& entry = entries[i];
            if (!entry.entry || !candidates[i].ready || entry.coolingUntil > now)
                continue;
            weights[i] = std::max(1.0, now - entry.lastSpawn);
            if (entry.entry == recent[0] || entry.entry == recent[1])
                weights[i] *= 0.25;
            total += weights[i];
        }
        double remaining = draw * total;
        for (int i = 0; i < count; ++i)
        {
            remaining -= weights[i];
            if (weights[i] > 0 && remaining < 0)
                return entries[i].entry;
        }
        return nullptr;
    }

    bool Contains(const void* candidate) const
    {
        for (const auto& entry : entries)
            if (entry.entry == candidate)
                return true;
        return false;
    }

    void Spawned(const void* candidate, double now)
    {
        for (auto& entry : entries)
            if (entry.entry == candidate)
            {
                entry.lastSpawn = now;
                entry.coolingUntil = now + cooldown;
                recent[1] = recent[0];
                recent[0] = candidate;
                return;
            }
    }
};

/// Frames between character phase updates for an ambient pedestrian at a distance from the camera.
/// <remarks>Always 1 within nearPhaseRange m. In view: 1 up to 60 m, then 2, 3 and 4 frames at 120 and 180 m. Out of
/// view: 2 up to 60 m, then 3, and 4 past 120 m.</remarks>
constexpr float nearPhaseRange = 25;

inline int PhaseInterval(float distance, bool inView)
{
    if (distance < nearPhaseRange)
        return 1;
    if (inView)
        return distance < 60 ? 1 : distance < 120 ? 2 : distance < 180 ? 3 : 4;
    return distance < 60 ? 2 : distance < 120 ? 3 : 4;
}

/// True on the frames a character updated every interval frames runs, spread over frames by its stagger value.
inline bool PhaseDue(unsigned frame, unsigned stagger, int interval)
{
    return (frame + stagger) % static_cast<unsigned>(interval) == 0;
}

/// Running Pearson correlation between two series.
struct Correlation
{
    double n{}, sx{}, sy{}, sxy{}, sxx{}, syy{};

    void Add(double x, double y)
    {
        n += 1;
        sx += x;
        sy += y;
        sxy += x * y;
        sxx += x * x;
        syy += y * y;
    }

    /// Correlation coefficient, 0 while either series is flat.
    double R() const
    {
        const double vx = n * sxx - sx * sx, vy = n * syy - sy * sy;
        return vx > 1e-12 && vy > 1e-12 ? (n * sxy - sx * sy) / std::sqrt(vx * vy) : 0;
    }

    double MeanX() const { return n > 0 ? sx / n : 0; }
};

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
