"""Run with tests/ibus.sh inside an isolated IBus session."""
import time
import gi

gi.require_version("IBus", "1.0")
from gi.repository import GLib, IBus

IBus.init()
bus = IBus.Bus.new()
ic = bus.create_input_context("gimex-test")
ic.set_capabilities(IBus.Capabilite.PREEDIT_TEXT | IBus.Capabilite.FOCUS |
                    IBus.Capabilite.LOOKUP_TABLE | IBus.Capabilite.AUXILIARY_TEXT)
commits, preedits, candidates = [], [], []
ic.connect("commit-text", lambda _, text: commits.append(text.get_text()))
ic.connect("update-preedit-text", lambda _, text, cursor, visible: preedits.append(text.get_text()))
ic.connect("update-lookup-table", lambda _, table, visible: candidates.append(
    [table.get_candidate(i).get_text() for i in range(table.get_number_of_candidates())]))
ic.focus_in()


def wait(predicate):
    deadline = time.monotonic() + 20
    while not predicate():
        if time.monotonic() >= deadline:
            raise AssertionError((commits, preedits[-10:], candidates[-1:]))
        GLib.MainContext.default().iteration(False)
        time.sleep(.005)


def type_keys(*keys):
    for key in keys:
        assert ic.process_key_event(ord(key) if isinstance(key, str) else key, 0, 0), key


wait(lambda: any(e.get_name() == 'gimex' for e in bus.list_active_engines()))
assert bus.set_global_engine("gimex")
wait(lambda: ic.get_engine() and ic.get_engine().get_name() == 'gimex')
ic.set_content_type(IBus.InputPurpose.PASSWORD, 0)
assert not ic.process_key_event(ord("a"), 0, 0)
ic.set_content_type(IBus.InputPurpose.FREE_FORM, 0)
type_keys("a")
ic.reset()
type_keys(*"nihongo ")
wait(lambda: candidates and "日本語" in candidates[-1] and len(candidates[-1]) > 3)
index = candidates[-1].index("日本語")
assert index < 9
type_keys(str(index + 1))
wait(lambda: commits == ["日本語"])
assert "にほんご" in preedits and "あ" not in preedits
assert any("日本語" in page for page in candidates)
type_keys(*"kana", IBus.KEY_F7, IBus.KEY_Return)
wait(lambda: commits[-1] == "カナ")
type_keys(*"nihongo ", IBus.KEY_Escape, IBus.KEY_Escape)
wait(lambda: preedits[-1] == "" and preedits.count("にほんご") >= 3)
assert commits == ["日本語", "カナ"]
type_keys(IBus.KEY_Zenkaku_Hankaku)
assert not ic.process_key_event(ord("a"), 0, 0)
type_keys(IBus.KEY_Zenkaku_Hankaku, *"nihongo", IBus.KEY_F6, IBus.KEY_Return)
wait(lambda: commits[-1] == "にほんご")
print("OK", commits)
