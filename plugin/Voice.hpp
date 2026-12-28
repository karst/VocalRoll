// Keeps a sung recording ready for every note, and plays it when FL plays that
// note. Singing happens on a background thread; the audio thread only mixes.
#pragma once
#include "FlBridge.hpp"
#include "Model.hpp"
#include "Singer.hpp"
#include <atomic>
#include <chrono>
#include <mutex>
#include <set>

namespace vr {

// A syllable starts before the beat (its consonant), so the plugin runs this far
// behind and tells FL, which shifts everything back into place.
constexpr double kLatency = 0.25;

class Voice {
public:
    struct Info { std::string folder, name, error; int sounds = 0, waiting = 0; bool loading = false, vibrato = true; std::set<std::string> missing; };

    Voice() : worker(run, this) {}
    ~Voice() { stop = true; worker.join(); }

    // ---- window and project loading
    void setNotes(const Patterns& p) { std::lock_guard<std::mutex> l(mutex); wantNotes = p; ++version; }
    void setFolder(const std::string& f) {
        std::lock_guard<std::mutex> l(mutex);
        if (f == wantFolder) return;
        wantFolder = f; info.folder = f; info.loading = !f.empty(); ++version;
        if (f.empty()) { info.name.clear(); info.error.clear(); info.sounds = 0; info.missing.clear(); }
    }
    void setVibrato(bool on) { std::lock_guard<std::mutex> l(mutex); info.vibrato = on; ++version; }
    double tempo() const { return bpm; }
    Info getInfo() { std::lock_guard<std::mutex> l(mutex); return info; }

    // ---- audio thread
    void setHost(double newBpm, double newRate) {
        if (newBpm >= 10 && newBpm <= 999 && std::abs(newBpm - bpm) > 0.005) bpm = newBpm;
        rate = newRate;
    }
    // Plays the note with this pitch and id. False if there is nothing sung for it.
    // `live`: now, for previews; otherwise after the latency.
    bool noteOn(int key, int id, int offset, bool live) {
        { // never wait here: if the singer is busy handing over, keep the old set
            std::unique_lock<std::mutex> l(setMutex, std::try_to_lock);
            if (l.owns_lock()) current = published;
        }
        if (!current) return false;
        const Item* best = nullptr;
        int bestScore = -1;
        for (const Item& i : current->items) {
            if (i.key != key || i.id != id || !i.sung) continue;
            const int score = i.pattern == lastPattern ? (i.start > lastStart ? 2 : 1) : 0;
            if (score > bestScore) { best = &i; bestScore = score; }
        }
        if (!best) return false;
        if (!live) { lastPattern = best->pattern; lastStart = best->start; }
        Playing* slot = &playing[0];
        for (Playing& p : playing) { if (!p.sung) { slot = &p; break; } if (p.pos > slot->pos) slot = &p; }
        slot->set = current;
        slot->sung = best->sung.get();
        slot->key = key; slot->live = live; slot->held = true; slot->fadeAt = -1;
        slot->pos = -(offset + (live ? 0 : int(kLatency * rate) - best->sung->lead));
        return true;
    }
    void noteOff(int key, int offset, bool live) {
        const int soon = int(0.02 * rate);
        for (Playing& p : playing) {
            if (!p.sung || p.key != key || p.live != live || !p.held) continue;
            p.held = false;
            long at = p.pos + offset + (live ? 0 : int(kLatency * rate));
            if (live) at = std::max(at, long(p.sung->lead + 0.12 * rate)); // a quick click still gives a whole syllable
            if (at < p.sung->lead + p.sung->length - soon) p.fadeAt = at;   // cut short; otherwise it ends by itself
        }
    }
    void clear() { for (Playing& p : playing) p = Playing(); } // while no audio runs
    void allOff() { for (Playing& p : playing) if (p.sung && p.fadeAt < 0) { p.fadeAt = std::max(0l, p.pos); p.held = false; } }
    void mix(float* out, int frames) {
        const int fade = std::max(1, int(0.03 * rate));
        for (Playing& p : playing) {
            if (!p.sung) continue;
            const long size = long(p.sung->audio.size());
            for (int i = 0; i < frames; ++i, ++p.pos) {
                if (p.pos < 0) continue;
                float g = 1;
                if (p.fadeAt >= 0 && p.pos >= p.fadeAt) g = 1 - float(p.pos - p.fadeAt) / fade;
                if (p.pos >= size || g <= 0) { p.sung = nullptr; p.set.reset(); break; }
                out[i] += p.sung->audio[p.pos] * g;
            }
        }
    }

private:
    struct Item { int pattern, start, key, id; std::shared_ptr<const Sung> sung; };
    struct Set { std::vector<Item> items; };
    struct Playing { std::shared_ptr<const Set> set; const Sung* sung = nullptr; int key = 0; bool live = false, held = false; long pos = 0, fadeAt = -1; };

    std::mutex mutex; // wantNotes, wantFolder, info
    Patterns wantNotes;
    std::string wantFolder;
    Info info;
    std::atomic<int> version{0};
    std::atomic<double> bpm{120}, rate{44100};
    std::atomic<bool> stop{false};

    std::mutex setMutex; // published
    std::shared_ptr<const Set> published;
    std::vector<std::shared_ptr<const Set>> old; // singer only: freed here once the audio thread lets go

    std::shared_ptr<const Set> current; // audio thread from here on
    Playing playing[24];
    int lastPattern = 0, lastStart = -1;

    std::string bankFrom;            // what the user chose: a folder or a ZIP
    std::shared_ptr<Voicebank> bank; // singer only
    std::map<std::string, std::shared_ptr<const Sung>> cache;
    Worker worker; // last: starts when everything above exists

    void publish(const std::shared_ptr<Set>& s) {
        std::shared_ptr<const Set> before;
        { std::lock_guard<std::mutex> l(setMutex); before = published; published = s; }
        if (before) old.push_back(before);
        old.erase(std::remove_if(old.begin(), old.end(), [](const std::shared_ptr<const Set>& o) { return o.use_count() == 1; }), old.end());
    }

    static void run(void* p) { static_cast<Voice*>(p)->loop(); }
    void loop() {
        int seen = -1;
        double seenBpm = 0, seenRate = 0;
        while (!stop) {
            if (version != seen || bpm != seenBpm || rate != seenRate) {
                if (bpm != seenBpm && seenBpm > 0) sleepMs(200); // tempo automation: wait until it settles a little
                seen = version; seenBpm = bpm; seenRate = rate;
                singAll(seen, seenBpm, seenRate);
            }
            sleepMs(20);
        }
    }
    void singAll(int seen, double tempo, double outRate) {
        Patterns ps;
        std::string folder;
        bool vibrato;
        { std::lock_guard<std::mutex> l(mutex); ps = wantNotes; folder = wantFolder; vibrato = info.vibrato; }
        if (bankFrom != folder) {
            bankFrom = folder;
            cache.clear();
            bank.reset();
            if (!folder.empty()) bank = Voicebank::load(folder);
            if (bank) {
                std::lock_guard<std::mutex> l(mutex);
                info.loading = false;
                info.name = bank->name;
                info.sounds = int(bank->sounds.size());
                info.error = bank->sounds.empty() ? "No UTAU voice found there (no oto.ini)." : "";
            }
        }
        const std::shared_ptr<Set> set(new Set);
        if (!bank || bank->sounds.empty()) { publish(set); return; }

        struct Job { Item item; SingNote note; std::string id; };
        std::vector<Job> jobs;
        std::set<std::string> missing;
        const double tick = 60 / tempo / kPPQ;
        for (auto& p : ps) {
            Notes& ns = p.second;
            tidy(ns);
            std::vector<std::string> lyric(ns.size()), before(ns.size());
            std::vector<int> prev(ns.size(), -1), next(ns.size(), -1);
            std::vector<const Oto*> oto(ns.size());
            for (int i = 0; i < int(ns.size()); ++i) {
                for (int k = i - 1; k >= 0; --k) if (ns[k].start < ns[i].start) { if (ns[k].start + ns[k].len >= ns[i].start - 2) prev[i] = k; break; }
                for (int k = i + 1; k < int(ns.size()); ++k) if (ns[k].start > ns[i].start) { if (ns[k].start <= ns[i].start + ns[i].len + 2) next[i] = k; break; }
                before[i] = prev[i] < 0 ? "" : vowelOf(lyric[prev[i]]);
                lyric[i] = !isHold(ns[i].lyric) ? ns[i].lyric : before[i].empty() ? "a" : before[i];
                oto[i] = bank->find(lyric[i], before[i], ns[i].key);
                if (!oto[i]) missing.insert(ns[i].lyric);
            }
            for (int i = 0; i < int(ns.size()); ++i) {
                if (!oto[i]) continue;
                const auto seconds = [&](int k) { return (next[k] >= 0 ? ns[next[k]].start - ns[k].start : ns[k].len) * tick; };
                Job j;
                j.item.pattern = p.first; j.item.start = ns[i].start; j.item.key = ns[i].key; j.item.id = ns[i].id;
                j.note.oto = oto[i]; j.note.key = ns[i].key; j.note.seconds = seconds(i); j.note.vibrato = vibrato;
                if (prev[i] >= 0) { j.note.beforeSeconds = (ns[i].start - ns[prev[i]].start) * tick; j.note.beforeKey = ns[prev[i]].key; }
                if (next[i] >= 0 && oto[next[i]]) {
                    j.note.afterKey = ns[next[i]].key;
                    joinTimes(*oto[next[i]], j.note.seconds, j.note.afterLead, j.note.afterOverlap);
                    j.note.afterLead = std::min(j.note.afterLead, kLatency);
                }
                char b[160]; // everything that changes how it sounds
                std::snprintf(b, sizeof b, "|%g|%d|%.4f|%.4f|%d|%d|%.4f|%.4f|%d|%g", oto[i]->offset, j.note.key, j.note.seconds, j.note.beforeSeconds,
                              j.note.beforeKey, j.note.afterKey, j.note.afterLead, j.note.afterOverlap, int(vibrato), outRate);
                j.id = oto[i]->file + b;
                jobs.push_back(j);
            }
        }
        std::map<std::string, std::shared_ptr<const Sung>> keep;
        int waiting = 0;
        for (const Job& j : jobs) if (!cache.count(j.id)) ++waiting;
        const auto report = [&]() { std::lock_guard<std::mutex> l(mutex); info.waiting = waiting; info.missing = missing; };
        report();
        for (Job& j : jobs) { // what is already sung can be heard at once
            const auto it = cache.find(j.id);
            if (it != cache.end()) { j.item.sung = it->second; keep[j.id] = it->second; }
        }
        const auto show = [&]() { const std::shared_ptr<Set> s(new Set); for (const Job& j : jobs) s->items.push_back(j.item); publish(s); };
        show();
        auto shown = std::chrono::steady_clock::now();
        for (Job& j : jobs) {
            if (stop) return;
            if (version != seen) break; // edited meanwhile: start over, keeping what is done
            if (j.item.sung) continue;
            std::shared_ptr<const Sung>& c = keep[j.id];
            if (!c) {
                const Sample* const s = bank->sample(j.note.oto->file);
                c.reset(new Sung(s ? sing(*s, j.note, outRate, kLatency) : Sung{{0.f}, 0, 1}));
                cache[j.id] = c;
            }
            j.item.sung = c;
            waiting = std::max(0, waiting - 1);
            if (std::chrono::steady_clock::now() - shown > std::chrono::milliseconds(300)) { show(); report(); shown = std::chrono::steady_clock::now(); }
        }
        show();
        if (version == seen) { cache = keep; waiting = 0; } // forget notes that no longer exist
        report();
    }
};

} // namespace vr
