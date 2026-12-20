#include <Windows.h>
#include "JC2GameplayPatches.h"
#include "JC2Handlers.h"
#include "JC2Logging.h"
#include "JC2Settings.h"
#include "JC2Startup.h"
#include "Pads.h"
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
// CSpawnSet, the world-data spawner behind location vehicles: transform at +0x38, faction at +0x8C, enable and
// disable event lists at +0xD8 and +0xDC, flags at +0xA0 (1 enabled, 0x10 spawned). Its event handler (0x6115E0)
// matches an incoming event against each list through 0x4E5BE0, called at 0x6115F2 (disable) and 0x611642 (enable).
constexpr DWORD SpawnSetVtable = 0xEBB5BC, EventInListVa = 0x4E5BE0;
constexpr DWORD SpawnSetPosition = 0x68, SpawnSetFaction = 0x8C, SpawnSetFlags = 0xA0;
constexpr DWORD SpawnSetEnableList = 0xD8, SpawnSetDisableList = 0xDC;
// CSpawnSet enable and disable (0x7B8F10), called by its loader at 0x651AF4 with the enabled property. Its destructor
// body (0x522760) is called at 0x618CE6, 0x618CEE and from the deleting destructor at 0x8198C6.
constexpr DWORD SetEnabledVa = 0x7B8F10, SpawnSetDestroyVa = 0x522760;
// Map icons: the map at [0x1190C6C] holds icon lists at +0x28, +0x38 and +0x48. A location icon (vtable 0xEB9064)
// has its centre at +0x10, flags at +0x30 (0x10 completed), required targets at +0x60 and done at +0x62.
constexpr DWORD MapVa = 0x1190C6C, LocationIconVtable = 0xEB9064;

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
    bool behindCover{true};
    bool padHelicopters{true};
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
    // Spots in view the occlusion test found hidden, by category, and spots left untested this frame.
    unsigned coveredRoad{}, coveredPeople{}, rays{}, untested{};
    RayBudget budget;
    // Last occlusion test: distance to the spot top and to the first hit, -1 when clear.
    float sampleDistance{-1}, sampleHit{-1};
    unsigned spawnSetEvents{};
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

/// Casts a physics ray from start to length along a unit direction, ignoring the collision group.
/// <returns>The hit fraction of the cast span in [0, 1), or -1 without a hit.</returns>
float CastRay(const Vec& origin, const Vec& direction, float start, float length, unsigned group)
{
    struct Hit
    {
        void* object{};
        Vec normal{};
        float fraction{1};
        BYTE details[0x1C]{};
    };
    auto* physics = *At<void**>(PhysicsWorldVa);
    if (!physics)
        return -1;
    alignas(16) BYTE collector[0xA0]{};
    At<void*(__thiscall*)(void*, void*, void*, void*)>(RayInitVa)(collector, nullptr, nullptr, nullptr);
    const void* table = At<const void*>(RayCollectorVa);
    std::memcpy(collector, &table, sizeof(table));
    const Vec ray[]{origin, direction};
    Hit hit;
    const bool found = At<bool(__thiscall*)(void*, const Vec*, float, float, Hit*, void*, int, int, unsigned)>(RayCastVa)(
        physics, ray, start, length, &hit, collector, 1, 1, group);
    return found && hit.fraction >= 0 && hit.fraction < 1 ? hit.fraction : -1;
}

/// Returns true when a downward ray from 300 m above finds no ground above sea level.
bool OverWater(const BYTE* actor, const Vec& position)
{
    auto* ocean = *At<void**>(OceanVa);
    if (!ocean)
        return false;
    const float sea = At<float(__thiscall*)(void*, const Vec*, const Vec*)>(SeaLevelVa)(ocean, &position, &position);
    constexpr float height = 300, length = 600;
    const Vec top{position.x, std::max(position.y, sea) + height, position.z};
    const float fraction = CastRay(top, {0, -1, 0}, 0, length, *reinterpret_cast<const unsigned*>(actor + 0x30C));
    return fraction < 0 || top.y - fraction * length < sea + 0.5f;
}

/// A loaded spawn set on a military base helicopter pad.
struct LoadedPad
{
    BYTE* set;
    int pad;
    pads::Pad state;
    bool waiting;
};

/// Pad spawn sets between their load and destruction. Guarded by padLock.
LoadedPad loadedPads[64]{};
int loadedPadCount{};
SRWLOCK padLock = SRWLOCK_INIT;

/// Returns true when the location icon nearest a base centre shows the base completed.
bool BaseCompleted(float x, float z)
{
    const auto* map = *At<const BYTE* const*>(MapVa);
    if (!map)
        return false;
    const BYTE* nearest{};
    float best = 300;
    for (DWORD list = 0x28; list <= 0x48; list += 0x10)
    {
        const auto begin = *reinterpret_cast<const BYTE* const* const*>(map + list);
        const auto end = *reinterpret_cast<const BYTE* const* const*>(map + list + 4);
        if (!begin || end < begin || end - begin > 4096)
            continue;
        for (auto slot = begin; slot < end; ++slot)
        {
            const BYTE* icon = *slot;
            if (!icon || *reinterpret_cast<const BYTE* const*>(icon) != At<const BYTE*>(LocationIconVtable))
                continue;
            const float distance = std::hypot(*reinterpret_cast<const float*>(icon + 0x10) - x,
                                              *reinterpret_cast<const float*>(icon + 0x18) - z);
            if (distance < best)
            {
                best = distance;
                nearest = icon;
            }
        }
    }
    if (!nearest)
        return false;
    const auto total = *reinterpret_cast<const WORD*>(nearest + 0x60), done = *reinterpret_cast<const WORD*>(nearest + 0x62);
    return (*reinterpret_cast<const DWORD*>(nearest + 0x30) & 0x10) || (total && done >= total);
}

/// Gives a pad's spawn set to the pad's faction. Returns true when the faction changed.
bool GivePad(BYTE* set, const pads::PadHelicopter& pad)
{
    int& faction = Field<int>(set, SpawnSetFaction);
    if (faction == pad.faction)
        return false;
    faction = pad.faction;
    return true;
}

void LogPad(const char* what, const BYTE* set, const pads::PadHelicopter& pad)
{
    char line[256];
    std::snprintf(line, sizeof(line), "%s: pad helicopter set %p at %s (%.0f, %.0f, %.0f), faction %d, flags 0x%02X.",
        what, static_cast<const void*>(set), pad.base, pad.x, pad.y, pad.z,
        *reinterpret_cast<const int*>(set + SpawnSetFaction), set[SpawnSetFlags]);
    logFile.Write(line);
}

/// Records a spawn set as it loads when it sits on a known pad, and hands it to the faction if the base is completed.
void RegisterPad(BYTE* set)
{
    __try
    {
        if (*reinterpret_cast<const BYTE* const*>(set) != At<const BYTE*>(SpawnSetVtable))
            return;
        const auto* position = reinterpret_cast<const float*>(set + SpawnSetPosition);
        const int index = pads::FindPad(position[0], position[1], position[2]);
        if (index < 0)
            return;
        const auto& pad = pads::padHelicopters[index];
        AcquireSRWLockExclusive(&padLock);
        if (loadedPadCount < static_cast<int>(std::size(loadedPads)))
            loadedPads[loadedPadCount++] = {set, index, {}, false};
        ReleaseSRWLockExclusive(&padLock);
        const bool completed = BaseCompleted(pad.baseX, pad.baseZ);
        if (options.padHelicopters && completed)
            GivePad(set, pad);
        if (logFile.Enabled())
            LogPad(completed ? "Loaded at a completed base" : "Loaded", set, pad);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

void UnregisterPad(BYTE* set)
{
    AcquireSRWLockExclusive(&padLock);
    for (int i = 0; i < loadedPadCount; ++i)
    {
        if (loadedPads[i].set != set)
            continue;
        loadedPads[i] = loadedPads[--loadedPadCount];
        break;
    }
    ReleaseSRWLockExclusive(&padLock);
}

/// Returns the height of the first hit on a downward ray over a pad, or NaN.
float PadSurface(const pads::PadHelicopter& pad)
{
    constexpr float above = 20, length = 25;
    const float fraction = CastRay({pad.x, pad.y + above, pad.z}, {0, -1, 0}, 0, length, 0);
    return fraction < 0 ? std::nanf("") : pad.y + above - fraction * length;
}

/// Hands loaded pads at completed bases to their faction and re-enables pads the player left and came back to.
void UpdatePads(const Vec& player)
{
    if (!options.padHelicopters)
        return;
    AcquireSRWLockExclusive(&padLock);
    __try
    {
        for (int i = 0; i < loadedPadCount; ++i)
        {
            auto& loaded = loadedPads[i];
            const auto& pad = pads::padHelicopters[loaded.pad];
            if (!BaseCompleted(pad.baseX, pad.baseZ))
                continue;
            if (GivePad(loaded.set, pad) && logFile.Enabled())
                LogPad("Gave to the faction", loaded.set, pad);
            const bool enabled = (loaded.set[SpawnSetFlags] & 1) != 0;
            const float distance = std::hypot(player.x - pad.x, player.z - pad.z);
            bool occupied = false;
            float surface = std::nanf("");
            if (!enabled && loaded.state.away && distance <= pads::Pad::leaveDistance)
            {
                surface = PadSurface(pad);
                occupied = pads::Occupied(pad.y, surface);
            }
            switch (loaded.state.Step(enabled, distance, occupied))
            {
            case pads::Action::Respawn:
                At<void(__thiscall*)(BYTE*, bool)>(SetEnabledVa)(loaded.set, true);
                loaded.waiting = false;
                if (logFile.Enabled())
                    LogPad("Re-enabled", loaded.set, pad);
                break;
            case pads::Action::Wait:
                if (!std::exchange(loaded.waiting, true) && logFile.Enabled())
                {
                    char line[160];
                    std::snprintf(line, sizeof(line), "The pad at %s (%.0f, %.0f, %.0f) is occupied up to %.1f m. "
                        "Waiting for it to clear.", pad.base, pad.x, pad.y, pad.z, surface);
                    logFile.Write(line);
                }
                break;
            default:
                break;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        static bool logged{};
        if (!std::exchange(logged, true))
            logFile.Write("Living Panau stopped a fault while updating pad helicopters.");
    }
    ReleaseSRWLockExclusive(&padLock);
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
    options.behindCover = read(L"SpawnBehindCover", 1, 0, 1) != 0;
    options.padHelicopters = read(L"PadHelicopters", 1, 0, 1) != 0;
    logFile.Enable(jc2::logging::Enabled(ini.c_str(), L"General"));
    const auto levels = PresetLevels(options.preset, options.custom);
    constexpr const char* presets[]{"Stock", "Lively", "Busy", "Custom"};
    char line[512];
    std::snprintf(line, sizeof(line), "Applied saved settings: preset %s, population %d%%, traffic %d%%, air and sea %d%%, "
        "parked %d%%, spawn distance %d%%, prewarm %d, biome scaling %d, heat scaling %d, day cycle %d, weather scaling %d, "
        "despawn bias %d, persistence %d, distant air and sea %d, hidden spawn range %d m, hidden pedestrian range %d m, "
        "spawn behind cover %d, pad helicopters %d.",
        presets[static_cast<int>(options.preset)], levels.population, levels.traffic, levels.airSea, levels.parked,
        levels.distance, options.prewarm, options.biome, options.heat, options.dayCycle, options.weather,
        options.despawnBias, options.persistence, options.distantAirSea, options.hiddenRange,
        options.hiddenPedestrianRange, options.behindCover, options.padHelicopters);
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
    char line[1280];
    std::snprintf(line, sizeof(line), "%s, %s, %.0f km/h, heat %d, hour %.1f, precipitation %.2f (snow share %.2f), "
        "prewarm %s (%u bursts). Targets: pedestrians %d, road %d, sea %d, air %d, parked %d, spawn ring x%.2f, road "
        "despawn %.0f/%.0f m, night factor %.2f. Road spawn radius %.0f m, despawn radius %.0f m. Hidden road spawns "
        "%u of %u, hidden pedestrian spawns %u of %u. Behind cover: road %u, pedestrians %u, from %u rays, %u spots "
        "past the ray budget; last ray %.0f m, first hit %.0f m. Live: pedestrians %d, road %d+%d parked, sea %d+%d, "
        "air %d+%d, characters %d of %d, vehicles %d of %d.", PlaceName(world.place), ClimateName(world.climate),
        world.speed * 3.6f, world.heatLevel, world.hour, world.hasWeather ? world.rain : -1.0f, world.snow,
        world.prewarm.remaining > 0 ? "on" : "off", world.bursts, t.people, t.road, t.sea, t.air, t.parked,
        world.base.roadRing.values[3] > 0 ? t.roadRing.values[3] / world.base.roadRing.values[3] : 1.0f,
        t.roadRing.values[4], t.roadRing.values[5], t.night, *reinterpret_cast<const float*>(roadRing + RingSpawnRadius),
        *reinterpret_cast<const float*>(roadRing + RingDespawnRadius), world.hidden, world.roadPoints,
        world.hiddenPeople, world.peoplePoints, world.coveredRoad, world.coveredPeople, world.rays, world.untested,
        world.sampleDistance, world.sampleHit, people,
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

    world.budget.Reset();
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
        UpdatePads(position);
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


/// Hooked call sites, in spawnPatch order.
enum Site
{
    VehicleSite, PeopleSite, ParkedSite, RoadSite, PedestrianSite, DisableSite, EnableSite, LoadSite, DestroySite,
    EmbeddedDestroySite, OtherEmbeddedDestroySite, SiteCount
};

/// Stock callee of each hooked call, for tests and for sites no other mod hooks.
constexpr DWORD stockTarget[SiteCount]{VehicleSpawnVa, PeopleSpawnVa, ParkedSpawnVa, RoadPointVa, PedestrianCheckVa,
                                       EventInListVa, EventInListVa, SetEnabledVa, SpawnSetDestroyVa,
                                       SpawnSetDestroyVa, SpawnSetDestroyVa};
/// Callee each hook forwards to: the stock function, or another mod's hook found at the site.
DWORD next[SiteCount]{};

template<class T>
T Next(Site site)
{
    return reinterpret_cast<T>(next[site]);
}

int extraPasses{};
/// True inside the ambient vehicle pass. Heat and mission spawns keep stock placement.
bool ambientPass{};

void __fastcall VehicleSpawn(BYTE* sim, void*)
{
    const jc2::HandlerScope handler("LivingPanau::Vehicles");
    extraPasses = SafeTick(sim);
    const auto spawn = Next<void(__thiscall*)(BYTE*)>(VehicleSite);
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
    const auto spawn = Next<void(__thiscall*)(BYTE*)>(PeopleSite);
    for (int i = 0; i <= extraPasses; ++i)
        spawn(sim);
}

void __fastcall ParkedSpawn(BYTE* sim, void*)
{
    const jc2::HandlerScope handler("LivingPanau::Parked");
    // Each pass tries one category in turn, so three passes cover road, sea and air.
    const auto spawn = Next<void(__thiscall*)(BYTE*)>(ParkedSite);
    for (int i = 0; i <= extraPasses; ++i)
        spawn(sim);
}

/// Reads the active camera. Returns false without a perspective camera.
bool ReadView(View& view)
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
    for (int i = 0; i < 3; ++i)
    {
        view.right[i] = m[i];
        view.up[i] = m[4 + i];
        view.back[i] = m[8 + i];
        view.origin[i] = m[12 + i];
    }
    view.tanHalfWidth = 1 / p[0];
    view.tanHalfHeight = 1 / p[5];
    return true;
}

/// Returns true when geometry blocks the camera's line of sight to the top of a spawn.
/// <remarks>Spots past this frame's ray budget count as visible, so they are retried on a later pass.</remarks>
bool Covered(const View& view, const float (&point)[3], float height)
{
    SightLine line;
    if (!MakeSightLine(view.origin, point, height, line))
        return false;
    if (!world.budget.Take())
    {
        ++world.untested;
        return false;
    }
    ++world.rays;
    const auto* actor = LocalActor();
    const unsigned group = actor ? *reinterpret_cast<const unsigned*>(actor + 0x30C) : 0;
    const float fraction = CastRay({line.origin[0], line.origin[1], line.origin[2]},
                                   {line.direction[0], line.direction[1], line.direction[2]}, line.start, line.length,
                                   group);
    world.sampleDistance = line.length;
    world.sampleHit = fraction < 0 ? -1 : line.start + (line.length - line.start) * fraction;
    return fraction >= 0;
}

/// Returns true when a spawn point is close enough and in plain view to pop in visibly.
/// <param name="height">Height of the spawn's top above the point, for the line of sight.</param>
/// <param name="covered">Counts spots in view that geometry hides.</param>
bool Visible(const float* point, float range, float height, unsigned& covered)
{
    __try
    {
        View view{};
        if (!ReadView(view))
            return false;
        const float target[3]{point[0], point[1], point[2]};
        if (!std::isfinite(target[0]) || !InView(view, target, range))
            return false;
        if (options.behindCover && Covered(view, target, height))
        {
            ++covered;
            return false;
        }
        return true;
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
    const auto pick = Next<const float*(__cdecl*)(void*, DWORD, void*, void*, void*)>(RoadSite);
    const float* point = pick(out, lane, segment, position, heading);
    ++world.roadPoints;
    if (!ambientPass)
        return point;
    if (options.hiddenRange > 0 && point &&
        Visible(point, static_cast<float>(options.hiddenRange), SightLine::vehicleHeight, world.coveredRoad))
    {
        ++world.hidden;
        return rejectedPoint;
    }
    return point;
}

/// Drops an ambient pedestrian spawn in plain view inside the hidden pedestrian range.
/// <remarks>Covers smart object, local spawn area and fallback spawns alike. A dropped spawn is retried on a later
/// pass, as when the stock check rejects it.</remarks>
bool __fastcall CheckPedestrian(void* list, void*, float age, const float* position, float radius, int a, int b)
{
    const jc2::HandlerScope handler("LivingPanau::PedestrianCheck");
    const auto check = Next<bool(__thiscall*)(void*, float, const float*, float, int, int)>(PedestrianSite);
    if (check(list, age, position, radius, a, b))
        return true;
    ++world.peoplePoints;
    if (options.hiddenPedestrianRange > 0 && position &&
        Visible(position, static_cast<float>(options.hiddenPedestrianRange), SightLine::pedestrianHeight,
                world.coveredPeople))
    {
        ++world.hiddenPeople;
        return true;
    }
    return false;
}

/// Logs a spawn set that an event enables or disables.
void LogSpawnSetEvent(const BYTE* set, const void* event, bool enable)
{
    constexpr unsigned limit = 400;
    __try
    {
        if (*reinterpret_cast<const BYTE* const*>(set) != At<const BYTE*>(SpawnSetVtable) || world.spawnSetEvents >= limit)
            return;
        const auto* position = reinterpret_cast<const float*>(set + SpawnSetPosition);
        char line[256];
        std::snprintf(line, sizeof(line), "Spawn set %p at (%.0f, %.0f, %.0f), faction %d, flags 0x%02X: %s by event %p.",
            static_cast<const void*>(set), position[0], position[1], position[2], *reinterpret_cast<const int*>(set + SpawnSetFaction), set[SpawnSetFlags], enable ? "enabled" : "disabled", event);
        logFile.Write(line);
        if (++world.spawnSetEvents == limit)
            logFile.Write("Reached the spawn set event log limit for this session.");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

bool __cdecl MatchDisableEvent(const void* event, void** list)
{
    const bool match = Next<bool(__cdecl*)(const void*, void**)>(DisableSite)(event, list);
    if (match && logFile.Enabled())
        LogSpawnSetEvent(reinterpret_cast<const BYTE*>(list) - SpawnSetDisableList, event, false);
    return match;
}

bool __cdecl MatchEnableEvent(const void* event, void** list)
{
    const bool match = Next<bool(__cdecl*)(const void*, void**)>(EnableSite)(event, list);
    if (match && logFile.Enabled())
        LogSpawnSetEvent(reinterpret_cast<const BYTE*>(list) - SpawnSetEnableList, event, true);
    return match;
}

/// Registers pad spawn sets as their loader enables them.
void __fastcall LoadSpawnSet(BYTE* set, void*, bool enable)
{
    const jc2::HandlerScope handler("LivingPanau::SpawnSetLoad");
    RegisterPad(set);
    Next<void(__thiscall*)(BYTE*, bool)>(LoadSite)(set, enable);
}

/// Drops a spawn set from the pad registry before it is destroyed.
template<Site site>
void __fastcall DestroySpawnSet(BYTE* set, void*)
{
    const jc2::HandlerScope handler("LivingPanau::SpawnSetDestroy");
    UnregisterPad(set);
    Next<void(__thiscall*)(BYTE*)>(site)(set);
}

jc2::Patch spawnPatch[]{
    {0x58457B, reinterpret_cast<void*>(&VehicleSpawn), 0xE8, {}, 5},
    {0x584582, reinterpret_cast<void*>(&PeopleSpawn), 0xE8, {}, 5},
    {0x584589, reinterpret_cast<void*>(&ParkedSpawn), 0xE8, {}, 5},
    {0x79A52B, reinterpret_cast<void*>(&PickRoadPoint), 0xE8, {}, 5},
    {0x522E31, reinterpret_cast<void*>(&CheckPedestrian), 0xE8, {}, 5},
    {0x6115F2, reinterpret_cast<void*>(&MatchDisableEvent), 0xE8, {}, 5},
    {0x611642, reinterpret_cast<void*>(&MatchEnableEvent), 0xE8, {}, 5},
    {0x651AF4, reinterpret_cast<void*>(&LoadSpawnSet), 0xE8, {}, 5},
    {0x8198C6, reinterpret_cast<void*>(&DestroySpawnSet<DestroySite>), 0xE8, {}, 5},
    {0x618CE6, reinterpret_cast<void*>(&DestroySpawnSet<EmbeddedDestroySite>), 0xE8, {}, 5},
    {0x618CEE, reinterpret_cast<void*>(&DestroySpawnSet<OtherEmbeddedDestroySite>), 0xE8, {}, 5},
};
static_assert(std::size(spawnPatch) == SiteCount);

/// Points each hook at the callee its site calls now, so a hook another mod placed first keeps running.
void ChainSites()
{
    for (int site = 0; site < SiteCount; ++site)
    {
        auto& patch = spawnPatch[site];
        const BYTE* bytes = At<const BYTE*>(patch.va);
        std::memcpy(patch.expected.data(), bytes, patch.size);
        DWORD target = stockTarget[site];
        if (bytes[0] == 0xE8)
        {
            DWORD displacement{};
            std::memcpy(&displacement, bytes + 1, sizeof(displacement));
            target = patch.va + 5 + displacement;
        }
        if (target == reinterpret_cast<DWORD>(patch.redirect) && next[site])
            continue;
        if (target != stockTarget[site])
        {
            char line[160];
            std::snprintf(line, sizeof(line), "Call site 0x%06lX already calls 0x%08lX instead of 0x%06lX. Chained to it.",
                          patch.va, target, stockTarget[site]);
            logFile.Write(line);
        }
        next[site] = reinterpret_cast<DWORD>(At<BYTE*>(target));
    }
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
    logFile.Begin((root / L"JC2LivingPanau.log").c_str(), jc2::logging::Enabled(ini.c_str(), L"General"));
    logFile.Write("Living Panau " MOD_VERSION " loaded.");
    game = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    jc2::QueueStartup("LivingPanau::Install", [] {
        ChainSites();
        jc2::HookTiming timing;
        const bool installed = jc2::WriteGameplayPatches(game, spawnPatch, true, timing);
        logFile.Write(installed ? "Installed the pedestrian, traffic, parked vehicle, road spawn point, pedestrian "
            "spawn check, spawn set event, spawn set load and spawn set destroy callbacks." :
            "Could not write the world spawn call sites. Kept stock spawning.");
        return installed;
    }, logFile.Enabled() ? logFile.Path() : nullptr);
}
