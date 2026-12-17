#!/usr/bin/env python3
"""Extract, recompile, build, and run a locally supplied Brute Force disc."""

import argparse
from collections import deque
from contextlib import contextmanager
import hashlib
import importlib.metadata
import json
import os
from pathlib import Path, PureWindowsPath
import re
import shutil
import subprocess
import sys
import threading
import time
import uuid

from toolkit import (
    ROOT, TOOLKIT_BASE, TOOLKIT_DIR, TOOLKIT_TREE, ToolkitError, codegen_tree, setup_toolkit,
    verify_toolkit,
)
from dependencies import (
    DXC_DIR, VULKAN_HEADERS_DIR, DependencyError, setup_dependencies, verify_dependencies,
    verify_dxc, verify_vulkan_headers,
)


GAME_DIR = ROOT / "game" / "disc"
ANALYSIS_DIR = ROOT / "analysis"
GENERATED_DIR = ROOT / "generated"
BUILD_DIR = ROOT / "build"
FINGERPRINT = ROOT / "fingerprints" / "retail.json"
# The European release's executable has the same code layout as the North
# American one: every title-specific guest address used by src/ and the
# function seeds was checked against it (docs/FINDINGS.md, PAL section).
FINGERPRINT_PAL = ROOT / "fingerprints" / "retail-pal.json"
SEED_FUNCTIONS = ROOT / "fingerprints" / "retail-seeds.json"
MANUAL_SOURCE = ROOT / "src" / "recomp_manual.c"
CHUNK_SIZE = 1024 * 1024
TITLE_ID = "4d53001e"
# Earlier releases left saves in the framework's shared default folder.
PREVIOUS_SAVE_FOLDER = "xboxrecomp"


class BuildError(Exception):
    pass


def load_json(path):
    with Path(path).open("r", encoding="utf-8") as stream:
        return json.load(stream)


def write_json(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(f"{path.name}.{uuid.uuid4().hex}.tmp")
    try:
        with temporary.open("x", encoding="utf-8") as stream:
            json.dump(value, stream, indent=2)
            stream.write("\n")
        os.replace(temporary, path)
    finally:
        if temporary.exists():
            temporary.unlink()


def sha256_file(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        while chunk := stream.read(CHUNK_SIZE):
            digest.update(chunk)
    return digest.hexdigest()


def verify_xbe(path, fingerprint):
    path = Path(path)
    if not path.is_file():
        raise BuildError(f"Game executable not found: {path}")
    if path.stat().st_size != fingerprint["xbe_size"]:
        raise BuildError(f"Unsupported executable size: {path}")
    actual = sha256_file(path)
    if actual != fingerprint["xbe_sha256"]:
        raise BuildError(f"Unsupported executable SHA-256: {actual} ({path})")
    return actual


def fingerprint_files():
    """The supported executables' fingerprint files, North American first."""
    return [Path(path) for path in (FINGERPRINT, FINGERPRINT_PAL) if Path(path).is_file()]


def select_fingerprint(path=None):
    """Return (fingerprint file, fingerprint) for a supported executable.

    The extracted default.xbe is used when no path is given. The first
    mismatch is reported when no fingerprint matches.
    """
    path = Path(path) if path is not None else GAME_DIR / "default.xbe"
    errors = []
    for fingerprint_path in fingerprint_files():
        fingerprint = load_json(fingerprint_path)
        try:
            verify_xbe(path, fingerprint)
        except BuildError as exc:
            errors.append(exc)
            continue
        return fingerprint_path, fingerprint
    if errors:
        raise errors[0]
    raise BuildError("No executable fingerprints are installed")


def validate_disc_paths(entries):
    files = set()
    directories = set()
    safe = []
    for directory, entry in entries:
        parts = (directory.split("/") if directory else []) + [entry.name]
        for part in parts:
            if (
                not part
                or part in (".", "..")
                or part.endswith((" ", "."))
                or any(ord(char) < 32 or char in '<>:"/\\|?*' for char in part)
                or PureWindowsPath(part).is_reserved()
            ):
                raise BuildError(f"Unsafe disc path component: {part!r}")
        normalized = tuple(part.casefold() for part in parts)
        if normalized in files:
            raise BuildError(f"Case-insensitive disc path collision: {'/'.join(parts)}")
        files.add(normalized)
        directories.update(normalized[:index] for index in range(1, len(normalized)))
        safe.append((parts, entry))
    collisions = files & directories
    if collisions:
        raise BuildError(f"Disc file and directory paths collide: {next(iter(collisions))}")
    return safe


def copy_or_verify(source, offset, size, destination, root):
    destination = Path(destination)
    root = Path(root).resolve()
    if not destination.resolve().is_relative_to(root):
        raise BuildError(f"Extraction path leaves the game directory: {destination}")
    if destination.is_symlink():
        raise BuildError(f"Refusing a symbolic-link destination: {destination}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    if not destination.parent.resolve().is_relative_to(root):
        raise BuildError(f"Extraction directory leaves the game directory: {destination}")

    exists = destination.exists()
    if exists and (not destination.is_file() or destination.stat().st_size != size):
        raise BuildError(f"Existing file differs from the disc; not overwriting: {destination}")
    source.seek(offset)
    created = False
    try:
        with destination.open("rb" if exists else "xb") as target:
            created = not exists
            remaining = size
            while remaining:
                count = min(CHUNK_SIZE, remaining)
                chunk = source.read(count)
                if len(chunk) != count:
                    raise BuildError(f"Disc image is truncated while reading {destination}")
                if exists:
                    if target.read(count) != chunk:
                        raise BuildError(
                            f"Existing file differs from the disc; not overwriting: {destination}"
                        )
                else:
                    target.write(chunk)
                remaining -= count
    except (OSError, BuildError):
        if created:
            destination.unlink(missing_ok=True)
        raise


def extract_disc(image, destination=GAME_DIR):
    toolkit = verify_toolkit()
    fingerprints = [load_json(path) for path in fingerprint_files()]
    image = Path(image).resolve()
    destination = Path(destination)
    if not image.is_file():
        raise BuildError(f"Disc image not found: {image}")

    sys.path.insert(0, str(toolkit))
    from tools.xiso.xdvdfs import SECTOR, Xiso, XisoError

    try:
        with Xiso(str(image)) as disc:
            executable = disc.find("default.xbe")
            if executable is None or executable.is_dir:
                raise BuildError("Disc image has no root default.xbe")
            sized = [item for item in fingerprints if item["xbe_size"] == executable.size]
            if not sized:
                raise BuildError("Disc image contains an unsupported executable size")
            digest = hashlib.sha256(disc.read(executable)).hexdigest()
            matching = [item for item in sized if item["xbe_sha256"] == digest]
            if not matching:
                raise BuildError("Disc image contains an unsupported executable")
            fingerprint = matching[0]
            entries = validate_disc_paths(list(disc.walk()))
            destination.mkdir(parents=True, exist_ok=True)
            with image.open("rb") as source:
                for index, (parts, entry) in enumerate(entries, 1):
                    copy_or_verify(
                        source,
                        disc.base + entry.sector * SECTOR,
                        entry.size,
                        destination.joinpath(*parts),
                        destination,
                    )
                    if index % 50 == 0 or index == len(entries):
                        print(f"Extracted or verified {index}/{len(entries)} files", flush=True)
    except XisoError as exc:
        raise BuildError(f"Cannot read Xbox disc image: {exc}") from exc
    verify_xbe(destination / "default.xbe", fingerprint)


def check_python_dependencies():
    try:
        version = importlib.metadata.version("capstone")
    except importlib.metadata.PackageNotFoundError as exc:
        raise BuildError("Install the packages in tools\\requirements.txt first") from exc
    if version != "5.0.9":
        raise BuildError(
            f"Expected capstone 5.0.9, found {version}; install tools\\requirements.txt"
        )


def run_logged(name, command, cwd, log):
    print(f"[{name}] started; log: {log}", flush=True)
    env = os.environ.copy()
    env["PYTHONIOENCODING"] = "utf-8"
    env["PYTHONUNBUFFERED"] = "1"
    started = time.monotonic()
    with Path(log).open("w", encoding="utf-8") as stream:
        stream.write(f"Command: {subprocess.list2cmdline([str(arg) for arg in command])}\n")
        stream.write(f"Working directory: {cwd}\n\n")
        stream.flush()
        result = subprocess.run(
            [str(arg) for arg in command],
            cwd=cwd,
            env=env,
            stdin=subprocess.DEVNULL,
            stdout=stream,
            stderr=subprocess.STDOUT,
            check=False,
        )
    elapsed = round(time.monotonic() - started, 1)
    if result.returncode:
        with Path(log).open("r", encoding="utf-8", errors="replace") as stream:
            tail = deque(stream, maxlen=20)
        sys.stderr.writelines(tail)
        raise BuildError(f"{name} failed with exit {result.returncode}; see {log}")
    print(f"[{name}] completed in {elapsed}s", flush=True)
    return elapsed


def check_translation(run_dir, gen_dir):
    summary = load_json(Path(run_dir) / "recomp" / "summary.json")
    if summary["failed"] != 0 or summary["translated"] <= 0:
        raise BuildError(
            f"Recompiler reported {summary['failed']} failed translations "
            f"and {summary['translated']} translated functions"
        )
    for required in ("recomp_types.h", "recomp_funcs.h", "recomp_dispatch.c"):
        if not (Path(gen_dir) / required).is_file():
            raise BuildError(f"Recompiler did not produce {required}")
    if not list(Path(gen_dir).glob("recomp_[0-9]*.c")):
        raise BuildError("Recompiler did not produce any function source files")
    unimplemented = sum(len(addresses) for addresses in summary.get("unimplemented", {}).values())
    unresolved = summary.get("unresolved_stubs", 0)
    if unimplemented or unresolved:
        print(
            f"WARNING: {unresolved} unresolved call targets and "
            f"{unimplemented} untranslated instruction sites remain; "
            "this is not evidence that the game is playable.",
            file=sys.stderr,
            flush=True,
        )
    return {
        "translated": summary["translated"],
        "unresolved_stubs": unresolved,
        "unimplemented_sites": unimplemented,
    }


def load_function_seeds():
    seeds = load_json(SEED_FUNCTIONS)
    if not isinstance(seeds, list):
        raise BuildError("Function seeds must be a JSON array")
    addresses = set()
    for seed in seeds:
        start = seed.get("start") if isinstance(seed, dict) else None
        if not isinstance(start, str) or re.fullmatch(r"0x[0-9a-fA-F]{8}", start) is None:
            raise BuildError(f"Invalid function seed: {seed!r}")
        address = int(start, 16)
        if address in addresses:
            raise BuildError(f"Duplicate function seed: {start}")
        addresses.add(address)
    return addresses


def check_seed_dispatch(gen_dir, addresses=None):
    if addresses is None:
        addresses = load_function_seeds()
    dispatch = (Path(gen_dir) / "recomp_dispatch.c").read_text(encoding="utf-8")
    generated = {
        int(address, 16)
        for address in re.findall(
            r"^\s*\{\s*(0x[0-9a-f]{8})u\s*,",
            dispatch,
            re.IGNORECASE | re.MULTILINE,
        )
    }
    missing = sorted(addresses - generated)
    if missing:
        raise BuildError(
            "Recompiler omitted seeded function targets from dispatch: "
            + ", ".join(f"0x{address:08X}" for address in missing)
        )


def check_usb_interrupt_sequence(gen_dir):
    cli_marker = 'RECOMP_UNIMPL("cli", 0x00384FA5u);'
    sti_marker = 'RECOMP_UNIMPL("sti", 0x00384FB6u);'
    cli_count = sti_count = valid = 0
    expected_loads = (
        "eax = MEM32(ecx + 8);",
        "eax = ZX16(MEM16(eax + 0x80));",
        "ebx = MEM32(-25157620);",
    )
    for path in Path(gen_dir).glob("recomp_[0-9]*.c"):
        text = path.read_text(encoding="utf-8")
        cli_count += text.count(cli_marker)
        sti_count += text.count(sti_marker)
        if cli_marker not in text or sti_marker not in text:
            continue
        start = text.index(cli_marker) + len(cli_marker)
        end = text.index(sti_marker)
        if end <= start:
            continue
        between = text[start:end].splitlines()
        if between and re.fullmatch(r"/\*[^*\r\n]*\*/", between[0].strip()):
            between.pop(0)
        loads = [line.strip() for line in between if line.strip()]
        after = text[end + len(sti_marker):].splitlines()
        if after and re.fullmatch(r"/\*[^*\r\n]*\*/", after[0].strip()):
            after.pop(0)
        following = next((line.strip() for line in after if line.strip()), "")
        if (
            tuple(loads) == expected_loads
            and following == "esi = eax;"
        ):
            valid += 1
    if cli_count != 1 or sti_count != 1 or valid != 1:
        raise BuildError(
            "Generated XPP interrupt-mask sequence does not match the guarded USB model"
        )


def generate():
    toolkit = verify_toolkit()
    check_python_dependencies()
    xbe = GAME_DIR / "default.xbe"
    fingerprint_path, fingerprint = select_fingerprint(xbe)
    xbe_sha256 = fingerprint["xbe_sha256"]
    fingerprint_sha256 = sha256_file(fingerprint_path)
    seed_sha256 = sha256_file(SEED_FUNCTIONS)
    seeds = load_function_seeds()
    manual_sha256 = sha256_file(MANUAL_SOURCE)
    run_id = time.strftime("%Y%m%d-%H%M%S") + "-" + uuid.uuid4().hex[:8]
    run_dir = ANALYSIS_DIR / "runs" / run_id
    gen_dir = GENERATED_DIR / run_id
    run_dir.mkdir(parents=True, exist_ok=False)
    gen_dir.mkdir(parents=True, exist_ok=False)
    disasm_dir = run_dir / "disasm"
    funcid_dir = run_dir / "funcid"
    abi_dir = run_dir / "abi"
    analysis_json = run_dir / "default_analysis.json"
    py = sys.executable
    stages = [
        ("parse", [py, "-m", "tools.xbe_parser", xbe, "--json", analysis_json]),
        (
            "disasm",
            [
                py, "-m", "tools.disasm", xbe, "--analysis-json", analysis_json,
                "--output", disasm_dir, "--seed-functions", SEED_FUNCTIONS, "--verbose",
            ],
        ),
        (
            "funcid",
            [
                py, "-m", "tools.func_id", xbe,
                "--functions", disasm_dir / "functions.json",
                "--strings", disasm_dir / "strings.json",
                "--xrefs", disasm_dir / "xrefs.json",
                "--output", funcid_dir, "--verbose",
            ],
        ),
        (
            "abi",
            [
                py, "-m", "tools.abi_analysis", xbe,
                "--disasm-dir", disasm_dir, "--func-id-dir", funcid_dir,
                "--output-dir", abi_dir, "--verbose",
            ],
        ),
        (
            "recomp",
            [
                py, "-m", "tools.recomp", xbe, "--all", "--split", "250",
                "--game-name", "Brute Force", "--disasm-dir", disasm_dir,
                "--func-id-dir", funcid_dir, "--abi-dir", abi_dir,
                "--output-dir", run_dir / "recomp", "--gen-dir", gen_dir,
                "--exclude-manual", MANUAL_SOURCE,
            ],
        ),
    ]
    manifest = {
        "run_id": run_id,
        "status": "running",
        "xbe_sha256": xbe_sha256,
        "fingerprint_sha256": fingerprint_sha256,
        "seed_sha256": seed_sha256,
        "manual_sha256": manual_sha256,
        "toolkit_base": TOOLKIT_BASE,
        "toolkit_tree": TOOLKIT_TREE,
        "toolkit_codegen_tree": current_codegen_tree(toolkit),
        "python": sys.version.split()[0],
        "capstone": importlib.metadata.version("capstone"),
        "steps": [],
    }
    manifest_path = run_dir / "manifest.json"
    write_json(manifest_path, manifest)
    try:
        for name, command in stages:
            elapsed = run_logged(name, command, toolkit, run_dir / f"{name}.log")
            manifest["steps"].append({"name": name, "seconds": elapsed})
            write_json(manifest_path, manifest)
            if name == "parse":
                analysis = load_json(analysis_json)
                if (
                    analysis["title_id"].lower() != fingerprint["title_id"].lower()
                    or analysis["entry_point"].lower() != fingerprint["entry_point"].lower()
                ):
                    raise BuildError("Parsed XBE identity does not match the fingerprint")
        if (sha256_file(fingerprint_path) != fingerprint_sha256 or
                sha256_file(SEED_FUNCTIONS) != seed_sha256 or
                sha256_file(MANUAL_SOURCE) != manual_sha256):
            raise BuildError("Fingerprint, function seeds, or manual source changed during generation")
        manifest["translation"] = check_translation(run_dir, gen_dir)
        check_seed_dispatch(gen_dir, seeds)
        check_usb_interrupt_sequence(gen_dir)
    except (BuildError, OSError, subprocess.SubprocessError, json.JSONDecodeError, KeyError) as exc:
        manifest["status"] = "failed"
        manifest["error"] = str(exc)
        write_json(manifest_path, manifest)
        raise
    manifest["status"] = "generated"
    write_json(manifest_path, manifest)
    write_json(ANALYSIS_DIR / "latest.json", {"run_id": run_id})
    print(f"Generated sources: {gen_dir}", flush=True)


def current_codegen_tree(toolkit=None):
    try:
        return codegen_tree() if toolkit is None else codegen_tree(toolkit)
    except (OSError, subprocess.CalledProcessError):
        return None


def generation_toolkit_matches(manifest):
    """Accept generated code made by the same recompiler and runtime template.

    Runtime-only framework patches do not change generated code; build and run
    still require the exact toolkit tree through the build metadata.
    """
    if manifest.get("toolkit_tree") == TOOLKIT_TREE:
        return True
    current = current_codegen_tree()
    if current is None:
        return False
    recorded = manifest.get("toolkit_codegen_tree")
    if recorded is None and isinstance(manifest.get("toolkit_tree"), str):
        try:
            recorded = codegen_tree(tree=manifest["toolkit_tree"])
        except (OSError, subprocess.CalledProcessError):
            return False
    return recorded == current


def latest_generation():
    pointer = ANALYSIS_DIR / "latest.json"
    if not pointer.is_file():
        raise BuildError("No generated sources; run the generate command first")
    run_id = load_json(pointer)["run_id"]
    if (
        not isinstance(run_id, str)
        or re.fullmatch(r"[0-9]{8}-[0-9]{6}-[0-9a-f]{8}", run_id) is None
    ):
        raise BuildError("Invalid run ID in analysis\\latest.json")
    run_dir = ANALYSIS_DIR / "runs" / run_id
    manifest = load_json(run_dir / "manifest.json")
    if (
        manifest.get("status") != "generated"
        or manifest.get("toolkit_base") != TOOLKIT_BASE
        or not generation_toolkit_matches(manifest)
    ):
        raise BuildError(
            "Latest generation does not match the game, fingerprint, function seeds, manual source, "
            "or pinned toolkit; run generate again"
        )
    fingerprint_path, fingerprint = select_fingerprint()
    if (
        manifest.get("fingerprint_sha256") != sha256_file(fingerprint_path)
        or manifest.get("seed_sha256") != sha256_file(SEED_FUNCTIONS)
        or manifest.get("manual_sha256") != sha256_file(MANUAL_SOURCE)
        or manifest.get("xbe_sha256") != fingerprint["xbe_sha256"]
    ):
        raise BuildError(
            "Latest generation does not match the game, fingerprint, function seeds, manual source, "
            "or pinned toolkit; run generate again"
        )
    gen_dir = GENERATED_DIR / run_id
    if not gen_dir.is_dir():
        raise BuildError(f"Generated source directory is missing: {gen_dir}")
    check_translation(run_dir, gen_dir)
    check_seed_dispatch(gen_dir)
    check_usb_interrupt_sequence(gen_dir)
    return run_dir, gen_dir


def cmake_build_command(config, parallel, extra_targets=()):
    return cmake_build_command_for_dir(BUILD_DIR, config, parallel, extra_targets)


def cmake_build_command_for_dir(build_dir, config, parallel, extra_targets=()):
    command = ["cmake", "--build", build_dir, "--config", config, "--parallel", str(parallel)]
    if extra_targets:
        command.extend(["--target", "bruteforce", *extra_targets])
    return command


def compiler_profile_settings(profile):
    profiles = {
        "default": (BUILD_DIR, False, False),
        "ltcg": (BUILD_DIR / "compiler-ltcg", True, False),
        "avx2": (BUILD_DIR / "compiler-avx2", False, True),
    }
    try:
        return profiles[profile]
    except KeyError as exc:
        raise BuildError(f"Unknown compiler profile: {profile}") from exc


def build(config="Release", parallel=4, extra_targets=(), compiler_profile="default"):
    toolkit = verify_toolkit()
    vulkan_headers, dxc = verify_dependencies()
    run_dir, gen_dir = latest_generation()
    if parallel < 1:
        raise BuildError("Build parallelism must be at least one")
    build_dir, ltcg, avx2 = compiler_profile_settings(compiler_profile)
    if compiler_profile != "default" and config != "Release":
        raise BuildError("Experimental compiler profiles require a Release build")
    fingerprint_path, fingerprint = select_fingerprint()
    build_dir.mkdir(parents=True, exist_ok=True)
    configure = [
        "cmake", "-S", ROOT, "-B", build_dir,
        "-G", visual_studio_generator(build_dir), "-A", "x64",
        f"-DXBOXRECOMP_DIR={toolkit}", f"-DBRUTEFORCE_GEN_DIR={gen_dir}",
        f"-DBRUTEFORCE_FINGERPRINT_FILE={Path(fingerprint_path).resolve().as_posix()}",
        f"-DBRUTEFORCE_VULKAN_HEADERS_DIR={vulkan_headers}",
        f"-DBRUTEFORCE_DXC={dxc}",
        f"-DBRUTEFORCE_COMPILE_JOBS={parallel}",
        f"-DBRUTEFORCE_ENABLE_LTCG={'ON' if ltcg else 'OFF'}",
        f"-DBRUTEFORCE_ENABLE_AVX2={'ON' if avx2 else 'OFF'}",
    ]
    log_suffix = "" if compiler_profile == "default" else f"-{compiler_profile}"
    run_logged("configure", configure, ROOT, run_dir / f"configure{log_suffix}.log")
    run_logged(
        "build",
        cmake_build_command_for_dir(build_dir, config, parallel, extra_targets),
        ROOT,
        run_dir / f"build-{config}{log_suffix}.log",
    )
    executable = build_dir / config / "bruteforce.exe"
    if not executable.is_file():
        raise BuildError(f"Build succeeded but the executable is missing: {executable}")
    write_json(
        build_dir / "latest.json",
        {
            "run_id": run_dir.name,
            "config": config,
            "xbe_sha256": fingerprint["xbe_sha256"],
            "toolkit_tree": TOOLKIT_TREE,
            "compiler_profile": compiler_profile,
            "ltcg": ltcg,
            "avx2": avx2,
        },
    )
    print(f"Built: {executable}", flush=True)


def data_dir(env=None):
    """The one folder for settings, saves, caches and logs.

    BRUTEFORCE_DATA wins, then RECOMPLAUNCHER_DATA (set by RecompLauncher),
    then %LOCALAPPDATA%\\BruteForce.
    """
    env = os.environ if env is None else env
    for name in ("BRUTEFORCE_DATA", "RECOMPLAUNCHER_DATA"):
        if env.get(name):
            return Path(env[name]).resolve()
    local_app_data = env.get("LOCALAPPDATA")
    if not local_app_data:
        raise BuildError("LOCALAPPDATA is not set; set BRUTEFORCE_DATA to a data folder")
    return Path(local_app_data) / "BruteForce"


def data_paths(root):
    root = Path(root)
    return {
        "settings": root / "settings.json",
        "saves": root / "saves",
        "console": root / "cache" / "console",
        "shader_cache": root / "cache" / "shader-cache",
        "logs": root / "logs",
    }


def adopt_previous_data(root, env=None):
    """Copy saves from earlier locations and move the old shader cache, once."""
    env = os.environ if env is None else env
    paths = data_paths(root)
    local_app_data = env.get("LOCALAPPDATA")
    sources = []
    if local_app_data:
        # The default data folder (for a launcher's own folder), then the old location.
        sources = [
            data_paths(Path(local_app_data) / "BruteForce")["saves"],
            Path(local_app_data) / PREVIOUS_SAVE_FOLDER,
        ]
    for kind in ("UDATA", "TDATA"):
        destination = paths["saves"] / kind / TITLE_ID
        if destination.exists():
            continue
        for source_root in sources:
            source = source_root / kind / TITLE_ID
            if not source.is_dir() or source.resolve() == destination.resolve():
                continue
            partial = destination.with_name(f"{destination.name}.{uuid.uuid4().hex}.tmp")
            shutil.copytree(source, partial)
            partial.rename(destination)
            print(f"Copied {kind} saves from {source} to {destination}", flush=True)
            break
    old_cache = Path(root) / "shader-cache"
    if old_cache.is_dir() and not paths["shader_cache"].exists():
        paths["shader_cache"].parent.mkdir(parents=True, exist_ok=True)
        old_cache.rename(paths["shader_cache"])


def configure_data_dir(env):
    """Point saves and the shader cache into the data folder unless already set."""
    root = data_dir(env)
    paths = data_paths(root)
    saves_configured = env.get("BRUTEFORCE_SAVE_ROOT") or env.get("RECOMP_SAVE_DIR")
    if not saves_configured:
        adopt_previous_data(root, env)
        paths["saves"].mkdir(parents=True, exist_ok=True)
        if str(paths["saves"]).isascii():
            # Partition images and the cache drives go under cache\, saves alone
            # under saves\. RECOMP_SAVE_DIR is read as a narrow string, so only
            # an ASCII path survives it.
            paths["console"].mkdir(parents=True, exist_ok=True)
            env["BRUTEFORCE_SAVE_ROOT"] = str(paths["console"])
            env["RECOMP_SAVE_DIR"] = str(paths["saves"])
        else:
            # BRUTEFORCE_SAVE_ROOT is read as Unicode and also holds the saves.
            env["BRUTEFORCE_SAVE_ROOT"] = str(paths["saves"])
            env.pop("RECOMP_SAVE_DIR", None)
    if not env.get("RECOMP_GPU_PSCACHE_DIR"):
        paths["shader_cache"].mkdir(parents=True, exist_ok=True)
        env["RECOMP_GPU_PSCACHE_DIR"] = str(paths["shader_cache"])
    return root


def prepare_game_run(config="Release", graphics=False, experimental_tutorial=False,
                     experimental_audio=False, isolated_saves=None, base_env=None,
                     no_audio=False, compiler_profile="default"):
    """Validate the build and return (command, working directory, environment)."""
    if experimental_audio and no_audio:
        raise BuildError("--experimental-audio and --no-audio cannot be combined")
    save_root = None
    if isolated_saves is not None:
        save_root = Path(isolated_saves).resolve()
        if not save_root.is_dir() or next(save_root.iterdir(), None) is not None:
            raise BuildError("--isolated-saves requires an existing empty directory")
    _, fingerprint = select_fingerprint()
    run_dir, _ = latest_generation()
    build_dir, ltcg, avx2 = compiler_profile_settings(compiler_profile)
    if compiler_profile != "default" and config != "Release":
        raise BuildError("Experimental compiler profiles require a Release build")
    executable = build_dir / config / "bruteforce.exe"
    metadata = build_dir / "latest.json"
    if not executable.is_file() or not metadata.is_file():
        raise BuildError(f"No {config} executable; run the build command first")
    built = load_json(metadata)
    if (
        built.get("config") != config
        or built.get("xbe_sha256") != fingerprint["xbe_sha256"]
        or built.get("run_id") != run_dir.name
        or built.get("toolkit_tree") != TOOLKIT_TREE
        or built.get("compiler_profile", "default") != compiler_profile
        or built.get("ltcg", False) is not ltcg
        or built.get("avx2", False) is not avx2
    ):
        raise BuildError("Build metadata does not match the requested game and configuration")
    env = dict(os.environ if base_env is None else base_env)
    env.setdefault("RECOMP_ZERO_DELAY_SLEEP", "1")
    # The I/O worker sub_00264620 can see its raised handle count before the
    # new slot is filled; a failed wait ends the thread (FINDINGS).
    env.setdefault("RECOMP_WAIT_ANY_SKIP_NULL", "1")
    env.setdefault("RECOMP_GUEST_CPUS", "one")
    env.setdefault("RECOMP_VBLANK", "1")
    env.setdefault("RECOMP_STUB_LOG", "1")
    env.setdefault("RECOMP_AUDIO", "1")
    if experimental_tutorial:
        env.update({
            "RECOMP_USB": "1",
            "RECOMP_PB_WALK": "staged",
            "RECOMP_VBLANK": "1",
        })
        # The framework's software-method trap by default; an explicit
        # RECOMP_PGRAPH_IRQ=1 selects the legacy local trap instead (the two
        # are exclusive).
        if env.get("RECOMP_PGRAPH_IRQ", "")[:1] == "1":
            env["RECOMP_PGRAPH_TRAP"] = "0"
        else:
            env.pop("RECOMP_PGRAPH_IRQ", None)
            env["RECOMP_PGRAPH_TRAP"] = "1"
        env.setdefault("RECOMP_KEYBOARD", "1")
    if experimental_audio:
        env["RECOMP_AUDIO"] = "1"
    if no_audio:
        env["RECOMP_AUDIO"] = "0"
    if save_root is not None:
        env["BRUTEFORCE_SAVE_ROOT"] = str(save_root)
        # The host derives RECOMP_SAVE_DIR from the wide path as UTF-8.
        env.pop("RECOMP_SAVE_DIR", None)
    else:
        print(f"Data folder: {configure_data_dir(env)}", flush=True)
    if graphics or experimental_tutorial:
        env.update({
            "RECOMP_PB_EXEC": "1",
            "RECOMP_FB_WINDOW": "1",
            "RECOMP_D3D_PRESENT": "1",
        })
        env.setdefault("RECOMP_GPU", "d3d11")
    boot_id = time.strftime("%Y%m%d-%H%M%S") + "-" + uuid.uuid4().hex[:8]
    boot_dir = run_dir / "boots" / boot_id
    boot_dir.mkdir(parents=True, exist_ok=False)
    print(f"Starting {executable} using {GAME_DIR}", flush=True)
    print(f"Runtime working directory: {boot_dir}", flush=True)
    if save_root is not None:
        print(f"Isolated partition and user-data directory: {save_root}", flush=True)
    return [str(executable), str(GAME_DIR)], boot_dir, env


def run_game(config="Release", graphics=False, experimental_tutorial=False,
             experimental_audio=False, isolated_saves=None, no_audio=False,
             compiler_profile="default"):
    command, boot_dir, env = prepare_game_run(
        config, graphics, experimental_tutorial, experimental_audio, isolated_saves,
        no_audio=no_audio, compiler_profile=compiler_profile,
    )
    return subprocess.run(command, cwd=boot_dir, env=env, check=False).returncode


# Windowless setup for launchers such as RecompLauncher. It prints
# "progress <0..1> <text>" lines, never prompts, and ends a failure with one
# line the player can act on.
HEARTBEAT_SECONDS = 300
VISUAL_STUDIO_VERSIONS = "[17.5,19.0)"
BUILD_TOOLS_HINT = "Install them, then set the game up again. The README's Quick start lists them."


def report_progress(fraction, text):
    print(f"progress {fraction:.2f} {text}", flush=True)


@contextmanager
def heartbeat(fraction, text, interval=HEARTBEAT_SECONDS):
    """Repeat a progress line during long silent stages."""
    stop = threading.Event()
    started = time.monotonic()

    def beat():
        while not stop.wait(interval):
            minutes = int((time.monotonic() - started) // 60)
            report_progress(fraction, f"{text} ({minutes} min so far)")

    report_progress(fraction, text)
    thread = threading.Thread(target=beat, daemon=True)
    thread.start()
    try:
        yield
    finally:
        stop.set()
        thread.join()


def visual_studio_installations():
    """Visual Studio installations with the C++ tools, newest first, as dicts."""
    program_files = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    vswhere = Path(program_files) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if not vswhere.is_file():
        return []
    result = subprocess.run(
        [str(vswhere), "-products", "*", "-version", VISUAL_STUDIO_VERSIONS,
         "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
         "-sort", "-format", "json", "-utf8"],
        capture_output=True, text=True, encoding="utf-8", stdin=subprocess.DEVNULL, check=False,
    )
    if result.returncode != 0:
        return []
    try:
        installations = json.loads(result.stdout or "[]")
    except json.JSONDecodeError:
        return []
    return [item for item in installations if isinstance(item, dict)]


def visual_studio_installed():
    return bool(visual_studio_installations())


# CMake's Visual Studio generator for each supported major version.
VISUAL_STUDIO_GENERATORS = {
    17: "Visual Studio 17 2022",
    18: "Visual Studio 18 2026",
}


def visual_studio_generator(build_dir=None):
    """Reuse an existing build tree's generator, else the newest installed one."""
    if build_dir is not None:
        cache = Path(build_dir) / "CMakeCache.txt"
        if cache.is_file():
            for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
                if line.startswith("CMAKE_GENERATOR:INTERNAL="):
                    return line.split("=", 1)[1]
    for installation in visual_studio_installations():
        version = str(installation.get("installationVersion", ""))
        major = version.split(".", 1)[0]
        if major.isdigit() and int(major) in VISUAL_STUDIO_GENERATORS:
            return VISUAL_STUDIO_GENERATORS[int(major)]
    return VISUAL_STUDIO_GENERATORS[17]


def ensure_cmake_on_path():
    """Add the CMake bundled with Visual Studio to PATH when none is installed."""
    if shutil.which("cmake") is not None:
        return
    for installation in visual_studio_installations():
        path = installation.get("installationPath")
        if not path:
            continue
        bundled = (Path(path) / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" /
                   "CMake" / "CMake" / "bin")
        if (bundled / "cmake.exe").is_file():
            os.environ["PATH"] = str(bundled) + os.pathsep + os.environ.get("PATH", "")
            return


def check_build_tools():
    missing = []
    if shutil.which("git") is None:
        missing.append("Git")
    if shutil.which("cmake") is None:
        missing.append("CMake 3.20 or later")
    if not visual_studio_installed():
        missing.append("Visual Studio 2022 (17.5 or later) or 2026 Build Tools with the C++ workload")
    try:
        check_python_dependencies()
    except BuildError:
        missing.append(
            f"the Python packages (python -m pip install -r \"{ROOT / 'tools' / 'requirements.txt'}\")"
        )
    if missing:
        raise BuildError(f"Missing: {'; '.join(missing)}. {BUILD_TOOLS_HINT}")


def retire_stale_dependency(path, verify):
    """Move a pinned download that no longer matches this release aside."""
    path = Path(path)
    if not path.exists():
        return
    try:
        verify(path)
        return
    except (ToolkitError, DependencyError, OSError, subprocess.CalledProcessError):
        pass
    stale = path.parent / "stale" / f"{path.name}-{time.strftime('%Y%m%d-%H%M%S')}"
    stale.parent.mkdir(parents=True, exist_ok=True)
    path.rename(stale)
    print(f"Moved the previous {path.name} to {stale}", flush=True)


def prepare(disc=None, config="Release", parallel=4):
    """Set the game up from a disc image, or from the files kept by a previous run."""
    report_progress(0, "Checking the build tools")
    check_build_tools()
    if os.environ.get("RECOMPLAUNCHER") == "1":
        # A launcher-managed install owns its downloads; an update can change the pins.
        retire_stale_dependency(TOOLKIT_DIR, verify_toolkit)
        retire_stale_dependency(VULKAN_HEADERS_DIR, verify_vulkan_headers)
        retire_stale_dependency(DXC_DIR, verify_dxc)
    with heartbeat(0.05, "Downloading the pinned framework and build tools"):
        setup_toolkit()
        setup_dependencies()
    if disc:
        with heartbeat(0.15, "Checking and extracting your disc"):
            extract_disc(disc)
    else:
        report_progress(0.15, "Checking the game files kept from your disc")
        try:
            select_fingerprint()
        except BuildError as exc:
            raise BuildError(f"{exc}. Pick your disc image again.") from exc
    try:
        latest_generation()
        report_progress(0.6, "The recompiled game code is up to date")
    except (BuildError, OSError, ValueError, KeyError):
        with heartbeat(0.3, "Recompiling the game code; this can take a long time"):
            generate()
    with heartbeat(0.6, "Building the game; this can take a long time"):
        build(config, parallel)
    report_progress(1, "Ready to play")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("setup", help="install the pinned framework and fixes")
    extract = commands.add_parser("extract", help="extract or verify a disc image")
    extract.add_argument("--disc", required=True, help="path to the local XISO")
    commands.add_parser("generate", help="analyze and recompile the extracted executable")
    for name in ("build", "all"):
        command = commands.add_parser(name, help="build the native executable")
        command.add_argument("--config", choices=("Release", "Debug", "RelWithDebInfo"), default="Release")
        command.add_argument("--parallel", type=int, default=4)
        command.add_argument("--extra-target", action="append", default=[],
                             help="also build a named CMake target in the same build; repeatable")
        command.add_argument(
            "--compiler-profile", choices=("default", "ltcg", "avx2"), default="default",
            help="build an isolated default, LTCG-only, or AVX2-only executable",
        )
        if name == "all":
            command.add_argument("--disc", required=True, help="path to the local XISO")
    prepare_command = commands.add_parser(
        "prepare",
        help="set up without prompts for a launcher: extract, regenerate only when stale, build",
    )
    prepare_command.add_argument(
        "--disc", help="path to the local XISO; omit to reuse the files already extracted",
    )
    prepare_command.add_argument("--config", choices=("Release", "Debug", "RelWithDebInfo"), default="Release")
    prepare_command.add_argument("--parallel", type=int, default=4)
    run = commands.add_parser("run", help="run a previously built executable")
    run.add_argument("--config", choices=("Release", "Debug", "RelWithDebInfo"), default="Release")
    run.add_argument(
        "--compiler-profile", choices=("default", "ltcg", "avx2"), default="default",
        help="run a previously built isolated compiler profile",
    )
    run.add_argument(
        "--graphics", action="store_true",
        help="enable graphics with the default Direct3D 11 renderer and presentation",
    )
    run.add_argument(
        "--experimental-tutorial", action="store_true",
        help="enable graphics, USB, and keyboard for the current tutorial path",
    )
    run.add_argument(
        "--experimental-audio", action="store_true",
        help=argparse.SUPPRESS,
    )
    run.add_argument(
        "--no-audio", action="store_true",
        help="disable the default-on APU and host audio path",
    )
    run.add_argument(
        "--isolated-saves", metavar="DIR", type=Path,
        help="use one existing empty directory for both partition and user data",
    )
    args = parser.parse_args(argv)
    ensure_cmake_on_path()
    try:
        if args.command == "setup":
            setup_toolkit()
            setup_dependencies()
        elif args.command == "extract":
            extract_disc(args.disc)
        elif args.command == "generate":
            generate()
        elif args.command == "build":
            build(args.config, args.parallel, args.extra_target, args.compiler_profile)
        elif args.command == "prepare":
            prepare(args.disc, args.config, args.parallel)
        elif args.command == "run":
            return run_game(
                args.config, args.graphics, args.experimental_tutorial, args.experimental_audio,
                args.isolated_saves, args.no_audio, args.compiler_profile,
            )
        else:
            setup_toolkit()
            setup_dependencies()
            extract_disc(args.disc)
            generate()
            build(args.config, args.parallel, args.extra_target, args.compiler_profile)
    except (
        BuildError, DependencyError, ToolkitError, OSError,
        subprocess.CalledProcessError, json.JSONDecodeError,
    ) as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
