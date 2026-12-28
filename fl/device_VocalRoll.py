# name=VocalRoll Helper
# supportedDevices=VocalRoll,loopMIDI Port
"""Opens the VocalRoll plugin instead of FL's piano roll.

FL runs OnIdle() many times a second. Only channels that hold the VocalRoll
plugin are touched; every other channel keeps FL's own piano roll. Scripts
can't open files or sockets, so this talks to the plugin through plugin
parameters (see DistrhoPluginInfo.h).

FL only runs a script that is attached to a MIDI port. No MIDI goes through it.
VocalRoll makes a port called "VocalRoll" with Windows' own MIDI service
(plugin/Port.hpp). Older Windows versions need loopMIDI for that.
"""
import time

import channels
import device
import general
import patterns
import plugins
import transport
import ui

PLUGIN = "VocalRoll"
OWN_PORT = "VocalRoll"
PIANO_ROLL = 3  # midi.widPianoRoll

IDLE, SENDING, BYPASS = 0, 1, 2
SETTLE = 0.08      # seconds for the piano roll to appear and take focus
PRESS_TIME = 0.8   # longest wait for the plugin to say it pressed the shortcut
OPEN_LIMIT = 1.0   # how long to wait for a piano roll we asked FL to show
ANSWER_TIME = 0.5  # how long the helper on VocalRoll's own port gets to answer
ASK_AGAIN = 10.0   # how often to check that it is still there

HERE, ANYONE = 1, 2  # values of VR Helper


class Link:
    """The three parameters of one VocalRoll channel."""
    NAMES = {"VR Request": 3, "VR Ready": 3, "VR Pattern": 999, "VR Seek": 1000000,
             "VR Helper": 3}
    OPTIONAL = {"VR Seek", "VR Helper"}  # missing in older plugins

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
        self.own_port = True
        self.resting = False
        self.asked = None

    def rescan(self):
        found = {}
        for ch in range(channels.channelCount(True)):
            if plugins.isValid(ch, -1, True) and \
                    plugins.getPluginName(ch, -1, False, True) == PLUGIN:
                old = self.links.get(ch)
                link = old if old and old.ok else Link(ch)
                if link.ok:
                    found[ch] = link
                    if link is not old:
                        self.asked = None  # a new channel can hold an old answer
        self.links = found

    def rests(self, now):
        """True if the helper on VocalRoll's own port does the work.

        With loopMIDI also installed, FL runs this script once per port. The
        one on another port asks through VR Helper whether the own port's is
        there, and does nothing while that keeps answering.
        """
        links = [l for l in self.links.values() if "VR Helper" in l.idx]
        if self.own_port:
            for link in links:
                if link.get("VR Helper") == ANYONE:
                    link.set("VR Helper", HERE)
            return False
        if self.asked is None or (self.resting and now - self.asked > ASK_AGAIN):
            self.asked = now
            for link in links:
                link.set("VR Helper", ANYONE)
        elif now - self.asked > ANSWER_TIME:
            self.resting = any(l.get("VR Helper") == HERE for l in links)
        return self.resting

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

        if self.rests(now) and self.mode == IDLE:
            return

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
    helper.own_port = device.getName() == OWN_PORT
    print("VocalRoll Helper is running on " + device.getName())


def OnIdle():
    helper.idle(time.time())
