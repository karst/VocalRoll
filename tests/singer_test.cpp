// Usage: singer_test <voicebank folder> <out.wav>   Sings a line and checks pitch and timing.
#include "../plugin/Singer.hpp"
#include <cassert>
#include <iostream>
using namespace vr;
static double hzAt(const std::vector<float>& a, double rate, double from, double to) {
    Sample s; s.rate = rate; s.data.assign(a.begin() + int(from * rate), a.begin() + int(to * rate));
    std::vector<float> f = trackPitch(s), v;
    for (float h : f) if (h > 0) v.push_back(h);
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}
int main(int argc, char** argv) {
    // text
    assert(fromSjis(toSjis("さくら")) == "さくら" && toHiragana("サクラ") == "さくら");
    assert(kanaOf("shi") == "し" && kanaOf("si") == "し" && latinOf("キャ") == "kya" && vowelOf("きゃ") == "a" && vowelOf("ん") == "n" && kanaOf("hello").empty());
    assert((splitLyrics("きゃらめる la la") == std::vector<std::string>{"きゃ", "ら", "め", "る", "la", "la"}));
    assert(keyFromName("C4") == 60 && keyFromName("A#3") == 58);
    if (argc < 3) return 0;
    std::shared_ptr<Voicebank> v = Voicebank::load(argv[1]);
    std::cout << v->name << ": " << v->sounds.size() << " sounds\n";
    const char* words[] = {"sa", "く", "ra", "sa", "ku", "ら"};
    const int keys[] = {69, 69, 71, 69, 69, 71};
    const double secs[] = {0.4, 0.4, 1.2, 0.4, 0.4, 1.2}, rate = 48000, maxLead = 0.25;
    std::vector<float> mix(size_t(rate * 5), 0.f);
    double t = 0.5;
    std::string before;
    for (int i = 0; i < 6; ++i) {
        SingNote n;
        n.oto = v->find(words[i], before, keys[i]);
        if (!n.oto) { std::cout << "missing " << words[i] << "\n"; return 1; }
        n.key = keys[i]; n.seconds = secs[i];
        if (i) { n.beforeSeconds = secs[i - 1]; n.beforeKey = keys[i - 1]; }
        const std::string vowel = vowelOf(words[i]);
        if (i < 5) { const Oto* next = v->find(words[i + 1], vowel, keys[i + 1]); n.afterKey = keys[i + 1]; joinTimes(*next, secs[i], n.afterLead, n.afterOverlap); }
        const Sample* s = v->sample(n.oto->file);
        assert(s);
        const Sung r = sing(*s, n, rate, maxLead);
        const long start = long(t * rate) - r.lead;
        for (size_t k = 0; k < r.audio.size(); ++k) mix[start + k] += r.audio[k];
        t += secs[i]; before = vowel;
    }
    t = 0.5;
    int bad = 0;
    for (int i = 0; i < 6; ++i) {
        const double hz = hzAt(mix, rate, t + 0.08, t + secs[i] - 0.1), want = 440 * std::pow(2., (keys[i] - 69) / 12.);
        const double cents = hz > 0 ? 1200 * std::log2(hz / want) : 9999;
        std::cout << words[i] << " " << hz << " Hz, " << cents << " cents off\n";
        if (std::abs(cents) > 25) ++bad;
        t += secs[i];
    }
    float peak = 0; for (float x : mix) peak = std::max(peak, std::abs(x));
    std::cout << "peak " << peak << "\n";
    std::string w = "RIFF....WAVEfmt "; const auto p32 = [&](unsigned x) { for (int k = 0; k < 4; ++k) w += char(x >> 8 * k); }; const auto p16 = [&](unsigned x) { w += char(x); w += char(x >> 8); };
    p32(16); p16(1); p16(1); p32(unsigned(rate)); p32(unsigned(rate) * 2); p16(2); p16(16); w += "data"; p32(unsigned(mix.size() * 2));
    for (float x : mix) p16(unsigned(int(std::max(-1.f, std::min(1.f, x)) * 32767)) & 0xFFFF);
    saveFile(argv[2], w);
    return bad ? 1 : 0;
}
