#!/usr/bin/env python3
"""Windows launcher for Brute Force."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
import json
import os
import re
from pathlib import Path
import subprocess
import sys
import tkinter as tk
from tkinter import messagebox, ttk

import build


SETTINGS_VERSION = 7

# The renderers a setting can apply to. A setting used by only some of them is
# disabled for the others, with the reason from UNUSED_REASONS (F-V4).
RENDERERS = frozenset({"cpu", "d3d11", "vulkan"})
HARDWARE = frozenset({"d3d11", "vulkan"})
D3D11_ONLY = frozenset({"d3d11"})


@dataclass(frozen=True)
class Setting:
    key: str
    tab: str
    label: str
    description: str
    choices: tuple[tuple[str, str], ...]
    default: str
    renderers: frozenset = RENDERERS


SETTINGS = (
    Setting(
        "language", "Game", "Language",
        "The language of the game's text, menus and speech. The disc has these five; English is the default.",
        (("en", "English (default)"), ("es", "Español"), ("fr", "Français"),
         ("de", "Deutsch"), ("it", "Italiano")),
        "en",
    ),
    Setting(
        "pad_left_stick", "Controls", "Controller: game's left stick",
        "Which of your controller's sticks moves the game's left stick.",
        (("left", "Left stick (default)"), ("right", "Right stick"), ("none", "Not used")),
        "left",
    ),
    Setting(
        "pad_right_stick", "Controls", "Controller: game's right stick",
        "Which of your controller's sticks moves the game's right stick.",
        (("right", "Right stick (default)"), ("left", "Left stick"), ("none", "Not used")),
        "right",
    ),
    # Mouse aim (xboxrecomp's mouse layer, RECOMP_MKB with #406, in its direct
    # look mode, patch 0058): the title's hook in the game's look code turns the
    # player by the mouse's movement, with no top speed or ramp (FINDINGS: the
    # player's look code and its turn ramp). Keys and mouse buttons stay with
    # the bindings above.
    Setting(
        "mouse_aim", "Controls", "Mouse aim",
        "Moving the mouse turns the camera and aims, by as much as the mouse moves. "
        "While the game window is in front the pointer is hidden and kept inside it; "
        "F9 releases it and captures it again. The left mouse button also fires (right "
        "trigger) and the right button zooms (right stick click), unless you change "
        "those controls' keys or give the buttons to another control.",
        (("0", "Off (default)"), ("1", "On")), "0",
    ),
    # The values are what the stick-based mouse aim stored (mouse counts for a
    # full push), kept so saved settings carry over; mouse_environment turns
    # them into a sensitivity, 32 / value. The default is 8 (four times the
    # hook's 0.05 degrees per count): 4 felt slow with a real mouse.
    Setting(
        "mouse_speed", "Controls", "Mouse aim speed",
        "How far the camera turns for a given mouse movement.",
        (("96", "1 (slowest)"), ("64", "2"), ("48", "3"), ("32", "4"),
         ("24", "5"), ("16", "6"), ("12", "7"), ("8", "8 (default)"),
         ("6", "9"), ("4", "10 (fastest)")), "8",
    ),
    Setting(
        "mouse_invert_y", "Controls", "Invert mouse Y",
        "Moving the mouse forward looks down instead of up.",
        (("0", "Off (default)"), ("1", "On")), "0",
    ),
    Setting(
        "config", "Display", "Build configuration",
        "Use the configuration of the most recently built executable.",
        (("Release", "Release"), ("Debug", "Debug"), ("RelWithDebInfo", "RelWithDebInfo")),
        "Release",
    ),
    Setting(
        "window", "Display", "Window mode",
        "Alt+Enter or F11 also toggles borderless fullscreen while playing.",
        (("windowed", "Window"), ("fullscreen", "Borderless fullscreen")), "windowed",
    ),
    Setting(
        "window_scale", "Display", "Initial window size",
        "Scales the guest frame for display; the window shrinks to fit the desktop.",
        (("1", "1x guest frame"), ("2", "2x guest frame"), ("3", "3x guest frame")),
        "2",
    ),
    # One upscaling choice for both places a picture is enlarged: the window's
    # presenter (RECOMP_PRESENT_FILTER, xboxrecomp patch 0059) for 480p and the
    # CPU renderer, and the D3D11 resolve (RECOMP_GPU_UPSCALE) for an internal
    # resolution below the window's. Smooth stays the default until FSR 1 has
    # been reviewed in play (NEXTSTEPS milestone 11).
    Setting(
        "present_filter", "Display", "Upscaling",
        "How the picture is enlarged when it is smaller than the window: at 480p, with "
        "the CPU renderer, or at an internal resolution below the window's. Smooth is "
        "the default. Sharp pixels keeps hard pixel edges at 480p and on the CPU renderer. "
        "FSR 1 (AMD FidelityFX Super Resolution) enlarges along edges and sharpens; it "
        "helps only when the game draws below your display's resolution, so it does "
        "nothing at an internal resolution at or above the window's, such as the 4K default.",
        (("linear", "Smooth (default)"), ("point", "Sharp pixels"), ("fsr1", "FSR 1")),
        "linear",
    ),
    Setting(
        "fsr_sharpness", "Display", "FSR 1 sharpening",
        "How much FSR 1 sharpens the enlarged picture, in stops: 0 is the sharpest and "
        "2 the softest. Used only when Upscaling is FSR 1.",
        (("0", "0 (sharpest)"), ("0.2", "0.2 (default)"), ("0.5", "0.5"), ("1", "1"),
         ("2", "2 (softest)")),
        "0.2",
    ),
    Setting(
        "vsync", "Display", "Presentation VSync",
        "Wait for the display when presenting; this does not unlock the game frame rate.",
        (("1", "On"), ("0", "Off")), "1",
    ),
    Setting(
        "audio", "Audio", "Game audio",
        "Play the title's music, dialogue, effects, menu, and cinematic audio.",
        (("1", "On"), ("0", "Off")), "1",
    ),
    Setting(
        "audio_dsp", "Audio", "Sound processor",
        "Simple is the recommended wide-stereo path. Accurate runs the Xbox GP/EP programs but remains experimental.",
        (("fold", "Simple (recommended)"), ("xemu", "Accurate (experimental Xbox DSP)")), "fold",
    ),
    Setting(
        "renderer", "Graphics", "Renderer",
        "Direct3D 11 is the default hardware renderer. Vulkan is experimental and needs a "
        "Vulkan 1.3 graphics driver; if it cannot start, the game stops and says why, and "
        "Direct3D 11 still works. CPU remains available as the reference path.",
        (("cpu", "CPU reference"), ("d3d11", "Direct3D 11 (default)"),
         ("vulkan", "Vulkan (experimental)")), "d3d11",
    ),
    Setting(
        "resolution", "Graphics", "Internal resolution",
        "Render the hardware renderer's surfaces at the guest resolution, a fixed picture height, or the window's native 4:3 picture. 4K is the default; choose a lower setting if the game runs slowly. A height above the window's is averaged down, which smooths jagged edges (supersampling).",
        (("native", "Native (match output)"), ("4.5", "2160p (4K, default)"), ("3", "1440p"),
         ("2.25", "1080p"), ("1.5", "720p"), ("1", "480p (guest)")), "4.5", HARDWARE,
    ),
    Setting(
        "gpu_vsh", "Graphics", "Vertex programs",
        "Use GPU vertex programs, or keep their transformation on the CPU for comparison.",
        (("1", "GPU"), ("0", "CPU")), "1", HARDWARE,
    ),
    Setting(
        "gpu_textures", "Graphics", "Texture decoding",
        "Decode supported textures on the GPU, or use the CPU decoder for comparison.",
        (("1", "GPU"), ("0", "CPU")), "1", D3D11_ONLY,
    ),
    Setting(
        "shader_cache", "Graphics", "Persistent pixel-shader cache",
        "Reuse compiled combiner shaders on later launches, avoiding compile pauses in scenes already seen.",
        (("0", "Off"), ("1", "On (default)")), "1", D3D11_ONLY,
    ),
    Setting(
        "visibility", "Graphics", "Visibility reports",
        "Asynchronous reports avoid stalling the game on the GPU. Synchronous is the slower comparison path.",
        (("async", "Asynchronous (default)"), ("sync", "Synchronous")), "async", HARDWARE,
    ),
    Setting(
        "texture_filtering", "Graphics", "Mipmaps and anisotropic filtering",
        "Sample the mip levels the game supplies for most world textures, optionally with 8x anisotropy. On by default; not yet checked against the console.",
        (("0", "Off"), ("mips", "Mipmaps (default)"), ("aniso", "Mipmaps + 8x anisotropic")), "mips", HARDWARE,
    ),
    Setting(
        "window_clip", "Experimental", "Guest window clipping",
        "Apply the guest's window clipping on either renderer. Gameplay coverage is limited.",
        (("0", "Off"), ("1", "On")), "0",
    ),
    Setting(
        "program_near_zero", "Experimental", "Programmable near-plane clipping",
        "HUD-safe keeps UI visible while clipping zero-depth additive glow. Legacy and screen-zero are diagnostics.",
        (("hud", "HUD without additive bloom (recommended)"),
         ("inherit", "Legacy (inherit environment; may flicker)"),
         ("0", "Legacy (force)"), ("1", "Screen-zero (HUD and glow)")), "hud",
    ),
    Setting(
        "depth_texture", "Experimental", "Depth texture aliases",
        "Allow supported exact D24S8 depth aliases. Other alias layouts are not supported.",
        (("0", "Off"), ("1", "On")), "0", D3D11_ONLY,
    ),
    Setting(
        "stencil_alias", "Experimental", "Packed depth/stencil aliases",
        "Use GPU stencil for supported exact aliases. May darken glow; gameplay fidelity is unverified.",
        (("0", "Off"), ("1", "On")), "0", D3D11_ONLY,
    ),
    Setting(
        "direct_present", "Experimental", "Shared GPU presentation",
        "Present a GPU snapshot when eligible. Internal resolutions above 480p enable this automatically.",
        (("0", "Off"), ("1", "On")), "0", D3D11_ONLY,
    ),
)
BY_KEY = {setting.key: setting for setting in SETTINGS}
# Why a setting is disabled for a renderer that does not use it
# (docs/RENDERING.md, Vulkan option support).
UNUSED_REASONS = {
    ("cpu", HARDWARE): "Used only by the Direct3D 11 and Vulkan renderers.",
    ("cpu", D3D11_ONLY): "Used only by the Direct3D 11 renderer.",
    ("vulkan", "gpu_textures"): "Not available with Vulkan, which decodes textures on the CPU.",
    ("vulkan", "shader_cache"): "Not needed with Vulkan, whose shaders are compiled when the game is built.",
    ("vulkan", "depth_texture"): "Direct3D 11 only while it is experimental.",
    ("vulkan", "stencil_alias"): "Direct3D 11 only while it is experimental.",
    ("vulkan", "direct_present"): "Not needed with Vulkan, which presents its own frames.",
}
# Settings the launcher derives from others, written so that RecompLauncher's
# conditions (exact values only, no "or") can grey out the options that need a
# hardware renderer.
DERIVED_SETTINGS = {"hardware_renderer": ("0", "1")}


def unused_reason(setting, renderer):
    """Why the setting is disabled for this renderer, or None if it is used."""
    if renderer in setting.renderers:
        return None
    return UNUSED_REASONS.get((renderer, setting.key)) or UNUSED_REASONS[(renderer, setting.renderers)]


# The title reads only the 60 Hz bit of the Xbox video settings, so offering
# the console's widescreen setting would change nothing (docs/FINDINGS.md).
TAB_NOTES = {
    "Game": "The game is 4:3, with black bars in a wider window. It has no "
            "widescreen setting of its own, and widescreen isn't available yet.",
    "Controls": "The keyboard, mouse and a controller all play as player 1. Change gives "
                "a control up to four keys or mouse buttons, taking them from any other "
                "control. Game action is what each control does in the game's default "
                "layout, from its manual. Mouse aim, below the table, turns the camera "
                "with the mouse.",
}

# ---- controls ---------------------------------------------------------------
#
# The Xbox controller's controls by the framework's names (input_map.c), each
# with its default keyboard keys and controller input. Keyboard keys reach the
# game through RECOMP_KEY_<CONTROL> (xboxrecomp #405) and controller inputs
# through RECOMP_PAD_MAP_<CONTROL> (patch 0055); both are passed only for
# controls that differ from these defaults, which are the framework's own.
# Several keys on one control are joined with "|", as RecompLauncher writes
# them. The stick directions have keys only: a controller's sticks are routed
# whole by pad_left_stick and pad_right_stick.
#
# Each control's action is what it does in the game's default controller
# layout, from the controller page of the game's manual (pages 4-5); the
# "squad" parts are the squad commands: hold the D-pad toward squad members
# to select them, then press A, B, X or Y. The launcher only shows these.

@dataclass(frozen=True)
class Control:
    name: str
    label: str
    keys: str
    pad: str | None
    action: str


CONTROLS = (
    Control("a", "A", "Z", "A", "Jump (squad: Cover me)"),
    Control("b", "B", "X", "B", "Cycle item; hold for inventory (squad: Fire at will)"),
    Control("x", "X", "C", "X", "Reload / action (squad: Move to)"),
    Control("y", "Y", "V", "Y", "Switch weapons (squad: Stand ground)"),
    Control("black", "Black", "E", "LB", "Medkit"),
    Control("white", "White", "Q", "RB", "Special ability"),
    Control("left_trigger", "Left trigger", "1", "LT", "Use inventory item"),
    Control("right_trigger", "Right trigger", "3", "RT", "Fire"),
    Control("start", "Start", "Return", "Start", "Options"),
    Control("back", "Back", "Backspace", "Back", "Pause / mission objectives"),
    Control("dpad_up", "D-pad up", "Up", "D-Pad Up", "Switch to Tex (hold: squad)"),
    Control("dpad_down", "D-pad down", "Down", "D-Pad Down", "Switch to Brutus (hold: squad)"),
    Control("dpad_left", "D-pad left", "Left", "D-Pad Left", "Switch to Hawk (hold: squad)"),
    Control("dpad_right", "D-pad right", "Right", "D-Pad Right", "Switch to Flint (hold: squad)"),
    Control("left_thumb", "Left stick click", "Shift", "LS", "Crouch (hold)"),
    Control("right_thumb", "Right stick click", "Ctrl", "RS", "Zoom"),
    Control("left_stick_up", "Left stick up", "W|Numpad8", None, "Move forward"),
    Control("left_stick_down", "Left stick down", "S|Numpad2", None, "Move back"),
    Control("left_stick_left", "Left stick left", "A|Numpad4", None, "Move left"),
    Control("left_stick_right", "Left stick right", "D|Numpad6", None, "Move right"),
    Control("right_stick_up", "Right stick up", "I", None, "Look up"),
    Control("right_stick_down", "Right stick down", "K", None, "Look down"),
    Control("right_stick_left", "Right stick left", "J", None, "Look left"),
    Control("right_stick_right", "Right stick right", "L", None, "Look right"),
)
KEYS_PER_CONTROL = 4            # INPUT_BINDINGS_PER_CONTROL
KEY_SEPARATOR = "|"
BINDING_DEFAULTS = {f"key_{c.name}": c.keys for c in CONTROLS}
BINDING_DEFAULTS.update({f"pad_{c.name}": c.pad for c in CONTROLS if c.pad})


def _squash(name):
    return "".join(ch for ch in name.lower() if ch not in " -_")


# The framework's key names (input_map.c's k_keys, and the generated ones).
FRAMEWORK_KEYS = frozenset(
    [chr(c) for c in range(ord("a"), ord("z") + 1)]
    + [str(d) for d in range(10)]
    + [f"f{n}" for n in range(1, 13)]
    + [f"numpad{n}" for n in range(10)]
    + """mouse1 mouse2 mouse3 mouse4 mouse5 backspace tab enter shift ctrl alt
    pause capslock escape space pageup pagedown end home left up right down
    insert delete numpadmultiply numpadadd numpadsubtract numpaddecimal
    numpaddivide lshift rshift lctrl rctrl lalt ralt semicolon equals comma
    minus period slash grave leftbracket backslash rightbracket quote""".split()
)
# Other names for those keys, squashed: RecompLauncher's (Return, Mouse Left,
# Page Up) and common spellings.
_KEY_ALIASES = {
    "return": "enter", "esc": "escape", "control": "ctrl", "ctl": "ctrl",
    "spacebar": "space", "del": "delete", "ins": "insert",
    "pgup": "pageup", "pgdn": "pagedown",
    "arrowup": "up", "uparrow": "up", "arrowdown": "down", "downarrow": "down",
    "arrowleft": "left", "leftarrow": "left", "arrowright": "right", "rightarrow": "right",
    "mouseleft": "mouse1", "lmb": "mouse1", "leftmouse": "mouse1", "leftclick": "mouse1",
    "mouseright": "mouse2", "rmb": "mouse2", "rightmouse": "mouse2", "rightclick": "mouse2",
    "mousemiddle": "mouse3", "mmb": "mouse3", "middlemouse": "mouse3", "middleclick": "mouse3",
    "mouseback": "mouse4", "xbutton1": "mouse4", "mousex1": "mouse4",
    "mouseforward": "mouse5", "xbutton2": "mouse5", "mousex2": "mouse5",
    "leftshift": "lshift", "rightshift": "rshift", "leftctrl": "lctrl", "rightctrl": "rctrl",
    "leftalt": "lalt", "rightalt": "ralt",
}
# How the launcher writes a key: RecompLauncher's name where it has one.
_KEY_DISPLAY = {
    "enter": "Return", "pageup": "Page Up", "pagedown": "Page Down", "capslock": "Caps Lock",
    "mouse1": "Mouse Left", "mouse2": "Mouse Right", "mouse3": "Mouse Middle",
    "mouse4": "Mouse 4", "mouse5": "Mouse 5",
    "lshift": "LShift", "rshift": "RShift", "lctrl": "LCtrl", "rctrl": "RCtrl",
    "lalt": "LAlt", "ralt": "RAlt", "leftbracket": "LeftBracket", "rightbracket": "RightBracket",
}
# The Windows virtual-key code each key reports, for capturing a key press
# (Tk's keycode on Windows) and for the framework's key table.
KEY_FROM_VK = {
    **{0x41 + i: chr(ord("a") + i) for i in range(26)},
    **{0x30 + d: str(d) for d in range(10)},
    **{0x70 + n: f"f{n + 1}" for n in range(12)},
    **{0x60 + n: f"numpad{n}" for n in range(10)},
    0x6A: "numpadmultiply", 0x6B: "numpadadd", 0x6D: "numpadsubtract",
    0x6E: "numpaddecimal", 0x6F: "numpaddivide",
    0x08: "backspace", 0x09: "tab", 0x0D: "enter", 0x10: "shift", 0x11: "ctrl", 0x12: "alt",
    0x13: "pause", 0x14: "capslock", 0x1B: "escape", 0x20: "space",
    0x21: "pageup", 0x22: "pagedown", 0x23: "end", 0x24: "home",
    0x25: "left", 0x26: "up", 0x27: "right", 0x28: "down", 0x2D: "insert", 0x2E: "delete",
    0xA0: "lshift", 0xA1: "rshift", 0xA2: "lctrl", 0xA3: "rctrl", 0xA4: "lalt", 0xA5: "ralt",
    0xBA: "semicolon", 0xBB: "equals", 0xBC: "comma", 0xBD: "minus", 0xBE: "period",
    0xBF: "slash", 0xC0: "grave", 0xDB: "leftbracket", 0xDC: "backslash",
    0xDD: "rightbracket", 0xDE: "quote",
}
# Tk's mouse buttons on Windows: 1 left, 2 middle, 3 right.
KEY_FROM_TK_BUTTON = {1: "mouse1", 2: "mouse3", 3: "mouse2"}


def framework_key(name):
    """The framework's name for a key name the launcher or RecompLauncher wrote, or None."""
    squashed = _squash(name)
    squashed = _KEY_ALIASES.get(squashed, squashed)
    return squashed if squashed in FRAMEWORK_KEYS else None


def display_key(key):
    """How the launcher writes one of the framework's keys."""
    if key in _KEY_DISPLAY:
        return _KEY_DISPLAY[key]
    if len(key) == 1 or key[0] == "f" and key[1:].isdigit():
        return key.upper()
    return key[0].upper() + key[1:]


def split_keys(text):
    return [part.strip() for part in text.split(KEY_SEPARATOR) if part.strip()]


# Controller inputs, as RecompLauncher names them, to the framework's positional
# sources (input_map.c): A is the bottom face button, LB the left shoulder.
PAD_SOURCES = {
    "A": "south", "B": "east", "X": "west", "Y": "north",
    "LB": "left_shoulder", "RB": "right_shoulder", "LT": "left_trigger", "RT": "right_trigger",
    "LS": "left_stick_click", "RS": "right_stick_click", "Back": "back", "Start": "start",
    "D-Pad Up": "dpad_up", "D-Pad Down": "dpad_down",
    "D-Pad Left": "dpad_left", "D-Pad Right": "dpad_right",
    "Left Stick Up": "left_stick_up", "Left Stick Down": "left_stick_down",
    "Left Stick Left": "left_stick_left", "Left Stick Right": "left_stick_right",
    "Right Stick Up": "right_stick_up", "Right Stick Down": "right_stick_down",
    "Right Stick Left": "right_stick_left", "Right Stick Right": "right_stick_right",
}
PAD_NONE_LABEL = "Not used"
_PAD_ALIASES = {
    **{_squash(name): name for name in PAD_SOURCES},
    "cross": "A", "circle": "B", "square": "X", "triangle": "Y",
    "l1": "LB", "r1": "RB", "l2": "LT", "r2": "RT", "l3": "LS", "r3": "RS",
    "select": "Back", "view": "Back", "share": "Back", "create": "Back",
    "options": "Start", "menu": "Start",
}


def pad_source(name):
    """The framework source for a controller input name, "none" for an empty
    one, or None for a name that is not a controller input."""
    if not name.strip() or _squash(name) in (_squash(PAD_NONE_LABEL), "none"):
        return "none"
    canonical = _PAD_ALIASES.get(_squash(name))
    return PAD_SOURCES[canonical] if canonical else None


def controls_environment(settings):
    """The RECOMP_KEY_* and RECOMP_PAD_MAP_* variables for the controls that
    differ from the defaults, and a warning for each name that was not used."""
    env, warnings = {}, []
    bindings = effective_bindings(settings)
    for control in CONTROLS:
        names = split_keys(bindings[f"key_{control.name}"])
        keys = []
        for name in names:
            key = framework_key(name)
            if key is None:
                warnings.append(f"{control.label}: the key {name!r} is not one the game can read")
            elif key not in keys:
                keys.append(key)
        if len(keys) > KEYS_PER_CONTROL:
            warnings.append(f"{control.label}: only the first {KEYS_PER_CONTROL} keys are used")
            keys = keys[:KEYS_PER_CONTROL]
        default = [framework_key(name) for name in split_keys(control.keys)]
        if keys != default or len(names) != len(keys):
            env[f"RECOMP_KEY_{control.name.upper()}"] = ", ".join(keys) or "none"
        if control.pad:
            value = settings[f"pad_{control.name}"]
            source = pad_source(value)
            if source is None:
                warnings.append(
                    f"{control.label}: {value!r} is not a controller input; it keeps {control.pad}"
                )
            elif source != PAD_SOURCES[control.pad]:
                env[f"RECOMP_PAD_MAP_{control.name.upper()}"] = source
    for stick in ("left", "right"):
        if settings[f"pad_{stick}_stick"] != BY_KEY[f"pad_{stick}_stick"].default:
            env[f"RECOMP_PAD_MAP_{stick.upper()}_STICK"] = settings[f"pad_{stick}_stick"]
    return env, warnings


PAD_STICK_SETTINGS = ("pad_left_stick", "pad_right_stick")
MOUSE_SETTINGS = ("mouse_aim", "mouse_speed", "mouse_invert_y")
# Settings older launchers saved and this one no longer uses: dropped when a
# settings file is read. mouse_smoothing averaged the stick-based mouse aim;
# direct look turns by the movement itself.
LEGACY_SETTINGS = frozenset({"mouse_smoothing"})
# The mouse layer's variables the launcher sets. Its other tuning variables
# (_FULL, _DZ, _ACC, _SMOOTH, _LOOK_HOLD, _TRACE ...) are left to the user;
# _FULL, _DZ, _ACC and _SMOOTH only shape the stick-based aim.
_MOUSE_VARIABLES = frozenset({
    "RECOMP_MKB", "RECOMP_MKB_KEYS", "RECOMP_MKB_LOOK", "RECOMP_MKB_SENS",
    "RECOMP_MKB_INVERT_Y",
})


# With mouse aim on, these controls also take a mouse button while their keys
# are the defaults, so the mouse can aim, shoot and zoom without a trip to the
# Controls tab: the left button fires (right trigger) and the right button
# zooms (right stick click). A button bound to any other control stays there.
MOUSE_AIM_BUTTONS = {"right_trigger": "Mouse Left", "right_thumb": "Mouse Right"}


def _framework_keys(text):
    return [framework_key(name) for name in split_keys(text)]


def effective_bindings(settings):
    """Each control's keys as the game gets them: the settings' own, plus a
    mouse button on each control of MOUSE_AIM_BUTTONS whose keys are still
    the defaults, while mouse aim is on."""
    keys = {f"key_{c.name}": settings[f"key_{c.name}"] for c in CONTROLS}
    if settings["mouse_aim"] != "1":
        return keys
    bound = {key for value in keys.values() for key in _framework_keys(value)}
    for name, button in MOUSE_AIM_BUTTONS.items():
        key = f"key_{name}"
        if (_framework_keys(keys[key]) == _framework_keys(BINDING_DEFAULTS[key])
                and framework_key(button) not in bound):
            keys[key] = KEY_SEPARATOR.join((*split_keys(keys[key]), button))
    return keys


def mouse_sensitivity(speed):
    """RECOMP_MKB_SENS for a mouse_speed value: 1 at 32 (speed 4)."""
    return f"{32 / int(speed):.4g}"


def mouse_environment(settings):
    """The RECOMP_MKB_* variables for the mouse settings. With mouse aim on, the
    layer only aims (RECOMP_MKB_KEYS=0): keys and mouse buttons are the bindings'.
    It hands the movement to the title's look hook (RECOMP_MKB_LOOK=direct)
    instead of pushing the right stick, whose top speed and ramp a mouse cannot
    use."""
    if settings["mouse_aim"] != "1":
        return {"RECOMP_MKB": "0"}
    return {
        "RECOMP_MKB": "1",
        "RECOMP_MKB_KEYS": "0",
        "RECOMP_MKB_LOOK": "direct",
        "RECOMP_MKB_SENS": mouse_sensitivity(settings["mouse_speed"]),
        "RECOMP_MKB_INVERT_Y": settings["mouse_invert_y"],
    }


def describe_keys(text):
    return ", ".join(split_keys(text)) or "Not set"


def pad_label(value):
    """The controller input as the Controls tab shows it."""
    if pad_source(value) == "none":
        return PAD_NONE_LABEL
    return _PAD_ALIASES.get(_squash(value), value)


def pad_value(label):
    return "" if label == PAD_NONE_LABEL else label


def _managed_input_variable(key):
    key = key.upper()
    if key.startswith("RECOMP_PAD_MAP_") or key in _MOUSE_VARIABLES:
        return True
    return key.startswith("RECOMP_KEY_") and key[11:].lower() in {c.name for c in CONTROLS}


DEFAULTS = {setting.key: setting.default for setting in SETTINGS}
DEFAULTS.update(BINDING_DEFAULTS)
DEFAULTS["hardware_renderer"] = "1"


class LauncherError(ValueError):
    pass


def settings_path(env=None):
    try:
        return build.data_paths(build.data_dir(env))["settings"]
    except build.BuildError as exc:
        raise LauncherError(f"{exc}; the launcher cannot save its settings") from exc


def validate_settings(values):
    if not isinstance(values, dict):
        raise LauncherError("Settings must be a JSON object")
    unknown = (set(values) - set(BY_KEY) - set(BINDING_DEFAULTS) - set(DERIVED_SETTINGS)
               - LEGACY_SETTINGS)
    if unknown:
        raise LauncherError(f"Unknown settings: {', '.join(sorted(unknown))}")
    result = DEFAULTS.copy()
    for key, value in values.items():
        if key in LEGACY_SETTINGS:
            continue
        if key in DERIVED_SETTINGS:
            if value not in DERIVED_SETTINGS[key]:
                raise LauncherError(f"Invalid value for {key}: {value!r}")
            continue
        if key in BINDING_DEFAULTS:
            # Free text, as RecompLauncher writes it; a name the game cannot
            # read is reported in the log when the game starts.
            if not isinstance(value, str) or len(value) > 200:
                raise LauncherError(f"Invalid value for {key}: {value!r}")
            result[key] = value
            continue
        if not isinstance(value, str) or value not in dict(BY_KEY[key].choices):
            raise LauncherError(f"Invalid value for {key}: {value!r}")
        result[key] = value
    # Always follows the renderer, whatever the file held.
    result["hardware_renderer"] = "0" if result["renderer"] == "cpu" else "1"
    return result


def load_settings(path):
    path = Path(path)
    if not path.exists():
        return DEFAULTS.copy()
    with path.open("r", encoding="utf-8") as stream:
        data = json.load(stream)
    if (not isinstance(data, dict) or set(data) != {"version", "settings"}
            or type(data["version"]) is not int
            or data["version"] not in range(1, SETTINGS_VERSION + 1)):
        raise LauncherError("Unsupported settings file format or version")
    settings = data["settings"]
    upgraded = data["version"] < SETTINGS_VERSION and isinstance(settings, dict)
    if upgraded:
        settings = dict(settings)
        if data["version"] == 1 and settings.get("program_near_zero", "inherit") == "inherit":
            settings["program_near_zero"] = "hud"
        if data["version"] < 4 and settings.get("audio_dsp", "xemu") == "xemu":
            settings["audio_dsp"] = "fold"
        # Version 4 files saved every key, so the old defaults cannot be told
        # apart from a deliberate choice: move them to the new defaults.
        if data["version"] < 5:
            if settings.get("visibility", "sync") == "sync":
                settings["visibility"] = "async"
            if settings.get("shader_cache", "0") == "0":
                settings["shader_cache"] = "1"
        # Version 5 (up to release v0.1.5) saved 480p, the old default, as a
        # choice: move it to 4K once. The depth and stencil aliases work only
        # at 480p, so a file using them keeps it, saved or not.
        if data["version"] < 6 and settings.get("resolution", "1") == "1":
            aliases = settings.get("depth_texture") == "1" or settings.get("stencil_alias") == "1"
            settings["resolution"] = "1" if aliases else "4.5"
        # Version 7 adds hardware_renderer, which validate_settings derives
        # from the renderer; writing it back lets RecompLauncher read it.
    result = validate_settings(settings)
    if upgraded:
        # Write the upgrade back, so it is made once: RecompLauncher edits the
        # file's settings in place and never changes its version, and a choice
        # made after the upgrade must be kept.
        try:
            save_settings(path, result)
        except OSError:
            pass
    return result


def save_settings(path, values):
    build.write_json(path, {"version": SETTINGS_VERSION, "settings": validate_settings(values)})


def game_environment(values, base_env=None):
    settings = validate_settings(values)
    vulkan = settings["renderer"] == "vulkan"
    if vulkan:
        # The options Vulkan does not use are sent off: the texture decode and
        # alias options would stop its startup, and the others would only log
        # that they are ignored (docs/RENDERING.md, Vulkan option support).
        settings.update({key: "0" for key in (
            "gpu_textures", "shader_cache", "depth_texture", "stencil_alias", "direct_present",
        )})
    if not vulkan and settings["resolution"] != "1" and (
        settings["depth_texture"] == "1" or settings["stencil_alias"] == "1"
    ):
        raise LauncherError(
            "Scaled internal resolutions cannot be combined with depth or stencil aliases"
        )
    env = dict(os.environ if base_env is None else base_env)
    env.update({
        "RECOMP_LANGUAGE": settings["language"],
        "RECOMP_GPU": settings["renderer"],
        "RECOMP_FULLSCREEN": "1" if settings["window"] == "fullscreen" else "0",
        "RECOMP_WINDOW_SCALE": settings["window_scale"],
        "RECOMP_PRESENT_FILTER": settings["present_filter"],
        "RECOMP_PRESENT_FSR_SHARPNESS": settings["fsr_sharpness"],
        "RECOMP_GPU_UPSCALE": "fsr1" if settings["present_filter"] == "fsr1" else "catmull",
        "RECOMP_GPU_FSR_SHARPNESS": settings["fsr_sharpness"],
        "RECOMP_PRESENT_VSYNC": settings["vsync"],
        "RECOMP_AUDIO": settings["audio"],
        "RECOMP_APU_DSP": settings["audio_dsp"],
        "RECOMP_GPU_VSH": settings["gpu_vsh"],
        "RECOMP_GPU_TEX_DECODE": settings["gpu_textures"],
        "RECOMP_GPU_PSCACHE": settings["shader_cache"],
        "RECOMP_WINDOW_CLIP": settings["window_clip"],
        "RECOMP_GPU_ZPASS": settings["visibility"],
        "RECOMP_GPU_DEPTH_TEXTURE": settings["depth_texture"],
        "RECOMP_GPU_STENCIL_ALIAS": settings["stencil_alias"],
        "RECOMP_GPU_SCALE": settings["resolution"],
        "RECOMP_GPU_MIPS": "0" if settings["texture_filtering"] == "0" else "1",
        "RECOMP_GPU_ANISO": "1" if settings["texture_filtering"] == "aniso" else "0",
        "RECOMP_GPU_DIRECT_PRESENT": (
            "1" if settings["resolution"] != "1" and not vulkan else settings["direct_present"]
        ),
    })
    if vulkan:
        # Native Vulkan presentation; 0 is the CPU-presented diagnostic.
        env["RECOMP_VULKAN_PRESENT"] = "1"
    if settings["resolution"] != "native":
        for key in tuple(env):
            if key.upper() == "RECOMP_GPU_OUTPUT":
                del env[key]
    # The Controls tab decides every control it lists: a variable inherited
    # from the environment for one of them would apply over the defaults.
    for key in tuple(env):
        if _managed_input_variable(key):
            del env[key]
    env.update(controls_environment(settings)[0])
    env.update(mouse_environment(settings))
    if settings["program_near_zero"] != "inherit":
        if settings["program_near_zero"] in ("1", "hud") and env.get(
            "RECOMP_CLIP_NEAR_Z", ""
        ).startswith("0"):
            raise LauncherError(
                "HUD-safe and screen-zero clipping require RECOMP_CLIP_NEAR_Z to remain enabled"
            )
        env["RECOMP_PROGRAM_NEAR_ZERO"] = settings["program_near_zero"]
    return env


# The game's line when an explicit Vulkan startup fails (src/main.c,
# configure_renderer): the status, the stage and the reason.
_VULKAN_STARTUP_FAILURE = re.compile(
    r"\[GPU\] explicit Vulkan startup "
    r"(unavailable|invalid configuration|initialization failed|unknown failure) "
    r"at (.+?): (.*)"
)


def vulkan_startup_failure(log_path):
    """The reason Vulkan could not start, from the game's log, or None."""
    try:
        with Path(log_path).open("r", encoding="utf-8", errors="replace") as log:
            for line in log:
                match = _VULKAN_STARTUP_FAILURE.search(line)
                if match:
                    status, stage, reason = match.groups()
                    return f"{reason} ({status} at stage {stage})"
    except OSError:
        pass
    return None


def start_game(values, base_env=None, log_path=None):
    settings = validate_settings(values)
    command, boot_dir, env = build.prepare_game_run(
        config=settings["config"],
        experimental_tutorial=True,
        base_env=game_environment(settings, base_env),
    )
    if log_path is None:
        log_path, log_mode = boot_dir / "launcher.log", "x"
    else:
        log_path, log_mode = Path(log_path), "w"
        log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open(log_mode, encoding="utf-8") as log:
        log.write("Brute Force launcher: game stdout and stderr\n")
        for warning in controls_environment(settings)[1]:
            log.write(f"Brute Force launcher: controls: {warning}\n")
        log.flush()
        process = subprocess.Popen(
            command, cwd=boot_dir, env=env, stdin=subprocess.DEVNULL,
            stdout=log, stderr=subprocess.STDOUT,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
    return process, log_path


def scroll_hint_text(above, below):
    """The line under the controls table: how many rows are out of view."""
    def rows(count):
        return f"{count} more control{'s' if count != 1 else ''}"
    how = "scroll with the mouse wheel or the scroll bar"
    if above and below:
        return f"\u25b2 {rows(above)} above, \u25bc {rows(below)} below: {how}."
    if below:
        return f"\u25bc {rows(below)} below: {how}."
    if above:
        return f"\u25b2 {rows(above)} above: scroll up to see them."
    return ""


class KeyDialog:
    """Asks for a control's keys: up to four key presses or mouse clicks in
    the box. The first press replaces the keys the control had."""

    def __init__(self, parent, control, current):
        self.result = None
        self.keys = [name for name in split_keys(current)]
        self.fresh = True
        self.window = window = tk.Toplevel(parent)
        window.title(f"Keys for {control.label}")
        window.transient(parent)
        window.resizable(False, False)
        body = ttk.Frame(window, padding=12)
        body.pack(fill="both", expand=True)
        ttk.Label(
            body, wraplength=360,
            text=f"Press up to {KEYS_PER_CONTROL} keys for {control.label}, or click a mouse "
                 "button inside the box. The first press replaces the current keys.",
        ).pack(anchor="w")
        self.shown = tk.StringVar(value=describe_keys(current))
        self.box = tk.Label(
            body, textvariable=self.shown, relief="sunken", width=40, height=3,
            takefocus=1, background="white",
        )
        self.box.pack(fill="x", pady=8)
        self.note = ttk.Label(body, text="")
        self.note.pack(anchor="w")
        buttons = ttk.Frame(body)
        buttons.pack(fill="x", pady=(8, 0))
        # Buttons take no focus, so Space and Return reach the box as keys.
        ttk.Button(buttons, text="Clear", command=self.clear, takefocus=0).pack(side="left")
        ttk.Button(buttons, text="Cancel", command=self.cancel, takefocus=0).pack(side="right")
        ttk.Button(buttons, text="OK", command=self.ok, takefocus=0).pack(side="right", padx=8)
        self.box.bind("<KeyPress>", self.on_key)
        self.box.bind("<ButtonPress>", self.on_button)
        window.protocol("WM_DELETE_WINDOW", self.cancel)
        self.box.focus_set()
        try:
            window.grab_set()
        except tk.TclError:
            pass                        # not viewable yet (a test); the dialog still works

    def on_key(self, event):
        self.press(KEY_FROM_VK.get(event.keycode))
        return "break"                  # not Tab traversal, not Alt menus

    def on_button(self, event):
        self.box.focus_set()
        self.press(KEY_FROM_TK_BUTTON.get(event.num))
        return "break"

    def press(self, key):
        if key is None:
            self.note.configure(text="The game can't read that key.")
            return
        if self.fresh:
            self.keys, self.fresh = [], False
        name = display_key(key)
        if any(framework_key(k) == key for k in self.keys):
            return
        if len(self.keys) >= KEYS_PER_CONTROL:
            self.note.configure(text=f"At most {KEYS_PER_CONTROL} keys; press Clear to start again.")
            return
        self.keys.append(name)
        self.note.configure(text="")
        self.shown.set(describe_keys(KEY_SEPARATOR.join(self.keys)))

    def clear(self):
        self.keys, self.fresh = [], False
        self.shown.set(describe_keys(""))

    def ok(self):
        self.result = list(self.keys)
        self.window.destroy()

    def cancel(self):
        self.window.destroy()


class Launcher:
    def __init__(self, root, path, values):
        self.root = root
        self.path = Path(path)
        self.executor = ThreadPoolExecutor(max_workers=1)
        self.future = None
        self.process = None
        self.log_path = None
        self.variables = {}
        self.boxes = {}
        self.notes = {}             # each setting's description label
        self.key_values = {}        # key_<control>: its keys as saved ("W|Numpad8")
        self.key_labels = {}        # key_<control>: the keys as shown
        self.key_buttons = {}
        self.pad_variables = {}     # pad_<control>: the controller input shown
        self.pad_boxes = {}
        settings = validate_settings(values)

        root.title("Brute Force Launcher")
        root.geometry("860x650")
        root.minsize(760, 540)
        root.protocol("WM_DELETE_WINDOW", self.close)

        header = ttk.Frame(root, padding=(16, 12, 16, 4))
        header.pack(fill="x")
        ttk.Label(header, text="Brute Force", font=("Segoe UI", 18, "bold")).pack(anchor="w")
        ttk.Label(
            header,
            text="Current bring-up path. Some rendering, input, audio, and gameplay behavior remains unverified.",
            wraplength=760,
        ).pack(anchor="w")

        notebook = ttk.Notebook(root)
        notebook.pack(fill="both", expand=True, padx=12, pady=8)
        frames = {}
        rows = {}
        for tab in ("Game", "Controls", "Display", "Audio", "Graphics", "Experimental"):
            frame = ttk.Frame(notebook, padding=12)
            frame.columnconfigure(0, weight=1)
            notebook.add(frame, text=tab)
            frames[tab] = frame
            rows[tab] = 0
            if tab in TAB_NOTES:
                ttk.Label(frame, text=TAB_NOTES[tab], wraplength=690).grid(
                    row=0, column=0, columnspan=2, sticky="w", pady=(0, 8)
                )
                rows[tab] = 1

        for setting in SETTINGS:
            frame = frames[setting.tab]
            row = rows[setting.tab]
            labels = dict(setting.choices)
            variable = tk.StringVar(value=labels[settings[setting.key]])
            self.variables[setting.key] = variable
            if setting.tab == "Controls":
                continue                # rows of the bindings table (build_controls)
            ttk.Label(frame, text=setting.label).grid(row=row, column=0, sticky="w", pady=(5, 0))
            box = ttk.Combobox(
                frame, textvariable=variable, values=list(labels.values()),
                state="readonly", width=28,
            )
            box.grid(row=row, column=1, sticky="e", padx=(12, 0), pady=(5, 0))
            note = ttk.Label(frame, text=setting.description, wraplength=690)
            note.grid(row=row + 1, column=0, columnspan=2, sticky="w", pady=(0, 5))
            self.notes[setting.key] = note
            self.boxes[setting.key] = box
            rows[setting.tab] += 2
        self.boxes["renderer"].bind("<<ComboboxSelected>>", self.refresh)
        self.build_controls(frames["Controls"], rows["Controls"], settings)

        # Footer and status are packed before the notebook, so a tall tab
        # cannot push the Play button out of the window.
        footer = ttk.Frame(root, padding=(12, 4, 12, 12))
        ttk.Button(footer, text="Restore defaults", command=self.defaults).pack(side="left")
        ttk.Button(footer, text="Save settings", command=self.save).pack(side="left", padx=8)
        self.log_button = ttk.Button(footer, text="Open last log", command=self.open_log, state="disabled")
        self.log_button.pack(side="left")
        self.play_button = ttk.Button(footer, text="Play", command=self.play)
        self.play_button.pack(side="right")
        self.status = ttk.Label(root, text="Settings are saved when you press Play.", padding=(12, 0, 12, 6))
        self.status.pack(fill="x", side="bottom", before=notebook)
        footer.pack(fill="x", side="bottom", before=notebook)
        self.refresh()

    def build_controls(self, frame, row, settings):
        """The bindings table: each control's keys and controller input."""
        frame.rowconfigure(row, weight=1)
        # A bordered box with the scroll bar against the table, and a line
        # under it counting the controls scrolled out of view, so it is plain
        # that the table scrolls.
        outer = ttk.Frame(frame, relief="solid", borderwidth=1)
        outer.grid(row=row, column=0, columnspan=2, sticky="nsw", pady=(8, 0))
        outer.rowconfigure(1, weight=1)
        # The headings stay above the scrolling rows; their columns are sized
        # to the table's below.
        header = ttk.Frame(outer, padding=(6, 4, 6, 0))
        header.grid(row=0, column=0, columnspan=2, sticky="ew")
        canvas = tk.Canvas(outer, highlightthickness=0, height=200)
        # The classic scroll bar, with arrow buttons: the themed one is a thin
        # line on Windows 11 until the pointer is over it.
        bar = tk.Scrollbar(outer, orient="vertical", command=canvas.yview)
        table = ttk.Frame(canvas, padding=(6, 4, 6, 4))
        table.bind("<Configure>", lambda _e: canvas.configure(scrollregion=canvas.bbox("all")))
        canvas.create_window((0, 0), window=table, anchor="nw")
        self.controls_canvas, self.controls_table = canvas, table
        self.scroll_hint = ttk.Label(frame, text="", font=("Segoe UI", 9, "bold"))
        self.scroll_hint.grid(row=row + 1, column=0, columnspan=2, sticky="w", pady=(2, 0))

        def scrolled(first, last):
            bar.set(first, last)
            self.show_scroll_hint()
        canvas.configure(yscrollcommand=scrolled)
        canvas.grid(row=1, column=0, sticky="nsw")
        bar.grid(row=1, column=1, sticky="ns")

        def wheel(event):
            canvas.yview_scroll(-1 if event.delta > 0 else 1, "units")
        canvas.bind("<Enter>", lambda _e: canvas.bind_all("<MouseWheel>", wheel))
        canvas.bind("<Leave>", lambda _e: canvas.unbind_all("<MouseWheel>"))

        headings = ("Xbox control", "Game action", "Keyboard and mouse", "", "Controller")
        for column, text in enumerate(headings):
            ttk.Label(header, text=text, font=("Segoe UI", 9, "bold")).grid(
                row=0, column=column, sticky="w", padx=(0, 12), pady=(0, 4)
            )
        self.controls_header = header
        pad_labels = [PAD_NONE_LABEL, *PAD_SOURCES]
        for index, control in enumerate(CONTROLS, start=1):
            ttk.Label(table, text=control.label).grid(row=index, column=0, sticky="w", padx=(0, 12))
            ttk.Label(table, text=control.action, wraplength=210).grid(
                row=index, column=1, sticky="w", padx=(0, 12)
            )
            key = f"key_{control.name}"
            self.key_values[key] = settings[key]
            self.key_labels[key] = tk.StringVar(value=describe_keys(settings[key]))
            ttk.Label(table, textvariable=self.key_labels[key], width=22).grid(
                row=index, column=2, sticky="w", padx=(0, 6)
            )
            button = ttk.Button(table, text="Change...", command=lambda c=control: self.change_keys(c))
            button.grid(row=index, column=3, sticky="w", padx=(0, 12), pady=1)
            self.key_buttons[key] = button
            if control.pad:
                pad = f"pad_{control.name}"
                self.pad_variables[pad] = tk.StringVar(value=pad_label(settings[pad]))
                box = ttk.Combobox(
                    table, textvariable=self.pad_variables[pad], values=pad_labels,
                    state="readonly", width=18,
                )
                box.grid(row=index, column=4, sticky="w")
                self.pad_boxes[pad] = box
        # The sticks of a controller are routed whole, at the end of the table.
        for index, setting in enumerate(
                (BY_KEY[key] for key in PAD_STICK_SETTINGS), start=len(CONTROLS) + 1):
            ttk.Label(table, text=setting.label.removeprefix("Controller: ").capitalize()).grid(
                row=index, column=0, columnspan=4, sticky="w", pady=(6 if index == len(CONTROLS) + 1 else 0, 0)
            )
            box = ttk.Combobox(
                table, textvariable=self.variables[setting.key],
                values=[label for _, label in setting.choices], state="readonly", width=18,
            )
            box.grid(row=index, column=4, sticky="w", pady=(6 if index == len(CONTROLS) + 1 else 0, 0))
            self.boxes[setting.key] = box
        table.update_idletasks()
        header.update_idletasks()
        for column in range(len(headings)):
            width = max(table.grid_bbox(column, 1, column, table.grid_size()[1] - 1)[2],
                        header.grid_bbox(column, 0)[2])
            table.columnconfigure(column, minsize=width)
            header.columnconfigure(column, minsize=width)
        table.update_idletasks()
        canvas.configure(width=table.winfo_reqwidth())
        # Mouse aim, under the table and always in view.
        mouse = ttk.Frame(frame)
        mouse.grid(row=row + 2, column=0, columnspan=2, sticky="ew", pady=(8, 0))
        mouse.columnconfigure(1, weight=1)
        for index, key in enumerate(MOUSE_SETTINGS):
            setting = BY_KEY[key]
            ttk.Label(mouse, text=setting.label).grid(row=index, column=0, sticky="w", padx=(0, 12))
            box = ttk.Combobox(
                mouse, textvariable=self.variables[key],
                values=[label for _, label in setting.choices], state="readonly", width=24,
            )
            box.grid(row=index, column=1, sticky="w", pady=1)
            self.boxes[key] = box
        self.boxes["mouse_aim"].bind("<<ComboboxSelected>>", self.refresh)
        ttk.Label(mouse, text=BY_KEY["mouse_aim"].description, wraplength=690).grid(
            row=len(MOUSE_SETTINGS), column=0, columnspan=2, sticky="w", pady=(2, 0)
        )
        ttk.Button(frame, text="Reset controls", command=self.reset_controls).grid(
            row=row + 3, column=0, sticky="w", pady=(8, 0)
        )

    def show_scroll_hint(self):
        """Count the table's rows above and below the visible part."""
        canvas, table = self.controls_canvas, self.controls_table
        top = canvas.canvasy(0)
        bottom = canvas.canvasy(canvas.winfo_height())
        above = below = 0
        for row in range(1, table.grid_size()[1]):
            _x, y, _w, height = table.grid_bbox(0, row)
            if height <= 0:
                continue
            if y + height / 2 < top:
                above += 1
            elif y + height / 2 > bottom:
                below += 1
        self.scroll_hint.configure(text=scroll_hint_text(above, below))

    def aim_on(self):
        return self.variables["mouse_aim"].get() == dict(BY_KEY["mouse_aim"].choices)["1"]

    def shown_keys(self):
        """The keys as the game will get them, mouse-aim trigger buttons included."""
        return effective_bindings({**self.key_values, "mouse_aim": "1" if self.aim_on() else "0"})

    def show_keys(self):
        for key, value in self.shown_keys().items():
            self.key_labels[key].set(describe_keys(value))

    def change_keys(self, control):
        dialog = KeyDialog(self.root, control, self.shown_keys()[f"key_{control.name}"])
        self.root.wait_window(dialog.window)
        if dialog.result is not None:
            self.assign_keys(control, dialog.result)

    def assign_keys(self, control, names):
        """Give a control these keys, taking them off any other control."""
        chosen = {framework_key(name) for name in names} - {None}
        before = self.shown_keys()
        for other in CONTROLS:
            if other is not control:
                key = f"key_{other.name}"
                kept = [name for name in split_keys(self.key_values[key])
                        if framework_key(name) not in chosen]
                self.key_values[key] = KEY_SEPARATOR.join(kept)
        # The defaults with the mouse-aim button are kept as the defaults, so
        # the button still follows the Mouse aim switch.
        button = MOUSE_AIM_BUTTONS.get(control.name)
        value = KEY_SEPARATOR.join(names)
        if (button and self.aim_on()
                and _framework_keys(value) == _framework_keys(f"{control.keys}{KEY_SEPARATOR}{button}")):
            value = control.keys
        self.key_values[f"key_{control.name}"] = value
        after = self.shown_keys()
        self.show_keys()
        taken = [other.label for other in CONTROLS if other is not control
                 and before[f"key_{other.name}"] != after[f"key_{other.name}"]]
        message = f"{control.label}: {describe_keys(after[f'key_{control.name}'])}."
        if taken:
            message += f" Taken from {', '.join(taken)}."
        self.status.configure(text=message)

    def set_keys(self, control, names):
        self.key_values[f"key_{control.name}"] = KEY_SEPARATOR.join(names)
        self.show_keys()

    def reset_controls(self, announce=True):
        for control in CONTROLS:
            self.set_keys(control, split_keys(control.keys))
            if control.pad:
                self.pad_variables[f"pad_{control.name}"].set(pad_label(control.pad))
        for key in (*PAD_STICK_SETTINGS, *MOUSE_SETTINGS):
            self.variables[key].set(dict(BY_KEY[key].choices)[BY_KEY[key].default])
        self.refresh()
        if announce:
            self.status.configure(text="Controls reset; save them or press Play.")

    def current_settings(self):
        result = {}
        for setting in SETTINGS:
            label = self.variables[setting.key].get()
            values = {text: value for value, text in setting.choices}
            if label not in values:
                raise LauncherError(f"Invalid selection for {setting.label}: {label!r}")
            result[setting.key] = values[label]
        result.update(self.key_values)
        for pad, variable in self.pad_variables.items():
            result[pad] = pad_value(variable.get())
        return validate_settings(result)

    def refresh(self, _event=None):
        labels = {text: value for value, text in BY_KEY["renderer"].choices}
        renderer = labels[self.variables["renderer"].get()]
        for setting in SETTINGS:
            if setting.renderers == RENDERERS:
                continue
            reason = unused_reason(setting, renderer)
            self.boxes[setting.key].configure(state="disabled" if reason else "readonly")
            self.notes[setting.key].configure(
                text=setting.description + (f" {reason}" if reason else "")
            )
        aim = self.aim_on()
        for key in MOUSE_SETTINGS[1:]:
            self.boxes[key].configure(state="readonly" if aim else "disabled")
        self.show_keys()

    def defaults(self):
        for setting in SETTINGS:
            self.variables[setting.key].set(dict(setting.choices)[setting.default])
        self.reset_controls(announce=False)
        self.refresh()
        self.status.configure(text="Defaults restored; save them or press Play.")

    def save(self):
        try:
            save_settings(self.path, self.current_settings())
        except (OSError, LauncherError) as exc:
            messagebox.showerror("Brute Force", f"Could not save settings:\n{exc}", parent=self.root)
            return False
        self.status.configure(text=f"Settings saved to {self.path}")
        return True

    def play(self):
        if self.future is not None or self.process is not None or not self.save():
            return
        self.play_button.configure(state="disabled")
        self.status.configure(text="Validating the build and starting the game...")
        self.future = self.executor.submit(start_game, self.current_settings())
        self.root.after(100, self.check_start)

    def check_start(self):
        if not self.future.done():
            self.root.after(100, self.check_start)
            return
        error = self.future.exception()
        if error is not None:
            self.future = None
            self.play_button.configure(state="normal")
            self.status.configure(text="The game did not start.")
            messagebox.showerror(
                "Brute Force", f"Could not start the game:\n{type(error).__name__}: {error}",
                parent=self.root,
            )
            return
        self.process, self.log_path = self.future.result()
        self.future = None
        self.log_button.configure(state="normal")
        self.status.configure(text=f"Game running. Output: {self.log_path}")
        self.root.withdraw()
        self.root.after(500, self.watch_game)

    def watch_game(self):
        code = self.process.poll()
        if code is None:
            self.root.after(500, self.watch_game)
            return
        self.process = None
        self.root.deiconify()
        self.play_button.configure(state="normal")
        self.status.configure(text=f"Game exited with code {code}. Output: {self.log_path}")
        if code:
            failure = vulkan_startup_failure(self.log_path)
            if failure:
                message = (f"Vulkan could not start: {failure}\n\nChoose Direct3D 11 as the "
                           f"renderer to play without it.\n\nLog: {self.log_path}")
            else:
                message = f"The game exited with code {code}.\n\nLog: {self.log_path}"
            messagebox.showerror("Brute Force", message, parent=self.root)

    def open_log(self):
        try:
            os.startfile(self.log_path)
        except OSError as exc:
            messagebox.showerror("Brute Force", f"Could not open the log:\n{exc}", parent=self.root)

    def close(self):
        if self.future is not None and not self.future.done():
            messagebox.showinfo("Brute Force", "Please wait for the launch to finish.", parent=self.root)
            return
        self.executor.shutdown(wait=False)
        self.root.destroy()


# Exit codes of --play when the game cannot start; recomplauncher.json explains them.
PLAY_START_FAILED = 120
PLAY_SETTINGS_INVALID = 121
PLAY_VULKAN_FAILED = 122


def play(config=None, log_path=None, base_env=None):
    """Start the game with the saved settings and wait for it to close.

    The game's output goes to bruteforce.log in the data folder's logs folder
    unless log_path is given.
    """
    try:
        values = load_settings(settings_path(base_env))
        if config is not None:
            values = {**values, "config": config}
        if log_path is None:
            log_path = build.data_paths(build.data_dir(base_env))["logs"] / "bruteforce.log"
        process, log = start_game(values, base_env, log_path)
    except (LauncherError, json.JSONDecodeError) as exc:
        print(f"Error: settings: {exc}", file=sys.stderr)
        return PLAY_SETTINGS_INVALID
    except (build.BuildError, OSError) as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return PLAY_START_FAILED
    print(f"Game output: {log}", flush=True)
    code = process.wait()
    if code and values["renderer"] == "vulkan":
        failure = vulkan_startup_failure(log)
        if failure:
            print(f"Error: Vulkan could not start: {failure}", file=sys.stderr)
            return PLAY_VULKAN_FAILED
    return code


def run_headless(argv):
    parser = argparse.ArgumentParser(
        prog="Brute Force.cmd",
        description="Set up or start Brute Force without the launcher window, for other launchers.",
    )
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument(
        "--prepare", action="store_true",
        help="set the game up without prompts and print progress lines",
    )
    mode.add_argument(
        "--play", action="store_true", help="start the game with the saved launcher settings",
    )
    parser.add_argument(
        "--game", metavar="XISO",
        help="with --prepare: the disc image; omit to reuse the files already extracted",
    )
    parser.add_argument("--config", choices=("Release", "Debug", "RelWithDebInfo"))
    parser.add_argument(
        "--log", metavar="FILE", type=Path,
        help="with --play: write the game's output here instead of the data folder's logs",
    )
    parser.add_argument(
        "--data", metavar="DIR", type=Path,
        help="with --play: the folder for settings, saves, caches and logs "
             "(default: BRUTEFORCE_DATA, RECOMPLAUNCHER_DATA, then %%LOCALAPPDATA%%\\BruteForce)",
    )
    args = parser.parse_args(argv)
    if args.prepare:
        for name in ("log", "data"):
            if getattr(args, name) is not None:
                parser.error(f"--{name} is only used with --play")
        command = ["prepare", "--config", args.config or "Release"]
        if args.game:
            command += ["--disc", args.game]
        return build.main(command)
    if args.game is not None:
        parser.error("--game is only used with --prepare")
    env = None
    if args.data is not None:
        env = {**os.environ, "BRUTEFORCE_DATA": str(args.data.resolve())}
    return play(args.config, args.log, env)


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if argv:
        return run_headless(argv)
    root = tk.Tk()
    try:
        path = settings_path()
        values = load_settings(path)
    except (OSError, ValueError) as exc:
        root.withdraw()
        messagebox.showerror(
            "Brute Force",
            f"Could not load launcher settings:\n{exc}\n\n"
            "The existing settings file was not changed. Correct or remove it before retrying.",
            parent=root,
        )
        root.destroy()
        return 1
    Launcher(root, path, values)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
