"""Exercise the installed addon with a deliberately slow launcher."""
import os
from pathlib import Path
import subprocess
import time

from gi.repository import Gio, GLib

conn = Gio.bus_get_sync(Gio.BusType.SESSION, None)
service = "org.fcitx.Fcitx5"
iface = "org.fcitx.Fcitx.InputContext1"
path, _ = conn.call_sync(
    service, "/org/freedesktop/portal/inputmethod", "org.fcitx.Fcitx.InputMethod1",
    "CreateInputContext", GLib.Variant("(a(ss))", ([("program", "gimex-test")],)),
    None, 0, 5000, None,
).unpack()
events = []


def action(method, args=None):
    return conn.call_sync(service, path, iface, method, args, None, 0, 5000, None).unpack()


def signal(conn, sender, path, iface, name, args, data):
    events.append((name, args.unpack()))


def press(key):
    return action("ProcessKeyEvent", GLib.Variant("(uuubu)", (key, 0, 0, False, 0)))[0]


def wait_event(predicate):
    deadline = time.monotonic() + 20
    while not predicate():
        assert time.monotonic() < deadline, events
        GLib.MainContext.default().iteration(False)
        time.sleep(.005)


conn.signal_subscribe(None, iface, None, path, None, 0, signal, None)
action("SetCapability", GLib.Variant("(t)", (18,)))  # Preedit | FormattedPreedit
action("FocusIn")
subprocess.run(["fcitx5-remote", "-s", "gimex"], check=True)
assert press(ord("a"))
action("FocusOut")
action("FocusIn")
start = time.monotonic()
for key in [*map(ord, "nihongo"), 0xffc4, 0xff0d]:  # F7, Return
    assert press(key)
assert time.monotonic() - start < 0.9, "keys blocked on the one-second launcher delay"
wait_event(lambda: ("CommitString", ("ニホンゴ",)) in events)
preedits = [args[0][0][0] for name, args in events
            if name == "UpdateFormattedPreedit" and args[0]]
assert "にほんご" in preedits and "あ" not in preedits, preedits
action("SetCapability", GLib.Variant("(t)", (8,)))  # Password
assert not press(ord("a"))
action("SetCapability", GLib.Variant("(t)", (18,)))
failure = Path(os.environ["GIMEX_LAUNCHER"] + ".fail")
failure.touch()
assert press(ord("x"))
wait_event(lambda: any(name == "ForwardKey" and args[0] == ord("x") for name, args in events))
failure.unlink()
for key in [ord("i"), 0xff0d]:
    assert press(key)
wait_event(lambda: ("CommitString", ("い",)) in events)
action("DestroyIC")
print("OK", preedits)
