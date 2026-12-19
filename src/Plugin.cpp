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
    logFile.Enable(jc2::logging::Enabled(ini.c_str(), L"General"));
    const auto levels = PresetLevels(options.preset, options.custom);
    constexpr const char* presets[]{"Stock", "Lively", "Busy", "Custom"};
    char line[256];
    std::snprintf(line, sizeof(line), "Applied saved settings: preset %s, population %d%%, traffic %d%%, air and sea %d%%, "
        "parked %d%%, spawn distance %d%%, prewarm %d, biome scaling %d.", presets[static_cast<int>(options.preset)],
        levels.population, levels.traffic, levels.airSea, levels.parked, levels.distance, options.prewarm, options.biome);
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
    return base;
}

/// True when the engine still holds the values this mod wrote last, so the baseline is current.
bool StillWritten(BYTE* manager, BYTE* sim)
{
    const auto& w = world.written;
    return Field<int>(sim, PeopleCount) == w.people && Field<int>(CategoryAt(sim, Road), CategoryCount) == w.road + w.parked &&
        Field<int>(sim, ParkedCount) == w.parked && Field<WORD>(manager, CharacterCap) == w.characters &&
        Field<WORD>(manager, VehicleCap) == w.vehicles;
}

void Report(const char* prefix, const Baseline& b)
{
    char line[400];
    std::snprintf(line, sizeof(line), "%s: pedestrians %d, road %d, sea %d, air %d, parked %d, character cap %d, "
        "vehicle cap %d, pedestrian ring %.0f-%.0f m, road ring %.0f-%.0f m (despawn %.0f/%.0f m), parked %.0f-%.0f m.",
        prefix, b.people, b.road, b.sea, b.air, b.parked, b.characters, b.vehicles, b.peopleRing.values[0],
        b.peopleRing.values[3], b.roadRing.values[0], b.roadRing.values[3], b.roadRing.values[4], b.roadRing.values[5],
        b.parkedMin, b.parkedMax);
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

void LogCounts(BYTE* manager, BYTE* sim, float speed)
{
    const auto& t = world.written;
    const int people = At<int(__thiscall*)(BYTE*)>(PeopleLiveVa)(sim);
    char line[512];
    std::snprintf(line, sizeof(line), "%s, %s, %.0f km/h, prewarm %s (%u bursts). Targets: pedestrians %d, road %d, "
        "sea %d, air %d, parked %d, spawn ring x%.2f. Live: pedestrians %d, road %d+%d parked, sea %d+%d, air %d+%d, "
        "characters %d of %d, vehicles %d of %d.", PlaceName(world.place), ClimateName(world.climate), speed * 3.6f,
        world.prewarm.remaining > 0 ? "on" : "off", world.bursts, t.people, t.road, t.sea, t.air, t.parked,
        world.base.roadRing.values[3] > 0 ? t.roadRing.values[3] / world.base.roadRing.values[3] : 1.0f, people,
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
    const bool wasFast = world.prewarm.fast;
    const int passes = options.prewarm && located && dt > 0 ? world.prewarm.Update(moved, std::min(dt, 1.0f)) : 0;
    if (!options.prewarm)
        world.prewarm = {};

    const auto tick = GetTickCount64();
    const bool boostChanged = wasFast != world.prewarm.fast;
    if (located && tick >= world.nextSurvey)
    {
        world.nextSurvey = tick + 1000;
        Survey(position);
    }
    else if (!boostChanged && world.captured && StillWritten(manager, sim))
        return passes;

    if (!world.captured || !StillWritten(manager, sim))
    {
        world.base = Capture(manager, sim);
        world.captured = true;
        Report("Read the deployed worldsim and spawnsettings values", world.base);
    }
    const auto levels = PresetLevels(options.preset, options.custom);
    Write(manager, sim, Compute(world.base, levels, world.mix, world.prewarm.Boost()));

    if (logFile.Enabled() && tick >= world.nextReport)
    {
        world.nextReport = tick + 5000;
        LogCounts(manager, sim, dt > 0 ? moved / dt : 0);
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

void __fastcall VehicleSpawn(BYTE* sim, void*)
{
    const jc2::HandlerScope handler("LivingPanau::Vehicles");
    extraPasses = SafeTick(sim);
    const auto spawn = At<void(__thiscall*)(BYTE*)>(VehicleSpawnVa);
    spawn(sim);
    for (int i = 0; i < extraPasses; ++i)
        spawn(sim);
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

jc2::Patch spawnPatch[]{
    {0x58457B, reinterpret_cast<void*>(&VehicleSpawn), 0xE8, {0xE8, 0x10, 0x3D, 0x23, 0x00}, 5},
    {0x584582, reinterpret_cast<void*>(&PeopleSpawn), 0xE8, {0xE8, 0xE9, 0xE4, 0xF9, 0xFF}, 5},
    {0x584589, reinterpret_cast<void*>(&ParkedSpawn), 0xE8, {0xE8, 0xA2, 0xCD, 0xF7, 0xFF}, 5},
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
        logFile.Write(installed ? "Installed the pedestrian, traffic and parked vehicle spawn callbacks." :
            "World spawn call sites changed or could not be written. Kept stock spawning.");
        return installed;
    }, logFile.Enabled() ? logFile.Path() : nullptr);
}
