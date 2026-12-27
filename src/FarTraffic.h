#pragma once

#include "LivingPanauFarTraffic.h"
#include "Population.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace traffic {

struct RoadPoint
{
    short x, y, z;
};

struct Road
{
    unsigned first;
    unsigned short count;
    unsigned char kind, way;
};

inline std::vector<RoadPoint> roadPoints;
inline std::vector<Road> roadTable;
inline std::vector<unsigned> roadJoinStart;
inline std::vector<unsigned short> roadJoins;

/// Scale of the stored road points: units per metre.
constexpr float xzScale = 2, yScale = 4;

enum class RoadClass : unsigned char { Minor, Main, Highway };

/// Road metres per vehicle at a density of 1, by road class.
/// <remarks>JC4 ai/traffic.aisystunec TrafficDensity: off-road 300, road 120, super highway 60.</remarks>
constexpr float spacing[3]{300, 120, 60};
/// Cruising speed by road class, m/s.
constexpr float cruise[3]{11, 17, 25};
/// Speed cap on city streets, m/s.
constexpr float cityCruise = 12;
/// Lane centre to the right of the road centre line by road class, m. One-way carriageways use the first entry.
constexpr float laneOffset[3]{1.4f, 1.8f, 3.5f};
constexpr float chunkLength = 100;   // m of road per density sample
constexpr float handoffBand = 100;   // m past the hand-off circle over which a far vehicle fades in
constexpr float edgeBand = 0.1f;     // share of the outer range over which a far vehicle fades out
constexpr float fadeTime = 1.5f;     // s to fade in after a spawn or out when thinned
constexpr float nearRange = 1000, farRange = 2000;

/// Far vehicles the densest 2 km disk of Panau needs on Busy. FarTrafficTests checks the network against it.
constexpr unsigned capacity = 1700;

struct Vec3
{
    float x{}, y{}, z{};
};

/// The road network in metres, split into density chunks.
class Network
{
public:
    struct Chunk
    {
        unsigned road;
        float start, end;
        float x, z;
        population::Place place;
        signed char climate{-1}; // population::Climate once read
    };

    /// Builds the network. progress, when given, is called with -1 while the road points are read, then with the
    /// fraction of roads cut into chunks every 256 roads.
    explicit Network(void (*progress)(float fraction) = nullptr)
    {
        if (progress)
            progress(-1);
        points.reserve(std::size(roadPoints));
        along.reserve(std::size(roadPoints));
        for (const auto& road : roadTable)
        {
            float length = 0;
            for (unsigned i = 0; i < road.count; ++i)
            {
                const auto& p = roadPoints[road.first + i];
                const Vec3 v{p.x / xzScale, p.y / yScale, p.z / xzScale};
                if (i)
                    length += std::sqrt(Square(v.x - points.back().x) + Square(v.y - points.back().y) +
                                        Square(v.z - points.back().z));
                points.push_back(v);
                along.push_back(length);
            }
        }
        for (unsigned r = 0; r < std::size(roadTable); ++r)
        {
            if (progress && r % 256 == 0)
                progress(static_cast<float>(r) / std::size(roadTable));
            const float length = Length(r);
            const int pieces = std::max(1, static_cast<int>(std::ceil(length / chunkLength)));
            for (int i = 0; i < pieces; ++i)
            {
                Chunk chunk{r, length * i / pieces, length * (i + 1) / pieces};
                unsigned segment = 0;
                Vec3 tangent;
                const Vec3 centre = At(r, (chunk.start + chunk.end) / 2, segment, tangent);
                chunk.x = centre.x;
                chunk.z = centre.z;
                chunk.place = population::PlaceAt(centre.x, centre.z, false);
                chunks.push_back(chunk);
            }
        }
    }

    static unsigned RoadCount() { return static_cast<unsigned>(std::size(roadTable)); }
    static RoadClass Class(unsigned road) { return static_cast<RoadClass>(roadTable[road].kind); }
    /// 0 two-way, 1 one way along the points, 2 one way against them.
    static int Way(unsigned road) { return roadTable[road].way; }

    float Length(unsigned road) const
    {
        const auto& r = roadTable[road];
        return along[r.first + r.count - 1];
    }

    /// Point on a road at a distance along it. segment is a search hint, updated to the segment holding the point.
    Vec3 At(unsigned road, float s, unsigned& segment, Vec3& tangent) const
    {
        const auto& r = roadTable[road];
        const unsigned last = r.count - 2;
        segment = std::min(segment, last);
        while (segment < last && s > along[r.first + segment + 1])
            ++segment;
        while (segment > 0 && s < along[r.first + segment])
            --segment;
        const Vec3& a = points[r.first + segment];
        const Vec3& b = points[r.first + segment + 1];
        const float span = along[r.first + segment + 1] - along[r.first + segment];
        const float t = span > 0 ? std::clamp((s - along[r.first + segment]) / span, 0.0f, 1.0f) : 0.0f;
        tangent = span > 0 ? Vec3{(b.x - a.x) / span, (b.y - a.y) / span, (b.z - a.z) / span} : Vec3{0, 0, 1};
        return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
    }

    /// Ends joined to a road end: end is road * 2, + 1 for its last point.
    static const unsigned short* JoinsBegin(unsigned end) { return roadJoins.data() + roadJoinStart[end]; }
    static const unsigned short* JoinsEnd(unsigned end) { return roadJoins.data() + roadJoinStart[end + 1]; }

    /// Returns the number of separate groups of joined roads.
    static unsigned GroupCount()
    {
        std::vector<unsigned> parent(RoadCount());
        for (unsigned r = 0; r < parent.size(); ++r)
            parent[r] = r;
        const auto find = [&](unsigned a) {
            while (parent[a] != a)
                a = parent[a] = parent[parent[a]];
            return a;
        };
        unsigned groups = RoadCount();
        for (unsigned end = 0; end < RoadCount() * 2; ++end)
            for (auto j = JoinsBegin(end); j != JoinsEnd(end); ++j)
                if (const unsigned a = find(end / 2), b = find(*j / 2u); a != b)
                {
                    parent[a] = b;
                    --groups;
                }
        return groups;
    }

    std::vector<Vec3> points;
    std::vector<float> along;
    std::vector<Chunk> chunks;

private:
    static float Square(float v) { return v * v; }
};

/// What the world looks like this frame.
struct Conditions
{
    float x{}, z{};                  // camera
    float range{};                   // outer range from the camera, 0 when off
    float handoffX{}, handoffY{}, handoffZ{}, handoffRadius{};
    float hour{12};
    population::Presets presets;
    population::Mix scale{};         // heat and weather
    bool lights{};
};

/// Vehicles per metre of a chunk.
inline float ChunkDensity(const Network::Chunk& chunk, population::Climate climate, const Conditions& c)
{
    const auto cls = Network::Class(chunk.road);
    const float road = population::Density(chunk.place, climate, c.hour, c.presets).road * c.scale.road;
    return road / spacing[static_cast<int>(cls)];
}

/// Real road vehicle models seen near the player, for far vehicles to copy.
struct ModelSample
{
    struct Entry
    {
        uint32_t model;
        uint8_t kind;
    };
    static constexpr int size = 32;
    Entry entries[size]{};
    int count{}, next{};

    void Add(uint32_t model, uint8_t kind)
    {
        entries[next] = {model, kind};
        next = (next + 1) % size;
        count = std::min(count + 1, size);
    }
};

/// Paint colours and their weights, from common real-world car colour shares.
struct Paint
{
    uint32_t colour;
    int weight;
};
constexpr Paint paints[]{{0xE6E6E2, 24}, {0x1C1C1E, 18}, {0xA9ABAD, 15}, {0x5B5E62, 12}, {0x9C1D1D, 10},
                         {0x23427A, 9},  {0x2F5532, 5},  {0xC9A227, 3},  {0x5C3B24, 4}};

/// Far traffic: light vehicles driving the road network between the game's road despawn circle and the outer range.
class Simulation
{
public:
    explicit Simulation(Network& network, uint32_t seed = 0x9E3779B9u) : net(network), random(seed | 1)
    {
        cars.reserve(capacity);
    }

    /// Recomputes the target count and the spawn weights. Call about once a second and when the settings change.
    /// <param name="climateAt">Returns the population::Climate at a world x, z.</param>
    template<class ClimateAt>
    void Plan(const Conditions& c, ClimateAt&& climateAt)
    {
        candidates.clear();
        weights.clear();
        target = 0;
        if (c.range <= 0)
            return;
        float total = 0;
        for (unsigned i = 0; i < net.chunks.size(); ++i)
        {
            auto& chunk = net.chunks[i];
            if (Square(chunk.x - c.x) + Square(chunk.z - c.z) > c.range * c.range ||
                Square(chunk.x - c.handoffX) + Square(chunk.z - c.handoffZ) < c.handoffRadius * c.handoffRadius)
                continue;
            if (chunk.climate < 0)
                chunk.climate = static_cast<signed char>(climateAt(chunk.x, chunk.z));
            total += (chunk.end - chunk.start) * ChunkDensity(chunk, static_cast<population::Climate>(chunk.climate), c);
            candidates.push_back(i);
            weights.push_back(total);
        }
        target = total;
    }

    /// Spawns, thins, moves and drops vehicles.
    void Step(const Conditions& c, float dt, const ModelSample& sample)
    {
        if (c.range <= 0)
        {
            cars.clear();
            return;
        }
        for (auto& car : cars)
            Drive(car, dt);
        cars.erase(std::remove_if(cars.begin(), cars.end(), [&](const Car& car) { return Gone(car, c); }), cars.end());

        const unsigned wanted = std::min(static_cast<unsigned>(std::lround(target)), capacity);
        unsigned staying = 0;
        for (const auto& car : cars)
            staying += car.leaving < 0;
        // Thin only past a margin, so the count does not churn around the target.
        for (size_t i = 0; staying > wanted + wanted / 10 + 1 && i < cars.size(); ++i)
        {
            Car& car = cars[(i * 7919u + random) % cars.size()];
            if (car.leaving < 0)
            {
                car.leaving = fadeTime;
                --staying;
            }
        }
        for (unsigned tries = 0; staying < wanted && cars.size() < capacity && tries < 2 * wanted + 64; ++tries)
            staying += Spawn(c, sample);
    }

    /// Writes the vehicles for the export. Returns the count written.
    unsigned Publish(const Conditions& c, LpFarVehicleV1* out, unsigned room) const
    {
        unsigned n = 0;
        for (const auto& car : cars)
        {
            if (n == room)
                break;
            Vec3 tangent;
            unsigned segment = car.segment;
            const Vec3 p = Position(car, segment, tangent);
            auto& v = out[n++];
            v.position[0] = p.x;
            v.position[1] = p.y;
            v.position[2] = p.z;
            v.forward[0] = tangent.x * car.dir;
            v.forward[1] = tangent.y * car.dir;
            v.forward[2] = tangent.z * car.dir;
            v.speed = car.speed;
            v.fade = Fade(car, p, c);
            v.model = car.model;
            v.colour = car.colour;
            v.kind = car.kind;
            v.lights = c.lights ? LP_FAR_LIGHTS_ON : 0;
            v.roadClass = static_cast<uint8_t>(Network::Class(car.road));
            v.reserved = 0;
            v.id = car.id;
        }
        return n;
    }

    float Target() const { return target; }
    size_t Live() const { return cars.size(); }

    struct Car
    {
        unsigned road{}, segment{};
        float s{}, dir{1}, pace{1}, speed{}, age{}, leaving{-1};
        uint32_t model{}, colour{}, id{};
        uint8_t kind{};
    };
    const std::vector<Car>& Cars() const { return cars; }

private:
    static float Square(float v) { return v * v; }

    uint32_t Next()
    {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return random;
    }

    float Uniform() { return (Next() >> 8) * (1.0f / 16777216.0f); }

    float Cruise(unsigned road, float x, float z) const
    {
        const float base = cruise[static_cast<int>(Network::Class(road))];
        return population::PlaceAt(x, z, false) == population::Place::City ? std::min(base, cityCruise) : base;
    }

    /// Lane centre and heading for a car this frame.
    Vec3 Position(const Car& car, unsigned& segment, Vec3& tangent) const
    {
        Vec3 p = net.At(car.road, car.s, segment, tangent);
        const int cls = static_cast<int>(Network::Class(car.road));
        const float offset = Network::Way(car.road) ? laneOffset[0] : laneOffset[cls];
        // (-dz, dx) points right of travel.
        const float fx = tangent.x * car.dir, fz = tangent.z * car.dir;
        const float flat = std::sqrt(fx * fx + fz * fz);
        if (flat > 0)
        {
            p.x += -fz / flat * offset;
            p.z += fx / flat * offset;
        }
        return p;
    }

    float Fade(const Car& car, const Vec3& p, const Conditions& c) const
    {
        float fade = std::min(car.age / fadeTime, 1.0f);
        if (car.leaving >= 0)
            fade *= car.leaving / fadeTime;
        const float handoff = std::sqrt(Square(p.x - c.handoffX) + Square(p.z - c.handoffZ)) - c.handoffRadius;
        fade *= std::clamp(handoff / handoffBand, 0.0f, 1.0f);
        const float edge = c.range * edgeBand;
        const float camera = std::sqrt(Square(p.x - c.x) + Square(p.z - c.z));
        fade *= std::clamp((c.range - camera) / edge, 0.0f, 1.0f);
        return fade;
    }

    bool Gone(const Car& car, const Conditions& c) const
    {
        if (car.leaving == 0)
            return true;
        Vec3 tangent;
        unsigned segment = car.segment;
        const Vec3 p = net.At(car.road, car.s, segment, tangent);
        return Square(p.x - c.x) + Square(p.z - c.z) > c.range * c.range ||
            Square(p.x - c.handoffX) + Square(p.z - c.handoffZ) < c.handoffRadius * c.handoffRadius;
    }

    /// True when a road may be entered at an end: a one-way road only at the end its traffic starts from.
    static bool CanEnter(unsigned end)
    {
        const int way = Network::Way(end / 2);
        return !way || (way == 1) == (end % 2 == 0);
    }

    void Drive(Car& car, float dt)
    {
        car.age += dt;
        if (car.leaving >= 0)
            car.leaving = std::max(0.0f, car.leaving - dt);
        car.s += car.dir * car.speed * dt;
        // Cross as many road ends as this step reaches.
        for (int hops = 0; hops < 8; ++hops)
        {
            const float length = net.Length(car.road);
            float over;
            unsigned end;
            if (car.s > length)
            {
                over = car.s - length;
                end = car.road * 2 + 1;
            }
            else if (car.s < 0)
            {
                over = -car.s;
                end = car.road * 2;
            }
            else
                break;
            unsigned options[16];
            unsigned count = 0;
            for (auto j = Network::JoinsBegin(end); j != Network::JoinsEnd(end) && count < std::size(options); ++j)
                if (CanEnter(*j))
                    options[count++] = *j;
            if (!count)
            {
                if (Network::Way(car.road))
                {
                    // No lawful way on from a one-way carriageway: wait at the end and fade out.
                    car.s = end % 2 ? length : 0;
                    car.speed = 0;
                    if (car.leaving < 0)
                        car.leaving = fadeTime;
                    break;
                }
                // Dead end: turn around.
                car.dir = -car.dir;
                car.s = end % 2 ? length - over : over;
                break;
            }
            const unsigned next = options[Next() % count];
            car.road = next / 2;
            car.segment = next % 2 ? Network::RoadCount() : 0;
            car.dir = next % 2 ? -1.0f : 1.0f;
            car.s = next % 2 ? net.Length(car.road) - over : over;
            Vec3 tangent;
            const Vec3 p = net.At(car.road, car.s, car.segment, tangent);
            car.speed = Cruise(car.road, p.x, p.z) * car.pace;
        }
        Vec3 tangent;
        net.At(car.road, car.s, car.segment, tangent);
    }

    /// Adds one car on a weighted random chunk. Returns 1 when it spawned.
    unsigned Spawn(const Conditions& c, const ModelSample& sample)
    {
        if (weights.empty() || weights.back() <= 0)
            return 0;
        const float pick = Uniform() * weights.back();
        const size_t at = std::upper_bound(weights.begin(), weights.end(), pick) - weights.begin();
        const auto& chunk = net.chunks[candidates[std::min(at, candidates.size() - 1)]];
        Car car;
        car.road = chunk.road;
        car.s = chunk.start + (chunk.end - chunk.start) * Uniform();
        const int way = Network::Way(car.road);
        car.dir = way == 1 ? 1.0f : way == 2 ? -1.0f : (Next() & 1 ? 1.0f : -1.0f);
        Vec3 tangent;
        const Vec3 p = net.At(car.road, car.s, car.segment, tangent);
        if (Gone(car, c))
            return 0;
        car.pace = 0.85f + 0.3f * Uniform();
        car.speed = Cruise(car.road, p.x, p.z) * car.pace;
        if (sample.count)
        {
            const auto& entry = sample.entries[Next() % sample.count];
            car.model = entry.model;
            car.kind = entry.kind;
        }
        int total = 0;
        for (const auto& paint : paints)
            total += paint.weight;
        int roll = static_cast<int>(Next() % total);
        for (const auto& paint : paints)
        {
            if ((roll -= paint.weight) < 0)
            {
                car.colour = paint.colour;
                break;
            }
        }
        car.id = ++lastId;
        cars.push_back(car);
        return 1;
    }

    Network& net;
    uint32_t random;
    uint32_t lastId{};
    std::vector<Car> cars;
    std::vector<unsigned> candidates;
    std::vector<float> weights;
    float target{};
};

}
