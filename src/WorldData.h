#pragma once

#include <array>
#include <filesystem>
#include <vector>

namespace world {
using Point = std::array<short, 3>;
using Node = std::array<double, 4>;
struct Line
{
    std::vector<Point> points;
    unsigned char kind;
};

/// Samples and simplifies one Hermite spline into quantized road points.
Line Sample(const std::vector<Node>& nodes, unsigned char kind);
/// Joins the roads and assigns highway directions.
void Connect(std::vector<Line> lines);

enum class Load { Built, Cached, Uncached };
/// Builds the road and pad tables once on the startup worker. A failed cache write leaves both usable.
Load Read(const std::filesystem::path& game, const std::filesystem::path& cache, void (*progress)(float) = nullptr);
}
