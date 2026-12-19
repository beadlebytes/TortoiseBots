// Director phase 0 (runtime/PopulationCensus.h): bands, sorting and the lines. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_population_census.cpp
#include "runtime/PopulationCensus.h"

#include <cstdio>

static int g_fail = 0;
#define CHECKC(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main()
{
    namespace C = TortoiseBots::Census;
    CHECKC(C::BandOf(1) == 0 && C::BandOf(5) == 0 && C::BandOf(6) == 1 && C::BandOf(59) == 11 && C::BandOf(60) == 12);
    CHECKC(C::BandOf(0) == 0);
    CHECKC(C::BandName(0) == "1-5" && C::BandName(1) == "6-10" && C::BandName(11) == "56-59" && C::BandName(12) == "60");

    auto names = [](uint32_t zone) -> std::string
    {
        return zone == 12 ? "Elwynn Forest" : zone == 33 ? "Stranglethorn Vale" : zone == 14 ? "Durotar" : "-";
    };
    C::Snapshot empty;
    std::vector<std::string> e = empty.Lines(names);
    CHECKC(e.size() == 1 && e[0] == "census bots=0 a=0 h=0 zones=0 players=- top10=-");

    C::Snapshot s;
    s.AddBot(12, false, 3);
    s.AddBot(12, false, 4);
    s.AddBot(33, false, 38);
    s.AddBot(33, true, 40);
    s.AddBot(33, true, 60);
    s.AddBot(14, true, 7);
    s.AddPlayer("Jeff", 33);
    std::vector<std::string> lines = s.Lines(names);
    for (auto const& l : lines)
        std::printf("%s\n", l.c_str());
    CHECKC(lines.size() == 4);
    CHECKC(lines[0] == "census bots=6 a=3 h=3 zones=3 players=Jeff@Stranglethorn_Vale(33) "
                       "top10=Stranglethorn_Vale(33):3,Elwynn_Forest(12):2,Durotar(14):1");
    CHECKC(lines[1] == "census zone=33 name=Stranglethorn_Vale bots=3 a=1 h=2 bands=36-40:1/1,60:0/1");
    CHECKC(lines[2] == "census zone=12 name=Elwynn_Forest bots=2 a=2 h=0 bands=1-5:2/0");
    CHECKC(lines[3] == "census zone=14 name=Durotar bots=1 a=0 h=1 bands=6-10:0/1");
    // Only ten zones in top10.
    C::Snapshot big;
    for (uint32_t z = 1; z <= 12; ++z)
        big.AddBot(1000 + z, false, 10);
    std::string const head = big.Lines(names)[0];
    CHECKC(head.find("(1010):1") != std::string::npos && head.find("(1011)") == std::string::npos);
    std::printf(g_fail ? "test_population_census: FAILED %d\n" : "test_population_census: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
