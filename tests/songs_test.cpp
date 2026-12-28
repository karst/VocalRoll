#include "../plugin/Songs.hpp"
#include <cassert>
#include <iostream>
using namespace vr;
static bool equal(const Notes& a, const Notes& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (!a[i].samePlace(b[i]) || a[i].lyric != b[i].lyric) return false;
    return true;
}
int main(int argc, char** argv) {
    const Notes ns = {Note(0, 96, 60, false, "さ"), Note(96, 48, 62, false, "く"), Note(192, 24, 64, false, "a&<b"), Note(216, 24, 64, false, "-")};
    // saved in the project
    Patterns ps; ps[3] = ns; assignIds(ps, 3);
    Notes odd = {Note(0, 5, 1, false, "a, b;c|d:e%f あ")}; ps[4] = odd; assignIds(ps, 4);
    const Patterns back = parse(serialize(ps).c_str());
    assert(equal(back.at(3), ns) && equal(back.at(4), odd) && back.at(3) == ps[3] && back.at(3)[2].id != back.at(3)[3].id);
    assert(parse("1:0,96,60;96,96,62")[1].size() == 2 && parse("1:0,96,60;96,96,62")[1][1].lyric == "a"); // 0.5 projects
    // ids: distinct per pitch across patterns, and stable
    Patterns many; for (int p = 1; p <= 3; ++p) { for (int i = 0; i < 20; ++i) many[p].push_back(Note(i * 24, 24, 60)); assignIds(many, p); }
    std::set<int> ids; for (auto& p : many) for (Note& n : p.second) ids.insert(n.id);
    assert(ids.size() == 60 && *ids.begin() == 1); const Patterns same = many; assignIds(many, 2); assert(many[2] == same.at(2));
    for (int id = 1; id <= kMaxId; ++id) for (int m : {2 * id, 2 * id - 1}) assert(idFromVelocity(m) == id);
    // files
    saveFile("/tmp/t.ust", writeUst(ns, 128.5));
    Song s = readSong("/tmp/t.ust");
    assert(s.error.empty() && s.bpm == 128.5 && s.tracks.size() == 1 && s.tracks[0].notes.size() == 4);
    assert(s.tracks[0].notes[0].lyric == "さ" && s.tracks[0].notes[2].start == 192 && s.tracks[0].notes[3].lyric == "ー");
    saveFile("/tmp/t.vsqx", writeVsqx(ns, 128.5, "テスト"));
    s = readSong("/tmp/t.vsqx");
    assert(s.error.empty() && s.bpm == 128.5 && s.tracks.size() == 1 && s.tracks[0].name == "テスト" && equal(s.tracks[0].notes, ns));
    assert(phonemes("さ") == "s a" && phonemes("shi") == "S i" && phonemes("く") == "k M" && phonemes("きゃ") == "k' a" && phonemes("ん") == "N\\");
    assert(!readSong("/tmp/none.ust").error.empty() && !readSong("/tmp/t.txt").error.empty());
    for (int i = 1; i < argc; ++i) {
        s = readSong(argv[i]);
        std::cout << argv[i] << ": " << (s.error.empty() ? "ok" : s.error) << ", " << s.bpm << " bpm\n";
        for (const Track& t : s.tracks) { std::cout << "  " << t.name << ":"; for (const Note& n : t.notes) std::cout << " " << n.start << "+" << n.len << "@" << n.key << n.lyric; std::cout << "\n"; }
    }
    std::cout << "songs ok\n";
}
