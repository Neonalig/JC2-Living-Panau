#include "../src/Plugin.cpp"

int main()
{
    // Each hook replaces a 5-byte CALL. Stock callees are where a hook forwards when no other mod hooked the site.
    constexpr DWORD sites[]{0x58457B, 0x584582, 0x584589, 0x79A52B, 0x522E31, 0x6115F2, 0x611642};
    if (std::size(spawnPatch) != std::size(sites))
        return 6;
    for (size_t i = 0; i < std::size(spawnPatch); ++i)
        if (spawnPatch[i].va != sites[i] || spawnPatch[i].size != 5 || spawnPatch[i].opcode != 0xE8 || !spawnPatch[i].redirect)
            return 3;
    if (stockTarget[RoadSite] != RoadPointVa || stockTarget[DisableSite] != EventInListVa || stockTarget[VehicleSite] != VehicleSpawnVa)
        return 7;
    if (options.preset != Preset::Lively || !options.prewarm || !options.biome || !options.heat || !options.dayCycle || !options.weather ||
        !options.despawnBias || !options.persistence || !options.distantAirSea || options.hiddenRange != 300 ||
        options.hiddenPedestrianRange != 150 || !options.behindCover)
        return 4;
    if (sizeof(Ring) != 32 || CategoryAt(nullptr, Air) != reinterpret_cast<BYTE*>(0x5E0 + 2 * 0x110))
        return 5;
    return 0;
}
