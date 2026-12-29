"""Settings > Game > Hotkeys: config.ini's `hotkeys` line read as the game reads it, and a key picked, refused and put back."""
from __future__ import annotations

import re
from pathlib import Path

import pytest

from backend import hotkeys
from backend.game_settings import GameSettings
from test_game_settings import CONFIG

GAME = Path(__file__).resolve().parents[2]


def test_the_game_has_the_same_keys() -> None:
    header = (GAME / "assets" / "include" / "skate3" / "assets" / "hotkeys.hpp").read_text(encoding="utf-8")
    game = re.findall(r'\{"(\w+)", (0x[0-9A-F]+), "(\w+)"\}', header)
    assert [(h.id, hotkeys.CODES[h.key], h.key) for h in hotkeys.HOTKEYS] == [(action, int(code, 16), key) for action, code, key in game]
    fixed = header.split("fixed_keys{", 1)[1].split("}", 1)[0]
    assert {int(code, 16) for code in re.findall(r"0x[0-9A-F]+", fixed)} == hotkeys.FIXED
    template = (GAME / "tools" / "deck_viewer" / "playtest_config.hpp").read_text(encoding="utf-8")
    assert '"hotkeys =\\n"' in template and all(h.id in template for h in hotkeys.HOTKEYS)


@pytest.mark.parametrize("line, changed", [  # the cases of the game's own test (tools/deck_viewer/playtest_config_tests.cpp)
    ("", {}), ("chat:Y record_clip:Num++", {"chat": "Y", "record_clip": "Num++"}),
    ("record_clip:F10 save_last_run:F9", {"record_clip": "F10", "save_last_run": "F9"}),
    ("chat", {}), ("chat:", {}), (":Y", {}), ("chat:Nope", {}), ("dance:Y", {}), ("chat:F4", {}), ("chat:Esc", {}), ("chat:Shift", {}),
    ("chat:Wheel Up", {}), ("chat:1", {}), ("chat = Y", {}), ("chat:Nope brighter:R", {"brighter": "R"}), ("chat:F9", {}),
    ("chat:Y brighter:Y", {"brighter": "Y"}), ("chat:F9 record_clip:F10", {}),
])
def test_the_line_is_read_as_the_game_reads_it(line: str, changed: dict[str, str]) -> None:
    keys = hotkeys.read(line)
    assert keys == {**hotkeys.DEFAULTS, **changed}
    assert hotkeys.read(hotkeys.write(keys)) == keys and hotkeys.write(hotkeys.DEFAULTS) == ""


def _press(button, code: int, key: int = 0) -> None:
    from PyQt5.QtCore import QEvent, Qt
    from PyQt5.QtGui import QKeyEvent
    from PyQt5.QtWidgets import QApplication
    QApplication.sendEvent(button, QKeyEvent(QEvent.KeyPress, key, Qt.NoModifier, 0, code, 0))


def test_a_key_is_picked_refused_and_put_back(qtbot, tmp_path: Path) -> None:
    from PyQt5.QtCore import QEvent, Qt
    from PyQt5.QtGui import QFocusEvent
    from PyQt5.QtWidgets import QApplication, QLabel, QPushButton
    from gui.game_settings_panel import GameSettingsPanel
    path = tmp_path / "config.ini"  # (an older game's: no hotkeys line yet)
    path.write_text(CONFIG.replace("0 = uncapped.", "0 = uncapped. F3 turns the cap off and on while playing."), encoding="utf-8")
    panel = GameSettingsPanel(); qtbot.addWidget(panel); panel.set_file(path)
    assert "Hotkeys" in [panel.categories.item(i).text() for i in range(panel.categories.count())]
    buttons = panel._hotkey_buttons
    shown = lambda: {action: button.text() for action, button in buttons.items()}
    saved = lambda: GameSettings(path).load().find("", "hotkeys").value
    assert shown() == hotkeys.DEFAULTS and saved() == ""

    buttons["chat"].click()
    assert buttons["chat"].text() == "Press a key…"
    _press(buttons["chat"], ord("Y"), Qt.Key_Y)
    assert shown() == {**hotkeys.DEFAULTS, "chat": "Y"} and saved() == "chat:Y" and "Online chat saved: Y." in panel.note.text()
    _press(buttons["chat"], ord("U"), Qt.Key_U)  # (not clicked: nothing waits)
    buttons["frame_cap"].click(); _press(buttons["frame_cap"], 0x54, Qt.Key_T)  # the key chat left is free
    assert saved() == "chat:Y frame_cap:T"
    assert any("T turns the cap off and on" in label.text() for label in panel.findChildren(QLabel))  # the cap's own row says so

    for code, key, why in ((ord("Y"), Qt.Key_Y, "Y is already used for Online chat"), (0x09, Qt.Key_Tab, "Tab is already used for PB Leaderboard"),
                           (0x73, Qt.Key_F4, "needs that key"), (0x0D, Qt.Key_Return, "needs that key"), (0x10, Qt.Key_Shift, "needs that key")):
        before = path.read_bytes()
        buttons["record_clip"].click(); _press(buttons["record_clip"], code, key)
        assert buttons["record_clip"].text() == "F9" and path.read_bytes() == before and why in panel.note.text() and "Not changed" in panel.note.text()
    assert "TAS" not in panel.note.text()

    buttons["record_clip"].click(); _press(buttons["record_clip"], 0x1B, Qt.Key_Escape)  # Esc, and going somewhere else, keep the key
    assert buttons["record_clip"].text() == "F9" and not buttons["record_clip"].waiting
    buttons["record_clip"].click(); QApplication.sendEvent(buttons["record_clip"], QFocusEvent(QEvent.FocusOut))
    assert buttons["record_clip"].text() == "F9" and not buttons["record_clip"].waiting

    again = GameSettingsPanel(); qtbot.addWidget(again); again.set_file(path)  # what a new start of the launcher shows
    assert {a: b.text() for a, b in again._hotkey_buttons.items()} == {**hotkeys.DEFAULTS, "chat": "Y", "frame_cap": "T"}
    panel.findChild(QPushButton, "resetHotkeys").click()
    assert shown() == hotkeys.DEFAULTS and saved() == ""
    assert path.read_text(encoding="utf-8").count("hotkeys =") == 1


def test_texts_name_the_players_keys(tmp_path: Path) -> None:
    keys = hotkeys.read("record_clip:R pb_leaderboard:P brighter:Num++ darker:Num+-")
    assert hotkeys.in_text("press F9 / F10, Tab opens", keys) == "press R / F10, P opens"
    assert hotkeys.in_text("The Up and Down arrow keys change it.", keys) == "The Num++ and Num+- keys change it."
    assert hotkeys.in_text("The Up and Down arrow keys, F4 and F9.", hotkeys.DEFAULTS) == "The Up and Down arrow keys, F4 and F9."
    exe = tmp_path / "skate 3.exe"; exe.write_bytes(b"MZ")
    assert hotkeys.of_game(str(exe)) == hotkeys.of_game("") == hotkeys.DEFAULTS
    (tmp_path / "config.ini").write_text("max_fps = 60\nhotkeys = chat:Y\n", encoding="utf-8")
    assert hotkeys.of_game(str(exe))["chat"] == "Y"
