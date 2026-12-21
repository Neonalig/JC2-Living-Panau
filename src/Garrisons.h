#pragma once

#include "Population.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace garrisons {

using population::Level;
using population::SettlementKind;

/// Largest location soldier squad file, bofcx5.aiteam.
constexpr int largestSquad = 5;

/// Distance within which a squad belongs to a faction stronghold.
constexpr float strongholdRange = 450;

/// Returns the file name of a team file path.
inline const char* FileName(const char* path)
{
    const char* name = path;
    for (const char* c = path; *c; ++c)
        if (*c == '\\' || *c == '/')
            name = c + 1;
    return name;
}

/// True when text starts with a lower-case prefix, ignoring case.
inline bool StartsWith(const char* text, const char* prefix)
{
    for (; *prefix; ++text, ++prefix)
        if (std::tolower(static_cast<unsigned char>(*text)) != *prefix)
            return false;
    return true;
}

/// Members of a location soldier squad file: N for bofcx<N>.aiteam in any folder, 0 for any other team file.
inline int SquadSize(const char* path)
{
    const char* name = FileName(path);
    if (!StartsWith(name, "bofcx") || name[5] < '1' || name[5] > '9' || !StartsWith(name + 6, ".aiteam") ||
        name[13] != '\0')
        return 0;
    return name[5] - '0';
}

/// Copies a squad file path with another member count. Returns false when the path is no squad file or does not fit.
inline bool ResizeSquad(const char* path, int size, char* out, size_t room)
{
    const size_t length = std::strlen(path);
    if (!SquadSize(path) || size < 1 || size > 9 || length + 1 > room)
        return false;
    std::memcpy(out, path, length + 1);
    out[FileName(path) - path + 5] = static_cast<char>('0' + size);
    return true;
}

/// Extra members each location squad gets at a Locations level.
inline int ExtraMembers(Level level)
{
    switch (level)
    {
    case Level::LivedIn: return 1;
    case Level::Busy: return 2;
    default: return 0;
    }
}

/// Members a location squad of a stock size gets at a Locations level, up to the largest squad file.
inline int SquadTarget(int stock, Level level)
{
    return stock > 0 ? std::max(stock, std::min(largestSquad, stock + ExtraMembers(level))) : 0;
}

/// Faction members guard completed military bases at every Locations level but Stock.
inline bool FactionGuards(Level level)
{
    return level != Level::Stock;
}

/// Spawn set contexts of location squads. Mission squads use lower contexts.
inline bool LocationContext(int context)
{
    return context == 3 || context == 4;
}

/// Reach of a location's garrison from its centre, by kind. 0 for kinds without one.
inline float GarrisonRange(SettlementKind kind)
{
    switch (kind)
    {
    case SettlementKind::Military: return 450;
    case SettlementKind::Station: return 300;
    case SettlementKind::Harbour: return 500;
    case SettlementKind::Airport: return 800;
    default: return 0;
    }
}

/// Returns the stronghold within strongholdRange of a point, or null.
inline const population::Stronghold* NearStronghold(float x, float z)
{
    for (const auto& hold : population::strongholds)
        if (std::hypot(x - hold.x, z - hold.z) < strongholdRange)
            return &hold;
    return nullptr;
}

/// Index of the settlement whose garrison a point belongs to: the nearest military base, comm station, harbour or
/// airport within its garrison range. -1 elsewhere and at strongholds, whose squads belong to the faction missions.
inline int GarrisonSite(float x, float z)
{
    if (NearStronghold(x, z))
        return -1;
    int best = -1;
    float nearest = 1e9f;
    for (int i = 0; i < static_cast<int>(std::size(population::settlements)); ++i)
    {
        const auto& settlement = population::settlements[i];
        const float range = GarrisonRange(settlement.kind);
        const float d = population::Distance(x, z, settlement);
        if (d < range && d < nearest)
        {
            nearest = d;
            best = i;
        }
    }
    return best;
}

/// Faction of the stronghold nearest a point.
inline int HoldingFaction(float x, float z)
{
    const population::Stronghold* nearest = &population::strongholds[0];
    for (const auto& hold : population::strongholds)
        if (std::hypot(x - hold.x, z - hold.z) < std::hypot(x - nearest->x, z - nearest->z))
            nearest = &hold;
    return nearest->faction;
}

/// True for the factions that hold strongholds.
inline bool StrongholdFaction(int faction)
{
    return faction >= 1 && faction <= 3;
}

inline const char* KindName(SettlementKind kind)
{
    switch (kind)
    {
    case SettlementKind::Military: return "military base";
    case SettlementKind::Station: return "comm station";
    case SettlementKind::Harbour: return "harbour";
    case SettlementKind::Airport: return "airport";
    default: return "settlement";
    }
}

}
