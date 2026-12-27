#include <Windows.h>
#include "JC2GameplayPatches.h"
#include "JC2Handlers.h"
#include "JC2Loading.h"
#include "JC2Logging.h"
#include "JC2Settings.h"
#include "JC2Startup.h"
#include "Pads.h"
#include "WorldData.h"
#include "FarTraffic.h"
#include "Garrisons.h"
#include "Lifetimes.h"
#include "Population.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <unordered_map>
#include <vector>
#include <limits>
#include <memory>
#include <random>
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
// CWorldSim::Update calls 0x74B040 (at 0x58448A) every frame, then spawns only while CWorldSim +8 is set, the manager's
// +0x248 is set and +0x24C is 0, and 0x510E80 finds no character cooldown (manager +0x118) or vehicle request timer
// (+0x130) running below priority 6. A failed character add sets a cooldown to manager +0x4C seconds; a failed vehicle
// request below priority 6 sets its timer to manager +0x5C seconds.
constexpr DWORD WorldFrameVa = 0x74B040, SimEnabled = 8, SpawningOn = 0x248, SpawningLocks = 0x24C,
                RequestWait = 0x5C;
constexpr DWORD PeopleLiveVa = 0x604530;
// Character manager. Its update runs the shared clip clocks, a task flush, two character phases and the shared pose
// jobs; its post update prepares each character for rendering. The shared pose set holds 6 clips (idle, walk, female
// walk, panic run, drive, player idle) of 5 clocks each, started 0.2 clip lengths apart.
constexpr DWORD CharacterManagerVa = 0x118FB24, ManagerCharacters = 0x10, SharedPoses = 0x120, SharedSlots = 0x14,
                SlotStride = 0x20, ClipStride = 0xA0, SlotClock = 8, SlotSource = 0x10, SlotPoses = 0x18,
                PoseJobs = 0x43C, PoseJobStride = 0x88, PoseThreadsVa = 0x12AAE28;
constexpr int SharedClips = 6, SharedVariants = 5;
// Character phase loop (0x705D40) filters: flags +0x358 bit 2 and +0x590 bit 5 set, +0x35C bit 0 clear, game state 3.
// It runs the update component at +0xA70, vtable slot 4 (dt, phase, character).
constexpr DWORD PhaseFlags = 0x358, PhaseActive = 0x590, PhaseSkip = 0x35C, PhaseComponent = 0xA70,
                GameStateVa = 0x11958C4, CharacterInterface0 = 0xF0;
// Ambient spawn gate: false while a failed character add (type 0) or vehicle request (type 1) below a priority waits.
constexpr DWORD SpawnGateVa = 0x510E80;
// Later walk-up checks inside 0x5D7860: recent use of a worldsim smart object (exit time +0x16C against the action
// cooldown), two approach checks, the reservation and the start.
constexpr DWORD RecentUseVa = 0x81F9F0, ApproachFirstVa = 0x89AAC0, ApproachSecondVa = 0x8DA700, ReserveVa = 0x8290F0;
/// Seconds after a character leaves a smart object before a walker may take it.
constexpr float walkUpCooldown = 3;
constexpr DWORD ClipClocksVa = 0x87C7F0, TaskFlushVa = 0x873940, CharacterPhaseVa = 0x705D40, PoseJobsVa = 0x8ADEE0,
                PostUpdateVa = 0x52D430;

constexpr DWORD PlayerManagerVa = 0x118FB24, CharacterTableVa = 0xEB881C;
// Vehicle world position, model hash, and the class tables of the two boat kinds, cars and motorbikes.
constexpr DWORD VehiclePosition = 0x318, VehicleModel = 0x414, BoatTableVa = 0xEC00DC, SeaTableVa = 0xEBFC7C;
constexpr DWORD CarTableVa = 0xEBFF64, MotorBikeTableVa = 0xEBFB04;
// The other CVehicle classes: land vehicle, helicopter and aeroplane.
constexpr DWORD LandTableVa = 0xEBF98C, HelicopterTableVa = 0xEBF804, AirPlaneTableVa = 0xEBFDDC;
// The spawn manager's character and vehicle lists hold spawn records, not objects. A record keeps a weak reference to
// its object's game object interface at +8, which sits 4 bytes into the object (0x83F650 casts it back).
constexpr DWORD RecordObject = 8, ObjectInterface = 4;
// CWorldSim's pedestrian pool at +0x910: entries of {pedestrian, control} from +0xC to +0x10. A pooled pedestrian
// holds its spawn kind at +0x30 and an in-use byte at +0x38. 0x76A2A0 reuses an idle one of the same kind when the
// pool is at the pedestrian max_count, else builds one from a loaded character resource; both can fail.
constexpr DWORD PedestrianPool = 0x910, PoolBegin = 0xC, PoolEnd = 0x10, PooledInUse = 0x38;
// The ambient pedestrian create (0x76A2A0, called at 0x522E59) and road vehicle create (0x84C4C0, called at 0x79AC1D).
constexpr DWORD PedestrianCreateVa = 0x76A2A0, VehicleCreateVa = 0x84C4C0;
// Camera manager: override camera at +0xC, else the active camera at +0x10. A camera keeps its vertical field of view
// in radians at +0x618.
constexpr DWORD CameraOverride = 0xC, CameraActive = 0x10, CameraFieldOfView = 0x618;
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
// The pass hands that check CWorldSim +0x54 (seconds) and +0x58 (metres): a spot within the radius of an entry of the
// same kind added to the list at [0x1190414] within that age fails.
constexpr DWORD StockCheckAge = 0x54, StockCheckRadius = 0x58;
// World at +0x2C holds the environment; its weather object at +0x4CC holds precipitation at +0x204.
// 0xA40080 returns rain as intensity * (1 - snow share) and snow as intensity * snow share.
constexpr DWORD GameWorldVa = 0x1191C48, Environment = 0x2C, Weather = 0x4CC, Precipitation = 0x204;
constexpr DWORD PrecipitationIntensity = 0x48, PrecipitationSnow = 0x50;
// CWorldSim's ring update (0x5F08E0) derives circles after the eight ring values: outer spawn radius at +0x40,
// despawn circle centre at +0x44 and radius at +0x50, all from the ring's xz flag.
constexpr DWORD RingSpawnRadius = 0x40, RingDespawnCentre = 0x44, RingDespawnRadius = 0x50;
// CWorldSim's despawn functors at +0x978 to +0x984, built at 0x528C00 with table 0xE57C28. The table's call slot
// (0x6A4340) calls the member at +4 on the simulation at +0xC with the object, a range scale, the object's position,
// three more arguments and the despawn reason out (0 out of range). +0x978 checks pooled pedestrians (0x75A8A0),
// +0x980 road traffic (0x7389B0). Each despawns outside its ring's despawn circle.
constexpr DWORD DespawnFunctorTable = 0xE57C28, DespawnInvokeVa = 0x6A4340, FunctorSimulation = 0xC;
constexpr DWORD PedestrianDespawn = 0x978, RoadDespawn = 0x980;
// Spawn manager cooldowns: six floats at +0x118. A failed character add (0x753390) sets one to the duration at +0x4C,
// and the pedestrian and vehicle passes skip while any is above zero.
constexpr DWORD SpawnCooldowns = 0x118, CooldownDuration = 0x4C;
// Pedestrian pass limits (0x522A70): the night window test, the camera's spawn zone (0x65CE80, cap at +0x30), and the
// free character room from the characters in use (0x7E2F70 on manager +0x16AC) and reserved (0x6ED730).
constexpr DWORD NightWindowVa = 0x5B5CA0, SpawnZoneVa = 0x65CE80, ZoneCap = 0x30;
constexpr DWORD CharactersUsedVa = 0x7E2F70, CharacterRegistry = 0x16AC, CharactersReservedVa = 0x6ED730;
// Character list records and pooled pedestrians both hold an AI agent (NAITeam::CAIAgent), whose character is at
// +0x3C.
constexpr DWORD AgentTableVa = 0xEBB4D4, AgentCharacter = 0x3C;
// The pedestrian pass (0x522A70) and vehicle pass (0x7B8290) pick a spawner whose character can be built now through
// 0x68A850. The pedestrian pass then looks for a spot at a smart object (0x5EC0D0 on sim +0x918), in a local spawn
// area (0x6A30A0 on sim +0x928) or beside a road (0x71E580).
constexpr DWORD SpawnerReadyVa = 0x68A850, SmartObjectVa = 0x5EC0D0, SpawnAreaVa = 0x6A30A0, RoadsideVa = 0x71E580;
// A spawner holds its character model at +0x38. CWorldSim keeps up to 8 spawners at +0x184 (count +0x1A4), adds one a
// frame (0x5FAFB0) from the candidates of the camera's region (vector at +0x9C) and drops them all when the region at
// +0x90 and +0x94 changes (0x6FE4F0). A spawner is ready when its model is loaded and 0x753390 can add a character.
constexpr DWORD SpawnerModel = 0x38, SpawnerCount = 0x1A4, SpawnerCandidates = 0x9C,
                SpawnerRegion = 0x90;
// The character model registry at manager +0x16AC: slot count +0, instance memory budget +4, the slot loading now
// +0x14 (one load at a time, 0x6C62A0), slots +0x18. A 0x70-byte slot holds its state at +4 (0 queued, 1 loading,
// 2 loaded, 3 loaded but unrequested), model at +8, characters built from it per priority at +0x28 (seven ints) and
// the priorities requesting it at +0x6C. 0x556F70 adds a character only while the instance memory (0x5ED290) plus
// the model's cost (0x7F4F00) fits the budget and fewer characters than the int at 0x106D934 (35) exist.
constexpr DWORD RegistryBudget = 4, RegistryLoading = 0x14, RegistrySlots = 0x18, SlotSize = 0x70, SlotState = 4,
                SlotModel = 8;
constexpr DWORD InstanceCapVa = 0x106D934, InstanceMemoryVa = 0x5ED290, InstanceCostVa = 0x7F4F00;
// The pedestrian create (0x76A2A0) tests a smart object spot with 0x61AD20 (test 11, a cached physics overlap) while
// the byte at 0x106EA34 is set, and returns nothing when it is blocked. The smart object finder holds 0x20-byte
// entries at +4 to +8 (object reference at +0, last use at +0x18) and skips one used in the last [0x106E96C] ms of
// the clock at [0x118FD24] + 4 (0x4E27F0).
constexpr DWORD SmartObjectTestVa = 0x61AD20, SmartObjectsTestedVa = 0x106EA34, SmartEntryUsed = 0x18;
// CWorldSim keeps the smart object finder at +0x918; an entry marks its spot in use at +0x14.
constexpr DWORD SmartObjectFinder = 0x918, SmartEntryInUse = 0x14, SmartEntryPosition = 8;
// Distance from the camera beyond which a pedestrian may appear at a smart object in plain view.
constexpr float SmartInViewRange = 60;
constexpr DWORD GameClockVa = 0x118FD24, GameClockMsVa = 0x4E27F0;
// The roadside search (0x71E580) gathers road segments of the road types listed at CWorldSim +0x1C0 (count, at most
// four, types from +0x1C4; worldsim.bin people section) inside the pedestrian ring, keeping their count at +0x1DC.
// A segment needs a pedestrian navigation lane (0x893000, called at 0x71E6E4) and room beside the road (0x6A9700,
// called at 0x71E759). Road type 0 is the open road network, 8 the city street splines.
constexpr DWORD RoadTypeCount = 0x1C0, RoadTypes = 0x1C4, RoadSegmentsFound = 0x1DC, MaxRoadTypes = 4;
constexpr DWORD RoadLaneVa = 0x893000, RoadRoomVa = 0x6A9700, RoadTypeNameVa = 0x905EF0;
// CSpawnSet, the world-data spawner behind location vehicles: transform at +0x38, faction at +0x8C, enable and
// disable event lists at +0xD8 and +0xDC, flags at +0xA0 (1 enabled, 0x10 spawned). Its event handler (0x6115E0)
// matches an incoming event against each list through 0x4E5BE0, called at 0x6115F2 (disable) and 0x611642 (enable).
constexpr DWORD SpawnSetVtable = 0xEBB5BC, EventInListVa = 0x4E5BE0;
constexpr DWORD SpawnSetPosition = 0x68, SpawnSetFaction = 0x8C, SpawnSetFlags = 0xA0;
constexpr DWORD SpawnSetEnableList = 0xD8, SpawnSetDisableList = 0xDC;
// CSpawnSet enable and disable (0x7B8F10), called by its loader at 0x651AF4 with the enabled property. Its destructor
// body (0x522760) is called at 0x618CE6, 0x618CEE and from the deleting destructor at 0x8198C6.
constexpr DWORD SetEnabledVa = 0x7B8F10, SpawnSetDestroyVa = 0x522760;
// CTeamComponent (vtable 0xEBBA14) is built by the spawn set loader with the set's context at +4 and the set at +8.
// Contexts 3 and 4 mark location sets, lower ones mission sets. Its loader (0x5F84A0) looks the team file up among the
// loaded team resources (0x69AA20, called at 0x5F857C) and keeps the team 12 bytes below the handle it passes. The
// faction is at +0x54 and bit 0 of +0x50 marks a squad dressed in its faction's soldier models. The loader ends by
// listing the member models (0x659840, called at 0x5F9D0F). Spawning a team adds its characters through 0x753390,
// under the character and instance caps.
constexpr DWORD TeamVtable = 0xEBBA14, TeamContext = 4, TeamSet = 8, TeamFlags = 0x50, TeamFaction = 0x54,
                TeamLoaderFrame = 0xC;
constexpr DWORD FindTeamVa = 0x69AA20, TeamModelsVa = 0x659840;
// A civilian smart object trigger (vtable 0xF0AC00) builds its phantom box in its loader (0x85F0B0) through 0x98DEE0,
// called at 0x85F2D0 on the shape at +0x68 with the half-extents (Y up). A character entering the box is offered the
// trigger's CEnterCivilianSOAction (vtable 0xEC3944). Slot 4 (0x5D7860) takes the character's +0xF0 interface and
// starts the use when the character has a civilian controller (+0x9C8), the action's cooldown (+0x124) and chance
// (+0x120) pass, and the character is in front of the object, facing it. The chance is drawn last: a walker that
// fails it is remembered by its controller (slot 0xBC) and refused the action (slot 0xC0) on later offers.
// The offer's early checks, in order: the character (0x59FDE0 true), not busy (0x6962E0 zero), the controller's slot
// 0xC8 true, the owner 8 bytes before the controller not blocking (0x8CA5E0 false), and the controller's slot 0xC0
// false for the action.
constexpr DWORD CivilianTriggerVtable = 0xF0AC00, TriggerShape = 0x68, TriggerBoxVa = 0x98DEE0,
                EnterOfferSlot = 0xEC3954, EnterOfferVa = 0x5D7860, EnterChance = 0x120, EnterCooldown = 0x124,
                CharacterInterface = 0xF0, CharacterController = 0x9C8;
constexpr DWORD WalkerAbleVa = 0x59FDE0, WalkerBusyVa = 0x6962E0, OwnerBlocksVa = 0x8CA5E0, ControllerMayUse = 0xC8,
                ControllerDeclined = 0xC0;
// Map icons: the map at [0x1190C6C] holds icon lists at +0x28, +0x38 and +0x48. A location icon (vtable 0xEB9064)
// has its centre at +0x10, flags at +0x30 (0x10 completed), required targets at +0x60 and done at +0x62.
constexpr DWORD MapVa = 0x1190C6C, LocationIconVtable = 0xEB9064;
// The vehicle pass (0x7B8290) walks a category's vehicle entries (eight pointers at +0x30, count +0x50) and, for each
// entry whose model 0x735530 can add now (called at 0x7B8413) and whose respawn timer at +0x50 has run out (0x4869D0,
// called at 0x7B8423), asks each of its spawners (pointers at +0xFC, count +0xF8) to spawn one. An entry waits its
// respawn delay at +0x48 (seconds) after each spawn.
constexpr DWORD CategoryEntries = 0x30, CategoryEntryCount = 0x50, CategorySpawners = 0xFC, CategorySpawnerCount = 0xF8;
constexpr DWORD EntryDelay = 0x48, EntryTimer = 0x50, MaxEntries = RoadVariety::capacity, MaxCategorySpawners = 5;
constexpr DWORD VehicleEntryReadyVa = 0x735530, EntryTimerVa = 0x4869D0;
// CRoadSpawner (vtable 0xE3427C) lists up to 32 road segments at +0x30 (0x20 bytes, segment key first; count +0x28).
// Spawn (0x79A200) starts with 0x590810 (called at 0x79A251), checks its driver spawner (0x68A850 at 0x79A262), picks
// a random segment outside its recent ring, looks it up (0x8BDE30 at 0x79A43D), takes its lane (0x893000 at 0x79A463)
// and checks the vehicle fits (0x5CA1E0 at 0x79A49D). The recent ring at +0x438 holds 16 entries of 0x10 bytes (segment
// key, seconds left at +8); each spawn holds its segment there for the reuse delay at +0x24.
constexpr DWORD RoadSpawnerVtable = 0xE3427C, RoadSegmentCount = 0x28, RoadSegments = 0x30, RoadSegmentSize = 0x20,
                MaxRoadSegments = 32, RoadReuseDelay = 0x24, RecentRing = 0x438, RecentSize = 0x10, RecentCount = 16,
                RecentLeft = 8;
constexpr DWORD RoadSpawnStartVa = 0x590810, RoadSegmentVa = 0x8BDE30, RoadFitVa = 0x5CA1E0;
// The vehicle model registry at manager +0x1720: slot count +0, slots +0x20 (0x58 bytes, state first, 2 loaded),
// memory used at +0x14 and +0x18 against the budgets at +8 and +0xC. 0x7FC350 finds a model's slot. A failed vehicle
// request below priority 6 holds back the lower priorities through the timers at manager +0x130; ambient traffic asks
// at priority 6 and also needs the vehicle list below the vehicle cap less one.
// A slot holds its model's two per-vehicle costs as words at +6 and +8 and its vehicles built per priority at +0x10
// (seven ints). 0x6280F0 sums cost times vehicles into the used amounts. 0x699700 (from 0x65A9D0) holds back a
// priority 6 vehicle whose cost would take either amount past its budget; other priorities pass.
constexpr DWORD VehicleRegistry = 0x1720, VehicleSlots = 0x20, VehicleSlotSize = 0x58, VehicleMemoryUsed = 0x14,
                VehicleMemoryBudget = 8, VehicleSlotCost = 6, VehicleRequestTimers = 0x130,
                FindVehicleModelVa = 0x7FC350;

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
    Presets presets;
    int distance{125};
    bool prewarm{true};
    bool heat{true};
    bool weather{true};
    bool despawnBias{true};
    bool persistence{true};
    bool distantAir{true};
    int hiddenRange{300};
    int hiddenPedestrianRange{150};
    bool behindCover{true};
    bool padHelicopters{true};
    Level locations{Level::LivedIn};
    // 0 Off, 1 Near, 2 Far.
    int farTraffic{};
} options;

struct World
{
    Baseline base;
    Targets written;
    bool captured{};
    Place place{Place::Rural};
    Climate climate{Climate::Other};
    bool nearWater{};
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
    ULONGLONG nextCensus{}, nextFarPlan{};
    // Road and pedestrian spot counters at the last census.
    unsigned censusRoadPoints{}, censusHidden{}, censusPeoplePoints{}, censusHiddenPeople{};
    // Spawn funnel: stock pedestrian position checks and their rejections, create calls and objects returned, view
    // reads that failed. Census logs each as a change since the last census.
    struct Funnel
    {
        unsigned peopleChecks, peopleRejected, peopleCreates, peopleCreated, roadCreates, roadCreated, viewChecks,
            viewMisses;
    } funnel{}, censusFunnel{};
    // Population resets: the player jumping, the clock jumping, fast or airborne play. Spawn ends before
    // unsettledUntil count as unsettled.
    ULONGLONG unsettledUntil{};
    float lastHour{-1}, height{};
    struct Resets
    {
        unsigned jumps, clockJumps, fastSeconds, airSeconds, unsettledSeconds;
    } resets{};
    // Spawn pass calls by the limit that held them.
    struct Gates
    {
        unsigned passes, cooldown, off, zone, room, target, noSpawner, open;
    } peopleGates{}, roadGates{};
    // Pedestrian pass limits at the last pass. zone is -1 outside a spawn zone.
    struct PeopleLimit
    {
        int target, zone, room, live;
    } peopleLimit{};
    // Set when a spawner was ready during the current pass.
    bool passReady{};
    // Set when the current pass found a smart object spot, which may be placed in view.
    bool smartSpot{};
    // Pedestrian spot searches by source and what each found, and pedestrian creates and results by spot kind:
    // roadside, smart object, spawn area.
    // Blocked smart object spots are passed over. Roadside misses split into no road segment of a listed type in the
    // ring, no pedestrian lane and no room beside the road.
    // Civilian smart object trigger boxes built and widened since the last census, and walk-up offers and uses
    // started.
    struct WalkUps
    {
        unsigned boxes, widened, offers, starts, walkers;
        // Offers refused by each early check, by the later checks (object free, cooldown, facing, chance), and checks
        // that faulted.
        unsigned noController, unable, busy, controllerRefused, ownerBlocked, declined, late, faults;
        // Later checks: object used recently, the two approach checks, and the final reservation.
        unsigned recentlyUsed, approachFirst, approachSecond, reserveFailed, shortened;
        // Chance and cooldown of the actions offered.
        float chanceLow, chanceHigh, cooldownLow, cooldownHigh;
        // Characters offered a smart object since the last census, for counting walkers.
        const BYTE* seen[64];
    } walkUps{};
    struct Sources
    {
        unsigned smartTries, smart, smartBlocked, smartNear, smartFar, areaTries, area, roadsideTries, roadside, noRoads,
            noLane, noRoom,
            creates[3], created[3];
    } sources{};
    // Spawner checks of both passes by the first thing that held the spawner back.
    struct Spawners
    {
        unsigned checks, ready, noModel, queued, loading, noSlot, listFull, instanceCap, instanceMemory, other;
    } spawners{};
    // Spawner list resets from region changes and character model loads finished, since the last census.
    unsigned regionResets{}, loadsDone{};
    int region[2]{-1, -1};
    bool loading{};
    // Road types listed for roadside pedestrians, as last logged.
    int roadTypes[MaxRoadTypes]{};
    int roadTypeCount{-1};
    bool addedRoads{};
    // Road vehicle pass checks by what held them back: vehicle entries, then road spawner Spawn calls.
    struct RoadChecks
    {
        unsigned entries, entryHeld, requestsHeld, noSlot, loading, listFull, memory, entryOther, cooling, tries,
            noSegments, allRecent, noDriver, segmentGone, noLane, tooShort;
    } roadChecks{};
    // Respawn and segment reuse delays as deployed and as written, by field.
    struct Delay
    {
        float* field;
        float stock, written;
        bool segment;
    };
    Delay delays[MaxEntries + MaxCategorySpawners]{};
    int delayCount{};
    // Vehicle model registry budgets as deployed and as written, and the costliest loaded model's costs.
    int budgetStock[2]{}, budgetWritten[2]{-1, -1}, costliest[2]{};
    // New ambient pedestrians and road vehicles, kept this far apart in metres.
    SpawnSpacing newPeople, newRoad;
    float peopleSpacing{}, roadSpacing{};
    // Since the last census: spawns placed and kept apart (pedestrians at smart objects counted on their own), the sum
    // and count of distances to the nearest new spawn of the last 30 s, and the most placed in one second.
    struct Spread
    {
        unsigned placed, kept, keptSmart, gaps, mostInSecond, inSecond;
        double gapSum, second;
    } peopleSpread{}, roadSpread{};
    /// Road vehicle variety: the vehicle entries of the last ambient road spawns and the model mix.
    struct Variety
    {
        RoadVariety selection;
        std::minstd_rand random{GetTickCount()};
        const void* picked{};
        const BYTE* candidate{};
        unsigned refused{}, streak{}, longest{};
        DWORD lastModel;
        struct
        {
            DWORD model;
            unsigned spawns;
        } models[16];
        int modelCount;
    } variety{};
} world;

/// The far traffic road network, built on the startup loading screen. Taken by the first far traffic update.
std::atomic<traffic::Network*> builtNetwork{};
std::atomic<bool> padsReady{};

bool __cdecl BuildRoadNetwork() try
{
    const auto started = GetTickCount64();
    jc2::SetLoadingProgress(-1, "Reading Roads");
    const auto cache = root / L"AssetComposition/generated-cache/living-panau.bin";
    const auto loaded = world::Read(root, cache, [](float fraction) {
        jc2::SetLoadingProgress(fraction, "Reading Roads");
    });
    padsReady = true;
    if (loaded == world::Load::Uncached)
        logFile.Write("Could not save the road and helicopter pad cache.");
    else
        logFile.Write(loaded == world::Load::Cached ? "Loaded roads and helicopter pads from cache." :
                                                    "Cached roads and helicopter pads from the installed game.");
    auto network = std::make_unique<traffic::Network>([](float fraction) {
        jc2::SetLoadingProgress(fraction, "Building Road Network");
    });
    char line[200];
    std::snprintf(line, sizeof(line), "Built the far traffic road network in %llu ms: %u roads, %u points, %u chunks, %u "
                  "groups of joined roads.", GetTickCount64() - started, traffic::Network::RoadCount(),
                  static_cast<unsigned>(network->points.size()), static_cast<unsigned>(network->chunks.size()),
                  traffic::Network::GroupCount());
    logFile.Write(line);
    builtNetwork = network.release();
    return true;
}
catch (const std::exception& error)
{
    logFile.Write(error.what());
    return false;
}

/// Far traffic state. Built when Far Traffic is first turned on.
struct Far
{
    std::unique_ptr<traffic::Network> network;
    std::unique_ptr<traffic::Simulation> simulation;
    traffic::ModelSample sample;
    traffic::Conditions conditions;
    /// GetTickCount of the last LivingPanauFarTrafficV1 call. Written by the reader's thread.
    volatile LONG lastRead{};
    bool paused{true};
    unsigned pauses{};
    ULONGLONG lastTick{};
    ULONGLONG pausedMs{};
} farState;

/// Milliseconds without a LivingPanauFarTrafficV1 call after which the far traffic simulation pauses.
constexpr DWORD farIdlePause = 3000;

/// Living Panau's own CPU time on the game thread, excluding the game code its hooks forward to.
/// <remarks>QueryPerformanceCounter ticks. Cleared by the minute census.</remarks>
struct CpuClock
{
    LONGLONG start{}, total{}, frameStart{}, slowestFrame{}, farSim{}, farSlowest{}, extra{}, slowestHook{},
        slowestSection{};
    const char* slowestHookName{};
    const char* slowestSectionName{};
    unsigned frames{};
    DWORD thread{};
    bool running{};
} cpu;

/// Game time in the character manager update and post update, measured by the character update hooks.
/// <remarks>QueryPerformanceCounter ticks. Cleared by the minute census.</remarks>
struct GameCpu
{
    LONGLONG clocks{}, flush{}, phases{}, poses{}, post{};
    unsigned frames{}, postCalls{};
} gameCpu;

/// Ambient spawning held by failed higher-priority requests, per gate.
struct SpawnGates
{
    double heldSince[2], letAt[2];
    unsigned held, letThrough;
} spawnGates{};

/// Seconds a failed higher-priority request may hold ambient spawning before ambient spawning goes ahead anyway.
constexpr double gateHold = 2;

/// Seconds between ambient spawn frames let through a held gate.
constexpr double gatePace = 0.25;

/// Phase update schedule of ambient pedestrians away from the camera.
struct PhaseThrottle
{
    struct Slow
    {
        float pending;
        unsigned frame;
        bool due;
    };
    std::unordered_map<const BYTE*, Slow> slow;
    std::vector<const BYTE*> pooled;
    unsigned frame{}, runs{}, skips{}, throttled{};
    /// Player and other characters' phase time this minute, and the other characters' time this frame and on average.
    LONGLONG player{}, others{}, frameOthers{};
    double othersAverage{};
    float scale{1}, scaleLow{1};
} phaseThrottle;

/// Milliseconds a frame the phase updates of characters other than the player may take before the pedestrian target
/// drops.
constexpr double characterBudget = 2.0;

LONGLONG CpuNow()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

/// Counts the enclosing hook's time on the game thread unless an outer hook already does.
struct CpuScope
{
    const bool owns = !cpu.running && GetCurrentThreadId() == cpu.thread;
    const char* const name;
    LONGLONG own{};
    explicit CpuScope(const char* hook) : name(hook)
    {
        if (owns)
        {
            own = cpu.total;
            cpu.running = true;
            cpu.start = CpuNow();
        }
    }
    ~CpuScope()
    {
        if (owns)
        {
            cpu.total += CpuNow() - cpu.start;
            cpu.running = false;
            const LONGLONG spent = cpu.total - own;
            if (spent > cpu.slowestHook)
            {
                cpu.slowestHook = spent;
                cpu.slowestHookName = name;
            }
        }
    }
    CpuScope(const CpuScope&) = delete;
    CpuScope& operator=(const CpuScope&) = delete;
};

/// Times a named part of Living Panau's work for the slowest-section report.
struct CpuSection
{
    const char* const name;
    const LONGLONG start = CpuNow();
    explicit CpuSection(const char* part) : name(part) {}
    ~CpuSection()
    {
        const LONGLONG spent = CpuNow() - start;
        if (spent > cpu.slowestSection)
        {
            cpu.slowestSection = spent;
            cpu.slowestSectionName = name;
        }
    }
    CpuSection(const CpuSection&) = delete;
    CpuSection& operator=(const CpuSection&) = delete;
};

/// Stops counting while a hook runs the game code it wraps.
struct CpuPause
{
    const bool paused = cpu.running && GetCurrentThreadId() == cpu.thread;
    CpuPause()
    {
        if (paused)
        {
            cpu.total += CpuNow() - cpu.start;
            cpu.running = false;
        }
    }
    ~CpuPause()
    {
        if (paused)
        {
            cpu.running = true;
            cpu.start = CpuNow();
        }
    }
    CpuPause(const CpuPause&) = delete;
    CpuPause& operator=(const CpuPause&) = delete;
};

/// Calls game code from a hook without counting it as Living Panau's time.
template<class F>
struct Forward
{
    F fn;

    template<class... A>
    auto operator()(A... a) const
    {
        const CpuPause pause;
        return fn(a...);
    }

    explicit operator bool() const { return fn != nullptr; }
};

/// Spawn lifetimes, written by the despawn check and read by the census.
struct Lives
{
    lifetimes::Tracker people, road;
    SRWLOCK lock = SRWLOCK_INIT;
} lives;

LpFarVehicleV1 farVehicles[traffic::capacity]{};
LpFarTrafficV1 farTraffic{1, sizeof(LpFarVehicleV1), 0, 0, traffic::capacity, 0, {}, 0, farVehicles};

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

/// Returns true when open water lies within 200 m: a river, lake, the coast or the sea.
bool WaterNear(const BYTE* actor, const Vec& position)
{
    constexpr float reach = 200;
    constexpr int samples = 8;
    for (int i = 0; i < samples; ++i)
    {
        const float angle = i * 6.2831853f / samples;
        const Vec point{position.x + reach * std::cos(angle), position.y, position.z + reach * std::sin(angle)};
        if (OverWater(actor, point))
            return true;
    }
    return false;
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

/// Returns the location map icon nearest a point within a range, or null.
const BYTE* NearestLocation(float x, float z, float range)
{
    const auto* map = *At<const BYTE* const*>(MapVa);
    if (!map)
        return nullptr;
    const BYTE* nearest{};
    float best = range;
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
    return nearest;
}

/// Returns true when a location icon shows its location completed.
bool LocationCompleted(const BYTE* icon)
{
    const auto total = *reinterpret_cast<const WORD*>(icon + 0x60), done = *reinterpret_cast<const WORD*>(icon + 0x62);
    return (*reinterpret_cast<const DWORD*>(icon + 0x30) & 0x10) || (total && done >= total);
}

/// Returns true when the location icon nearest a base centre shows the base completed.
bool BaseCompleted(float x, float z)
{
    const BYTE* icon = NearestLocation(x, z, 300);
    return icon && LocationCompleted(icon);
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
    if (!padsReady)
        return;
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

/// Location soldier squad between its team load and its spawn set's destruction.
struct Garrison
{
    BYTE* set;
    BYTE* team;
    // Index into settlements.
    int site;
    // Members of the deployed squad file and of the file loaded.
    int stock, size;
    // Set when the squad was handed to the faction holding a completed location.
    bool faction;
    pads::Pad state;
};

/// Squads at military bases, comm stations, harbours and airports. Guarded by garrisonLock.
Garrison garrisons[512]{};
int garrisonCount{};
SRWLOCK garrisonLock = SRWLOCK_INIT;

/// Squad changes since the last census.
struct GarrisonTally
{
    unsigned loaded, enlarged, added, noFile, given, enabled;
} garrisonTally{};

void RegisterGarrison(BYTE* set, BYTE* team, int site, int stock, int size)
{
    AcquireSRWLockExclusive(&garrisonLock);
    if (garrisonCount < static_cast<int>(std::size(garrisons)))
        garrisons[garrisonCount++] = {set, team, site, stock, size, false, {}};
    ++garrisonTally.loaded;
    garrisonTally.enlarged += size > stock;
    garrisonTally.added += size - stock;
    garrisonTally.noFile += size == stock && garrisons::SquadTarget(stock, options.locations) > stock;
    ReleaseSRWLockExclusive(&garrisonLock);
}

void UnregisterGarrison(BYTE* set)
{
    AcquireSRWLockExclusive(&garrisonLock);
    for (int i = 0; i < garrisonCount;)
    {
        if (garrisons[i].set == set)
            garrisons[i] = garrisons[--garrisonCount];
        else
            ++i;
    }
    ReleaseSRWLockExclusive(&garrisonLock);
}

/// Hands a squad at a completed location to the faction holding the region before its models are listed.
void GiveGarrison(BYTE* team)
{
    if (!garrisons::FactionGuards(options.locations) || !(team[TeamFlags] & 1) ||
        garrisons::StrongholdFaction(Field<int>(team, TeamFaction)))
        return;
    AcquireSRWLockExclusive(&garrisonLock);
    __try
    {
        for (int i = 0; i < garrisonCount; ++i)
        {
            auto& garrison = garrisons[i];
            if (garrison.team != team)
                continue;
            const auto& site = settlements[garrison.site];
            if (BaseCompleted(site.x, site.z))
            {
                Field<int>(team, TeamFaction) = garrisons::HoldingFaction(site.x, site.z);
                garrison.faction = true;
                ++garrisonTally.given;
            }
            break;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    ReleaseSRWLockExclusive(&garrisonLock);
}

/// Re-enables faction squads at completed locations when the player comes back within 400 m.
/// <remarks>Completing a location disables its spawn sets. A set loaded afterwards holds a faction squad.</remarks>
void UpdateGarrisons(const Vec& player)
{
    AcquireSRWLockExclusive(&garrisonLock);
    __try
    {
        for (int i = 0; i < garrisonCount; ++i)
        {
            auto& garrison = garrisons[i];
            if (!garrison.faction)
                continue;
            const auto* position = reinterpret_cast<const float*>(garrison.set + SpawnSetPosition);
            const bool enabled = (garrison.set[SpawnSetFlags] & 1) != 0;
            const float distance = std::hypot(player.x - position[0], player.z - position[2]);
            if (garrison.state.Step(enabled, distance, false) == pads::Action::Respawn)
            {
                At<void(__thiscall*)(BYTE*, bool)>(SetEnabledVa)(garrison.set, true);
                ++garrisonTally.enabled;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        static bool logged{};
        if (!std::exchange(logged, true))
            logFile.Write("Living Panau stopped a fault while updating location squads.");
    }
    ReleaseSRWLockExclusive(&garrisonLock);
}

/// Logs the squads of the garrison a point belongs to, and squad changes since the last census.
void LogGarrison(float x, float z)
{
    int squads{}, enabled{}, faction{}, stock{}, target{}, loaded{}, enabledSoldiers{};
    const int site = garrisons::GarrisonSite(x, z);
    AcquireSRWLockShared(&garrisonLock);
    for (int i = 0; i < garrisonCount; ++i)
    {
        const auto& garrison = garrisons[i];
        if (garrison.site != site)
            continue;
        ++squads;
        const bool on = (garrison.set[SpawnSetFlags] & 1) != 0;
        enabled += on;
        faction += garrison.faction;
        stock += garrison.stock;
        target += garrisons::SquadTarget(garrison.stock, options.locations);
        loaded += garrison.size;
        enabledSoldiers += on ? garrison.size : 0;
    }
    const auto t = garrisonTally;
    const int registered = garrisonCount;
    garrisonTally = {};
    ReleaseSRWLockShared(&garrisonLock);
    char line[512];
    int used = 0;
    if (site < 0)
        used = std::snprintf(line, sizeof(line), "%s", garrisons::NearStronghold(x, z) ?
            "Garrison: stronghold, left to the faction missions." : "Garrison: none, not a base, station, harbour or airport.");
    else
        used = std::snprintf(line, sizeof(line), "Garrison of the %s at (%.0f, %.0f), Locations %s: %d squads loaded, %d "
            "enabled, %d under the faction. Soldiers stock %d, target %d, loaded %d, in enabled squads %d.",
            garrisons::KindName(settlements[site].kind), settlements[site].x, settlements[site].z,
            LevelName(options.locations), squads, enabled, faction, stock, target, loaded, enabledSoldiers);
    std::snprintf(line + used, sizeof(line) - used, " Squads last minute: %u loaded, %u enlarged by %u soldiers, %u "
        "without a larger squad file loaded, %u given to the faction, %u re-enabled. %d squads tracked.",
        t.loaded, t.enlarged, t.added, t.noFile, t.given, t.enabled, registered);
    logFile.Write(line);
}

const char* FarTrafficName()
{
    constexpr const char* names[]{"Off", "Near", "Far"};
    return names[options.farTraffic];
}

/// Diagnostic logging is on unless the settings turn it off, so test builds always record the census.
bool LoggingEnabled(const wchar_t* ini)
{
    return GetPrivateProfileIntW(L"General", L"Logging", 1, ini) == 1;
}

/// Names the saved global density preset.
const char* DensityName(const wchar_t* ini)
{
    constexpr const char* names[]{"Stock", "Quiet", "Lived In", "Busy", "Custom"};
    const UINT value = GetPrivateProfileIntW(L"General", L"Density", 2, ini);
    return value < std::size(names) ? names[value] : "Custom";
}

/// Logs the density each area resolves to at night, at dawn and dusk and by day, as shares of the deployed values.
void LogPresetTable()
{
    constexpr Place places[]{Place::City, Place::Village, Place::Rural, Place::Shore, Place::Rural};
    constexpr Climate climates[]{Climate::Other, Climate::Other, Climate::Jungle, Climate::Jungle, Climate::Desert};
    constexpr float hours[]{1, 6, 12};
    for (int a = 0; a < static_cast<int>(Area::Count); ++a)
    {
        char line[400];
        int used = std::snprintf(line, sizeof(line), "%s (%s): ", AreaName(static_cast<Area>(a)),
                                 LevelName(options.presets.area[a]));
        for (int h = 0; h < 3; ++h)
        {
            const Mix m = Density(places[a], climates[a], hours[h], options.presets);
            used += std::snprintf(line + used, sizeof(line) - used, "%s pedestrians %.2f, road %.2f, boats %.2f, "
                "aircraft %.2f, parked %.2f%s", PeriodName(static_cast<Period>(h)), m.people, m.road, m.sea, m.air,
                m.parked, h < 2 ? "; " : ".");
        }
        logFile.Write(line);
    }
}

void ReadOptions()
{
    const auto ini = jc2::SettingsFile(root, "jc2.living-panau");
    const auto read = [&](const wchar_t* key, int fallback, int low, int high) {
        const int value = static_cast<int>(GetPrivateProfileIntW(L"General", key, fallback, ini.c_str()));
        return value >= low && value <= high ? value : fallback;
    };
    constexpr const wchar_t* areaKeys[]{L"City", L"Village", L"RuralRoad", L"Coast", L"Wilderness"};
    constexpr const wchar_t* periodKeys[]{L"Night", L"DawnDusk", L"Day"};
    for (int i = 0; i < static_cast<int>(Area::Count); ++i)
        options.presets.area[i] = static_cast<Level>(read(areaKeys[i], 2, 0, 3));
    for (int i = 0; i < static_cast<int>(Period::Count); ++i)
        options.presets.period[i] = static_cast<Level>(read(periodKeys[i], 2, 0, 3));
    options.distance = read(L"Distance", 125, 75, 200);
    options.prewarm = read(L"Prewarm", 1, 0, 1) != 0;
    options.heat = read(L"HeatScaling", 1, 0, 1) != 0;
    options.weather = read(L"WeatherScaling", 1, 0, 1) != 0;
    options.despawnBias = read(L"DespawnBias", 1, 0, 1) != 0;
    options.persistence = read(L"Persistence", 1, 0, 1) != 0;
    options.distantAir = read(L"DistantAirSea", 1, 0, 1) != 0;
    options.hiddenRange = read(L"HiddenSpawnRange", 300, 0, 600);
    options.hiddenPedestrianRange = read(L"HiddenPedestrianRange", 150, 0, 300);
    options.behindCover = read(L"SpawnBehindCover", 1, 0, 1) != 0;
    options.padHelicopters = read(L"PadHelicopters", 1, 0, 1) != 0;
    options.locations = static_cast<Level>(read(L"Locations", 2, 0, 3));
    options.farTraffic = read(L"FarTraffic", 0, 0, 2);
    world.nextFarPlan = 0;
    logFile.Enable(LoggingEnabled(ini.c_str()));
    const auto& p = options.presets;
    char line[640];
    std::snprintf(line, sizeof(line), "Applied saved settings: density %s, night %s, dawn and dusk %s, day %s, city %s, "
        "village %s, rural road %s, rivers and coast %s, wilderness %s, locations %s, spawn distance %d%%, prewarm %d, heat scaling %d, "
        "weather scaling %d, despawn bias %d, persistence %d, distant aircraft %d, hidden spawn range %d m, hidden "
        "pedestrian range %d m, spawn behind cover %d, pad helicopters %d, far traffic %s.",
        DensityName(ini.c_str()), LevelName(p.period[0]), LevelName(p.period[1]), LevelName(p.period[2]),
        LevelName(p.area[0]), LevelName(p.area[1]), LevelName(p.area[2]), LevelName(p.area[3]), LevelName(p.area[4]),
        LevelName(options.locations), options.distance, options.prewarm, options.heat, options.weather, options.despawnBias, options.persistence,
        options.distantAir, options.hiddenRange, options.hiddenPedestrianRange, options.behindCover,
        options.padHelicopters, FarTrafficName());
    logFile.Write(line);
    LogPresetTable();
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
    // The instance cap is a game constant no data reload restores, so the first read is the stock value.
    base.instances = world.captured ? world.base.instances : *At<const int*>(InstanceCapVa);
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
    char line[512];
    std::snprintf(line, sizeof(line), "%s: pedestrians %d, road %d, sea %d, air %d, parked %d, character cap %d, "
        "character instance cap %d, vehicle cap %d, pedestrian ring %.0f-%.0f m, road ring %.0f-%.0f m (despawn "
        "%.0f/%.0f m), parked %.0f-%.0f m, night factor %.2f.", prefix, b.people, b.road, b.sea, b.air, b.parked,
        b.characters, b.instances, b.vehicles,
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
    *At<int*>(InstanceCapVa) = t.instances;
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
    world.nearWater = actor && WaterNear(actor, position);
    world.place = PlaceAt(position.x, position.z, water, world.nearWater);
    world.climate = ClimateAt(position);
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
    if (options.farTraffic)
    {
        const auto& c = farState.conditions;
        std::snprintf(line, sizeof(line), "Far traffic %s: %u vehicles, target %.1f, range %.0f m, %d models sampled, "
            "lights %s. Hand-off circle at (%.0f, %.0f) radius %.0f m, camera at (%.0f, %.0f). Simulation %s, last read "
            "by Graphics Options %.1f s ago, paused %u times for %.0f s in all.", FarTrafficName(),
            farTraffic.count, farState.simulation ? farState.simulation->Target() : 0.0f, c.range, farState.sample.count,
            c.lights ? "on" : "off", c.handoffX, c.handoffZ, c.handoffRadius, c.x, c.z,
            farState.paused ? "paused" : "running",
            farState.lastRead ? static_cast<DWORD>(GetTickCount() - static_cast<DWORD>(farState.lastRead)) / 1000.0 : -1.0,
            farState.pauses, farState.pausedMs / 1000.0);
        logFile.Write(line);
    }
}

/// Height in metres above which the player counts as airborne, and the ray length that measures it.
constexpr float airborneHeight = 8, groundProbe = 200;

/// Height of the player above the ground below, up to groundProbe metres.
float HeightAboveGround(const Vec& position)
{
    const auto* actor = LocalActor();
    if (!actor)
        return 0;
    constexpr float above = 100;
    const float fraction = CastRay({position.x, position.y + above, position.z}, {0, -1, 0}, 0, above + groundProbe,
                                   *reinterpret_cast<const unsigned*>(actor + 0x30C));
    return fraction < 0 ? groundProbe : std::clamp(above - fraction * (above + groundProbe), 0.0f, groundProbe);
}

bool Steady(ULONGLONG tick)
{
    return tick >= world.unsettledUntil;
}

void Unsettle(ULONGLONG until)
{
    world.unsettledUntil = std::max(world.unsettledUntil, until);
}

/// Marks teleports, fast travel, loads and clock jumps, which reset the ambient population.
void WatchResets(bool located, float moved, ULONGLONG tick)
{
    constexpr ULONGLONG resetWindow = 60000;
    char line[200];
    if (located && moved > Prewarm::jumpDistance)
    {
        ++world.resets.jumps;
        Unsettle(tick + resetWindow);
        std::snprintf(line, sizeof(line), "The player moved %.0f m in one frame: a teleport, fast travel or load. "
                      "Spawn ends in the next 60 s count as unsettled.", moved);
        logFile.Write(line);
    }
    if (world.hour >= 0 && world.lastHour >= 0 && std::fabs(lifetimes::HourStep(world.lastHour, world.hour)) > 0.25f)
    {
        ++world.resets.clockJumps;
        Unsettle(tick + resetWindow);
        std::snprintf(line, sizeof(line), "The clock jumped from %.2f to %.2f. Spawn ends in the next 60 s count as "
                      "unsettled.", world.lastHour, world.hour);
        logFile.Write(line);
    }
    world.lastHour = world.hour;
    if (world.speed > Prewarm::fastSpeed)
        Unsettle(tick + 10000);
}

/// Once a second: airborne and fast time, and spawns that left the despawn checks.
void SurveyResets(const Vec& position, ULONGLONG tick)
{
    world.height = HeightAboveGround(position);
    if (world.height > airborneHeight)
    {
        ++world.resets.airSeconds;
        Unsettle(tick + 10000);
    }
    world.resets.fastSeconds += world.speed > Prewarm::fastSpeed;
    world.resets.unsettledSeconds += !Steady(tick);
    AcquireSRWLockExclusive(&lives.lock);
    lives.people.Prune(tick, Steady(tick));
    lives.road.Prune(tick, Steady(tick));
    ReleaseSRWLockExclusive(&lives.lock);
}

using DespawnInvoke = bool(__thiscall*)(BYTE*, const void*, float, const float*, DWORD, DWORD, DWORD, int*);
DespawnInvoke despawnInvoke{};

/// Wraps the despawn functor call to time pedestrian and road traffic lifetimes.
bool __fastcall CheckDespawn(BYTE* functor, void*, const void* object, float scale, const float* position, DWORD a,
                             DWORD b, DWORD c, int* reason)
{
    const jc2::HandlerScope handler("LivingPanau::Despawn");
    const CpuScope clock("CheckDespawn");
    const bool despawn = Forward<DespawnInvoke>{despawnInvoke}(functor, object, scale, position, a, b, c, reason);
    auto* sim = Field<BYTE*>(functor, FunctorSimulation);
    auto* tracker = functor == Field<BYTE*>(sim, PedestrianDespawn) ? &lives.people :
                    functor == Field<BYTE*>(sim, RoadDespawn) ? &lives.road : nullptr;
    if (tracker && object && position && world.hasLast)
    {
        const auto tick = GetTickCount64();
        const float distance = std::hypot(position[0] - world.last.x, position[2] - world.last.z);
        AcquireSRWLockExclusive(&lives.lock);
        tracker->Check(object, tick, distance, despawn, despawn && reason ? *reason : 0, Steady(tick));
        ReleaseSRWLockExclusive(&lives.lock);
    }
    return despawn;
}

/// Points the despawn functor table's call slot at CheckDespawn, chaining whatever it held.
void InstallDespawnHook()
{
    auto** slot = At<void**>(DespawnFunctorTable);
    DWORD protection{};
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection))
    {
        logFile.Write("Could not open the despawn functor table. Spawn lifetimes are not logged.");
        return;
    }
    void* previous = *slot;
    if (previous != reinterpret_cast<void*>(&CheckDespawn))
    {
        despawnInvoke = reinterpret_cast<DespawnInvoke>(previous);
        InterlockedExchangePointer(slot, reinterpret_cast<void*>(&CheckDespawn));
    }
    VirtualProtect(slot, sizeof(*slot), protection, &protection);
    char line[160];
    if (previous != At<void*>(DespawnInvokeVa) && previous != reinterpret_cast<void*>(&CheckDespawn))
    {
        std::snprintf(line, sizeof(line), "The despawn functor table already called %p instead of 0x%06lX. Chained to "
                      "it.", previous, DespawnInvokeVa);
        logFile.Write(line);
    }
    logFile.Write("Installed the despawn check callback.");
}

using EnterOffer = bool(__thiscall*)(BYTE*, BYTE*);
EnterOffer enterOffer{};

/// Tallies the first of the offer's early checks that would refuse a walker, through the same game calls in the same
/// order. Returns false when all pass.
/// <remarks>Each call is a query the offer makes itself before starting a use.</remarks>
bool TallyRefusal(BYTE* action, BYTE* entering)
{
    auto& w = world.walkUps;
    BYTE* character = entering ? entering - CharacterInterface : nullptr;
    BYTE* controller = character ? Field<BYTE*>(character, CharacterController) : nullptr;
    if (!controller)
    {
        ++w.noController;
        return true;
    }
    if (!At<bool(__thiscall*)(BYTE*)>(WalkerAbleVa)(character))
    {
        ++w.unable;
        return true;
    }
    if (At<int(__thiscall*)(BYTE*)>(WalkerBusyVa)(character))
    {
        ++w.busy;
        return true;
    }
    const auto* table = Field<BYTE* const*>(controller, 0);
    if (!reinterpret_cast<bool(__thiscall*)(BYTE*)>(table[ControllerMayUse / 4])(controller))
    {
        ++w.controllerRefused;
        return true;
    }
    BYTE* owner = *reinterpret_cast<BYTE**>(controller - 8);
    if (owner && At<bool(__thiscall*)(BYTE*)>(OwnerBlocksVa)(owner))
    {
        ++w.ownerBlocked;
        return true;
    }
    if (reinterpret_cast<bool(__thiscall*)(BYTE*, BYTE*)>(table[ControllerDeclined / 4])(controller, action))
    {
        ++w.declined;
        return true;
    }
    return false;
}

/// Counts characters offered a civilian smart object on entering its trigger box, the uses started and the check that
/// refused the rest.
bool __fastcall OfferSmartObject(BYTE* action, void*, BYTE* entering)
{
    auto& w = world.walkUps;
    bool refused{};
    __try
    {
        const BYTE* character = entering ? entering - CharacterInterface : nullptr;
        bool known{};
        for (unsigned i = 0; i < w.walkers && i < std::size(w.seen) && !known; ++i)
            known = w.seen[i] == character;
        if (!known)
        {
            if (w.walkers < std::size(w.seen))
                w.seen[w.walkers] = character;
            ++w.walkers;
        }
        if (Field<float>(action, EnterCooldown) > walkUpCooldown)
        {
            Field<float>(action, EnterCooldown) = walkUpCooldown;
            ++w.shortened;
        }
        const float chance = Field<float>(action, EnterChance), cooldown = Field<float>(action, EnterCooldown);
        const bool first = w.offers == 0;
        w.chanceLow = first ? chance : std::min(w.chanceLow, chance);
        w.chanceHigh = first ? chance : std::max(w.chanceHigh, chance);
        w.cooldownLow = first ? cooldown : std::min(w.cooldownLow, cooldown);
        w.cooldownHigh = first ? cooldown : std::max(w.cooldownHigh, cooldown);
        refused = TallyRefusal(action, entering);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        ++w.faults;
    }
    const bool started = enterOffer(action, entering);
    ++w.offers;
    w.starts += started;
    w.late += !started && !refused;
    return started;
}

/// Wraps the smart object enter action's offer slot, chaining to a wrapper another mod placed first.
void InstallWalkUpHook()
{
    auto** slot = At<void**>(EnterOfferSlot);
    DWORD protection{};
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection))
    {
        logFile.Write("Could not open the smart object enter action table. Walk-ups are not counted.");
        return;
    }
    void* previous = *slot;
    if (previous != reinterpret_cast<void*>(&OfferSmartObject))
    {
        enterOffer = reinterpret_cast<EnterOffer>(previous);
        InterlockedExchangePointer(slot, reinterpret_cast<void*>(&OfferSmartObject));
    }
    VirtualProtect(slot, sizeof(*slot), protection, &protection);
    if (previous != At<void*>(EnterOfferVa) && previous != reinterpret_cast<void*>(&OfferSmartObject))
    {
        char line[160];
        std::snprintf(line, sizeof(line), "The smart object enter action already called %p instead of 0x%06lX. Chained "
                      "to it.", previous, EnterOfferVa);
        logFile.Write(line);
    }
    logFile.Write("Installed the smart object walk-up callback.");
}

bool CoolingDown(const BYTE* manager)
{
    for (int i = 0; i < 6; ++i)
        if (Field<float>(const_cast<BYTE*>(manager), SpawnCooldowns + 4 * i) > 0)
            return true;
    return false;
}

int NightScaled(BYTE* sim, int count)
{
    return At<bool(__thiscall*)(BYTE*)>(NightWindowVa)(sim) ?
        static_cast<int>(count * Field<float>(sim, NightFactor) + 0.5f) : count;
}

/// Returns the character model registry slot holding a model, or null.
BYTE* ModelSlot(BYTE* registry, DWORD model)
{
    const int count = Field<int>(registry, 0);
    BYTE* slots = Field<BYTE*>(registry, RegistrySlots);
    if (!slots || count <= 0 || count > 4096)
        return nullptr;
    for (int i = 0; i < count; ++i)
        if (Field<DWORD>(slots + i * SlotSize, SlotModel) == model)
            return slots + i * SlotSize;
    return nullptr;
}

/// Tallies the first check that held back a spawner 0x68A850 found not ready.
/// <remarks>Reads the state 0x68A850 and 0x753390 test, in their order, without changing it.</remarks>
void TallyUnreadySpawner(BYTE* spawner)
{
    auto& s = world.spawners;
    __try
    {
        BYTE* manager = SpawnManager();
        const DWORD model = spawner && manager ? Field<DWORD>(spawner, SpawnerModel) : 0;
        if (!model)
        {
            ++s.noModel;
            return;
        }
        BYTE* registry = manager + CharacterRegistry;
        BYTE* slot = ModelSlot(registry, model);
        if (!slot)
        {
            ++s.noSlot;
            return;
        }
        const int state = Field<int>(slot, SlotState);
        if (state != 2)
        {
            ++(state == 0 ? s.queued : state == 1 ? s.loading : s.other);
            return;
        }
        if (ListSize(manager, CharacterList) >= Field<WORD>(manager, CharacterCap))
        {
            ++s.listFull;
            return;
        }
        const int cost = At<int(__thiscall*)(BYTE*, const BYTE*)>(InstanceCostVa)(registry, spawner + SpawnerModel);
        const int memory = At<int(__thiscall*)(BYTE*)>(InstanceMemoryVa)(registry);
        if (Field<int>(registry, RegistryBudget) - cost - memory < 0)
        {
            ++s.instanceMemory;
            return;
        }
        if (At<int(__thiscall*)(BYTE*)>(CharactersUsedVa)(registry) >= *At<const int*>(InstanceCapVa))
        {
            ++s.instanceCap;
            return;
        }
        ++s.other;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        ++s.other;
    }
}

/// Tallies the first check that held back a road vehicle entry 0x735530 found not ready.
/// <remarks>Reads the state 0x735530 tests, in its order, without changing it.</remarks>
void TallyUnreadyEntry(BYTE* entry)
{
    auto& r = world.roadChecks;
    __try
    {
        BYTE* manager = SpawnManager();
        for (int i = 0; i < 6; ++i)
            if (Field<float>(manager, VehicleRequestTimers + 4 * i) > 0)
            {
                ++r.requestsHeld;
                return;
            }
        BYTE* registry = manager + VehicleRegistry;
        int index{};
        if (!At<bool(__thiscall*)(BYTE*, const BYTE*, int*)>(FindVehicleModelVa)(registry, entry, &index))
        {
            ++r.noSlot;
            return;
        }
        if (Field<int>(Field<BYTE*>(registry, VehicleSlots) + index * VehicleSlotSize, 0) != 2)
        {
            ++r.loading;
            return;
        }
        if (ListSize(manager, VehicleList) >= Field<WORD>(manager, VehicleCap) - 1)
        {
            ++r.listFull;
            return;
        }
        ++r.memory;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        ++r.entryOther;
    }
}

bool IsRoadSpawner(BYTE* spawner)
{
    return spawner && Field<DWORD>(spawner, 0) == reinterpret_cast<DWORD>(At<BYTE*>(RoadSpawnerVtable));
}

/// Counts a road spawner Spawn call and notes a spawner with no segments, or with every segment in its recent ring.
void TallyRoadSpawner(BYTE* spawner)
{
    auto& r = world.roadChecks;
    ++r.tries;
    __try
    {
        if (!IsRoadSpawner(spawner))
            return;
        const int count = Field<int>(spawner, RoadSegmentCount);
        if (count <= 0)
        {
            ++r.noSegments;
            return;
        }
        int open{};
        for (int i = 0; i < count && i < MaxRoadSegments; ++i)
        {
            BYTE* segment = spawner + RoadSegments + i * RoadSegmentSize;
            bool recent{};
            for (int j = 0; j < RecentCount && !recent; ++j)
            {
                BYTE* used = spawner + RecentRing + j * RecentSize;
                recent = Field<float>(used, RecentLeft) > 0 && Field<DWORD>(used, 0) == Field<DWORD>(segment, 0) &&
                    Field<DWORD>(used, 4) == Field<DWORD>(segment, 4);
            }
            open += !recent;
        }
        r.allRecent += open == 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

/// Scales the road category's vehicle respawn delays and its road spawners' segment reuse delays from their deployed
/// values.
/// <param name="scale">Factor on the deployed delays; 1 restores them.</param>
/// <remarks>A field whose value is not the one last written belongs to a newly loaded entry or spawner, and its value
/// is taken as deployed.</remarks>
void ScaleSpawnDelays(BYTE* sim, float scale)
{
    World::Delay kept[std::size(world.delays)]{};
    int count{};
    const auto apply = [&](float* field, bool segment) {
        World::Delay d{field, *field, *field, segment};
        for (int i = 0; i < world.delayCount; ++i)
            if (world.delays[i].field == field && *field == world.delays[i].written)
                d = world.delays[i];
        d.written = d.stock * scale;
        *field = d.written;
        kept[count++] = d;
    };
    BYTE* road = CategoryAt(sim, Road);
    const int entries = std::min<int>(Field<int>(road, CategoryEntryCount), MaxEntries);
    for (int i = 0; i < entries; ++i)
        if (BYTE* entry = Field<BYTE*>(road, CategoryEntries + 4 * i))
            apply(&Field<float>(entry, EntryDelay), false);
    const int spawners = std::min<int>(Field<int>(road, CategorySpawnerCount), MaxCategorySpawners);
    for (int i = 0; i < spawners; ++i)
        if (BYTE* spawner = Field<BYTE*>(road, CategorySpawners + 4 * i); IsRoadSpawner(spawner))
            apply(&Field<float>(spawner, RoadReuseDelay), true);
    std::copy(kept, kept + count, world.delays);
    world.delayCount = count;
}

/// Seconds since the system started, for spawn times.
double Seconds()
{
    return static_cast<double>(GetTickCount64()) / 1000.0;
}

/// True when a new spawn at the point would land within spacing of another new spawn of the kind.
bool Crowded(const SpawnSpacing& recent, const float* point, float spacing, float speed)
{
    return recent.Crowded(point[0], point[2], Seconds(), spacing, speed);
}

/// Notes a placed spawn: its distance to the nearest new spawn of the last 30 s and the most placed in one second.
void NoteSpawn(SpawnSpacing& recent, World::Spread& spread, const float* point)
{
    const double now = Seconds();
    const float gap = recent.Nearest(point[0], point[2], now - 30);
    if (gap >= 0)
    {
        spread.gapSum += gap;
        ++spread.gaps;
    }
    const double second = std::floor(now);
    spread.inSecond = second == spread.second ? spread.inSecond + 1 : 1;
    spread.second = second;
    spread.mostInSecond = std::max(spread.mostInSecond, spread.inSecond);
    ++spread.placed;
    recent.Add(point[0], point[2], now);
}

/// Raises the vehicle model registry's ambient budgets so the vehicle cap can fill with the costliest loaded model.
/// <remarks>A budget that is not the value last written was set by the game and is taken as deployed.</remarks>
void RaiseVehicleBudget(BYTE* manager, int vehicleCap)
{
    BYTE* registry = manager + VehicleRegistry;
    const int slots = Field<int>(registry, 0);
    int costliest[2]{};
    if (BYTE* slot = Field<BYTE*>(registry, VehicleSlots); slot && slots > 0 && slots <= 4096)
        for (int i = 0; i < slots; ++i, slot += VehicleSlotSize)
            if (Field<int>(slot, 0) == 2)
                for (int k = 0; k < 2; ++k)
                    costliest[k] = std::max<int>(costliest[k], Field<WORD>(slot, VehicleSlotCost + 2 * k));
    for (int k = 0; k < 2; ++k)
    {
        int& budget = Field<int>(registry, VehicleMemoryBudget + 4 * k);
        if (budget != world.budgetWritten[k])
            world.budgetStock[k] = budget;
        budget = world.budgetWritten[k] = VehicleBudget(world.budgetStock[k], vehicleCap, costliest[k]);
        world.costliest[k] = costliest[k];
    }
}

/// Logs the road vehicle pass checks of the last minute, the road category's delays and the vehicle model registry,
/// then clears the checks.
void LogRoadSpawning(BYTE* manager, BYTE* sim)
{
    int slots{}, loaded{}, used[2]{}, budget[2]{}, segmentsLow{}, segmentsHigh{}, spawners{};
    __try
    {
        BYTE* registry = manager + VehicleRegistry;
        slots = Field<int>(registry, 0);
        if (BYTE* slot = Field<BYTE*>(registry, VehicleSlots); slot && slots > 0 && slots <= 4096)
            for (int i = 0; i < slots; ++i)
                loaded += Field<int>(slot + i * VehicleSlotSize, 0) == 2;
        for (int i = 0; i < 2; ++i)
        {
            used[i] = Field<int>(registry, VehicleMemoryUsed + 4 * i);
            budget[i] = Field<int>(registry, VehicleMemoryBudget + 4 * i);
        }
        BYTE* road = CategoryAt(sim, Road);
        const int count = std::min<int>(Field<int>(road, CategorySpawnerCount), MaxCategorySpawners);
        for (int i = 0; i < count; ++i)
            if (BYTE* spawner = Field<BYTE*>(road, CategorySpawners + 4 * i); IsRoadSpawner(spawner))
            {
                const int segments = Field<int>(spawner, RoadSegmentCount);
                segmentsLow = spawners ? std::min(segmentsLow, segments) : segments;
                segmentsHigh = spawners ? std::max(segmentsHigh, segments) : segments;
                ++spawners;
            }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    float range[2][4]{};
    int kinds[2]{};
    for (int i = 0; i < world.delayCount; ++i)
    {
        const auto& d = world.delays[i];
        float* r = range[d.segment];
        const bool first = kinds[d.segment]++ == 0;
        r[0] = first ? d.written : std::min(r[0], d.written);
        r[1] = first ? d.written : std::max(r[1], d.written);
        r[2] = first ? d.stock : std::min(r[2], d.stock);
        r[3] = first ? d.stock : std::max(r[3], d.stock);
    }
    const auto& c = world.roadChecks;
    char line[1280];
    std::snprintf(line, sizeof(line), "Road spawning last minute: %u vehicle entry checks, %u held (vehicle requests %u, "
        "no vehicle model slot %u, model loading %u, vehicle list full %u, vehicle memory %u, other %u), %u respawning; "
        "%u road spawner tries (no road segments %u, every segment used recently %u, driver not ready %u, segment "
        "unloaded %u, no lane %u, vehicle does not fit %u). Road category: %d vehicle entries, respawn delay %.1f-%.1f s "
        "(deployed %.1f-%.1f s); %d road spawners, %d-%d segments, segment reuse delay %.1f-%.1f s (deployed %.1f-%.1f "
        "s). Vehicle models: %d slots, %d loaded. Vehicle memory %d of %d and %d of %d (deployed %d and %d, costliest "
        "loaded model %d and %d).",
        c.entries, c.entryHeld, c.requestsHeld, c.noSlot, c.loading, c.listFull, c.memory, c.entryOther, c.cooling,
        c.tries, c.noSegments, c.allRecent, c.noDriver, c.segmentGone, c.noLane, c.tooShort, kinds[0], range[0][0],
        range[0][1], range[0][2], range[0][3], spawners, segmentsLow, segmentsHigh, range[1][0], range[1][1],
        range[1][2], range[1][3], slots, loaded, used[0], budget[0], used[1], budget[1], world.budgetStock[0],
        world.budgetStock[1], world.costliest[0], world.costliest[1]);
    logFile.Write(line);
    world.roadChecks = {};
    auto& v = world.variety;
    int written = std::snprintf(line, sizeof(line), "Road vehicle variety last minute: %u entries passed over for the "
        "weighted road pick, %u cooldown resets with every ready entry cooling, longest run of one model %u. "
        "Models spawned (hash x count):", v.refused, v.selection.resets, v.longest);
    for (int i = 0; i < v.modelCount && written > 0 && written < static_cast<int>(sizeof(line)); ++i)
        written += std::snprintf(line + written, sizeof(line) - written, " %08lX x%u;", v.models[i].model, v.models[i].spawns);
    logFile.Write(line);
    v.refused = v.selection.resets = v.longest = 0;
    v.modelCount = 0;
}

/// Counts spawner list resets and finished character model loads.
void WatchSpawners(BYTE* manager, BYTE* sim)
{
    const int region[2]{Field<int>(sim, SpawnerRegion), Field<int>(sim, SpawnerRegion + 4)};
    if (world.region[0] != -1 && (region[0] != world.region[0] || region[1] != world.region[1]))
        ++world.regionResets;
    world.region[0] = region[0];
    world.region[1] = region[1];
    const bool loading = Field<const BYTE*>(manager + CharacterRegistry, RegistryLoading) != nullptr;
    world.loadsDone += world.loading && !loading;
    world.loading = loading;
}

/// Lists the open road network for roadside pedestrians while the Rural Road or Village preset is not Stock.
/// <remarks>The deployed list can leave out the open road network, which leaves rural roads and villages without
/// roadside spots. The engine rewrites the list when it reloads worldsim.bin.</remarks>
void KeepRoadsideRoads(BYTE* sim)
{
    constexpr int openRoads = 0;
    int& count = Field<int>(sim, RoadTypeCount);
    if (count < 0 || count > static_cast<int>(MaxRoadTypes))
        return;
    int* types = &Field<int>(sim, RoadTypes);
    const bool listed = std::find(types, types + count, openRoads) != types + count;
    const bool rural = options.presets.At(Area::RuralRoad) != Level::Stock ||
        options.presets.At(Area::Village) != Level::Stock;
    if (rural && !listed && count < static_cast<int>(MaxRoadTypes))
    {
        types[count++] = openRoads;
        world.addedRoads = true;
    }
    else if (!rural && listed && world.addedRoads)
    {
        count = static_cast<int>(std::remove(types, types + count, openRoads) - types);
        world.addedRoads = false;
    }
    else if (!listed)
        world.addedRoads = false;
    if (count == world.roadTypeCount && std::equal(types, types + count, world.roadTypes))
        return;
    world.roadTypeCount = count;
    std::copy(types, types + count, world.roadTypes);
    if (!logFile.Enabled())
        return;
    char line[256];
    int n = std::snprintf(line, sizeof(line), "Roadside pedestrians use road types:");
    for (int i = 0; i < count; ++i)
        n += std::snprintf(line + n, sizeof(line) - n, "%s %s", i ? "," : "",
                           types[i] >= 0 && types[i] <= 8 ? At<const char*(__cdecl*)(int)>(RoadTypeNameVa)(types[i]) : "?");
    std::snprintf(line + n, sizeof(line) - n, "%s.", world.addedRoads ? ". Living Panau added normal for rural roads "
        "and villages" : "");
    logFile.Write(line);
}

/// Tallies which limit holds this pedestrian pass, with the checks 0x522A70 makes before it looks for a spot.
void TallyPeopleGate(BYTE* sim)
{
    auto& g = world.peopleGates;
    ++g.passes;
    BYTE* manager = SpawnManager();
    if (CoolingDown(manager))
    {
        ++g.cooldown;
        return;
    }
    if (!sim[9])
    {
        ++g.off;
        return;
    }
    auto& limit = world.peopleLimit;
    limit.target = NightScaled(sim, Field<int>(sim, PeopleCount));
    limit.zone = -1;
    if (const auto* camera = Field<const BYTE*>(*At<BYTE**>(CameraWorldVa), CameraActive))
    {
        const float at[3]{Field<float>(const_cast<BYTE*>(camera), 0x54), Field<float>(const_cast<BYTE*>(camera), 0x58),
                          Field<float>(const_cast<BYTE*>(camera), 0x5C)};
        if (const auto* zone = At<const BYTE*(__cdecl*)(const float*)>(SpawnZoneVa)(at))
            limit.zone = Field<int>(const_cast<BYTE*>(zone), ZoneCap);
    }
    const int used = At<int(__thiscall*)(BYTE*)>(CharactersUsedVa)(manager + CharacterRegistry);
    const int reserved = At<int(__thiscall*)(BYTE*, int)>(CharactersReservedVa)(manager, 6);
    limit.room = (Field<WORD>(manager, CharacterCap) - used + reserved) / 2;
    limit.live = At<int(__thiscall*)(BYTE*)>(PeopleLiveVa)(sim);
    const int zone = limit.zone >= 0 ? limit.zone : limit.target;
    const int bound = std::min({limit.target, zone, limit.room});
    if (limit.live < bound)
        ++g.open;
    else if (zone == bound && zone < limit.target)
        ++g.zone;
    else if (limit.room == bound && limit.room < limit.target)
        ++g.room;
    else
        ++g.target;
}

/// Tallies which limit holds this vehicle pass for road traffic, with the checks 0x7B8290 makes.
void TallyRoadGate(BYTE* sim)
{
    auto& g = world.roadGates;
    ++g.passes;
    BYTE* manager = SpawnManager();
    BYTE* road = CategoryAt(sim, Road);
    if (!sim[0xA])
        ++g.off;
    else if (CoolingDown(manager))
        ++g.cooldown;
    else if (ListSize(manager, CharacterList) >= Field<WORD>(manager, CharacterCap))
        ++g.room;
    else if (Field<int>(sim, ParkedLive) + Field<int>(road, CategoryLive) >= NightScaled(sim, Field<int>(road, CategoryCount)))
        ++g.target;
    else
        ++g.open;
}

/// Logs the spawner checks of the last minute and the character model registry now, then clears the checks.
void LogSpawners(BYTE* manager, BYTE* sim)
{
    int slots{}, states[4]{}, built{}, memory{}, budget{};
    __try
    {
        BYTE* registry = manager + CharacterRegistry;
        slots = Field<int>(registry, 0);
        if (BYTE* slot = Field<BYTE*>(registry, RegistrySlots); slot && slots > 0 && slots <= 4096)
            for (int i = 0; i < slots; ++i, slot += SlotSize)
                if (const int state = Field<int>(slot, SlotState); state >= 0 && state < 4)
                    ++states[state];
        built = At<int(__thiscall*)(BYTE*)>(CharactersUsedVa)(registry);
        memory = At<int(__thiscall*)(BYTE*)>(InstanceMemoryVa)(registry);
        budget = Field<int>(registry, RegistryBudget);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    const auto& c = world.spawners;
    const DWORD candidates = Field<DWORD>(sim, SpawnerCandidates) ?
        (Field<DWORD>(sim, SpawnerCandidates + 4) - Field<DWORD>(sim, SpawnerCandidates)) / 4 : 0;
    char line[640];
    std::snprintf(line, sizeof(line), "Spawner checks last minute: %u ready of %u. Not ready: no model %u, model queued "
        "%u, model loading %u, no model slot %u, character list full %u, character instance cap %u, instance memory %u, "
        "other %u. Spawners %d of 8 from %lu candidates, %u region resets. Character models: %d slots, %d loaded, %d "
        "unrequested, %d loading, %d queued, %u loads finished. Characters built %d of instance cap %d, instance memory "
        "%d of %d.",
        c.ready, c.checks, c.noModel, c.queued, c.loading, c.noSlot, c.listFull, c.instanceCap, c.instanceMemory, c.other,
        Field<int>(sim, SpawnerCount), candidates, world.regionResets, slots, states[2], states[3], states[1], states[0],
        world.loadsDone, built, *At<const int*>(InstanceCapVa), memory, budget);
    logFile.Write(line);
    world.spawners = {};
    world.regionResets = 0;
    world.loadsDone = 0;
}

int AppendEnds(char* out, size_t size, const char* name, const lifetimes::Tally (&t)[3])
{
    const auto part = [](const lifetimes::Tally& e, char* to, size_t room, const char* label) {
        return std::snprintf(to, room, "%s %d (%d/%d/%d/%d, %.0f to %.0f m)", label, e.count, e.ages[0], e.ages[1],
                             e.ages[2], e.ages[3], e.count ? e.spawnDistance / e.count : 0.0f,
                             e.count ? e.endDistance / e.count : 0.0f);
    };
    int n = std::snprintf(out, size, "%s ", name);
    n += part(t[0], out + n, size - n, "range");
    n += std::snprintf(out + n, size - n, ", ");
    n += part(t[1], out + n, size - n, "state");
    n += std::snprintf(out + n, size - n, ", ");
    n += part(t[2], out + n, size - n, "gone");
    return n;
}

/// Samples a few walking ambient pedestrians each second and correlates the float fields of the character, its current
/// action (+0x234) and its AI controller (+0x9C8) with the speed measured from its position.
/// <remarks>Diagnostic for a per-pedestrian walk speed field. Follows up to Tracked pedestrians for Follow seconds each,
/// then picks others.</remarks>
struct SpeedProbe
{
    static constexpr int Tracked = 4, CharacterFloats = 1024, PartFloats = 128, Fields = CharacterFloats + 2 * PartFloats;
    static constexpr double Follow = 15;
    static constexpr DWORD CharacterAction = 0x234, CharacterPosition = 0x18C;
    struct Walker
    {
        const BYTE* character;
        float x, z;
        double since, last;
    } walkers[Tracked]{};
    Correlation fields[Fields]{};
    double next{};
    unsigned samples{}, skipped{}, picked{};
    float speedLow{}, speedHigh{};
} probe;

/// Caches a single memory region for the duration of one diagnostic scan.
struct ProbeReader
{
    DWORD start{}, size{};
    bool readable{};

    DWORD Available(DWORD address)
    {
        if (address < 0x10000 || (address & 3) || address > MAXDWORD - sizeof(DWORD))
            return 0;
        if (address >= start && address - start < size)
            return readable ? size - (address - start) : 0;
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info)))
            return 0;
        start = reinterpret_cast<DWORD>(info.BaseAddress);
        size = info.RegionSize;
        constexpr DWORD access = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                                 PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        readable = info.State == MEM_COMMIT && (info.Protect & access) && !(info.Protect & PAGE_GUARD);
        return readable ? size - (address - start) : 0;
    }

    DWORD Word(DWORD base, DWORD offset = 0)
    {
        if (offset > MAXDWORD - base || Available(base + offset) < sizeof(DWORD))
            return 0;
        return *reinterpret_cast<const DWORD*>(base + offset);
    }

    // Read guessed pointers in blocks. Stop before an inaccessible page, even when
    // a character field happens to look like a pointer into another thread's stack.
    template<class T, size_t N>
    size_t Copy(DWORD base, T (&values)[N])
    {
        static_assert(sizeof(T) == sizeof(DWORD));
        size_t copied = 0;
        while (copied < sizeof(values) && copied <= MAXDWORD - base)
        {
            const DWORD at = base + copied;
            const auto bytes = std::min<size_t>({Available(at), sizeof(values) - copied, MAXDWORD - at});
            if (!bytes || !ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(at),
                                             reinterpret_cast<BYTE*>(values) + copied, bytes, nullptr))
                break;
            copied += bytes;
        }
        return copied / sizeof(T);
    }
};

/// Adds one sample of a pedestrian's fields against its measured speed.
void ProbeSample(const BYTE* character, float speed)
{
    ProbeReader reader;
    const auto sample = [&](DWORD address, auto& fields, int first) {
        const auto count = reader.Copy(address, fields);
        for (size_t i = 0; i < count; ++i)
            if (std::isfinite(fields[i]) && std::fabs(fields[i]) < 1e4f)
                probe.fields[first + i].Add(fields[i], speed);
    };
    const auto base = reinterpret_cast<DWORD>(character);
    float body[SpeedProbe::CharacterFloats], part[SpeedProbe::PartFloats];
    sample(base, body, 0);
    sample(reader.Word(base, SpeedProbe::CharacterAction), part, SpeedProbe::CharacterFloats);
    sample(reader.Word(base, CharacterController), part, SpeedProbe::CharacterFloats + SpeedProbe::PartFloats);
    probe.speedLow = probe.samples ? std::min(probe.speedLow, speed) : speed;
    probe.speedHigh = probe.samples ? std::max(probe.speedHigh, speed) : speed;
    ++probe.samples;
}

/// Once a second, measures the tracked pedestrians' speeds, samples their fields and replaces those followed long
/// enough or gone.
void ProbeSpeeds(BYTE* sim, double now)
{
    if (now < probe.next)
        return;
    probe.next = now + 1;
    const CpuSection section("walk speed probe");
    const auto* pool = Field<const BYTE*>(sim, PedestrianPool);
    if (!pool)
        return;
    const auto* first = *reinterpret_cast<const BYTE* const* const*>(pool + PoolBegin);
    const auto* last = *reinterpret_cast<const BYTE* const* const*>(pool + PoolEnd);
    if (!first || last < first || last - first > 2 * 4096)
        return;
    const auto live = [&](const BYTE* character) {
        for (auto entry = first; entry < last; entry += 2)
            if (*entry && (*entry)[PooledInUse] &&
                *reinterpret_cast<const BYTE* const*>(*entry + AgentCharacter) == character)
                return true;
        return false;
    };
    for (auto& w : probe.walkers)
    {
        if (w.character && (!live(w.character) || now - w.since > SpeedProbe::Follow))
            w.character = nullptr;
        if (w.character)
        {
            Vec at;
            std::memcpy(&at, w.character + SpeedProbe::CharacterPosition, sizeof(at));
            const float speed = static_cast<float>(std::hypot(at.x - w.x, at.z - w.z) / (now - w.last));
            // Faster than a run is a teleport or a ride, not a walk.
            if (std::isfinite(speed) && speed < 6)
                ProbeSample(w.character, speed);
            else
                ++probe.skipped;
            w.x = at.x;
            w.z = at.z;
            w.last = now;
            continue;
        }
        // Start the slot on the first pooled pedestrian no other slot follows, from a moving point in the pool.
        const int count = static_cast<int>((last - first) / 2);
        for (int k = 0; k < count && !w.character; ++k)
        {
            const auto* entry = first + 2 * ((k + probe.picked) % count);
            if (!*entry || !(*entry)[PooledInUse])
                continue;
            const auto* character = *reinterpret_cast<const BYTE* const*>(*entry + AgentCharacter);
            if (!character || *reinterpret_cast<const BYTE* const*>(character) != At<const BYTE*>(CharacterTableVa))
                continue;
            bool taken{};
            for (const auto& other : probe.walkers)
                taken |= other.character == character;
            if (taken)
                continue;
            Vec at;
            std::memcpy(&at, character + SpeedProbe::CharacterPosition, sizeof(at));
            w = {character, at.x, at.z, now, now};
            ++probe.picked;
        }
    }
}

/// Logs Living Panau's CPU time since the last call, then clears it.
void LogCpu()
{
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    const double ms = 1000.0 / static_cast<double>(frequency.QuadPart);
    char line[512];
    std::snprintf(line, sizeof(line), "Living Panau CPU last minute: %.1f ms over %u frames (%.3f ms a frame, slowest "
        "frame %.2f ms, slowest hook %.2f ms in %s, slowest part %.2f ms in %s). Far traffic simulation %.1f ms "
        "(slowest frame %.2f ms, %s). Extra stock spawn passes %.1f ms.",
        cpu.total * ms, cpu.frames, cpu.frames ? cpu.total * ms / cpu.frames : 0.0, cpu.slowestFrame * ms,
        cpu.slowestHook * ms, cpu.slowestHookName ? cpu.slowestHookName : "none", cpu.slowestSection * ms,
        cpu.slowestSectionName ? cpu.slowestSectionName : "none", cpu.farSim * ms, cpu.farSlowest * ms,
        farState.paused ? "paused" : "running", cpu.extra * ms);
    logFile.Write(line);
    const auto& g = gameCpu;
    const LONGLONG update = g.clocks + g.flush + g.phases + g.poses;
    const BYTE* manager = *At<const BYTE* const*>(CharacterManagerVa);
    const auto* list = manager ? reinterpret_cast<const BYTE* const*>(manager + ManagerCharacters) : nullptr;
    const int characters = list ? static_cast<int>((list[1] - list[0]) / 4) : -1;
    std::snprintf(line, sizeof(line), "Game character update last minute: %.1f ms over %u frames (%.3f ms a frame): "
        "clip clocks %.1f, task flush %.1f, phases %.1f, pose jobs %.1f, pose threads %s. Post update %.1f ms "
        "(%.3f ms a frame) for %.1f characters a frame, %d characters now.", update * ms, g.frames,
        g.frames ? update * ms / g.frames : 0.0, g.clocks * ms, g.flush * ms, g.phases * ms, g.poses * ms,
        *At<const DWORD*>(PoseThreadsVa) ? "on" : "off", g.post * ms, g.frames ? g.post * ms / g.frames : 0.0,
        g.frames ? static_cast<double>(g.postCalls) / g.frames : 0.0, characters);
    logFile.Write(line);
    auto& t = phaseThrottle;
    std::snprintf(line, sizeof(line), "Pedestrian phase throttle last minute: %u character phase updates run, %u "
        "skipped for pedestrians away from the camera, %.1f pedestrians a frame on a longer interval. Phases: player "
        "%.3f ms a frame (aim and other mods' player hooks), other characters %.3f ms a frame against a budget of %.1f; "
        "pedestrian target scale %.2f now, %.2f at its lowest.", t.runs, t.skips,
        g.frames ? static_cast<double>(t.throttled) / g.frames : 0.0, g.frames ? t.player * ms / g.frames : 0.0,
        g.frames ? t.others * ms / g.frames : 0.0, characterBudget, t.scale, t.scaleLow);
    logFile.Write(line);
    t.runs = t.skips = t.throttled = 0;
    t.player = t.others = 0;
    t.scaleLow = t.scale;
    std::snprintf(line, sizeof(line), "Ambient spawn gate last minute: %u frames held by failed higher-priority "
        "character adds or vehicle requests, %u let through after %.0f s, at most one every %.2f s.", spawnGates.held,
        spawnGates.letThrough, gateHold, gatePace);
    logFile.Write(line);
    spawnGates.held = spawnGates.letThrough = 0;
    gameCpu = {};
    // Leave the running hook's start and the thread so the minute that follows counts from here.
    cpu.total = cpu.frameStart = cpu.slowestFrame = cpu.farSim = cpu.farSlowest = cpu.extra = 0;
    cpu.slowestHook = cpu.slowestSection = 0;
    cpu.slowestHookName = cpu.slowestSectionName = nullptr;
    cpu.frames = 0;
}

/// Logs the probe's fields that track pedestrian speed best, over the whole session.
void LogSpeedProbe()
{
    int best[8];
    int found{};
    for (int i = 0; i < SpeedProbe::Fields; ++i)
    {
        if (probe.fields[i].n < 20)
            continue;
        const double r = std::fabs(probe.fields[i].R());
        int at = found < 8 ? found++ : 8;
        while (at > 0 && std::fabs(probe.fields[best[at - 1]].R()) < r)
        {
            if (at < 8)
                best[at] = best[at - 1];
            --at;
        }
        if (at < 8)
            best[at] = i;
    }
    char line[1024];
    int used = std::snprintf(line, sizeof(line), "Walk speed probe: %u samples of %u pedestrians, speed %.2f-%.2f m/s, "
        "%u skipped. Fields tracking speed (part+offset r mean):", probe.samples, probe.picked, probe.speedLow,
        probe.speedHigh, probe.skipped);
    for (int k = 0; k < found && used > 0 && used < static_cast<int>(sizeof(line)); ++k)
    {
        const int i = best[k];
        const char* part = i < SpeedProbe::CharacterFloats ? "character" :
            i < SpeedProbe::CharacterFloats + SpeedProbe::PartFloats ? "action" : "controller";
        const int offset = 4 * (i < SpeedProbe::CharacterFloats ? i :
            i < SpeedProbe::CharacterFloats + SpeedProbe::PartFloats ? i - SpeedProbe::CharacterFloats :
            i - SpeedProbe::CharacterFloats - SpeedProbe::PartFloats);
        used += std::snprintf(line + used, sizeof(line) - used, " %s+0x%X %.2f %.3f;", part, offset,
            probe.fields[i].R(), probe.fields[i].MeanX());
    }
    logFile.Write(line);
}

/// One address in the shared pose set a character may hold.
struct PoseTarget
{
    DWORD address;
    BYTE slot, kind;
};

constexpr const char* poseTargetKinds[]{"slot", "clock", "clock body", "pose source", "pose list", "pose", "job"};

/// Civilian behaviour callbacks and their stock begin/end slots on the AI action interface.
struct BehaviourSite
{
    const char* name;
    DWORD table, begin, end;
};
constexpr BehaviourSite behaviourSites[]{
    {"Sidewalk roam", 0xEC5024, 0x7B43D0, 0x6BE1C0},
    {"Open area roam", 0xEC49F4, 0x5A1E00, 0x83C1C0},
    {"Idle roam", 0xEC6DAC, 0x5A49A0, 0x80DFC0},
    {"AI smart object", 0xF0E8FC, 0x86DC60, 0x859290},
};
constexpr DWORD BehaviourBegin = 0x38, BehaviourEnd = 0x3C;
constexpr DWORD ContextTables[]{0xEC3944, 0xEC38DC, 0xEC39AC};
constexpr const char* contextNames[]{"Enter civilian spot", "Enter and wait for animation", "Exit civilian spot"};

struct BehaviourCensus
{
    struct Count { unsigned begin{}, end{}, samples{}; };
    Count behaviour[2][std::size(behaviourSites)]{};
    Count context[2][std::size(ContextTables)]{};
    unsigned snapshots[2]{}, pedestrians[2]{};
    std::atomic<unsigned> offThread{};
    std::unordered_map<DWORD, int> previous;
    double next{};
} behaviour;

int BehaviourPreset()
{
    return options.presets.At(AreaOf(world.place, world.climate)) != Level::Stock;
}

/// Visits the active pedestrian pool through checked reads. The visitor returns true to stop.
template<class F>
bool VisitAmbient(const BYTE* sim, F visit)
{
    ProbeReader reader;
    const DWORD pool = reader.Word(reinterpret_cast<DWORD>(sim), PedestrianPool);
    const DWORD first = reader.Word(pool, PoolBegin), last = reader.Word(pool, PoolEnd);
    if (!first || last < first || last - first > 8 * 4096 || (last - first) % 8)
        return false;
    for (DWORD entry = first; entry < last; entry += 8)
    {
        const DWORD agent = reader.Word(entry);
        if ((reader.Word(agent, PooledInUse) & 0xFF) == 0)
            continue;
        const DWORD character = reader.Word(agent, AgentCharacter);
        if (reader.Word(character) == reinterpret_cast<DWORD>(At<BYTE*>(CharacterTableVa)) && visit(character))
            return true;
    }
    return false;
}

/// The action context's +0x14 points at the AI object with a character reference at +0x54 (0x553D40).
void CountBehaviour(int kind, bool begin, const void* context)
{
    if (GetCurrentThreadId() != cpu.thread)
    {
        ++behaviour.offThread;
        return;
    }
    const CpuScope clock("PedestrianBehaviour");
    ProbeReader reader;
    const DWORD actor = reader.Word(reinterpret_cast<DWORD>(context), 0x14);
    const DWORD character = reader.Word(actor, 0x54);
    if (!character)
        return;
    const BYTE* manager = SpawnManager();
    if (!manager || !VisitAmbient(manager + 0xA00, [=](DWORD current) { return current == character; }))
        return;
    auto& count = behaviour.behaviour[BehaviourPreset()][kind];
    ++(begin ? count.begin : count.end);
}

template<int Kind, bool Begin>
void __fastcall ObserveBehaviour(void* action, void*, void* context, void* state)
{
    CountBehaviour(Kind, Begin, context);
    const DWORD target = Begin ? behaviourSites[Kind].begin : behaviourSites[Kind].end;
    At<void(__thiscall*)(void*, void*, void*)>(target)(action, context, state);
}

template<int Kind, bool Begin>
void InstallBehaviourSlot()
{
    const auto& site = behaviourSites[Kind];
    auto** slot = At<void**>(site.table + (Begin ? BehaviourBegin : BehaviourEnd));
    const auto* expected = At<void*>(Begin ? site.begin : site.end);
    DWORD protection{};
    const bool installed = *slot == expected && VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection);
    if (installed)
    {
        InterlockedExchangePointer(slot, reinterpret_cast<void*>(&ObserveBehaviour<Kind, Begin>));
        VirtualProtect(slot, sizeof(*slot), protection, &protection);
    }
    char line[128];
    std::snprintf(line, sizeof(line), "%s %s behaviour callback: %s.", site.name, Begin ? "begin" : "end",
                  installed ? "counting" : "kept existing callback");
    logFile.Write(line);
}

void InstallBehaviourHooks()
{
    InstallBehaviourSlot<0, true>();
    InstallBehaviourSlot<0, false>();
    InstallBehaviourSlot<1, true>();
    InstallBehaviourSlot<1, false>();
    InstallBehaviourSlot<2, true>();
    InstallBehaviourSlot<2, false>();
    InstallBehaviourSlot<3, true>();
    InstallBehaviourSlot<3, false>();
}

/// Samples the character's current context action. Counts observed transitions, excluding characters gone from the pool.
void SampleBehaviour(BYTE* sim, double now)
{
    if (!logFile.Enabled() || now < behaviour.next)
        return;
    behaviour.next = now + 1;
    const CpuSection section("pedestrian context census");
    const int preset = BehaviourPreset();
    ++behaviour.snapshots[preset];
    std::unordered_map<DWORD, int> current;
    VisitAmbient(sim, [&](DWORD character) {
        ++behaviour.pedestrians[preset];
        ProbeReader reader;
        const DWORD action = reader.Word(character, SpeedProbe::CharacterAction);
        const DWORD table = reader.Word(action);
        int kind = -1;
        for (int i = 0; i < static_cast<int>(std::size(ContextTables)); ++i)
            if (table == reinterpret_cast<DWORD>(At<BYTE*>(ContextTables[i])))
                kind = i;
        if (kind >= 0)
            ++behaviour.context[preset][kind].samples;
        const auto previous = behaviour.previous.find(character);
        if (previous != behaviour.previous.end() && previous->second != kind)
        {
            if (previous->second >= 0)
                ++behaviour.context[preset][previous->second].end;
            if (kind >= 0)
                ++behaviour.context[preset][kind].begin;
        }
        current.emplace(character, kind);
        return false;
    });
    behaviour.previous.swap(current);
}

void LogBehaviour()
{
    for (int preset = 0; preset < 2; ++preset)
    {
        bool events{};
        for (const auto& count : behaviour.behaviour[preset])
            events |= count.begin || count.end;
        if (!behaviour.snapshots[preset] && !events)
            continue;
        char line[600];
        int n = std::snprintf(line, sizeof(line), "Pedestrian behaviours last minute (%s area, %u snapshots, %u pedestrian samples): "
            "AI callbacks (begin/end):", preset ? "non-Stock" : "Stock", behaviour.snapshots[preset], behaviour.pedestrians[preset]);
        for (int i = 0; i < static_cast<int>(std::size(behaviourSites)); ++i)
        {
            auto& count = behaviour.behaviour[preset][i];
            n += std::snprintf(line + n, sizeof(line) - n, " %s %u/%u;", behaviourSites[i].name, count.begin, count.end);
            count = {};
        }
        n += std::snprintf(line + n, sizeof(line) - n, " context samples (observed begin/end/present):");
        for (int i = 0; i < static_cast<int>(std::size(ContextTables)); ++i)
        {
            auto& count = behaviour.context[preset][i];
            n += std::snprintf(line + n, sizeof(line) - n, " %s %u/%u/%u;", contextNames[i], count.begin, count.end, count.samples);
            count = {};
        }
        logFile.Write(line);
        behaviour.snapshots[preset] = behaviour.pedestrians[preset] = 0;
    }
    const unsigned offThread = behaviour.offThread.exchange(0);
    if (offThread)
    {
        char line[140];
        std::snprintf(line, sizeof(line), "Pedestrian behaviours not classified: %u callbacks off the world thread.", offThread);
        logFile.Write(line);
    }
}

/// Finds a pose target, or null.
const PoseTarget* FindPoseTarget(const PoseTarget* targets, int count, DWORD value)
{
    if (!count || value < targets[0].address || value > targets[count - 1].address)
        return nullptr;
    const auto* end = targets + count;
    const auto* found = std::lower_bound(targets, end, value,
                                         [](const PoseTarget& t, DWORD v) { return t.address < v; });
    return found != end && found->address == value ? found : nullptr;
}

/// Pedestrian links into the shared pose set, gathered every 10 s and logged each minute.
struct PoseBinding
{
    struct Path
    {
        DWORD outer, inner;
        BYTE kind;
        unsigned hits;
    } paths[16];
    unsigned perSlot[SharedClips * SharedVariants];
    int pathCount, scanned, bound, deep;
    DWORD cursor;
    double next;
} binding{};

/// Scans pooled pedestrians for pointers into the shared pose set.
/// <remarks>Scans each pedestrian's first 0xC00 bytes, and for up to 8 pedestrians a minute with no direct hit the
/// first 0x200 bytes of each object those point at.</remarks>
void ScanPoseBinding(BYTE* sim, double now)
{
    if (!binding.cursor && now < binding.next)
        return;
    if (!binding.cursor)
        binding.next = now + 10;
    const CpuSection section("shared pose scan");
    // Keep only a pool offset between frames. Recheck the live slot before sampling.
    ProbeReader reader;
    const DWORD pool = reader.Word(reinterpret_cast<DWORD>(sim), PedestrianPool);
    const DWORD first = reader.Word(pool, PoolBegin), last = reader.Word(pool, PoolEnd);
    DWORD cursor = binding.cursor;
    binding.cursor = 0;
    if (!first || last <= first || last - first > 8 * 4096 || (last - first) % 8)
        return;
    DWORD base{};
    while (cursor < last - first)
    {
        const DWORD agent = reader.Word(first, cursor);
        cursor += 8;
        if (!(reader.Word(agent, PooledInUse) & 0xFF))
            continue;
        const DWORD character = reader.Word(agent, AgentCharacter);
        if (reader.Word(character) == reinterpret_cast<DWORD>(At<BYTE*>(CharacterTableVa)))
        {
            base = character;
            break;
        }
    }
    if (!base)
        return;
    binding.cursor = cursor < last - first ? cursor : 0;
    const BYTE* manager = *At<const BYTE* const*>(CharacterManagerVa);
    if (!manager)
        return;
    const DWORD set = reinterpret_cast<DWORD>(manager) + SharedPoses;
    PoseTarget targets[SharedClips * SharedVariants * 8];
    int count{};
    const auto add = [&](DWORD address, int slot, int kind) {
        if (address > 0x10000)
            targets[count++] = {address, static_cast<BYTE>(slot), static_cast<BYTE>(kind)};
    };
    const DWORD jobs = reader.Word(set, PoseJobs);
    for (int k = 0; k < SharedClips * SharedVariants; ++k)
    {
        const DWORD slot = set + SharedSlots + k * SlotStride;
        add(slot, k, 0);
        const DWORD clock = reader.Word(slot, SlotClock);
        add(clock, k, 1);
        add(reader.Word(clock), k, 2);
        add(reader.Word(slot, SlotSource), k, 3);
        const DWORD poses = reader.Word(slot, SlotPoses);
        add(poses, k, 4);
        add(reader.Word(poses), k, 5);
        add(reader.Word(poses, 4), k, 5);
        add(jobs ? jobs + k * PoseJobStride : 0, k, 6);
    }
    std::sort(targets, targets + count, [](const PoseTarget& a, const PoseTarget& b) { return a.address < b.address; });

    auto& b = binding;
    const auto note = [&](DWORD outer, DWORD inner, const PoseTarget& t) {
        for (int i = 0; i < b.pathCount; ++i)
            if (b.paths[i].outer == outer && b.paths[i].inner == inner && b.paths[i].kind == t.kind)
                return ++b.paths[i].hits, void();
        if (b.pathCount < 16)
            b.paths[b.pathCount++] = {outer, inner, t.kind, 1};
    };
    ++b.scanned;
    bool seen[SharedClips * SharedVariants]{};
    bool hit{};
    DWORD fields[0xC00 / 4], nested[0x200 / 4];
    const auto words = reader.Copy(base, fields);
    for (DWORD i = 0; i < words; ++i)
        if (const auto* t = FindPoseTarget(targets, count, fields[i]))
        {
            note(i * 4, ~0u, *t);
            seen[t->slot] = hit = true;
        }
    if (!hit && b.deep < 8)
    {
        ++b.deep;
        for (DWORD i = 0; i < words; ++i)
        {
            if (fields[i] == base)
                continue;
            const auto length = reader.Copy(fields[i], nested);
            for (DWORD j = 0; j < length; ++j)
                if (const auto* t = FindPoseTarget(targets, count, nested[j]))
                {
                    note(i * 4, j * 4, *t);
                    seen[t->slot] = hit = true;
                }
        }
    }
    b.bound += hit;
    for (int k = 0; k < SharedClips * SharedVariants; ++k)
        b.perSlot[k] += seen[k];
}

/// Logs the shared pose links gathered since the last call, then clears them.
void LogPoseBinding()
{
    const auto& b = binding;
    char line[1024];
    int used = std::snprintf(line, sizeof(line), "Shared pose binding last minute: %d pooled pedestrian scans, %d point "
        "into the shared pose set (%d scanned one level deep). Pedestrians per clip and clock:", b.scanned, b.bound,
        b.deep);
    for (int clip = 0; clip < SharedClips && used > 0 && used < static_cast<int>(sizeof(line)); ++clip)
    {
        used += std::snprintf(line + used, sizeof(line) - used, " clip %d", clip);
        for (int v = 0; v < SharedVariants && used < static_cast<int>(sizeof(line)); ++v)
            used += std::snprintf(line + used, sizeof(line) - used, "%s%u", v ? "/" : " ",
                                  b.perSlot[clip * SharedVariants + v]);
        used += used < static_cast<int>(sizeof(line)) ? std::snprintf(line + used, sizeof(line) - used, ";") : 0;
    }
    for (int i = 0; i < b.pathCount && used > 0 && used < static_cast<int>(sizeof(line)); ++i)
    {
        if (b.paths[i].inner == ~0u)
            used += std::snprintf(line + used, sizeof(line) - used, " char+0x%lX %s x%u;", b.paths[i].outer,
                                  poseTargetKinds[b.paths[i].kind], b.paths[i].hits);
        else
            used += std::snprintf(line + used, sizeof(line) - used, " [char+0x%lX]+0x%lX %s x%u;", b.paths[i].outer,
                                  b.paths[i].inner, poseTargetKinds[b.paths[i].kind], b.paths[i].hits);
    }
    logFile.Write(line);
    const double next = binding.next;
    const DWORD cursor = binding.cursor;
    binding = {};
    binding.next = next;
    binding.cursor = cursor;
}

/// Logs spawn ends, population resets and spawn pass limits for the last minute, then clears them.
void LogLifetimes(BYTE* manager, BYTE* sim, const Vec& player)
{
    int pooledNear{}, pooledFar{};
    if (const auto* pool = Field<const BYTE*>(sim, PedestrianPool))
    {
        const auto* first = *reinterpret_cast<const BYTE* const* const*>(pool + PoolBegin);
        const auto* last = *reinterpret_cast<const BYTE* const* const*>(pool + PoolEnd);
        if (first && last >= first && last - first <= 2 * 4096)
            for (auto entry = first; entry < last; entry += 2)
            {
                if (!*entry || !(*entry)[PooledInUse])
                    continue;
                const auto* character = *reinterpret_cast<const BYTE* const*>(*entry + AgentCharacter);
                if (!character || *reinterpret_cast<const BYTE* const*>(character) != At<const BYTE*>(CharacterTableVa))
                    continue;
                Vec at;
                std::memcpy(&at, character + 0x18C, sizeof(at));
                const float d = std::hypot(at.x - player.x, at.z - player.z);
                pooledNear += d <= 100;
                pooledFar += d <= 300;
            }
    }

    char line[1600];
    int n{};
    AcquireSRWLockExclusive(&lives.lock);
    for (int steady = 1; steady >= 0; --steady)
    {
        n += std::snprintf(line + n, sizeof(line) - n, steady ? "Spawn ends last minute in steady play, as count "
            "(aged under 5 s/5-15 s/15-60 s/60 s and over, spawn to end distance): " : ". After resets: ");
        n += AppendEnds(line + n, sizeof(line) - n, "pedestrians", lives.people.tallies[steady]);
        n += std::snprintf(line + n, sizeof(line) - n, "; ");
        n += AppendEnds(line + n, sizeof(line) - n, "road", lives.road.tallies[steady]);
    }
    const int trackedPeople = lives.people.Tracked(), trackedRoad = lives.road.Tracked();
    lives.people.ResetTallies();
    lives.road.ResetTallies();
    ReleaseSRWLockExclusive(&lives.lock);
    const auto& r = world.resets;
    std::snprintf(line + n, sizeof(line) - n, ". Tracked now: pedestrians %d, road %d. Pedestrian spawn radius %.0f m, "
        "despawn radius %.0f m. Pooled pedestrians within 100/300 m: %d/%d. Unsettled %u s: %u jumps, %u clock jumps, fast %u s, airborne %u s, height now %.0f m.",
        trackedPeople, trackedRoad, Field<float>(sim, PeopleRing + RingSpawnRadius),
        Field<float>(sim, PeopleRing + RingDespawnRadius), pooledNear, pooledFar,
        r.unsettledSeconds, r.jumps, r.clockJumps, r.fastSeconds, r.airSeconds, world.height);
    logFile.Write(line);

    const auto& p = world.peopleGates;
    const auto& v = world.roadGates;
    const auto& l = world.peopleLimit;
    std::snprintf(line, sizeof(line), "Spawn passes last minute: pedestrians %u (cooldown %u, off %u, zone cap %u, "
        "character room %u, at target %u, no ready spawner %u, open %u; last target %d, zone cap %d, room %d, live %d), "
        "road %u (cooldown %u, off %u, character list full %u, at target %u, no ready spawner %u, open %u). A failed "
        "character add pauses spawning for %.1f s.",
        p.passes, p.cooldown, p.off, p.zone, p.room, p.target, p.noSpawner, p.open, l.target, l.zone, l.room, l.live,
        v.passes, v.cooldown, v.off, v.room, v.target, v.noSpawner, v.open, Field<float>(manager, CooldownDuration));
    logFile.Write(line);
    int known{}, taken{};
    __try
    {
        BYTE* finder = sim + SmartObjectFinder;
        BYTE* first = Field<BYTE*>(finder, 4);
        BYTE* last = Field<BYTE*>(finder, 8);
        if (first && last > first && last - first <= 0x20 * 65536)
            for (BYTE* entry = first; entry < last; entry += 0x20)
            {
                ++known;
                taken += entry[SmartEntryInUse] != 0;
            }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    char objects[96];
    std::snprintf(objects, sizeof(objects), "Smart objects loaded now %d, %d of them in use.", known, taken);
    const auto& s = world.sources;
    std::snprintf(line, sizeof(line), "Pedestrian spots last minute: smart objects %u of %u searches, %u blocked and %u in "
        "view within %.0f m, passed on to the next source, %u placed, spawn areas %u of %u, roadside %u of %u (no listed road in the ring %u, segments "
        "without a pedestrian lane %u, without room %u). Creates by spot: roadside %u of %u, smart object %u of %u, "
        "spawn area %u of %u. %s",
        s.smart, s.smartTries, s.smartBlocked, s.smartNear, SmartInViewRange, s.smartFar, s.area, s.areaTries, s.roadside, s.roadsideTries, s.noRoads, s.noLane,
        s.noRoom, s.created[0], s.creates[0], s.created[1], s.creates[1], s.created[2], s.creates[2], objects);
    logFile.Write(line);
    const auto w = world.walkUps;
    std::snprintf(line, sizeof(line), "Smart object walk-ups last minute: %u started of %u offers to %u walkers, against "
        "%u pedestrians placed on a smart object. Refused by: no AI controller %u, character unable %u, busy %u, "
        "controller %u, owner %u, declined before %u, later checks %u (left less than the cooldown ago %u, first "
        "approach check %u, second approach check %u, reservation %u), faults %u. Offer chance %.2f-%.2f, cooldown "
        "%.1f-%.1f s (%u actions shortened to %.0f s). Trigger boxes built %u, %u widened to %.1f m.", w.starts,
        w.offers, w.walkers, s.created[1], w.noController, w.unable, w.busy, w.controllerRefused, w.ownerBlocked,
        w.declined, w.late, w.recentlyUsed, w.approachFirst, w.approachSecond, w.reserveFailed, w.faults, w.chanceLow,
        w.chanceHigh, w.cooldownLow, w.cooldownHigh, w.shortened, walkUpCooldown, w.boxes, w.widened,
        SmartReach(options.presets.At(AreaOf(world.place, world.climate))));
    logFile.Write(line);
    world.walkUps = {};
    LogSpeedProbe();
    LogBehaviour();
    LogCpu();
    LogPoseBinding();
    const auto spread = [](const World::Spread& s) { return s.gaps ? static_cast<float>(s.gapSum / s.gaps) : -1.0f; };
    const auto& ps = world.peopleSpread;
    const auto& rs = world.roadSpread;
    std::snprintf(line, sizeof(line), "Spawn spacing last minute: pedestrians %.0f m apart for %.0f s, %u placed, %u kept "
        "apart (%u at smart objects), nearest new pedestrian of the last 30 s %.0f m on average over %u, most in one "
        "second %u; road %.0f m apart for %.0f s, %u placed, %u kept apart, nearest new vehicle of the last 30 s %.0f m "
        "on average over %u, most in one second %u. Stock pedestrian check: %.1f m from spawns of the last %.1f s.",
        world.peopleSpacing, world.peopleSpacing / walkSpeed, ps.placed,
        ps.kept + ps.keptSmart, ps.keptSmart, spread(ps), ps.gaps, ps.mostInSecond, world.roadSpacing,
        world.roadSpacing / driveSpeed, rs.placed, rs.kept, spread(rs), rs.gaps, rs.mostInSecond,
        Field<float>(sim, StockCheckRadius), Field<float>(sim, StockCheckAge));
    logFile.Write(line);
    world.peopleSpread = {};
    world.roadSpread = {};
    LogSpawners(manager, sim);
    LogRoadSpawning(manager, sim);
    world.sources = {};
    world.resets = {};
    world.peopleGates = {};
    world.roadGates = {};
}

/// Writes the minute census, timed as one part.
void LogMinute(BYTE* manager, BYTE* sim, const Vec& player)
{
    const CpuSection section("minute census");
    LogLifetimes(manager, sim, player);
}

/// Returns the character a character list record refers to, or null.
/// <remarks>The record holds a reference to the character's AI agent at +8.</remarks>
const BYTE* RecordedCharacter(const BYTE* record)
{
    const auto* agent = record ? *reinterpret_cast<const BYTE* const*>(record + RecordObject) : nullptr;
    if (!agent || *reinterpret_cast<const BYTE* const*>(agent) != At<const BYTE*>(AgentTableVa))
        return nullptr;
    const auto* character = *reinterpret_cast<const BYTE* const*>(agent + AgentCharacter);
    return character && *reinterpret_cast<const BYTE* const*>(character) == At<const BYTE*>(CharacterTableVa) ?
        character : nullptr;
}

/// Returns the object a spawn record refers to, or null.
const BYTE* RecordedObject(const BYTE* record)
{
    const auto* object = record ? *reinterpret_cast<const BYTE* const*>(record + RecordObject) : nullptr;
    return object ? object - ObjectInterface : nullptr;
}

bool VehicleTable(const BYTE* table)
{
    for (const DWORD va : {CarTableVa, MotorBikeTableVa, LandTableVa, BoatTableVa, SeaTableVa, HelicopterTableVa,
                           AirPlaneTableVa})
        if (table == At<const BYTE*>(va))
            return true;
    return false;
}

/// Counts characters and vehicles from a spawn manager list within two distances of the player.
/// <returns>Entries read; boats are vehicles with a boat class table. unrecognised counts entries whose object has
/// another class table.</returns>
int CountNear(BYTE* manager, DWORD list, const Vec& player, float nearRange, float farRange, int& nearCount,
              int& farCount, int* boatsNear, int* boatsFar, int& unrecognised)
{
    const auto begin = Field<BYTE* const*>(manager, list), end = Field<BYTE* const*>(manager, list + 4);
    if (!begin || end < begin || end - begin > 4096)
        return 0;
    const bool characters = list == CharacterList;
    const auto* self = LocalActor();
    for (auto slot = begin; slot < end; ++slot)
    {
        const BYTE* object = characters ? RecordedCharacter(*slot) : RecordedObject(*slot);
        if (characters && !object && *slot)
        {
            ++unrecognised;
            continue;
        }
        if (!object || object == self)
            continue;
        const auto* table = *reinterpret_cast<const BYTE* const*>(object);
        if (characters ? table != At<const BYTE*>(CharacterTableVa) : !VehicleTable(table))
        {
            ++unrecognised;
            continue;
        }
        Vec at;
        std::memcpy(&at, object + (characters ? 0x18C : VehiclePosition), sizeof(at));
        if (!std::isfinite(at.x) || !std::isfinite(at.z))
            continue;
        const float d = std::hypot(at.x - player.x, at.z - player.z);
        const bool boat = !characters && (table == At<const BYTE*>(BoatTableVa) || table == At<const BYTE*>(SeaTableVa));
        if (d <= nearRange)
        {
            ++nearCount;
            if (boat && boatsNear)
                ++*boatsNear;
        }
        if (d <= farRange)
        {
            ++farCount;
            if (boat && boatsFar)
                ++*boatsFar;
        }
    }
    return static_cast<int>(end - begin);
}

/// Logs the population around the map location nearest the player: characters and vehicles within 150 m of its centre.
void LogNearestLocation(BYTE* manager, const Vec& player)
{
    constexpr float reach = 1000, around = 150;
    __try
    {
        const BYTE* icon = NearestLocation(player.x, player.z, reach);
        char line[256];
        if (!icon)
        {
            std::snprintf(line, sizeof(line), "No map location within %.0f m.", reach);
            logFile.Write(line);
            LogGarrison(player.x, player.z);
            return;
        }
        const Vec centre{*reinterpret_cast<const float*>(icon + 0x10), player.y, *reinterpret_cast<const float*>(icon + 0x18)};
        int people{}, peopleOuter{}, vehicles{}, vehiclesOuter{}, odd{};
        CountNear(manager, CharacterList, centre, around, around, people, peopleOuter, nullptr, nullptr, odd);
        CountNear(manager, VehicleList, centre, around, around, vehicles, vehiclesOuter, nullptr, nullptr, odd);
        std::snprintf(line, sizeof(line), "Nearest map location %.0f m away at (%.0f, %.0f), %s: %d characters and %d "
            "vehicles within %.0f m of its centre.", std::hypot(centre.x - player.x, centre.z - player.z), centre.x,
            centre.z, LocationCompleted(icon) ? "completed" : "not completed", people, vehicles, around);
        logFile.Write(line);
        LogGarrison(centre.x, centre.z);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

/// Logs once a minute what is alive around the player and what the presets resolved to.
void Census(BYTE* manager, BYTE* sim, const Vec& player)
{
    __try
    {
        int peopleNear{}, peopleFar{}, vehiclesNear{}, vehiclesFar{}, boatsNear{}, boatsFar{}, odd{};
        const int characters = CountNear(manager, CharacterList, player, 100, 300, peopleNear, peopleFar, nullptr, nullptr,
                                         odd);
        const int vehicles = CountNear(manager, VehicleList, player, 200, 600, vehiclesNear, vehiclesFar, &boatsNear,
                                       &boatsFar, odd);
        int pooled{}, inUse{};
        if (const auto* pool = Field<const BYTE*>(sim, PedestrianPool))
        {
            const auto* first = *reinterpret_cast<const BYTE* const* const*>(pool + PoolBegin);
            const auto* last = *reinterpret_cast<const BYTE* const* const*>(pool + PoolEnd);
            if (first && last >= first && last - first <= 2 * 4096)
                for (auto entry = first; entry < last; entry += 2)
                {
                    ++pooled;
                    inUse += *entry && (*entry)[PooledInUse] != 0;
                }
        }
        const auto& f = world.funnel;
        const auto& c = world.censusFunnel;
        const Area area = AreaOf(world.place, world.climate);
        float w[3];
        PeriodWeights(world.hour, w);
        const int period = w[0] >= w[1] && w[0] >= w[2] ? 0 : w[1] >= w[2] ? 1 : 2;
        const auto& t = world.written;
        char line[1600];
        std::snprintf(line, sizeof(line), "Census at %02d:%02d, %s (%s, %s preset), %s (%s preset)%s. Within 100/300 m: "
            "%d/%d characters. Within 200/600 m: %d/%d vehicles, %d/%d of them boats. Ambient live: pedestrians %d of %d, "
            "road %d of %d, boats %d of %d, aircraft %d of %d, parked %d+%d+%d of %d. All characters %d, all vehicles %d. "
            "Last minute: road spots %u, hidden %u, creates %u, created %u; pedestrian checks %u, rejected by the game %u, "
            "spots %u, hidden %u, creates %u, created %u; camera unread %u of %u. Pedestrian pool %d, %d in use. "
            "Unrecognised list entries %d. Far vehicles %u (%s).",
            static_cast<int>(world.hour), static_cast<int>((world.hour - std::floor(world.hour)) * 60),
            AreaName(area), PlaceName(world.place), LevelName(options.presets.At(area)),
            PeriodName(static_cast<Period>(period)), LevelName(options.presets.period[period]),
            world.nearWater ? ", water within 200 m" : "", peopleNear, peopleFar, vehiclesNear, vehiclesFar, boatsNear,
            boatsFar, At<int(__thiscall*)(BYTE*)>(PeopleLiveVa)(sim), t.people,
            Field<int>(CategoryAt(sim, Road), CategoryLive), t.road, Field<int>(CategoryAt(sim, Sea), CategoryLive), t.sea,
            Field<int>(CategoryAt(sim, Air), CategoryLive), t.air, Field<int>(sim, ParkedLive),
            Field<int>(sim, ParkedLive + 4), Field<int>(sim, ParkedLive + 8), t.parked, characters, vehicles,
            world.roadPoints - world.censusRoadPoints, world.hidden - world.censusHidden,
            f.roadCreates - c.roadCreates, f.roadCreated - c.roadCreated, f.peopleChecks - c.peopleChecks,
            f.peopleRejected - c.peopleRejected, world.peoplePoints - world.censusPeoplePoints,
            world.hiddenPeople - world.censusHiddenPeople, f.peopleCreates - c.peopleCreates,
            f.peopleCreated - c.peopleCreated, f.viewMisses - c.viewMisses, f.viewChecks - c.viewChecks, pooled, inUse,
            odd, farTraffic.count, FarTrafficName());
        logFile.Write(line);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        logFile.Write("Living Panau stopped a fault while counting nearby life.");
    }
    LogNearestLocation(manager, player);
    LogMinute(manager, sim, player);
    world.censusRoadPoints = world.roadPoints;
    world.censusHidden = world.hidden;
    world.censusPeoplePoints = world.peoplePoints;
    world.censusHiddenPeople = world.hiddenPeople;
    world.censusFunnel = world.funnel;
}

bool ReadView(View& view);

/// Adds the cars and motorbikes near the player to the far traffic model sample.
void SampleModels(BYTE* manager, const Vec& player)
{
    const auto begin = Field<BYTE* const*>(manager, VehicleList), end = Field<BYTE* const*>(manager, VehicleList + 4);
    if (!begin || end < begin || end - begin > 4096)
        return;
    for (auto slot = begin; slot < end; ++slot)
    {
        const BYTE* vehicle = RecordedObject(*slot);
        if (!vehicle)
            continue;
        const auto* table = *reinterpret_cast<const BYTE* const*>(vehicle);
        const bool car = table == At<const BYTE*>(CarTableVa), bike = table == At<const BYTE*>(MotorBikeTableVa);
        if (!car && !bike)
            continue;
        Vec at;
        std::memcpy(&at, vehicle + VehiclePosition, sizeof(at));
        const float d = std::hypot(at.x - player.x, at.z - player.z);
        // Skip the player's own vehicle and anything outside the spawn rings.
        if (!(d > 5 && d < 400))
            continue;
        farState.sample.Add(*reinterpret_cast<const uint32_t*>(vehicle + VehicleModel),
                       static_cast<uint8_t>(bike ? LP_FAR_KIND_MOTORBIKE : LP_FAR_KIND_CAR));
    }
}

/// Moves far traffic and publishes it for LivingPanauFarTrafficV1.
void UpdateFarTraffic(BYTE* manager, BYTE* sim, const Mix& scale, float dt, const Vec* player, ULONGLONG tick)
{
    const CpuSection section("far traffic");
    auto& c = farState.conditions;
    c.range = options.farTraffic == 2 ? traffic::farRange : options.farTraffic == 1 ? traffic::nearRange : 0.0f;
    const bool paused = static_cast<DWORD>(tick) - static_cast<DWORD>(farState.lastRead) > farIdlePause;
    if (paused && !farState.paused)
        ++farState.pauses;
    if (paused && farState.lastTick)
        farState.pausedMs += tick - farState.lastTick;
    farState.lastTick = tick;
    farState.paused = paused;
    if (paused)
    {
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&farTraffic.sequence));
        farTraffic.count = 0;
        farTraffic.range = c.range;
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&farTraffic.sequence));
        return;
    }
    if (c.range > 0 && !farState.network)
    {
        auto* built = builtNetwork.exchange(nullptr);
        if (!built)
            return;
        farState.network.reset(built);
        farState.simulation = std::make_unique<traffic::Simulation>(*farState.network, static_cast<uint32_t>(tick));
    }
    View view{};
    if (ReadView(view))
    {
        c.x = view.origin[0];
        c.z = view.origin[2];
    }
    else if (player)
    {
        c.x = player->x;
        c.z = player->z;
    }
    const BYTE* ring = CategoryAt(sim, Road) + CategoryRing;
    c.handoffX = *reinterpret_cast<const float*>(ring + RingDespawnCentre);
    c.handoffY = *reinterpret_cast<const float*>(ring + RingDespawnCentre + 4);
    c.handoffZ = *reinterpret_cast<const float*>(ring + RingDespawnCentre + 8);
    c.handoffRadius = *reinterpret_cast<const float*>(ring + RingDespawnRadius);
    c.hour = world.hour >= 0 ? world.hour : 12.0f;
    c.presets = options.presets;
    c.scale = scale;
    c.lights = c.hour < 6.5f || c.hour > 18.5f || (world.hasWeather && world.rain > 0.5f);

    if (farState.simulation)
    {
        if (tick >= world.nextFarPlan)
        {
            world.nextFarPlan = tick + 1000;
            if (player)
                SampleModels(manager, *player);
            farState.simulation->Plan(c, [](float x, float z) { return static_cast<int>(ClimateAt({x, 0, z})); });
        }
        farState.simulation->Step(c, std::min(dt, 0.25f), farState.sample);
    }

    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&farTraffic.sequence));
    farTraffic.count = farState.simulation ? farState.simulation->Publish(c, farVehicles, traffic::capacity) : 0;
    farTraffic.range = c.range;
    farTraffic.handoff[0] = c.handoffX;
    farTraffic.handoff[1] = c.handoffY;
    farTraffic.handoff[2] = c.handoffZ;
    farTraffic.handoffRadius = c.handoffRadius;
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&farTraffic.sequence));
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
        UpdateGarrisons(position);
        SurveyResets(position, tick);
    }
    world.heatLevel = options.heat ? GovernmentHeatLevel() : 0;
    world.hour = HourOfDay();
    WatchResets(located, moved, tick);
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
    Mix mix = Density(world.place, world.climate, world.hour >= 0 ? world.hour : 12.0f, options.presets);
    if (options.heat)
        mix = Combine(mix, HeatMix(world.heatLevel));
    if (options.weather && world.hasWeather)
        mix = Combine(mix, WeatherMix(world.rain, world.snow));
    auto t = Compute(world.base, mix, options.distance * 0.01f, world.prewarm.Boost(),
                     options.presets.At(Area::Coast) != Level::Stock);
    // A Stock night keeps the deployed 01:00-05:00 night factor; any other night preset replaces it.
    if (options.presets.At(Period::Night) != Level::Stock)
        t.night = 1;
    if (options.distantAir)
        ExtendAir(t);
    // Fewer pedestrians while the other characters' updates run over budget, back slowly once under it.
    auto& pt = phaseThrottle;
    const float budgetStep = std::min(dt, 1.0f);
    pt.scale = pt.othersAverage > characterBudget ? std::max(0.4f, pt.scale - 0.1f * budgetStep) :
               pt.othersAverage < characterBudget * 0.8 ? std::min(1.0f, pt.scale + 0.02f * budgetStep) : pt.scale;
    pt.scaleLow = std::min(pt.scaleLow, pt.scale);
    t.people = static_cast<int>(std::lround(t.people * pt.scale));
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
    t.peopleRing = Margin(t.peopleRing, Field<float>(sim, PeopleRing + RingSpawnRadius));
    t.roadRing = Margin(t.roadRing, Field<float>(CategoryAt(sim, Road) + CategoryRing, RingSpawnRadius));
    t.seaRing = Margin(t.seaRing, Field<float>(CategoryAt(sim, Sea) + CategoryRing, RingSpawnRadius));
    t.airRing = Margin(t.airRing, Field<float>(CategoryAt(sim, Air) + CategoryRing, RingSpawnRadius));
    Write(manager, sim, t);
    // More road traffic than deployed needs vehicles respawned and road segments reused that much sooner.
    ScaleSpawnDelays(sim, t.road > world.base.road && world.base.road > 0 ?
        static_cast<float>(world.base.road) / static_cast<float>(t.road) : 1.0f);
    RaiseVehicleBudget(manager, t.vehicles);
    world.peopleSpacing = PedestrianSpacing(Field<float>(sim, PeopleRing + RingSpawnRadius), t.people);
    world.roadSpacing = RoadSpacing(Field<float>(CategoryAt(sim, Road) + CategoryRing, RingSpawnRadius), t.road);
    KeepRoadsideRoads(sim);
    WatchSpawners(manager, sim);
    Mix farScale{};
    if (options.heat)
        farScale = Combine(farScale, HeatMix(world.heatLevel));
    if (options.weather && world.hasWeather)
        farScale = Combine(farScale, WeatherMix(world.rain, world.snow));
    const LONGLONG farStart = CpuNow();
    UpdateFarTraffic(manager, sim, farScale, dt, located ? &position : nullptr, tick);
    const LONGLONG farTime = CpuNow() - farStart;
    cpu.farSim += farTime;
    cpu.farSlowest = std::max(cpu.farSlowest, farTime);

    if (logFile.Enabled() && tick >= world.nextReport)
    {
        const CpuSection section("census");
        world.nextReport = tick + 5000;
        LogCounts(manager, sim);
    }
    if (located && logFile.Enabled() && tick >= world.nextCensus)
    {
        world.nextCensus = tick + 60000;
        Census(manager, sim, position);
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
    EmbeddedDestroySite, OtherEmbeddedDestroySite, PedestrianCreateSite, VehicleCreateSite, PedestrianReadySite,
    VehicleReadySite, SmartObjectSite, SpawnAreaSite, RoadsideSite, RoadLaneSite, RoadRoomSite, VehicleEntrySite,
    EntryTimerSite, RoadStartSite, RoadDriverSite, RoadSegmentSite, RoadSpawnLaneSite, RoadFitSite, TeamFindSite, TeamModelsSite, TriggerBoxSite, FrameSite,
    ClipClockSite, TaskFlushSite, PhaseTwoSite, PhaseThreeSite, PoseJobSite, PostUpdateSite, VehicleGateSite,
    CharacterGateSite, RecentUseSite, ApproachFirstSite, ApproachSecondSite, ReserveSite, SiteCount
};

/// Stock callee of each hooked call, for tests and for sites no other mod hooks.
constexpr DWORD stockTarget[SiteCount]{VehicleSpawnVa, PeopleSpawnVa, ParkedSpawnVa, RoadPointVa, PedestrianCheckVa,
                                       EventInListVa, EventInListVa, SetEnabledVa, SpawnSetDestroyVa,
                                       SpawnSetDestroyVa, SpawnSetDestroyVa, PedestrianCreateVa, VehicleCreateVa,
                                       SpawnerReadyVa, SpawnerReadyVa, SmartObjectVa, SpawnAreaVa, RoadsideVa,
                                       RoadLaneVa, RoadRoomVa, VehicleEntryReadyVa, EntryTimerVa, RoadSpawnStartVa,
                                       SpawnerReadyVa, RoadSegmentVa, RoadLaneVa, RoadFitVa, FindTeamVa,
                                       TeamModelsVa, TriggerBoxVa, WorldFrameVa,
                                       ClipClocksVa, TaskFlushVa, CharacterPhaseVa, CharacterPhaseVa, PoseJobsVa,
                                       PostUpdateVa, SpawnGateVa, SpawnGateVa, RecentUseVa, ApproachFirstVa,
                                       ApproachSecondVa, ReserveVa};
/// Callee each hook forwards to: the stock function, or another mod's hook found at the site.
DWORD next[SiteCount]{};

template<class T>
Forward<T> Next(Site site)
{
    return {reinterpret_cast<T>(next[site])};
}

/// Pedestrian wipes and spawning holds, watched every world frame whether or not the world spawns.
struct Watch
{
    static constexpr double window = 3;
    bool spawned{}, held{}, primed{};
    double last{}, holdStart{};
    // The reason of the current hold and the longest cooldown and request timer seen during it.
    const char* reason{};
    float cooldown{}, timer{};
    int timerPriority{-1};
    int pooledAtHold{};
    // Pooled pedestrians in use over the last window, and when.
    struct Sample
    {
        double time;
        int pooled;
    } samples[256]{};
    int next{}, count{};
    // Character model slots last frame, and when one was last unloaded or replaced.
    const void* models[64]{};
    int states[64]{};
    double evicted[16]{};
    int evictions{};
    int region[2]{-1, -1};
    double regionChanged{-100};
    float longestFrame{};
    double longestFrameAt{};
} watch;

/// Pooled pedestrians in use, or -1 when the pool is not readable.
int PooledInUseCount(const BYTE* sim)
{
    const auto* pool = Field<const BYTE*>(const_cast<BYTE*>(sim), PedestrianPool);
    if (!pool)
        return -1;
    const auto* first = *reinterpret_cast<const BYTE* const* const*>(pool + PoolBegin);
    const auto* last = *reinterpret_cast<const BYTE* const* const*>(pool + PoolEnd);
    if (!first || last < first || last - first > 2 * 4096)
        return -1;
    int count{};
    for (auto entry = first; entry < last; entry += 2)
        count += *entry && (*entry)[PooledInUse];
    return count;
}

/// Names what kept the last world frame from spawning, and notes the longest cooldown and request timer.
const char* HoldReason(BYTE* manager, BYTE* sim)
{
    if (!Field<bool>(sim, SimEnabled))
        return "world simulation off";
    if (!Field<int>(manager, SpawningOn) || Field<int>(manager, SpawningLocks) > 0)
        return "spawning locked";
    const char* reason = "spawn state";
    for (int i = 0; i < 6; ++i)
    {
        if (const float c = Field<float>(manager, SpawnCooldowns + 4 * i); c > 0)
        {
            watch.cooldown = std::max(watch.cooldown, c);
            reason = "failed character add";
        }
        if (const float t = Field<float>(manager, VehicleRequestTimers + 4 * i); t > 0)
        {
            if (t > watch.timer)
            {
                watch.timer = t;
                watch.timerPriority = i;
            }
            reason = "failed priority vehicle request";
        }
    }
    return reason;
}

/// Counts character models unloaded or replaced since the last frame.
void WatchModels(BYTE* manager, double now)
{
    BYTE* registry = manager + CharacterRegistry;
    const int slots = std::min(Field<int>(registry, 0), static_cast<int>(std::size(watch.models)));
    BYTE* slot = Field<BYTE*>(registry, RegistrySlots);
    if (!slot || slots <= 0)
        return;
    for (int i = 0; i < slots; ++i, slot += SlotSize)
    {
        const void* model = Field<const void*>(slot, SlotModel);
        const int state = Field<int>(slot, SlotState);
        const bool wasLoaded = watch.states[i] == 2 || watch.states[i] == 3;
        if (watch.primed && wasLoaded && (model != watch.models[i] || (state != 2 && state != 3)))
            watch.evicted[watch.evictions++ % std::size(watch.evicted)] = now;
        watch.models[i] = model;
        watch.states[i] = state;
    }
}

/// Logs a pedestrian wipe: pooled pedestrians falling by a third, and at least 8, within the watch window.
void WatchWipes(BYTE* sim, double now, int pooled)
{
    int peak = pooled;
    double peakAt = now;
    for (int i = 0; i < watch.count; ++i)
        if (const auto& s = watch.samples[i]; s.time >= now - Watch::window && s.pooled > peak)
        {
            peak = s.pooled;
            peakAt = s.time;
        }
    watch.samples[watch.next] = {now, pooled};
    watch.next = (watch.next + 1) % static_cast<int>(std::size(watch.samples));
    watch.count = std::min(watch.count + 1, static_cast<int>(std::size(watch.samples)));
    if (peak - pooled < std::max(8, peak / 3))
        return;
    int evictions{};
    for (int i = 0; i < std::min(watch.evictions, static_cast<int>(std::size(watch.evicted))); ++i)
        evictions += watch.evicted[i] >= peakAt - Watch::window;
    Vec player{};
    PlayerPosition(player);
    char line[640];
    std::snprintf(line, sizeof(line), "Pedestrian wipe: %d to %d pooled pedestrians in %.1f s at (%.0f, %.0f). Spawning "
        "%s%s, region change %s, character models unloaded or replaced %d, longest frame %.1f s, pedestrian despawn "
        "radius %.0f m, %.0f km/h.", peak, pooled, now - peakAt, player.x, player.z,
        watch.held ? "held by " : "running", watch.held ? watch.reason : "",
        now - watch.regionChanged <= Watch::window * 2 ? "yes" : "no", evictions,
        now - watch.longestFrameAt <= Watch::window ? watch.longestFrame : 0.0f,
        Field<float>(sim, PeopleRing + RingDespawnRadius), world.speed * 3.6f);
    logFile.Write(line);
    // Start over from the new count so one wipe logs once.
    watch.samples[0] = {now, pooled};
    watch.next = watch.count = 1;
}

/// Watches a world frame for spawning holds and pedestrian wipes.
void WatchFrame(BYTE* sim)
{
    __try
    {
        BYTE* manager = SpawnManager();
        if (manager && manager + 0xA00 == sim && logFile.Enabled())
        {
            const double now = static_cast<double>(GetTickCount64()) / 1000.0;
            const float frame = watch.last > 0 ? static_cast<float>(now - watch.last) : 0;
            watch.last = now;
            if (frame > watch.longestFrame || now - watch.longestFrameAt > Watch::window)
            {
                watch.longestFrame = frame;
                watch.longestFrameAt = now;
            }
            const int region[2]{Field<int>(sim, SpawnerRegion), Field<int>(sim, SpawnerRegion + 4)};
            if (watch.primed && (region[0] != watch.region[0] || region[1] != watch.region[1]))
                watch.regionChanged = now;
            watch.region[0] = region[0];
            watch.region[1] = region[1];
            WatchModels(manager, now);
            const int pooled = PooledInUseCount(sim);
            if (watch.primed && !std::exchange(watch.spawned, false))
            {
                if (!watch.held)
                {
                    watch.held = true;
                    watch.holdStart = now;
                    watch.cooldown = watch.timer = 0;
                    watch.timerPriority = -1;
                    watch.pooledAtHold = pooled;
                }
                watch.reason = HoldReason(manager, sim);
            }
            else if (watch.held)
            {
                watch.held = false;
                if (now - watch.holdStart >= 2)
                {
                    char line[400];
                    std::snprintf(line, sizeof(line), "Spawning held for %.1f s, last by %s (character cooldown up to "
                        "%.1f s of %.1f s, vehicle request timer up to %.1f s of %.1f s at priority %d). Pooled "
                        "pedestrians %d to %d.", now - watch.holdStart, watch.reason, watch.cooldown,
                        Field<float>(manager, CooldownDuration), watch.timer, Field<float>(manager, RequestWait),
                        watch.timerPriority, watch.pooledAtHold, pooled);
                    logFile.Write(line);
                }
            }
            if (pooled >= 0)
                WatchWipes(sim, now, pooled);
            ProbeSpeeds(sim, now);
            SampleBehaviour(sim, now);
            ScanPoseBinding(sim, now);
            watch.primed = true;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

/// Watches every world frame for spawning holds and pedestrian wipes, then runs the frame.
void __fastcall WorldFrame(BYTE* sim, void*)
{
    const jc2::HandlerScope handler("LivingPanau::Frame");
    if (!cpu.thread)
        cpu.thread = GetCurrentThreadId();
    if (GetCurrentThreadId() == cpu.thread)
    {
        cpu.slowestFrame = std::max(cpu.slowestFrame, cpu.total - cpu.frameStart);
        cpu.frameStart = cpu.total;
        ++cpu.frames;
    }
    const CpuScope clock("WorldFrame");
    WatchFrame(sim);
    Next<void(__thiscall*)(BYTE*)>(FrameSite)(sim);
}

int extraPasses{};

/// Runs one stock spawn pass, timing the extra passes Living Panau adds after the first.
template<class F>
void SpawnPass(const F& spawn, BYTE* sim, int pass)
{
    const LONGLONG start = pass ? CpuNow() : 0;
    spawn(sim);
    if (pass)
        cpu.extra += CpuNow() - start;
}
/// True inside the ambient vehicle pass. Heat and mission spawns keep stock placement.
bool ambientPass{};

/// Picks one road entry without changing the game's entry or respawn timers.
void PickRoadEntry(BYTE* sim, bool passOpen)
{
    auto& variety = world.variety;
    variety.picked = nullptr;
    variety.candidate = nullptr;
    if (!passOpen || next[VehicleEntrySite] != reinterpret_cast<DWORD>(At<BYTE*>(VehicleEntryReadyVa)) ||
        next[EntryTimerSite] != reinterpret_cast<DWORD>(At<BYTE*>(EntryTimerVa)))
        return;
    BYTE* road = CategoryAt(sim, Road);
    const int count = Field<int>(road, CategoryEntryCount);
    if (count <= 0 || count > static_cast<int>(MaxEntries))
        return;
    RoadVariety::Candidate candidates[MaxEntries]{};
    const auto ready = At<bool(__thiscall*)(BYTE*)>(VehicleEntryReadyVa);
    const auto elapsed = At<bool(__thiscall*)(BYTE*)>(EntryTimerVa);
    for (int i = 0; i < count; ++i)
        if (BYTE* entry = Field<BYTE*>(road, CategoryEntries + 4 * i))
            candidates[i] = {entry, ready(entry) && elapsed(entry + EntryTimer)};
    const double draw = std::generate_canonical<double, 32>(variety.random);
    variety.picked = variety.selection.Pick(candidates, count, Seconds(), draw);
}

void __fastcall VehicleSpawn(BYTE* sim, void*)
{
    const jc2::HandlerScope handler("LivingPanau::Vehicles");
    const CpuScope clock("VehicleSpawn");
    watch.spawned = true;
    extraPasses = SafeTick(sim);
    const auto spawn = Next<void(__thiscall*)(BYTE*)>(VehicleSite);
    ambientPass = true;
    for (int i = 0; i <= extraPasses; ++i)
    {
        const unsigned open = world.roadGates.open;
        TallyRoadGate(sim);
        world.passReady = false;
        PickRoadEntry(sim, world.roadGates.open != open);
        SpawnPass(spawn, sim, i);
        if (world.roadGates.open != open && !world.passReady)
        {
            --world.roadGates.open;
            ++world.roadGates.noSpawner;
        }
    }
    ambientPass = false;
    world.bursts += extraPasses ? 1 : 0;
}

void __fastcall PeopleSpawn(BYTE* sim, void*)
{
    const jc2::HandlerScope handler("LivingPanau::People");
    const CpuScope clock("PeopleSpawn");
    const auto spawn = Next<void(__thiscall*)(BYTE*)>(PeopleSite);
    for (int i = 0; i <= extraPasses; ++i)
    {
        const unsigned open = world.peopleGates.open;
        TallyPeopleGate(sim);
        world.passReady = false;
        SpawnPass(spawn, sim, i);
        if (world.peopleGates.open != open && !world.passReady)
        {
            --world.peopleGates.open;
            ++world.peopleGates.noSpawner;
        }
    }
}

void __fastcall ParkedSpawn(BYTE* sim, void*)
{
    const jc2::HandlerScope handler("LivingPanau::Parked");
    const CpuScope clock("ParkedSpawn");
    // Each pass tries one category in turn, so three passes cover road, sea and air.
    const auto spawn = Next<void(__thiscall*)(BYTE*)>(ParkedSite);
    for (int i = 0; i <= extraPasses; ++i)
        SpawnPass(spawn, sim, i);
}

/// Reads the active camera. Returns false without a perspective camera.
bool ReadView(View& view)
{
    const auto* cameras = *At<const BYTE* const*>(CameraWorldVa);
    const BYTE* camera = cameras ? *reinterpret_cast<const BYTE* const*>(cameras + CameraOverride) : nullptr;
    if (!camera && cameras)
        camera = *reinterpret_cast<const BYTE* const*>(cameras + CameraActive);
    if (!camera)
        return false;
    float m[16], p[16];
    std::memcpy(m, camera + 0x24, sizeof(m));
    std::memcpy(p, camera + 0xA4, sizeof(p));
    const float fov = *reinterpret_cast<const float*>(camera + CameraFieldOfView);
    if (!(fov > 0.05f && fov < 3.0f))
        return false;
    // The projection's diagonal gives the aspect ratio when the game has filled it.
    const float aspect = p[0] > 0 && p[5] > 0 && std::isfinite(p[0]) && std::isfinite(p[5]) ? p[5] / p[0] : 16.0f / 9;
    for (int i = 0; i < 3; ++i)
    {
        view.right[i] = m[i];
        view.up[i] = m[4 + i];
        view.back[i] = m[8 + i];
        view.origin[i] = m[12 + i];
    }
    view.tanHalfHeight = std::tan(fov / 2);
    view.tanHalfWidth = view.tanHalfHeight * aspect;
    return std::isfinite(view.origin[0]) && std::isfinite(view.back[0]);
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
        ++world.funnel.viewChecks;
        if (!ReadView(view))
        {
            ++world.funnel.viewMisses;
            return false;
        }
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
    const CpuScope clock("PickRoadPoint");
    const auto pick = Next<const float*(__cdecl*)(void*, DWORD, void*, void*, void*)>(RoadSite);
    const float* point = pick(out, lane, segment, position, heading);
    ++world.roadPoints;
    if (!ambientPass)
        return point;
    if (!point)
        return point;
    if (options.hiddenRange > 0 &&
        Visible(point, static_cast<float>(options.hiddenRange), SightLine::vehicleHeight, world.coveredRoad))
    {
        ++world.hidden;
        return rejectedPoint;
    }
    if (Crowded(world.newRoad, point, world.roadSpacing, driveSpeed))
    {
        ++world.roadSpread.kept;
        return rejectedPoint;
    }
    NoteSpawn(world.newRoad, world.roadSpread, point);
    return point;
}

/// Drops an ambient pedestrian spawn in plain view inside the hidden pedestrian range.
/// <remarks>Covers local spawn area and fallback spawns. Smart object spots were tested when found. A dropped spawn is
/// retried on a later pass, as when the stock check rejects it.</remarks>
bool __fastcall CheckPedestrian(void* list, void*, float age, const float* position, float radius, int a, int b)
{
    const jc2::HandlerScope handler("LivingPanau::PedestrianCheck");
    const CpuScope clock("CheckPedestrian");
    const auto check = Next<bool(__thiscall*)(void*, float, const float*, float, int, int)>(PedestrianSite);
    ++world.funnel.peopleChecks;
    if (check(list, age, position, radius, a, b))
    {
        ++world.funnel.peopleRejected;
        return true;
    }
    ++world.peoplePoints;
    if (!position)
        return false;
    // A smart object spot reaching this check is out of view or past SmartInViewRange, and apart from new pedestrians.
    if (std::exchange(world.smartSpot, false))
    {
        ++world.sources.smartFar;
        NoteSpawn(world.newPeople, world.peopleSpread, position);
        return false;
    }
    if (Crowded(world.newPeople, position, world.peopleSpacing, walkSpeed))
    {
        ++world.peopleSpread.kept;
        return true;
    }
    if (options.hiddenPedestrianRange > 0 &&
        Visible(position, static_cast<float>(options.hiddenPedestrianRange), SightLine::pedestrianHeight,
                world.coveredPeople))
    {
        ++world.hiddenPeople;
        return true;
    }
    NoteSpawn(world.newPeople, world.peopleSpread, position);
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
    const CpuScope clock("MatchDisableEvent");
    const bool match = Next<bool(__cdecl*)(const void*, void**)>(DisableSite)(event, list);
    if (match && logFile.Enabled())
        LogSpawnSetEvent(reinterpret_cast<const BYTE*>(list) - SpawnSetDisableList, event, false);
    return match;
}

bool __cdecl MatchEnableEvent(const void* event, void** list)
{
    const CpuScope clock("MatchEnableEvent");
    const bool match = Next<bool(__cdecl*)(const void*, void**)>(EnableSite)(event, list);
    if (match && logFile.Enabled())
        LogSpawnSetEvent(reinterpret_cast<const BYTE*>(list) - SpawnSetEnableList, event, true);
    return match;
}

/// Registers pad spawn sets as their loader enables them.
void __fastcall LoadSpawnSet(BYTE* set, void*, bool enable)
{
    const jc2::HandlerScope handler("LivingPanau::SpawnSetLoad");
    const CpuScope clock("LoadSpawnSet");
    RegisterPad(set);
    Next<void(__thiscall*)(BYTE*, bool)>(LoadSite)(set, enable);
}

/// Drops a spawn set from the pad registry before it is destroyed.
template<Site site>
void __fastcall DestroySpawnSet(BYTE* set, void*)
{
    const jc2::HandlerScope handler("LivingPanau::SpawnSetDestroy");
    const CpuScope clock("DestroySpawnSet");
    UnregisterPad(set);
    UnregisterGarrison(set);
    Next<void(__thiscall*)(BYTE*)>(site)(set);
}

/// MSVC 2008 std::string, as the game passes team file names.
struct GameString
{
    void* proxy;
    union
    {
        char text[16];
        char* data;
    };
    size_t size, capacity;

    const char* c_str() const { return capacity >= 16 ? data : text; }
};
static_assert(sizeof(GameString) == 0x1C);

/// Spawn set and stock size of a location squad a team loads, or a size of 0.
struct SquadLoad
{
    BYTE* set;
    int site, stock;
};

SquadLoad ReadSquadLoad(const BYTE* team, const GameString* name)
{
    __try
    {
        if (*reinterpret_cast<const BYTE* const*>(team) != At<const BYTE*>(TeamVtable) ||
            !garrisons::LocationContext(*reinterpret_cast<const int*>(team + TeamContext)))
            return {};
        BYTE* set = *reinterpret_cast<BYTE* const*>(team + TeamSet);
        if (!set || *reinterpret_cast<const BYTE* const*>(set) != At<const BYTE*>(SpawnSetVtable) || name->size >= MAX_PATH)
            return {};
        const int stock = garrisons::SquadSize(name->c_str());
        if (!stock)
            return {};
        const auto* position = reinterpret_cast<const float*>(set + SpawnSetPosition);
        const int site = garrisons::GarrisonSite(position[0], position[2]);
        return site < 0 ? SquadLoad{} : SquadLoad{set, site, stock};
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return {};
    }
}

/// Loads a larger location squad file in place of the deployed one, as large as the Locations preset asks and a
/// loaded file allows.
/// <param name="out">Team resource handle: the team and its reference count, both null when the file is not loaded.</param>
void* __fastcall FindTeam(void* store, void*, void** out, const GameString* name)
{
    const jc2::HandlerScope handler("LivingPanau::TeamFind");
    const CpuScope clock("FindTeam");
    using Find = void*(__thiscall*)(void*, void**, const GameString*);
    const auto find = Next<Find>(TeamFindSite);
    BYTE* team = *reinterpret_cast<BYTE**>(reinterpret_cast<BYTE*>(out) - TeamLoaderFrame);
    const SquadLoad squad = ReadSquadLoad(team, name);
    if (!squad.set)
        return find(store, out, name);
    for (int size = garrisons::SquadTarget(squad.stock, options.locations); size > squad.stock; --size)
    {
        char path[MAX_PATH];
        if (!garrisons::ResizeSquad(name->c_str(), size, path, sizeof(path)))
            break;
        GameString larger{name->proxy, {}, name->size, std::max<size_t>(name->size, 15)};
        if (larger.capacity >= 16)
            larger.data = path;
        else
            std::memcpy(larger.text, path, name->size + 1);
        void* result = find(store, out, &larger);
        if (out[0])
        {
            RegisterGarrison(squad.set, team, squad.site, squad.stock, size);
            return result;
        }
    }
    void* result = find(store, out, name);
    if (out[0])
        RegisterGarrison(squad.set, team, squad.site, squad.stock, squad.stock);
    return result;
}

/// Hands squads at completed locations to the holding faction before the team lists its member models.
void __fastcall ListTeamModels(BYTE* team, void*)
{
    const jc2::HandlerScope handler("LivingPanau::TeamModels");
    const CpuScope clock("ListTeamModels");
    GiveGarrison(team);
    Next<void(__thiscall*)(BYTE*)>(TeamModelsSite)(team);
}

/// Widens civilian smart object trigger boxes to the reach of the area preset, so walkers passing nearby enter them.
/// <param name="size">Box half-extents in metres, Y up.</param>
void* __fastcall BuildTriggerBox(BYTE* shape, void*, const float* size)
{
    const jc2::HandlerScope handler("LivingPanau::TriggerBox");
    const CpuScope clock("BuildTriggerBox");
    using Build = void*(__thiscall*)(BYTE*, const float*);
    const auto build = Next<Build>(TriggerBoxSite);
    if (*reinterpret_cast<const BYTE* const*>(shape - TriggerShape) != At<const BYTE*>(CivilianTriggerVtable))
        return build(shape, size);
    ++world.walkUps.boxes;
    const float reach = SmartReach(options.presets.At(AreaOf(world.place, world.climate)));
    if (!(reach > size[0] || reach > size[2]))
        return build(shape, size);
    ++world.walkUps.widened;
    const float wide[3]{std::max(size[0], reach), size[1], std::max(size[2], reach)};
    return build(shape, wide);
}

/// Counts ambient pedestrian creates and the pedestrians they return.
void* __fastcall CreatePedestrian(BYTE* sim, void*, const void** out, void* a, void* b, void* c, void* d, void* e)
{
    const jc2::HandlerScope handler("LivingPanau::PedestrianCreate");
    const CpuScope clock("CreatePedestrian");
    using Create = void*(__thiscall*)(BYTE*, const void**, void*, void*, void*, void*, void*);
    void* result = Next<Create>(PedestrianCreateSite)(sim, out, a, b, c, d, e);
    ++world.funnel.peopleCreates;
    world.funnel.peopleCreated += out && *out;
    // A spawn area makes a spawn area pedestrian, a found smart object a smart object pedestrian, else a roadside one.
    const int kind = e ? 2 : d && *static_cast<void* const*>(d) ? 1 : 0;
    ++world.sources.creates[kind];
    world.sources.created[kind] += out && *out;
    return result;
}

/// Notes a spawner ready to build a character during a pass, and tallies what held back one that is not.
template<Site S>
bool __fastcall SpawnerReady(BYTE* spawner, void*)
{
    const CpuScope clock("SpawnerReady");
    const bool ready = Next<bool(__thiscall*)(BYTE*)>(S)(spawner);
    world.passReady |= ready;
    ++world.spawners.checks;
    if (ready)
        ++world.spawners.ready;
    else
        TallyUnreadySpawner(spawner);
    return ready;
}

/// Returns the smart object finder's entry for an object, or null.
BYTE* SmartEntry(BYTE* finder, const void* object)
{
    BYTE* first = Field<BYTE*>(finder, 4);
    BYTE* last = Field<BYTE*>(finder, 8);
    if (!object || !first || last <= first || last - first > 0x20 * 65536)
        return nullptr;
    for (BYTE* entry = first; entry < last; entry += 0x20)
        if (Field<const void*>(entry, 0) == object)
            return entry;
    return nullptr;
}

/// Marks a smart object finder entry used now, so the finder skips it for its reuse time and offers the next one.
void MarkSmartEntryUsed(BYTE* entry)
{
    BYTE* clock = *At<BYTE**>(GameClockVa) + 4;
    Field<DWORD>(entry, SmartEntryUsed) = At<DWORD(__thiscall*)(BYTE*, bool)>(GameClockMsVa)(clock, false);
}

/// True when the pedestrian create would find a found smart object spot blocked. Marks the spot used so the finder
/// offers the next one.
/// <param name="spot">The finder's weak reference to the smart object: object interface, then control block.</param>
bool SmartSpotBlocked(BYTE* finder, void* const* spot)
{
    __try
    {
        if (!*At<const BYTE*>(SmartObjectsTestedVa))
            return false;
        BYTE* object = static_cast<BYTE*>(spot[0]);
        BYTE* control = static_cast<BYTE*>(spot[1]);
        if (!object || !control || Field<LONG>(control, 4) <= 0)
            return false;
        // The create's strong reference: the object, then the control block.
        void* holder[2]{object - 4, control};
        if (!At<bool(__cdecl*)(void*, void**, int)>(SmartObjectTestVa)(nullptr, holder, 11))
            return false;
        if (BYTE* entry = SmartEntry(finder, object))
            MarkSmartEntryUsed(entry);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

/// True when a found smart object spot is in plain view within SmartInViewRange of the camera. Marks the spot used so
/// the finder offers the next one, which favours spots out of view.
bool SmartSpotNear(BYTE* finder, void* const* spot)
{
    const float range = std::min(SmartInViewRange, static_cast<float>(options.hiddenPedestrianRange));
    if (range <= 0)
        return false;
    __try
    {
        BYTE* entry = SmartEntry(finder, spot[0]);
        if (!entry || !Visible(&Field<float>(entry, SmartEntryPosition), range, SightLine::pedestrianHeight,
                               world.coveredPeople))
            return false;
        MarkSmartEntryUsed(entry);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

/// True when a found smart object spot is within the spacing of a new pedestrian. Marks the spot used so the finder
/// offers the next one.
bool SmartSpotCrowded(BYTE* finder, void* const* spot)
{
    __try
    {
        BYTE* entry = SmartEntry(finder, spot[0]);
        if (!entry || !Crowded(world.newPeople, &Field<float>(entry, SmartEntryPosition), world.peopleSpacing, walkSpeed))
            return false;
        MarkSmartEntryUsed(entry);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

/// Counts pedestrian spot searches at smart objects and what they found. A blocked spot, or one in plain view near the
/// camera, counts as not found, so the pass tries a local spawn area and the roadside in the same frame.
bool __fastcall FindSmartObject(BYTE* finder, void*, void* ring, void** out)
{
    const CpuScope clock("FindSmartObject");
    const bool found = Next<bool(__thiscall*)(BYTE*, void*, void**)>(SmartObjectSite)(finder, ring, out);
    ++world.sources.smartTries;
    world.smartSpot = false;
    if (!found)
        return false;
    if (SmartSpotBlocked(finder, out))
    {
        ++world.sources.smartBlocked;
        return false;
    }
    if (SmartSpotNear(finder, out))
    {
        ++world.sources.smartNear;
        return false;
    }
    if (SmartSpotCrowded(finder, out))
    {
        ++world.peopleSpread.keptSmart;
        return false;
    }
    ++world.sources.smart;
    world.smartSpot = true;
    return true;
}

/// Counts pedestrian spot searches in local spawn areas and what they found.
void* __fastcall FindSpawnArea(void* areas, void*, void* ring, void* out)
{
    const CpuScope clock("FindSpawnArea");
    void* area = Next<void*(__thiscall*)(void*, void*, void*)>(SpawnAreaSite)(areas, ring, out);
    ++world.sources.areaTries;
    world.sources.area += area != nullptr;
    return area;
}

/// Counts roadside pedestrian spot searches and what they found.
bool __fastcall FindRoadside(BYTE* sim, void*, void* transform, void* out)
{
    const CpuScope clock("FindRoadside");
    const bool found = Next<bool(__thiscall*)(BYTE*, void*, void*)>(RoadsideSite)(sim, transform, out);
    ++world.sources.roadsideTries;
    world.sources.roadside += found;
    world.sources.noRoads += !found && Field<int>(sim, RoadSegmentsFound) == 0;
    return found;
}

/// Counts road segments the roadside search drops for having no pedestrian navigation lane.
bool __cdecl FindRoadLane(void* segment, WORD* lane)
{
    const CpuScope clock("FindRoadLane");
    const bool found = Next<bool(__cdecl*)(void*, WORD*)>(RoadLaneSite)(segment, lane);
    world.sources.noLane += !found;
    return found;
}

/// Counts road segments the roadside search drops for having no room beside the road.
bool __cdecl FindRoadRoom(void* segment, DWORD lane, float width)
{
    const CpuScope clock("FindRoadRoom");
    const bool room = Next<bool(__cdecl*)(void*, DWORD, float)>(RoadRoomSite)(segment, lane, width);
    world.sources.noRoom += !room;
    return room;
}

/// Counts road vehicle entry checks and tallies what held back an entry that is not ready.
bool __fastcall VehicleEntryReady(BYTE* entry, void*)
{
    const CpuScope clock("VehicleEntryReady");
    const bool ready = Next<bool(__thiscall*)(BYTE*)>(VehicleEntrySite)(entry);
    ++world.roadChecks.entries;
    if (!ready)
    {
        ++world.roadChecks.entryHeld;
        TallyUnreadyEntry(entry);
        return false;
    }
    if (!ambientPass)
        return true;
    auto& v = world.variety;
    if (v.selection.Contains(entry))
    {
        if (v.picked && v.picked != entry)
        {
            ++v.refused;
            return false;
        }
        v.candidate = entry;
    }
    return true;
}

/// Counts road vehicle entries still waiting out their respawn delay.
bool __fastcall EntryTimerDone(BYTE* timer, void*)
{
    const CpuScope clock("EntryTimerDone");
    const bool done = Next<bool(__thiscall*)(BYTE*)>(EntryTimerSite)(timer);
    world.roadChecks.cooling += !done;
    return done;
}

/// Counts road spawner Spawn calls and spawners with no segment to offer.
void __fastcall StartRoadSpawn(BYTE* spawner, void*, void* transform)
{
    const CpuScope clock("StartRoadSpawn");
    TallyRoadSpawner(spawner);
    Next<void(__thiscall*)(BYTE*, void*)>(RoadStartSite)(spawner, transform);
}

/// Counts road spawns dropped because the driver's spawner cannot build a character now.
bool __fastcall RoadDriverReady(BYTE* spawner, void*)
{
    const CpuScope clock("RoadDriverReady");
    const bool ready = Next<bool(__thiscall*)(BYTE*)>(RoadDriverSite)(spawner);
    world.roadChecks.noDriver += !ready;
    return ready;
}

/// Counts road spawns dropped because the picked segment is not loaded.
bool __fastcall FindRoadSegment(void* roads, void*, DWORD key, DWORD part, void* out)
{
    const CpuScope clock("FindRoadSegment");
    const bool found = Next<bool(__thiscall*)(void*, DWORD, DWORD, void*)>(RoadSegmentSite)(roads, key, part, out);
    world.roadChecks.segmentGone += !found;
    return found;
}

/// Counts road spawns dropped because the picked segment has no lane.
bool __cdecl FindRoadSpawnLane(void* segment, WORD* lane)
{
    const CpuScope clock("FindRoadSpawnLane");
    const bool found = Next<bool(__cdecl*)(void*, WORD*)>(RoadSpawnLaneSite)(segment, lane);
    world.roadChecks.noLane += !found;
    return found;
}

/// Counts road spawns dropped because the vehicle does not fit the picked segment.
bool __cdecl FitRoadSpot(void* segment, DWORD lane, float length)
{
    const CpuScope clock("FitRoadSpot");
    const bool fits = Next<bool(__cdecl*)(void*, DWORD, float)>(RoadFitSite)(segment, lane, length);
    world.roadChecks.tooShort += !fits;
    return fits;
}

/// Counts ambient road vehicle creates and the vehicles they return.
/// Records an ambient road spawn for road vehicle variety.
void NoteRoadModel(DWORD model)
{
    auto& v = world.variety;
    if (v.candidate)
        v.selection.Spawned(v.candidate, Seconds());
    v.streak = model == v.lastModel ? v.streak + 1 : 1;
    v.lastModel = model;
    v.longest = std::max(v.longest, v.streak);
    for (int i = 0; i < v.modelCount; ++i)
        if (v.models[i].model == model)
            return ++v.models[i].spawns, void();
    if (v.modelCount < static_cast<int>(std::size(v.models)))
        v.models[v.modelCount++] = {model, 1};
}

void* __fastcall CreateRoadVehicle(void* manager, void*, const void** out, unsigned category, const void* properties,
                                   const DWORD* model, unsigned flags, void* text)
{
    const jc2::HandlerScope handler("LivingPanau::VehicleCreate");
    const CpuScope clock("CreateRoadVehicle");
    using Create = void*(__thiscall*)(void*, const void**, unsigned, const void*, const DWORD*, unsigned, void*);
    void* result = Next<Create>(VehicleCreateSite)(manager, out, category, properties, model, flags, text);
    if (ambientPass)
    {
        ++world.funnel.roadCreates;
        world.funnel.roadCreated += out && *out;
        if (out && *out)
            NoteRoadModel(model ? *model : 0);
    }
    return result;
}

/// Times the shared clip clocks.
void __fastcall AdvanceClipClocks(BYTE* poses, void*, float dt)
{
    const jc2::HandlerScope handler("LivingPanau::ClipClocks");
    const LONGLONG start = CpuNow();
    Next<void(__thiscall*)(BYTE*, float)>(ClipClockSite)(poses, dt);
    gameCpu.clocks += CpuNow() - start;
}

/// Times the character task flush.
void __cdecl FlushCharacterTasks()
{
    const jc2::HandlerScope handler("LivingPanau::TaskFlush");
    const LONGLONG start = CpuNow();
    Next<void(__cdecl*)()>(TaskFlushSite)();
    gameCpu.flush += CpuNow() - start;
}


/// Collects the pooled ambient pedestrians, sorted, for this frame's phase updates.
void CollectPooled(BYTE* sim)
{
    auto& pooled = phaseThrottle.pooled;
    pooled.clear();
    const auto* pool = sim ? Field<const BYTE*>(sim, PedestrianPool) : nullptr;
    const auto* first = pool ? *reinterpret_cast<const BYTE* const* const*>(pool + PoolBegin) : nullptr;
    const auto* last = pool ? *reinterpret_cast<const BYTE* const* const*>(pool + PoolEnd) : nullptr;
    for (auto entry = first; first && last > first && entry < last; entry += 2)
        if (*entry && (*entry)[PooledInUse])
            if (const auto* character = *reinterpret_cast<const BYTE* const*>(*entry + AgentCharacter))
                pooled.push_back(character);
    std::sort(pooled.begin(), pooled.end());
}

/// Runs one character phase like 0x705D40, updating pooled pedestrians away from the camera every 2nd to 4th frame
/// with the time step summed over the frames they skip.
void RunPhases(int phase, float dt)
{
    auto& t = phaseThrottle;
    const BYTE* manager = *At<const BYTE* const*>(CharacterManagerVa);
    if (!manager || *At<const int*>(GameStateVa) != 3)
        return;
    if (phase == 2)
    {
        // Average the other characters' phase time over about half a second.
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        const double frameMs = t.frameOthers * 1000.0 / static_cast<double>(frequency.QuadPart);
        t.othersAverage += (frameMs - t.othersAverage) * 0.03;
        t.frameOthers = 0;
        ++t.frame;
        BYTE* sim = SpawnManager() ? SpawnManager() + 0xA00 : nullptr;
        CollectPooled(sim);
        // Drop the schedule of characters gone for a second or more.
        if (t.frame % 64 == 0)
            for (auto it = t.slow.begin(); it != t.slow.end();)
                it = t.frame - it->second.frame > 64 ? t.slow.erase(it) : std::next(it);
    }
    View view{};
    const bool haveView = phase == 2 && ReadView(view);
    const auto* list = reinterpret_cast<BYTE* const*>(manager + ManagerCharacters);
    BYTE* const* const begin = reinterpret_cast<BYTE* const*>(list[0]);
    BYTE* const* const end = reinterpret_cast<BYTE* const*>(list[1]);
    using Update = void(__thiscall*)(void*, float, int, BYTE*);
    for (auto it = begin; it != end; ++it)
    {
        BYTE* character = *it ? *it - CharacterInterface0 : nullptr;
        if (!character || !(character[PhaseFlags] & 4) || !(character[PhaseActive] & 0x20) || (character[PhaseSkip] & 1))
            continue;
        void* component = *reinterpret_cast<void**>(character + PhaseComponent);
        const auto update = reinterpret_cast<Update>((*reinterpret_cast<void***>(component))[4]);
        float step = dt;
        if (std::binary_search(t.pooled.begin(), t.pooled.end(), character))
        {
            auto& s = t.slow[character];
            if (phase == 2)
            {
                int interval = 1;
                if (haveView)
                {
                    float at[3];
                    std::memcpy(at, character + 0x18C, sizeof(at));
                    const float distance = std::hypot(at[0] - view.origin[0], at[2] - view.origin[2]);
                    interval = PhaseInterval(distance, InView(view, at, 2000));
                }
                s.pending += dt;
                s.due = PhaseDue(t.frame, static_cast<unsigned>(reinterpret_cast<DWORD>(character) >> 4), interval);
                s.frame = t.frame;
                t.throttled += interval > 1;
            }
            if (!s.due || s.frame != t.frame)
            {
                ++t.skips;
                continue;
            }
            step = s.pending;
            if (phase == 3)
                s.pending = 0;
        }
        ++t.runs;
        const LONGLONG start = CpuNow();
        update(component, step, phase, character);
        const LONGLONG spent = CpuNow() - start;
        if (character == LocalActor())
            t.player += spent;
        else
        {
            t.others += spent;
            t.frameOthers += spent;
        }
    }
}

/// Times one character update phase, running it through RunPhases unless another mod hooked the call.
template<Site S>
void __fastcall RunCharacterPhase(void* update, void*, int phase, float dt)
{
    const jc2::HandlerScope handler("LivingPanau::CharacterPhase");
    const LONGLONG start = CpuNow();
    if (next[S] == reinterpret_cast<DWORD>(At<BYTE*>(CharacterPhaseVa)))
        RunPhases(phase, dt);
    else
        Next<void(__thiscall*)(void*, int, float)>(S)(update, phase, dt);
    gameCpu.phases += CpuNow() - start;
}

/// Times the shared pose jobs.
void __fastcall QueuePoseJobs(BYTE* poses, void*)
{
    const jc2::HandlerScope handler("LivingPanau::PoseJobs");
    const LONGLONG start = CpuNow();
    Next<void(__thiscall*)(BYTE*)>(PoseJobSite)(poses);
    gameCpu.poses += CpuNow() - start;
    ++gameCpu.frames;
}

/// Times one character's post update.
void __fastcall PostUpdateCharacter(BYTE* character, void*, float dt)
{
    const jc2::HandlerScope handler("LivingPanau::PostUpdate");
    const LONGLONG start = CpuNow();
    Next<void(__thiscall*)(BYTE*, float)>(PostUpdateSite)(character, dt);
    gameCpu.post += CpuNow() - start;
    ++gameCpu.postCalls;
}

/// Lets ambient spawning go ahead once failed higher-priority requests have held it for gateHold seconds.
template<Site S>
bool __fastcall AmbientSpawnGate(BYTE* manager, void*, int type, int priority)
{
    const jc2::HandlerScope handler("LivingPanau::SpawnGate");
    const CpuScope clock("AmbientSpawnGate");
    const bool open = Next<bool(__thiscall*)(BYTE*, int, int)>(S)(manager, type, priority);
    double& since = spawnGates.heldSince[S == CharacterGateSite];
    double& let = spawnGates.letAt[S == CharacterGateSite];
    if (open)
    {
        since = 0;
        return true;
    }
    const double now = Seconds();
    if (!since)
        since = now;
    if (now - since < gateHold || now - let < gatePace)
    {
        ++spawnGates.held;
        return false;
    }
    let = now;
    ++spawnGates.letThrough;
    return true;
}

/// Counts walk-ups refused because the smart object was left less than the action cooldown ago.
bool __fastcall UsedRecently(BYTE* object, void*, float cooldown)
{
    const jc2::HandlerScope handler("LivingPanau::WalkUpRecent");
    const bool recent = Next<bool(__thiscall*)(BYTE*, float)>(RecentUseSite)(object, cooldown);
    world.walkUps.recentlyUsed += recent;
    return recent;
}

/// Counts walk-ups refused by an approach check.
template<Site S>
bool __fastcall ApproachCheck(BYTE* object, void*, BYTE* entering)
{
    const jc2::HandlerScope handler("LivingPanau::WalkUpApproach");
    const bool pass = Next<bool(__thiscall*)(BYTE*, BYTE*)>(S)(object, entering);
    (S == ApproachFirstSite ? world.walkUps.approachFirst : world.walkUps.approachSecond) += !pass;
    return pass;
}

/// Counts walk-ups refused when reserving the smart object.
bool __fastcall ReserveSmartObject(BYTE* action, void*, BYTE* entering, void* object)
{
    const jc2::HandlerScope handler("LivingPanau::WalkUpReserve");
    const bool pass = Next<bool(__thiscall*)(BYTE*, BYTE*, void*)>(ReserveSite)(action, entering, object);
    world.walkUps.reserveFailed += !pass;
    return pass;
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
    {0x522E59, reinterpret_cast<void*>(&CreatePedestrian), 0xE8, {}, 5},
    {0x79AC1D, reinterpret_cast<void*>(&CreateRoadVehicle), 0xE8, {}, 5},
    {0x522BC9, reinterpret_cast<void*>(&SpawnerReady<PedestrianReadySite>), 0xE8, {}, 5},
    {0x7B8323, reinterpret_cast<void*>(&SpawnerReady<VehicleReadySite>), 0xE8, {}, 5},
    {0x522C14, reinterpret_cast<void*>(&FindSmartObject), 0xE8, {}, 5},
    {0x522CBF, reinterpret_cast<void*>(&FindSpawnArea), 0xE8, {}, 5},
    {0x522DC9, reinterpret_cast<void*>(&FindRoadside), 0xE8, {}, 5},
    {0x71E6E4, reinterpret_cast<void*>(&FindRoadLane), 0xE8, {}, 5},
    {0x71E759, reinterpret_cast<void*>(&FindRoadRoom), 0xE8, {}, 5},
    {0x7B8413, reinterpret_cast<void*>(&VehicleEntryReady), 0xE8, {}, 5},
    {0x7B8423, reinterpret_cast<void*>(&EntryTimerDone), 0xE8, {}, 5},
    {0x79A251, reinterpret_cast<void*>(&StartRoadSpawn), 0xE8, {}, 5},
    {0x79A262, reinterpret_cast<void*>(&RoadDriverReady), 0xE8, {}, 5},
    {0x79A43D, reinterpret_cast<void*>(&FindRoadSegment), 0xE8, {}, 5},
    {0x79A463, reinterpret_cast<void*>(&FindRoadSpawnLane), 0xE8, {}, 5},
    {0x79A49D, reinterpret_cast<void*>(&FitRoadSpot), 0xE8, {}, 5},
    {0x5F857C, reinterpret_cast<void*>(&FindTeam), 0xE8, {}, 5},
    {0x5F9D0F, reinterpret_cast<void*>(&ListTeamModels), 0xE8, {}, 5},
    {0x85F2D0, reinterpret_cast<void*>(&BuildTriggerBox), 0xE8, {}, 5},
    {0x58448A, reinterpret_cast<void*>(&WorldFrame), 0xE8, {}, 5},
    {0x5BF51A, reinterpret_cast<void*>(&AdvanceClipClocks), 0xE8, {}, 5},
    {0x5BF51F, reinterpret_cast<void*>(&FlushCharacterTasks), 0xE8, {}, 5},
    {0x5BF52F, reinterpret_cast<void*>(&RunCharacterPhase<PhaseTwoSite>), 0xE8, {}, 5},
    {0x5BF53F, reinterpret_cast<void*>(&RunCharacterPhase<PhaseThreeSite>), 0xE8, {}, 5},
    {0x5BF550, reinterpret_cast<void*>(&QueuePoseJobs), 0xE8, {}, 5},
    {0x653C59, reinterpret_cast<void*>(&PostUpdateCharacter), 0xE8, {}, 5},
    {0x5844DE, reinterpret_cast<void*>(&AmbientSpawnGate<VehicleGateSite>), 0xE8, {}, 5},
    {0x5844F1, reinterpret_cast<void*>(&AmbientSpawnGate<CharacterGateSite>), 0xE8, {}, 5},
    {0x5D7964, reinterpret_cast<void*>(&UsedRecently), 0xE8, {}, 5},
    {0x5D798E, reinterpret_cast<void*>(&ApproachCheck<ApproachFirstSite>), 0xE8, {}, 5},
    {0x5D79B5, reinterpret_cast<void*>(&ApproachCheck<ApproachSecondSite>), 0xE8, {}, 5},
    {0x5D79DC, reinterpret_cast<void*>(&ReserveSmartObject), 0xE8, {}, 5},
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

/// Returns the far traffic list. See LivingPanauFarTraffic.h.
extern "C" __declspec(dllexport) const LpFarTrafficV1* __cdecl LivingPanauFarTrafficV1()
{
    InterlockedExchange(&farState.lastRead, static_cast<LONG>(GetTickCount()));
    return &farTraffic;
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
    logFile.Begin((root / L"LivingPanau.log").c_str(), LoggingEnabled(ini.c_str()));
    logFile.Write("Living Panau " MOD_VERSION " loaded.");
    game = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    jc2::QueueLoadingJob(jc2::LoadingPhase::Startup, "LivingPanau::BuildRoadNetwork", BuildRoadNetwork,
        logFile.Enabled() ? logFile.Path() : nullptr);
    jc2::QueueStartup("LivingPanau::Install", [] {
        ChainSites();
        jc2::HookTiming timing;
        const bool installed = jc2::WriteGameplayPatches(game, spawnPatch, true, timing);
        logFile.Write(installed ? "Installed the pedestrian, traffic, parked vehicle, road spawn point, pedestrian "
            "spawn check, spawn set event, spawn set load, spawn set destroy, pedestrian create, road vehicle create, "
            "spawner ready, pedestrian spot, roadside lane, road spawn step, team file, team model, smart object trigger box, world frame and character update callbacks." :
            "Could not write the world spawn call sites. Kept stock spawning.");
        if (installed)
        {
            InstallDespawnHook();
            InstallWalkUpHook();
            if (logFile.Enabled())
                InstallBehaviourHooks();
        }
        return installed;
    }, logFile.Enabled() ? logFile.Path() : nullptr);
}
