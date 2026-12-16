import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import tkinter as tk

import pytest


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import launcher


@pytest.mark.skipif(sys.platform != "win32", reason="Windows batch launcher")
def test_batch_starts_launcher_from_another_directory(tmp_path):
    pythonw = Path(sys.executable).with_name("pythonw.exe")
    if not pythonw.is_file():
        pytest.skip("pythonw.exe is unavailable")

    root = tmp_path / "Brute Force launcher"
    root.mkdir()
    for name in ("Brute Force.bat", "Brute Force.cmd"):
        shutil.copyfile(ROOT / name, root / name)
    tools = root / "tools"
    tools.mkdir()
    marker = tmp_path / "launcher-started.json"
    (tools / "launcher.py").write_text(
        "import json, os\n"
        "from pathlib import Path\n"
        "Path(os.environ['BRUTEFORCE_BATCH_TEST_MARKER']).write_text("
        "json.dumps({'cwd': os.getcwd(), 'script': __file__}), encoding='utf-8')\n",
        encoding="utf-8",
    )
    env = os.environ.copy()
    env["PATH"] = str(pythonw.parent) + os.pathsep + env.get("PATH", "")
    env["BRUTEFORCE_BATCH_TEST_MARKER"] = str(marker)
    result = subprocess.run(
        [env["COMSPEC"], "/d", "/c", str(root / "Brute Force.bat")],
        cwd=tmp_path, env=env, capture_output=True, text=True, timeout=10,
    )
    assert result.returncode == 0, f"{result.stdout}\n{result.stderr}"
    deadline = time.monotonic() + 10
    while not marker.exists() and time.monotonic() < deadline:
        time.sleep(0.01)
    assert marker.exists(), "The batch file did not start the launcher"
    started = json.loads(marker.read_text(encoding="utf-8"))
    assert Path(started["cwd"]).resolve() == root.resolve()
    assert Path(started["script"]).resolve() == (tools / "launcher.py").resolve()


def test_settings_round_trip_and_missing_defaults(tmp_path):
    path = tmp_path / "BruteForce" / "settings.json"
    assert launcher.load_settings(path) == launcher.DEFAULTS
    assert launcher.DEFAULTS["renderer"] == "d3d11"
    values = {**launcher.DEFAULTS, "renderer": "d3d11", "shader_cache": "1", "vsync": "0"}
    launcher.save_settings(path, values)
    assert launcher.load_settings(path) == values
    data = json.loads(path.read_text(encoding="utf-8"))
    assert data == {"version": 7, "settings": values}
    path.write_text('{"version": 1, "settings": {"renderer": "cpu"}}', encoding="utf-8")
    assert launcher.load_settings(path) == {
        **launcher.DEFAULTS, "renderer": "cpu", "hardware_renderer": "0",
    }
    path.write_text(
        '{"version": 1, "settings": {"program_near_zero": "inherit"}}', encoding="utf-8"
    )
    assert launcher.load_settings(path)["program_near_zero"] == "hud"
    path.write_text(
        '{"version": 3, "settings": {"audio_dsp": "xemu"}}', encoding="utf-8"
    )
    assert launcher.load_settings(path)["audio_dsp"] == "fold"
    path.write_text(
        '{"version": 4, "settings": {"audio_dsp": "xemu"}}', encoding="utf-8"
    )
    assert launcher.load_settings(path)["audio_dsp"] == "xemu"
    # Version 4 saved every key, so its old defaults move to the new ones.
    path.write_text(
        '{"version": 4, "settings": {"visibility": "sync", "shader_cache": "0"}}',
        encoding="utf-8",
    )
    moved = launcher.load_settings(path)
    assert (moved["visibility"], moved["shader_cache"]) == ("async", "1")
    path.write_text('{"version": 4, "settings": {}}', encoding="utf-8")
    moved = launcher.load_settings(path)
    assert (moved["visibility"], moved["shader_cache"]) == ("async", "1")
    # From version 5 a saved choice of synchronous or no cache is kept.
    path.write_text(
        '{"version": 5, "settings": {"visibility": "sync", "shader_cache": "0"}}',
        encoding="utf-8",
    )
    kept = launcher.load_settings(path)
    assert (kept["visibility"], kept["shader_cache"]) == ("sync", "0")
    # Files saved before the language setting start in English.
    assert kept["language"] == "en"
    path.write_text('{"version": 5, "settings": {"language": "es"}}', encoding="utf-8")
    assert launcher.load_settings(path)["language"] == "es"


def test_old_480p_setting_moves_to_4k_once(tmp_path):
    path = tmp_path / "settings.json"

    def upgrade(settings, version=5):
        path.write_text(json.dumps({"version": version, "settings": settings}), encoding="utf-8")
        return launcher.load_settings(path)["resolution"]

    # Up to v0.1.5 every key was saved, and 480p was the default.
    assert upgrade({"resolution": "1"}) == "4.5"
    assert upgrade({"resolution": "1"}, version=3) == "4.5"
    assert upgrade({}) == "4.5"
    # Other choices are kept, and 480p stays where the 480p-only aliases need it.
    assert upgrade({"resolution": "2.25"}) == "2.25"
    assert upgrade({"resolution": "1", "depth_texture": "1"}) == "1"
    assert upgrade({"stencil_alias": "1"}) == "1"
    # The upgrade is written back once, so a later choice of 480p is kept even
    # when another launcher edits the settings without changing the version.
    upgrade({"resolution": "1"})
    data = json.loads(path.read_text(encoding="utf-8"))
    assert (data["version"], data["settings"]["resolution"]) == (7, "4.5")
    data["settings"]["resolution"] = "1"
    path.write_text(json.dumps(data), encoding="utf-8")
    assert launcher.load_settings(path)["resolution"] == "1"
    # A version 5 choice of synchronous reports or no cache is still kept.
    path.write_text('{"version": 5, "settings": {"visibility": "sync", "shader_cache": "0"}}',
                    encoding="utf-8")
    kept = launcher.load_settings(path)
    assert (kept["visibility"], kept["shader_cache"]) == ("sync", "0")

@pytest.mark.parametrize("data", [
    "not json",
    "[]",
    '{"version": 8, "settings": {}}',
    '{"version": 7, "settings": {"hardware_renderer": "2"}}',
    '{"version": 7, "settings": {"renderer": "d3d12"}}',
    '{"version": 0, "settings": {}}',
    '{"version": true, "settings": {}}',
    '{"version": 1, "settings": {"unexpected": "1"}}',
    '{"version": 1, "settings": {"vsync": true}}',
    '{"version": 1, "settings": {"window_scale": "9"}}',
    '{"version": 1, "settings": {"program_near_zero": "invalid"}}',
    '{"version": 5, "settings": {"language": "pt"}}',
    '{"version": 5, "settings": {"language": "5"}}',
    '{"version": 5, "settings": {"texture_filtering": "1"}}',
])
def test_invalid_settings_are_reported_and_left_unchanged(tmp_path, data):
    path = tmp_path / "settings.json"
    path.write_text(data, encoding="utf-8")
    with pytest.raises(ValueError):
        launcher.load_settings(path)
    assert path.read_text(encoding="utf-8") == data


def test_settings_path_uses_local_app_data(tmp_path):
    assert launcher.settings_path({"LOCALAPPDATA": str(tmp_path)}) == (
        tmp_path / "BruteForce" / "settings.json"
    )
    with pytest.raises(launcher.LauncherError, match="LOCALAPPDATA"):
        launcher.settings_path({})


def test_launcher_maps_every_setting_and_preserves_unrelated_environment():
    values = {
        "language": "es", "config": "Debug", "renderer": "d3d11", "window": "fullscreen",
        "window_scale": "3", "present_filter": "point", "vsync": "0",
        "resolution": "1",
        "gpu_vsh": "0", "gpu_textures": "0", "shader_cache": "1",
        "window_clip": "1", "program_near_zero": "1", "visibility": "async", "depth_texture": "1",
        "stencil_alias": "1", "direct_present": "1", "texture_filtering": "aniso",
    }
    original = {"RECOMP_GPU": "null", "RECOMP_PRESENT_VSYNC": "1", "UNRELATED": "keep"}
    env = launcher.game_environment(values, original)
    assert env == {
        "UNRELATED": "keep", "RECOMP_LANGUAGE": "es",
        "RECOMP_GPU": "d3d11", "RECOMP_FULLSCREEN": "1",
        "RECOMP_WINDOW_SCALE": "3", "RECOMP_PRESENT_FILTER": "point",
        "RECOMP_PRESENT_FSR_SHARPNESS": "0.2", "RECOMP_GPU_UPSCALE": "catmull",
        "RECOMP_GPU_FSR_SHARPNESS": "0.2",
        "RECOMP_PRESENT_VSYNC": "0", "RECOMP_GPU_VSH": "0",
        "RECOMP_AUDIO": "1", "RECOMP_APU_DSP": "fold",
        "RECOMP_GPU_TEX_DECODE": "0", "RECOMP_GPU_PSCACHE": "1",
        "RECOMP_WINDOW_CLIP": "1", "RECOMP_PROGRAM_NEAR_ZERO": "1", "RECOMP_GPU_ZPASS": "async",
        "RECOMP_GPU_DEPTH_TEXTURE": "1", "RECOMP_GPU_STENCIL_ALIAS": "1",
        "RECOMP_GPU_SCALE": "1", "RECOMP_GPU_DIRECT_PRESENT": "1",
        "RECOMP_GPU_MIPS": "1", "RECOMP_GPU_ANISO": "1", "RECOMP_MKB": "0",
    }
    assert original == {"RECOMP_GPU": "null", "RECOMP_PRESENT_VSYNC": "1", "UNRELATED": "keep"}
    defaults = launcher.game_environment({}, {})
    assert defaults["RECOMP_LANGUAGE"] == "en"
    assert launcher.game_environment({}, {"RECOMP_LANGUAGE": "de"})["RECOMP_LANGUAGE"] == "en"
    assert defaults["RECOMP_GPU"] == "d3d11"
    assert "RECOMP_D3D11_WARP" not in defaults
    assert defaults["RECOMP_GPU_PSCACHE"] == "1"
    assert defaults["RECOMP_AUDIO"] == "1"
    assert defaults["RECOMP_APU_DSP"] == "fold"
    assert defaults["RECOMP_GPU_SCALE"] == "4.5"
    assert defaults["RECOMP_GPU_DIRECT_PRESENT"] == "1"
    guest = launcher.game_environment({"resolution": "1"}, {})
    assert (guest["RECOMP_GPU_SCALE"], guest["RECOMP_GPU_DIRECT_PRESENT"]) == ("1", "0")
    assert defaults["RECOMP_GPU_STENCIL_ALIAS"] == "0"
    assert defaults["RECOMP_GPU_ZPASS"] == "async"
    assert defaults["RECOMP_PROGRAM_NEAR_ZERO"] == "hud"
    assert (defaults["RECOMP_GPU_MIPS"], defaults["RECOMP_GPU_ANISO"]) == ("1", "0")
    off = launcher.game_environment({"texture_filtering": "0"}, {})
    assert (off["RECOMP_GPU_MIPS"], off["RECOMP_GPU_ANISO"]) == ("0", "0")
    mips = launcher.game_environment({"texture_filtering": "mips"}, {"RECOMP_GPU_ANISO": "1"})
    assert (mips["RECOMP_GPU_MIPS"], mips["RECOMP_GPU_ANISO"]) == ("1", "0")
    native = launcher.game_environment({"resolution": "native", "direct_present": "0"}, {})
    assert native["RECOMP_GPU_SCALE"] == "native"
    assert native["RECOMP_GPU_DIRECT_PRESENT"] == "1"
    simple = launcher.game_environment({"audio": "0", "audio_dsp": "fold"}, {})
    assert simple["RECOMP_AUDIO"] == "0"
    assert simple["RECOMP_APU_DSP"] == "fold"
    for alias in ("depth_texture", "stencil_alias"):
        with pytest.raises(launcher.LauncherError, match="depth or stencil aliases"):
            launcher.game_environment({"resolution": "2.25", alias: "1"}, {})


UPSCALE_VARIABLES = (
    "RECOMP_PRESENT_FILTER", "RECOMP_GPU_UPSCALE",
    "RECOMP_PRESENT_FSR_SHARPNESS", "RECOMP_GPU_FSR_SHARPNESS",
)


def test_upscaling_choice_sets_the_presenter_and_the_gpu_resolve():
    def upscale(values, base=None):
        env = launcher.game_environment(values, base or {})
        return tuple(env[name] for name in UPSCALE_VARIABLES)

    # Smooth stays the default until FSR 1 has been reviewed in play.
    assert launcher.BY_KEY["present_filter"].default == "linear"
    assert upscale({}) == ("linear", "catmull", "0.2", "0.2")
    assert upscale({"present_filter": "point"}) == ("point", "catmull", "0.2", "0.2")
    assert upscale({"present_filter": "fsr1"}) == ("fsr1", "fsr1", "0.2", "0.2")
    assert upscale({"present_filter": "fsr1", "fsr_sharpness": "2"}) == ("fsr1", "fsr1", "2", "2")
    # The launcher decides all four, whatever the environment held.
    inherited = dict.fromkeys(UPSCALE_VARIABLES, "1.5")
    assert upscale({}, inherited) == ("linear", "catmull", "0.2", "0.2")
    for value in ("fsr", "catmull"):
        with pytest.raises(launcher.LauncherError, match="present_filter"):
            launcher.game_environment({"present_filter": value}, {})
    for value in ("0.3", "-1", "3"):
        with pytest.raises(launcher.LauncherError, match="fsr_sharpness"):
            launcher.game_environment({"fsr_sharpness": value}, {})


def test_vulkan_sends_its_options_and_turns_off_the_ones_it_does_not_use():
    values = {
        "renderer": "vulkan", "resolution": "2.25", "gpu_vsh": "0", "visibility": "sync",
        "texture_filtering": "aniso", "present_filter": "fsr1",
        # Saved for Direct3D 11; Vulkan would stop at startup or ignore them.
        "gpu_textures": "1", "shader_cache": "1", "depth_texture": "1",
        "stencil_alias": "1", "direct_present": "1",
    }
    env = launcher.game_environment(values, {"RECOMP_VULKAN_PRESENT": "0"})
    assert {name: env[name] for name in (
        "RECOMP_GPU", "RECOMP_VULKAN_PRESENT", "RECOMP_GPU_SCALE", "RECOMP_GPU_VSH",
        "RECOMP_GPU_ZPASS", "RECOMP_GPU_MIPS", "RECOMP_GPU_ANISO", "RECOMP_GPU_UPSCALE",
        "RECOMP_PRESENT_FILTER", "RECOMP_GPU_TEX_DECODE", "RECOMP_GPU_PSCACHE",
        "RECOMP_GPU_DEPTH_TEXTURE", "RECOMP_GPU_STENCIL_ALIAS", "RECOMP_GPU_DIRECT_PRESENT",
    )} == {
        "RECOMP_GPU": "vulkan", "RECOMP_VULKAN_PRESENT": "1", "RECOMP_GPU_SCALE": "2.25",
        "RECOMP_GPU_VSH": "0", "RECOMP_GPU_ZPASS": "sync", "RECOMP_GPU_MIPS": "1",
        "RECOMP_GPU_ANISO": "1", "RECOMP_GPU_UPSCALE": "fsr1", "RECOMP_PRESENT_FILTER": "fsr1",
        "RECOMP_GPU_TEX_DECODE": "0", "RECOMP_GPU_PSCACHE": "0",
        "RECOMP_GPU_DEPTH_TEXTURE": "0", "RECOMP_GPU_STENCIL_ALIAS": "0",
        "RECOMP_GPU_DIRECT_PRESENT": "0",
    }
    # The saved Direct3D 11 choices are kept for when it is chosen again.
    assert values["gpu_textures"] == "1"
    assert launcher.game_environment({"renderer": "d3d11"}, {})["RECOMP_GPU_TEX_DECODE"] == "1"
    assert "RECOMP_VULKAN_PRESENT" not in launcher.game_environment({}, {})


def test_every_option_a_renderer_does_not_use_says_why():
    assert launcher.BY_KEY["renderer"].choices[-1] == ("vulkan", "Vulkan (experimental)")
    assert launcher.BY_KEY["renderer"].default == "d3d11"
    for setting in launcher.SETTINGS:
        for renderer in launcher.RENDERERS:
            reason = launcher.unused_reason(setting, renderer)
            assert (reason is None) == (renderer in setting.renderers), (setting.key, renderer)
    vulkan = {s.key for s in launcher.SETTINGS if launcher.unused_reason(s, "vulkan")}
    assert vulkan == {"gpu_textures", "shader_cache", "depth_texture", "stencil_alias",
                      "direct_present"}
    assert "CPU" in launcher.unused_reason(launcher.BY_KEY["gpu_textures"], "vulkan")


def test_hardware_renderer_follows_the_renderer(tmp_path):
    for renderer, hardware in (("cpu", "0"), ("d3d11", "1"), ("vulkan", "1")):
        assert launcher.validate_settings(
            {"renderer": renderer, "hardware_renderer": "0" if hardware == "1" else "1"}
        )["hardware_renderer"] == hardware
    # A version 6 file gains it once, written back for RecompLauncher.
    path = tmp_path / "settings.json"
    path.write_text('{"version": 6, "settings": {"renderer": "cpu"}}', encoding="utf-8")
    assert launcher.load_settings(path)["hardware_renderer"] == "0"
    data = json.loads(path.read_text(encoding="utf-8"))
    assert (data["version"], data["settings"]["hardware_renderer"]) == (7, "0")
    assert data["settings"]["renderer"] == "cpu"


VULKAN_FAILURE = (
    "[GPU] explicit Vulkan startup unavailable at device: "
    "no Vulkan 1.3 device: last rejected: missing samplerAnisotropy\n"
)


def test_vulkan_startup_failure_is_read_from_the_log(tmp_path):
    log = tmp_path / "game.log"
    log.write_text("Brute Force launcher: game stdout and stderr\n" + VULKAN_FAILURE, encoding="utf-8")
    assert launcher.vulkan_startup_failure(log) == (
        "no Vulkan 1.3 device: last rejected: missing samplerAnisotropy "
        "(unavailable at stage device)"
    )
    log.write_text("[GPU] explicit Vulkan startup invalid configuration at options: "
                   "RECOMP_GPU_TEX_DECODE=1 is not supported\n", encoding="utf-8")
    assert launcher.vulkan_startup_failure(log).endswith("(invalid configuration at stage options)")
    log.write_text("Guest entry point returned\n", encoding="utf-8")
    assert launcher.vulkan_startup_failure(log) is None
    assert launcher.vulkan_startup_failure(tmp_path / "missing.log") is None


def test_headless_play_reports_a_vulkan_startup_failure(tmp_path, monkeypatch, capsys):
    env = {"LOCALAPPDATA": str(tmp_path)}
    log = tmp_path / "bruteforce.log"

    class Failed:
        def wait(self):
            return 1

    def start(values, base_env, log_path):
        log_path.write_text(VULKAN_FAILURE, encoding="utf-8")
        return Failed(), log_path

    monkeypatch.setattr(launcher, "start_game", start)
    launcher.save_settings(launcher.settings_path(env), {**launcher.DEFAULTS, "renderer": "vulkan"})
    assert launcher.play(None, log, env) == launcher.PLAY_VULKAN_FAILED
    assert "Vulkan could not start: no Vulkan 1.3 device" in capsys.readouterr().err
    # Another renderer's exit code passes through, whatever the log says.
    launcher.save_settings(launcher.settings_path(env), launcher.DEFAULTS)
    assert launcher.play(None, log, env) == 1


def test_fsr_sharpness_choices_are_in_both_parsers_range():
    # xboxrecomp's presenter and the D3D11 resolve take 0 to 2 stops.
    for value in dict(launcher.BY_KEY["fsr_sharpness"].choices):
        assert 0.0 <= float(value) <= 2.0


@pytest.mark.parametrize("resolution", ["1", "1.5", "2.25", "3", "4.5"])
def test_fixed_resolution_clears_inherited_native_output(resolution):
    original = {
        "RECOMP_GPU_OUTPUT": "3840x2160",
        "recomp_gpu_output": "1920x1080",
        "UNRELATED": "keep",
    }
    env = launcher.game_environment({"resolution": resolution}, original)
    assert not any(key.upper() == "RECOMP_GPU_OUTPUT" for key in env)
    assert env["UNRELATED"] == "keep"
    assert original["RECOMP_GPU_OUTPUT"] == "3840x2160"
    assert original["recomp_gpu_output"] == "1920x1080"
    assert launcher.game_environment(
        {"resolution": "native"}, original
    )["RECOMP_GPU_OUTPUT"] == "3840x2160"


def test_program_near_plane_defaults_to_hud_safe_and_can_inherit_or_override():
    original = {"RECOMP_PROGRAM_NEAR_ZERO": "1"}
    assert launcher.game_environment({}, original)["RECOMP_PROGRAM_NEAR_ZERO"] == "hud"
    assert launcher.game_environment(
        {"program_near_zero": "inherit"}, original
    )["RECOMP_PROGRAM_NEAR_ZERO"] == "1"
    assert launcher.game_environment(
        {"program_near_zero": "0"}, original
    )["RECOMP_PROGRAM_NEAR_ZERO"] == "0"
    assert original == {"RECOMP_PROGRAM_NEAR_ZERO": "1"}
    with pytest.raises(launcher.LauncherError, match="RECOMP_CLIP_NEAR_Z"):
        launcher.game_environment({"program_near_zero": "1"}, {"RECOMP_CLIP_NEAR_Z": "0"})
    with pytest.raises(launcher.LauncherError, match="RECOMP_CLIP_NEAR_Z"):
        launcher.game_environment({"program_near_zero": "hud"}, {"RECOMP_CLIP_NEAR_Z": "0"})


def test_start_uses_validated_tutorial_launch_and_separate_log(tmp_path, monkeypatch):
    calls = {}
    boot = tmp_path / "boot"
    boot.mkdir()

    def prepare(**kwargs):
        calls["prepare"] = kwargs
        return ["game.exe", "disc"], boot, kwargs["base_env"]

    def popen(command, **kwargs):
        calls["command"] = command
        calls["popen"] = kwargs
        kwargs["stdout"].write("game output\n")
        return "process"

    monkeypatch.setattr(launcher.build, "prepare_game_run", prepare)
    monkeypatch.setattr(launcher.subprocess, "Popen", popen)
    process, log_path = launcher.start_game(
        {"config": "Debug", "renderer": "d3d11", "shader_cache": "1"}, {"KEEP": "yes"}
    )
    assert process == "process"
    assert calls["prepare"]["config"] == "Debug"
    assert calls["prepare"]["experimental_tutorial"] is True
    assert calls["popen"]["env"]["RECOMP_GPU"] == "d3d11"
    assert calls["popen"]["env"]["RECOMP_GPU_PSCACHE"] == "1"
    assert calls["popen"]["env"]["RECOMP_AUDIO"] == "1"
    assert calls["popen"]["env"]["RECOMP_APU_DSP"] == "fold"
    assert calls["popen"]["env"]["KEEP"] == "yes"
    assert calls["command"] == ["game.exe", "disc"]
    assert calls["popen"]["cwd"] == boot
    assert log_path.read_text(encoding="utf-8").endswith("game output\n")


def test_start_failure_is_not_reported_as_success(tmp_path, monkeypatch):
    monkeypatch.setattr(
        launcher.build, "prepare_game_run", lambda **kwargs: (["missing.exe"], tmp_path, {})
    )

    def fail(*args, **kwargs):
        raise OSError("cannot start")

    monkeypatch.setattr(launcher.subprocess, "Popen", fail)
    with pytest.raises(OSError, match="cannot start"):
        launcher.start_game({}, {})


def test_window_controls_and_game_lifecycle(tmp_path, monkeypatch):
    try:
        root = tk.Tk()
    except tk.TclError as exc:
        pytest.skip(f"Tk display is unavailable: {exc}")
    root.withdraw()
    errors = []
    calls = []

    class Process:
        returncode = None

        def poll(self):
            return self.returncode

    process = Process()
    monkeypatch.setattr(launcher.messagebox, "showerror", lambda *a, **k: errors.append(a))
    monkeypatch.setattr(
        launcher, "start_game",
        lambda settings: (calls.append(settings.copy()) or process, tmp_path / "game.log"),
    )
    app = launcher.Launcher(root, tmp_path / "settings.json", launcher.DEFAULTS)
    try:
        assert app.variables["renderer"].get() == "Direct3D 11 (default)"
        assert app.variables["resolution"].get() == "2160p (4K, default)"
        assert app.variables["language"].get() == "English (default)"
        game_tab = app.boxes["language"].master
        assert [w["text"] for w in game_tab.grid_slaves(row=0)] == [launcher.TAB_NOTES["Game"]]
        assert app.boxes["language"].grid_info()["row"] == 1
        assert str(app.boxes["shader_cache"]["state"]) == "readonly"
        assert str(app.boxes["resolution"]["state"]) == "readonly"
        assert str(app.boxes["stencil_alias"]["state"]) == "readonly"
        app.variables["renderer"].set("CPU reference")
        app.refresh()
        assert str(app.boxes["shader_cache"]["state"]) == "disabled"
        assert str(app.boxes["resolution"]["state"]) == "disabled"
        assert str(app.boxes["stencil_alias"]["state"]) == "disabled"
        assert "Used only by the Direct3D 11 and Vulkan" in app.notes["resolution"]["text"]
        app.variables["renderer"].set("Vulkan (experimental)")
        app.refresh()
        assert str(app.boxes["resolution"]["state"]) == "readonly"
        assert str(app.boxes["texture_filtering"]["state"]) == "readonly"
        assert str(app.boxes["gpu_textures"]["state"]) == "disabled"
        assert str(app.boxes["shader_cache"]["state"]) == "disabled"
        assert app.notes["gpu_textures"]["text"].endswith(
            launcher.unused_reason(launcher.BY_KEY["gpu_textures"], "vulkan"))
        assert app.notes["resolution"]["text"] == launcher.BY_KEY["resolution"].description
        app.defaults()
        assert app.variables["renderer"].get() == "Direct3D 11 (default)"
        assert app.variables["resolution"].get() == "2160p (4K, default)"
        app.variables["shader_cache"].set("On (default)")
        app.variables["program_near_zero"].set("Screen-zero (HUD and glow)")
        app.variables["language"].set("Español")
        assert str(app.boxes["shader_cache"]["state"]) == "readonly"
        assert str(app.boxes["stencil_alias"]["state"]) == "readonly"
        app.play()
        deadline = time.monotonic() + 5
        while app.process is None and time.monotonic() < deadline:
            root.update()
            time.sleep(0.01)
        assert app.process is process
        assert calls[0]["renderer"] == "d3d11"
        assert calls[0]["shader_cache"] == "1"
        assert calls[0]["program_near_zero"] == "1"
        assert calls[0]["language"] == "es"
        assert launcher.load_settings(tmp_path / "settings.json") == calls[0]
        process.returncode = 7
        app.watch_game()
        assert app.process is None
        assert errors and "code 7" in errors[0][1]
        assert str(app.play_button["state"]) == "normal"
        # A failed Vulkan start says why, from the log.
        (tmp_path / "game.log").write_text(VULKAN_FAILURE, encoding="utf-8")
        app.process, app.log_path = process, tmp_path / "game.log"
        app.watch_game()
        assert "Vulkan could not start: no Vulkan 1.3 device" in errors[-1][1]
        assert "Direct3D 11" in errors[-1][1]
    finally:
        app.close()


def test_launcher_reports_save_and_start_failures(tmp_path, monkeypatch):
    try:
        root = tk.Tk()
    except tk.TclError as exc:
        pytest.skip(f"Tk display is unavailable: {exc}")
    root.withdraw()
    errors = []
    starts = []
    monkeypatch.setattr(launcher.messagebox, "showerror", lambda *a, **k: errors.append(a[1]))
    app = launcher.Launcher(root, tmp_path / "settings.json", launcher.DEFAULTS)
    original_save = launcher.save_settings
    try:
        def fail_save(*args):
            raise OSError("read-only settings")

        monkeypatch.setattr(launcher, "save_settings", fail_save)
        monkeypatch.setattr(launcher, "start_game", lambda settings: starts.append(settings))
        app.play()
        assert not starts and app.future is None
        assert "read-only settings" in errors[-1]

        monkeypatch.setattr(launcher, "save_settings", original_save)

        def fail_start(settings):
            raise launcher.build.BuildError("build is out of date")

        monkeypatch.setattr(launcher, "start_game", fail_start)
        app.play()
        deadline = time.monotonic() + 5
        while app.future is not None and time.monotonic() < deadline:
            root.update()
            time.sleep(0.01)
        assert app.future is None and app.process is None
        assert "build is out of date" in errors[-1]
        assert str(app.play_button["state"]) == "normal"
    finally:
        app.close()


@pytest.mark.skipif(sys.platform != "win32", reason="Windows batch launcher")
def test_batch_with_arguments_runs_headless_and_returns_the_exit_code(tmp_path):
    python = Path(sys.executable).with_name("python.exe")
    if not python.is_file():
        pytest.skip("python.exe is unavailable")

    root = tmp_path / "Brute Force (launcher) & co"
    root.mkdir()
    shutil.copyfile(ROOT / "Brute Force.cmd", root / "Brute Force.cmd")
    tools = root / "tools"
    tools.mkdir()
    marker = tmp_path / "headless.json"
    (tools / "launcher.py").write_text(
        "import json, os, sys\n"
        "from pathlib import Path\n"
        "Path(os.environ['BRUTEFORCE_BATCH_TEST_MARKER']).write_text("
        "json.dumps({'cwd': os.getcwd(), 'argv': sys.argv[1:]}), encoding='utf-8')\n"
        "sys.exit(7)\n",
        encoding="utf-8",
    )
    env = os.environ.copy()
    env["PATH"] = str(python.parent) + os.pathsep + env.get("PATH", "")
    env["BRUTEFORCE_BATCH_TEST_MARKER"] = str(marker)
    disc = tmp_path / "My Games (USA)" / "Brute Force.iso"
    result = subprocess.run(
        [str(root / "Brute Force.cmd"), "--prepare", f"--game={disc}"],
        cwd=tmp_path, env=env, capture_output=True, text=True, timeout=30,
    )
    assert result.returncode == 7, f"{result.stdout}\n{result.stderr}"
    started = json.loads(marker.read_text(encoding="utf-8"))
    assert Path(started["cwd"]).resolve() == root.resolve()
    assert started["argv"] == ["--prepare", f"--game={disc}"]


def _headless_batch_root(tmp_path):
    root = tmp_path / "Brute Force (launcher) & co"
    (root / "tools").mkdir(parents=True)
    shutil.copyfile(ROOT / "Brute Force.cmd", root / "Brute Force.cmd")
    (root / "tools" / "launcher.py").write_text(
        "import sys\nprint('RAN', sys.executable)\nsys.exit(7)\n", encoding="utf-8",
    )
    return root


def _system_path():
    windir = os.environ.get("SystemRoot", r"C:\Windows")
    return os.pathsep.join([str(Path(windir) / "System32"), windir])


@pytest.mark.skipif(sys.platform != "win32", reason="Windows batch launcher")
def test_batch_falls_back_to_the_py_launcher_without_python_on_path(tmp_path):
    py = shutil.which("py.exe")
    if py is None:
        pytest.skip("the py launcher is unavailable")
    root = _headless_batch_root(tmp_path)
    env = os.environ.copy()
    # A python.org install without "Add python.exe to PATH" leaves only py.exe.
    env["PATH"] = os.pathsep.join([str(Path(py).parent), _system_path()])
    result = subprocess.run(
        [str(root / "Brute Force.cmd"), "--prepare"],
        cwd=tmp_path, env=env, capture_output=True, text=True, timeout=30,
    )
    assert result.returncode == 7, f"{result.stdout}\n{result.stderr}"
    assert "RAN" in result.stdout


@pytest.mark.skipif(sys.platform != "win32", reason="Windows batch launcher")
def test_batch_without_python_names_the_requirement_and_returns_9009(tmp_path):
    root = _headless_batch_root(tmp_path)
    env = os.environ.copy()
    # Keep the Microsoft Store alias, if any: it is on PATH but is not Python.
    store = Path(os.environ.get("LOCALAPPDATA", "")) / "Microsoft" / "WindowsApps"
    env["PATH"] = os.pathsep.join([str(store), _system_path()])
    if shutil.which("py.exe", path=env["PATH"]):
        pytest.skip("a py launcher is installed system-wide")
    result = subprocess.run(
        [str(root / "Brute Force.cmd"), "--prepare"],
        cwd=tmp_path, env=env, capture_output=True, text=True, timeout=30,
    )
    assert result.returncode == 9009, f"{result.stdout}\n{result.stderr}"
    assert "Python 3.10 or later" in result.stdout
    assert "RAN" not in result.stdout


def test_headless_prepare_forwards_to_the_build_setup(monkeypatch):
    calls = []
    monkeypatch.setattr(launcher.build, "main", lambda argv: calls.append(argv) or 0)
    assert launcher.main(["--prepare", r"--game=F:\disc.iso"]) == 0
    assert launcher.main(["--prepare", "--game="]) == 0
    assert launcher.main(["--prepare", "--config", "Debug"]) == 0
    assert calls == [
        ["prepare", "--config", "Release", "--disc", r"F:\disc.iso"],
        ["prepare", "--config", "Release"],
        ["prepare", "--config", "Debug"],
    ]
    for argv in (["--play", "--game", "x.iso"], ["--prepare", "--log", "x.log"], ["--unknown"]):
        with pytest.raises(SystemExit):
            launcher.main(argv)


def test_headless_play_uses_saved_settings_and_waits(tmp_path, monkeypatch):
    env = {"LOCALAPPDATA": str(tmp_path)}
    launcher.save_settings(
        launcher.settings_path(env), {**launcher.DEFAULTS, "config": "Debug", "vsync": "0"}
    )
    calls = {}

    class Process:
        def wait(self):
            return 5

    def start(values, base_env, log_path):
        calls.update(values=values, base_env=base_env, log_path=log_path)
        return Process(), log_path

    monkeypatch.setattr(launcher, "start_game", start)
    log = tmp_path / "data" / "logs" / "bruteforce.log"
    assert launcher.play("Release", log, env) == 5
    assert calls["values"]["config"] == "Release"
    assert calls["values"]["vsync"] == "0"
    assert calls["log_path"] == log
    assert launcher.play(None, None, env) == 5
    assert calls["values"]["config"] == "Debug"


class SimpleProcess:
    def wait(self):
        return 0


def test_headless_play_without_a_settings_file_uses_defaults(tmp_path, monkeypatch):
    seen = []
    monkeypatch.setattr(
        launcher, "start_game",
        lambda values, base_env, log_path: (seen.append(values) or SimpleProcess(), log_path),
    )
    assert launcher.play(None, None, {"LOCALAPPDATA": str(tmp_path)}) == 0
    assert seen == [launcher.DEFAULTS]


def test_headless_play_reports_start_and_settings_failures(tmp_path, monkeypatch, capsys):
    env = {"LOCALAPPDATA": str(tmp_path)}

    def missing_build(**kwargs):
        raise launcher.build.BuildError("No Release executable; run the build command first")

    monkeypatch.setattr(launcher.build, "prepare_game_run", missing_build)
    assert launcher.play("Release", None, env) == launcher.PLAY_START_FAILED
    assert "No Release executable" in capsys.readouterr().err

    launcher.save_settings(
        launcher.settings_path(env), {**launcher.DEFAULTS, "resolution": "2.25", "stencil_alias": "1"}
    )
    assert launcher.play("Release", None, env) == launcher.PLAY_SETTINGS_INVALID
    assert "cannot be combined" in capsys.readouterr().err

    launcher.settings_path(env).write_text("{", encoding="utf-8")
    assert launcher.play("Release", None, env) == launcher.PLAY_SETTINGS_INVALID


def test_start_writes_output_to_a_requested_log(tmp_path, monkeypatch):
    boot = tmp_path / "boot"
    boot.mkdir()
    monkeypatch.setattr(
        launcher.build, "prepare_game_run", lambda **kwargs: (["game.exe"], boot, {})
    )
    monkeypatch.setattr(launcher.subprocess, "Popen", lambda *args, **kwargs: "process")
    log = tmp_path / "recompdata" / "logs" / "bruteforce.log"
    log.parent.mkdir(parents=True)
    log.write_text("previous run\n", encoding="utf-8")
    assert launcher.start_game({}, {}, log) == ("process", log)
    assert log.read_text(encoding="utf-8") == "Brute Force launcher: game stdout and stderr\n"
    assert not (boot / "launcher.log").exists()


def test_recomplauncher_settings_match_the_launcher():
    manifest = json.loads((ROOT / "recomplauncher.json").read_text(encoding="utf-8"))
    config = manifest["config"][0]
    assert config["format"] == "json"
    assert config["file"] == [{"path": "{data}/settings.json"}]
    assert manifest["start"]["args"][-2:] == ["--data", "{data}"]
    assert all(path.startswith("{data}/saves/") for path in manifest["saves"])
    assert json.loads(config["new"]["version"]) == launcher.SETTINGS_VERSION
    written = {}
    bound = {}
    for setting in manifest["settings"]:
        if "bindings" in setting:
            separator = setting["bindings"]["separator"]
            assert separator == launcher.KEY_SEPARATOR
            for action in setting["bindings"]["actions"]:
                name = action["key"].removeprefix("settings/")
                assert name in launcher.BINDING_DEFAULTS, name
                # Controller actions take controller buttons; keyboard ones do not.
                assert action.get("pad", False) == name.startswith("pad_"), name
                assert json.loads(setting["defaults"][action["key"]]) == launcher.BINDING_DEFAULTS[name]
                # Named with the control's game action, as the Controls tab shows it.
                control = next(c for c in launcher.CONTROLS if name.split("_", 1)[1] == c.name)
                assert action["label"] == f"{control.label}: {control.action}", name
                bound[name] = setting["bindings"]["max"]
            continue
        for choice in setting["choices"]:
            for key, value in choice["set"].items():
                written.setdefault(key, set()).add(json.loads(value))
        for key, value in {**setting.get("defaults", {}), **setting.get("when", {})}.items():
            name = key.removeprefix("settings/")
            if name in launcher.DERIVED_SETTINGS:
                assert json.loads(value) in launcher.DERIVED_SETTINGS[name], key
                continue
            assert json.loads(value) in dict(launcher.BY_KEY[name].choices), key
    for setting in manifest["settings"]:
        for key, value in setting.get("defaults", {}).items():
            if any(key in choice["set"] for choice in setting.get("choices", ())):
                assert json.loads(value) == launcher.DEFAULTS[key.removeprefix("settings/")]
    for key, values in written.items():
        assert key.startswith("settings/")
        name = key.removeprefix("settings/")
        if name in launcher.DERIVED_SETTINGS:
            assert values == set(launcher.DERIVED_SETTINGS[name]), key
            continue
        assert values == set(dict(launcher.BY_KEY[name].choices)), key
    assert {key.removeprefix("settings/") for key in written} == (
        set(launcher.BY_KEY) - {"config"} | set(launcher.DERIVED_SETTINGS)
    )
    # Each renderer choice writes the hardware_renderer the launcher derives.
    renderer = next(s for s in manifest["settings"] if s["id"] == "renderer")
    for choice in renderer["choices"]:
        chosen = {k.removeprefix("settings/"): json.loads(v) for k, v in choice["set"].items()}
        assert launcher.validate_settings(chosen)["hardware_renderer"] == chosen["hardware_renderer"]
    # An option some renderers do not use is greyed out for exactly those.
    conditions = {
        launcher.RENDERERS: {},
        launcher.HARDWARE: {"settings/hardware_renderer": '"1"'},
        launcher.D3D11_ONLY: {"settings/renderer": '"d3d11"'},
    }
    for setting in manifest["settings"]:
        if setting["id"] not in launcher.BY_KEY:
            continue
        when = setting.get("when", {})
        expected = conditions[launcher.BY_KEY[setting["id"]].renderers]
        assert {k: v for k, v in when.items() if k in (
            "settings/renderer", "settings/hardware_renderer")} == expected, setting["id"]
    assert manifest["system"]["windows"]["graphics"]["vulkan"] == "1.3"
    assert set(bound) == set(launcher.BINDING_DEFAULTS)
    assert all(m == (launcher.KEYS_PER_CONTROL if k.startswith("key_") else 1) for k, m in bound.items())
    code = (str(launcher.PLAY_START_FAILED), str(launcher.PLAY_SETTINGS_INVALID),
            str(launcher.PLAY_VULKAN_FAILED))
    assert set(code) <= set(manifest["exit_codes"])


def test_settings_follow_the_data_folder(tmp_path):
    env = {"LOCALAPPDATA": str(tmp_path / "local"), "RECOMPLAUNCHER_DATA": str(tmp_path / "recompdata")}
    assert launcher.settings_path(env) == (tmp_path / "recompdata").resolve() / "settings.json"
    env["BRUTEFORCE_DATA"] = str(tmp_path / "portable")
    assert launcher.settings_path(env) == (tmp_path / "portable").resolve() / "settings.json"


def test_headless_play_logs_to_the_data_folder_by_default(tmp_path, monkeypatch):
    seen = []
    monkeypatch.setattr(
        launcher, "start_game",
        lambda values, base_env, log_path: (seen.append(log_path) or SimpleProcess(), log_path),
    )
    assert launcher.play(None, None, {"BRUTEFORCE_DATA": str(tmp_path / "data")}) == 0
    assert seen == [(tmp_path / "data").resolve() / "logs" / "bruteforce.log"]


def test_headless_data_option_sets_the_data_folder_for_play_only(tmp_path, monkeypatch):
    calls = []
    monkeypatch.setattr(
        launcher, "play", lambda config, log, env: calls.append((config, log, env)) or 0
    )
    assert launcher.main(["--play", "--data", str(tmp_path / "recompdata")]) == 0
    assert launcher.main(["--play"]) == 0
    assert calls[0][2]["BRUTEFORCE_DATA"] == str((tmp_path / "recompdata").resolve())
    assert calls[1][2] is None
    with pytest.raises(SystemExit):
        launcher.main(["--prepare", "--data", str(tmp_path)])


def test_default_controls_pass_no_input_variables():
    env, warnings = launcher.controls_environment(launcher.validate_settings({}))
    assert (env, warnings) == ({}, [])
    # Inherited bindings for the controls the tab lists give way to it; the
    # framework's other keyboard settings and unrelated variables stay.
    inherited = {
        "RECOMP_KEY_A": "space", "recomp_key_left_stick_up": "up", "RECOMP_PAD_MAP_B": "south",
        "RECOMP_KEY_WALK": "alt", "RECOMP_KEY_TRACE": "1", "UNRELATED": "keep",
    }
    env = launcher.game_environment({}, inherited)
    # Mouse aim is off by default, and said so: nothing else of the tab's.
    managed = {key: value for key, value in env.items() if launcher._managed_input_variable(key)}
    assert managed == {"RECOMP_MKB": "0"}
    assert (env["RECOMP_KEY_WALK"], env["RECOMP_KEY_TRACE"], env["UNRELATED"]) == ("alt", "1", "keep")


def test_mouse_aim_environment():
    assert launcher.mouse_environment(launcher.validate_settings({})) == {"RECOMP_MKB": "0"}
    on = launcher.mouse_environment(launcher.validate_settings({"mouse_aim": "1"}))
    # Only aiming: keys and mouse buttons stay with the bindings (#405), and
    # the movement goes to the game's look hook rather than the stick (0058).
    assert on == {
        "RECOMP_MKB": "1", "RECOMP_MKB_KEYS": "0", "RECOMP_MKB_LOOK": "direct",
        "RECOMP_MKB_SENS": "4", "RECOMP_MKB_INVERT_Y": "0",
    }
    tuned = launcher.mouse_environment(launcher.validate_settings({
        "mouse_aim": "1", "mouse_speed": "32", "mouse_invert_y": "1",
    }))
    assert (tuned["RECOMP_MKB_SENS"], tuned["RECOMP_MKB_INVERT_Y"]) == ("1", "1")
    # Speeds run from a third to eight times the hook's 0.05 degrees per
    # count, slowest first; the default, speed 8, is four times.
    sens = [float(launcher.mouse_sensitivity(v)) for v, _ in launcher.BY_KEY["mouse_speed"].choices]
    assert sens == sorted(sens) and sens[0] == pytest.approx(1 / 3, abs=1e-3) and sens[-1] == 8
    assert [label for _, label in launcher.BY_KEY["mouse_speed"].choices].index("8 (default)") == 7
    # The launcher's mouse variables replace inherited ones, whatever their
    # case; the layer's other tuning variables are left alone.
    inherited = {
        "RECOMP_MKB": "1", "recomp_mkb_keys": "1", "RECOMP_MKB_LOOK": "stick",
        "recomp_mkb_sens": "9", "RECOMP_MKB_INVERT_Y": "1",
        "RECOMP_MKB_FULL": "3", "RECOMP_MKB_DZ": "0.25", "RECOMP_MKB_TRACE": "1",
    }
    off = launcher.game_environment({}, inherited)
    assert {k: v for k, v in off.items() if k.upper().startswith("RECOMP_MKB")} == {
        "RECOMP_MKB": "0", "RECOMP_MKB_FULL": "3", "RECOMP_MKB_DZ": "0.25",
        "RECOMP_MKB_TRACE": "1"}
    aimed = launcher.game_environment({"mouse_aim": "1", "mouse_speed": "32"}, inherited)
    assert {k: v for k, v in aimed.items() if k.upper().startswith("RECOMP_MKB")} == {
        **on, "RECOMP_MKB_SENS": "1", "RECOMP_MKB_FULL": "3", "RECOMP_MKB_DZ": "0.25",
        "RECOMP_MKB_TRACE": "1"}


def test_mouse_aim_puts_mouse_buttons_on_fire_and_zoom():
    def keys(values):
        env = launcher.controls_environment(launcher.validate_settings(values))[0]
        return {k: v for k, v in env.items() if k.startswith("RECOMP_KEY_")}

    # Off: the controls keep their keys alone.
    assert keys({}) == {}
    # On: the left button fires (right trigger), the right one zooms (right
    # stick click); the left trigger and crouch keep their keys.
    assert keys({"mouse_aim": "1"}) == {
        "RECOMP_KEY_RIGHT_TRIGGER": "3, mouse1", "RECOMP_KEY_RIGHT_THUMB": "ctrl, mouse2"}
    # The defaults under another name are still the defaults.
    assert keys({"mouse_aim": "1", "key_right_trigger": "3 ", "key_right_thumb": "Control"})[
        "RECOMP_KEY_RIGHT_TRIGGER"] == "3, mouse1"
    # A control with its own keys keeps them; a button bound elsewhere stays there.
    assert keys({"mouse_aim": "1", "key_right_trigger": "F", "key_a": "Z|Mouse Right"}) == {
        "RECOMP_KEY_RIGHT_TRIGGER": "f", "RECOMP_KEY_A": "z, mouse2"}
    # A player who unbinds zoom gets no button on it.
    assert keys({"mouse_aim": "1", "key_right_thumb": ""})["RECOMP_KEY_RIGHT_THUMB"] == "none"


def test_old_mouse_smoothing_setting_is_dropped():
    # Saved by launchers with stick-based mouse aim; it no longer applies.
    settings = launcher.validate_settings({"mouse_aim": "1", "mouse_smoothing": "100"})
    assert "mouse_smoothing" not in settings and settings["mouse_aim"] == "1"


def test_controls_environment_reads_launcher_and_recomplauncher_names():
    settings = launcher.validate_settings({
        "key_a": "Space|Mouse Left",        # RecompLauncher's names
        "key_b": "",                         # unbound
        "key_start": "Enter",                # the default, under another name
        "key_left_stick_up": "W",            # one key fewer than the default
        "key_x": "C|Wheel Up",               # a key the game cannot read
        "pad_a": "B", "pad_b": "Cross",      # swapped; Cross is A
        "pad_start": "",                     # unbound
        "pad_black": "Left Stick Up",
        "pad_y": "Space",                    # a key in a controller action
        "pad_left_stick": "right", "pad_right_stick": "none",
    })
    env, warnings = launcher.controls_environment(settings)
    assert env == {
        "RECOMP_KEY_A": "space, mouse1",
        "RECOMP_KEY_B": "none",
        "RECOMP_KEY_LEFT_STICK_UP": "w",
        "RECOMP_KEY_X": "c",
        "RECOMP_PAD_MAP_A": "east", "RECOMP_PAD_MAP_B": "south",
        "RECOMP_PAD_MAP_START": "none", "RECOMP_PAD_MAP_BLACK": "left_stick_up",
        "RECOMP_PAD_MAP_LEFT_STICK": "right", "RECOMP_PAD_MAP_RIGHT_STICK": "none",
    }
    assert len(warnings) == 2
    assert "'Wheel Up'" in warnings[0] and "'Space'" in warnings[1]
    # Five keys: the framework keeps four.
    env, warnings = launcher.controls_environment(
        launcher.validate_settings({"key_y": "V|B|N|M|K"}))
    assert env["RECOMP_KEY_Y"] == "v, b, n, m" and "first 4" in warnings[0]


def test_key_names_round_trip():
    for key in launcher.FRAMEWORK_KEYS:
        assert launcher.framework_key(launcher.display_key(key)) == key, key
    assert set(launcher.KEY_FROM_VK.values()) | set(launcher.KEY_FROM_TK_BUTTON.values()) <= launcher.FRAMEWORK_KEYS
    for control in launcher.CONTROLS:
        assert all(launcher.framework_key(name) for name in launcher.split_keys(control.keys))
        if control.pad:
            assert launcher.pad_source(control.pad) not in (None, "none")
            assert launcher.pad_label(control.pad) == control.pad
    assert launcher.framework_key("Page Up") == "pageup"
    assert launcher.framework_key("Mouse 4") == "mouse4"
    assert launcher.framework_key("Wheel Up") is None
    assert launcher.pad_source("Not used") == launcher.pad_source("") == "none"
    assert launcher.pad_source("Triangle") == "north"
    assert launcher.pad_label("cross") == "A"


@pytest.mark.parametrize("values", [
    {"key_a": 5}, {"pad_a": None}, {"key_a": "x" * 201}, {"key_unknown": "Z"},
    {"pad_left_stick": "up"}, {"mouse_aim": "2"}, {"mouse_speed": "7"},
    {"mouse_invert_y": True},
])
def test_invalid_control_settings_are_rejected(values):
    with pytest.raises(launcher.LauncherError):
        launcher.validate_settings(values)


def controls_action(name):
    return next(c.action for c in launcher.CONTROLS if c.name == name)


def test_scroll_hint_counts_hidden_controls():
    assert launcher.scroll_hint_text(0, 0) == ""
    assert launcher.scroll_hint_text(0, 1).startswith("\u25bc 1 more control below")
    assert launcher.scroll_hint_text(3, 0).startswith("\u25b2 3 more controls above")
    both = launcher.scroll_hint_text(2, 5)
    assert "2 more controls above" in both and "5 more controls below" in both


def test_every_control_names_its_game_action():
    # From the controller page of the game's manual.
    actions = {c.name: c.action for c in launcher.CONTROLS}
    assert all(actions.values())
    assert (actions["right_trigger"], actions["left_trigger"], actions["a"]) == (
        "Fire", "Use inventory item", "Jump (squad: Cover me)")


def test_controls_tab_moves_keys_and_saves_them(tmp_path, monkeypatch):
    try:
        root = tk.Tk()
    except tk.TclError as exc:
        pytest.skip(f"Tk display is unavailable: {exc}")
    root.withdraw()
    calls = []

    class Process:
        returncode = None

        def poll(self):
            return self.returncode

    monkeypatch.setattr(
        launcher, "start_game",
        lambda settings: (calls.append(settings.copy()) or Process(), tmp_path / "game.log"),
    )
    app = launcher.Launcher(root, tmp_path / "settings.json", launcher.DEFAULTS)
    try:
        controls = {c.name: c for c in launcher.CONTROLS}
        assert app.key_labels["key_left_stick_up"].get() == "W, Numpad8"
        assert app.pad_variables["pad_black"].get() == "LB"
        assert len(app.key_buttons) == len(launcher.CONTROLS)
        assert len(app.pad_boxes) == sum(1 for c in launcher.CONTROLS if c.pad)
        table = app.key_buttons["key_a"].master
        assert [w["text"] for w in app.controls_header.grid_slaves(row=0, column=1)] == ["Game action"]
        assert [w["text"] for w in table.grid_slaves(row=1, column=1)] == [controls_action("a")]
        # The pinned headings line up with the table's columns.
        root.update()
        for column in range(5):
            assert (int(app.controls_header.grid_columnconfigure(column, "minsize"))
                    == int(table.grid_columnconfigure(column, "minsize")) > 0)
        # The line under the table says rows are out of view.
        assert "below" in app.scroll_hint["text"]
        tab = app.key_buttons["key_a"].master.master.master.master
        assert [w["text"] for w in tab.grid_slaves(row=0)] == [launcher.TAB_NOTES["Controls"]]

        # W moves from left stick up to A.
        app.assign_keys(controls["a"], ["W", "Space"])
        assert app.key_labels["key_a"].get() == "W, Space"
        assert app.key_values["key_left_stick_up"] == "Numpad8"
        assert "Taken from Left stick up" in app.status["text"]

        # The dialog: the first press replaces, then adds up to four.
        dialog = launcher.KeyDialog(root, controls["b"], app.key_values["key_b"])
        dialog.press("space")
        dialog.press("mouse1")
        dialog.press("mouse1")                 # already there
        dialog.press(None)                     # a key the game cannot read
        assert "can't read" in dialog.note["text"]
        for key in ("f1", "f2", "f3"):
            dialog.press(key)
        assert dialog.keys == ["Space", "Mouse Left", "F1", "F2"]
        dialog.ok()
        app.assign_keys(controls["b"], dialog.result)
        assert app.key_values["key_a"] == "W"  # Space moved on to B

        app.pad_variables["pad_a"].set("B")
        app.pad_variables["pad_start"].set(launcher.PAD_NONE_LABEL)
        app.variables["pad_left_stick"].set("Right stick")

        # Mouse aim: its tuning boxes follow the switch.
        assert str(app.boxes["mouse_speed"]["state"]) == "disabled"
        assert app.key_labels["key_right_thumb"].get() == "Ctrl"
        app.variables["mouse_aim"].set("On")
        app.refresh()
        assert all(str(app.boxes[k]["state"]) == "readonly" for k in launcher.MOUSE_SETTINGS)
        # The right button joins zoom; the left one is B's now, so fire keeps 3.
        assert app.key_labels["key_right_trigger"].get() == "3"
        assert app.key_labels["key_right_thumb"].get() == "Ctrl, Mouse Right"
        assert app.key_labels["key_left_thumb"].get() == "Shift"
        # Choosing what is shown keeps the default, which follows the switch.
        app.assign_keys(controls["right_thumb"], ["Ctrl", "Mouse Right"])
        assert app.key_values["key_right_thumb"] == "Ctrl"
        app.assign_keys(controls["y"], ["V", "Mouse Right"])
        assert app.key_labels["key_right_thumb"].get() == "Ctrl"
        assert "Taken from Right stick click" in app.status["text"]
        app.assign_keys(controls["y"], ["V"])
        assert app.key_labels["key_right_thumb"].get() == "Ctrl, Mouse Right"
        # Crouch and zoom are separate controls: a key for one leaves the other.
        app.assign_keys(controls["left_thumb"], ["C"])
        assert (app.key_values["key_left_thumb"], app.key_values["key_x"]) == ("C", "")
        assert app.key_labels["key_right_thumb"].get() == "Ctrl, Mouse Right"
        app.assign_keys(controls["x"], ["C"])
        app.assign_keys(controls["left_thumb"], ["Shift"])
        app.variables["mouse_aim"].set("Off (default)")
        app.refresh()
        assert app.key_labels["key_right_thumb"].get() == "Ctrl"
        app.variables["mouse_aim"].set("On")
        app.refresh()
        app.variables["mouse_speed"].set("6")
        app.variables["mouse_invert_y"].set("On")
        app.play()
        deadline = time.monotonic() + 5
        while not calls and time.monotonic() < deadline:
            root.update()
            time.sleep(0.01)
        saved = launcher.load_settings(tmp_path / "settings.json")
        assert saved == calls[0]
        assert (saved["key_a"], saved["key_b"], saved["pad_a"], saved["pad_start"]) == (
            "W", "Space|Mouse Left|F1|F2", "B", "")
        assert saved["pad_left_stick"] == "right"
        assert (saved["mouse_aim"], saved["mouse_speed"], saved["mouse_invert_y"]) == ("1", "16", "1")

        app.reset_controls()
        assert app.current_settings() == {**saved, **launcher.BINDING_DEFAULTS,
                                          "pad_left_stick": "left", "pad_right_stick": "right",
                                          "mouse_aim": "0", "mouse_speed": "8",
                                          "mouse_invert_y": "0"}
        assert str(app.boxes["mouse_speed"]["state"]) == "disabled"
    finally:
        app.process = None
        app.close()
