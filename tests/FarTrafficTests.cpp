#include "../src/FarTraffic.h"
#include "../src/Pads.h"
#include "../src/WorldData.h"
#include <cstring>
#include <fstream>
#include <zlib.h>

#include <cmath>
#include <cstddef>
#include <cstdio>

using namespace traffic;
using population::Climate;
using population::Level;

namespace {
int failures{};

void Check(bool condition, const char* what)
{
    if (!condition)
    {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

Network& Net()
{
    static Network network;
    return network;
}

population::Presets All(Level level)
{
    population::Presets p;
    for (auto& a : p.area)
        a = level;
    for (auto& t : p.period)
        t = level;
    return p;
}

Conditions At(float x, float z, float range, Level level = Level::LivedIn, float hour = 12)
{
    Conditions c;
    c.x = x;
    c.z = z;
    c.range = range;
    c.handoffX = x;
    c.handoffZ = z;
    c.handoffRadius = 200;
    c.hour = hour;
    c.presets = All(level);
    c.scale = {};
    return c;
}

auto temperate = [](float, float) { return static_cast<int>(Climate::Other); };
auto jungle = [](float, float) { return static_cast<int>(Climate::Jungle); };

// Panau City's eastern district and a jungle road in the south.
constexpr float cityX = -10307, cityZ = -3048;
constexpr float jungleX = 2500, jungleZ = 9000;

void NetworkIsWhole()
{
    const auto& net = Net();
    Check(Network::RoadCount() > 4000, "the network holds Panau's roads");
    double length = 0;
    for (unsigned r = 0; r < Network::RoadCount(); ++r)
        length += net.Length(r);
    Check(length > 1000e3 && length < 1600e3, "the network runs 1000-1600 km");
    bool joinsValid = true;
    for (unsigned end = 0; end < Network::RoadCount() * 2; ++end)
        for (auto j = Network::JoinsBegin(end); j != Network::JoinsEnd(end); ++j)
            joinsValid &= *j < Network::RoadCount() * 2 && *j / 2u != end / 2;
    Check(joinsValid, "joins name another road's end");
    for (const auto& p : net.points)
        if (std::fabs(p.x) > 16384 || std::fabs(p.z) > 16384 || p.y < 150 || p.y > 3000)
        {
            Check(false, "road points lie on the map");
            break;
        }
}

void CapacityCoversDensestDisk()
{
    // Worst case: Busy at midday, temperate climate, no hand-off circle, the Far range.
    Conditions c = At(0, 0, farRange, Level::Busy, 12);
    c.handoffRadius = 0;
    std::vector<float> demand;
    for (const auto& chunk : Net().chunks)
        demand.push_back((chunk.end - chunk.start) * ChunkDensity(chunk, Climate::Other, c));
    float densest = 0;
    for (float x = -16000; x <= 16000; x += 250)
        for (float z = -16000; z <= 16000; z += 250)
        {
            float total = 0;
            for (size_t i = 0; i < demand.size(); ++i)
            {
                const auto& chunk = Net().chunks[i];
                if ((chunk.x - x) * (chunk.x - x) + (chunk.z - z) * (chunk.z - z) <= farRange * farRange)
                    total += demand[i];
            }
            densest = std::max(densest, total);
        }
    std::printf("Densest 2 km disk on Busy: %.0f far vehicles, capacity %u.\n", densest, capacity);
    Check(densest <= capacity, "capacity covers the densest disk");
    Check(densest > capacity * 0.8f, "capacity is not far above the densest disk");
}

void FillsToTarget()
{
    Simulation sim(Net());
    ModelSample sample;
    sample.Add(0x12345678, LP_FAR_KIND_CAR);
    const Conditions c = At(cityX, cityZ, farRange);
    sim.Plan(c, temperate);
    sim.Step(c, 0.016f, sample);
    Check(sim.Target() > 50, "a city 2 km disk wants many far vehicles");
    Check(std::fabs(static_cast<float>(sim.Live()) - sim.Target()) <= 1.5f, "the first step fills to the target");
    LpFarVehicleV1 out[capacity];
    const unsigned n = sim.Publish(c, out, capacity);
    Check(n == sim.Live(), "every live vehicle is published");
    bool models = true;
    for (unsigned i = 0; i < n; ++i)
        models &= out[i].model == 0x12345678 && out[i].kind == LP_FAR_KIND_CAR;
    Check(models, "far vehicles copy the sampled models");
}

void StaysBetweenRings()
{
    Simulation sim(Net());
    ModelSample sample;
    Conditions c = At(cityX, cityZ, nearRange);
    sim.Plan(c, temperate);
    bool inside = true, fadeInRange = true, moving = true;
    LpFarVehicleV1 out[capacity];
    for (int frame = 0; frame < 3000; ++frame)
    {
        // Drift the camera east at 20 m/s, re-planning once a second.
        c.x += 20 * 0.02f;
        c.handoffX = c.x;
        if (frame % 50 == 0)
            sim.Plan(c, temperate);
        sim.Step(c, 0.02f, sample);
        const unsigned n = sim.Publish(c, out, capacity);
        for (unsigned i = 0; i < n; ++i)
        {
            const float dx = out[i].position[0] - c.x, dz = out[i].position[2] - c.z;
            const float d = std::sqrt(dx * dx + dz * dz);
            // The lane offset may put a vehicle a few metres past either ring.
            inside &= d <= c.range + 5 && d >= c.handoffRadius - 5;
            fadeInRange &= out[i].fade >= 0 && out[i].fade <= 1;
            // A car at the end of a one-way carriageway with no way on stops and fades out.
            moving &= out[i].speed == 0 || (out[i].speed > 5 && out[i].speed < 30);
            if (d < c.handoffRadius + 1)
                fadeInRange &= out[i].fade < 0.05f;
        }
    }
    Check(inside, "far vehicles stay between the hand-off circle and the range");
    Check(fadeInRange, "fade stays 0-1 and reaches 0 at the hand-off circle");
    Check(moving, "far vehicles drive at road speeds");
    Check(std::fabs(static_cast<float>(sim.Live()) - sim.Target()) <= sim.Target() * 0.1f + 2,
          "the count follows the target while moving");
}

void QuietJungleNight()
{
    Simulation city(Net()), quiet(Net());
    const Conditions day = At(cityX, cityZ, farRange, Level::LivedIn, 12);
    const Conditions night = At(jungleX, jungleZ, farRange, Level::Quiet, 2);
    city.Plan(day, temperate);
    quiet.Plan(night, jungle);
    std::printf("Far targets: Panau City by day %.0f, quiet jungle night %.0f.\n", city.Target(), quiet.Target());
    Check(quiet.Target() < city.Target() / 4, "a quiet jungle night has far fewer far vehicles than the city by day");
    Conditions off = night;
    off.range = 0;
    ModelSample sample;
    quiet.Step(night, 0.02f, sample);
    quiet.Plan(off, jungle);
    quiet.Step(off, 0.02f, sample);
    Check(quiet.Live() == 0 && quiet.Target() == 0, "Off clears far traffic");
}

void WesternCityByDay()
{
    // A 0.4.6 capture in the western Panau City district at 12:10 on Lived In logged a target of 224 with the camera at
    // (-15228, -3071) and a 491 m hand-off circle at (-15198, -3095). Much of that disk is sea.
    Simulation sim(Net());
    Conditions c = At(-15228, -3071, farRange);
    c.handoffX = -15198;
    c.handoffZ = -3095;
    c.handoffRadius = 491;
    c.hour = 12.2f;
    sim.Plan(c, temperate);
    std::printf("Western Panau City by day: target %.0f.\n", sim.Target());
    Check(std::fabs(sim.Target() - 224) < 25, "the western city target matches the in-game capture");
}

void HeatAndWeatherThin()
{
    Simulation calm(Net()), hunted(Net());
    Conditions c = At(cityX, cityZ, farRange);
    calm.Plan(c, temperate);
    c.scale = population::Combine(population::HeatMix(4), population::WeatherMix(1, 0));
    hunted.Plan(c, temperate);
    Check(hunted.Target() < calm.Target() * 0.2f, "heat and a storm thin far traffic as they thin near traffic");
}

void KeepsRight()
{
    // A car's published position sits to the right of its travel direction.
    Simulation sim(Net());
    ModelSample sample;
    const Conditions c = At(jungleX, jungleZ, farRange);
    sim.Plan(c, temperate);
    sim.Step(c, 0.02f, sample);
    LpFarVehicleV1 out[capacity];
    const unsigned n = sim.Publish(c, out, capacity);
    unsigned right = 0, checked = 0;
    for (unsigned i = 0; i < n; ++i)
    {
        const auto& car = sim.Cars()[i];
        unsigned segment = 0;
        Vec3 tangent;
        const Vec3 centre = Net().At(car.road, car.s, segment, tangent);
        const float rx = -out[i].forward[2], rz = out[i].forward[0];
        const float side = (out[i].position[0] - centre.x) * rx + (out[i].position[2] - centre.z) * rz;
        ++checked;
        right += side > 0.5f;
    }
    Check(checked > 0 && right == checked, "far vehicles keep right of the centre line");
}

void OneWayCarriageways()
{
    unsigned oneWay = 0;
    for (unsigned r = 0; r < Network::RoadCount(); ++r)
        oneWay += Network::Way(r) != 0;
    Check(oneWay > 100, "divided highways have one-way carriageways");
    Simulation sim(Net());
    ModelSample sample;
    Conditions c = At(cityX + 3000, cityZ, farRange, Level::Busy);
    sim.Plan(c, temperate);
    bool lawful = true;
    for (int frame = 0; frame < 2000; ++frame)
    {
        sim.Step(c, 0.05f, sample);
        for (const auto& car : sim.Cars())
        {
            const int way = Network::Way(car.road);
            lawful &= !way || (way == 1) == (car.dir > 0);
        }
    }
    Check(lawful, "traffic on a carriageway drives its way");
}

void ExportLayout()
{
    Check(sizeof(LpFarVehicleV1) == 48, "LpFarVehicleV1 is 48 bytes");
    Check(offsetof(LpFarVehicleV1, model) == 32 && offsetof(LpFarVehicleV1, id) == 44, "LpFarVehicleV1 field offsets");
    Check(sizeof(LpFarTrafficV1) == 44, "LpFarTrafficV1 is 44 bytes on Win32");
}
}

/// Returns the road whose first point lies nearest a map position.
unsigned RoadNear(float x, float z)
{
    unsigned best = 0;
    float bestDistance = 1e9f;
    for (unsigned r = 0; r < Network::RoadCount(); ++r)
    {
        const auto& p = roadPoints[roadTable[r].first];
        const float d = std::hypot(p.x / xzScale - x, p.z / xzScale - z);
        if (d < bestDistance)
        {
            bestDistance = d;
            best = r;
        }
    }
    return best;
}

void MainIslandIsOneGroup()
{
    const auto& net = Net();
    std::vector<unsigned> parent(Network::RoadCount());
    for (unsigned r = 0; r < parent.size(); ++r)
        parent[r] = r;
    const auto find = [&](unsigned a) {
        while (parent[a] != a)
            a = parent[a] = parent[parent[a]];
        return a;
    };
    for (unsigned end = 0; end < Network::RoadCount() * 2; ++end)
        for (auto j = Network::JoinsBegin(end); j != Network::JoinsEnd(end); ++j)
            parent[find(end / 2)] = find(*j / 2u);
    std::vector<double> length(parent.size());
    double total = 0;
    for (unsigned r = 0; r < parent.size(); ++r)
    {
        length[find(r)] += net.Length(r);
        total += net.Length(r);
    }
    const unsigned main = find(RoadNear(cityX, cityZ));
    Check(length[main] > 0.85 * total, "Panau City's group holds the main island network");
    Check(Network::GroupCount() < 200, "road ends at junctions are joined");
    Check(find(RoadNear(-15300, -3130)) == main, "Panau City's western streets join the main network");
    Check(find(RoadNear(jungleX, jungleZ)) == main, "the southern jungle roads join Panau City");
    Check(find(RoadNear(14000, 2100)) == main, "the eastern coast roads join Panau City");
    Check(find(RoadNear(-5000, -13600)) == main && find(RoadNear(-3100, 14700)) == main,
          "the northern and southern coast roads join Panau City");
}

void SteamTables()
{
    const auto check = [](const auto& rows, unsigned expected, const char* name) {
        const auto crc = crc32(0, reinterpret_cast<const Bytef*>(rows.data()), rows.size() * sizeof(rows[0]));
        std::printf("%s: %u records, %08lX\n", name, rows.size(), crc);
        Check(crc == expected, name);
    };
    check(roadPoints, 0x3FE0F780, "Steam road points");
    check(roadTable, 0xB443CCE8, "Steam road classes and directions");
    check(roadJoinStart, 0x785FBA2D, "Steam junction index");
    check(roadJoins, 0x35FDC9F5, "Steam junctions");
    unsigned checksum = 0;
    for (const auto& pad : pads::padHelicopters)
    {
        checksum = crc32(checksum, reinterpret_cast<const Bytef*>(&pad), offsetof(pads::PadHelicopter, base));
        checksum = crc32(checksum, reinterpret_cast<const Bytef*>(pad.base), std::strlen(pad.base) + 1);
        Check(pad.faction >= 1 && pad.faction <= 3 && std::hypot(pad.x - pad.baseX, pad.z - pad.baseZ) <= 600,
              "each pad belongs to a faction and lies within 600 m of its base");
    }
    std::printf("Steam pads: %u records, %08X\n", pads::padHelicopters.size(), checksum);
    Check(pads::padHelicopters.size() == 37 && checksum == 0x45B98BA5, "Steam pad positions, bases and factions");
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 2)
        return 1;
    const auto cache = std::filesystem::current_path() / "test-world.cache";
    try
    {
        std::ofstream(cache, std::ios::binary) << "damaged";
        Check(world::Read(argv[1], cache) == world::Load::Built, "rebuild a damaged cache");
        SteamTables();
        Check(world::Read(argv[1], cache) == world::Load::Cached, "load the cached network");
        SteamTables();
    }
    catch (const std::exception& e)
    {
        std::printf("World load failed: %s\n", e.what());
        return 1;
    }
    NetworkIsWhole();
    MainIslandIsOneGroup();
    CapacityCoversDensestDisk();
    FillsToTarget();
    StaysBetweenRings();
    QuietJungleNight();
    WesternCityByDay();
    HeatAndWeatherThin();
    KeepsRight();
    OneWayCarriageways();
    ExportLayout();
    return failures;
}
