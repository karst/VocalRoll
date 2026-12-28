# name=VocalRoll Helper
# supportedDevices=VocalRoll,loopMIDI Port
"""Opens the VocalRoll plugin instead of FL's piano roll.

FL runs OnIdle() many times a second. Only channels that hold the VocalRoll
plugin are touched; every other channel keeps FL's own piano roll. Scripts
can't open files or sockets, so this talks to the plugin through three plugin
parameters (see DistrhoPluginInfo.h).
"""
import time

import channels
import general
import patterns
import plugins
import transport
import ui

PLUGIN = "VocalRoll"
PIANO_ROLL = 3  # midi.widPianoRoll

IDLE, SENDING, BYPASS = 0, 1, 2
SETTLE = 0.08      # seconds for the piano roll to appear and take focus
PRESS_TIME = 0.8   # longest wait for the plugin to say it pressed the shortcut
OPEN_LIMIT = 1.0   # how long to wait for a piano roll we asked FL to show


class Link:
    """The three parameters of one VocalRoll channel."""
    NAMES = {"VR Request": 3, "VR Ready": 3, "VR Pattern": 999, "VR Seek": 1000000}
    OPTIONAL = {"VR Seek"}  # missing in plugins before 0.7.1

    def __init__(self, ch):
        self.ch = ch
        self.idx = {}
        for i in range(plugins.getParamCount(ch, -1, True)):
            name = plugins.getParamName(i, ch, -1, True)
            if name in self.NAMES and name not in self.idx:
                self.idx[name] = i
                if len(self.idx) == len(self.NAMES):
                    break
        self.ok = set(self.NAMES) - set(self.idx) <= self.OPTIONAL

    def get(self, name):
        v = plugins.getParamValue(self.idx[name], self.ch, -1, True)
        return int(round(v * self.NAMES[name]))

    def set(self, name, value):
        if self.get(name) != value:
            plugins.setParamValue(value / float(self.NAMES[name]),
                                  self.idx[name], self.ch, -1, 0, True)


class Helper:
    def __init__(self):
        self.links = {}
        self.scan_at = 0
        self.mode = IDLE
        self.link = None
        self.since = 0
        self.seen = False
        self.roll_was_open = False
        self.quiet_until = 0

    def rescan(self):
        found = {}
        for ch in range(channels.channelCount(True)):
            if plugins.isValid(ch, -1, True) and \
                    plugins.getPluginName(ch, -1, False, True) == PLUGIN:
                old = self.links.get(ch)
                link = old if old and old.ok else Link(ch)
                if link.ok:
                    found[ch] = link
        self.links = found

    def show_roll(self, link):
        channels.selectOneChannel(link.ch, True)
        # An open piano roll keeps its old channel, so close it first.
        if ui.getVisible(PIANO_ROLL):
            ui.hideWindow(PIANO_ROLL)
        ui.showWindow(PIANO_ROLL)
        ui.setFocused(PIANO_ROLL)

    def show_plugin(self, link):
        if ui.getVisible(PIANO_ROLL):
            ui.hideWindow(PIANO_ROLL)
        channels.showEditor(link.ch, 1, True)
        channels.focusEditor(link.ch, True)

    def start(self, mode, link, now):
        self.mode, self.link, self.since, self.seen = mode, link, now, False
        link.set("VR Ready", 0)
        self.show_roll(link)

    def finish(self):
        link, mode = self.link, self.mode
        self.mode, self.link = IDLE, None
        if mode == BYPASS:
            self.show_plugin(link)
        elif ui.getVisible(PIANO_ROLL):
            ui.hideWindow(PIANO_ROLL)  # VocalRoll itself never went away
        link.set("VR Request", 0)
        link.set("VR Ready", 0)

    def seek(self, link):
        """The user clicked in VocalRoll's bar numbers: play from there."""
        value = link.get("VR Seek") if "VR Seek" in link.idx else 0
        if value:
            tick = (value - 1) * general.getRecPPQ() / 96.0  # the plugin counts 96 per beat
            transport.setSongPos(int(round(tick)), 2)  # 2: SONGLENGTH_ABSTICKS
            link.set("VR Seek", 0)

    def on_right_channel(self, link):
        """False only if FL's title names some other channel.

        Some FL versions report just "Piano roll". That says nothing about the
        channel, and show_roll() has already pointed the piano roll at ours.
        """
        title = ui.getFocusedFormCaption() or ""
        print("VocalRoll: focused window is '%s'" % title)
        prefix, found, rest = title.partition(" - ")
        if not found or "piano roll" not in prefix.lower():
            return True
        ours = channels.getChannelName(link.ch, True)
        others = [channels.getChannelName(i, True)
                  for i in range(channels.channelCount(True)) if i != link.ch]
        return ours in rest or not any(n and n in rest for n in others)

    def idle(self, now):
        if now >= self.scan_at:
            self.scan_at = now + 1.0
            self.rescan()
            if self.link and self.link.ch not in self.links:
                self.mode, self.link = IDLE, None  # channel deleted mid-way

        for link in self.links.values():
            self.seek(link)

        if self.mode == SENDING:
            link = self.link
            if link.get("VR Request") != SENDING or \
                    now - self.since > SETTLE + PRESS_TIME:
                self.finish()
            elif now - self.since > SETTLE and not self.seen:
                self.seen = True
                ui.setFocused(PIANO_ROLL)
                link.set("VR Ready", 1 if self.on_right_channel(link) else 2)
            return

        if self.mode == BYPASS:
            self.seen = self.seen or ui.getVisible(PIANO_ROLL)
            ui.setHintMsg("Tools > Scripting > VocalRoll > VocalRoll Apply, then close")
            closed = not ui.getVisible(PIANO_ROLL) and \
                (self.seen or now - self.since > OPEN_LIMIT)
            if closed or self.link.get("VR Request") != BYPASS:
                self.finish()
            return

        pattern = patterns.patternNumber()
        for link in self.links.values():
            link.set("VR Pattern", pattern)
            request = link.get("VR Request")
            if request in (SENDING, BYPASS):
                self.start(request, link, now)
                return

        roll_open = ui.getVisible(PIANO_ROLL)
        link = self.links.get(channels.selectedChannel(True, 0, True)) if roll_open else None
        if link:
            ui.hideWindow(PIANO_ROLL)
            if now >= self.quiet_until:
                self.quiet_until = now + 0.25  # FL may take a moment to close it
                if self.roll_was_open:
                    # It was open for another channel and this one got selected.
                    channels.showEditor(link.ch, 1, True)
                else:
                    # F7 or the piano roll button: open VocalRoll, or close it.
                    channels.showEditor(link.ch, -1, True)
            roll_open = False
        self.roll_was_open = roll_open


helper = Helper()


def OnInit():
    helper.__init__()
    print("VocalRoll Helper is running")


def OnIdle():
    helper.idle(time.time())
