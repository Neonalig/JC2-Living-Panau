#include "WorldData.h"
#include "FarTraffic.h"
#include "Pads.h"
#include "Formats.h"

#include <Windows.h>
#include <zlib.h>
#include <cstring>
#include <fstream>
#include <set>

namespace world {
namespace {
using namespace traffic;
using jc2::ByteView;
using jc2::Bytes;
using jc2::Require;
using jc2::Slice;
using jc2::U32;
namespace fs = std::filesystem;
#include "WorldKeys.inc"

using PadPosition = std::array<float, 3>;
struct Objects
{
    std::vector<Line> roads;
    std::set<PadPosition> pads;
};

float Number(ByteView bytes, unsigned index)
{
    float f;
    std::memcpy(&f, Slice(bytes, index * 4, 4).data(), 4);
    Require(std::isfinite(f), "Invalid world coordinate");
    return f;
}

struct Object
{
    std::string_view type, disable, model;
    ByteView transform, spline;
    unsigned roadType{~0u}, size{}, speed{}, valid{};
    bool spawnEvent{}, attackHeli{};

    void Property(unsigned key, ByteView data)
    {
        const std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());
        switch (key)
        {
        case 0x1473B179: type = text; break;
        case 0x6CA6D4B9: transform = data; break;
        case 0xFA726895: model = text; break;
        case 0x83DEBF1B: disable = text; break;
        case 0x7A7D0F4B: spawnEvent = true; break;
        case 0xAEE9B37C: roadType = U32(data, 0); break;
        case 0xE3B6DC5D: if (data.size() == 4) size = U32(data, 0); break;
        case 0x4FFDB294: speed = U32(data, 0); break;
        case 0x07C0F6BC: valid = U32(data, 0); break;
        case 0x4070CCC1: spline = data; break;
        }
    }

    void Collect(Objects& output) const
    {
        if (type == "CSpawnSet" && attackHeli && !spawnEvent && disable.ends_with("::disable.spawn"))
        {
            PadPosition pad{};
            for (int k = 0; k < 3; ++k)
                pad[k] = static_cast<float>(std::nearbyint(Number(transform, k + 9) * 10.) / 10.);
            output.pads.insert(pad);
        }
        if (type != "CRoadObject" || valid != 1 || (roadType != 0 && roadType != 8) || spline.size() < 64)
            return;
        Require(spline.size() % 16 == 0, "Invalid road spline");
        std::vector<Node> nodes;
        for (unsigned i = 0; i < spline.size() / 4; i += 4)
        {
            const double x = Number(spline, i), y = Number(spline, i + 1), z = Number(spline, i + 2);
            Node p{};
            for (unsigned k = 0; k < 3; ++k)
                p[k] = x * Number(transform, k) + y * Number(transform, k + 3) + z * Number(transform, k + 6) +
                       Number(transform, k + 9);
            p[3] = Number(spline, i + 3);
            nodes.push_back(p);
        }
        output.roads.push_back(Sample(nodes, speed == 4 || size >= 3 ? 2 : size == 2 ? 1 : 0));
    }
};

// Walk the BLO property containers in place. Only road splines need storage beyond the current node.
class Reader
{
    ByteView data;
    Objects& output;

    ByteView Take(unsigned size)
    {
        const auto value = Slice(data, 0, size);
        data = data.subspan(size);
        return value;
    }
    unsigned Word() { return jc2::U16(Take(2), 0); }
    unsigned Dword() { return U32(Take(4), 0); }

    ByteView Value()
    {
        constexpr unsigned sizes[]{0, 4, 4, 0, 8, 12, 16, 36, 48};
        const auto type = Take(1)[0];
        if (type == 3)
            return Take(Word());
        if (type == 9 || type == 10)
        {
            const auto count = Dword();
            Require(count <= data.size() / 4, "Invalid world array");
            return Take(count * 4);
        }
        Require(type && type < std::size(sizes), "Invalid world property");
        return Take(sizes[type]);
    }

    bool ReadNode(unsigned depth)
    {
        Require(depth < 64, "Invalid world tree");
        Object item;
        const unsigned sections = Take(1)[0];
        for (unsigned s = 0; s < sections; ++s)
        {
            const auto kind = Word(), count = Word();
            if (kind == 3)
            {
                Take(count);
                continue;
            }
            Require(kind >= 1 && kind <= 5, "Invalid world section");
            for (unsigned i = 0; i < count; ++i)
            {
                const auto key = Dword();
                if (kind <= 2)
                    Take(key);
                if (kind == 1 || kind == 4)
                    item.attackHeli |= ReadNode(depth + 1);
                else
                    item.Property(kind == 5 ? key : 0, Value());
            }
        }
        item.Collect(output);
        return item.attackHeli || (item.type == "CVehicleComponent" && item.model.find("attackheli") != std::string_view::npos);
    }
public:
    Reader(ByteView member, Objects& objects) : data(member), output(objects) {}
    void ReadAll()
    {
        while (!data.empty())
            ReadNode(0);
    }
};

void ReadBundle(ByteView bundle, Objects& objects)
{
    Require(U32(bundle, 4) == 0x43524153, "Invalid world bundle");
    auto directory = Slice(bundle, 16, U32(bundle, 12));
    while (directory.size() >= 4)
    {
        const auto length = U32(directory, 0);
        if (!length)
            break;
        const auto raw = Slice(directory, 4, length);
        std::string name(raw.begin(), raw.end());
        while (!name.empty() && !name.back())
            name.pop_back();
        const auto record = Slice(directory, length + 4, 8);
        directory = directory.subspan(length + 12);
        if (name.ends_with(".blo"))
            Reader(Slice(bundle, U32(record, 0), U32(record, 4)), objects).ReadAll();
    }
}

constexpr const char* archives[]{"pc0", "pc1", "pc2"};

std::vector<PadPosition> Build(const fs::path& folder, void (*progress)(float))
{
    Objects objects;
    unsigned count = 0;
    for (const auto* name : archives)
    {
        const auto path = folder / name;
        std::ifstream table(fs::path(path).replace_extension(".tab"), std::ios::binary);
        std::ifstream archive(fs::path(path).replace_extension(".arc"), std::ios::binary);
        unsigned header{}, row[3]{};
        table.read(reinterpret_cast<char*>(&header), sizeof(header));
        Require(header == 0x800 && archive, "Invalid world archive");
        while (table.read(reinterpret_cast<char*>(row), sizeof(row)))
        {
            if (!std::binary_search(std::begin(worldKeys), std::end(worldKeys), row[0]))
                continue;
            Require(row[2] && row[2] <= 64 * 1024 * 1024, "Invalid world bundle size");
            Bytes data(row[2]);
            archive.seekg(row[1]);
            archive.read(reinterpret_cast<char*>(data.data()), row[2]);
            Require(!!archive, "Failed reading world bundle");
            ReadBundle(jc2::Inflate(data), objects);
            ++count;
            if (progress)
                progress(static_cast<float>(count) / std::size(worldKeys));
        }
    }
    Require(count == std::size(worldKeys), "Missing world bundles");
    Connect(std::move(objects.roads));
    return {objects.pads.begin(), objects.pads.end()};
}

void AssignPads(const std::vector<PadPosition>& positions)
{
    for (auto [x, y, z] : positions)
    {
        const population::Settlement* base = nullptr;
        float nearest = 600;
        for (const auto& s : population::settlements)
            if (s.baseName)
            {
                const auto distance = std::hypot(x - s.x, z - s.z);
                if (distance <= nearest)
                {
                    nearest = distance;
                    base = &s;
                }
            }
        if (!base)
            continue;
        nearest = INFINITY;
        int faction = 0;
        for (const auto& s : population::strongholds)
        {
            const auto distance = std::hypot(x - s.x, z - s.z);
            if (distance < nearest)
            {
                nearest = distance;
                faction = s.faction;
            }
        }
        pads::padHelicopters.push_back({x, y, z, base->x, base->z, faction, base->baseName});
    }
}

Bytes Identity(const fs::path& folder)
{
    Bytes header;
    jc2::Append(header, "LPWN");
    jc2::Append32(header, 1);
    for (const auto* name : archives)
        for (const auto* ext : {".tab", ".arc"})
        {
            const auto file = (folder / name).replace_extension(ext);
            for (auto value : {fs::file_size(file), static_cast<uint64_t>(fs::last_write_time(file).time_since_epoch().count())})
            {
                jc2::Append32(header, static_cast<unsigned>(value));
                jc2::Append32(header, static_cast<unsigned>(value >> 32));
            }
        }
    return header;
}

void Tables(auto visit, std::vector<PadPosition>& pads)
{
    visit(roadPoints);
    visit(roadTable);
    visit(roadJoinStart);
    visit(roadJoins);
    visit(pads);
}

bool Restore(const fs::path& file, ByteView header, std::vector<PadPosition>& pads)
{
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    const auto size = stream.tellg();
    if (size < 0 || size > 4 * 1024 * 1024)
        return false;
    Bytes data(static_cast<unsigned>(size));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(data.data()), data.size()) || data.size() < header.size() + 4 ||
        !std::equal(header.begin(), header.end(), data.begin()))
        return false;
    ByteView payload = ByteView(data).subspan(header.size() + 4);
    if (crc32(0, payload.data(), payload.size()) != U32(data, header.size()))
        return false;
    try
    {
        Tables([&](auto& rows) {
            const auto count = U32(payload, 0);
            Require(count <= (payload.size() - 4) / sizeof(rows[0]), "Invalid cached table");
            rows.resize(count);
            const unsigned bytes = count * sizeof(rows[0]);
            if (bytes)
                std::memcpy(rows.data(), payload.data() + 4, bytes);
            payload = payload.subspan(4 + bytes);
        }, pads);
        if (!payload.empty() || roadTable.empty() || roadTable.size() > 32768 || roadJoins.empty() ||
            roadJoinStart.size() != 2 * roadTable.size() + 1 || roadJoinStart.back() != roadJoins.size() ||
            !std::is_sorted(roadJoinStart.begin(), roadJoinStart.end()))
            return false;
        unsigned first = 0;
        for (auto r : roadTable)
        {
            if (r.first != first || r.count < 2 || r.kind > 2 || r.way > 2)
                return false;
            first += r.count;
        }
        return first == roadPoints.size() && *std::max_element(roadJoins.begin(), roadJoins.end()) < 2 * roadTable.size();
    }
    catch (const std::runtime_error&)
    {
        return false;
    }
}

void Store(const fs::path& file, Bytes data, std::vector<PadPosition>& pads)
{
    const auto at = data.size();
    jc2::Append32(data, 0);
    Tables([&](const auto& rows) {
        jc2::Append32(data, rows.size());
        jc2::Append(data, ByteView(reinterpret_cast<const uint8_t*>(rows.data()), rows.size() * sizeof(rows[0])));
    }, pads);
    jc2::Set32(data, at, crc32(0, data.data() + at + 4, data.size() - at - 4));
    fs::create_directories(file.parent_path());
    auto temp = file;
    temp += L".partial-" + std::to_wstring(GetCurrentProcessId());
    Require(!fs::is_symlink(file.parent_path()) && !fs::is_symlink(file) && !fs::is_symlink(temp), "Invalid cache path");
    std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
    stream.write(reinterpret_cast<const char*>(data.data()), data.size());
    stream.close();
    if (!stream || !MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        std::error_code error;
        fs::remove(temp, error);
        throw std::runtime_error("Could not store road cache");
    }
}
}

Load Read(const fs::path& game, const fs::path& cache, void (*progress)(float))
{
    const auto folder = game / "archives_win32";
    const auto header = Identity(folder);
    std::vector<PadPosition> positions;
    pads::padHelicopters.clear();
    if (Restore(cache, header, positions))
    {
        AssignPads(positions);
        return Load::Cached;
    }
    Tables([](auto& rows) { rows.clear(); }, positions);
    positions = Build(folder, progress);
    AssignPads(positions);
    try
    {
        Store(cache, header, positions);
        return Load::Built;
    }
    catch (const std::exception&)
    {
        return Load::Uncached;
    }
}
}
