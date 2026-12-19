#include "../src/Population.h"

#include <cstdio>

using namespace population;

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

Baseline EnhancedEdition()
{
    // Deployed Enhanced Edition values: Better Traffic worldsim.bin and Improved AI spawnsettings.bin.
    Baseline b;
    b.people = 16;
    b.road = 18;
    b.sea = 6;
    b.air = 3;
    b.parked = 8;
    b.peopleRing = {{50, 90, 60, 180, 90, 20, 30, 80}};
    b.roadRing = {{100, 120, 140, 480, 160, 30, 25, 50}};
    b.seaRing = {{300, 400, 500, 600, 700, 100, 30, 50}};
    b.airRing = {{400, 500, 600, 800, 1200, 200, 50, 200}};
    b.parkedMin = 80;
    b.parkedMax = 130;
    b.characters = 75;
    b.vehicles = 50;
    return b;
}

Baseline Vanilla()
{
    Baseline b = EnhancedEdition();
    b.people = 15;
    b.road = 15;
    b.sea = 4;
    b.air = 1;
    b.parked = 2;
    b.characters = 30;
    b.vehicles = 10;
    return b;
}

void StockKeepsDeployedValues()
{
    for (const auto& base : {EnhancedEdition(), Vanilla()})
    {
        const auto t = Compute(base, PresetLevels(Preset::Stock, {}), Mix{}, 1.0f);
        Check(t.people == base.people && t.road == base.road && t.sea == base.sea && t.air == base.air &&
              t.parked == base.parked, "stock preset keeps deployed counts");
        Check(t.characters == base.characters && t.vehicles == base.vehicles, "stock preset keeps deployed caps");
        Check(t.roadRing.values[3] == base.roadRing.values[3] && t.parkedMax == base.parkedMax,
              "stock preset keeps spawn distances");
    }
}

void LivelyCityRespectsLimits()
{
    const auto base = EnhancedEdition();
    const auto t = Compute(base, PresetLevels(Preset::Busy, {}), PlaceMix(Place::City), Prewarm::distanceBoost);
    Check(t.people <= Limits::people && t.road <= Limits::road && t.sea <= Limits::sea && t.air <= Limits::air &&
          t.parked <= Limits::parked, "busy city stays within ambient limits");
    Check(t.road + t.sea + t.air + t.parked + Limits::vehicleReserve <= Limits::vehicles,
          "ambient vehicles leave the heat reserve free");
    Check(t.vehicles <= Limits::vehicles && t.characters <= Limits::characters, "caps stay within engine ceilings");
    Check(t.characters >= base.characters && t.vehicles >= base.vehicles, "caps never drop below the deployed values");
    Check(t.roadRing.values[4] > base.roadRing.values[4] * 2 && t.roadRing.values[6] == base.roadRing.values[6],
          "spawn distance scales ranges but not the speed and height pivots");
}

void QuietPlacesThin()
{
    const auto base = EnhancedEdition();
    const auto lively = PresetLevels(Preset::Lively, {});
    const auto sea = Compute(base, lively, Surroundings(Place::Sea, Climate::Other), 1.0f);
    const auto city = Compute(base, lively, Surroundings(Place::City, Climate::Desert), 1.0f);
    const auto desert = Compute(base, lively, Surroundings(Place::Rural, Climate::Desert), 1.0f);
    Check(sea.road < city.road && sea.sea > city.sea, "open sea swaps road traffic for boats");
    Check(desert.people < city.people, "desert wilds are quieter than a city");
    Check(city.people == Compute(base, lively, PlaceMix(Place::City), 1.0f).people, "climate does not thin cities");
    const auto off = Compute(base, {100, 100, 0, 0, 100}, Mix{}, 1.0f);
    Check(off.sea == 0 && off.air == 0, "zero air and sea traffic removes them");
}

void PlacesFromSettlements()
{
    Check(std::size(settlements) == 369, "settlement table holds 369 entries");
    Check(PlaceAt(3716.15f - 16384, 11529.365f - 16384, false) == Place::City, "Panau City Park District is a city");
    Check(PlaceAt(9748.186f - 16384, 12798.526f - 16384, false) == Place::Airport, "Panau International is an airport");
    Check(PlaceAt(14834.2f - 16384 + 200, 17323.5f - 16384, false) == Place::Harbour, "Pulau Berapi is a harbour");
    Check(PlaceAt(-16000, -16000, true) == Place::Sea, "far corner over water is sea");
    Check(PlaceAt(-16000, -16000, false) == Place::Rural, "far corner over land is rural");
}

void PrewarmBursts()
{
    Prewarm p;
    Check(p.Update(0.05f, 1 / 60.0f) == 0, "walking does not prewarm");
    Check(p.Update(1.0f, 1 / 60.0f) == Prewarm::passes && p.Boost() > 1, "60 m/s triggers prewarm and boost");
    Check(p.Update(0.1f, 1 / 60.0f) == Prewarm::passes && p.Boost() == 1, "prewarm continues after slowing");
    for (int i = 0; i < 300; ++i)
        p.Update(0.1f, 1 / 60.0f);
    Check(p.Update(0.1f, 1 / 60.0f) == 0, "prewarm ends after the settle time");
    Check(p.Update(2000.0f, 1.0f) == Prewarm::passes, "fast travel triggers prewarm");
}
}

int main()
{
    StockKeepsDeployedValues();
    LivelyCityRespectsLimits();
    QuietPlacesThin();
    PlacesFromSettlements();
    PrewarmBursts();
    return failures;
}
