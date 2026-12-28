#include "DistrhoUI.hpp"
#include "Core.hpp"
#include "Songs.hpp"
#include "Update.hpp"
#include <chrono>
#include <cmath>
#include <ctime>

START_NAMESPACE_DISTRHO

vr::Core& coreOf(void* plugin); // Plugin.cpp

static double now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static const struct { const char* name; int ticks; } kSnaps[] = {
    {"None", 1}, {"1/6 step", 4}, {"1/4 step", 6}, {"1/3 step", 8}, {"1/2 step", 12},
    {"Step", 24}, {"1/2 beat", 48}, {"Beat", 96}, {"Bar", 384}};
static const int kSnapCount = 9;

class VocalRollUI : public UI, private vr::TypingListener {
    static constexpr float kTop = 78, kBar = 14, kRuler = 22, kKeys = 64, kFoot = 26;
    struct Button { float x, w; };
    Button bSend{12, 90}, bAuto{108, 80}, bFl{194, 124}, bSnap{640, 112}, bGhosts{758, 92};
    Button bVoice{12, 196}, bOpen{214, 104}, bUst{324, 96}, bVsqx{426, 104}, bVibrato{536, 104}, bGet{646, 104}; // second row
    Button toolButton(int i) const { return {330.f + i * 50, 49}; }
    static constexpr double kAutoDelay = 0.15; // seconds from an edit to FL
    static constexpr float kCardW = 520, kCardH = 212;

    vr::Patterns patterns, owned;
    int pattern = 1;
    float scrollX = 0, scrollY = (127 - 76) * 18.f, pxTick = 0.9f, rowH = 18;
    int snap = 5, snapBefore = 0, lastLen = 96;
    float playPos = -1;

    enum Tool { Draw, Paint, Erase, Slice, Select, Play } tool = Draw;
    enum Drag { None, Move, Resize, Erasing, Painting, Slicing, Marquee, Pan, Scrub, ScrollH, ScrollV, Seek } drag = None;
    int dragIdx = -1;          // the note under the mouse, as an index into `orig`
    vr::Notes orig;            // the notes when the drag started
    double downX = 0, downY = 0, mouseX = -1, mouseY = -1;
    bool moved = false;
    uint lastMod = 0;
    double grabbed = 0;        // where a scrollbar's handle was taken
    int barTicks = 0;          // length shown by the scrollbar while dragging it
    int seekMark = -1;         // where playback will start, set by clicking the bar numbers
    double seekAt = 0;         // when FL was asked, until it answers
    int previewKey = -1;
    int scrubTick = -1;        // where the scrub line is, or -1
    vr::Notes scrubbed;        // notes sounding because of scrubbing
    vr::Notes ghostNotes;
    int ghostsSeen = -1;
    bool showGhosts = true;

    vr::Notes before;          // for undo: the notes at the last finished edit
    std::vector<std::pair<int, vr::Notes>> undo, redo;
    static vr::Notes clipboard; // shared by all VocalRoll windows
    uint lastKey = 0, lastKeyMod = 0;
    double lastKeyAt = 0;

    vr::Core& core;
    vr::Sender& sender;
    vr::Voice::Info voice;     // a copy, refreshed a few times per second
    double voiceAt = 0;
    vr::Pick picking = vr::PickNothing;
    bool dialogOpen = false;
    struct Installed { std::string folder, name; };
    std::vector<Installed> installed; // voices unpacked from a ZIP earlier
    bool voiceMenu = false, updateMenu = false, handMenu = false; // handMenu: how to copy from FL yourself
    vr::Updater::Info update;
    vr::Song song;             // opened, waiting for the user to choose a track
    int editing = -1;          // the note whose lyric is being typed
    std::string typed;
    vr::Typing typing;         // takes the keys from FL meanwhile
    uint lastChar = 0;
    double lastCharAt = 0, clickAt = 0;
    int clickNote = -1;
    bool japanese = false;     // font available
    enum Phase { Idle, Arming, Sending } phase = Idle;
    double editedAt = 0;
    int strangers = 0;         // see Core::heard
    bool clipboardWanted = false; // waiting for "Copy to MIDI clipboard"
    unsigned clipboardWas = 0;
    bool paused = false; // after a failed send, wait for the next edit
    // FL destroys this window every time it is closed, so what must last for the
    // whole FL session is static.
    static bool armed, arming, cardClosed, autoSend;
    bool card = false; // the "connect to FL" instructions
    std::string status = "Double-click a note to type its lyric. Tab goes to the next note.";
    bool warn = false;

public:
    VocalRollUI() : UI(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT), core(coreOf(getPluginInstancePointer())), sender(core.sender) {
        loadSharedResources();
        for (const std::string& f : vr::japaneseFonts())
            if (createFontFromFile("japanese", f.c_str()) >= 0) { japanese = true; break; }
        setGeometryConstraints(1000, 400, false);
        if (arming) { // the helper reopened this window after FL's piano roll closed
            arming = false;
            armed = true;
            vr::remember("VOCALROLL_CONNECTED");
        }
        sender.log(std::string("window opened") + (armed ? ", connected" : ", not connected yet")
                   + (sender.isBusy() ? ", send under way" : ""));
        if (sender.isBusy()) phase = Sending;
        else setParam(kRequest, 0); // a project saved mid-send must not start one
        editedAt = now();
        armed = armed || vr::remembered("VOCALROLL_CONNECTED");
        vr::Updater::get().check(false);
    }

    ~VocalRollUI() override {
        if (scrubTick >= 0) sender.scrubGhosts(pattern, -1); // closed mid-scrub
    }

protected:
    vr::Notes& cur() { return patterns[pattern]; }

    void setParam(uint32_t i, float v) {
        editParameter(i, true);
        setParameterValue(i, v);
        editParameter(i, false);
    }
    void say(const std::string& s, bool w = false) { status = s; warn = w; repaint(); }

    // ---- host -> window
    void parameterChanged(uint32_t i, float v) override {
        const int iv = int(std::lround(v));
        if (i == kPattern && iv >= 1 && iv != pattern) {
            stopPreview();
            stopScrub();
            finishLyric(false);
            drag = None;
            pattern = iv;
            before = cur();
            ghostsSeen = -1;
            paused = false;
            editedAt = now();
            repaint();
        } else if (i == kRequest && phase == Arming && iv == 0 && clipboardWanted) {
            phase = Idle; // closed without copying
            clipboardWanted = false;
            say("Nothing was copied, so nothing changed.");
        } else if (i == kRequest && phase == Arming && iv == 0) {
            phase = Idle; // the helper saw FL's piano roll close
            arming = false;
            armed = true;
            vr::remember("VOCALROLL_CONNECTED");
            editedAt = now();
            sender.log("back from connecting");
            say("Back from FL's piano roll. No notes in the pattern? Press \"Connect to FL\" and run the script again.");
        } else if (i == kSeek && iv == 0) {
            seekAt = 0;
        } else if (i == kPlayPos && v != playPos) {
            if (v >= 0 && drag != Seek) seekMark = -1; // the moving line takes over
            playPos = v;
            repaint();
        }
    }
    void stateChanged(const char* key, const char* value) override {
        if (std::strcmp(key, "notes") == 0) patterns = vr::parse(value);
        else if (std::strcmp(key, "owned") == 0) owned = vr::parse(value);
        else return;
        before = cur();
        repaint();
    }

    // ---- sending notes to FL
    void edited() {
        vr::tidy(cur());
        if (sameNotes(cur(), before)) return repaint();
        undo.push_back({pattern, before});
        if (undo.size() > 200) undo.erase(undo.begin());
        redo.clear();
        commit();
    }
    static bool sameNotes(const vr::Notes& a, const vr::Notes& b) { // lyrics too
        if (!(a == b)) return false;
        for (size_t i = 0; i < a.size(); ++i) if (a[i].lyric != b[i].lyric) return false;
        return true;
    }
    void commit() {
        vr::assignIds(patterns, pattern);
        before = cur();
        core.setNotes(patterns);
        setState("notes", vr::serialize(patterns).c_str());
        paused = false;
        editedAt = now();
        repaint();
    }
    void step(std::vector<std::pair<int, vr::Notes>>& from, std::vector<std::pair<int, vr::Notes>>& to) {
        // Only this pattern: the editor always shows the pattern FL has selected.
        for (auto it = from.rbegin(); it != from.rend(); ++it)
            if (it->first == pattern) {
                to.push_back({pattern, cur()});
                cur() = it->second;
                from.erase(std::next(it).base());
                return commit();
            }
    }
    bool writeNotes(bool connecting) {
        vr::Notes all = owned[pattern];
        all.insert(all.end(), cur().begin(), cur().end());
        std::sort(all.begin(), all.end());
        all.erase(std::unique(all.begin(), all.end()), all.end());
        if (all.size() > 3000) all = cur(); // plenty of history; keep projects small
        owned[pattern] = all;
        setState("owned", vr::serialize(owned).c_str());
        if (vr::writeScript(vr::makeScript(cur(), all, connecting))) return true;
        say("Couldn't write the script into FL's settings folder.", true);
        return false;
    }
    bool unsent() {
        const vr::Patterns done = sender.getSent();
        const auto it = done.find(pattern);
        return it == done.end() ? !cur().empty() : !(it->second == cur());
    }
    void send() {
        if (phase != Idle) return;
        if (!armed) { card = true; return repaint(); }
        if (!sender.canBegin()) { editedAt = now(); return; } // Auto tries again
        if (!writeNotes(false)) return;
        paused = false;
        phase = Sending;
        sender.begin(pattern, cur());
        setParam(kRequest, 1); // the helper resets this when it is done
        say("Sending...");
    }
    // FL's pattern -> VocalRoll
    void readFl() {
        if (phase != Idle) return;
        if (!armed) return readByHand();
        if (!sender.canBegin()) return;
        if (!vr::writeScript(vr::readScript())) return say("Couldn't write the script into FL's settings folder.", true);
        phase = Sending;
        sender.begin(pattern, vr::Notes(), true);
        setParam(kRequest, 1);
        say("Reading the pattern...");
    }
    void readByHand() { handMenu = true; repaint(); }
    void waitForClipboard() {
        clipboardWanted = true;
        clipboardWas = vr::clipboardNumber();
        phase = Arming;
        setParam(kRequest, 2);
        say("In FL's piano roll menu (top left arrow): File > Copy to MIDI clipboard. VocalRoll does the rest.");
    }
    void takeFromFl(const std::vector<vr::FlNote>& fl) {
        const vr::Notes mine = cur();
        const vr::Notes now = vr::merge(mine, fl, [this](int key, int id, int len) { return sender.lyricElsewhere(key, id, len); });
        // FL has these notes, so VocalRoll may replace them later on.
        vr::Notes& o = owned[pattern];
        o.insert(o.end(), now.begin(), now.end());
        vr::tidy(o);
        setState("owned", vr::serialize(owned).c_str());
        cur() = now;
        edited();
        core.strangers = 0;
        strangers = 0;
        say("Got " + std::to_string(now.size()) + " notes from FL. Ctrl+Z brings back what you had.");
    }
    void openFl() {
        if (phase == Arming) { // second press: leave this mode
            phase = Idle;
            arming = false;
            clipboardWanted = false;
            setParam(kRequest, 0);
            return say("Cancelled.");
        }
        if (phase != Idle || !writeNotes(true)) return;
        sender.log("connecting: opening FL's piano roll");
        phase = Arming;
        arming = true;
        setParam(kRequest, 2);
        say("In FL's piano roll: Tools > Scripting > VocalRoll > VocalRoll Apply. Then close the piano roll.");
    }
    void uiIdle() override {
        typing.idle();
        if (dialogOpen) return; // the file window keeps FL running, and this too
        const double t = now();
        if (t - voiceAt > 0.2) {
            voiceAt = t;
            voice = core.voice.getInfo();
            const vr::Updater::Info u = vr::Updater::get().info();
            const bool changed = u.state != update.state || u.percent != update.percent || u.early != update.early;
            if (u.state == vr::Updater::Ready && (update.state == vr::Updater::Downloading || update.state == vr::Updater::Available)) updateMenu = !listOpen() && !card && editing < 0;
            if (u.state == vr::Updater::Failed && u.state != update.state) sender.log("update: " + u.message);
            update = u;
            if (changed) repaint();
            if (editing >= 0) repaint(); // blinking caret
            const std::string line = voiceLine();
            if (line != voiceShown) { voiceShown = line; sender.log("voice: " + voice.name + " - " + line); repaint(); }
        }
        if (picking != vr::PickNothing) return pick();
        autoScroll();
        if (seekAt > 0 && t - seekAt > 2) {
            seekAt = 0;
            say("FL's helper script didn't move the playback position. Restart FL once after an update.", true);
        }
        if (ghostsSeen != vr::Sender::ghostVersion()) {
            ghostsSeen = vr::Sender::ghostVersion();
            ghostNotes = sender.ghosts(pattern);
            repaint();
        }
        if (strangers != core.strangers) {
            strangers = core.strangers;
            repaint();
        }
        if (clipboardWanted && vr::clipboardNumber() != clipboardWas) {
            clipboardWas = vr::clipboardNumber();
            std::vector<unsigned char> midi;
            std::vector<vr::FlNote> fl;
            if (vr::midiFromClipboard(midi) && vr::parseMidi(midi, fl)) {
                sender.log("clipboard: " + std::to_string(fl.size()) + " notes");
                clipboardWanted = false;
                phase = Idle;
                setParam(kRequest, 0);
                takeFromFl(fl);
            }
        }
        if (phase == Sending && !sender.isBusy()) {
            phase = Idle;
            setParam(kRequest, 0); // the helper can close FL's piano roll now
            const vr::Sender::Result res = sender.takeResult();
            paused = res != vr::Sender::Sent && res != vr::Sender::None && res != vr::Sender::Read;
            char b[96];
            switch (res) {
            case vr::Sender::Sent: {
                std::snprintf(b, sizeof b, "Sent %d notes to pattern %d.", int(sender.getSent()[pattern].size()), pattern);
                say(b);
                break;
            }
            case vr::Sender::WrongChannel:
                say("FL's piano roll is on another channel. Click this channel in the Channel Rack, then Send.", true); break;
            case vr::Sender::NoAnswer:
                say("The helper script didn't answer. Check that it is enabled in FL's MIDI settings.", true); break;
            case vr::Sender::NotPressed:
                say("FL wasn't in front, so nothing was sent. Press Send again.", true); break;
            case vr::Sender::Read: takeFromFl(sender.takeNotes()); break;
            case vr::Sender::NothingRead: say("FL didn't hand over the notes by itself."); readByHand(); break;
            case vr::Sender::None: break;
            }
        } else if (autoSend && phase == Idle && drag == None && !card && editing < 0 && !listOpen() && !paused && t - editedAt > kAutoDelay) {
            editedAt = t;
            if (!unsent() || vr::userIsBusy()) return;
            if (armed) send();
            else if (!cardClosed) { card = true; repaint(); }
        }
    }

    // ---- voicebank and files
    std::string voiceShown;
    std::string voiceLine() const {
        if (voice.loading) return vr::isZip(voice.folder) ? "Unpacking voicebank..." : "Loading voicebank...";
        if (!voice.error.empty()) return voice.error;
        if (voice.folder.empty()) return "No voicebank: notes play as a plain tone";
        if (voice.waiting) return "Singing " + std::to_string(voice.waiting) + " notes...";
        if (!voice.missing.empty()) {
            std::string s = "Not in this voicebank:";
            int n = 0;
            for (const std::string& m : voice.missing) { if (++n > 5) { s += " ..."; break; } s += " " + m; }
            return s;
        }
        return std::to_string(voice.sounds) + " sounds, ready";
    }
    void pick() {
        const vr::Pick what = picking;
        picking = vr::PickNothing;
        dialogOpen = true;
        const std::string path = vr::pickFile(what, getWindow().getNativeWindowHandle(), voice.folder);
        dialogOpen = false;
        if (path.empty()) return;
        const double bpm = 120;
        if (what == vr::PickFolder || what == vr::PickZip) useVoice(path);
        else if (what == vr::PickSong) {
            song = vr::readSong(path);
            if (!song.error.empty()) { say(song.error, true); song = vr::Song(); }
            else if (song.tracks.size() == 1) useTrack(0);
        } else {
            const size_t a = path.find_last_of("/\\") + 1, b = path.find_last_of('.');
            const std::string name = path.substr(a, b == std::string::npos || b < a ? b : b - a);
            const double tempo = core.voice.tempo() > 0 ? core.voice.tempo() : bpm;
            const bool ok = vr::saveFile(path, what == vr::SaveUst ? vr::writeUst(cur(), tempo) : vr::writeVsqx(cur(), tempo, name));
            say(ok ? "Saved pattern " + std::to_string(pattern) + " as " + path.substr(a) : "Couldn't save that file.", !ok);
        }
        repaint();
    }
    void useVoice(const std::string& path) {
        core.voice.setFolder(path);
        setState("voice", path.c_str());
        voiceAt = 0;
    }
    void openVoiceMenu() {
        installed.clear();
        const std::string root = vr::library();
        for (const std::string& f : vr::foldersIn(root)) {
            const std::string folder = root + "/" + f, name = vr::Voicebank::nameOf(vr::Voicebank::mainFolder(folder));
            const Installed v = {folder, name.empty() ? f : name};
            installed.push_back(v);
            if (installed.size() == 10) break;
        }
        voiceMenu = true;
    }
    // A list in the middle of the window: voices, or the tracks of an opened song.
    struct Row { std::string text, side; };
    std::vector<Row> rows() const {
        std::vector<Row> out;
        if (handMenu) {
            out.push_back({"1.  FL's piano roll opens. Click the small arrow at its top left.", ""});
            out.push_back({"2.  Choose File > Copy to MIDI clipboard. Your notes then appear here.", ""});
            out.push_back({"Open FL's piano roll", ""});
        } else if (updateMenu) {
            if (update.state == vr::Updater::Ready) {
                out.push_back({"Restart FL Studio now (FL asks you to save first)", ""});
                if (!update.needsRestart) out.push_back({"Later: it starts when you save and reopen your project", ""});
                else out.push_back({"Later: it starts the next time you open FL", ""});
            } else {
                out.push_back({"Check for updates now", ""});
                out.push_back({"Early versions: newer, but less tested", update.early ? "ON" : "off"});
            }
        } else if (voiceMenu) {
            for (const Installed& v : installed) out.push_back({v.name, ""});
            out.push_back({"Add a voicebank from a ZIP file...", ""});
            out.push_back({"Use a voicebank folder...", ""});
        } else for (size_t i = 0; i < song.tracks.size() && i < 12; ++i) {
            const vr::Track& t = song.tracks[i];
            out.push_back({t.name.empty() ? "Track " + std::to_string(i + 1) : t.name, std::to_string(t.notes.size()) + " notes"});
        }
        return out;
    }
    bool listOpen() const { return voiceMenu || updateMenu || handMenu || !song.tracks.empty(); }
    void closeList() { voiceMenu = updateMenu = handMenu = false; song = vr::Song(); repaint(); }
    void chooseRow(int i) {
        if (handMenu) {
            if (i == 2) { handMenu = false; waitForClipboard(); }
            return;
        }
        if (updateMenu) {
            updateMenu = false;
            if (update.state != vr::Updater::Ready) {
                if (i == 0) vr::Updater::get().check(true);
                else vr::Updater::get().setEarly(!update.early);
                voiceAt = 0;
            } else if (i == 0 && !vr::restartFl()) say("Couldn't restart FL. Close it and start it again yourself.", true);
            return repaint();
        }
        if (!voiceMenu) return useTrack(i);
        voiceMenu = false;
        const int n = int(installed.size());
        if (i < n) useVoice(installed[i].folder);
        else picking = i == n ? vr::PickZip : vr::PickFolder;
        repaint();
    }
    void useTrack(int i) {
        const vr::Notes ns = song.tracks[i].notes;
        const double bpm = song.bpm;
        song = vr::Song();
        cur() = ns;
        edited();
        scrollX = 0;
        int hi = 0;
        for (const vr::Note& n : ns) hi = std::max(hi, n.key);
        scrollY = (127 - hi - 4) * rowH;
        clampScroll();
        char b[120];
        const double fl = core.voice.tempo();
        if (bpm > 0 && std::abs(bpm - fl) > 0.05) std::snprintf(b, sizeof b, "Opened %d notes. The song's tempo is %.2f; FL is at %.2f.", int(ns.size()), bpm, fl);
        else std::snprintf(b, sizeof b, "Opened %d notes.", int(ns.size()));
        say(b);
    }

    // ---- lyrics
    void editLyric(int i) {
        stopPreview();
        drag = None;
        editing = i;
        typed = cur()[i].lyric;
        fresh = true;
        if (!typing.start(this, getWindow().getNativeWindowHandle())) sender.log("lyric: Windows refused the keyboard hook");
        const vr::Note& n = cur()[i]; // into view
        if (xOf(n.start) < kKeys || xOf(n.start) > getWidth() - 60) scrollX = std::max(0.f, n.start * pxTick - 120);
        clampScroll();
        repaint();
    }
    bool fresh = false; // nothing typed yet: the first letter replaces the old lyric
    // Several syllables fill the following notes. `step`: go on to the next (1) or previous (-1) note.
    void finishLyric(bool keep, int step = 0) {
        if (editing < 0) return;
        int i = editing;
        editing = -1;
        typing.stop();
        sender.log("lyric: " + std::to_string(typing.taken) + " keys taken");
        if (keep && !fresh) {
            const std::vector<std::string> parts = vr::splitLyrics(typed);
            for (size_t k = 0; k < parts.size() && i < int(cur().size()); ++k) { if (k) ++i; if (i < int(cur().size())) cur()[i].lyric = parts[k]; }
            i = std::min(i, int(cur().size()) - 1);
            const vr::Note at = cur()[i];
            edited();
            for (int k = 0; k < int(cur().size()); ++k) if (cur()[k].samePlace(at)) i = k;
        }
        if (step && i + step >= 0 && i + step < int(cur().size())) editLyric(i + step);
        repaint();
    }
    // Keys taken before FL saw them.
    void typedKey(vr::TypedKey key, bool shift) override {
        KeyboardEvent e;
        e.press = true;
        e.mod = shift ? kModifierShift : 0;
        e.key = key == vr::TypedEnter ? uint(kKeyEnter) : key == vr::TypedTab ? uint(kKeyTab) : key == vr::TypedEscape ? uint(kKeyEscape) : uint(kKeyBackspace);
        onKeyboard(e);
    }
    void typedText(unsigned character, const char* utf8) override {
        CharacterInputEvent e;
        e.character = character;
        std::snprintf(e.string, sizeof e.string, "%s", utf8);
        onCharacterInput(e);
    }
    void clickedElsewhere() override { finishLyric(true); }
    bool onCharacterInput(const CharacterInputEvent& e) override {
        if (editing < 0 || e.character < 32 || e.character == 127 || (e.mod & kModifierControl)) return editing >= 0;
        const double t = now();
        if (e.character == lastChar && t - lastCharAt < 0.012) return true; // see onKeyboard
        lastChar = e.character; lastCharAt = t;
        if (fresh) typed.clear();
        fresh = false;
        typed += e.string;
        repaint();
        return true;
    }

    // ---- geometry
    float gridTop() const { return kTop + kBar + kRuler; }
    float gridRight() const { return getWidth() - kBar; }
    float gridBottom() const { return getHeight() - kFoot; }
    float xOf(int tick) const { return kKeys + tick * pxTick - scrollX; }
    float yOf(int key) const { return gridTop() + (127 - key) * rowH - scrollY; }
    int tickAt(double x) const { return int(std::floor((x - kKeys + scrollX) / pxTick)); }
    int keyAt(double y) const { return std::max(0, std::min(127, 127 - int(std::floor((y - gridTop() + scrollY) / rowH)))); }
    int snapTicks(uint mod) const { return (mod & kModifierAlt) ? 1 : kSnaps[snap].ticks; }
    bool inGrid(double x, double y) const { return x >= kKeys && x < gridRight() && y >= gridTop() && y < getHeight() - kFoot; }
    int hit(double x, double y) {
        const int t = tickAt(x), k = keyAt(y);
        const vr::Notes& ns = cur();
        for (int i = int(ns.size()) - 1; i >= 0; --i)
            if (ns[i].key == k && t >= ns[i].start && t < ns[i].start + ns[i].len) return i;
        return -1;
    }
    bool onEdge(int i, double x) {
        const vr::Note& n = cur()[i];
        return x > xOf(n.start + n.len) - std::min(9.f, n.len * pxTick / 3);
    }
    float updateX() const { return getWidth() - 190; }
    std::string updateText() const {
        switch (update.state) {
        case vr::Updater::Checking: return "Checking for updates...";
        case vr::Updater::Available: return "Update to " + update.version + (update.foundEarly ? " (early)" : "");
        case vr::Updater::Downloading: return "Downloading " + std::to_string(update.percent) + "%";
        case vr::Updater::Ready: return update.version + " is ready";
        case vr::Updater::Failed: return update.message;
        case vr::Updater::UpToDate: return "VocalRoll " VR_VERSION " is up to date";
        default: return "VocalRoll " VR_VERSION;
        }
    }
    float cardX() const { return std::floor((getWidth() - kCardW) / 2); }
    float cardY() const { return std::floor((getHeight() - kCardH) / 2); }
    void clampScroll() {
        const float h = getHeight() - gridTop() - kFoot;
        scrollX = std::max(0.f, scrollX);
        scrollY = std::max(0.f, std::min(128 * rowH - h, scrollY));
    }
    // Keeps a running drag attached to the notes it started on.
    void scrollBy(float dx, float dy) {
        const float x = scrollX, y = scrollY;
        scrollX += dx; scrollY += dy;
        clampScroll();
        if (drag != None && drag != Pan) { downX -= scrollX - x; downY -= scrollY - y; }
        repaint();
    }
    struct Handle { float from, size; };
    int totalTicks() {
        if (drag == ScrollH) return barTicks;
        int end = 8 * 384;
        for (const vr::Note& n : cur()) end = std::max(end, n.start + n.len);
        for (const vr::Note& n : ghostNotes) end = std::max(end, n.start + n.len);
        return std::max(end + 4 * 384, tickAt(gridRight()));
    }
    Handle handleH() {
        const float room = gridRight() - kKeys, all = totalTicks() * pxTick, size = std::max(28.f, room * std::min(1.f, room / all));
        const Handle h = {kKeys + (all > room ? (room - size) * std::min(1.f, scrollX / (all - room)) : 0), size};
        return h;
    }
    Handle handleV() {
        const float room = gridBottom() - gridTop(), all = 128 * rowH, size = std::max(28.f, room * room / all);
        const Handle h = {gridTop() + (all > room ? (room - size) * scrollY / (all - room) : 0), size};
        return h;
    }
    void dragHandle(double x, double y) {
        if (drag == ScrollH) {
            const float room = gridRight() - kKeys, all = barTicks * pxTick, size = handleH().size;
            if (room > size) scrollX = float((x - grabbed - kKeys) / (room - size)) * std::max(0.f, all - room);
        } else {
            const float room = gridBottom() - gridTop(), size = handleV().size;
            if (room > size) scrollY = float((y - grabbed - gridTop()) / (room - size)) * (128 * rowH - room);
        }
        clampScroll();
        repaint();
    }
    void seekTo(double x, uint mod) {
        const int tick = std::min(999999, vr::snapTo(std::max(0, tickAt(std::max(x, double(kKeys)))), snapTicks(mod)));
        if (tick == seekMark && seekAt > 0) return;
        seekMark = tick;
        seekAt = now();
        setParam(kSeek, tick + 1);
        repaint();
    }
    // Dragging past the edge keeps scrolling.
    void autoScroll() {
        if (drag != Move && drag != Resize && drag != Marquee && drag != Painting && drag != Scrub) return;
        if (!moved && drag != Scrub) return;
        const auto speed = [](double before, double after) { return float(before > 0 ? -std::min(30., 4 + before / 3) : after > 0 ? std::min(30., 4 + after / 3) : 0); };
        const float dx = speed(kKeys + 6 - mouseX, mouseX - gridRight() + 6);
        const float dy = drag == Resize || drag == Scrub ? 0 : speed(gridTop() + 4 - mouseY, mouseY - gridBottom() + 4);
        const float x = scrollX, y = scrollY;
        if (dx != 0 || dy != 0) scrollBy(dx, dy);
        if (scrollX == x && scrollY == y) return;
        MotionEvent e;
        e.mod = lastMod;
        e.pos = Point<double>(mouseX, mouseY);
        onMotion(e);
    }
    void zoom(float factor, double aroundX) {
        const float t = float(aroundX - kKeys + scrollX) / pxTick;
        pxTick = std::max(0.05f, std::min(8.f, pxTick * factor));
        scrollX = t * pxTick - float(aroundX - kKeys);
        clampScroll();
        repaint();
    }

    // ---- mouse
    void preview(int key) {
        if (key == previewKey) return;
        stopPreview();
        sendNote(kWindowChannel, uint8_t(key), 127); // no note yet: the plain tone
        previewKey = key;
    }
    void stopPreview() {
        if (previewKey >= 0) sendNote(kWindowChannel, uint8_t(previewKey), 0);
        previewKey = -1;
    }
    bool in(const Button& b, double x) const { return x >= b.x && x < b.x + b.w; }

    void eraseAt(double x, double y, bool wholeSelection) {
        const int i = inGrid(x, y) ? hit(x, y) : -1;
        if (i < 0) return;
        if (wholeSelection && cur()[i].sel) vr::removeSelected(cur());
        else cur().erase(cur().begin() + i);
        repaint();
    }
    void paintAt(double x, double y) {
        if (!inGrid(x, y)) return;
        const int key = keyAt(y), len = std::max(1, lastLen);
        const int start = std::max(0, tickAt(x)) / len * len;
        for (const vr::Note& n : cur())
            if (n.key == key && n.start < start + len && start < n.start + n.len) return;
        cur().push_back(vr::Note(start, len, key));
        preview(key);
        repaint();
    }
    // Alt + right button, or the Play tool: hear every note at the mouse's place
    // in time, whatever its height. Dragging sideways scrubs through the pattern.
    void scrubAt(double x) {
        const int t = tickAt(std::max(x, double(kKeys)));
        vr::Notes now;
        for (const vr::Note& n : cur())
            if (t >= n.start && t < n.start + n.len) now.push_back(n);
        const auto has = [](const vr::Notes& ns, const vr::Note& n) { return std::find(ns.begin(), ns.end(), n) != ns.end(); };
        for (const vr::Note& n : scrubbed) if (!has(now, n)) sendNote(kWindowChannel, uint8_t(n.key), 0);
        for (const vr::Note& n : now) if (!has(scrubbed, n)) sendNote(kWindowChannel, uint8_t(n.key), uint8_t(n.id ? n.id * 2 : 127));
        scrubbed = now;
        scrubTick = t;
        if (showGhosts) sender.scrubGhosts(pattern, t);
        repaint();
    }
    void stopScrub() {
        for (const vr::Note& n : scrubbed) sendNote(kWindowChannel, uint8_t(n.key), 0);
        scrubbed.clear();
        if (scrubTick >= 0) sender.scrubGhosts(pattern, -1);
        scrubTick = -1;
    }
    void sliceAt(double y, uint mod) {
        // the cut stays where the button went down; dragging up or down cuts more notes
        const int i = hit(downX, y);
        if (i >= 0 && vr::slice(cur(), i, vr::snapTo(tickAt(downX), snapTicks(mod)))) repaint();
    }
    void startDrag(Drag d, int idx) {
        drag = d;
        orig = cur();
        dragIdx = idx;
        moved = false;
    }

    void toolbar(const MouseEvent& e) {
        const double x = e.pos.getX();
        if (e.pos.getY() >= 42) { // second row
            if (e.button != kMouseButtonLeft) return;
            if (in(bVoice, x)) openVoiceMenu();
            else if (in(bOpen, x)) picking = vr::PickSong;
            else if (in(bUst, x)) picking = vr::SaveUst;
            else if (in(bVsqx, x)) picking = vr::SaveVsqx;
            else if (in(bGet, x)) readFl();
            else if (in(bVibrato, x)) {
                voice.vibrato = !voice.vibrato;
                core.voice.setVibrato(voice.vibrato);
                setState("options", voice.vibrato ? "vibrato=1" : "vibrato=0");
            }
            return repaint();
        }
        if (in(bSnap, x)) { // right click goes back
            snap = (snap + (e.button == kMouseButtonRight ? kSnapCount - 1 : 1)) % kSnapCount;
            return repaint();
        }
        if (e.button != kMouseButtonLeft) return;
        if (in(bSend, x)) send();
        else if (in(bAuto, x)) { autoSend = !autoSend; paused = false; editedAt = now(); }
        else if (in(bFl, x)) { if (phase == Arming) openFl(); else card = true; }
        else if (in(bGhosts, x)) showGhosts = !showGhosts;
        else for (int i = 0; i < 6; ++i) if (in(toolButton(i), x)) tool = Tool(i);
        repaint();
    }

    bool onMouse(const MouseEvent& e) override {
        const double x = e.pos.getX(), y = e.pos.getY();
        if (!e.press) {
            stopPreview();
            stopScrub();
            const Drag was = drag;
            drag = None;
            if (was == None) return false;
            if (was != Marquee && was != Pan && was != Scrub && was != ScrollH && was != ScrollV && was != Seek) edited();
            updateCursor(x, y, e.mod);
            repaint();
            return true;
        }
        if (drag != None) return true;
        getWindow().focus(); // so the keyboard shortcuts arrive here
        if (card) {
            const float cx = cardX(), by = cardY() + kCardH - 48;
            if (y >= by && y < by + 32 && x >= cx + 24 && x < cx + 224) { card = false; openFl(); }
            else if (y >= by && y < by + 32 && x >= cx + 236 && x < cx + 336) { card = false; cardClosed = true; repaint(); }
            return true;
        }
        if (listOpen()) {
            const int i = int(std::floor((y - rowY(0)) / 26));
            if (x >= cardX() && x < cardX() + kCardW && i >= 0 && i < int(rows().size())) chooseRow(i);
            else closeList();
            return true;
        }
        if (editing >= 0) finishLyric(true);
        if (y >= getHeight() - kFoot && x >= updateX()) { // the version, bottom right
            if (update.state == vr::Updater::Available) vr::Updater::get().install();
            else if (update.state != vr::Updater::Checking && update.state != vr::Updater::Downloading) updateMenu = true;
            repaint();
            return true;
        }
        if (y < kTop) { if ((y >= 8 && y <= 36) || (y >= 42 && y <= 70)) toolbar(e); return true; }
        downX = mouseX = x; downY = mouseY = y;
        lastMod = e.mod;
        if (e.button == kMouseButtonLeft && x >= kKeys && x < gridRight() && y < gridTop()) {
            if (y >= kTop + kBar) { startDrag(Seek, -1); seekAt = 0; seekTo(x, e.mod); return true; }
            const Handle h = handleH();
            barTicks = totalTicks();
            startDrag(ScrollH, -1);
            grabbed = x >= h.from && x < h.from + h.size ? x - h.from : h.size / 2;
            dragHandle(x, y);
            return true;
        }
        if (e.button == kMouseButtonLeft && x >= gridRight() && y >= gridTop() && y < gridBottom()) {
            const Handle h = handleV();
            startDrag(ScrollV, -1);
            grabbed = y >= h.from && y < h.from + h.size ? y - h.from : h.size / 2;
            dragHandle(x, y);
            return true;
        }
        const bool ctrl = e.mod & kModifierControl, shift = e.mod & kModifierShift;
        if (e.button == kMouseButtonMiddle || (e.button == kMouseButtonRight && shift)) {
            startDrag(Pan, -1);
            return true;
        }
        if (x < kKeys && y >= gridTop() && y < getHeight() - kFoot) { preview(keyAt(y)); return true; }
        if (!inGrid(x, y)) return false;
        const int i = hit(x, y);

        if ((e.button == kMouseButtonRight && (e.mod & kModifierAlt)) || (e.button == kMouseButtonLeft && tool == Play && !ctrl)) {
            startDrag(Scrub, -1);
            scrubAt(x);
            return true;
        }
        if (e.button == kMouseButtonRight || tool == Erase) {
            startDrag(Erasing, -1);
            eraseAt(x, y, true);
            return true;
        }
        if (ctrl) { // Ctrl selects with any tool; adding Shift keeps the old selection
            if (!shift) vr::selectAll(cur(), false);
            if (i >= 0) cur()[i].sel = true;
            startDrag(Marquee, -1);
            repaint();
            return true;
        }
        if (tool == Slice) { startDrag(Slicing, -1); sliceAt(y, e.mod); return true; }
        const bool again = i >= 0 && i == clickNote && now() - clickAt < 0.35 && !shift;
        clickNote = i; clickAt = now();
        if (again && tool != Paint) { editLyric(i); return true; } // double click
        if (i >= 0) {
            if (shift && !onEdge(i, x)) { // drag away a copy; the originals stay put
                const bool group = cur()[i].sel;
                vr::Notes copies;
                int idx = 0;
                for (int k = 0; k < int(cur().size()); ++k) {
                    vr::Note& n = cur()[k];
                    if (group ? n.sel : k == i) {
                        if (k == i) idx = int(copies.size());
                        copies.push_back(vr::Note(n.start, n.len, n.key, group, n.lyric));
                        n.sel = false;
                    }
                }
                idx += int(cur().size());
                cur().insert(cur().end(), copies.begin(), copies.end());
                startDrag(Move, idx);
            } else startDrag(onEdge(i, x) ? Resize : Move, i);
            lastLen = cur()[dragIdx].len;
            preview(cur()[dragIdx].key);
        } else if (tool == Select) {
            vr::selectAll(cur(), false);
            startDrag(Marquee, -1);
        } else if (tool == Paint) {
            vr::selectAll(cur(), false);
            startDrag(Painting, -1);
            paintAt(x, y);
        } else {
            vr::selectAll(cur(), false);
            const int s = snapTicks(e.mod);
            cur().push_back(vr::Note(std::max(0, tickAt(x)) / s * s, lastLen, keyAt(y)));
            startDrag(shift ? Resize : Move, int(cur().size()) - 1); // Shift: add and set the length
            preview(keyAt(y));
        }
        repaint();
        return true;
    }

    void updateCursor(double x, double y, uint mod) {
        MouseCursor c = kMouseCursorArrow;
        if (!card && inGrid(x, y)) {
            const int i = hit(x, y);
            if (drag == Pan) c = kMouseCursorAllScroll;
            else if (drag == Scrub || tool == Play) c = kMouseCursorHand;
            else if (drag == Resize) c = kMouseCursorLeftRight;
            else if (drag == Move) c = kMouseCursorAllScroll;
            else if ((mod & kModifierControl) || tool == Slice) c = kMouseCursorCrosshair;
            else if (tool == Erase) c = i >= 0 ? kMouseCursorNotAllowed : kMouseCursorArrow;
            else if (i >= 0) c = onEdge(i, x) ? kMouseCursorLeftRight : kMouseCursorAllScroll;
            else if (tool == Select) c = kMouseCursorCrosshair;
        }
        setCursor(c);
    }

    bool onMotion(const MotionEvent& e) override {
        const double x = e.pos.getX(), y = e.pos.getY(), px = mouseX, py = mouseY;
        mouseX = x; mouseY = y;
        lastMod = e.mod;
        updateCursor(x, y, e.mod);
        if (std::abs(x - downX) > 3 || std::abs(y - downY) > 3) moved = true;
        switch (drag) {
        case None: break;
        case Pan:
            scrollX -= float(x - px); scrollY -= float(y - py);
            clampScroll();
            break;
        case Erasing: case Painting: case Slicing: {
            // a fast mouse jumps many pixels at once: visit everything in between
            const int steps = 1 + int(std::max(std::abs(x - px), std::abs(y - py)) / 5);
            for (int i = 1; i <= steps; ++i) {
                const double ix = px + (x - px) * i / steps, iy = py + (y - py) * i / steps;
                if (drag == Erasing) eraseAt(ix, iy, false);
                else if (drag == Painting) paintAt(ix, iy);
                else sliceAt(iy, e.mod);
            }
            break;
        }
        case Scrub: scrubAt(x); break;
        case ScrollH: case ScrollV: dragHandle(x, y); break;
        case Seek: seekTo(x, e.mod); break;
        case Marquee: {
            const int t0 = tickAt(std::min(x, downX)), t1 = tickAt(std::max(x, downX));
            const int k0 = keyAt(std::max(y, downY)), k1 = keyAt(std::min(y, downY));
            cur() = orig;
            if (moved) for (vr::Note& n : cur())
                if (n.start <= t1 && n.start + n.len > t0 && n.key >= k0 && n.key <= k1) n.sel = true;
            break;
        }
        case Move: {
            if (!moved) break; // a plain click must not pull a note onto the grid
            const vr::Note& o = orig[dragIdx];
            const int by = vr::snapTo(o.start + int((x - downX) / pxTick), snapTicks(e.mod)) - o.start;
            const int keys = keyAt(y) - keyAt(downY);
            cur() = orig;
            if (o.sel) vr::shift(cur(), by, keys, true);
            else {
                cur()[dragIdx].start = std::max(0, o.start + by);
                cur()[dragIdx].key = std::max(0, std::min(127, o.key + keys));
            }
            preview(cur()[dragIdx].key);
            break;
        }
        case Resize: {
            if (!moved) break;
            const vr::Note& o = orig[dragIdx];
            const int s = snapTicks(e.mod);
            const int by = vr::snapTo(o.start + o.len + int((x - downX) / pxTick), s) - o.start - o.len;
            cur() = orig;
            for (int k = 0; k < int(orig.size()); ++k)
                if (o.sel ? orig[k].sel : k == dragIdx)
                    cur()[k].len = std::max(std::min(s, orig[k].len), orig[k].len + by);
            lastLen = cur()[dragIdx].len;
            break;
        }
        }
        repaint();
        return true;
    }
    bool onScroll(const ScrollEvent& e) override {
        const float d = float(e.delta.getY());
        if (e.mod & kModifierControl) { zoom(std::pow(1.2f, d), e.pos.getX()); return true; }
        const bool overBars = e.pos.getY() >= kTop && e.pos.getY() < gridTop(); // the scrollbar and bar numbers
        if ((e.mod & kModifierShift) || overBars) scrollBy(-d * 80, 0);
        else scrollBy(float(e.delta.getX()) * 80, -d * rowH * 3);
        return true;
    }
    void onResize(const ResizeEvent& e) override { UI::onResize(e); clampScroll(); }

    // ---- keyboard: the same keys as FL's piano roll
    void copySelected() {
        vr::Notes out;
        for (const vr::Note& n : cur()) if (n.sel) out.push_back(n);
        if (!out.empty()) clipboard = out;
    }
    void paste() {
        // in place, as FL does; into view if that place is not on screen
        if (clipboard.empty()) return;
        vr::selectAll(cur(), false);
        int from = 1 << 30;
        for (const vr::Note& n : clipboard) from = std::min(from, n.start);
        const int left = tickAt(kKeys), right = tickAt(getWidth());
        const int by = from >= left && from < right ? 0 : (left + 383) / 384 * 384 - from / 384 * 384;
        for (vr::Note n : clipboard) { n.start += by; n.sel = true; n.id = 0; cur().push_back(n); }
    }
    bool onKeyboard(const KeyboardEvent& e) override {
        if (!e.press) return editing >= 0;
        uint k = e.key;
        if (k >= 'A' && k <= 'Z') k += 32;
        const uint mod = e.mod & (kModifierShift | kModifierControl | kModifierAlt);
        // FL can deliver one key press both directly and through the plugin interface
        const double t = now();
        if (k == lastKey && mod == lastKeyMod && t - lastKeyAt < 0.012) return true;
        lastKey = k; lastKeyMod = mod; lastKeyAt = t;
        if (editing >= 0) { // everything typed belongs to the lyric
            if (k == kKeyEnter) finishLyric(true);
            else if (k == kKeyTab) finishLyric(true, (mod & kModifierShift) ? -1 : 1);
            else if (k == kKeyEscape) finishLyric(false);
            else if (k == kKeyBackspace) {
                if (fresh) typed.clear();
                fresh = false;
                while (!typed.empty() && (typed.back() & 0xC0) == 0x80) typed.pop_back();
                if (!typed.empty()) typed.pop_back();
                repaint();
            }
            return true;
        }
        if (listOpen()) { if (k == kKeyEscape) closeList(); return true; }
        if (drag != None || card) return false;
        if (k == kKeyEnter && mod == 0) { // type lyrics from the first selected note on
            for (int i = 0; i < int(cur().size()); ++i) if (cur()[i].sel) { editLyric(i); return true; }
            return false;
        }

        const int s = kSnaps[snap].ticks;
        vr::Notes& ns = cur();
        bool selectionOnly = false;
        if (mod == 0) switch (k) {
            case 'p': tool = Draw; selectionOnly = true; break;
            case 'b': tool = Paint; selectionOnly = true; break;
            case 'd': tool = Erase; selectionOnly = true; break;
            case 'c': tool = Slice; selectionOnly = true; break;
            case 'e': tool = Select; selectionOnly = true; break;
            case 'y': tool = Play; selectionOnly = true; break;
            case kKeyDelete: vr::removeSelected(ns); break;
            case kKeyBackspace: std::swap(snap, snapBefore); selectionOnly = true; break;
            case kKeyPageUp: zoom(1.25f, (kKeys + getWidth()) / 2); return true;
            case kKeyPageDown: zoom(0.8f, (kKeys + getWidth()) / 2); return true;
            default: return false;
        } else if (mod == kModifierControl) switch (k) {
            case 'a': vr::selectAll(ns, true); selectionOnly = true; break;
            case 'd': vr::selectAll(ns, false); selectionOnly = true; break;
            case 'c': copySelected(); return true;
            case 'x': copySelected(); vr::removeSelected(ns); break;
            case 'v': paste(); break;
            case 'b': vr::duplicate(ns, std::max(s, 24)); break;
            case 'l': vr::legato(ns); break;
            case 'q': vr::quantize(ns, s, true); break;
            case 'z': step(undo, redo); return true;
            case kKeyUp: vr::shift(ns, 0, 12); break;
            case kKeyDown: vr::shift(ns, 0, -12); break;
            default: return false;
        } else if (mod == kModifierShift) switch (k) {
            case kKeyUp: vr::shift(ns, 0, 1); break;
            case kKeyDown: vr::shift(ns, 0, -1); break;
            case kKeyLeft: vr::shift(ns, -s, 0); break;
            case kKeyRight: vr::shift(ns, s, 0); break;
            case 'i': for (vr::Note& n : ns) n.sel = !n.sel; selectionOnly = true; break;
            case 'q': vr::quantize(ns, s, false); break;
            default: return false;
        } else if (mod == kModifierAlt) switch (k) {
            case kKeyLeft: vr::shift(ns, -1, 0); break;
            case kKeyRight: vr::shift(ns, 1, 0); break;
            case 'v': showGhosts = !showGhosts; selectionOnly = true; break;
            default: return false;
        } else if (mod == (kModifierControl | kModifierShift) && k == 'z') { step(redo, undo); return true; }
        else return false;

        if (!selectionOnly) edited();
        updateCursor(mouseX, mouseY, 0);
        repaint();
        return true;
    }

    // ---- drawing
    void rect(float x, float y, float w, float h, Color c, float r = 0) {
        beginPath();
        if (r > 0) roundedRect(x, y, w, h, r); else this->UI::rect(x, y, w, h);
        fillColor(c);
        fill();
    }
    void label(float x, float y, const char* s, Color c, float size = 13, int align = ALIGN_LEFT | ALIGN_MIDDLE) {
        fontSize(size);
        textAlign(align);
        fillColor(c);
        text(x, y, s, nullptr);
    }
    void words(float x, float y, const std::string& s, Color c, float size = 13, int align = ALIGN_LEFT | ALIGN_MIDDLE) {
        bool wide = false;
        for (unsigned char ch : s) wide = wide || ch >= 0xE3;
        if (wide && japanese) fontFace("japanese");
        label(x, y, s.c_str(), c, size, align);
        fontFace(NANOVG_DEJAVU_SANS_TTF);
    }
    float rowY(int i) const { return kTop + 12 + 52 + i * 26; }
    void drawList() {
        const std::vector<Row> list = rows();
        const float x = cardX(), y = kTop + 12;
        rect(0, 0, getWidth(), getHeight(), Color(16, 21, 24, 0.6f));
        rect(x, y, kCardW, 66 + list.size() * 26, Color(48, 57, 63), 6);
        label(x + 24, y + 28, handMenu ? "Get the notes from FL" : updateMenu ? (update.state == vr::Updater::Ready ? "VocalRoll " + update.version + " is ready" : std::string("VocalRoll " VR_VERSION)).c_str() : voiceMenu ? "Who should sing?" : "Which track do you want in this pattern?", Color(232, 237, 239), 16);
        for (int i = 0; i < int(list.size()); ++i) {
            const bool hot = mouseX >= x && mouseX < x + kCardW && mouseY >= rowY(i) && mouseY < rowY(i) + 26;
            const bool now = voiceMenu && i < int(installed.size()) && installed[i].folder == voice.folder;
            if (handMenu && i == 2) rect(x + 12, rowY(i), kCardW - 24, 25, Color(232, 126, 58), 4);
            else if ((hot && !handMenu) || now) rect(x + 12, rowY(i), kCardW - 24, 25, hot ? Color(70, 122, 110) : Color(62, 72, 79), 4);
            words(x + 24, rowY(i) + 13, list[i].text, handMenu && i == 2 ? Color(24, 20, 16) : Color(232, 237, 239));
            label(x + kCardW - 24, rowY(i) + 13, list[i].side.c_str(), Color(178, 190, 196), 12, ALIGN_RIGHT | ALIGN_MIDDLE);
        }
    }
    void button(const Button& b, const char* s, bool on, bool strong = false, float y = 8) {
        const Color bg = strong ? Color(232, 126, 58) : on ? Color(70, 122, 110) : Color(62, 72, 79);
        rect(b.x, y, b.w, 28, bg, 4);
        words(b.x + b.w / 2, y + 14, s, strong ? Color(24, 20, 16) : Color(232, 237, 239), 13, ALIGN_CENTER | ALIGN_MIDDLE);
    }

    void outline(const vr::Note& n) {
        beginPath();
        roundedRect(xOf(n.start) - 1.5f, yOf(n.key) - 1.5f, n.len * pxTick + 3, rowH + 2, 3);
        strokeColor(Color(225, 240, 230, 0.8f));
        strokeWidth(1);
        stroke();
    }
    void drawCard() {
        const float x = cardX(), y = cardY(), by = y + kCardH - 48;
        const Color ink(232, 237, 239), dim(178, 190, 196);
        rect(0, 0, getWidth(), getHeight(), Color(16, 21, 24, 0.6f));
        rect(x, y, kCardW, kCardH, Color(48, 57, 63), 6);
        label(x + 24, y + 30, "Connect to FL (once each time you start FL)", ink, 16);
        label(x + 24, y + 62, "1.  FL's own piano roll opens. Click the small arrow at its top left.", dim, 13);
        label(x + 24, y + 88, "2.  Choose Tools > Scripting > VocalRoll > VocalRoll Apply.", dim, 13);
        label(x + 24, y + 114, "3.  Close FL's piano roll. After that, notes go over by themselves.", dim, 13);
        rect(x + 24, by, 200, 32, Color(232, 126, 58), 4);
        label(x + 124, by + 16, "Open FL's piano roll", Color(24, 20, 16), 13, ALIGN_CENTER | ALIGN_MIDDLE);
        rect(x + 236, by, 100, 32, Color(62, 72, 79), 4);
        label(x + 286, by + 16, "Not now", ink, 13, ALIGN_CENTER | ALIGN_MIDDLE);
    }

    void onNanoDisplay() override {
        const float W = getWidth(), H = getHeight(), gt = gridTop(), gb = H - kFoot;
        const Color ink(232, 237, 239), dim(158, 171, 178);
        fontFace(NANOVG_DEJAVU_SANS_TTF);
        rect(0, 0, W, H, Color(38, 46, 51));

        save();
        scissor(kKeys, gt, W - kKeys, gb - gt);
        static const bool black[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
        for (int k = 0; k < 128; ++k) {
            const float y = yOf(k);
            if (y > gb || y + rowH < gt) continue;
            rect(kKeys, y, W - kKeys, rowH - 1, black[k % 12] ? Color(43, 53, 59) : Color(51, 62, 69));
        }
        const float s = float(kSnaps[snap].ticks);
        const float step = s * pxTick >= 7 ? s : 24 * pxTick >= 7 ? 24 : 96 * pxTick >= 7 ? 96 : 384;
        for (float t = std::floor(scrollX / pxTick / step) * step; xOf(int(t)) < W; t += step) {
            const int it = int(t);
            const bool bar = it % 384 == 0, beat = it % 96 == 0;
            rect(std::floor(xOf(it)), gt, 1, gb - gt, bar ? Color(16, 21, 24) : beat ? Color(30, 38, 43) : Color(40, 49, 55));
        }
        static const char* const names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        char b[96];
        if (showGhosts) for (const vr::Note& n : ghostNotes)
            rect(xOf(n.start) + 1, yOf(n.key) + 1, std::max(2.f, n.len * pxTick - 2), rowH - 3, Color(132, 150, 160, 0.45f), 2);
        for (const vr::Note& n : cur()) {
            const float x = xOf(n.start), w = n.len * pxTick, y = yOf(n.key);
            if (x > W || x + w < kKeys || y > gb || y + rowH < gt) continue;
            rect(x + 1, y + 1, std::max(2.f, w - 2), rowH - 3, n.sel ? Color(244, 158, 132) : Color(160, 214, 180), 2);
            rect(x + w - 4, y + 3, 2, rowH - 7, n.sel ? Color(168, 84, 62) : Color(84, 134, 106));
            if (w > 30) {
                const Color c = n.sel ? Color(66, 26, 16) : Color(24, 44, 34);
                save();
                intersectScissor(x, y, w - 4, rowH);
                words(x + 6, y + rowH / 2, n.lyric, voice.missing.count(n.lyric) ? Color(176, 24, 24) : c, 13);
                std::snprintf(b, sizeof b, "%s%d", names[n.key % 12], n.key / 12);
                if (w > 90) label(x + w - 9, y + rowH / 2, b, c, 10, ALIGN_RIGHT | ALIGN_MIDDLE);
                restore();
            }
        }
        if (drag == Scrub) {
            const float lx = float(std::max(mouseX, double(kKeys)));
            beginPath();
            this->UI::rect(lx - 9, gt, 18, gb - gt);
            fillPaint(boxGradient(lx - 1, gt - 40, 2, gb - gt + 80, 1, 16, Color(110, 224, 150, 0.55f), Color(110, 224, 150, 0.f)));
            fill();
            rect(lx - 1, gt, 2, gb - gt, Color(170, 240, 190));
            if (showGhosts) for (const vr::Note& n : ghostNotes) if (scrubTick >= n.start && scrubTick < n.start + n.len) outline(n);
            for (const vr::Note& n : scrubbed) outline(n);
        }
        if (drag == Marquee && moved) {
            const float x0 = float(std::min(downX, mouseX)), y0 = float(std::min(downY, mouseY));
            rect(x0, y0, float(std::abs(mouseX - downX)), float(std::abs(mouseY - downY)), Color(244, 158, 132, 0.18f));
        }
        if (editing >= 0 && editing < int(cur().size())) {
            const vr::Note& n = cur()[editing];
            const float x = xOf(n.start), y = yOf(n.key) - 4, w = std::max(130.f, n.len * pxTick);
            rect(x, y, w, rowH + 8, Color(250, 252, 252), 3);
            const bool caret = fresh || std::fmod(now(), 1.) < 0.6;
            words(x + 7, y + rowH / 2 + 4, fresh ? typed : typed + (caret ? "|" : ""), fresh ? Color(130, 140, 146) : Color(20, 26, 30), 14);
        }
        if (playPos < 0 && seekMark >= 0) rect(xOf(seekMark), gt, 1, gb - gt, Color(232, 126, 58, 0.7f));
        if (playPos >= 0) rect(xOf(int(playPos)), gt, 2, gb - gt, Color(232, 126, 58));
        restore();

        save();
        scissor(kKeys, kTop, W - kKeys, kBar + kRuler);
        rect(kKeys, kTop, W - kKeys, kBar + kRuler, Color(30, 37, 41));
        const int every = 384 * pxTick >= 40 ? 1 : 4;
        for (int bar = std::max(0, tickAt(kKeys) / 384 / every * every); xOf(bar * 384) < W; bar += every) {
            std::snprintf(b, sizeof b, "%d", bar + 1);
            label(xOf(bar * 384) + 5, kTop + kBar + kRuler / 2, b, dim, 12);
        }
        if (playPos >= 0 || seekMark >= 0) { // FL's little triangle
            const float x = xOf(playPos >= 0 ? int(playPos) : seekMark);
            beginPath();
            moveTo(x - 6, gt - 9); lineTo(x + 6, gt - 9); lineTo(x, gt - 1); closePath();
            fillColor(Color(232, 126, 58));
            fill();
        }
        restore();

        const int hoverKey = mouseY >= gt && mouseY < gb ? keyAt(mouseY) : -1;
        save();
        scissor(0, gt, kKeys, gb - gt);
        for (int k = 0; k < 128; ++k) {
            const float y = yOf(k);
            if (y > gb || y + rowH < gt) continue;
            const bool bl = black[k % 12];
            const bool hover = k == previewKey || (drag == Scrub ? std::any_of(scrubbed.begin(), scrubbed.end(),
                [k](const vr::Note& n) { return n.key == k; }) : k == hoverKey);
            rect(0, y, kKeys - 1, rowH - 1, hover ? Color(232, 126, 58) : bl ? Color(32, 36, 39) : Color(214, 219, 221));
            if (k % 12 == 0) { // FL calls MIDI 60 "C5"
                std::snprintf(b, sizeof b, "C%d", k / 12);
                label(kKeys - 8, y + rowH / 2, b, Color(50, 58, 63), 11, ALIGN_RIGHT | ALIGN_MIDDLE);
            }
        }
        restore();

        const Handle hh = handleH(), hv = handleV();
        const Color handle(92, 106, 114), handleHot(134, 150, 158);
        rect(hh.from + 1, kTop + 3, hh.size - 2, kBar - 6, drag == ScrollH || (mouseY >= kTop && mouseY < kTop + kBar) ? handleHot : handle, 4);
        rect(W - kBar, gt, kBar, gb - gt, Color(30, 37, 41));
        rect(W - kBar + 3, hv.from + 1, kBar - 6, hv.size - 2, drag == ScrollV || (mouseX >= W - kBar && mouseY >= gt && mouseY < gb) ? handleHot : handle, 4);
        rect(0, 0, W, kTop, Color(48, 57, 63));
        button(bSend, "Send to FL", false, true);
        button(bAuto, autoSend ? "Auto: on" : "Auto: off", autoSend);
        button(bFl, phase == Arming ? "Cancel" : "Connect to FL", phase == Arming);
        static const char* const tools[6] = {"Draw", "Paint", "Erase", "Slice", "Select", "Play"};
        for (int i = 0; i < 6; ++i) button(toolButton(i), tools[i], tool == i);
        button(bGhosts, showGhosts ? "Ghosts: on" : "Ghosts: off", showGhosts);
        std::snprintf(b, sizeof b, "Snap: %s", kSnaps[snap].name);
        button(bSnap, b, false);
        button(bVoice, (voice.folder.empty() ? std::string("Choose voicebank...") : "Voice: " + voice.name).c_str(), !voice.folder.empty(), voice.folder.empty(), 42);
        button(bOpen, "Open song...", false, false, 42);
        button(bUst, "Save .ust", false, false, 42);
        button(bVsqx, "Save .vsqx", false, false, 42);
        button(bVibrato, voice.vibrato ? "Vibrato: on" : "Vibrato: off", voice.vibrato, false, 42);
        button(bGet, "Get from FL", false, strangers > 0 && !unsent(), 42);
        save();
        scissor(756, 42, W - 756, 28);
        words(W - 14, 56, voiceLine(), !voice.error.empty() || !voice.missing.empty() ? Color(244, 170, 110) : dim, 12, ALIGN_RIGHT | ALIGN_MIDDLE);
        restore();
        std::snprintf(b, sizeof b, "Pattern %d", pattern);
        label(W - 14, 22, b, ink, 14, ALIGN_RIGHT | ALIGN_MIDDLE);

        rect(0, gb, W, kFoot, Color(30, 37, 41));
        const bool notYet = phase == Idle && !warn && unsent();
        const bool foreign = strangers > 0 && phase == Idle && !warn && !unsent();
        label(12, gb + kFoot / 2, foreign ? "FL's pattern has notes that aren't in VocalRoll. Press \"Get from FL\"." : !notYet ? status.c_str() : armed ? "Not in the pattern yet."
              : "Not in the pattern yet. Press \"Connect to FL\" first.",
              warn || notYet || foreign ? Color(244, 170, 110) : dim, 12);
        const bool offer = update.state == vr::Updater::Available || update.state == vr::Updater::Ready;
        rect(updateX(), gb, W - updateX(), kFoot, offer ? Color(232, 126, 58) : Color(30, 37, 41));
        label(updateX() + 95, gb + kFoot / 2, updateText().c_str(), offer ? Color(24, 20, 16) : dim, 12, ALIGN_CENTER | ALIGN_MIDDLE);
        if (listOpen()) drawList();
        if (card) drawCard();
    }
    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(VocalRollUI)
};
bool VocalRollUI::armed = false, VocalRollUI::arming = false, VocalRollUI::cardClosed = false, VocalRollUI::autoSend = true;
vr::Notes VocalRollUI::clipboard;

UI* createUI() { return new VocalRollUI(); }

END_NAMESPACE_DISTRHO
