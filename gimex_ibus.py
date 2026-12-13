"""IBus candidate window and application text input backed by gimex."""

import os
import socket
import subprocess
from collections import deque
from pathlib import Path


def run(prefix):
    try:
        import gi

        gi.require_version("IBus", "1.0")
        from gi.repository import GLib, IBus
    except (ImportError, ValueError) as error:
        raise RuntimeError("IBus requires python3-gi and gir1.2-ibus-1.0") from error

    IBus.init()
    launcher = Path(__file__).resolve().with_name("gimex")
    engine_name = "gimex"

    # KeyEvent.SpecialKey values used by the Windows Converter.
    special = {
        IBus.KEY_space: 4, IBus.KEY_Return: 5, IBus.KEY_KP_Enter: 5,
        IBus.KEY_Left: 6, IBus.KEY_Right: 7, IBus.KEY_Up: 8, IBus.KEY_Down: 9,
        IBus.KEY_Escape: 10, IBus.KEY_Delete: 11, IBus.KEY_BackSpace: 12,
        IBus.KEY_Henkan: 13, IBus.KEY_Muhenkan: 14, IBus.KEY_Hiragana: 15,
        IBus.KEY_Home: 16, IBus.KEY_End: 17, IBus.KEY_Tab: 18,
        IBus.KEY_ISO_Left_Tab: 18, IBus.KEY_Page_Up: 31, IBus.KEY_Page_Down: 32,
        **{IBus.KEY_F1 + i: 19 + i for i in range(12)},
    }
    shift = IBus.ModifierType.SHIFT_MASK
    bypass = (IBus.ModifierType.RELEASE_MASK | IBus.ModifierType.CONTROL_MASK |
              IBus.ModifierType.MOD1_MASK | IBus.ModifierType.SUPER_MASK |
              IBus.ModifierType.META_MASK | IBus.ModifierType.HYPER_MASK)

    class Engine(IBus.Engine):
        def __init__(self, **kwargs):
            super().__init__(**kwargs)
            self.channel = None
            self.watch = self.timer = 0
            self.pending = deque()
            self.private = self.direct = False
            self.lookup = IBus.LookupTable.new(9, 0, True, True)
            self.ids = []
            self.focus = -1
            self.composing = False

        def start(self):
            parent, child = socket.socketpair()
            self.channel = parent
            with child:
                process = subprocess.Popen(
                    [str(launcher), "session", "--prefix", str(prefix)],
                    stdin=child, stdout=child,
                )

            def reap(pid, status):
                process.returncode = os.waitstatus_to_exitcode(status)

            GLib.child_watch_add(process.pid, reap)
            parent.setblocking(False)
            self.buffer = bytearray()
            self.ready = self.busy = False
            self.watch = GLib.io_add_watch(
                parent.fileno(), GLib.PRIORITY_DEFAULT,
                GLib.IO_IN | GLib.IO_HUP | GLib.IO_ERR, self.receive,
            )
            self.arm_timeout(15000)
            self.update_auxiliary_text(IBus.Text.new_from_string("日本語入力を起動中…"), True)

        def arm_timeout(self, milliseconds):
            if self.timer:
                GLib.source_remove(self.timer)
            self.timer = GLib.timeout_add(milliseconds, self.timeout) if milliseconds else 0

        def timeout(self):
            self.timer = 0
            self.failed()
            return False

        def do_reset(self):
            self.arm_timeout(0)
            if self.watch:
                GLib.source_remove(self.watch)
                self.watch = 0
            if self.channel:
                self.channel.close()
                self.channel = None
            self.pending.clear()
            self.ids.clear()
            self.focus = -1
            self.composing = False
            self.hide_lookup_table()
            self.hide_preedit_text()
            self.hide_auxiliary_text()

        do_focus_out = do_disable = do_reset

        def do_destroy(self):
            self.do_reset()
            super().do_destroy()

        def do_set_content_type(self, purpose, hints):
            self.private = (purpose in (IBus.InputPurpose.PASSWORD, IBus.InputPurpose.PIN)
                            or bool(hints & IBus.InputHints.PRIVATE))
            if self.private:
                self.do_reset()

        def failed(self):
            keys = list(self.pending)
            self.do_reset()
            self.update_auxiliary_text(IBus.Text.new_from_string(
                "変換に接続できません。次の入力で再接続します"), True)
            for key in keys:
                if isinstance(key, tuple):
                    self.forward_key_event(*key)

        def enqueue(self, key):
            self.pending.append(key)
            try:
                if not self.channel:
                    self.start()
                if len(self.pending) > 128:
                    self.failed()
                else:
                    self.dispatch()
            except OSError:
                self.failed()

        def dispatch(self):
            if not self.ready or self.busy or not self.pending:
                return
            # Resolve numbers only after the preceding Space/arrow reply.
            key = self.pending[0]
            if isinstance(key, str):
                request = key
            else:
                sym, _, state = key
                index = self.focus // 9 * 9 + sym - IBus.KEY_1
                if (self.focus >= 0 and not state & shift and IBus.KEY_1 <= sym <= IBus.KEY_9
                        and index < len(self.ids)):
                    request = f"select {self.ids[index]}"
                else:
                    code = special.get(sym, sym)
                    request = f"key {3 if sym in special else 1} {code} {4 if state & shift else 0}"
            self.channel.sendall((request + "\n").encode("ascii"))
            self.busy = True
            self.arm_timeout(3000)

        def receive(self, fd, condition):
            try:
                data = self.channel.recv(65536)
                if not data:
                    raise EOFError
                self.buffer.extend(data)
                if len(self.buffer) > 524288:
                    raise ValueError
                if not self.ready and b"\n" in self.buffer:
                    greeting, _, self.buffer = self.buffer.partition(b"\n")
                    if greeting.rstrip() != b"ready":
                        raise ValueError
                    self.ready = True
                    self.arm_timeout(0)
                    self.hide_auxiliary_text()
                    self.dispatch()
                if self.busy and self.buffer.endswith((b"\n.\r\n", b"\n.\n")):
                    rows = self.buffer.decode("ascii").splitlines()
                    self.buffer.clear()
                    self.arm_timeout(0)
                    self.display(rows[:-1])
                    self.busy = False
                    self.dispatch()
                return True
            except (OSError, EOFError, ValueError, IndexError):
                self.watch = 0
                self.failed()
                return False

        def display(self, rows):
            name, consumed, cursor, focus, _ = rows[0].split()
            if name != "state":
                raise ValueError
            self.focus = int(focus)
            self.ids.clear()
            self.lookup.clear()
            text = ""
            commit = ""
            highlights = []
            for row in rows[1:]:
                fields = row.split()
                value = bytes.fromhex(fields[-1]).decode()
                if fields[0] == "segment":
                    if fields[1] == "2":
                        highlights.append((len(text), len(text) + len(value)))
                    text += value
                elif fields[0] == "commit":
                    commit += value
                elif fields[0] == "candidate":
                    self.ids.append(int(fields[1]))
                    self.lookup.append_candidate(IBus.Text.new_from_string(value))
            preedit = IBus.Text.new_from_string(text)
            preedit.append_attribute(IBus.AttrType.UNDERLINE, IBus.AttrUnderline.SINGLE, 0, len(text))
            for begin, end in highlights:
                preedit.append_attribute(IBus.AttrType.UNDERLINE, IBus.AttrUnderline.DOUBLE, begin, end)
            self.composing = bool(text)
            key = self.pending.popleft()
            if commit:
                self.commit_text(IBus.Text.new_from_string(commit))
            self.update_preedit_text(preedit, min(int(cursor), len(text)), bool(text))
            self.lookup.set_cursor_visible(0 <= self.focus < len(self.ids))
            if 0 <= self.focus < len(self.ids):
                self.lookup.set_cursor_pos(self.focus)
            self.update_lookup_table(self.lookup, bool(self.ids))
            if consumed == "0" and not commit and isinstance(key, tuple):
                self.forward_key_event(*key)

        def do_candidate_clicked(self, index, button, state):
            absolute = max(self.focus, 0) // 9 * 9 + index
            if button == 1 and not self.pending and absolute < len(self.ids):
                self.enqueue(f"select {self.ids[absolute]}")

        def navigate(self, code):
            if self.ids:
                self.enqueue(f"key 3 {code} 0")

        def do_page_up(self):
            self.navigate(31)

        def do_page_down(self):
            self.navigate(32)

        def do_cursor_up(self):
            self.navigate(8)

        def do_cursor_down(self):
            self.navigate(9)

        def do_process_key_event(self, keyval, keycode, state):
            if self.private or state & bypass:
                return False
            if keyval == IBus.KEY_Zenkaku_Hankaku:
                self.direct = not self.direct
                if self.channel:
                    self.enqueue("mode 0" if self.direct else "mode 1")
                else:
                    self.hide_auxiliary_text()
                return True
            if self.direct:
                return False
            if not 32 <= keyval <= 126:
                if keyval not in special or not (self.composing or self.pending):
                    return False
            self.enqueue((keyval, keycode, state))
            return True

    bus = IBus.Bus.new()
    if not bus.is_connected():
        raise RuntimeError("start the IBus daemon in the desktop session first")
    loop = GLib.MainLoop()
    bus.connect("disconnected", lambda *_: loop.quit())
    factory = IBus.Factory.new(bus.get_connection())
    factory.add_engine(engine_name, Engine.__gtype__)
    component = IBus.Component.new(
        "org.freedesktop.IBus.Gimex", "Google 日本語入力", "0.2.0", "",
        "", "", "", ""
    )
    component.add_engine(IBus.EngineDesc.new(
        engine_name, "Google 日本語入力 (gimex)", "Google Converter via Wine",
        "ja", "", "", "", "default"
    ))
    if not bus.register_component(component):
        raise RuntimeError("IBus rejected the gimex component")
    print("IBus: Google 日本語入力 (gimex)", flush=True)
    loop.run()
    return 0
