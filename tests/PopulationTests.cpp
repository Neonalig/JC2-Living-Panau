#include "../src/Garrisons.h"
#include "../src/Pads.h"
#include "../src/Population.h"
#include "../src/Lifetimes.h"

#include <cmath>
#include <cstdio>
#include <string_view>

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
    b.instances = 35;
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

Presets All(Level level)
{
    Presets p;
    for (auto& a : p.area)
        a = level;
    for (auto& t : p.period)
        t = level;
    return p;
}

void StockKeepsDeployedValues()
{
    for (const auto& base : {EnhancedEdition(), Vanilla()})
    {
        const auto mix = Density(Place::Rural, Climate::Jungle, 3, All(Level::Stock));
        const auto t = Compute(base, mix, 1.0f, 1.0f, false);
        Check(t.people == base.people && t.road == base.road && t.sea == base.sea && t.air == base.air &&
              t.parked == base.parked, "stock presets keep deployed counts");
        Check(t.characters == base.characters && t.vehicles == base.vehicles && t.instances == base.instances,
              "stock presets keep deployed caps");
        Check(t.roadRing.values[3] == base.roadRing.values[3] && t.parkedMax == base.parkedMax &&
              t.seaRing.values[0] == base.seaRing.values[0], "stock presets keep spawn distances");
    }
}

void BusyCityRespectsLimits()
{
    const auto base = EnhancedEdition();
    const auto t = Compute(base, Density(Place::City, Climate::Other, 12, All(Level::Busy)), 1.5f, Prewarm::distanceBoost,
                           true);
    Check(t.people <= Limits::people && t.road <= Limits::road && t.sea <= Limits::sea && t.air <= Limits::air &&
          t.parked <= Limits::parked, "busy city stays within ambient limits");
    Check(t.road + t.sea + t.air + t.parked + Limits::vehicleReserve <= Limits::vehicles,
          "ambient vehicles leave the heat reserve free");
    Check(t.vehicles <= Limits::vehicles && t.characters <= Limits::characters, "caps stay within engine ceilings");
    Check(t.characters >= base.characters && t.vehicles >= base.vehicles, "caps never drop below the deployed values");
    Check(t.instances == t.characters, "the character instance cap follows the character cap");
    Check(t.roadRing.values[4] > base.roadRing.values[4] * 2 && t.roadRing.values[6] == base.roadRing.values[6],
          "spawn distance scales ranges but not the speed and height pivots");
}

void PlacesShapeDensity()
{
    const auto lived = All(Level::LivedIn);
    const auto sea = Density(Place::Sea, Climate::Other, 12, lived);
    const auto city = Density(Place::City, Climate::Desert, 12, lived);
    const auto desert = Density(Place::Rural, Climate::Desert, 12, lived);
    Check(sea.road < city.road && sea.sea > city.sea, "open sea swaps road traffic for boats");
    Check(desert.people < city.people, "desert wilds are quieter than a city");
    Check(city.people == Density(Place::City, Climate::Other, 12, lived).people, "climate does not thin cities");
    Check(Density(Place::Shore, Climate::Jungle, 12, lived).sea > Density(Place::Rural, Climate::Jungle, 12, lived).sea,
          "rivers and coasts get more boats than inland roads");
    Check(AreaOf(Place::Rural, Climate::Desert) == Area::Wilderness && AreaOf(Place::Rural, Climate::Jungle) == Area::RuralRoad &&
          AreaOf(Place::Shore, Climate::Jungle) == Area::Coast && AreaOf(Place::Town, Climate::Other) == Area::Village,
          "places map to their area presets");
}

void NightsNeverEmpty()
{
    const auto base = EnhancedEdition();
    for (const auto level : {Level::Quiet, Level::LivedIn, Level::Busy})
    {
        const auto p = All(level);
        for (const auto place : {Place::Rural, Place::Shore, Place::Village})
            for (const auto climate : {Climate::Jungle, Climate::Desert, Climate::Arctic})
            {
                const auto night = Density(place, climate, 2, p);
                const auto floor = LevelFloor(p.At(AreaOf(place, climate)));
                Check(night.road >= floor.road && night.people >= floor.people && night.sea >= floor.sea,
                      "every area keeps its floor at night");
            }
    }
    const auto lived = All(Level::LivedIn);
    const auto road = Compute(base, Density(Place::Rural, Climate::Jungle, 2, lived), 1.25f, 1.0f, true);
    Check(road.road >= base.road, "a lived-in jungle road at night keeps at least the deployed daytime traffic");
    const auto quiet = Compute(base, Density(Place::Rural, Climate::Jungle, 2, All(Level::Quiet)), 1.0f, 1.0f, true);
    Check(quiet.road >= base.road / 2 && quiet.sea >= base.sea / 2, "a quiet night keeps half the deployed traffic");
}

void PresetsOrder()
{
    const auto base = EnhancedEdition();
    const auto quiet = Compute(base, Density(Place::Village, Climate::Other, 12, All(Level::Quiet)), 1.0f, 1.0f, true);
    const auto lived = Compute(base, Density(Place::Village, Climate::Other, 12, All(Level::LivedIn)), 1.0f, 1.0f, true);
    const auto busy = Compute(base, Density(Place::Village, Climate::Other, 12, All(Level::Busy)), 1.0f, 1.0f, true);
    Check(quiet.people < lived.people && lived.people < busy.people && quiet.road < lived.road && lived.road < busy.road,
          "quiet, lived in and busy rise in order");
    Presets mixed = All(Level::LivedIn);
    mixed.area[static_cast<int>(Area::City)] = Level::Busy;
    Check(Density(Place::City, Climate::Other, 12, mixed).people > Density(Place::City, Climate::Other, 12, All(Level::LivedIn)).people &&
          Density(Place::Village, Climate::Other, 12, mixed).people == Density(Place::Village, Climate::Other, 12, All(Level::LivedIn)).people,
          "an area preset changes only its area");
}

void WiderRingsKeepDensity()
{
    const auto base = EnhancedEdition();
    const auto near = Compute(base, Mix{}, 1.0f, 1.0f, false);
    const auto far = Compute(base, Mix{}, 1.2f, 1.0f, false);
    Check(far.road == Scale(base.road, 1.44f, Limits::road) && far.road > near.road,
          "counts grow with the spawn ring's area");
    const auto boats = Compute(base, Mix{}, 1.0f, 1.0f, true);
    Check(boats.seaRing.values[0] == 100 && boats.seaRing.values[2] == 400 && boats.seaRing.values[4] == 700,
          "the near boat ring spawns 100-400 m out and keeps the despawn ranges");
    const auto off = Compute(base, {1, 1, 0, 0, 1}, 1.0f, 1.0f, false);
    Check(off.sea == 0 && off.air == 0, "zero air and sea density removes them");
}

void PlacesFromSettlements()
{
    Check(std::size(settlements) == 369, "settlement table holds 369 entries");
    Check(PlaceAt(3716.15f - 16384, 11529.365f - 16384, false) == Place::City, "Panau City Park District is a city");
    Check(PlaceAt(9748.186f - 16384, 12798.526f - 16384, false) == Place::Airport, "Panau International is an airport");
    Check(PlaceAt(14834.2f - 16384 + 200, 17323.5f - 16384, false) == Place::Harbour, "Pulau Berapi is a harbour");
    Check(PlaceAt(-16000, -16000, true) == Place::Sea, "far corner over water is sea");
    Check(PlaceAt(-16000, -16000, false) == Place::Rural, "far corner over land is rural");
    Check(PlaceAt(-16000, -16000, false, true) == Place::Shore, "land beside a river is shore");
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
    const auto calm = Compute(base, HeatMix(0), 1.25f, 1.0f, true);
    const auto chase = Compute(base, HeatMix(5), 1.25f, 1.0f, true);
    Check(chase.road < calm.road && chase.people < calm.people && chase.parked >= calm.parked,
          "heat 5 thins traffic and pedestrians, not parked cars");
    Check(chase.road + chase.sea + chase.air + chase.parked + Limits::vehicleReserve <= chase.vehicles,
          "heat leaves the responder reserve free");
}

void DayPeriods()
{
    float w[3];
    PeriodWeights(2, w);
    Check(w[0] == 1 && w[1] == 0 && w[2] == 0, "02:00 is night");
    PeriodWeights(6, w);
    Check(w[1] == 1, "06:00 is dawn");
    PeriodWeights(12, w);
    Check(w[2] == 1, "noon is day");
    PeriodWeights(18.25f, w);
    Check(w[1] > 0 && w[2] > 0 && std::fabs(w[0] + w[1] + w[2] - 1) < 1e-5f, "dusk blends into day");
    const auto lived = All(Level::LivedIn);
    const auto night = TimeMix(3, lived), noon = TimeMix(12, lived);
    Check(night.road < noon.road && night.people < noon.people && night.parked > noon.parked,
          "nights are quieter with more parked cars");
    Check(std::fabs(TimeMix(0, lived).road - TimeMix(24, lived).road) < 1e-5f &&
          std::fabs(TimeMix(25, lived).road - TimeMix(1, lived).road) < 1e-5f, "the day wraps at midnight");
    const auto stock = TimeMix(3, All(Level::Stock));
    Check(stock.road == 1 && stock.people == 1, "a stock night leaves the hour to the deployed night factor");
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

void AircraftReachFurther()
{
    auto t = Compute(EnhancedEdition(), Mix{}, 1.0f, 1.0f, false);
    const float road = t.roadRing.values[3], sea = t.seaRing.values[3], air = t.airRing.values[3];
    ExtendAir(t);
    Check(t.roadRing.values[3] == road && t.seaRing.values[3] == sea && t.airRing.values[3] == air * distantAir &&
          t.airRing.values[6] == 50, "distant aircraft widens only aircraft ranges");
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
    const auto wet = Compute(base, WeatherMix(1, 0), 1.25f, 1.0f, true);
    const auto dry = Compute(base, Mix{}, 1.25f, 1.0f, true);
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

void DespawnClearsSpawnRing()
{
    Ring ring{{100, 120, 140, 480, 200, 200, 25, 50}};
    const Ring wide = Margin(ring, 226);
    Check(wide.values[4] > 226 * 1.2f && wide.values[5] > 226 * 1.2f, "despawn ranges reach past the spawn radius");
    Check(Margin(ring, 100).values[4] == 200, "wider despawn ranges are kept");
    Check(wide.values[3] == 480, "spawn ranges are untouched");
}

void SpawnLifetimes()
{
    lifetimes::Tracker tracker;
    int a{}, b{}, c{};
    // a spawns at 180 m and leaves range after 3 s; b dies after 20 s; c stops being checked.
    tracker.Check(&a, 1000, 180, false, 0, true);
    tracker.Check(&b, 1000, 90, false, 0, true);
    tracker.Check(&c, 1000, 50, false, 0, false);
    tracker.Check(&a, 4000, 190, true, 0, true);
    tracker.Check(&a, 4100, 190, true, 0, true);
    tracker.Check(&b, 21000, 95, true, 2, true);
    tracker.Prune(21000, false);
    const auto& steady = tracker.tallies[1];
    Check(steady[0].count == 1 && steady[0].ages[0] == 1, "out of range despawn counted once with its age");
    Check(steady[0].spawnDistance == 180 && steady[0].endDistance == 190, "range despawn keeps spawn and end distance");
    Check(steady[1].count == 1 && steady[1].ages[2] == 1, "state despawn aged 20 s");
    Check(tracker.tallies[0][2].count == 1 && tracker.tallies[0][2].ages[0] == 1, "unchecked spawn ends as gone");
    Check(tracker.Tracked() == 0, "ended spawns are not tracked");
    tracker.ResetTallies();
    Check(tracker.tallies[1][0].count == 0, "tallies reset");
    Check(std::fabs(lifetimes::HourStep(23.9f, 0.1f) - 0.2f) < 1e-3f, "clock steps across midnight");
    Check(std::fabs(lifetimes::HourStep(21.0f, 9.0f) + 12.0f) < 1e-3f || std::fabs(lifetimes::HourStep(21.0f, 9.0f) - 12.0f) < 1e-3f,
          "night to day is a jump");
}

void GarrisonSquads()
{
    using namespace garrisons;
    Check(SquadSize("Teams\\bofcx3.aiteam") == 3 && SquadSize("BOFCX1.aiteam") == 1, "squad files give their size");
    Check(!SquadSize("bofc_towerguardx1.aiteam") && !SquadSize("mop.civilian.aiteam") && !SquadSize("bofcx2.aiteam.x"),
          "other team files are no squads");
    char path[32];
    Check(ResizeSquad("Teams\\bofcx1.aiteam", 3, path, sizeof(path)) && std::string_view(path) == "Teams\\bofcx3.aiteam",
          "squad file resized");
    Check(!ResizeSquad("Teams\\bofcx1.aiteam", 3, path, 8), "resize respects the buffer");
    Check(SquadTarget(1, Level::Stock) == 1 && SquadTarget(1, Level::Quiet) == 1, "stock and quiet keep squads");
    Check(SquadTarget(1, Level::LivedIn) == 2 && SquadTarget(2, Level::Busy) == 4, "lived in and busy add members");
    Check(SquadTarget(4, Level::Busy) == 5 && SquadTarget(5, Level::Busy) == 5, "squads stop at the largest file");
    Check(!FactionGuards(Level::Stock) && FactionGuards(Level::Quiet), "faction guards past stock");
    Check(LocationContext(3) && LocationContext(4) && !LocationContext(2) && !LocationContext(1), "mission squads kept");
    const auto& hold = population::strongholds[0];
    Check(GarrisonSite(hold.x, hold.z) == -1 && NearStronghold(hold.x, hold.z), "strongholds have no garrison");
    Check(HoldingFaction(hold.x + 10, hold.z) == hold.faction, "nearest stronghold holds the region");
    for (const auto& settlement : population::settlements)
    {
        if (settlement.kind != population::SettlementKind::Harbour || NearStronghold(settlement.x, settlement.z))
            continue;
        const int site = GarrisonSite(settlement.x + 50, settlement.z);
        Check(site >= 0 && GarrisonRange(population::settlements[site].kind) > 0, "harbour squads join a garrison");
        break;
    }
    Check(GarrisonSite(-16000, -16000) == -1, "open sea has no garrison");
}

void SmartObjectReach()
{
    Check(SmartReach(Level::Stock) == 0 && SmartReach(Level::Quiet) == 0, "stock and quiet keep trigger boxes");
    Check(SmartReach(Level::LivedIn) > 1 && SmartReach(Level::Busy) > SmartReach(Level::LivedIn),
          "busier presets reach further than the deployed 1 m");
}

void VehicleBudgetFollowsCap()
{
    // Run 6: deployed 25000 and 30, held back with 16 vehicles built.
    Check(VehicleBudget(25000, 64, 2400) == 64 * 2400, "the vehicle cap fills with the costliest model");
    Check(VehicleBudget(30, 64, 2) == 128, "the count budget follows the vehicle cap");
    Check(VehicleBudget(25000, 50, 0) == 25000, "no loaded model keeps the deployed budget");
    Check(VehicleBudget(25000, 8, 1000) == 25000, "never below the deployed budget");
}

void SpawnsKeepApart()
{
    // Run 6 city: 45 pedestrians in a 95-125 m spawn circle, 32 road vehicles in a 405 m one.
    const float people = PedestrianSpacing(110, 45), road = RoadSpacing(405, 32);
    Check(people > 12 && people < 18, "pedestrians keep about half their even spacing apart");
    Check(road > 35 && road < 45, "road vehicles keep about half their even spacing apart");
    Check(PedestrianSpacing(110, 0) == 0 && RoadSpacing(0, 32) == 0, "no target or ring keeps no spacing");

    SpawnSpacing recent;
    Check(!recent.Crowded(0, 0, 0, people, walkSpeed), "the first spawn is never crowded");
    recent.Add(0, 0, 100);
    Check(recent.Crowded(people / 2, 0, 101, people, walkSpeed), "a spawn beside a new one is kept apart");
    Check(!recent.Crowded(people * 1.5f, 0, 101, people, walkSpeed), "a spawn past the spacing is placed");
    Check(!recent.Crowded(people / 2, 0, 100 + people / walkSpeed + 1, people, walkSpeed),
          "the spot frees once the first could have walked the spacing");
    Check(recent.Nearest(3, 4, 0) == 5 && recent.Nearest(3, 4, 200) < 0, "nearest reads only spawns since the time");
    for (int i = 0; i < SpawnSpacing::capacity + 5; ++i)
        recent.Add(1000.0f + i, 0, 200);
    Check(recent.count == SpawnSpacing::capacity && recent.Nearest(0, 0, 0) == 1005, "the oldest spawns drop out");
}

void PhasesThinOutWithDistance()
{
    Check(PhaseInterval(10, false) == 1 && PhaseInterval(24, false) == 1, "near pedestrians update every frame");
    Check(PhaseInterval(50, true) == 1 && PhaseInterval(50, false) == 2, "out of view thins out first");
    Check(PhaseInterval(150, true) == 3 && PhaseInterval(500, true) == 4 && PhaseInterval(500, false) == 4,
          "far pedestrians update every 4th frame at most");
    int due{};
    for (unsigned frame = 0; frame < 12; ++frame)
        due += PhaseDue(frame, 7, 3);
    Check(due == 4, "an interval of 3 runs one frame in 3");
    unsigned perFrame[4]{};
    for (unsigned stagger = 0; stagger < 40; ++stagger)
        for (unsigned frame = 0; frame < 4; ++frame)
            perFrame[frame] += PhaseDue(frame, stagger, 4);
    Check(perFrame[0] == 10 && perFrame[3] == 10, "staggered pedestrians spread evenly over frames");
}

void CorrelationFindsTrackingFields()
{
    Correlation tracks, flat, inverse;
    for (int i = 0; i < 20; ++i)
    {
        const double speed = (i % 5) * 0.4;
        tracks.Add(speed * 0.7 + 0.1, speed);
        flat.Add(3.0, speed);
        inverse.Add(-speed, speed);
    }
    Check(tracks.R() > 0.999, "a field scaled from the speed tracks it");
    Check(flat.R() == 0, "a constant field tracks nothing");
    Check(inverse.R() < -0.999, "a field falling with the speed tracks it inversely");
    Check(std::fabs(flat.MeanX() - 3.0) < 1e-9, "the mean reads the field");
}

void RoadEntriesAreWeightedWithoutStalling()
{
    RoadVariety variety;
    int models[3]{};
    RoadVariety::Candidate candidates[]{{&models[0], true}, {&models[1], true}, {&models[2], true}};
    const double now = 100;
    Check(variety.Pick(candidates, 3, now, 0) == &models[0], "first ready entry has weight");
    Check(variety.Pick(candidates, 3, now, 0.9) == &models[2], "last ready entry has weight");
    variety.Spawned(&models[0], now);
    Check(variety.Pick(candidates, 3, now + 1, 0) == &models[1], "cooling entries are excluded while others are ready");
    variety.Spawned(&models[1], now + 1);
    Check(variety.Pick(candidates, 3, now + 2, 0.5) == &models[2], "a third entry gets its turn");
    variety.Spawned(&models[2], now + 2);
    Check(variety.Pick(candidates, 3, now + 3, 0.99) != nullptr && variety.resets == 1,
          "all cooling entries reset without stalling the stock pass");
    Check(variety.Pick(candidates, 3, now + 3, 0.5) == &models[0], "older entries outside the recent pair have more weight");
    Check(variety.Pick(candidates, 3, now + 3, 0.9) == &models[1], "random draw can change the next pick");

    candidates[0].ready = candidates[1].ready = false;
    Check(variety.Pick(candidates, 3, now + 4, 0.5) == &models[2], "selection respects stock readiness");
    variety.Spawned(&models[2], now + 4);
    Check(variety.Pick(candidates, 3, now + 5, 0.5) == &models[2], "a lone ready model never stalls");
    candidates[2].ready = false;
    Check(variety.Pick(candidates, 3, now + 5, 0.5) == nullptr, "nothing selected when no stock entry is ready");
    candidates[0] = {&models[1], true};
    Check(variety.Pick(candidates, 1, now + 6, 0.5) == &models[1] && !variety.Contains(&models[0]),
          "changing the entry list drops old entries and keeps existing ones");
}

int main(){
    StockKeepsDeployedValues();
    BusyCityRespectsLimits();
    PlacesShapeDensity();
    NightsNeverEmpty();
    PresetsOrder();
    WiderRingsKeepDensity();
    PlacesFromSettlements();
    PrewarmBursts();
    HeatThinsTraffic();
    DayPeriods();
    DespawnFollowsSpeed();
    RingsSettle();
    AircraftReachFurther();
    WeatherThinsTraffic();
    HiddenSpawns();
    SightLines();
    PadHelicopters();
    SpawnLifetimes();
    DespawnClearsSpawnRing();
    GarrisonSquads();
    SmartObjectReach();
    VehicleBudgetFollowsCap();
    SpawnsKeepApart();
    CorrelationFindsTrackingFields();
    RoadEntriesAreWeightedWithoutStalling();
    PhasesThinOutWithDistance();
    return failures;
}
