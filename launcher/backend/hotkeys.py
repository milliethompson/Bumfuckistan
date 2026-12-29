"""The game's keyboard keys a player can change: Settings > Game > Hotkeys (gui/game_settings_panel.py) and config.ini's `hotkeys` line,
which holds the changed ones only ("chat:Y record_clip:R"; empty = the game's own keys).

The game reads the same line with the same two tables (assets/include/skate3/assets/hotkeys.hpp; tests/test_hotkeys.py compares them).
"""
from __future__ import annotations

import re
from dataclasses import dataclass

from .controllers.pad_config import Handler
from .controllers.pad_mapping import key_table
from .game_settings import GameSettings, config_for


@dataclass(frozen=True)
class Hotkey:
    id: str    # its word in config.ini
    key: str   # the key the game gives it
    title: str
    text: str


HOTKEYS = (
    Hotkey("free_camera", "F2", "Free camera", "Needs Debug Camera on (in the game: Control Settings)."),
    Hotkey("record_clip", "F9", "Record a clip", "Starts a demo. Press it again to save it."),
    Hotkey("save_last_run", "F10", "Save last run", "Saves your last run as a demo, or the last two minutes in free skate."),
    Hotkey("chat", "T", "Online chat", "Type a line to the other players."),
    Hotkey("pb_leaderboard", "Tab", "PB Leaderboard", "Opens and closes your scores (the bracket in a tournament)."),
    Hotkey("online_games", "F6", "Find online games", "Shows the games you can join."),
    Hotkey("realistic_window", "F12", "Realistic Mod window", "Opens and closes the mod's settings while you skate."),
    Hotkey("controller_setup", "F8", "Controller setup", "Opens the controller settings."),
    Hotkey("bounce_pop", "F5", "1.0 Bounce Pop", "Turns it on and off."),
    Hotkey("frame_cap", "F3", "Frame-rate cap", "Turns it off and on."),
    Hotkey("brighter", "Up", "Brightness up", "Hold it for more."),
    Hotkey("darker", "Down", "Brightness down", "Hold it for more."),
)
DEFAULTS = {h.id: h.key for h in HOTKEYS}
# Windows virtual keys no hotkey can have: the mouse, the modifiers, the keys the game's screens use themselves, and the punctuation keys
# that are another character on another country's keyboard.
FIXED = frozenset((
    0x01, 0x02, 0x04, 0x05, 0x06, 0x08, 0x0D, 0x10, 0x11, 0x12, 0x1B, 0x21, 0x22, 0x24, 0x2C, 0x2D, 0x2E, 0x31, 0x32, 0x33, 0x34, 0x5B, 0x5C, 0x5D,
    0x70, 0x73, 0x76, 0x7A, 0x90, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xBA, 0xBF, 0xC0, 0xDB, 0xDC, 0xDD, 0xDE))
CODES = {k.name: k.native for k in key_table(Handler.keyboard).keys if 0 < k.native <= 0xFF and k.native not in FIXED}  # key name -> virtual key
NAMES = {code: name for name, code in reversed(CODES.items())}  # (a key with two names: its first)


def read(text: str) -> dict[str, str]:
    """Each action's key from config.ini's line, as the game makes them of it."""
    keys = dict(DEFAULTS)
    for word in text.split():
        action, _, name = word.partition(":")
        if action in keys and name in CODES:
            keys[action] = name

    def shared(action: str) -> bool:
        return keys[action] != DEFAULTS[action] and [CODES[key] for key in keys.values()].count(CODES[keys[action]]) > 1
    while (clash := next(filter(shared, keys), None)) is not None:  # one key for two actions: the first goes back to its own
        keys[clash] = DEFAULTS[clash]
    return keys


def write(keys: dict[str, str]) -> str:
    return " ".join(f"{action}:{key}" for action, key in keys.items() if key != DEFAULTS[action])


def pick(keys: dict[str, str], action: str, code: int) -> str:
    """The name of the key with virtual key `code`, for `action`. ValueError, in the player's words, when it cannot have that key."""
    if code not in NAMES:
        raise ValueError("The game needs that key for something else. Pick another one.")
    for other in HOTKEYS:
        if other.id != action and CODES[keys[other.id]] == code:
            raise ValueError(f"{NAMES[code]} is already used for {other.title}. Pick another key, or change that one first.")
    return NAMES[code]


def in_text(text: str, keys: dict[str, str]) -> str:
    """`text` of config.ini or the launcher, which names the game's own keys, with the player's."""
    now = {h.key: keys[h.id] for h in HOTKEYS}
    if (now["Up"], now["Down"]) != ("Up", "Down"):
        text = text.replace("Up and Down arrow keys", f"{now['Up']} and {now['Down']} keys")
    return re.sub(r"\bF\d+\b|\bTab\b", lambda m: now.get(m[0], m[0]), text)


def of_config(settings: GameSettings) -> dict[str, str]:
    """The keys of a loaded config.ini."""
    return read(next((s.value for section in settings.sections for s in section.settings if s.key == "hotkeys"), ""))


def of_game(executable: str) -> dict[str, str]:
    """The keys of the game at `executable`: its config.ini's, or its own without one."""
    config = config_for(executable)
    try:
        return of_config(GameSettings(config).load()) if config else dict(DEFAULTS)
    except OSError:
        return dict(DEFAULTS)
