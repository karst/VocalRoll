// Usage: voice_test <voicebank folder>   Checks that notes are heard on the beat.
#include "../plugin/Voice.hpp"
#include <cassert>
#include <iostream>
using namespace vr;
int main(int, char** argv) {
    Voice v;
    const int rate = 48000;
    v.setHost(120, rate);
    Patterns p;
    p[1] = {Note(0, 96, 69, false, "sa"), Note(96, 96, 69, false, "ra"), Note(192, 96, 71, false, "-"), Note(384, 96, 60, false, "xyz")};
    assignIds(p, 1);
    p[2] = {Note(0, 96, 69, false, "ku")}; assignIds(p, 2);
    v.setNotes(p); v.setFolder(argv[1]);
    for (int i = 0; i < 400; ++i) { sleepMs(10); const Voice::Info f = v.getInfo(); if (f.sounds && !f.waiting && !f.loading && !f.missing.empty()) break; }
    sleepMs(100);
    const Voice::Info f = v.getInfo();
    std::cout << f.name << ", " << f.sounds << " sounds, missing " << *f.missing.begin() << "\n";
    assert(f.sounds == 6 && f.missing.size() == 1 && f.missing.count("xyz"));
    // play pattern 1 as FL would, in blocks of 512
    std::vector<float> out(rate * 3, 0.f);
    const int beat = rate / 2, start = 10000, L = int(kLatency * rate);
    struct Ev { int t; bool on; int key, id; };
    std::vector<Ev> evs;
    for (const Note& n : p[1]) { evs.push_back({start + n.start * beat / 96, true, n.key, n.id}); evs.push_back({start + (n.start + n.len) * beat / 96, false, n.key, n.id}); }
    int heard = 0;
    for (int b = 0; b + 512 <= int(out.size()); b += 512) {
        for (const Ev& e : evs) if (!e.on && e.t >= b && e.t < b + 512) v.noteOff(e.key, e.t - b, false);
        for (const Ev& e : evs) if (e.on && e.t >= b && e.t < b + 512) heard += v.noteOn(e.key, e.id, e.t - b, false);
        v.mix(&out[b], 512);
    }
    assert(heard == 3 && !v.noteOn(60, p[1][3].id, 0, false) && !v.noteOn(69, 40, 0, false));
    const auto level = [&](double from, double to) { double e = 0; for (int i = int(from); i < int(to); ++i) e += out[i] * out[i]; return std::sqrt(e / (to - from)); };
    std::cout << "levels: early " << level(0, start + L - 0.2 * rate) << ", s " << level(start + L - 0.1 * rate, start + L - 0.02 * rate) << ", vowels "
              << level(start + L + 0.05 * rate, start + L + 0.4 * rate) << " " << level(start + L + 1.05 * rate, start + L + 1.4 * rate) << ", after " << level(start + L + 1.7 * rate, start + L + 2 * rate) << "\n";
    assert(level(0, start + L - 0.2 * rate) == 0);                          // nothing too early
    assert(level(start + L - 0.1 * rate, start + L - 0.02 * rate) > 0.003); // the s leads into the beat
    assert(level(start + L + 0.05 * rate, start + L + 0.4 * rate) > 0.05 && level(start + L + 1.05 * rate, start + L + 1.4 * rate) > 0.05);
    assert(level(start + L + 1.7 * rate, start + L + 2 * rate) == 0);
    // stopping early fades out; a preview is heard at once
    std::vector<float> o2(rate, 0.f);
    v.noteOn(69, p[2][0].id, 0, true); v.mix(o2.data(), 4800); v.noteOff(69, 0, true); v.mix(o2.data() + 4800, rate - 4800);
    double a = 0, z = 0; for (int i = 0; i < 9600; ++i) a += std::abs(o2[i]); for (int i = rate / 2; i < rate; ++i) z += std::abs(o2[i]);
    assert(a > 10 && z == 0);
    std::cout << "voice ok\n";
}
