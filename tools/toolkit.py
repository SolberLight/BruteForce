#!/usr/bin/env python3
"""Install and verify the pinned xboxrecomp revision and selected fixes."""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
TOOLKIT_DIR = ROOT / ".deps" / "xboxrecomp"
TOOLKIT_URL = "https://github.com/sp00nznet/xboxrecomp.git"
TOOLKIT_BASE = "e71693bb389e604cefd2f39dc35cc18b1a8ff5c2"
TOOLKIT_TREE = "72fca06403b68db74f1fe2976728fa10b49b71c6"
LOCAL_PATCHES = (
    ROOT / "patches" / "xboxrecomp" / "0002-model-wbinvd.patch",
    ROOT / "patches" / "xboxrecomp" / "0003-synchronize-semaphore-target.patch",
    ROOT / "patches" / "xboxrecomp" / "0004-gate-read-tracing.patch",
    ROOT / "patches" / "xboxrecomp" / "0006-harden-usb-lifecycle.patch",
    ROOT / "patches" / "xboxrecomp" / "0007-account-guest-memory.patch",
    ROOT / "patches" / "xboxrecomp" / "0008-experimental-pgraph-and-staged-walker.patch",
    ROOT / "patches" / "xboxrecomp" / "0009-experimental-window-clipping.patch",
    ROOT / "patches" / "xboxrecomp" / "0010-experimental-face-culling.patch",
    ROOT / "patches" / "xboxrecomp" / "0011-experimental-program-near-plane.patch",
    ROOT / "patches" / "xboxrecomp" / "0012-vectorize-color-unpack.patch",
    ROOT / "patches" / "xboxrecomp" / "0013-optimize-texture-sampling.patch",
    ROOT / "patches" / "xboxrecomp" / "0014-frame-statistics.patch",
    ROOT / "patches" / "xboxrecomp" / "0015-gpu-census-and-ceiling-probe.patch",
    ROOT / "patches" / "xboxrecomp" / "0016-extended-render-backend.patch",
    ROOT / "patches" / "xboxrecomp" / "0017-gpu-vertex-programs.patch",
    ROOT / "patches" / "xboxrecomp" / "0018-async-visibility-reports.patch",
    ROOT / "patches" / "xboxrecomp" / "0019-cache-hot-getenv.patch",
    ROOT / "patches" / "xboxrecomp" / "0020-texture-metadata.patch",
    ROOT / "patches" / "xboxrecomp" / "0021-gpu-window-clip.patch",
    ROOT / "patches" / "xboxrecomp" / "0022-gpu-depth-clear-offload.patch",
    ROOT / "patches" / "xboxrecomp" / "0023-flip-only-frame-captures.patch",
    ROOT / "patches" / "xboxrecomp" / "0024-gpu-shared-presentation.patch",
    ROOT / "patches" / "xboxrecomp" / "0025-gpu-audit.patch",
    ROOT / "patches" / "xboxrecomp" / "0026-flip-id-frame-captures.patch",
    ROOT / "patches" / "xboxrecomp" / "0027-presenter-source-captures.patch",
    ROOT / "patches" / "xboxrecomp" / "0028-scaled-gpu-presentation.patch",
    ROOT / "patches" / "xboxrecomp" / "0029-hud-safe-near-plane.patch",
    ROOT / "patches" / "xboxrecomp" / "0030-accurate-apu-dsp-hooks.patch",
    ROOT / "patches" / "xboxrecomp" / "0031-external-apu-dsp-lifecycle.patch",
    ROOT / "patches" / "xboxrecomp" / "0032-run-hooks-before-firmware-exit.patch",
    ROOT / "patches" / "xboxrecomp" / "0034-raise-apu-queue-low-water.patch",
    ROOT / "patches" / "xboxrecomp" / "0036-event-driven-pfb-flush-wait.patch",
    ROOT / "patches" / "xboxrecomp" / "0038-presenter-device-loss.patch",
    ROOT / "patches" / "xboxrecomp" / "0039-foreground-display-awake.patch",
    ROOT / "patches" / "xboxrecomp" / "0040-checked-p8-palette.patch",
    ROOT / "patches" / "xboxrecomp" / "0041-texture-snapshots-and-bounds.patch",
    ROOT / "patches" / "xboxrecomp" / "0042-bounded-nv2a-diagnostics.patch",
    ROOT / "patches" / "xboxrecomp" / "0043-checked-snapshot-lifetimes.patch",
    ROOT / "patches" / "xboxrecomp" / "0044-geometry-depth-audit.patch",
    ROOT / "patches" / "xboxrecomp" / "0045-bounded-nv2a-segments-and-waits.patch",
    ROOT / "patches" / "xboxrecomp" / "0047-zero-delay-sleep.patch",
    ROOT / "patches" / "xboxrecomp" / "0048-present-provider.patch",
    ROOT / "patches" / "xboxrecomp" / "0049-apu-detach-before-shutdown.patch",
    ROOT / "patches" / "xboxrecomp" / "0050-eeprom-language.patch",
    ROOT / "patches" / "xboxrecomp" / "0051-symlink-query-target.patch",
    ROOT / "patches" / "xboxrecomp" / "0052-adapt-v019-fixtures.patch",
    ROOT / "patches" / "xboxrecomp" / "0053-cpu-clear-rect.patch",
    ROOT / "patches" / "xboxrecomp" / "0054-eeprom-defaults-comment.patch",
    ROOT / "patches" / "xboxrecomp" / "0055-pad-remap.patch",
    ROOT / "patches" / "xboxrecomp" / "0056-mkb-client-clip.patch",
    ROOT / "patches" / "xboxrecomp" / "0057-mkb-hide-cursor.patch",
    ROOT / "patches" / "xboxrecomp" / "0058-mkb-direct-look.patch",
    ROOT / "patches" / "xboxrecomp" / "0059-present-fsr1.patch",
    ROOT / "patches" / "xboxrecomp" / "0060-dpi-aware-window.patch",
    ROOT / "patches" / "xboxrecomp" / "0061-wait-any-skip-null.patch",
)

# v0.19.0 includes #371 and #365, which retired local patches 0037 and 0046.
PATCH_COMMITS = (
    # #405: keyboard rebinding (RECOMP_KEY_*), port layouts, walk key.
    "1b44320ed6456d0e8229522f8663c38a14a89663",
    # #406: MKB held buttons, RECOMP_MKB_KEYS=0, look_hold and aim smoothing.
    "35bf8ba77ab7112f2dfea51ddf48c6100b08c598",
    "6e1d8898ce2c79f2e4d9b8ec884b35cf3cccf5ce",
    "a0ae84c1c2802587ac1eeaceda4defe18891d7f6",
)


class ToolkitError(Exception):
    pass


def git(repo, *args, capture=False):
    command = ["git"]
    if repo is not None:
        command += ["-C", str(repo)]
    command.extend(args)
    result = subprocess.run(
        command, check=True, text=True, capture_output=capture, stdin=subprocess.DEVNULL
    )
    return result.stdout.strip() if capture else None


CODEGEN_SUBTREES = ("tools", "templates")


def codegen_tree(path=TOOLKIT_DIR, tree=TOOLKIT_TREE):
    """Identify the toolkit parts that generated code depends on.

    The recompiler lives in tools/ and copies templates/runtime/recomp_types.h
    into each generation. Runtime-only patches change neither, so they need a
    rebuild but not a regeneration.
    """
    return ",".join(
        f"{sub}={git(path, 'rev-parse', f'{tree}:{sub}', capture=True)}"
        for sub in CODEGEN_SUBTREES
    )


def verify_toolkit(path=TOOLKIT_DIR):
    path = Path(path)
    if not (path / ".git").is_dir():
        raise ToolkitError(f"Not an xboxrecomp Git checkout: {path}")

    head = git(path, "rev-parse", "HEAD", capture=True)
    tree = git(path, "write-tree", capture=True)
    if head != TOOLKIT_BASE or tree != TOOLKIT_TREE:
        raise ToolkitError(
            f"Unexpected xboxrecomp revision or patch set in {path} "
            f"(HEAD {head}, index tree {tree}). Preserve or move the checkout "
            "before running setup again."
        )

    result = subprocess.run(
        ["git", "-C", str(path), "diff", "--quiet"],
        stdin=subprocess.DEVNULL,
        check=False,
    )
    if result.returncode != 0:
        raise ToolkitError(
            f"xboxrecomp working files differ from the verified index in {path} "
            f"(git diff exit {result.returncode})."
        )

    status = git(path, "status", "--porcelain", "--untracked-files=all", capture=True)
    if any(line.startswith("?? ") for line in status.splitlines()):
        raise ToolkitError(f"Untracked files in the xboxrecomp checkout: {path}")
    return path


def setup_toolkit(path=TOOLKIT_DIR):
    path = Path(path)
    if path.exists():
        verify_toolkit(path)
        print(f"Using verified xboxrecomp checkout: {path}", flush=True)
        return path

    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="xboxrecomp-setup-", dir=path.parent) as temp:
        checkout = Path(temp) / "checkout"
        git(None, "clone", "-c", "core.autocrlf=false", "--no-checkout", TOOLKIT_URL, str(checkout))
        git(checkout, "checkout", "--detach", TOOLKIT_BASE)
        if PATCH_COMMITS:
            git(checkout, "fetch", "--no-tags", "origin", *PATCH_COMMITS)
        for commit in PATCH_COMMITS:
            print(f"Applying upstream commit {commit[:12]}", flush=True)
            git(checkout, "cherry-pick", "--no-commit", commit)
        for patch in LOCAL_PATCHES:
            print(f"Applying local patch {patch.name}", flush=True)
            git(checkout, "apply", "--index", str(patch))
        verify_toolkit(checkout)
        # Windows file watchers can hold a checkout open and prevent a directory
        # rename. copytree refuses an existing destination rather than replacing it.
        shutil.copytree(checkout, path)
        verify_toolkit(path)

    print(f"Installed verified xboxrecomp checkout: {path}", flush=True)
    return path


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verify", action="store_true", help="verify an existing checkout only")
    parser.add_argument("--checkout", type=Path, help="checkout to verify (requires --verify)")
    args = parser.parse_args(argv)
    if args.checkout and not args.verify:
        parser.error("--checkout requires --verify")
    try:
        if args.verify:
            path = args.checkout or TOOLKIT_DIR
            verify_toolkit(path)
            print(f"Verified xboxrecomp checkout: {path}")
        else:
            setup_toolkit()
    except (ToolkitError, OSError, subprocess.CalledProcessError) as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
