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
    std::cout << makeScript(p[1], {{0,96,60},{96,48,62},{10,10,50}}, argc > 1 && argv[1][0]);
}
