#include "../plugin/Model.hpp"
#include <cassert>
#include <iostream>
int main(int argc, char** argv) {
    using namespace vr;
    Patterns p; p[1] = {{0,96,60},{96,48,62}}; p[7] = {{384,24,72}}; p[3] = {};
    const std::string s = serialize(p);
    Patterns q = parse(s.c_str());
    assert(q.size() == 2 && q[1] == p[1] && q[7] == p[7]);
    assert(parse("").empty() && parse("junk").empty() && parse("0:1,2,3").empty() && parse("5:0,-4,60").empty());
    {
        Notes n = {{0,24,60},{24,24,62},{96,24,64}};
        shift(n, -10, 100); assert(n[0].start == 0 && n[2].key == 127 && n[0].key == 123);
        n = {{0,24,60},{24,24,62},{96,24,64}}; n[1].sel = true; shift(n, 24, -2); assert(n[0].start == 0 && n[1].start == 48 && n[1].key == 60);
        n = {{0,24,60},{24,24,62},{96,24,64}}; legato(n); assert(n[0].len == 24 && n[1].len == 72 && n[2].len == 24);
        n = {{0,24,60},{24,24,62}}; duplicate(n, 24); assert(n.size() == 4 && n[2].start == 48 && n[3].start == 72 && n[2].sel && !n[0].sel);
        n = {{0,96,60}}; assert(slice(n, 0, 24) && n.size() == 2 && n[1].start == 24 && n[1].len == 72 && !slice(n, 0, 24));
        n = {{5,20,60}}; quantize(n, 24, true); assert(n[0].start == 0 && n[0].len == 24);
        n = {{0,96,60},{0,96,60}}; tidy(n); assert(n.size() == 1);
    }
    {   // reading back from FL
        std::vector<FlNote> f;
        assert(parseTitle("VRDATA 960 2 0,960,60,10 960,480,62,102 END", f) && f.size() == 2 && f[1].start == 1 && f[1].len == 0.5 && f[0].velocity == 10);
        assert(!parseTitle("VRDATA 960 2 0,960,60,10", f) && !parseTitle("VRDATA 96 2 0,9,60,10 END", f) && !parseTitle("Piano roll", f) && parseTitle("VRDATA 96 0 END", f));
        const unsigned char m[] = {'M','T','h','d',0,0,0,6,0,0,0,1,0,96,'M','T','r','k',0,0,0,24, 0,0xFF,3,1,'x', 0,0x90,60,10, 0x60,60,0, 0,62,20, 0x30,0x80,62,0, 0,0xFF,0x2F,0};
        assert(parseMidi(std::vector<unsigned char>(m, m + sizeof m), f) && f.size() == 2 && f[0].len == 1 && f[0].velocity == 10 && f[1].start == 1 && f[1].len == 0.5);
        assert(!parseMidi({1, 2, 3}, f));
        for (size_t cut = 14; cut < sizeof m; ++cut) parseMidi(std::vector<unsigned char>(m, m + cut), f); // cut off: must not crash
        const auto other = [](int, int, int) { return std::string("new"); };
        const Notes mine = {Note(0, 96, 60, false, "sa", 5), Note(96, 96, 62, false, "ku", 7), Note(192, 96, 64, false, "ra", 9)};
        // the first moved, the second stayed but got shorter, the third was deleted, one is new
        const std::vector<FlNote> fl = {{3, 1, 60, 10}, {1, 0.5, 62, 14}, {4, 1, 67, 100}};
        const Notes n = merge(mine, fl, other);
        assert(n.size() == 3 && n[0].lyric == "ku" && n[0].len == 48 && n[1].lyric == "sa" && n[1].start == 288 && n[1].id == 5 && n[2].lyric == "new");
    }
    if (argc > 2) { std::cout << readScript(); return 0; }
    std::cout << makeScript(p[1], {{0,96,60},{96,48,62},{10,10,50}}, argc > 1 && argv[1][0]);
}
