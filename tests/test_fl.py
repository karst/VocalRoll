"""Runs the FL-side scripts against a small imitation of FL Studio."""
import pathlib, subprocess, sys, types, unittest
ROOT = pathlib.Path(__file__).resolve().parent.parent

class FL:
    """One piano roll window, some channels, one selected pattern."""
    def __init__(self):
        self.visible, self.focused = False, None
        self.sel, self.roll_ch, self.pattern = 0, 0, 1
        self.names = ["Drums", "Lead vox", "Bass"]
        self.kinds = ["FPC", "VocalRoll", "Sytrus"]
        self.params = {1: {"filler": 0.0, "VR Request": 0.0, "VR Ready": 0.0, "VR Pattern": 1/999}}
        self.editor = set(); self.stuck_title = None; self.log = []
    def modules(self):
        m = {n: types.ModuleType(n) for n in ("channels", "patterns", "plugins", "ui", "general", "transport", "device")}
        m["device"].getName = lambda: "VocalRoll"
        c, p, u = m["channels"], m["plugins"], m["ui"]
        m["general"].getRecPPQ = lambda: 480
        m["transport"].setSongPos = lambda pos, mode: self.log.append((pos, mode))
        c.channelCount = lambda g: len(self.names)
        c.selectedChannel = lambda none, off, g: self.sel
        c.getChannelName = lambda i, g: self.names[i]
        c.selectOneChannel = lambda i, g: setattr(self, "sel", i)
        def show_editor(i, v, g):
            open_ = (i not in self.editor) if v == -1 else bool(v)
            (self.editor.add if open_ else self.editor.discard)(i)
        c.showEditor = show_editor
        c.focusEditor = lambda i, g: setattr(self, "focused", i)
        m["patterns"].patternNumber = lambda: self.pattern
        p.isValid = lambda i, s, g: True
        p.getPluginName = lambda i, s, user, g: self.kinds[i]
        p.getParamCount = lambda i, s, g: len(self.params.get(i, {}))
        p.getParamName = lambda k, i, s, g: list(self.params[i])[k]
        p.getParamValue = lambda k, i, s, g: list(self.params[i].values())[k]
        def setp(v, k, i, s, pick, g): self.params[i][list(self.params[i])[k]] = v
        p.setParamValue = setp
        u.getVisible = lambda w: self.visible
        def show(w):
            if not self.visible: self.roll_ch = self.sel
            self.visible = True
        u.showWindow = show
        u.hideWindow = lambda w: setattr(self, "visible", False)
        u.setHintMsg = lambda s: None
        u.setFocused = lambda w: setattr(self, "focused", "roll")
        u.getFocusedFormCaption = lambda: (self.stuck_title or "Piano roll - " + self.names[self.roll_ch]) if self.focused == "roll" else ""
        return m

class HelperTest(unittest.TestCase):
    def setUp(self):
        self.fl = FL(); sys.modules.update(self.fl.modules())
        ns = {"__name__": "device"}
        exec((ROOT / "fl/device_VocalRoll.py").read_text(), ns)
        self.h, self.t = ns["helper"], 100.0
    def tick(self, secs=0.02):
        end = self.t + secs
        while self.t < end: self.t += 0.02; self.h.idle(self.t)
    def req(self, v): self.fl.params[1]["VR Request"] = v / 3
    def par(self, n, top=3): return round(self.fl.params[1][n] * top)

    def test_vocal_channel_swaps_window(self):
        self.fl.sel = 1; self.fl.visible = True; self.tick()
        self.assertFalse(self.fl.visible); self.assertIn(1, self.fl.editor)
    def test_piano_roll_button_toggles(self):
        self.fl.sel = 1
        for want_open in (True, False, True):
            self.fl.visible = True; self.tick(0.5)
            self.assertEqual((1 in self.fl.editor, self.fl.visible), (want_open, False))
    def test_slow_closing_roll_does_not_toggle_twice(self):
        self.fl.sel = 1; self.fl.visible = True; self.tick(); self.fl.visible = True; self.tick(0.1)
        self.assertIn(1, self.fl.editor)
    def test_selecting_vocal_channel_with_roll_open_never_closes(self):
        self.fl.editor.add(1); self.fl.sel = 2; self.fl.visible = True; self.tick(0.5)
        self.fl.sel = 1; self.tick(0.5); self.assertIn(1, self.fl.editor)
    def test_other_channels_keep_fl_piano_roll(self):
        self.fl.sel = 2; self.fl.visible = True; self.tick(2)
        self.assertTrue(self.fl.visible); self.assertEqual(self.fl.editor, set())
    def test_pattern_number_reaches_plugin(self):
        for n in (1, 2, 57, 998, 999):
            self.fl.pattern = n; self.tick(); self.assertEqual(self.par("VR Pattern", 999), n)
    def test_send_targets_right_channel_even_if_roll_open_elsewhere(self):
        self.fl.sel = 2; self.fl.visible = True; self.fl.roll_ch = 2; self.tick()
        self.req(1); self.tick(0.3)
        self.assertEqual((self.par("VR Ready"), self.fl.roll_ch, self.fl.focused), (1, 1, "roll"))
        self.tick(0.8)
        self.assertFalse(self.fl.visible)
        self.assertEqual((self.par("VR Request"), self.par("VR Ready")), (0, 0))
    def test_send_refused_when_title_shows_other_channel(self):
        self.fl.stuck_title = "Piano roll - Bass"; self.req(1); self.tick(0.3)
        self.assertEqual(self.par("VR Ready"), 2)
    def test_send_closes_as_soon_as_plugin_is_done(self):
        self.req(1); self.tick(0.2); self.assertTrue(self.fl.visible)
        self.req(0); self.tick(0.03); self.assertFalse(self.fl.visible); self.assertEqual(self.par("VR Ready"), 0)
        self.req(1); self.tick(0.2); self.assertEqual(self.par("VR Ready"), 1)
    def test_seek(self):
        self.fl.params[1]["VR Seek"] = 0.0
        self.setUp_again()
        for tick in (0, 96, 54321):
            self.fl.params[1]["VR Seek"] = (tick + 1) / 1000000; self.tick()
            self.assertEqual(self.fl.log[-1], (tick * 5, 2)); self.assertEqual(self.fl.params[1]["VR Seek"], 0)
        self.tick(1); self.assertEqual(len(self.fl.log), 3)
    def setUp_again(self): self.h.links = {}; self.h.scan_at = 0
    def test_titles_that_name_no_channel_are_fine(self):
        for title in ("Piano roll", "Piano roll - ", "Piano roll - Note velocity", "VocalRoll (Master)"):
            self.fl.stuck_title = title; self.req(1); self.tick(0.3)
            self.assertEqual(self.par("VR Ready"), 1, title); self.tick(1)
    def test_send_ends_by_itself(self):
        self.req(1); self.tick(1)
        self.assertEqual((self.par("VR Request"), self.fl.visible), (0, False))
    def test_open_fl_roll_stays_until_closed(self):
        self.fl.sel = 1; self.req(2); self.tick(3); self.assertTrue(self.fl.visible)
        self.fl.visible = False; self.tick(); self.assertEqual(self.par("VR Request"), 0)
    def test_channel_deleted_during_send(self):
        self.req(1); self.tick(0.1); self.fl.kinds[1] = "Sytrus"; self.tick(2)
        self.assertEqual(self.h.mode, 0)

class TwoPortsTest(unittest.TestCase):
    """The helper on loopMIDI rests while the one on VocalRoll's own port runs."""
    def setUp(self):
        self.fl = FL(); self.fl.params[1]["VR Helper"] = 0.0; self.t = 100.0
        self.own, self.old = self.load("VocalRoll"), self.load("loopMIDI Port")
    def load(self, port):
        sys.modules.update(self.fl.modules()); sys.modules["device"].getName = lambda: port
        ns = {"__name__": "device"}
        exec((ROOT / "fl/device_VocalRoll.py").read_text(), ns)
        ns["OnInit"]()
        return ns["helper"]
    def tick(self, secs, *helpers):
        end = self.t + secs
        while self.t < end:
            self.t += 0.02
            for h in helpers: h.idle(self.t)
    def works(self, *helpers):
        self.fl.params[1]["VR Request"] = 1/3; shown = []
        for h in helpers:
            orig = h.start
            def start(*a, h=h, orig=orig): shown.append(h); orig(*a)
            h.start = start
        self.tick(0.3, *helpers)
        ready = round(self.fl.params[1]["VR Ready"] * 3)
        self.fl.params[1]["VR Request"] = 0.0; self.tick(0.3, *helpers)
        return ready, shown
    def test_old_port_alone_still_works(self):
        self.tick(3, self.old); self.assertEqual(self.works(self.old), (1, [self.old]))
    def test_only_own_port_acts_when_both_exist(self):
        self.tick(3, self.own, self.old); self.assertEqual(self.works(self.own, self.old), (1, [self.own]))
    def test_old_port_first_in_line(self):
        self.tick(3, self.old, self.own); self.assertEqual(self.works(self.old, self.own), (1, [self.own]))
    def test_old_port_takes_over_when_own_port_goes(self):
        self.tick(3, self.old, self.own); self.tick(15, self.old)
        self.assertEqual(self.works(self.old), (1, [self.old]))
    def test_own_port_appearing_later_takes_over(self):
        self.tick(8, self.old); self.tick(15, self.old, self.own)
        self.assertEqual(self.works(self.old, self.own), (1, [self.own]))
    def test_answer_saved_in_a_project_does_not_stop_the_old_port(self):
        self.fl.params[1]["VR Helper"] = 1/3; self.tick(3, self.old)
        self.assertEqual(self.works(self.old), (1, [self.old]))
    def test_own_port_alone_never_touches_the_parameter(self):
        self.tick(20, self.own); self.assertEqual(self.fl.params[1]["VR Helper"], 0.0)

class ReadTest(unittest.TestCase):
    def test_read_script_puts_notes_in_the_title(self):
        src = subprocess.check_output(["/tmp/model_test", "read", "read"], text=True)
        N = types.SimpleNamespace; notes = [N(time=0, length=960, number=60, velocity=10/128), N(time=960, length=480, number=62, velocity=0.8)]
        titles = []
        class Dialog:
            def __init__(self, title, text): titles.append(title)
            def Execute(self): return False
        flp = types.ModuleType("flpianoroll"); flp.ScriptDialog = Dialog
        flp.score = N(PPQ=960, noteCount=2, getNote=lambda i: notes[i])
        sys.modules["flpianoroll"] = flp; exec(compile(src, "s", "exec"), {})
        self.assertEqual(titles, ["VRDATA 960 2 0,960,60,10 960,480,62,102 END"])

class ScriptTest(unittest.TestCase):
    def run_script(self, existing, ppq=96, arg=""):
        src = subprocess.check_output(["/tmp/model_test", arg], text=True)
        flp = types.ModuleType("flpianoroll")
        class Note: pass
        class Score:
            PPQ = ppq
            def __init__(s): s.notes = []
            noteCount = property(lambda s: len(s.notes))
            def getNote(s, i): return s.notes[i]
            def addNote(s, n): s.notes.append(n)
            def clearNotes(s, all=False): s.notes.clear()
        flp.Note, flp.score = Note, Score()
        msgs = []; flp.Utils = types.SimpleNamespace(ShowMessage=msgs.append)
        for t in existing:
            n = Note(); n.time, n.length, n.number = t; flp.score.addNote(n)
        sys.modules["flpianoroll"] = flp
        exec(compile(src, "s", "exec"), {"__name__": "s"})
        return [(n.time, n.length, n.number) for n in flp.score.notes], msgs
    def test_empty_pattern(self): self.assertEqual(self.run_script([]), ([(0,96,60),(96,48,62)], []))
    def test_scales_to_project_ppq(self): self.assertEqual(self.run_script([], 960)[0], [(0,960,60),(960,480,62)])
    def test_replaces_own_notes(self): self.assertEqual(len(self.run_script([(10,10,50)])[0]), 2)
    def test_connecting_run_confirms(self):
        self.assertEqual(self.run_script([], arg="connect")[1], ["VocalRoll is connected. Close this piano roll to go back."])
    def test_never_erases_foreign_notes(self):
        notes, msgs = self.run_script([(0,96,60),(5,5,40)])
        self.assertEqual(notes, [(0,96,60),(5,5,40)]); self.assertEqual(len(msgs), 1)
unittest.main()
