// Hands notes to FL. Owned by the plugin, not its window, because FL closes and
// recreates the window in the middle of a send.
#pragma once
#include "FlBridge.hpp"
#include "Model.hpp"
#include <atomic>
#include <chrono>
#include <ctime>
#include <mutex>

namespace vr {

class Sender {
public:
    enum Result { None, Sent, WrongChannel, NoAnswer, NotPressed, Read, NothingRead };

    Sender() : worker(run, this) {
        std::lock_guard<std::mutex> l(all().mutex);
        all().list.push_back(this);
    }
    ~Sender() {
        {
            std::lock_guard<std::mutex> l(all().mutex);
            all().list.erase(std::find(all().list.begin(), all().list.end(), this));
        }
        ++all().version;
        stop = true;
        worker.join();
        veil.off();
    }

    // Every VocalRoll in the project lives in the same process, so they can
    // simply look at each other's notes.
    void share(const Patterns& p) {
        { std::lock_guard<std::mutex> l(all().mutex); shared = p; }
        ++all().version;
    }
    Notes ghosts(int pattern) const {
        std::lock_guard<std::mutex> l(all().mutex);
        Notes out;
        for (const Sender* s : all().list) {
            const auto it = s->shared.find(pattern);
            if (s != this && it != s->shared.end()) out.insert(out.end(), it->second.begin(), it->second.end());
        }
        return out;
    }
    // Scrubbing also plays the ghosts, each through its own channel. `tick` < 0
    // silences them. The value is the note's id + 1: two notes of the same pitch
    // in a row have different ids, so they are heard as two.
    void scrubGhosts(int pattern, int tick) {
        std::lock_guard<std::mutex> l(all().mutex);
        for (Sender* s : all().list) {
            if (s == this) continue;
            int want[128] = {};
            const auto it = s->shared.find(pattern);
            if (tick >= 0 && it != s->shared.end())
                for (const Note& n : it->second)
                    if (tick >= n.start && tick < n.start + n.len) want[n.key] = n.id + 1;
            for (int k = 0; k < 128; ++k) s->remote[k] = want[k];
        }
    }
    // Audio thread: calls on(key, id)/off(key) for whatever scrubGhosts changed.
    template <class On, class Off> void playRemote(On on, Off off) {
        for (int k = 0; k < 128; ++k) {
            const int want = remote[k];
            if (want == remoteNow[k]) continue;
            if (remoteNow[k]) off(k);
            if (want) on(k, want - 1);
            remoteNow[k] = want;
        }
    }
    static int ghostVersion() { return all().version; }

    // From the window. `notes` go to FL pattern `pattern`.
    // With `read`, the script on disk is readScript() and the notes come back.
    void begin(int pattern, const Notes& notes, bool read = false) {
        std::lock_guard<std::mutex> l(mutex);
        reading = read;
        fromFl.clear();
        pendingPattern = pattern;
        pending = notes;
        ready = 0;
        result = None;
        focus.save();
        veil.on();
        closing = true;
        startedAt = clock();
        busy = true;
    }
    // The helper sets Ready back to 0 once it has closed FL's piano roll.
    bool canBegin() const { return !closing && (ready == 0 || clock() - startedAt > 1300); }
    // From the host, possibly on the audio thread: never blocks.
    void helperSays(int value) { ready = value; }

    bool isBusy() const { return busy; }
    Result takeResult() { return Result(result.exchange(None)); }

    std::vector<FlNote> takeNotes() { std::lock_guard<std::mutex> l(mutex); return fromFl; }
    // A lyric from another VocalRoll, for notes that were copied from its pattern.
    std::string lyricElsewhere(int key, int id, int len) const {
        std::lock_guard<std::mutex> l(all().mutex);
        for (const Sender* s : all().list)
            if (s != this) for (const auto& p : s->shared) for (const Note& n : p.second)
                if (n.key == key && n.id == id && n.len == len) return n.lyric;
        return "a";
    }
    Patterns getSent() { std::lock_guard<std::mutex> l(mutex); return sent; }
    void setSent(const Patterns& p) { std::lock_guard<std::mutex> l(mutex); sent = p; }
    void log(const std::string& line) {
        std::lock_guard<std::mutex> l(logMutex);
        const std::time_t c = std::time(nullptr);
        char t[16];
        std::strftime(t, sizeof t, "%H:%M:%S ", std::localtime(&c));
        text += t + line + "\r\n";
        if (text.size() > 20000) text.erase(0, text.size() - 15000);
        writeLog(text);
    }

private:
    struct Shared { std::mutex mutex; std::vector<Sender*> list; std::atomic<int> version{0}; };
    static Shared& all() { static Shared s; return s; }
    std::atomic<int> remote[128] = {};
    int remoteNow[128] = {};
    Patterns shared; // guarded by all().mutex

    static long long clock() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    std::atomic<long long> startedAt{-100000};
    std::mutex mutex, logMutex;
    Patterns sent;
    Notes pending;
    int pendingPattern = 1;
    std::atomic<bool> reading{false};
    std::vector<FlNote> fromFl;
    std::string text;
    std::atomic<int> ready{0}, result{None};
    std::atomic<bool> busy{false}, closing{false}, stop{false};
    Veil veil;         // both are set up in begin() and then used by the worker
    FocusKeeper focus; // until `closing` is false again
    Worker worker; // last, so everything above exists before it starts

    static void run(void* p) { static_cast<Sender*>(p)->loop(); }
    void loop() {
        while (!stop) {
            if (busy) {
                const Result r = sendOnce();
                result = r;
                busy = false;
                for (int w = 0; w < 1500 && !stop && rollVisible(); w += 15) sleepMs(15);
                focus.giveBack();
                veil.off();
                closing = false;
            }
            sleepMs(15);
        }
    }
    Result sendOnce() {
        // The helper opens FL's piano roll and says when it is ready. If its
        // answer gets lost, seeing the window ourselves is good enough.
        int visibleFor = 0, waited = 0;
        for (; ready == 0 && visibleFor < 400; waited += 15) {
            if (stop) return None;
            if (waited > 3000) { log("send: helper did not answer"); return NoAnswer; }
            visibleFor = rollVisible() ? visibleFor + 15 : 0;
            sleepMs(15);
        }
        const int answer = ready;
        if (answer == 2) { log("send: piano roll is on another channel"); return WrongChannel; }
        bool ok = false;
        const std::string how = pressRunLastScript(ok) + veil.describe();
        if (reading) {
            std::string title;
            std::vector<FlNote> notes;
            bool got = false;
            for (int w = 0; ok && w < 1500 && !stop && !(got = takeTitle(title)); w += 15) sleepMs(15);
            const bool good = got && parseTitle(title, notes);
            log("read: pattern " + std::to_string(pendingPattern) + ", " + how + (good ? ", got " + std::to_string(notes.size()) + " notes"
                : got ? ", incomplete: " + title.substr(0, 60) : ", nothing came back. Windows:" + visibleWindows()));
            if (!good) return ok ? NothingRead : NotPressed;
            std::lock_guard<std::mutex> l(mutex);
            fromFl = notes;
            return Read;
        }
        sleepMs(80); // let FL run the script before its piano roll closes
        std::lock_guard<std::mutex> l(mutex);
        log("send: pattern " + std::to_string(pendingPattern) + ", " + std::to_string(pending.size()) + " notes, "
            + (answer ? "helper ready" : "no helper answer") + " after ~" + std::to_string(waited) + " ms, " + how);
        if (!ok) return NotPressed;
        sent[pendingPattern] = pending;
        return Sent;
    }
};

} // namespace vr
