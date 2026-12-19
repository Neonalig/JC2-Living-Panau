#include "../src/Plugin.cpp"

int main()
{
    IMAGE_NT_HEADERS32 nt{};
    nt.Signature = IMAGE_NT_SIGNATURE;
    nt.FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
    nt.FileHeader.TimeDateStamp = 0x4C1B5791;
    nt.OptionalHeader.SizeOfImage = 0x10D2000;
    if (!Supported(nt))
        return 1;
    ++nt.FileHeader.TimeDateStamp;
    if (Supported(nt))
        return 2;
    // Each patch replaces a CALL inside CWorldSim::Update to the stock spawn pass it wraps.
    constexpr DWORD targets[]{VehicleSpawnVa, PeopleSpawnVa, ParkedSpawnVa, RoadPointVa, PedestrianCheckVa};
    if (std::size(spawnPatch) != std::size(targets))
        return 6;
    for (size_t i = 0; i < std::size(spawnPatch); ++i)
    {
        DWORD displacement{};
        std::memcpy(&displacement, spawnPatch[i].expected.data() + 1, sizeof(displacement));
        if (spawnPatch[i].expected[0] != 0xE8 || spawnPatch[i].va + 5 + displacement != targets[i])
            return 3;
    }
    if (options.preset != Preset::Lively || !options.prewarm || !options.biome || !options.heat || !options.dayCycle || !options.weather ||
        !options.despawnBias || !options.persistence || !options.distantAirSea || options.hiddenRange != 300 ||
        options.hiddenPedestrianRange != 150)
        return 4;
    if (sizeof(Ring) != 32 || CategoryAt(nullptr, Air) != reinterpret_cast<BYTE*>(0x5E0 + 2 * 0x110))
        return 5;
    return 0;
}
