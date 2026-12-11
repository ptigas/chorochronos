# Chorochronos - Live control-surface script.
#
# Links Live's mixer to the spatialiser: for every track that holds a
# "Chorochronos Source" device it sends the track's fader (dB) and whether it
# is audible (mute / solo, group tracks included) to Chorochronos Room over
# OSC (/choro/mix <name> <dB> <audible>, 127.0.0.1:9000, ~10x per second).
# Those tracks are switched to output "Sends Only": the Room renders them, and
# Live's meter on each track shows that source's level.
#
# Install: copy this folder to ~/Music/Ableton/User Library/Remote Scripts/,
# restart Live, then Settings > Link, Tempo & MIDI > Control Surface: Chorochronos.

from __future__ import absolute_import

import socket
import struct

from _Framework.ControlSurface import ControlSurface

HOST, PORT = "127.0.0.1", 9000
SOURCE_NAMES = ("chorochronos source", "chorochronos scatter", "chorochronos ring", "chorochronos drift",
                "chorochronos ricochet", "chorochronos swarm", "chorochronos spectral")
LEGACY_NAME = "ars spatial"   # the earlier combined plugin: a Source when its Role is Source


def _pad(b):
    return b + b"\0" * (4 - len(b) % 4)


def _osc(address, name, db, audible):
    return (_pad(address.encode("utf-8")) + _pad(b",sfi")
            + _pad(name.encode("utf-8")) + struct.pack(">f", db) + struct.pack(">i", 1 if audible else 0))


def _db(param):
    try:
        s = param.str_for_value(param.value).replace("dB", "").strip()
        return -70.0 if "inf" in s else float(s)
    except Exception:
        return 0.0


def _is_source(device):
    names = ((device.name or "") + " " + (getattr(device, "class_display_name", "") or "")).lower()
    if any(n in names for n in SOURCE_NAMES):
        return True
    if LEGACY_NAME not in names:
        return False
    for p in device.parameters:
        if p.name == "Role":
            return p.value < 0.5 * (p.min + p.max)
    return True


class Chorochronos(ControlSurface):
    def __init__(self, c_instance):
        ControlSurface.__init__(self, c_instance)
        self._sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self._routed = set()
        self.log_message("Chorochronos: mixer link to Chorochronos Room on udp %d" % PORT)
        self.show_message("Chorochronos: Live mixer -> Chorochronos Room")

    def disconnect(self):
        try:
            self._sock.close()
        except Exception:
            pass
        ControlSurface.disconnect(self)

    def _sources(self):
        for is_return, tracks in ((False, self.song().tracks), (True, self.song().return_tracks)):
            for t in tracks:
                try:
                    if any(_is_source(d) for d in t.devices):
                        yield t, is_return
                except Exception:
                    pass

    def _route(self, t):
        key = id(t) if not hasattr(t, "_live_ptr") else t._live_ptr
        if key in self._routed:
            return
        self._routed.add(key)
        try:
            if t.output_routing_type.display_name == "Sends Only":
                return
            for r in t.available_output_routing_types:
                if r.display_name == "Sends Only":
                    t.output_routing_type = r
                    self.log_message("Chorochronos: '%s' -> Sends Only" % t.name)
                    return
        except Exception as e:
            self.log_message("Chorochronos: routing failed for '%s': %s" % (t.name, e))

    def update_display(self):
        ControlSurface.update_display(self)
        try:
            for t, is_return in self._sources():
                if not is_return:   # returns can't go to "Sends Only"; Scatter / Ring keep them silent themselves
                    self._route(t)
                db = _db(t.mixer_device.volume)
                audible = not t.mute and not getattr(t, "muted_via_solo", False)
                g = t.group_track if getattr(t, "is_grouped", False) else None
                while g is not None:          # group faders / mutes still apply
                    db += _db(g.mixer_device.volume)
                    audible = audible and not g.mute and not getattr(g, "muted_via_solo", False)
                    g = g.group_track if g.is_grouped else None
                self._sock.sendto(_osc("/choro/mix", t.name, max(db, -70.0), audible), (HOST, PORT))
        except Exception as e:
            self.log_message("Chorochronos: %s" % e)


def create_instance(c_instance):
    return Chorochronos(c_instance)
