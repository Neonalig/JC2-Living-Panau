#include <Windows.h>
#include "JC2GameplayPatches.h"
#include "JC2Handlers.h"
#include "JC2Logging.h"
#include "JC2Settings.h"
#include "JC2Startup.h"
#include "Population.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <utility>

namespace
{
using namespace population;

BYTE* game{};
jc2::logging::Live logFile;
std::filesystem::path root;
jc2::LiveSettings liveSettings{"jc2.living-panau"};

// CSpawnManager is allocated once and held at 0x1191918. Its spawnsettings.bin block starts at +0x14
// (max_num_characters word at +0x78, max_num_vehicles word at +0x7A) and CWorldSim, the worldsim.bin
// owner, at +0xA00.
constexpr DWORD SpawnManagerVa = 0x1191918;
constexpr DWORD CharacterCap = 0x78, VehicleCap = 0x7A;
constexpr DWORD CharacterList = 0x264, VehicleList = 0x274;

// CWorldSim fields, filled by the worldsim.bin loader at 0x740F50.
constexpr DWORD NightFactor = 0x6C;     // float applied to every max_count inside the stock night window
constexpr DWORD ParkedMinSq = 0x70, ParkedMaxSq = 0x74, ParkedCount = 0x78;
constexpr DWORD ParkedLive = 0xA8;     // int[3]: parked vehicles per category
constexpr DWORD PeopleCount = 0xF8;    // pedestrian max_count
constexpr DWORD PeopleRing = 0x10C;    // xz flag then eight floats
constexpr DWORD Categories = 0x5E0;    // lave, seve, arve; 0x110 bytes each
constexpr DWORD CategorySize = 0x110;
constexpr DWORD CategoryCount = 0x4, CategoryLive = 0x14, CategoryRing = 0x70;
enum CategoryIndex { Road, Sea, Air };

// CWorldSim::Update (0x584440) spawns one batch per frame through these three calls.
constexpr DWORD VehicleSpawnVa = 0x7B8290, PeopleSpawnVa = 0x522A70, ParkedSpawnVa = 0x501330;
constexpr DWORD PeopleLiveVa = 0x604530;

constexpr DWORD PlayerManagerVa = 0x118FB24, CharacterTableVa = 0xEB881C;
constexpr DWORD ClimateMapVa = 0x1381AF8, ClimateAtVa = 0xA5EB50;
constexpr DWORD PhysicsWorldVa = 0x118FFF4, RayInitVa = 0x9ACCA0, RayCollectorVa = 0xEC2E18, RayCastVa = 0x9A9A50;
constexpr DWORD OceanVa = 0x11919C0, SeaLevelVa = 0xA8BBA0;
// Heat system: government heat at +0x30. World clock: hour of day as a float at +0x20.
constexpr DWORD HeatStateVa = 0x1191710, GovernmentHeat = 0x30, ClockVa = 0x1191154, ClockHour = 0x20;
// Camera world: active camera at +0x10, world matrix at +0x24, projection at +0xA4.
constexpr DWORD CameraWorldVa = 0x11919F4;
// CRoadSpawner::Spawn (0x79A200) reads the chosen road point from this call, then rejects points outside the ring.
constexpr DWORD RoadPointVa = 0x62D310;
// The pedestrian pass (0x522A70) places a smart object, local spawn area or fallback spawn, then drops the spawn
// when this check (called at 0x522E31) returns true for its position.
constexpr DWORD PedestrianCheckVa = 0x51FC00;
// World at +0x2C holds the environment; its weather object at +0x4CC holds precipitation at +0x204.
// 0xA40080 returns rain as intensity * (1 - snow share) and snow as intensity * snow share.
constexpr DWORD GameWorldVa = 0x1191C48, Environment = 0x2C, Weather = 0x4CC, Precipitation = 0x204;
constexpr DWORD PrecipitationIntensity = 0x48, PrecipitationSnow = 0x50;
// CWorldSim's ring update (0x5F08E0) derives circles after the eight ring values: outer spawn radius at +0x40,
// despawn radius at +0x50, both from the ring's xz flag.
constexpr DWORD RingSpawnRadius = 0x40, RingDespawnRadius = 0x50;

template<class T>
T At(DWORD va)
{
    return reinterpret_cast<T>(game + (va - 0x400000));
}

template<class T>
T& Field(BYTE* object, DWORD offset)
{
    return *reinterpret_cast<T*>(object + offset);
}

struct Vec
{
    float x{}, y{}, z{};
};

/// Saved settings. Read on the game thread only.
struct Options
{
    Preset preset{Preset::Lively};
    Levels custom{175, 150, 150, 200, 125};
    bool prewarm{true};
    bool biome{true};
    bool heat{true};
    bool dayCycle{true};
    bool weather{true};
    bool despawnBias{true};
    bool persistence{true};
    bool distantAirSea{true};
    int hiddenRange{300};
    int hiddenPedestrianRange{150};
} options;

struct World
{
    Baseline base;
    Targets written;
    bool captured{};
    Place place{Place::Rural};
    Climate climate{Climate::Other};
    Mix mix;
    Prewarm prewarm;
    Vec last{};
    bool hasLast{};
    LARGE_INTEGER frequency{}, previous{};
    ULONGLONG nextSurvey{}, nextReport{};
    unsigned bursts{};
    float speed{};
    int heatLevel{};
    float hour{-1};
    // Raw precipitation intensity and snow share, valid while hasWeather.
    float rain{}, snow{};
    bool hasWeather{};
    unsigned hidden{}, roadPoints{};
    unsigned hiddenPeople{}, peoplePoints{};
} world;

BYTE* SpawnManager()
{
    return *At<BYTE**>(SpawnManagerVa);
}

BYTE* CategoryAt(BYTE* sim, int index)
{
    return sim + Categories + index * CategorySize;
}

Ring& RingAt(BYTE* ring)
{
    // Skip the xz flag.
    return *reinterpret_cast<Ring*>(ring + 4);
}

const BYTE* LocalActor()
{
    const auto* manager = *At<const BYTE* const*>(PlayerManagerVa);
    const auto* player = manager ? *reinterpret_cast<const BYTE* const*>(manager + 0x3570) : nullptr;
    const auto* actor = player ? *reinterpret_cast<const BYTE* const*>(player + 0x48) : nullptr;
    return actor && *reinterpret_cast<const BYTE* const*>(actor) == At<const BYTE*>(CharacterTableVa) ? actor : nullptr;
}

bool PlayerPosition(Vec& position)
{
    const auto* actor = LocalActor();
    if (!actor)
        return false;
    std::memcpy(&position, actor + 0x18C, sizeof(position));
    return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z);
}

Climate ClimateAt(const Vec& position)
{
    const auto* map = *At<const BYTE* const*>(ClimateMapVa);
    if (!map)
        return Climate::Other;
    const auto band = (At<BYTE(__thiscall*)(const BYTE*, const float*)>(ClimateAtVa)(map, &position.x) >> 3) & 7;
    return band <= 3 ? static_cast<Climate>(band) : Climate::Other;
}

/// Returns true when a downward ray from 300 m above finds no ground above sea level.
bool OverWater(const BYTE* actor, const Vec& position)
{
    struct Hit
    {
        void* object{};
        Vec normal{};
        float fraction{1};
        BYTE details[0x1C]{};
    };
    auto* ocean = *At<void**>(OceanVa);
    auto* physics = *At<void**>(PhysicsWorldVa);
    if (!ocean || !physics)
        return false;
    const float sea = At<float(__thiscall*)(void*, const Vec*, const Vec*)>(SeaLevelVa)(ocean, &position, &position);
    alignas(16) BYTE collector[0xA0]{};
    At<void*(__thiscall*)(void*, void*, void*, void*)>(RayInitVa)(collector, nullptr, nullptr, nullptr);
    const void* table = At<const void*>(RayCollectorVa);
    std::memcpy(collector, &table, sizeof(table));
    constexpr float height = 300, length = 600;
    const Vec ray[]{{position.x, std::max(position.y, sea) + height, position.z}, {0, -1, 0}};
    Hit hit;
    const bool found = At<bool(__thiscall*)(void*, const Vec*, float, float, Hit*, void*, int, int, unsigned)>(RayCastVa)(
        physics, ray, 0, length, &hit, collector, 1, 1, *reinterpret_cast<const unsigned*>(actor + 0x30C));
    if (!found || !(hit.fraction >= 0 && hit.fraction < 1))
        return true;
    return ray[0].y - hit.fraction * length < sea + 0.5f;
}

void ReadOptions()
{
    const auto ini = jc2::SettingsFile(root, "jc2.living-panau");
    const auto read = [&](const wchar_t* key, int fallback, int low, int high) {
        const int value = static_cast<int>(GetPrivateProfileIntW(L"General", key, fallback, ini.c_str()));
        return value >= low && value <= high ? value : fallback;
    };
    options.preset = static_cast<Preset>(read(L"Preset", 1, 0, 3));
    options.custom = {read(L"Population", 175, 25, 300), read(L"Traffic", 150, 25, 300), read(L"AirSea", 150, 0, 300),
                      read(L"Parked", 200, 0, 400), read(L"Distance", 125, 75, 200)};
    options.prewarm = read(L"Prewarm", 1, 0, 1) != 0;
    options.biome = read(L"Biome", 1, 0, 1) != 0;
    options.heat = read(L"HeatScaling", 1, 0, 1) != 0;
    options.dayCycle = read(L"DayCycle", 1, 0, 1) != 0;
    options.weather = read(L"WeatherScaling", 1, 0, 1) != 0;
    options.despawnBias = read(L"DespawnBias", 1, 0, 1) != 0;
    options.persistence = read(L"Persistence", 1, 0, 1) != 0;
    options.distantAirSea = read(L"DistantAirSea", 1, 0, 1) != 0;
    options.hiddenRange = read(L"HiddenSpawnRange", 300, 0, 600);
    options.hiddenPedestrianRange = read(L"HiddenPedestrianRange", 150, 0, 300);
    logFile.Enable(jc2::logging::Enabled(ini.c_str(), L"General"));
    const auto levels = PresetLevels(options.preset, options.custom);
    constexpr const char* presets[]{"Stock", "Lively", "Busy", "Custom"};
    char line[480];
    std::snprintf(line, sizeof(line), "Applied saved settings: preset %s, population %d%%, traffic %d%%, air and sea %d%%, "
        "parked %d%%, spawn distance %d%%, prewarm %d, biome scaling %d, heat scaling %d, day cycle %d, weather scaling %d, "
        "despawn bias %d, persistence %d, distant air and sea %d, hidden spawn range %d m, hidden pedestrian range %d m.",
        presets[static_cast<int>(options.preset)], levels.population, levels.traffic, levels.airSea, levels.parked,
        levels.distance, options.prewarm, options.biome, options.heat, options.dayCycle, options.weather,
        options.despawnBias, options.persistence, options.distantAirSea, options.hiddenRange,
        options.hiddenPedestrianRange);
    logFile.Write(line);
}

Baseline Capture(BYTE* manager, BYTE* sim)
{
    Baseline base;
    base.people = Field<int>(sim, PeopleCount);
    base.road = Field<int>(CategoryAt(sim, Road), CategoryCount);
    base.sea = Field<int>(CategoryAt(sim, Sea), CategoryCount);
    base.air = Field<int>(CategoryAt(sim, Air), CategoryCount);
    base.parked = Field<int>(sim, ParkedCount);
    base.peopleRing = RingAt(sim + PeopleRing);
    base.roadRing = RingAt(CategoryAt(sim, Road) + CategoryRing);
    base.seaRing = RingAt(CategoryAt(sim, Sea) + CategoryRing);
    base.airRing = RingAt(CategoryAt(sim, Air) + CategoryRing);
    base.parkedMin = std::sqrt(Field<float>(sim, ParkedMinSq));
    base.parkedMax = std::sqrt(Field<float>(sim, ParkedMaxSq));
    base.characters = Field<WORD>(manager, CharacterCap);
    base.vehicles = Field<WORD>(manager, VehicleCap);
    base.night = Field<float>(sim, NightFactor);
    return base;
}

/// True when the engine still holds the values this mod wrote last, so the baseline is current.
bool StillWritten(BYTE* manager, BYTE* sim)
{
    const auto& w = world.written;
    return Field<int>(sim, PeopleCount) == w.people && Field<int>(CategoryAt(sim, Road), CategoryCount) == w.road + w.parked &&
        Field<int>(sim, ParkedCount) == w.parked && Field<WORD>(manager, CharacterCap) == w.characters &&
        Field<WORD>(manager, VehicleCap) == w.vehicles && Field<float>(sim, NightFactor) == w.night;
}

void Report(const char* prefix, const Baseline& b)
{
    char line[480];
    std::snprintf(line, sizeof(line), "%s: pedestrians %d, road %d, sea %d, air %d, parked %d, character cap %d, "
        "vehicle cap %d, pedestrian ring %.0f-%.0f m, road ring %.0f-%.0f m (despawn %.0f/%.0f m), parked %.0f-%.0f m, "
        "night factor %.2f.", prefix, b.people, b.road, b.sea, b.air, b.parked, b.characters, b.vehicles,
        b.peopleRing.values[0], b.peopleRing.values[3], b.roadRing.values[0], b.roadRing.values[3], b.roadRing.values[4],
        b.roadRing.values[5], b.parkedMin, b.parkedMax, b.night);
    logFile.Write(line);
}

void Write(BYTE* manager, BYTE* sim, const Targets& t)
{
    Field<int>(sim, PeopleCount) = t.people;
    // A category's max_count covers its parked and moving vehicles. Parked spawns cycle through all three.
    const int parkedShare = (t.parked + 2) / 3;
    Field<int>(CategoryAt(sim, Road), CategoryCount) = t.road + t.parked;
    Field<int>(CategoryAt(sim, Sea), CategoryCount) = t.sea + parkedShare;
    Field<int>(CategoryAt(sim, Air), CategoryCount) = t.air + parkedShare;
    Field<int>(sim, ParkedCount) = t.parked;
    RingAt(sim + PeopleRing) = t.peopleRing;
    RingAt(CategoryAt(sim, Road) + CategoryRing) = t.roadRing;
    RingAt(CategoryAt(sim, Sea) + CategoryRing) = t.seaRing;
    RingAt(CategoryAt(sim, Air) + CategoryRing) = t.airRing;
    Field<float>(sim, ParkedMinSq) = t.parkedMin * t.parkedMin;
    Field<float>(sim, ParkedMaxSq) = t.parkedMax * t.parkedMax;
    Field<WORD>(manager, CharacterCap) = static_cast<WORD>(t.characters);
    Field<WORD>(manager, VehicleCap) = static_cast<WORD>(t.vehicles);
    Field<float>(sim, NightFactor) = t.night;
    world.written = t;
}

int ListSize(BYTE* manager, DWORD offset)
{
    const auto begin = Field<DWORD>(manager, offset), end = Field<DWORD>(manager, offset + 4);
    return begin ? static_cast<int>((end - begin) / 4) : 0;
}

void Survey(const Vec& position)
{
    const auto* actor = LocalActor();
    const bool water = actor && OverWater(actor, position);
    world.place = PlaceAt(position.x, position.z, water);
    world.climate = ClimateAt(position);
    world.mix = options.biome ? Surroundings(world.place, world.climate) : Mix{};
}

int GovernmentHeatLevel()
{
    const auto* heat = *At<const BYTE* const*>(HeatStateVa);
    return heat ? HeatLevel(*reinterpret_cast<const float*>(heat + GovernmentHeat)) : 0;
}

/// Returns the hour of day, or -1 before the world clock exists.
float HourOfDay()
{
    const auto* clock = *At<const BYTE* const*>(ClockVa);
    if (!clock)
        return -1;
    const float hour = *reinterpret_cast<const float*>(clock + ClockHour);
    return hour >= 0 && hour <= 24 ? hour : -1;
}

/// Reads the precipitation intensity and snow share. Returns false before the weather object exists.
bool ReadWeather(float& intensity, float& snow)
{
    __try
    {
        const auto* gameWorld = *At<const BYTE* const*>(GameWorldVa);
        const auto* environment = gameWorld ? *reinterpret_cast<const BYTE* const*>(gameWorld + Environment) : nullptr;
        const auto* weather = environment ? *reinterpret_cast<const BYTE* const*>(environment + Weather) : nullptr;
        const auto* precipitation = weather ? *reinterpret_cast<const BYTE* const*>(weather + Precipitation) : nullptr;
        if (!precipitation)
            return false;
        intensity = *reinterpret_cast<const float*>(precipitation + PrecipitationIntensity);
        snow = *reinterpret_cast<const float*>(precipitation + PrecipitationSnow);
        return std::isfinite(intensity) && std::isfinite(snow);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

void LogCounts(BYTE* manager, BYTE* sim)
{
    const auto& t = world.written;
    const int people = At<int(__thiscall*)(BYTE*)>(PeopleLiveVa)(sim);
    const BYTE* roadRing = CategoryAt(sim, Road) + CategoryRing;
    char line[1024];
    std::snprintf(line, sizeof(line), "%s, %s, %.0f km/h, heat %d, hour %.1f, precipitation %.2f (snow share %.2f), "
        "prewarm %s (%u bursts). Targets: pedestrians %d, road %d, sea %d, air %d, parked %d, spawn ring x%.2f, road "
        "despawn %.0f/%.0f m, night factor %.2f. Road spawn radius %.0f m, despawn radius %.0f m. Hidden road spawns "
        "%u of %u, hidden pedestrian spawns %u of %u. Live: pedestrians %d, road %d+%d parked, sea %d+%d, air %d+%d, "
        "characters %d of %d, vehicles %d of %d.", PlaceName(world.place), ClimateName(world.climate),
        world.speed * 3.6f, world.heatLevel, world.hour, world.hasWeather ? world.rain : -1.0f, world.snow,
        world.prewarm.remaining > 0 ? "on" : "off", world.bursts, t.people, t.road, t.sea, t.air, t.parked,
        world.base.roadRing.values[3] > 0 ? t.roadRing.values[3] / world.base.roadRing.values[3] : 1.0f,
        t.roadRing.values[4], t.roadRing.values[5], t.night, *reinterpret_cast<const float*>(roadRing + RingSpawnRadius),
        *reinterpret_cast<const float*>(roadRing + RingDespawnRadius), world.hidden, world.roadPoints,
        world.hiddenPeople, world.peoplePoints, people,
        Field<int>(CategoryAt(sim, Road), CategoryLive), Field<int>(sim, ParkedLive),
        Field<int>(CategoryAt(sim, Sea), CategoryLive), Field<int>(sim, ParkedLive + 4),
        Field<int>(CategoryAt(sim, Air), CategoryLive), Field<int>(sim, ParkedLive + 8),
        ListSize(manager, CharacterList), t.characters, ListSize(manager, VehicleList), t.vehicles);
    logFile.Write(line);
}

/// Runs once per frame before the vehicle spawn pass. Returns the extra spawn passes for this frame.
int Tick(BYTE* sim)
{
    auto* manager = SpawnManager();
    if (!manager || manager + 0xA00 != sim)
        return 0;
    if (liveSettings.Changed())
    {
        ReadOptions();
        world.nextSurvey = 0;
    }

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if (!world.frequency.QuadPart)
        QueryPerformanceFrequency(&world.frequency);
    const float dt = world.previous.QuadPart ? static_cast<float>(now.QuadPart - world.previous.QuadPart) /
        static_cast<float>(world.frequency.QuadPart) : 0.0f;
    world.previous = now;

    // Keep the last known position through loading screens so fast travel and respawns count as jumps.
    Vec position;
    const bool located = PlayerPosition(position);
    float moved = 0;
    if (located && world.hasLast)
        moved = std::hypot(position.x - world.last.x, position.z - world.last.z);
    if (located)
    {
        world.last = position;
        world.hasLast = true;
    }
    const int passes = options.prewarm && located && dt > 0 ? world.prewarm.Update(moved, std::min(dt, 1.0f)) : 0;
    if (!options.prewarm)
        world.prewarm = {};

    // Smoothed ground speed for despawn bias. Jumps are not movement.
    if (located && dt > 0 && moved <= Prewarm::jumpDistance)
        world.speed += (moved / dt - world.speed) * std::min(dt, 1.0f);

    const auto tick = GetTickCount64();
    if (located && tick >= world.nextSurvey)
    {
        world.nextSurvey = tick + 1000;
        Survey(position);
    }
    world.heatLevel = options.heat ? GovernmentHeatLevel() : 0;
    world.hour = HourOfDay();
    world.hasWeather = ReadWeather(world.rain, world.snow);
    if (world.hasWeather && (world.rain < 0 || world.rain > 1 || world.snow < 0 || world.snow > 1))
    {
        static bool logged{};
        if (!std::exchange(logged, true))
        {
            char line[160];
            std::snprintf(line, sizeof(line), "Precipitation intensity %.3f or snow share %.3f is outside 0-1. Weather "
                "Scaling clamps both.", world.rain, world.snow);
            logFile.Write(line);
        }
    }

    const bool fresh = !world.captured || !StillWritten(manager, sim);
    if (fresh)
    {
        world.base = Capture(manager, sim);
        world.captured = true;
        Report("Read the deployed worldsim and spawnsettings values", world.base);
    }
    Mix mix = world.mix;
    if (options.heat)
        mix = Combine(mix, HeatMix(world.heatLevel));
    if (options.dayCycle && world.hour >= 0)
        mix = Combine(mix, DayMix(world.hour));
    if (options.weather && world.hasWeather)
        mix = Combine(mix, WeatherMix(world.rain, world.snow));
    auto t = Compute(world.base, PresetLevels(options.preset, options.custom), mix, world.prewarm.Boost());
    if (options.dayCycle)
        t.night = 1;
    if (options.distantAirSea)
        ExtendAirSea(t);
    for (auto* ring : {&t.peopleRing, &t.roadRing, &t.seaRing, &t.airRing})
        *ring = Despawn(*ring, world.speed, options.despawnBias, options.persistence);
    if (options.persistence && !fresh)
    {
        // Lose at most 5% of a range per second.
        constexpr float rate = 0.05f;
        const float step = std::min(dt, 1.0f);
        const auto& w = world.written;
        t.peopleRing = Settle(w.peopleRing, t.peopleRing, step, rate);
        t.roadRing = Settle(w.roadRing, t.roadRing, step, rate);
        t.seaRing = Settle(w.seaRing, t.seaRing, step, rate);
        t.airRing = Settle(w.airRing, t.airRing, step, rate);
        t.parkedMax = std::max(t.parkedMax, w.parkedMax * (1 - rate * step));
    }
    Write(manager, sim, t);

    if (logFile.Enabled() && tick >= world.nextReport)
    {
        world.nextReport = tick + 5000;
        LogCounts(manager, sim);
    }
    return passes;
}

int SafeTick(BYTE* sim)
{
    __try
    {
        return Tick(sim);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        static bool logged{};
        if (!std::exchange(logged, true))
            logFile.Write("Living Panau stopped a fault in its world update. Spawning continues with the values already written.");
        return 0;
    }
}

int extraPasses{};
/// True inside the ambient vehicle pass. Heat and mission spawns keep stock placement.
bool ambientPass{};

void __fastcall VehicleSpawn(BYTE* sim, void*)
{
    const jc2::HandlerScope handler("LivingPanau::Vehicles");
    extraPasses = SafeTick(sim);
    const auto spawn = At<void(__thiscall*)(BYTE*)>(VehicleSpawnVa);
    ambientPass = true;
    spawn(sim);
    for (int i = 0; i < extraPasses; ++i)
        spawn(sim);
    ambientPass = false;
    world.bursts += extraPasses ? 1 : 0;
}

void __fastcall PeopleSpawn(BYTE* sim, void*)
{
    const jc2::HandlerScope handler("LivingPanau::People");
    const auto spawn = At<void(__thiscall*)(BYTE*)>(PeopleSpawnVa);
    for (int i = 0; i <= extraPasses; ++i)
        spawn(sim);
}

void __fastcall ParkedSpawn(BYTE* sim, void*)
{
    const jc2::HandlerScope handler("LivingPanau::Parked");
    // Each pass tries one category in turn, so three passes cover road, sea and air.
    const auto spawn = At<void(__thiscall*)(BYTE*)>(ParkedSpawnVa);
    for (int i = 0; i <= extraPasses; ++i)
        spawn(sim);
}

/// Returns true when a road spawn point is close enough and inside the camera view to pop in visibly.
bool Visible(const float* point, float range)
{
    __try
    {
        const auto* cameras = *At<const BYTE* const*>(CameraWorldVa);
        const auto* camera = cameras ? *reinterpret_cast<const BYTE* const*>(cameras + 0x10) : nullptr;
        if (!camera)
            return false;
        float m[16], p[16];
        std::memcpy(m, camera + 0x24, sizeof(m));
        std::memcpy(p, camera + 0xA4, sizeof(p));
        if (!(p[0] > 0 && p[5] > 0 && std::fabs(std::fabs(p[11]) - 1) < 1e-3f))
            return false;
        View view{};
        for (int i = 0; i < 3; ++i)
        {
            view.right[i] = m[i];
            view.up[i] = m[4 + i];
            view.back[i] = m[8 + i];
            view.origin[i] = m[12 + i];
        }
        view.tanHalfWidth = 1 / p[0];
        view.tanHalfHeight = 1 / p[5];
        const float target[3]{point[0], point[1], point[2]};
        return std::isfinite(target[0]) && InView(view, target, range);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

/// A point the road spawner's ring test always rejects.
constexpr float rejectedPoint[3]{1e6f, 0, 1e6f};

const float* __cdecl PickRoadPoint(void* out, DWORD lane, void* segment, void* position, void* heading)
{
    const jc2::HandlerScope handler("LivingPanau::RoadPoint");
    const auto pick = At<const float*(__cdecl*)(void*, DWORD, void*, void*, void*)>(RoadPointVa);
    const float* point = pick(out, lane, segment, position, heading);
    ++world.roadPoints;
    if (!ambientPass)
        return point;
    if (options.hiddenRange > 0 && point && Visible(point, static_cast<float>(options.hiddenRange)))
    {
        ++world.hidden;
        return rejectedPoint;
    }
    return point;
}

/// Drops an ambient pedestrian spawn inside the camera view and the hidden pedestrian range.
/// <remarks>Covers smart object, local spawn area and fallback spawns alike. A dropped spawn is retried on a later
/// pass, as when the stock check rejects it.</remarks>
bool __fastcall CheckPedestrian(void* list, void*, float age, const float* position, float radius, int a, int b)
{
    const jc2::HandlerScope handler("LivingPanau::PedestrianCheck");
    const auto check = At<bool(__thiscall*)(void*, float, const float*, float, int, int)>(PedestrianCheckVa);
    if (check(list, age, position, radius, a, b))
        return true;
    ++world.peoplePoints;
    if (options.hiddenPedestrianRange > 0 && position &&
        Visible(position, static_cast<float>(options.hiddenPedestrianRange)))
    {
        ++world.hiddenPeople;
        return true;
    }
    return false;
}

jc2::Patch spawnPatch[]{
    {0x58457B, reinterpret_cast<void*>(&VehicleSpawn), 0xE8, {0xE8, 0x10, 0x3D, 0x23, 0x00}, 5},
    {0x584582, reinterpret_cast<void*>(&PeopleSpawn), 0xE8, {0xE8, 0xE9, 0xE4, 0xF9, 0xFF}, 5},
    {0x584589, reinterpret_cast<void*>(&ParkedSpawn), 0xE8, {0xE8, 0xA2, 0xCD, 0xF7, 0xFF}, 5},
    {0x79A52B, reinterpret_cast<void*>(&PickRoadPoint), 0xE8, {0xE8, 0xE0, 0x2D, 0xE9, 0xFF}, 5},
    {0x522E31, reinterpret_cast<void*>(&CheckPedestrian), 0xE8, {0xE8, 0xCA, 0xCD, 0xFF, 0xFF}, 5},
};

bool Supported(const IMAGE_NT_HEADERS32& nt)
{
    return nt.Signature == IMAGE_NT_SIGNATURE && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_I386 &&
        nt.FileHeader.TimeDateStamp == 0x4C1B5791 && nt.OptionalHeader.SizeOfImage == 0x10D2000;
}
}

extern "C" __declspec(dllexport) void __cdecl InitializeASI()
{
    static LONG initialized{};
    if (InterlockedExchange(&initialized, 1))
        return;
    wchar_t exe[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!length || length >= MAX_PATH)
        return;
    root = std::filesystem::path(exe).parent_path();
    const auto ini = jc2::SettingsFile(root, "jc2.living-panau");
    const auto image = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    const bool supported = dos && dos->e_magic == IMAGE_DOS_SIGNATURE &&
        Supported(*reinterpret_cast<const IMAGE_NT_HEADERS32*>(image + dos->e_lfanew));
    logFile.Begin((root / L"JC2LivingPanau.log").c_str(), jc2::logging::Enabled(ini.c_str(), L"General"));
    logFile.Write(!supported ? "Living Panau " MOD_VERSION " unsupported executable." : "Living Panau " MOD_VERSION " loaded.");
    if (!supported)
        return;
    game = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    jc2::QueueStartup("LivingPanau::Install", [] {
        jc2::HookTiming timing;
        const bool installed = jc2::WriteGameplayPatches(game, spawnPatch, true, timing);
        logFile.Write(installed ? "Installed the pedestrian, traffic, parked vehicle, road spawn point and pedestrian "
            "spawn check callbacks." :
            "World spawn call sites changed or could not be written. Kept stock spawning.");
        return installed;
    }, logFile.Enabled() ? logFile.Path() : nullptr);
}
