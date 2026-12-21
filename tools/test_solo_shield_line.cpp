// Unit test for ai/playerbot/policy/heal/SoloShieldLinePolicy.h (priest shield solo diag).
#include "../ai/playerbot/policy/heal/SoloShieldLinePolicy.h"
#include <cstdio>
#include <string>

static int g_fail = 0, g_pass = 0;
#define CHECK(cond) do { if (cond) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

using namespace ai::SoloShieldLine;

int main()
{
    // gate
    CHECK(ShouldWrite(true, false, true));
    CHECK(!ShouldWrite(false, false, true));
    CHECK(!ShouldWrite(true, true, true));
    CHECK(!ShouldWrite(true, false, false));

    // since
    CHECK(SinceSeconds(0, 5000) == -1);
    CHECK(SinceSeconds(1000, 16999) == 15);
    CHECK(SinceSeconds(1000, 1000 + 600000) == 600);
    CHECK(SinceSeconds(1000, 1000 + 600001) == -1);
    CHECK(SinceSeconds(0xFFFFF000u, 0x00001000u) == 8); // wraps

    // format: first shield, an attacker
    Line l;
    l.bot = "Silverheart"; l.level = 23; l.hpPct = 41.6f; l.manaPct = 12.4f; l.mana = 98;
    l.attackers = 1; l.attacker = "Bladeseeker/player"; l.attackerLevel = 28; l.attackerYd = 2.04f;
    l.target = "Bladeseeker"; l.actions = "power word: shield>smite>lesser heal";
    std::string const a = Format(l);
    CHECK(a == "priest shield solo: bot=Silverheart lvl=23 hp=42 mana=12 (98) attackers=1 att=Bladeseeker/player "
               "att_lvl=28 att_d=2.0 target=Bladeseeker moving=0 shieldup=0 since=first "
               "actions=power word: shield>smite>lesser heal");

    // format: no attacker, a repeat
    Line m;
    m.bot = "B"; m.level = 10; m.since = 15; m.moving = true; m.shieldUp = true;
    std::string const b = Format(m);
    CHECK(b.find(" att=none target=none") != std::string::npos);
    CHECK(b.find("att_lvl") == std::string::npos);
    CHECK(b.find(" moving=1 shieldup=1 since=15s actions=-") != std::string::npos);

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
