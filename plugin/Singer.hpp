// Sings one note from a voicebank recording. Pitch and length are changed by
// cutting the recording into single vocal-cord pulses and laying them down
// again at the wanted distance (TD-PSOLA), which keeps the voice's character.
#pragma once
#include "Voicebank.hpp"

namespace vr {

struct Sung { std::vector<float> audio; int lead; int length; }; // lead: samples before the note starts

struct SingNote {
    const Oto* oto = nullptr;
    int key = 60;
    double seconds = 0.5;       // length of the note
    double beforeSeconds = -1;  // length of the note that leads into this one, or -1 after a rest
    int beforeKey = 0;
    int afterKey = -1;          // the note that follows directly, or -1
    double afterLead = 0, afterOverlap = 0; // seconds, from joinTimes() of that note
    bool vibrato = true;
};

// How far a note's sound starts before the beat, and how long it blends with
// the previous one. Shortened after a short note, as UTAU does.
inline void joinTimes(const Oto& o, double beforeSeconds, double& lead, double& overlap) {
    lead = std::max(0., o.pre / 1000);
    overlap = std::min(o.overlap / 1000, lead);
    if (beforeSeconds < 0) return;
    const double room = beforeSeconds / 2, need = lead - overlap;
    if (need > room && need > 0) { lead *= room / need; overlap *= room / need; }
}

inline double glide(double x) { x = std::max(0., std::min(1., x)); return x * x * (3 - 2 * x); }

inline Sung sing(const Sample& s, const SingNote& n, double outRate, double maxLead) {
    const Oto& o = *n.oto;
    double lead, overlap;
    joinTimes(o, n.beforeSeconds, lead, overlap);
    lead = std::min(lead, maxLead);
    const bool joined = n.afterKey >= 0;
    const double end = joined ? n.seconds - n.afterLead + std::max(0.005, n.afterOverlap) : n.seconds; // from the beat
    const double fadeOut = joined ? std::max(0.005, n.afterOverlap) : std::min(0.05, n.seconds / 3);
    const double fadeIn = n.beforeSeconds >= 0 ? std::max(0.005, overlap) : 0.008;

    const double fileEnd = s.data.size() / s.rate;
    const double a = std::max(0., std::min(o.offset / 1000, fileEnd - 0.02));
    double b = o.cutoff < 0 ? a - o.cutoff / 1000 : fileEnd - o.cutoff / 1000;
    b = std::max(a + 0.02, std::min(b, fileEnd));
    const double fixedEnd = std::max(a, std::min(a + o.fixed / 1000, b - 0.03));
    const double vowel = b - fixedEnd;
    const double from = a + (std::max(0., o.pre / 1000) - lead); // a shortened lead skips the start
    // recording time for a moment t seconds after the beat: straight through
    // once, then back and forth over the vowel
    const double turn = b - std::min(0.05, vowel * 0.2), back = std::min(fixedEnd + vowel * 0.15, turn - 0.01), loop = turn - back;
    const bool fits = from + lead + end <= b; // short enough to need no looping
    const auto source = [&](double t) {
        const double p = from + t + lead;
        if (fits || p <= turn) return p;
        const double x = std::fmod(p - turn, 2 * loop);
        return x < loop ? turn - x : back + (x - loop);
    };
    const auto pitch = [&](double t) { // in semitones
        double k = n.key;
        if (n.beforeSeconds >= 0) k += (n.beforeKey - n.key) * (1 - glide((t + 0.06) / 0.1));
        if (joined) k += (n.afterKey - n.key) * glide((t - n.seconds + 0.06) / 0.1);
        if (n.vibrato && n.seconds > 0.5) {
            const double depth = 0.3 * glide((t - 0.3) / 0.4) * glide((n.seconds - t) / 0.1);
            k += depth * std::sin(2 * M_PI * 5.6 * (t - 0.3));
        }
        return k;
    };

    Sung out;
    out.lead = int(lead * outRate);
    out.length = int(n.seconds * outRate);
    const int total = std::max(1, int((lead + std::max(0.02, end)) * outRate));
    out.audio.assign(total, 0.f);
    if (s.marks.empty()) return out;

    const int len = int(s.data.size());
    const auto at = [&](double p) { // between samples, cubic
        const int i = int(std::floor(p));
        if (i < 1 || i + 2 >= len) return i >= 0 && i < len ? double(s.data[i]) : 0.;
        const double f = p - i, w = s.data[i - 1], x = s.data[i], y = s.data[i + 1], z = s.data[i + 2];
        return x + 0.5 * f * (y - w + f * (2 * w - 5 * x + 4 * y - z + f * (3 * (x - y) + z - w)));
    };
    const double step = s.rate / outRate;
    for (double t = -lead; t < end + 0.02;) {
        const float p = float(source(t) * s.rate);
        auto m = std::lower_bound(s.marks.begin(), s.marks.end(), p, [](const Sample::Mark& k, float v) { return k.pos < v; });
        if (m == s.marks.end() || (m != s.marks.begin() && p - (m - 1)->pos < m->pos - p)) --m;
        const double hz = 440 * std::pow(2., (pitch(t) - 69) / 12);
        const double period = m->voiced ? 1 / hz : m->period / s.rate;
        const double half = m->period / s.rate * outRate; // window: one recorded period to each side
        const double level = m->voiced ? std::sqrt(std::min(1., period * s.rate / m->period)) : 1;
        const double centre = (t + lead) * outRate;
        for (int i = std::max(0, int(std::ceil(centre - half))); i < std::min(double(total), centre + half); ++i) {
            const double d = i - centre;
            out.audio[i] += float(level * 0.5 * (1 + std::cos(M_PI * d / half)) * at(m->pos + d * step));
        }
        t += std::max(0.0008, period);
    }
    const int in = std::max(1, int(fadeIn * outRate)), off = std::max(1, int(fadeOut * outRate));
    for (int i = 0; i < total; ++i) {
        double g = s.gain;
        if (i < in) g *= std::sin(M_PI / 2 * i / in);
        if (total - i < off) g *= std::sin(M_PI / 2 * (total - i) / off);
        out.audio[i] = float(std::max(-1., std::min(1., out.audio[i] * g)));
    }
    return out;
}

} // namespace vr
