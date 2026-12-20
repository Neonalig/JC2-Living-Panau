#include "../src/Pads.h"
#include "../src/Population.h"

#include <cmath>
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

void HeatThinsTraffic()
{
    Check(HeatLevel(0) == 0 && HeatLevel(-0.5f) == 0 && HeatLevel(0.2f) == 1 && HeatLevel(3.0f) == 3 &&
          HeatLevel(4.5f) == 5 && HeatLevel(9.0f) == 5, "heat levels span (N-1, N]");
    Check(HeatMix(0).road == 1 && HeatMix(2).road == 0.5f && HeatMix(5).road == 0.3f && HeatMix(5).parked == 1,
          "heat follows JC3 ambient traffic budgets");
    const auto base = EnhancedEdition();
    const auto lively = PresetLevels(Preset::Lively, {});
    const auto calm = Compute(base, lively, HeatMix(0), 1.0f);
    const auto chase = Compute(base, lively, HeatMix(5), 1.0f);
    Check(chase.road < calm.road && chase.people < calm.people && chase.parked >= calm.parked,
          "heat 5 thins traffic and pedestrians, not parked cars");
    Check(chase.road + chase.sea + chase.air + chase.parked + Limits::vehicleReserve <= chase.vehicles,
          "heat leaves the responder reserve free");
}

void DayCycleCurve()
{
    const auto night = DayMix(3), rush = DayMix(8), noon = DayMix(12);
    Check(night.road < 0.65f && night.people <= 0.6f && night.parked > 1, "nights are quiet with more parked cars");
    Check(rush.road > noon.road && noon.people > rush.people, "road peaks at rush hour, pedestrians at midday");
    Check(std::fabs(DayMix(0).road - DayMix(24).road) < 1e-5f && std::fabs(DayMix(25).road - DayMix(1).road) < 1e-5f,
          "the day curve wraps at midnight");
    const auto mid = DayMix(7);
    Check(mid.road > DayMix(6).road && mid.road < DayMix(8).road, "the day curve is smooth between keys");
}

void DespawnFollowsSpeed()
{
    const Ring ring{{100, 120, 140, 480, 160, 30, 25, 50}};
    const auto still = Despawn(ring, 0, true, true);
    Check(still.values[4] == 160 && still.values[5] == 160, "standing still keeps traffic behind as far as in front");
    const auto fast = Despawn(ring, 40, true, true);
    Check(fast.values[4] == 240 && std::fabs(fast.values[5] - 18) < 1e-4f, "fast travel grows the front and shrinks the back");
    const auto off = Despawn(ring, 40, false, false);
    Check(off.values[4] == 160 && off.values[5] == 30, "both off keeps the deployed despawn ranges");
    Check(fast.values[3] == ring.values[3] && fast.values[6] == ring.values[6], "only despawn ranges change");
}

void RingsSettle()
{
    const Ring wide{{135, 162, 189, 648, 216, 40, 25, 50}};
    const Ring narrow{{100, 120, 140, 480, 160, 30, 25, 50}};
    const auto next = Settle(wide, narrow, 1.0f, 0.05f);
    Check(next.values[3] > narrow.values[3] && std::fabs(next.values[3] - 648 * 0.95f) < 1e-3f,
          "rings shrink by at most the rate per second");
    Check(Settle(narrow, wide, 1.0f, 0.05f).values[3] == wide.values[3], "rings grow at once");
    Ring ring = wide;
    for (int i = 0; i < 20; ++i)
        ring = Settle(ring, narrow, 1.0f, 0.05f);
    Check(ring.values[3] == narrow.values[3], "rings reach the target after the prewarm boost ends");
}

void AirSeaReachFurther()
{
    auto t = Compute(EnhancedEdition(), {}, Mix{}, 1.0f);
    const float road = t.roadRing.values[3], air = t.airRing.values[3];
    ExtendAirSea(t);
    Check(t.roadRing.values[3] == road && t.airRing.values[3] == air * distantAirSea && t.airRing.values[6] == 50,
          "distant air and sea widens only boat and aircraft ranges");
}

void WeatherThinsTraffic()
{
    const auto clear = WeatherMix(0, 0), storm = WeatherMix(1, 0), blizzard = WeatherMix(1, 1), drizzle = WeatherMix(0.25f, 0);
    Check(clear.people == 1 && clear.road == 1 && clear.air == 1 && clear.sea == 1, "clear weather keeps density");
    Check(std::fabs(storm.people - 0.3f) < 1e-5f && std::fabs(storm.road - 0.5f) < 1e-5f && storm.parked == 1, "a full storm thins to JC4 storm budgets");
    Check(blizzard.road < storm.road && std::fabs(blizzard.people - 0.3f) < 1e-5f, "a blizzard thins road traffic further than rain");
    Check(drizzle.road > storm.road && drizzle.road < 1, "light rain thins a little");
    Check(std::fabs(WeatherMix(4, -1).road - storm.road) < 1e-5f && WeatherMix(-2, 0).road == 1, "intensity and snow share are clamped");
    Check(WeatherMix(std::nanf(""), 0).road == 1, "an unreadable intensity keeps density");
    const auto base = EnhancedEdition();
    const auto lively = PresetLevels(Preset::Lively, {});
    const auto wet = Compute(base, lively, WeatherMix(1, 0), 1.0f);
    const auto dry = Compute(base, lively, Mix{}, 1.0f);
    Check(wet.road < dry.road && wet.people < dry.people && wet.parked >= dry.parked,
          "storms thin traffic and pedestrians, not parked cars");
}

void HiddenSpawns()
{
    // Camera at the origin looking down -z (JC2 back row is +z).
    View view{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}, 1.0f, 0.6f};
    Check(InView(view, {0, 0, -150}, 300), "a point straight ahead is visible");
    Check(!InView(view, {0, 0, 150}, 300), "a point behind is hidden");
    Check(!InView(view, {200, 0, -100}, 300), "a point far to the side is hidden");
    Check(!InView(view, {0, 0, -400}, 300), "a point beyond the hidden range may spawn");
    Check(InView(view, {3, 0, 2}, 300), "a point beside the camera within a vehicle length counts as visible");
}

void SightLines()
{
    const float eye[3]{0, 10, 0};
    SightLine line;
    Check(MakeSightLine(eye, {0, 8, -100}, SightLine::vehicleHeight, line), "a spot 100 m away gets a sight line");
    Check(std::fabs(line.direction[2] + 1) < 1e-4f && std::fabs(line.direction[1]) < 1e-4f,
          "the sight line aims at the spot top");
    Check(line.start == SightLine::skip && std::fabs(line.length - (100 - SightLine::endMargin)) < 1e-3f,
          "the sight line skips the player and stops short of the spot");
    Check(!MakeSightLine(eye, {0, 8, -20}, SightLine::vehicleHeight, line), "a spot inside the skip distance counts as visible");
    const float nan = std::nanf("");
    Check(!MakeSightLine(eye, {nan, 0, 0}, SightLine::pedestrianHeight, line), "an invalid spot counts as visible");

    RayBudget budget;
    int taken = 0;
    while (budget.Take())
        ++taken;
    Check(taken == RayBudget::perFrame && !budget.Take(), "the ray budget caps rays per frame");
    budget.Reset();
    Check(budget.Take(), "the ray budget refills each frame");
}
}

void PadHelicopters()
{
    using namespace pads;
    Check(std::size(padHelicopters) >= 30, "the pad table lists the military base attack helicopter pads");
    for (const auto& pad : padHelicopters)
        Check(pad.faction >= 1 && pad.faction <= 3 && std::hypot(pad.x - pad.baseX, pad.z - pad.baseZ) <= 600,
              "each pad belongs to a faction and lies within 600 m of its base");
    const auto& first = padHelicopters[0];
    Check(FindPad(first.x + 1, first.y - 1, first.z + 1) == 0, "a spawn set on a pad finds the pad");
    Check(FindPad(first.x + 5, first.y, first.z) < 0, "a spawn set 5 m off a pad is not a pad");

    Check(!Occupied(100, std::nanf("")) && !Occupied(100, 100.4f), "a bare pad is free");
    Check(Occupied(100, 103), "a vehicle on the pad occupies it");

    Pad state;
    Check(state.Step(false, 150, false) == Action::Respawn, "a disabled pad respawns when its area streams in");
    Check(state.Step(true, 150, false) == Action::None, "an enabled pad is left to the stock spawner");
    Check(state.Step(false, 150, false) == Action::None, "a pad used while the player is near stays empty");
    Check(state.Step(false, 600, false) == Action::None, "a pad does nothing while the player is away");
    Check(state.Step(false, 300, true) == Action::Wait, "an occupied pad waits on return");
    Check(state.Step(false, 300, false) == Action::Respawn, "a pad respawns once it clears");
}

int main(){
    StockKeepsDeployedValues();
    LivelyCityRespectsLimits();
    QuietPlacesThin();
    PlacesFromSettlements();
    PrewarmBursts();
    HeatThinsTraffic();
    DayCycleCurve();
    DespawnFollowsSpeed();
    RingsSettle();
    AirSeaReachFurther();
    WeatherThinsTraffic();
    HiddenSpawns();
    SightLines();
    PadHelicopters();
    return failures;
}
