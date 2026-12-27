#include "WorldData.h"
#include "FarTraffic.h"

#include <map>
#include <numeric>
#include <set>
#include <stdexcept>
#include <tuple>

namespace world {
namespace {
using Position = std::array<double, 3>;

short Quantize(double value)
{
    if (!(value >= -32768 && value <= 32767))
        throw std::runtime_error("Road point outside Panau");
    return static_cast<short>(std::nearbyint(value));
}

double Distance(const auto& a, const auto& b)
{
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

// Douglas-Peucker in metres. Quantize only after simplification to keep the vertical tolerance uniform.
std::vector<Point> Simplify(const std::vector<Position>& points)
{
    std::set<unsigned> keep{0, points.size() - 1};
    std::vector<std::pair<unsigned, unsigned>> pending{{0, points.size() - 1}};
    while (!pending.empty())
    {
        auto [a, b] = pending.back();
        pending.pop_back();
        Position span{};
        double length = 0;
        for (int k = 0; k < 3; ++k)
        {
            span[k] = points[b][k] - points[a][k];
            length += span[k] * span[k];
        }
        double worst = 0.75;
        unsigned cut = 0;
        for (auto i = a + 1; i < b; ++i)
        {
            double dot = 0;
            for (int k = 0; k < 3; ++k)
                dot += (points[i][k] - points[a][k]) * span[k];
            const double t = length ? std::clamp(dot / length, 0., 1.) : 0;
            Position projection{};
            for (int k = 0; k < 3; ++k)
                projection[k] = points[a][k] + t * span[k];
            const auto d = Distance(points[i], projection);
            if (d > worst)
            {
                worst = d;
                cut = i;
            }
        }
        if (cut)
        {
            keep.insert(cut);
            pending.emplace_back(a, cut);
            pending.emplace_back(cut, b);
        }
    }
    std::vector<Point> result;
    for (auto i : keep)
    {
        const auto& p = points[i];
        Point q{Quantize(p[0] * 2), Quantize(p[1] * 4), Quantize(p[2] * 2)};
        if (result.empty() || result.back() != q)
            result.push_back(q);
    }
    return result;
}

// Grid coordinates use half metres horizontally and quarter metres vertically.
constexpr int snap = 32, rise = 16, join = 6, bridge = 60;
using Cell = std::pair<int, int>;
using Index = std::pair<unsigned, unsigned>;
using Grid = std::map<Cell, std::vector<Index>>;

Cell CellAt(const Point& p, int width)
{
    auto divide = [width](int v) { return v >= 0 ? v / width : (v - width + 1) / width; };
    return {divide(p[0]), divide(p[2])};
}

void Nearby(const Grid& grid, Cell cell, auto visit)
{
    for (int x = cell.first - 1; x <= cell.first + 1; ++x)
        for (int z = cell.second - 1; z <= cell.second + 1; ++z)
            if (auto it = grid.find({x, z}); it != grid.end())
                for (auto [road, point] : it->second)
                    visit(road, point);
}

// A side road can end anywhere along a segment. Move the end onto the closest crossing before splitting.
std::vector<Line> Split(std::vector<Line>& lines)
{
    Grid grid;
    for (unsigned r = 0; r < lines.size(); ++r)
    {
        const auto& points = lines[r].points;
        for (unsigned i = 0; i + 1 < points.size(); ++i)
        {
            const auto [x, z] = CellAt(points[i], snap);
            const auto [u, v] = CellAt(points[i + 1], snap);
            for (int cx = std::min(x, u); cx <= std::max(x, u); ++cx)
                for (int cz = std::min(z, v); cz <= std::max(z, v); ++cz)
                    grid[{cx, cz}].emplace_back(r, i);
        }
    }
    using Cut = std::tuple<unsigned, double, Point>;
    std::vector<std::vector<Cut>> cuts(lines.size());
    for (unsigned r = 0; r < lines.size(); ++r)
    {
        auto& points = lines[r].points;
        for (bool back : {false, true})
        {
            auto& end = back ? points.back() : points.front();
            const auto& next = points[back ? points.size() - 2 : 1];
            double best = snap + 1, fraction = 0;
            unsigned road = 0, segment = 0;
            Point point{};
            Nearby(grid, CellAt(end, snap), [&](unsigned other, unsigned i) {
                if (other == r)
                    return;
                const auto& a = lines[other].points[i];
                const auto& b = lines[other].points[i + 1];
                const double dx = b[0] - a[0], dz = b[2] - a[2];
                const double length = dx * dx + dz * dz;
                const double dot = (end[0] - a[0]) * dx + (end[2] - a[2]) * dz;
                const double t = length ? std::clamp(dot / length, 0., 1.) : 0;
                const double x = a[0] + t * dx, y = a[1] + t * (b[1] - a[1]), z = a[2] + t * dz;
                const auto d = std::hypot(x - end[0], z - end[2]);
                if (d > snap || d >= best || std::abs(y - end[1]) > rise || std::hypot(x - next[0], z - next[2]) < d)
                    return;
                best = d;
                road = other;
                segment = i;
                fraction = t;
                point = {Quantize(x), Quantize(y), Quantize(z)};
            });
            if (best > snap)
                continue;
            const auto& target = lines[road].points;
            const auto distance = Distance(target[segment], target[segment + 1]);
            if (!segment && fraction * distance <= join)
                end = target.front();
            else if (segment + 2 == target.size() && (1 - fraction) * distance <= join)
                end = target.back();
            else
            {
                cuts[road].emplace_back(segment, fraction, point);
                end = point;
            }
        }
    }
    std::vector<Line> result;
    for (unsigned r = 0; r < lines.size(); ++r)
    {
        auto& head = lines[r].points;
        std::vector<std::vector<Point>> tails;
        std::sort(cuts[r].rbegin(), cuts[r].rend());
        for (const auto& cut : cuts[r])
        {
            const auto& point = std::get<2>(cut);
            auto at = std::find(head.begin(), head.end(), point);
            if (at == head.end())
            {
                const auto after = std::min(std::get<0>(cut) + 1, head.size());
                at = head.insert(head.begin() + after, point);
            }
            if (at != head.begin() && at + 1 != head.end())
            {
                tails.emplace_back(at, head.end());
                head.erase(at + 1, head.end());
            }
        }
        auto append = [&](auto& piece) {
            piece.erase(std::unique(piece.begin(), piece.end()), piece.end());
            if (piece.size() > 1)
                result.push_back({std::move(piece), lines[r].kind});
        };
        append(head);
        for (auto it = tails.rbegin(); it != tails.rend(); ++it)
            append(*it);
    }
    return result;
}

const Point& End(const std::vector<Line>& lines, unsigned e)
{
    const auto& points = lines[e / 2].points;
    return e % 2 ? points.back() : points.front();
}

void Pairs(const std::vector<Line>& lines, int radius, auto visit)
{
    Grid grid;
    for (unsigned e = 0; e < lines.size() * 2; ++e)
        grid[CellAt(End(lines, e), radius)].emplace_back(e / 2, e % 2);
    for (unsigned e = 0; e < lines.size() * 2; ++e)
    {
        const auto& a = End(lines, e);
        Nearby(grid, CellAt(a, radius), [&](unsigned road, unsigned side) {
            const unsigned other = road * 2 + side;
            const auto& b = End(lines, other);
            if (road == e / 2 || std::abs(a[1] - b[1]) > rise)
                return;
            const auto distance = std::hypot(a[0] - b[0], a[2] - b[2]);
            if (distance <= radius)
                visit(e, other, distance);
        });
    }
}

// Connect separate road groups across wide junctions, shortest crossings first.
void Bridge(std::vector<Line>& lines)
{
    std::vector<unsigned> parent(lines.size());
    std::iota(parent.begin(), parent.end(), 0u);
    auto find = [&](unsigned i) {
        while (parent[i] != i)
            i = parent[i] = parent[parent[i]];
        return i;
    };
    Pairs(lines, join, [&](unsigned a, unsigned b, double) { parent[find(a / 2)] = find(b / 2); });
    for (unsigned i = 0; i < parent.size(); ++i)
        parent[i] = find(i);
    std::vector<std::tuple<double, unsigned, Point, unsigned, Point>> candidates;
    Pairs(lines, bridge, [&](unsigned a, unsigned b, double d) {
        if (parent[a / 2] < parent[b / 2])
            candidates.emplace_back(d, a / 2, End(lines, a), b / 2, End(lines, b));
    });
    std::sort(candidates.begin(), candidates.end());
    for (const auto& [distance, a, start, b, finish] : candidates)
    {
        const auto from = find(a), to = find(b);
        if (from != to)
        {
            parent[from] = to;
            lines.push_back({{start, finish}, std::min(lines[a].kind, lines[b].kind)});
        }
    }
}

unsigned char Direction(const std::vector<Line>& lines, unsigned r, const Grid& highways)
{
    if (lines[r].kind != 2)
        return 0;
    const auto& points = lines[r].points;
    const auto middle = points.size() / 2;
    const auto& a = points[middle - 1];
    const auto& b = points[middle];
    const double length = std::hypot(b[0] - a[0], b[2] - a[2]);
    if (!length)
        return 0;
    const double dx = (b[0] - a[0]) / length, dz = (b[2] - a[2]) / length;
    double best = 0;
    Nearby(highways, CellAt(b, 64), [&](unsigned other, unsigned i) {
        if (r == other)
            return;
        const auto& p = lines[other].points[i];
        const double x = (p[0] - b[0]) / 2., z = (p[2] - b[2]) / 2.;
        const auto side = x * dz - z * dx;
        if (std::abs(side) >= 6 && std::abs(side) <= 30 && std::abs(x * dx + z * dz) < 20 &&
            (!best || std::abs(side) < std::abs(best)))
            best = side;
    });
    return best > 0 ? 1 : best < 0 ? 2 : 0;
}
}

Line Sample(const std::vector<Node>& nodes, unsigned char kind)
{
    std::vector<Position> samples{{nodes[1][0], nodes[1][1], nodes[1][2]}};
    for (unsigned i = 1; i + 2 < nodes.size(); ++i)
    {
        const auto& a = nodes[i];
        const auto& b = nodes[i + 1];
        const auto count = std::ceil(Distance(a, b) / 5);
        if (!(count <= 10000))
            throw std::runtime_error("Invalid road spline");
        const auto steps = std::max(1, static_cast<int>(count));
        for (int s = 1; s <= steps; ++s)
        {
            const double t = static_cast<double>(s) / steps, t2 = t * t, t3 = t2 * t;
            Position p{};
            for (int k = 0; k < 3; ++k)
            {
                const double ta = a[3] * (b[k] - nodes[i - 1][k]);
                const double tb = b[3] * (nodes[i + 2][k] - a[k]);
                p[k] = (2 * t3 - 3 * t2 + 1) * a[k] + (t3 - 2 * t2 + t) * ta +
                       (-2 * t3 + 3 * t2) * b[k] + (t3 - t2) * tb;
            }
            samples.push_back(p);
        }
    }
    return {Simplify(samples), kind};
}

void Connect(std::vector<Line> lines)
{
    using namespace traffic;
    std::set<std::vector<Point>> seen;
    std::erase_if(lines, [&](const Line& line) {
        const auto& p = line.points;
        return p.size() < 2 || !seen.insert(std::min(p, std::vector<Point>(p.rbegin(), p.rend()))).second;
    });
    lines = Split(lines);
    Bridge(lines);
    if (lines.empty() || lines.size() > 32768)
        throw std::runtime_error("Invalid road count");
    Grid highways;
    for (unsigned r = 0; r < lines.size(); ++r)
        if (lines[r].kind == 2)
            for (unsigned i = 0; i < lines[r].points.size(); ++i)
                highways[CellAt(lines[r].points[i], 64)].emplace_back(r, i);
    for (unsigned r = 0; r < lines.size(); ++r)
    {
        const auto& line = lines[r];
        if (line.points.size() > 65535)
            throw std::runtime_error("Road has too many points");
        roadTable.push_back({roadPoints.size(), static_cast<unsigned short>(line.points.size()), line.kind,
                             Direction(lines, r, highways)});
        for (auto p : line.points)
            roadPoints.push_back({p[0], p[1], p[2]});
    }
    std::vector<std::vector<unsigned short>> links(lines.size() * 2);
    Pairs(lines, join, [&](unsigned a, unsigned b, double) { links[a].push_back(static_cast<unsigned short>(b)); });
    for (const auto& list : links)
    {
        roadJoinStart.push_back(roadJoins.size());
        roadJoins.insert(roadJoins.end(), list.begin(), list.end());
    }
    roadJoinStart.push_back(roadJoins.size());
}
}
