import hashlib
import io
import json
from pathlib import Path
import struct
import sys
import time
from types import SimpleNamespace

import pytest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import build


def entry(name):
    return SimpleNamespace(name=name)


def test_setup_installs_framework_and_renderer_dependencies(monkeypatch):
    calls = []
    monkeypatch.setattr(build, "setup_toolkit", lambda: calls.append("toolkit"))
    monkeypatch.setattr(build, "setup_dependencies", lambda: calls.append("renderer"))
    assert build.main(["setup"]) == 0
    assert calls == ["toolkit", "renderer"]


def test_build_command_batches_extra_targets():
    command = build.cmake_build_command("Release", 4, ("bruteforce_d3d11_test", "bruteforce_present_test"))
    assert command[command.index("--target"):] == [
        "--target", "bruteforce", "bruteforce_d3d11_test", "bruteforce_present_test",
    ]
    assert "--target" not in build.cmake_build_command("Release", 4)


def test_compiler_profiles_are_isolated_and_exact(tmp_path, monkeypatch):
    monkeypatch.setattr(build, "BUILD_DIR", tmp_path / "build")
    assert build.compiler_profile_settings("default") == (tmp_path / "build", False, False)
    assert build.compiler_profile_settings("ltcg") == (
        tmp_path / "build" / "compiler-ltcg", True, False)
    assert build.compiler_profile_settings("avx2") == (
        tmp_path / "build" / "compiler-avx2", False, True)
    with pytest.raises(build.BuildError, match="Unknown compiler profile"):
        build.compiler_profile_settings("combined")


def test_ltcg_build_uses_isolated_flags_and_metadata(tmp_path, monkeypatch):
    configure_generation(tmp_path, monkeypatch)
    build.generate()
    build_dir = tmp_path / "build"
    monkeypatch.setattr(build, "BUILD_DIR", build_dir)
    vulkan_headers = tmp_path / "vulkan-headers"
    dxc = tmp_path / "dxc.exe"
    monkeypatch.setattr(build, "verify_dependencies",
                        lambda: (vulkan_headers, dxc))
    commands = []

    def fake_run(name, command, cwd, log):
        commands.append((name, command, log))
        if name == "build":
            executable = Path(command[2]) / "Release" / "bruteforce.exe"
            executable.parent.mkdir(parents=True)
            executable.write_bytes(b"fixture")
        return 0.1

    monkeypatch.setattr(build, "run_logged", fake_run)
    build.build(compiler_profile="ltcg")
    configure = commands[0][1]
    assert configure[configure.index("-B") + 1] == build_dir / "compiler-ltcg"
    assert "-DBRUTEFORCE_ENABLE_LTCG=ON" in configure
    assert "-DBRUTEFORCE_ENABLE_AVX2=OFF" in configure
    assert f"-DBRUTEFORCE_VULKAN_HEADERS_DIR={vulkan_headers}" in configure
    assert f"-DBRUTEFORCE_DXC={dxc}" in configure
    assert commands[1][1][2] == build_dir / "compiler-ltcg"
    assert commands[0][2].name == "configure-ltcg.log"
    assert commands[1][2].name == "build-Release-ltcg.log"
    assert build.load_json(build_dir / "compiler-ltcg" / "latest.json") == {
        "run_id": build.load_json(build.ANALYSIS_DIR / "latest.json")["run_id"],
        "config": "Release",
        "xbe_sha256": build.load_json(build.FINGERPRINT)["xbe_sha256"],
        "toolkit_tree": build.TOOLKIT_TREE,
        "compiler_profile": "ltcg",
        "ltcg": True,
        "avx2": False,
    }
    with pytest.raises(build.BuildError, match="require a Release build"):
        build.build(config="Debug", compiler_profile="ltcg")


def test_disc_paths_accept_safe_names():
    paths = build.validate_disc_paths([("", entry("default.xbe")), ("Data", entry("asset.bin"))])
    assert [parts for parts, _ in paths] == [["default.xbe"], ["Data", "asset.bin"]]


@pytest.mark.parametrize("name", ["..", ".", "a\\b", "C:foo", "bad?.bin", "NUL.txt", "a."])
def test_disc_paths_reject_unsafe_names(name):
    with pytest.raises(build.BuildError, match="Unsafe disc path"):
        build.validate_disc_paths([("", entry(name))])


def test_disc_paths_reject_case_collisions_and_file_directory_collisions():
    with pytest.raises(build.BuildError, match="collision"):
        build.validate_disc_paths([("", entry("data.bin")), ("", entry("DATA.BIN"))])
    with pytest.raises(build.BuildError, match="collide"):
        build.validate_disc_paths([("", entry("Data")), ("data", entry("file.bin"))])


def test_copy_or_verify_preserves_existing_files(tmp_path):
    root = tmp_path / "game"
    root.mkdir()
    destination = root / "data" / "asset.bin"
    build.copy_or_verify(io.BytesIO(b"headerpayload"), 6, 7, destination, root)
    assert destination.read_bytes() == b"payload"
    build.copy_or_verify(io.BytesIO(b"headerpayload"), 6, 7, destination, root)
    destination.write_bytes(b"changed")
    with pytest.raises(build.BuildError, match="not overwriting"):
        build.copy_or_verify(io.BytesIO(b"headerpayload"), 6, 7, destination, root)
    assert destination.read_bytes() == b"changed"


def test_copy_or_verify_removes_its_own_truncated_partial_file(tmp_path):
    root = tmp_path / "game"
    root.mkdir()
    destination = root / "asset.bin"
    with pytest.raises(build.BuildError, match="truncated"):
        build.copy_or_verify(io.BytesIO(b"short"), 0, 10, destination, root)
    assert not destination.exists()


def test_copy_or_verify_rejects_paths_outside_the_root(tmp_path):
    root = tmp_path / "game"
    root.mkdir()
    with pytest.raises(build.BuildError, match="leaves"):
        build.copy_or_verify(io.BytesIO(b"x"), 0, 1, tmp_path / "outside", root)


def synthetic_xiso(path):
    sector = 2048
    image = bytearray(36 * sector)
    descriptor = 32 * sector
    image[descriptor:descriptor + 20] = b"MICROSOFT*XBOX*MEDIA"
    struct.pack_into("<II", image, descriptor + 20, 33, sector)
    offset = 33 * sector
    for name, file_sector, payload in (
        (b"default.xbe", 34, b"synthetic executable"),
        (b"data.bin", 35, b"synthetic asset"),
    ):
        struct.pack_into("<HHIIBB", image, offset, 0, 0, file_sector, len(payload), 0, len(name))
        image[offset + 14:offset + 14 + len(name)] = name
        image[file_sector * sector:file_sector * sector + len(payload)] = payload
        offset += (14 + len(name) + 3) & ~3
    path.write_bytes(image)
    return b"synthetic executable"


@pytest.mark.skipif(
    not (ROOT / ".deps" / "xboxrecomp" / "tools" / "xiso").is_dir(),
    reason="run tools/toolkit.py to install the XISO reader",
)
def test_extract_disc_end_to_end_and_reject_modified_assets(tmp_path, monkeypatch):
    image = tmp_path / "test.iso"
    executable = synthetic_xiso(image)
    fingerprint = tmp_path / "fingerprint.json"
    fingerprint.write_text(
        json.dumps({"xbe_size": len(executable), "xbe_sha256": hashlib.sha256(executable).hexdigest()}),
        encoding="utf-8",
    )
    monkeypatch.setattr(build, "FINGERPRINT", fingerprint)
    monkeypatch.setattr(build, "verify_toolkit", lambda: ROOT / ".deps" / "xboxrecomp")
    target = tmp_path / "disc"
    build.extract_disc(image, target)
    assert (target / "default.xbe").read_bytes() == executable
    assert (target / "data.bin").read_bytes() == b"synthetic asset"
    build.extract_disc(image, target)
    (target / "data.bin").write_bytes(b"X" * len(b"synthetic asset"))
    with pytest.raises(build.BuildError, match="not overwriting"):
        build.extract_disc(image, target)
    assert (target / "data.bin").read_bytes() == b"X" * len(b"synthetic asset")


@pytest.mark.skipif(
    not (ROOT / ".deps" / "xboxrecomp" / "tools" / "xiso").is_dir(),
    reason="run tools/toolkit.py to install the XISO reader",
)
def test_extract_rejects_an_unsupported_xbe_before_writing(tmp_path, monkeypatch):
    image = tmp_path / "test.iso"
    executable = synthetic_xiso(image)
    fingerprint = tmp_path / "fingerprint.json"
    fingerprint.write_text(
        json.dumps({"xbe_size": len(executable), "xbe_sha256": "0" * 64}),
        encoding="utf-8",
    )
    monkeypatch.setattr(build, "FINGERPRINT", fingerprint)
    monkeypatch.setattr(build, "verify_toolkit", lambda: ROOT / ".deps" / "xboxrecomp")
    target = tmp_path / "disc"
    with pytest.raises(build.BuildError, match="unsupported executable"):
        build.extract_disc(image, target)
    assert not target.exists()


def configure_generation(tmp_path, monkeypatch, failed=0):
    game = tmp_path / "game"
    game.mkdir()
    executable = b"test binary"
    (game / "default.xbe").write_bytes(executable)
    fingerprint = tmp_path / "fingerprint.json"
    fingerprint.write_text(
        json.dumps({
            "xbe_size": len(executable),
            "xbe_sha256": hashlib.sha256(executable).hexdigest(),
            "title_id": "0x4D53001E",
            "entry_point": "0x002F5D1F",
        }),
        encoding="utf-8",
    )
    monkeypatch.setattr(build, "GAME_DIR", game)
    monkeypatch.setattr(build, "FINGERPRINT", fingerprint)
    seeds = tmp_path / "seeds.json"
    seeds.write_text(json.dumps([{"start": "0x00001000", "observed": True}]), encoding="utf-8")
    monkeypatch.setattr(build, "SEED_FUNCTIONS", seeds)
    manual = tmp_path / "recomp_manual.c"
    manual.write_text("void fixture(void) {}\n", encoding="utf-8")
    monkeypatch.setattr(build, "MANUAL_SOURCE", manual)
    monkeypatch.setattr(build, "ANALYSIS_DIR", tmp_path / "analysis")
    monkeypatch.setattr(build, "GENERATED_DIR", tmp_path / "generated")
    monkeypatch.setattr(build, "verify_toolkit", lambda: tmp_path / "toolkit")
    monkeypatch.setattr(build, "check_python_dependencies", lambda: None)
    monkeypatch.setattr(build, "check_usb_interrupt_sequence", lambda _: None)
    monkeypatch.setattr(build.importlib.metadata, "version", lambda _: "5.0.9")
    commands = []

    def fake_run(name, command, cwd, log):
        commands.append((name, command))
        if name == "parse":
            Path(command[-1]).write_text(
                json.dumps({"title_id": "0x4D53001E", "entry_point": "0x002F5D1F"}),
                encoding="utf-8",
            )
        if name == "recomp":
            gen = Path(command[command.index("--gen-dir") + 1])
            for filename in ("recomp_types.h", "recomp_funcs.h", "recomp_dispatch.c", "recomp_0000.c"):
                contents = (
                    "{ 0x00001000u, (recomp_func_t)sub_00001000 },\n"
                    if filename == "recomp_dispatch.c" else ""
                )
                (gen / filename).write_text(contents, encoding="utf-8")
            output = Path(command[command.index("--output-dir") + 1])
            output.mkdir()
            (output / "summary.json").write_text(
                json.dumps({"translated": 1, "failed": failed, "unresolved_stubs": 0, "unimplemented": {}}),
                encoding="utf-8",
            )
        return 0.1

    monkeypatch.setattr(build, "run_logged", fake_run)
    return commands


def test_generation_records_all_stages_and_uses_fresh_output(tmp_path, monkeypatch):
    commands = configure_generation(tmp_path, monkeypatch)
    build.generate()
    first = build.load_json(build.ANALYSIS_DIR / "latest.json")["run_id"]
    manifest = build.load_json(build.ANALYSIS_DIR / "runs" / first / "manifest.json")
    assert manifest["status"] == "generated"
    assert manifest["manual_sha256"] == build.sha256_file(build.MANUAL_SOURCE)
    assert manifest["fingerprint_sha256"] == build.sha256_file(build.FINGERPRINT)
    assert manifest["seed_sha256"] == build.sha256_file(build.SEED_FUNCTIONS)
    assert [stage["name"] for stage in manifest["steps"]] == ["parse", "disasm", "funcid", "abi", "recomp"]
    assert "--text-only" not in commands[1][1]
    assert commands[1][1][commands[1][1].index("--seed-functions") + 1] == build.SEED_FUNCTIONS
    assert "--all" in commands[4][1]
    assert "--abi-dir" in commands[4][1]
    assert commands[4][1][commands[4][1].index("--exclude-manual") + 1] == build.MANUAL_SOURCE
    build.generate()
    second = build.load_json(build.ANALYSIS_DIR / "latest.json")["run_id"]
    assert first != second
    assert (build.GENERATED_DIR / first).is_dir()
    assert (build.GENERATED_DIR / second).is_dir()


@pytest.mark.parametrize("source", ["MANUAL_SOURCE", "FINGERPRINT", "SEED_FUNCTIONS"])
def test_generation_rejects_changed_codegen_input(tmp_path, monkeypatch, source):
    configure_generation(tmp_path, monkeypatch)
    build.generate()
    path = getattr(build, source)
    path.write_text(path.read_text(encoding="utf-8") + "\n", encoding="utf-8")
    with pytest.raises(build.BuildError, match="manual source"):
        build.latest_generation()


def rewrite_manifest(**changes):
    run_id = build.load_json(build.ANALYSIS_DIR / "latest.json")["run_id"]
    path = build.ANALYSIS_DIR / "runs" / run_id / "manifest.json"
    manifest = build.load_json(path)
    manifest.update(changes)
    build.write_json(path, manifest)


def test_generation_survives_runtime_only_toolkit_changes(tmp_path, monkeypatch):
    configure_generation(tmp_path, monkeypatch)
    build.generate()
    rewrite_manifest(toolkit_tree="0" * 40, toolkit_codegen_tree="tools=a,templates=b")
    monkeypatch.setattr(build, "current_codegen_tree", lambda toolkit=None: "tools=a,templates=b")
    build.latest_generation()


def test_generation_rejects_previous_toolkit_base(tmp_path, monkeypatch):
    configure_generation(tmp_path, monkeypatch)
    build.generate()
    rewrite_manifest(toolkit_base="343b6d8901723b37ce568b2418c5df4e1fe1d223")
    with pytest.raises(build.BuildError, match="pinned toolkit"):
        build.latest_generation()


def test_generation_rejects_changed_recompiler_or_template(tmp_path, monkeypatch):
    configure_generation(tmp_path, monkeypatch)
    build.generate()
    rewrite_manifest(toolkit_tree="0" * 40, toolkit_codegen_tree="tools=a,templates=b")
    monkeypatch.setattr(build, "current_codegen_tree", lambda toolkit=None: "tools=a,templates=c")
    with pytest.raises(build.BuildError, match="pinned toolkit"):
        build.latest_generation()
    monkeypatch.setattr(build, "current_codegen_tree", lambda toolkit=None: None)
    with pytest.raises(build.BuildError, match="pinned toolkit"):
        build.latest_generation()


def test_run_rejects_an_executable_built_against_another_toolkit(tmp_path, monkeypatch):
    configure_generation(tmp_path, monkeypatch)
    build.generate()
    run_id = build.load_json(build.ANALYSIS_DIR / "latest.json")["run_id"]
    build_dir = tmp_path / "build"
    executable = build_dir / "Release" / "bruteforce.exe"
    executable.parent.mkdir(parents=True)
    executable.write_bytes(b"fixture")
    build.write_json(
        build_dir / "latest.json",
        {
            "run_id": run_id,
            "config": "Release",
            "xbe_sha256": build.load_json(build.FINGERPRINT)["xbe_sha256"],
            "toolkit_tree": "0" * 40,
        },
    )
    monkeypatch.setattr(build, "BUILD_DIR", build_dir)
    with pytest.raises(build.BuildError, match="Build metadata"):
        build.run_game()


def test_input_change_during_generation_does_not_replace_latest(tmp_path, monkeypatch):
    configure_generation(tmp_path, monkeypatch)
    build.write_json(build.ANALYSIS_DIR / "latest.json", {"run_id": "previous"})
    fake_run = build.run_logged

    def change_manual_after_recomp(name, command, cwd, log):
        elapsed = fake_run(name, command, cwd, log)
        if name == "recomp":
            build.MANUAL_SOURCE.write_text("void changed(void) {}\n", encoding="utf-8")
        return elapsed

    monkeypatch.setattr(build, "run_logged", change_manual_after_recomp)
    with pytest.raises(build.BuildError, match="changed during generation"):
        build.generate()
    assert build.load_json(build.ANALYSIS_DIR / "latest.json") == {"run_id": "previous"}
    manifests = list((build.ANALYSIS_DIR / "runs").glob("*/manifest.json"))
    assert build.load_json(manifests[0])["status"] == "failed"


def test_generation_rejects_a_seed_missing_from_dispatch(tmp_path, monkeypatch):
    configure_generation(tmp_path, monkeypatch)
    fake_run = build.run_logged

    def omit_seed_after_recomp(name, command, cwd, log):
        elapsed = fake_run(name, command, cwd, log)
        if name == "recomp":
            gen = Path(command[command.index("--gen-dir") + 1])
            (gen / "recomp_dispatch.c").write_text("", encoding="utf-8")
        return elapsed

    monkeypatch.setattr(build, "run_logged", omit_seed_after_recomp)
    with pytest.raises(build.BuildError, match="omitted seeded function targets"):
        build.generate()
    assert not (build.ANALYSIS_DIR / "latest.json").exists()


def test_usb_interrupt_sequence_validates_shadow_and_critical_region(tmp_path):
    source = tmp_path / "recomp_0000.c"
    sequence = (
        'RECOMP_UNIMPL("cli", 0x00384FA5u); /* cli */\n'
        "eax = MEM32(ecx + 8);\n"
        "eax = ZX16(MEM16(eax + 0x80));\n"
        "ebx = MEM32(-25157620);\n"
        'RECOMP_UNIMPL("sti", 0x00384FB6u); /* sti */\n'
        "esi = eax;\n"
    )
    source.write_text(sequence, encoding="utf-8")
    build.check_usb_interrupt_sequence(tmp_path)
    for invalid in (
        sequence.replace("esi = eax;", "some_call();\nesi = eax;"),
        sequence.replace("ebx = MEM32(-25157620);", "some_call();"),
        sequence.replace("MEM32(ecx + 8);", "MEM32(ecx + 8) + some_call();"),
        sequence.replace("ecx + 8", "ecx + 12"),
        sequence.replace("eax + 0x80", "eax + 0x84"),
        sequence.replace("-25157620", "-25157616"),
        sequence.replace(
            "ebx = MEM32(-25157620);",
            "loc_00384FB0: ;\nebx = MEM32(-25157620);",
        ),
        sequence.replace("/* sti */", "/* sti */ some_call();"),
        sequence + sequence,
        sequence.replace("0x00384FB6u", "0x00384FB7u"),
    ):
        source.write_text(invalid, encoding="utf-8")
        with pytest.raises(build.BuildError, match="interrupt-mask sequence"):
            build.check_usb_interrupt_sequence(tmp_path)


@pytest.mark.parametrize(
    "seeds",
    [
        {"start": "0x00001000"},
        [{"start": "0x1000"}],
        [{"start": "0x00001000"}, {"start": "0x00001000"}],
    ],
)
def test_seed_validation_rejects_invalid_or_duplicate_entries(tmp_path, monkeypatch, seeds):
    configure_generation(tmp_path, monkeypatch)
    build.SEED_FUNCTIONS.write_text(json.dumps(seeds), encoding="utf-8")
    with pytest.raises(build.BuildError, match="Function seeds|Invalid function seed|Duplicate function seed"):
        build.generate()
    assert not build.ANALYSIS_DIR.exists()


@pytest.mark.skipif(
    not (ROOT / ".deps" / "xboxrecomp" / "tools" / "recomp").is_dir(),
    reason="run tools/toolkit.py to install the recompiler",
)
def test_title_entry_hooks_are_discovered_by_the_recompiler(monkeypatch):
    monkeypatch.syspath_prepend(str(ROOT / ".deps" / "xboxrecomp"))
    from tools.recomp.manual_scan import entry_hooks

    assert entry_hooks(str(ROOT / "src" / "recomp_manual.c")) == {0x0011E570, 0x00371AB0, 0x0037834E}


@pytest.mark.skipif(
    not (ROOT / ".deps" / "xboxrecomp" / "tools" / "recomp").is_dir(),
    reason="run tools/toolkit.py to install the recompiler",
)
def test_pgraph_wrapper_is_discovered_by_the_recompiler(monkeypatch):
    monkeypatch.syspath_prepend(str(ROOT / ".deps" / "xboxrecomp"))
    from tools.recomp.manual_scan import scan

    skipped, wrapped, _ = scan(str(ROOT / "src" / "recomp_manual.c"))
    assert 0x00372180 in skipped
    assert 0x00372180 in wrapped
    assert 0x00377F80 in skipped
    assert 0x00377F80 in wrapped


def test_failed_translation_does_not_replace_latest_generation(tmp_path, monkeypatch):
    configure_generation(tmp_path, monkeypatch, failed=1)
    build.write_json(build.ANALYSIS_DIR / "latest.json", {"run_id": "previous"})
    with pytest.raises(build.BuildError, match="failed translations"):
        build.generate()
    assert build.load_json(build.ANALYSIS_DIR / "latest.json") == {"run_id": "previous"}
    manifests = list((build.ANALYSIS_DIR / "runs").glob("*/manifest.json"))
    assert len(manifests) == 1
    assert build.load_json(manifests[0])["status"] == "failed"


def test_translation_reports_unresolved_and_unimplemented_sites(tmp_path, capsys):
    run = tmp_path / "run"
    gen = tmp_path / "gen"
    (run / "recomp").mkdir(parents=True)
    gen.mkdir()
    (run / "recomp" / "summary.json").write_text(
        json.dumps({
            "translated": 10,
            "failed": 0,
            "unresolved_stubs": 2,
            "unimplemented": {"insn": [1, 2, 3]},
        }),
        encoding="utf-8",
    )
    for filename in ("recomp_types.h", "recomp_funcs.h", "recomp_dispatch.c", "recomp_0000.c"):
        (gen / filename).write_text("", encoding="utf-8")
    result = build.check_translation(run, gen)
    assert result == {"translated": 10, "unresolved_stubs": 2, "unimplemented_sites": 3}
    assert "2 unresolved call targets and 3 untranslated instruction sites" in capsys.readouterr().err


def test_run_rejects_an_executable_from_an_older_generation(tmp_path, monkeypatch):
    configure_generation(tmp_path, monkeypatch)
    build.generate()
    build_dir = tmp_path / "build"
    executable = build_dir / "Release" / "bruteforce.exe"
    executable.parent.mkdir(parents=True)
    executable.write_bytes(b"fixture")
    fingerprint = build.load_json(build.FINGERPRINT)
    build.write_json(
        build_dir / "latest.json",
        {"run_id": "older", "config": "Release", "xbe_sha256": fingerprint["xbe_sha256"]},
    )
    monkeypatch.setattr(build, "BUILD_DIR", build_dir)
    with pytest.raises(build.BuildError, match="Build metadata"):
        build.run_game()


def test_run_isolates_each_runtime_working_directory(tmp_path, monkeypatch):
    configure_generation(tmp_path, monkeypatch)
    build.generate()
    run_id = build.load_json(build.ANALYSIS_DIR / "latest.json")["run_id"]
    build_dir = tmp_path / "build"
    executable = build_dir / "Release" / "bruteforce.exe"
    executable.parent.mkdir(parents=True)
    executable.write_bytes(b"fixture")
    fingerprint = build.load_json(build.FINGERPRINT)
    build.write_json(
        build_dir / "latest.json",
        {
            "run_id": run_id,
            "config": "Release",
            "xbe_sha256": fingerprint["xbe_sha256"],
            "toolkit_tree": build.TOOLKIT_TREE,
        },
    )
    monkeypatch.setattr(build, "BUILD_DIR", build_dir)
    calls = []
    data = tmp_path / "data"
    monkeypatch.setenv("BRUTEFORCE_DATA", str(data))
    monkeypatch.delenv("RECOMP_GPU_PSCACHE_DIR", raising=False)
    monkeypatch.setenv("RECOMP_D3D_PRESENT", "0")
    monkeypatch.setenv("RECOMP_VBLANK", "0")
    for name in (
        "RECOMP_USB", "RECOMP_PB_WALK", "RECOMP_PGRAPH_IRQ", "RECOMP_PGRAPH_TRAP",
        "RECOMP_KEYBOARD", "RECOMP_AC97_READY", "RECOMP_AUDIO", "RECOMP_GPU", "RECOMP_GUEST_CPUS",
        "RECOMP_ZERO_DELAY_SLEEP", "RECOMP_WAIT_ANY_SKIP_NULL",
    ):
        monkeypatch.delenv(name, raising=False)

    def fake_run(command, **kwargs):
        boot_dir = Path(kwargs["cwd"])
        assert boot_dir.is_dir()
        (boot_dir / "xbox_kernel.log").write_text("runtime log", encoding="utf-8")
        calls.append((command, boot_dir, kwargs["env"]))
        return SimpleNamespace(returncode=0)

    monkeypatch.setattr(build.subprocess, "run", fake_run)
    assert build.run_game() == 0
    assert build.run_game(graphics=True) == 0
    assert build.run_game(experimental_tutorial=True) == 0
    monkeypatch.setenv("RECOMP_KEYBOARD", "0")
    assert build.run_game(experimental_tutorial=True) == 0
    assert build.run_game(experimental_tutorial=True, experimental_audio=True) == 0
    monkeypatch.setenv("RECOMP_AC97_READY", "existing")
    assert build.run_game(experimental_tutorial=True) == 0
    assert build.run_game(no_audio=True) == 0
    save_root = tmp_path / "isolated-\u65e5"
    save_root.mkdir()
    monkeypatch.setenv("BRUTEFORCE_SAVE_ROOT", "previous partition root")
    monkeypatch.setenv("RECOMP_SAVE_DIR", "previous user-data root")
    assert build.run_game() == 0
    assert build.run_game(experimental_tutorial=True, isolated_saves=save_root) == 0
    monkeypatch.setenv("RECOMP_GPU", "cpu")
    monkeypatch.setenv("RECOMP_GUEST_CPUS", "all")
    monkeypatch.setenv("RECOMP_ZERO_DELAY_SLEEP", "0")
    monkeypatch.setenv("RECOMP_WAIT_ANY_SKIP_NULL", "0")
    assert build.run_game(graphics=True) == 0
    assert len({cwd for _, cwd, _ in calls}) == len(calls)
    assert all(cwd.parent == build.ANALYSIS_DIR / "runs" / run_id / "boots" for _, cwd, _ in calls)
    assert all(command == [str(executable), str(build.GAME_DIR)] for command, _, _ in calls)
    assert all(
        (cwd / "xbox_kernel.log").read_text(encoding="utf-8") == "runtime log"
        for _, cwd, _ in calls
    )
    assert calls[0][2]["RECOMP_D3D_PRESENT"] == "0"
    graphics_flags = ("RECOMP_PB_EXEC", "RECOMP_FB_WINDOW", "RECOMP_D3D_PRESENT")
    assert all(calls[1][2][name] == "1" for name in graphics_flags)
    assert all(calls[2][2][name] == "1" for name in graphics_flags)
    assert "RECOMP_GPU" not in calls[0][2]
    assert calls[1][2]["RECOMP_GPU"] == "d3d11"
    assert calls[2][2]["RECOMP_GPU"] == "d3d11"
    assert all(
        name not in calls[0][2] and name not in calls[1][2]
        for name in ("RECOMP_USB", "RECOMP_PB_WALK", "RECOMP_PGRAPH_IRQ",
                     "RECOMP_PGRAPH_TRAP", "RECOMP_KEYBOARD")
    )
    assert calls[2][2]["RECOMP_USB"] == "1"
    assert calls[2][2]["RECOMP_PB_WALK"] == "staged"
    assert calls[2][2]["RECOMP_PGRAPH_TRAP"] == "1"
    assert "RECOMP_PGRAPH_IRQ" not in calls[2][2]
    assert calls[0][2]["RECOMP_VBLANK"] == "0"
    assert calls[2][2]["RECOMP_VBLANK"] == "1"
    assert calls[2][2]["RECOMP_KEYBOARD"] == "1"
    assert calls[3][2]["RECOMP_KEYBOARD"] == "0"
    assert all(calls[i][2]["RECOMP_AUDIO"] == "1" for i in range(6))
    assert calls[6][2]["RECOMP_AUDIO"] == "0"
    assert all(calls[i][2]["RECOMP_GUEST_CPUS"] == "one" for i in range(9))
    assert calls[9][2]["RECOMP_GUEST_CPUS"] == "all"
    assert all(calls[i][2]["RECOMP_ZERO_DELAY_SLEEP"] == "1" for i in range(9))
    assert calls[9][2]["RECOMP_ZERO_DELAY_SLEEP"] == "0"
    assert all(calls[i][2]["RECOMP_WAIT_ANY_SKIP_NULL"] == "1" for i in range(9))
    assert calls[9][2]["RECOMP_WAIT_ANY_SKIP_NULL"] == "0"
    assert all("RECOMP_AC97_READY" not in calls[i][2] for i in range(5))
    assert calls[5][2]["RECOMP_AC97_READY"] == "existing"
    assert all(
        calls[i][2]["BRUTEFORCE_SAVE_ROOT"] == str(data / "cache" / "console")
        and calls[i][2]["RECOMP_SAVE_DIR"] == str(data / "saves")
        and calls[i][2]["RECOMP_GPU_PSCACHE_DIR"] == str(data / "cache" / "shader-cache")
        for i in range(7)
    )
    assert calls[7][2]["BRUTEFORCE_SAVE_ROOT"] == "previous partition root"
    assert calls[7][2]["RECOMP_SAVE_DIR"] == "previous user-data root"
    assert calls[8][2]["BRUTEFORCE_SAVE_ROOT"] == str(save_root.resolve())
    assert "RECOMP_SAVE_DIR" not in calls[8][2]
    assert calls[9][2]["RECOMP_GPU"] == "cpu"
    assert build.os.environ["RECOMP_D3D_PRESENT"] == "0"
    assert "RECOMP_USB" not in build.os.environ
    assert build.os.environ["RECOMP_AC97_READY"] == "existing"
    assert build.os.environ["BRUTEFORCE_SAVE_ROOT"] == "previous partition root"
    assert build.os.environ["RECOMP_SAVE_DIR"] == "previous user-data root"
    assert build.os.environ["RECOMP_GPU"] == "cpu"
    # An explicit legacy trap replaces the framework's; they are exclusive.
    monkeypatch.setenv("RECOMP_PGRAPH_IRQ", "1")
    assert build.run_game(experimental_tutorial=True) == 0
    assert calls[-1][2]["RECOMP_PGRAPH_IRQ"] == "1"
    assert calls[-1][2]["RECOMP_PGRAPH_TRAP"] == "0"


def test_audio_compatibility_flag_conflicts_with_explicit_off():
    with pytest.raises(build.BuildError, match="cannot be combined"):
        build.run_game(experimental_audio=True, no_audio=True)


@pytest.mark.parametrize("kind", ["missing", "file", "nonempty"])
def test_isolated_saves_requires_an_existing_empty_directory(tmp_path, kind):
    root = tmp_path / kind
    if kind == "file":
        root.write_text("not a directory", encoding="utf-8")
    elif kind == "nonempty":
        root.mkdir()
        (root / "existing-data").write_text("preserve", encoding="utf-8")
    with pytest.raises(build.BuildError, match="requires an existing empty directory"):
        build.run_game(isolated_saves=root)
    if kind == "nonempty":
        assert (root / "existing-data").read_text(encoding="utf-8") == "preserve"


def test_run_cli_passes_graphics_tutorial_audio_and_isolation_options(monkeypatch):
    calls = []
    monkeypatch.setattr(
        build, "run_game",
        lambda config, graphics, tutorial, audio, saves, no_audio, profile:
            calls.append((config, graphics, tutorial, audio, saves, no_audio, profile)) or 0,
    )
    assert build.main(["run", "--config", "Debug", "--graphics"]) == 0
    assert build.main(["run", "--experimental-tutorial"]) == 0
    assert build.main(["run", "--experimental-tutorial", "--experimental-audio"]) == 0
    assert build.main(["run", "--no-audio"]) == 0
    assert build.main(["run", "--experimental-tutorial", "--isolated-saves", "fresh"]) == 0
    assert build.main(["run", "--compiler-profile", "ltcg"]) == 0
    assert calls == [
        ("Debug", True, False, False, None, False, "default"),
        ("Release", False, True, False, None, False, "default"),
        ("Release", False, True, True, None, False, "default"),
        ("Release", False, False, False, None, True, "default"),
        ("Release", False, True, False, Path("fresh"), False, "default"),
        ("Release", False, False, False, None, False, "ltcg"),
    ]


def stub_prepare_stages(monkeypatch, calls, generation_ok=True):
    monkeypatch.setattr(build, "check_build_tools", lambda: calls.append("tools"))
    monkeypatch.setattr(build, "setup_toolkit", lambda: calls.append("toolkit"))
    monkeypatch.setattr(build, "setup_dependencies", lambda: calls.append("dependencies"))
    monkeypatch.setattr(build, "extract_disc", lambda disc: calls.append(("extract", disc)))
    monkeypatch.setattr(build, "generate", lambda: calls.append("generate"))
    monkeypatch.setattr(
        build, "build", lambda config, parallel: calls.append(("build", config, parallel))
    )

    def latest():
        calls.append("latest")
        if not generation_ok:
            raise build.BuildError("Latest generation does not match")
        return Path("run"), Path("gen")

    monkeypatch.setattr(build, "latest_generation", latest)


def progress_lines(output):
    lines = [line for line in output.splitlines() if line.startswith("progress ")]
    fractions = [float(line.split()[1]) for line in lines]
    assert fractions == sorted(fractions) and fractions[0] == 0 and fractions[-1] == 1
    return lines


def test_prepare_extracts_the_disc_and_regenerates_only_when_stale(monkeypatch, capsys):
    monkeypatch.delenv("RECOMPLAUNCHER", raising=False)
    calls = []
    stub_prepare_stages(monkeypatch, calls, generation_ok=False)
    assert build.main(["prepare", "--disc", "F:/disc.iso"]) == 0
    assert calls == [
        "tools", "toolkit", "dependencies", ("extract", "F:/disc.iso"), "latest", "generate",
        ("build", "Release", 4),
    ]
    assert progress_lines(capsys.readouterr().out)[-1] == "progress 1.00 Ready to play"

    calls.clear()
    stub_prepare_stages(monkeypatch, calls, generation_ok=True)
    assert build.main(["prepare", "--disc", "F:/disc.iso", "--parallel", "8"]) == 0
    assert "generate" not in calls and calls[-1] == ("build", "Release", 8)
    assert "up to date" in capsys.readouterr().out


def test_prepare_without_a_disc_reuses_verified_files(tmp_path, monkeypatch, capsys):
    monkeypatch.delenv("RECOMPLAUNCHER", raising=False)
    calls = []
    stub_prepare_stages(monkeypatch, calls)
    monkeypatch.setattr(build, "GAME_DIR", tmp_path)
    monkeypatch.setattr(build, "load_json", lambda path: {})
    verified = []
    monkeypatch.setattr(build, "verify_xbe", lambda path, fingerprint: verified.append(path))
    assert build.main(["prepare"]) == 0
    assert verified == [tmp_path / "default.xbe"]
    assert not any(isinstance(call, tuple) and call[0] == "extract" for call in calls)
    progress_lines(capsys.readouterr().out)

    def missing(path, fingerprint):
        raise build.BuildError(f"Game executable not found: {path}")

    monkeypatch.setattr(build, "verify_xbe", missing)
    calls.clear()
    assert build.main(["prepare"]) == 1
    error = capsys.readouterr().err.strip().splitlines()[-1]
    assert error.endswith("Pick your disc image again.")
    assert "toolkit" in calls and "latest" not in calls


def test_prepare_names_every_missing_build_tool(monkeypatch, capsys):
    monkeypatch.setattr(build.shutil, "which", lambda name: None)
    monkeypatch.setattr(build, "visual_studio_installed", lambda: False)

    def no_capstone():
        raise build.BuildError("Install the packages in tools\\requirements.txt first")

    monkeypatch.setattr(build, "check_python_dependencies", no_capstone)
    monkeypatch.setattr(build, "setup_toolkit", lambda: pytest.fail("set up without tools"))
    assert build.main(["prepare", "--disc", "F:/disc.iso"]) == 1
    error = capsys.readouterr().err.strip().splitlines()[-1]
    for name in ("Git", "CMake", "Visual Studio 2022", "requirements.txt", "set the game up again"):
        assert name in error


def test_build_tools_check_accepts_a_complete_toolchain(monkeypatch):
    monkeypatch.setattr(build.shutil, "which", lambda name: f"C:/bin/{name}.exe")
    monkeypatch.setattr(build, "visual_studio_installed", lambda: True)
    monkeypatch.setattr(build, "check_python_dependencies", lambda: None)
    build.check_build_tools()


def test_visual_studio_check_uses_vswhere(tmp_path, monkeypatch):
    monkeypatch.setenv("ProgramFiles(x86)", str(tmp_path))
    assert build.visual_studio_installed() is False
    vswhere = tmp_path / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    vswhere.parent.mkdir(parents=True)
    vswhere.write_bytes(b"")
    seen = []

    def run(command, **kwargs):
        seen.append(command)
        return SimpleNamespace(returncode=0, stdout=seen_output.pop(0))

    seen_output = [
        '[{"installationPath": "C:/VS/BuildTools", "installationVersion": "17.14.1"}]\n',
        "[]\n",
        '[{"installationPath": "C:/VS/18/BuildTools", "installationVersion": "18.12.1"}]\n',
    ]
    monkeypatch.setattr(build.subprocess, "run", run)
    assert build.visual_studio_installed() is True
    assert build.visual_studio_installed() is False
    assert seen[0][0] == str(vswhere)
    assert build.VISUAL_STUDIO_VERSIONS in seen[0]
    assert build.visual_studio_generator() == "Visual Studio 18 2026"


def test_visual_studio_generator_reuses_existing_build_tree(tmp_path):
    (tmp_path / "CMakeCache.txt").write_text(
        "CMAKE_GENERATOR:INTERNAL=Visual Studio 17 2022\n", encoding="utf-8")
    assert build.visual_studio_generator(tmp_path) == "Visual Studio 17 2022"


def test_select_fingerprint_accepts_each_supported_executable(tmp_path, monkeypatch):
    north = b"north american executable"
    europe = b"european executable!!!!!!"
    paths = []
    for name, data in (("na.json", north), ("pal.json", europe)):
        path = tmp_path / name
        path.write_text(json.dumps({
            "xbe_size": len(data), "xbe_sha256": hashlib.sha256(data).hexdigest(),
        }), encoding="utf-8")
        paths.append(path)
    monkeypatch.setattr(build, "FINGERPRINT", paths[0])
    monkeypatch.setattr(build, "FINGERPRINT_PAL", paths[1])
    for data, expected in ((north, paths[0]), (europe, paths[1])):
        xbe = tmp_path / "default.xbe"
        xbe.write_bytes(data)
        selected, fingerprint = build.select_fingerprint(xbe)
        assert selected == expected
        assert fingerprint["xbe_sha256"] == hashlib.sha256(data).hexdigest()
    (tmp_path / "default.xbe").write_bytes(b"x" * len(north))
    with pytest.raises(build.BuildError, match="Unsupported executable SHA-256"):
        build.select_fingerprint(tmp_path / "default.xbe")


def test_launcher_prepare_moves_only_stale_pinned_downloads_aside(tmp_path, monkeypatch):
    current = tmp_path / ".deps" / "vulkan-headers"
    stale = tmp_path / ".deps" / "xboxrecomp"
    for path in (current, stale):
        path.mkdir(parents=True)
        (path / "marker").write_text(path.name, encoding="utf-8")

    def verify(path):
        if path.name == "xboxrecomp":
            raise build.ToolkitError("Unexpected xboxrecomp revision")
        return path

    build.retire_stale_dependency(current, verify)
    build.retire_stale_dependency(stale, verify)
    build.retire_stale_dependency(tmp_path / ".deps" / "dxc", verify)
    assert (current / "marker").is_file()
    assert not stale.exists()
    moved = list((tmp_path / ".deps" / "stale").iterdir())
    assert len(moved) == 1 and moved[0].name.startswith("xboxrecomp-")
    assert (moved[0] / "marker").read_text(encoding="utf-8") == "xboxrecomp"


def test_prepare_retires_stale_downloads_only_under_a_launcher(monkeypatch):
    calls = []
    stub_prepare_stages(monkeypatch, calls)
    monkeypatch.setattr(
        build, "retire_stale_dependency", lambda path, verify: calls.append(("retire", path.name))
    )
    monkeypatch.delenv("RECOMPLAUNCHER", raising=False)
    build.prepare("F:/disc.iso")
    assert not any(isinstance(call, tuple) and call[0] == "retire" for call in calls)
    monkeypatch.setenv("RECOMPLAUNCHER", "1")
    calls.clear()
    build.prepare("F:/disc.iso")
    assert calls[1:4] == [("retire", "xboxrecomp"), ("retire", "vulkan-headers"), ("retire", "dxc")]


def test_heartbeat_repeats_progress_during_long_stages(capsys):
    with build.heartbeat(0.3, "Recompiling", interval=0.01):
        time.sleep(0.1)
    lines = capsys.readouterr().out.splitlines()
    assert lines[0] == "progress 0.30 Recompiling"
    assert len(lines) > 1 and all(line.startswith("progress 0.30 Recompiling (") for line in lines[1:])


def test_data_folder_prefers_explicit_then_launcher_then_local_app_data(tmp_path):
    local = tmp_path / "local"
    assert build.data_dir({"LOCALAPPDATA": str(local)}) == local / "BruteForce"
    launcher_data = tmp_path / "recompdata"
    env = {"LOCALAPPDATA": str(local), "RECOMPLAUNCHER_DATA": str(launcher_data)}
    assert build.data_dir(env) == launcher_data.resolve()
    env["BRUTEFORCE_DATA"] = str(tmp_path / "portable")
    assert build.data_dir(env) == (tmp_path / "portable").resolve()
    with pytest.raises(build.BuildError, match="BRUTEFORCE_DATA"):
        build.data_dir({})


def write_title_saves(root, marker):
    for kind in ("UDATA", "TDATA"):
        folder = root / kind / build.TITLE_ID
        folder.mkdir(parents=True)
        (folder / "save.bin").write_text(f"{marker} {kind}", encoding="utf-8")


def test_data_folder_adopts_previous_saves_and_shader_cache_once(tmp_path, capsys):
    local = tmp_path / "local"
    write_title_saves(local / "xboxrecomp", "previous")
    (local / "xboxrecomp" / "UDATA" / "other-title").mkdir()
    old_cache = local / "BruteForce" / "shader-cache"
    old_cache.mkdir(parents=True)
    (old_cache / "ps_1.bin").write_bytes(b"shader")
    env = {"LOCALAPPDATA": str(local)}

    root = build.configure_data_dir(env)
    assert root == local / "BruteForce"
    saves = root / "saves"
    for kind in ("UDATA", "TDATA"):
        copied = saves / kind / build.TITLE_ID / "save.bin"
        assert copied.read_text(encoding="utf-8") == f"previous {kind}"
        assert (local / "xboxrecomp" / kind / build.TITLE_ID / "save.bin").is_file()
    assert not (saves / "UDATA" / "other-title").exists()
    assert (root / "cache" / "shader-cache" / "ps_1.bin").read_bytes() == b"shader"
    assert not old_cache.exists()
    assert env["BRUTEFORCE_SAVE_ROOT"] == str(root / "cache" / "console")
    assert env["RECOMP_SAVE_DIR"] == str(saves)
    assert env["RECOMP_GPU_PSCACHE_DIR"] == str(root / "cache" / "shader-cache")
    assert (root / "cache" / "console").is_dir()
    assert capsys.readouterr().out.count("Copied") == 2

    (saves / "UDATA" / build.TITLE_ID / "save.bin").write_text("newer", encoding="utf-8")
    build.configure_data_dir({"LOCALAPPDATA": str(local)})
    assert (saves / "UDATA" / build.TITLE_ID / "save.bin").read_text(encoding="utf-8") == "newer"
    assert "Copied" not in capsys.readouterr().out


def test_launcher_data_folder_copies_saves_from_the_default_data_folder(tmp_path):
    local = tmp_path / "local"
    write_title_saves(local / "BruteForce" / "saves", "default")
    write_title_saves(local / "xboxrecomp", "older")
    recompdata = tmp_path / "install" / "recompdata"
    env = {"LOCALAPPDATA": str(local), "RECOMPLAUNCHER_DATA": str(recompdata)}
    assert build.configure_data_dir(env) == recompdata.resolve()
    copied = recompdata / "saves" / "UDATA" / build.TITLE_ID / "save.bin"
    assert copied.read_text(encoding="utf-8") == "default UDATA"


def test_data_folder_respects_explicit_save_and_cache_settings(tmp_path):
    env = {
        "BRUTEFORCE_DATA": str(tmp_path / "data"),
        "RECOMP_SAVE_DIR": "chosen saves",
        "RECOMP_GPU_PSCACHE_DIR": "chosen cache",
    }
    build.configure_data_dir(env)
    assert env["RECOMP_SAVE_DIR"] == "chosen saves"
    assert "BRUTEFORCE_SAVE_ROOT" not in env
    assert env["RECOMP_GPU_PSCACHE_DIR"] == "chosen cache"
    assert not (tmp_path / "data" / "saves").exists()


def test_non_ascii_data_folder_keeps_saves_under_the_unicode_root(tmp_path):
    root = tmp_path / "José"
    env = {"BRUTEFORCE_DATA": str(root), "RECOMP_SAVE_DIR": ""}
    build.configure_data_dir(env)
    assert env["BRUTEFORCE_SAVE_ROOT"] == str(root.resolve() / "saves")
    assert "RECOMP_SAVE_DIR" not in env
    assert (root / "saves").is_dir()


def test_fsr1_headers_embed_only_when_unmodified(tmp_path):
    import embed_fsr1

    source = ROOT / "src" / "fidelityfx_fsr"
    output = tmp_path / "fsr1_sources.h"
    assert embed_fsr1.main(["--source-dir", str(source), "--output", str(output)]) == 0
    text = output.read_text(encoding="ascii")
    for name, symbol, _ in embed_fsr1.HEADERS:
        size = (source / name).stat().st_size
        assert f"static const char {symbol}[] = {{" in text
        assert f"/* {name}, {size} bytes */" in text
    stamp = output.stat().st_mtime_ns
    time.sleep(0.01)
    assert embed_fsr1.main(["--source-dir", str(source), "--output", str(output)]) == 0
    assert output.stat().st_mtime_ns == stamp, "an unchanged header is not rewritten"

    tampered = tmp_path / "tampered"
    tampered.mkdir()
    for name, _, _ in embed_fsr1.HEADERS:
        (tampered / name).write_bytes((source / name).read_bytes())
    with (tampered / "ffx_fsr1.h").open("ab") as handle:
        handle.write(b"\n")
    with pytest.raises(RuntimeError, match="must stay unmodified"):
        embed_fsr1.read_verified(tampered)


def test_vulkan_shaders_refuse_modified_fsr1_headers(tmp_path, monkeypatch):
    import compile_vulkan_shaders
    import embed_fsr1

    source = ROOT / "src" / "fidelityfx_fsr"
    tampered = tmp_path / "tampered"
    tampered.mkdir()
    for name, _, _ in embed_fsr1.HEADERS:
        (tampered / name).write_bytes((source / name).read_bytes())
    with (tampered / "ffx_a.h").open("ab") as handle:
        handle.write(b"\n")
    dxc = tmp_path / "dxc.exe"
    dxc.write_bytes(b"")
    calls = []
    monkeypatch.setattr(compile_vulkan_shaders, "compile_shader",
                        lambda *args, **kwargs: calls.append(args))
    arguments = [
        "--dxc", str(dxc),
        "--source", str(ROOT / "src" / "gpu" / "vulkan_base.hlsl"),
        "--present-source", str(ROOT / "src" / "gpu" / "vulkan_present.hlsl"),
        "--fsr1-dir", str(tampered),
        "--output", str(tmp_path / "vulkan_shaders.h"),
    ]
    with pytest.raises(RuntimeError, match="must stay unmodified"):
        compile_vulkan_shaders.main(arguments)
    assert not calls, "no shader is compiled from modified headers"


def test_vulkan_present_shaders_use_hlsl_2018_and_the_fsr1_headers():
    import compile_vulkan_shaders

    flags = compile_vulkan_shaders.PRESENT_FLAGS
    assert flags == ("-HV", "2018"), "the FSR 1 headers need HLSL 2018 ternaries"
    entries = {entry for _, entry, _ in compile_vulkan_shaders.PRESENT_SHADERS}
    assert entries == {"present_vs", "present_box_ps", "present_catmull_ps",
                       "present_easu_ps", "present_rcas_ps"}
    base = {entry for _, entry, _ in compile_vulkan_shaders.SHADERS}
    assert not entries & base
