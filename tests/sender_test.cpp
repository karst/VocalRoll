#include "../plugin/Sender.hpp"
#include <cassert>
#include <cstdio>
using namespace vr;
static void settle(Sender& s) { while (s.isBusy()) sleepMs(5); sleepMs(40); }
int main() {
    {   // the window is gone after begin(); the send must still finish
        Sender s;
        assert(s.canBegin());
        s.begin(2, {{0, 96, 60}});
        assert(!s.canBegin());
        sleepMs(100); s.helperSays(1); settle(s);
        assert(s.takeResult() == Sender::Sent && s.getSent()[2].size() == 1);
        assert(!s.canBegin());           // helper is still closing the piano roll
        s.helperSays(0); assert(s.canBegin());
        s.begin(2, {}); s.helperSays(2); settle(s);
        assert(s.takeResult() == Sender::WrongChannel && s.getSent()[2].size() == 1);
        s.helperSays(0); s.begin(2, {}); settle(s);
        assert(s.takeResult() == Sender::NoAnswer && s.getSent()[2].size() == 1);
    }
    {   // reading a pattern back
        const auto title = [](const char* t) { FILE* f = std::fopen("/tmp/vr-title", "w"); std::fputs(t, f); std::fclose(f); };
        Sender s; title("VRDATA 96 1 96,48,60,10 END");
        s.begin(4, {}, true); s.helperSays(1); settle(s);
        assert(s.takeResult() == Sender::Read && s.takeNotes().size() == 1 && s.takeNotes()[0].start == 1 && s.getSent().empty());
        s.helperSays(0); title("VRDATA 96 2 96,48,60,10"); s.begin(4, {}, true); s.helperSays(1); settle(s);
        assert(s.takeResult() == Sender::NothingRead && s.takeNotes().empty());
    }
    {   // ghosts come from the other instances only, and vanish with them
        Sender a; a.share({{1, {{0, 96, 60}}}});
        { Sender b; b.share({{1, {{0, 96, 72}}}, {2, {{0, 96, 80}}}});
          int on = 0, off = 0; auto play = [&](Sender& s) { on = off = 0; s.playRemote([&](int k, int) { on = k; }, [&](int k) { off = k; }); };
          a.scrubGhosts(1, 50); play(b); assert(on == 72 && !off); play(b); assert(!on && !off); play(a); assert(!on);
          a.scrubGhosts(1, 96); play(b); assert(off == 72 && !on);
          a.scrubGhosts(1, 0); play(b); a.scrubGhosts(1, -1); play(b); assert(off == 72);
          assert(a.ghosts(1).size() == 1 && a.ghosts(1)[0].key == 72 && b.ghosts(1)[0].key == 60 && b.ghosts(2).empty()); }
        assert(a.ghosts(1).empty());
    }
    { Sender s; s.begin(1, {}); }        // removing the plugin mid-send must not hang
    puts("sender ok");
}
