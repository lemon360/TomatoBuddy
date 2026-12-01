#include "core.hpp"
#include <iostream>
int main()
{
    using namespace tomato;
    int count = 0;
    auto check = [&](bool ok, const char *name) {
        if (!ok)
            throw std::runtime_error(name);
        ++count;
        std::cout << "PASS " << name << "\n";
    };
    Timer t;
    t.start(100);
    t.tick(120);
    check(t.remaining == 1480, "deadline");
    t.pause(125);
    t.tick(500);
    check(t.remaining == 1475 && !t.running, "pause");
    t.start(1000);
    check(t.tick(2475) && t.completed == 1, "complete once");
    check(!t.tick(9999) && t.completed == 1, "no duplicate");
    Settings s;
    check(s.autoStart(Phase::Focus) && s.autoStart(Phase::Short), "continuous defaults");
    s.scene = "None";
    check(!s.forced(), "none beats strict");
    s.autoBreak = false;
    check(!s.autoStart(Phase::Focus), "none respects auto start");
    Timer loop;
    loop.select(Phase::Focus, 1);
    loop.start(0);
    for (int i = 1; i <= 8; ++i)
    {
        check(loop.tick(i), "cycle completes");
        auto p = loop.next(4);
        if (i == 7)
            check(p == Phase::Long, "fourth long break");
        loop.select(p, 1);
        loop.start(i);
    }
    check(loop.running && loop.phase == Phase::Focus && loop.completed == 4, "four continuous rounds");
    json data = {
        {"Settings",
         {{"Focus", 999}, {"ShortBreak", 0}, {"RestScene", "None"}, {"StrictRest", true}, {"AutoFocus", false}}},
        {"Sessions", json::array()}};
    normalize(data, s);
    check(s.focus == 180 && s.shortBreak == 1, "bounds");
    check(!s.forced() && s.autoFocus, "old migration");
    data["Settings"]["AutoFocus"] = false;
    normalize(data, s);
    check(!s.autoFocus, "preserve user opt out");
    Settings round;
    round.read(s.write());
    check(round.scene == "None" && !round.forced(), "roundtrip");
    check(csv("=SUM(A1)") == "\"'=SUM(A1)\"", "csv formula protection");
    check(csv("a\"b") == "\"a\"\"b\"", "csv quote escaping");
    check(guidance("Eyes", 10).title == guidance("Eyes", 34).title, "20 seconds far view");
    check(guidance("Move", 50).title == guidance("Move", 900).title, "no endless exercise");
    bool threw = false;
    try
    {
        json bad = {{"Sessions", 0}};
        normalize(bad, s);
    }
    catch (...)
    {
        threw = true;
    }
    check(threw, "invalid records fail safely");
    std::cout << count << " checks passed\n";
}
