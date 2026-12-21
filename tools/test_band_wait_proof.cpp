// Standalone regression test for the C3 starvation proof (runtime/BandWaitProof.h): the band order (near, then run,
// then far), the multiple of the cap in tenths, the worst served wait per band, the bots still due at pass end
// (avg, max and their worst wait), the line's keys and "-" for an empty band, and Reset.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_band_wait_proof.cpp -o /tmp/test_band_wait_proof
//   /tmp/test_band_wait_proof
//   (or cl /std:c++17 /EHsc /W4 tools\test_band_wait_proof.cpp)

#include "../runtime/BandWaitProof.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace TortoiseBots::BandWait;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static bool Has(std::string const& line, char const* part)
{
    return line.find(part) != std::string::npos;
}

static void TestBandOrder()
{
    CHECK(BandOf(true, true) == Near);
    CHECK(BandOf(true, false) == Near);
    CHECK(BandOf(false, true) == Run);
    CHECK(BandOf(false, false) == Far);
}

static void TestTenths()
{
    CHECK(TenthsOfCap(0, 3000) == 0);
    CHECK(TenthsOfCap(3000, 3000) == 10);
    CHECK(TenthsOfCap(9300, 3000) == 31);
    CHECK(TenthsOfCap(29999, 10000) == 29); // rounds down: 2.9999x shows 2.9
    CHECK(TenthsOfCap(5, 0) == 50);          // a zero cap counts as 1 ms
    CHECK(TenthsOfCap(0xFFFFFFFFu, 1) == 0xFFFFFFFFu); // capped, no wrap
}

static void TestWorstPerBand()
{
    Proof p;
    p.Served(Far, 6000, 3000);   // 2.0x
    p.Served(Far, 25000, 10000); // 2.5x: worse as a multiple though a passive cap
    p.Served(Far, 7000, 3000);   // 2.3x
    p.Served(Near, 100, 400);    // 0.2x
    CHECK(p.Turns(Far) == 3);
    CHECK(p.Turns(Near) == 1);
    CHECK(p.Turns(Run) == 0);
    CHECK(p.ServedWorst(Far).tenths == 25);
    CHECK(p.ServedWorst(Far).lateMs == 25000);
    CHECK(p.ServedWorst(Far).capMs == 10000);
    CHECK(!p.ServedWorst(Run).any);
    // Same multiple: the longer wait is kept.
    Proof q;
    q.Served(Run, 3000, 3000);
    q.Served(Run, 10000, 10000);
    CHECK(q.ServedWorst(Run).tenths == 10 && q.ServedWorst(Run).lateMs == 10000);
}

static void TestLeftAtPassEnd()
{
    Proof p;
    p.Left(Far, 4000, 3000);
    p.Left(Far, 1000, 3000);
    p.Left(Run, 500, 3000);
    p.EndPass();
    p.Left(Far, 12000, 3000); // 4.0x
    p.EndPass();
    p.EndPass(); // nothing left
    CHECK(p.Passes() == 3);
    CHECK(p.LeftSum(Far) == 3 && p.LeftMax(Far) == 2);
    CHECK(p.LeftSum(Run) == 1 && p.LeftMax(Run) == 1);
    CHECK(p.LeftSum(Near) == 0 && p.LeftMax(Near) == 0);
    CHECK(p.LeftWorst(Far).tenths == 40);
    std::string const line = p.Line();
    CHECK(Has(line, " farLeftAvg=1 farLeftMax=2 farLeftMaxX=4.0"));
    CHECK(Has(line, " runLeftAvg=0 runLeftMax=1 runLeftMaxX=0.1"));
    CHECK(Has(line, " nearLeftAvg=0 nearLeftMax=0 nearLeftMaxX=-"));
}

static void TestLine()
{
    Proof p;
    std::string const empty = p.Line();
    CHECK(empty.rfind("bandWait nearTurns=0 nearMaxX=- nearMaxMs=0 nearMaxCapMs=0 nearLeftAvg=0", 0) == 0);
    CHECK(Has(empty, " runTurns=0 runMaxX=-"));
    CHECK(Has(empty, " farTurns=0 farMaxX=-"));
    p.Served(Far, 9300, 3000);
    p.Served(Run, 400, 400);
    std::string const line = p.Line();
    CHECK(Has(line, " farTurns=1 farMaxX=3.1 farMaxMs=9300 farMaxCapMs=3000 "));
    CHECK(Has(line, " runTurns=1 runMaxX=1.0 runMaxMs=400 runMaxCapMs=400 "));
    // The order is near, run, far.
    CHECK(line.find("nearTurns") < line.find("runTurns") && line.find("runTurns") < line.find("farTurns"));
}

static void TestReset()
{
    Proof p;
    p.Served(Far, 9000, 3000);
    p.Left(Near, 1, 400);
    p.EndPass();
    p.Reset();
    CHECK(p.Passes() == 0);
    CHECK(p.Turns(Far) == 0 && !p.ServedWorst(Far).any);
    CHECK(p.LeftSum(Near) == 0 && !p.LeftWorst(Near).any);
    // A count left in a pass not yet ended is dropped too.
    p.Left(Far, 1, 3000);
    p.Reset();
    p.EndPass();
    CHECK(p.LeftMax(Far) == 0);
}

int main()
{
    TestBandOrder();
    TestTenths();
    TestWorstPerBand();
    TestLeftAtPassEnd();
    TestLine();
    TestReset();
    std::printf("band wait proof: %d checks passed\n", checks);
    return 0;
}
