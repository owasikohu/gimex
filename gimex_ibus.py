"""IBus candidate window and application text input backed by gimex."""

import os
from pathlib import Path
import subprocess
import threading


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

    class Engine(IBus.Engine):
        def __init__(self, **kwargs):
            super().__init__(**kwargs)
            self.reading = ""
            self.conversion = None
            self.pending = None
            self.lookup = IBus.LookupTable.new(9, 0, True, True)

        def show_reading(self):
            self.update_preedit_text(
                IBus.Text.new_from_string(self.reading), len(self.reading), bool(self.reading)
            )

        def release_process(self, process):
            process.stdin.close()
            process.stdout.close()

            def reap(_pid, status):
                process.returncode = os.waitstatus_to_exitcode(status)

            GLib.child_watch_add(process.pid, reap)

        def close_conversion(self):
            self.pending = None
            if self.conversion:
                self.release_process(self.conversion)
                self.conversion = None
            self.lookup.clear()
            self.hide_lookup_table()

        def do_reset(self):
            self.close_conversion()
            self.reading = ""
            self.hide_preedit_text()
            self.hide_auxiliary_text()

        def do_focus_out(self):
            self.do_reset()

        def do_disable(self):
            self.do_reset()

        def show_candidates(self):
            self.close_conversion()
            token, reading = object(), self.reading
            self.pending = token
            self.update_auxiliary_text(IBus.Text.new_from_string("変換中…"), True)

            def load():
                process = None
                candidates = []
                try:
                    process = subprocess.Popen(
                        [str(launcher), "convert", "--prefix", str(prefix), "--select", reading],
                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding="utf-8"
                    )
                    try:
                        for line in process.stdout:
                            line = line.rstrip("\n")
                            if line == ".":
                                break
                            candidates.append(bytes.fromhex(line).decode("utf-8"))
                        else:
                            candidates = []
                    except (OSError, ValueError):
                        candidates = []
                except OSError:
                    pass
                GLib.idle_add(self.show_loaded, token, process, candidates)

            threading.Thread(target=load, daemon=True).start()

        def show_loaded(self, token, process, candidates):
            if self.pending is not token:
                if process:
                    self.release_process(process)
                return
            self.pending = None
            if not candidates:
                if process:
                    self.release_process(process)
                self.update_auxiliary_text(
                    IBus.Text.new_from_string("Google 日本語入力の候補を取得できません"), True
                )
                return
            self.conversion = process
            for candidate in candidates:
                self.lookup.append_candidate(IBus.Text.new_from_string(candidate))
            self.hide_auxiliary_text()
            self.update_lookup_table(self.lookup, True)

        def choose(self, index):
            try:
                self.conversion.stdin.write(f"{index}\n")
                self.conversion.stdin.flush()
                result = self.conversion.stdout.readline().rstrip("\n")
                if not result:
                    raise RuntimeError("変換結果がありません")
            except (OSError, RuntimeError):
                self.close_conversion()
                self.update_auxiliary_text(
                    IBus.Text.new_from_string("候補を確定できません"), True
                )
                return
            self.do_reset()
            self.commit_text(IBus.Text.new_from_string(result))

        def move_candidate(self, move):
            if self.conversion:
                move()
                self.update_lookup_table(self.lookup, True)

        def do_page_up(self):
            self.move_candidate(self.lookup.page_up)

        def do_page_down(self):
            self.move_candidate(self.lookup.page_down)

        def do_cursor_up(self):
            self.move_candidate(self.lookup.cursor_up)

        def do_cursor_down(self):
            self.move_candidate(self.lookup.cursor_down)

        def do_candidate_clicked(self, index, button, state):
            if self.conversion and button == 1:
                cursor = self.lookup.get_cursor_pos()
                page = self.lookup.get_page_size()
                absolute = cursor - cursor % page + index
                if absolute < self.lookup.get_number_of_candidates():
                    self.choose(absolute)

        def do_process_key_event(self, keyval, keycode, state):
            modifiers = (IBus.ModifierType.RELEASE_MASK | IBus.ModifierType.CONTROL_MASK |
                         IBus.ModifierType.MOD1_MASK | IBus.ModifierType.SUPER_MASK)
            if state & modifiers:
                return False
            if self.pending:
                if keyval in (IBus.KEY_space, IBus.KEY_Return, IBus.KEY_KP_Enter,
                              IBus.KEY_Up, IBus.KEY_Down, IBus.KEY_Page_Up, IBus.KEY_Page_Down):
                    return True
                self.pending = None
                self.hide_auxiliary_text()
                if keyval == IBus.KEY_Escape:
                    return True
            if self.conversion:
                navigation = {
                    IBus.KEY_Up: self.lookup.cursor_up,
                    IBus.KEY_Down: self.lookup.cursor_down,
                    IBus.KEY_space: self.lookup.cursor_down,
                    IBus.KEY_Page_Up: self.lookup.page_up,
                    IBus.KEY_Page_Down: self.lookup.page_down,
                }
                if keyval in navigation:
                    self.move_candidate(navigation[keyval])
                    return True
                if keyval in (IBus.KEY_Return, IBus.KEY_KP_Enter):
                    self.choose(self.lookup.get_cursor_pos())
                    return True
                if keyval == IBus.KEY_Escape:
                    self.close_conversion()
                    return True
                if IBus.KEY_1 <= keyval <= IBus.KEY_9:
                    self.do_candidate_clicked(keyval - IBus.KEY_1, 1, state)
                    return True
                self.close_conversion()
            if IBus.KEY_a <= keyval <= IBus.KEY_z:
                if len(self.reading) < 64:
                    self.reading += chr(keyval)
                    self.show_reading()
                return True
            if not self.reading:
                return False
            if keyval == IBus.KEY_space:
                self.show_candidates()
                return True
            if keyval == IBus.KEY_BackSpace:
                self.reading = self.reading[:-1]
                self.show_reading()
                return True
            if keyval == IBus.KEY_Escape:
                self.do_reset()
                return True
            text = self.reading
            self.do_reset()
            self.commit_text(IBus.Text.new_from_string(text))
            return keyval in (IBus.KEY_Return, IBus.KEY_KP_Enter)

    bus = IBus.Bus.new()
    if not bus.is_connected():
        raise RuntimeError("start the IBus daemon in the desktop session first")
    loop = GLib.MainLoop()
    bus.connect("disconnected", lambda *_: loop.quit())
    factory = IBus.Factory.new(bus.get_connection())
    factory.add_engine(engine_name, Engine.__gtype__)
    component = IBus.Component.new(
        "org.freedesktop.IBus.Gimex", "Google 日本語入力", "0.1", "BSD-3-Clause",
        "", "", "", ""
    )
    component.add_engine(IBus.EngineDesc.new(
        engine_name, "Google 日本語入力 (gimex)", "Google Converter via Wine",
        "ja", "BSD-3-Clause", "", "", "default"
    ))
    if not bus.register_component(component):
        raise RuntimeError("IBus rejected the gimex component")
    print("IBus: Google 日本語入力 (gimex)", flush=True)
    loop.run()
    return 0
