import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import bench  # noqa: E402


HEADER = "flip,t_us,draws,program_vertices,hash,distinct,constants\n"


def row(flip, t, distinct=1, constants="c", vertices=200000, hashed=True):
    return (f"{flip},{int(t * 1e6)},10,{vertices},"
            f"{('%016x' % (flip + 1)) if hashed else '0' * 16},{distinct},{constants}\n")


def test_parse_env_names_and_values():
    assert bench.parse_env("gpu:RECOMP_GPU=null,X=1") == ("gpu", {"RECOMP_GPU": "null", "X": "1"})
    assert bench.parse_env("A=1") == ("A=1", {"A": "1"})
    assert bench.parse_env("cpu:") == ("cpu", {})
    with pytest.raises(bench.BenchError):
        bench.parse_env("broken")


def test_frame_log_reads_partial_lines(tmp_path):
    path = tmp_path / "frames.csv"
    path.write_text(HEADER + row(1, 1.0) + row(2, 1.5)[:5], encoding="ascii")
    log = bench.FrameLog(path)
    assert [r["flip"] for r in log.poll()] == [1]
    with path.open("a", encoding="ascii") as stream:
        stream.write(row(2, 1.5)[5:] + row(3, 2.0))
    assert [r["flip"] for r in log.poll()] == [2, 3]
    assert log.rows[1]["t"] == 1.5


def test_flip_capture_waits_for_new_images_not_buffered_frame_rows(tmp_path):
    gate = bench.FlipCapture(tmp_path / "capture.flag", tmp_path / "hold")
    (tmp_path / "hold").write_bytes(b"report-time image")
    gate.open()
    assert not gate.poll()
    assert gate.flag.exists()
    (tmp_path / "hold00000.bmp").write_bytes(b"first flip")
    assert not gate.poll()
    (tmp_path / "hold00001.bmp").write_bytes(b"second flip")
    assert gate.poll()
    assert not gate.flag.exists()
    assert [path.name for path in gate.files()] == ["hold00000.bmp", "hold00001.bmp"]


def test_flip_capture_rearms_without_reusing_previous_images(tmp_path):
    gate = bench.FlipCapture(tmp_path / "capture.flag", tmp_path / "hold")
    gate.open()
    (tmp_path / "hold00000.bmp").write_bytes(b"first")
    (tmp_path / "hold00001.bmp").write_bytes(b"second")
    assert gate.poll()
    gate.open()
    assert not gate.poll()
    (tmp_path / "hold00002.bmp").write_bytes(b"third")
    assert not gate.poll()
    (tmp_path / "hold00003.bmp").write_bytes(b"fourth")
    assert gate.poll()


@pytest.mark.parametrize(("census", "report_ms"), [(False, "600000"), (True, "5000")])
@pytest.mark.parametrize("tagged", [False, True])
def test_capture_keeps_periodic_reports_when_census_needs_them(tmp_path, census, report_ms, tagged):
    env = {"RECOMP_PB_REPORT_MS": "5000"}
    gate = bench.configure_flip_capture(env, tmp_path, census, tagged=tagged)
    assert env["RECOMP_PB_REPORT_MS"] == report_ms
    assert env["RECOMP_FB_DUMP"] == str(tmp_path / "capture" / "hold")
    assert env["RECOMP_FB_DUMP_FLIPS"] == str(gate.flag)
    assert env["RECOMP_FB_DUMP_FLIPS_ONLY"] == "1"
    assert env.get("RECOMP_FB_DUMP_FLIP_ID") == ("1" if tagged else None)


def test_capture_rejects_an_overridden_flip_id_mode(tmp_path):
    with pytest.raises(bench.BenchError, match="flip capture owns"):
        bench.run_once(
            tmp_path / "run", "gpu", "movement", {"RECOMP_FB_DUMP_FLIP_ID": "0"},
            1, 120, False, False, "Release", capture_world=True,
        )
    assert not (tmp_path / "run").exists()


def test_profile_callers_rejects_disabled_profile(tmp_path, capsys):
    assert bench.main([
        "--no-profile", "--profile-callers", "--out", str(tmp_path / "out")
    ]) == 1
    assert "--profile-callers cannot be combined with --no-profile" in capsys.readouterr().err
    assert not (tmp_path / "out").exists()


def test_profile_callers_rejects_variant_override(tmp_path):
    with pytest.raises(bench.BenchError, match="owns BRUTEFORCE_PROFILE_CALLERS"):
        bench.run_once(
            tmp_path / "run", "gpu", "movement", {"BRUTEFORCE_PROFILE_CALLERS": "0"},
            1, 120, True, False, "Release", profile_callers=True,
        )
    assert not (tmp_path / "run").exists()


@pytest.mark.parametrize("ready_state", [
    "opening movies visible",
    "Bink logo playback",
    "intro cinematic",
])
def test_movie_readiness_rejects_audio_off_before_creating_run(tmp_path, ready_state):
    with pytest.raises(bench.BenchError, match="movie readiness requires RECOMP_AUDIO=1"):
        bench.run_once(
            tmp_path / "run", "gpu", "stationary", {"RECOMP_AUDIO": "0"},
            1, 120, False, False, "Release", readiness="manual",
            ready_state=ready_state,
        )
    assert not (tmp_path / "run").exists()


def test_movement_capture_requires_movement_scene(tmp_path, capsys):
    assert bench.main(["--capture-movement", "--out", str(tmp_path / "out")]) == 1
    assert "--capture-movement requires --scene movement" in capsys.readouterr().err


@pytest.mark.parametrize("value", ["-1", "nan", "40"])
def test_trace_after_must_be_within_movement_window(tmp_path, capsys, value):
    assert bench.main(["--trace-after", value, "--out", str(tmp_path / "out")]) == 1
    assert "--trace-after must be within the movement window" in capsys.readouterr().err


def test_trace_frame_requires_movement_scene(tmp_path, capsys):
    assert bench.main(["--trace-frame", "--out", str(tmp_path / "out")]) == 1
    assert "--trace-frame requires --scene movement" in capsys.readouterr().err


def test_missing_profile_is_not_reported_as_success(tmp_path):
    class Exited:
        def poll(self):
            return 1

    stderr = tmp_path / "stderr.txt"
    stderr.write_text("", encoding="utf-8")
    assert not bench.wait_for_outputs(tmp_path, stderr, True, False, Exited())


def rows_from(lines, tmp_path):
    path = tmp_path / "f.csv"
    path.write_text(HEADER + "".join(lines), encoding="ascii")
    log = bench.FrameLog(path)
    log.poll()
    return log.rows


def test_distinct_uses_pixels_and_falls_back_to_constants(tmp_path):
    rows = rows_from([row(1, 0.0), row(2, 0.1, 0), row(3, 0.2, 1), row(4, 0.3, 0)], tmp_path)
    result = bench.distinct_metrics(rows, 0, 4)
    assert result["source"] == "pixels" and result["distinct_frames"] == 1
    rows = rows_from([row(1, 0.0, -1, "a", hashed=False), row(2, 0.1, -1, "a", hashed=False),
                      row(3, 0.2, -1, "b", hashed=False), row(4, 0.3, -1, "b", hashed=False)],
                     tmp_path)
    result = bench.distinct_metrics(rows, 0, 4)
    assert result["source"] == "constants" and result["distinct_frames"] == 1


def test_constant_cycles_count_as_unchanged(tmp_path):
    signatures = ["a", "a", "a", "a", "p"] * 4 + ["n1", "n2"]
    rows = rows_from([row(i + 1, i * 0.1, -1, c, hashed=False) for i, c in enumerate(signatures)],
                     tmp_path)
    flags = [bench.changed(rows, i)[0] for i in range(len(rows))]
    assert flags[5:20] == [False] * 15, "a periodic extra pass repeats a known signature"
    assert flags[20:] == [True, True]


def test_frame_metrics_rate_and_percentiles(tmp_path):
    rows = rows_from([row(i, i * 0.5) for i in range(1, 11)] + [row(11, 6.0)], tmp_path)
    metrics = bench.frame_metrics(rows)
    assert metrics["frames"] == 10
    assert metrics["frame_ms_p50"] == 500.0
    assert metrics["frame_ms_p99"] == 1000.0
    assert metrics["frame_ms_max"] == 1000.0
    assert metrics["low_1pct_fps"] == 1.0


def test_legacy_world_detection_waits_for_the_validated_menu_route():
    rows = [
        {"t": 0.0, "draws": 0},
        {"t": bench.LEGACY_WORLD_NOT_BEFORE_SECONDS - 0.01, "draws": bench.WORLD_DRAWS},
        {"t": bench.LEGACY_WORLD_NOT_BEFORE_SECONDS, "draws": bench.WORLD_DRAWS - 1},
        {"t": bench.LEGACY_WORLD_NOT_BEFORE_SECONDS, "draws": bench.WORLD_DRAWS},
    ]
    assert not bench.legacy_world_candidate(rows, 1)
    assert not bench.legacy_world_candidate(rows, 2)
    assert bench.legacy_world_candidate(rows, 3)
    assert bench.MENU_SCRIPT == (
        "20000:a:200,23000:a:200,28000:a:200,32000:a:200,"
        "36000:down:200,37000:a:200,42000:a:200,47000:a:200,"
        "52000:a:200,57000:a:200,62000:a:200"
    )
    assert (18.75, "y:300") in bench.MOVEMENT_INPUT
    assert bench.MOVEMENT_START > 18.75
    assert bench.MOVEMENT_INPUT[-1] == (45.0, "rright:3000")
    assert all(not command.startswith("lup")
               for when, command in bench.MOVEMENT_INPUT if when >= 19.0)


def test_known_black_metrics_counts_only_frames_with_pixel_hashes():
    rows = [
        {"hash": "f22163d4abcd6aa4", "distinct": 1},
        {"hash": "c1b9dd37072f3e56", "distinct": 0},
        {"hash": "1234567890abcdef", "distinct": 1},
        {"hash": "f22163d4abcd6aa4", "distinct": -1},
    ]
    assert bench.known_black_metrics(rows) == {
        "scope": "640x480 four-byte solid black, alpha 0 or 255",
        "pixel_frames": 3,
        "matched_frames": 2,
        "percent": 66.667,
    }
    assert bench.known_black_metrics(rows[3:]) is None
    assert bench.known_black_metrics([]) is None
    assert bench.known_black_metrics(rows[2:3])["matched_frames"] == 0


def test_agreement_requires_pixels(tmp_path):
    rows = rows_from([row(1, 0, 1, "a"), row(2, 1, 0, "a"), row(3, 2, 1, "b"), row(4, 3, 1, "b")],
                     tmp_path)
    assert bench.pixel_constant_agreement(rows, 0, 4) == {"agree": 2, "total": 3}
    rows = rows_from([row(1, 0, -1), row(2, 1, -1)], tmp_path)
    assert bench.pixel_constant_agreement(rows, 0, 2) is None


def test_parse_profile_threads_and_game_wait(tmp_path):
    path = tmp_path / "profile.txt"
    path.write_text(
        "Profile (gate closed): 300 samples over 100 ticks\n\n"
        "THREAD,0,11,100,90,10,bruteforce!mainCRTStartup\n"
        "THREAD,3,12,100,80,20,bruteforce!nv2a_ack_thread\n"
        "THREAD,9,13,100,30,70,bruteforce!raster_worker\n\n"
        "== Threads (samples)\n"
        "T0   tid 11  100 samples  busy  90.0%  start bruteforce!mainCRTStartup\n"
        "      module  90.0%  bruteforce\n"
        "       40.0%  bruteforce!sub_00372180\n"
        "       30.0%  bruteforce!sub_00372180_gen\n"
        "       10.0%  ntdll!NtWaitForSingleObject\n"
        "        5.0%  bruteforce!sub_00371CE0\n"
        "T3   tid 12  100 samples  busy  80.0%  start bruteforce!nv2a_ack_thread\n"
        "       40.0%  bruteforce!nv2a_vsh_run\n"
        "T9   tid 13  100 samples  busy  30.0%  start bruteforce!raster_worker\n"
        "       70.0%  ntdll!NtWaitForSingleObject\n"
        "\n== All threads: top modules\n"
        "\n== Outside the exe, by first exe caller\n"
        "T0\n"
        "        5.0%  ntdll!NtWaitForSingleObject <- bruteforce!sub_00372180\n"
        "        3.0%  ntdll!NtWaitForSingleObject <- bruteforce!unrelated_wait\n"
        "        2.0%  ucrtbase!strchr <- bruteforce!sub_00372180\n"
        "\n== All threads: top functions\n", encoding="utf-8")
    profile = bench.parse_profile(path)
    assert profile["game_thread"]["kernel_wait_pct"] == 10.0
    assert profile["game_thread"]["guest_gpu_poll_pct"] == 75.0
    assert profile["game_thread"]["kernel_gpu_wait_pct"] == 5.0
    assert profile["game_thread"]["other_kernel_wait_pct"] == 5.0
    assert profile["game_thread"]["gpu_wait_pct"] == 80.0
    assert profile["game_thread"]["caller_attribution_available"] is True
    assert profile["nv2a_thread"]["busy_pct"] == 80.0
    assert profile["raster_workers"] == {"count": 1, "mean_busy_pct": 30.0}


def test_parse_profile_without_callers_reports_gpu_wait_lower_bound(tmp_path):
    path = tmp_path / "profile.txt"
    path.write_text(
        "Profile (gate closed): 100 samples over 100 ticks\n\n"
        "THREAD,0,11,100,90,10,bruteforce!mainCRTStartup\n\n"
        "== Threads (samples)\n"
        "T0   tid 11  100 samples  busy  90.0%  start bruteforce!mainCRTStartup\n"
        "       75.0%  bruteforce!sub_00372180\n"
        "       10.0%  ntdll!NtWaitForSingleObject\n"
        "\n== All threads: top modules\n", encoding="utf-8")
    game = bench.parse_profile(path)["game_thread"]
    assert game["kernel_wait_pct"] == 10.0
    assert game["guest_gpu_poll_pct"] == 75.0
    assert game["kernel_gpu_wait_pct"] is None
    assert game["other_kernel_wait_pct"] is None
    assert game["gpu_wait_pct"] == 75.0
    assert game["caller_attribution_available"] is False
    assert "--profile-callers" in game["gpu_wait_scope"]


def test_parse_runtime_diagnostics():
    diagnostics = bench.parse_runtime_diagnostics(
        '[GPU-D3D11] device adapter="Test Adapter" vendor=0x10DE device=0x2684 '
        'subsystem=0x12345678 revision=161 dedicated_vram=12884901888 '
        'luid=00000000:0000ABCD driver=32.0.15.6094 feature_level=0xB000\n'
        '[GPU-D3D11] 300 flips: 900 draws (0 extended), readback 1.25 ms/flip, '
        '4 visibility reads waiting 2.5 ms, 7 reports written asynchronously '
        '(9 polls found one pending), texture details, '
        '0 approximate texture-hash bytes\n'
        '[GPU-D3D11] 200 flips: 600 draws (0 extended), readback 1.50 ms/flip, '
        '3 visibility reads waiting 1.5 ms, legacy texture details, '
        '0 approximate texture-hash bytes\n'
        '[GPU-Vulkan] 300 flips, 900 draws, 300 clears, 300 readbacks, '
        'interval 300 flips in 1500.000 ms (200.000 flips/s)\n'
        '[GPU-Vulkan] 600 flips, 1800 draws, 600 clears, 600 readbacks, '
        'interval 300 flips in 1600.000 ms (187.500 flips/s)\n'
        '[PERF-VULKAN] interval_ms=1500.000 draws=300 draw_ms=900.250 '
        'setup_ms=10.000 vertex_bytes=8192 vertex_ms=20.500 '
        'texture_calls=600 texture_ms=30.000 snapshots=12 snapshot_bytes=4096 '
        'snapshot_ms=1.250 lookups=600 lookup_ms=2.500 exact_checks=500 '
        'exact_bytes=2048 exact_ms=3.750 uploads=4 upload_ms=5.000 '
        'descriptors=300 descriptor_ms=6.250 command_ms=7.500 '
        'readbacks=300 readback_bytes=368640000 readback_ms=400.000 '
        'waits=300 wait_ms=350.000 reports=120 report_ms=8.000 '
        'report_polls=20 report_poll_ms=1.000 report_deferred=15 '
        'report_completes=100 '
        'report_complete_ms=4.000 fence_polls=30 fence_poll_ms=2.000\n'
        '[GPU-PSCACHE] compiled in 12.500 ms\n'
        '[GPU-PSCACHE] compiled in 7.250 ms\n'
        '[GPU-PSCACHE] hit in 0.375 ms\n'
        '[GPU-Vulkan-PIPELINE] created 1 at flip 0 in 2.500 ms\n'
        '[GPU-Vulkan-PIPELINE] created 2 at flip 8123 in 11.250 ms\n'
        '[PFB-WAIT] event-driven flush wait enabled (200 us IRQ backstop)\n'
        '[PFB-WAIT] waits=100 acks=100 event_wakes=95 timer_wakes=20 '
        'spurious_wakes=0 rechecks=15 safe_points=115\n'
        '[PFB-WAIT] waits=220 acks=220 event_wakes=210 timer_wakes=42 '
        'spurious_wakes=0 rechecks=32 safe_points=252\n'
        '[PERF] guest_word: 40 calls, 39 accepted, 1 rejected, 0.800 ms total; '
        'VirtualQuery 39 calls, 0 failures, 39 regions, 0.500 ms\n'
        '[PERF] readable_guest_range: 20 calls, 20 accepted, 0 rejected, '
        '0.400 ms total; VirtualQuery 22 calls, 0 failures, 22 regions, 0.300 ms\n'
        '[PERF] texture cache: 100 lookups, 450 probes, 90 key hits, 10 misses, '
        '0.200 ms scanning; exact 80 checks, 70 hits, 4096 source bytes, '
        '1024 palette bytes, 0.700 ms; snapshots 10 copies, 8192 bytes, '
        '0.100 ms; rewrites 4, entry evictions 1, snapshot evictions 2, '
        'failed-upload discards 3, unsupported hits 5\n'
    )
    assert diagnostics["device"] == {
        "adapter": "Test Adapter",
        "vendor_id": 0x10DE,
        "device_id": 0x2684,
        "subsystem_id": 0x12345678,
        "revision": 161,
        "dedicated_vram_bytes": 12884901888,
        "luid": "00000000:0000ABCD",
        "driver": "32.0.15.6094",
        "feature_level": "B000",
    }
    assert diagnostics["d3d11_intervals"] == [
        {
            "flips": 300,
            "readback_ms_per_flip": 1.25,
            "visibility_reads": 4,
            "visibility_wait_ms": 2.5,
            "reports_written": 7,
            "report_pending_polls": 9,
            "approx_hash_bytes": 0,
        },
        {
            "flips": 200,
            "readback_ms_per_flip": 1.5,
            "visibility_reads": 3,
            "visibility_wait_ms": 1.5,
            "reports_written": None,
            "report_pending_polls": None,
            "approx_hash_bytes": 0,
        },
    ]
    assert diagnostics["vulkan_intervals"] == [{
        "interval_ms": 1500.0,
        "draws": 300,
        "draw_ms": 900.25,
        "setup_ms": 10.0,
        "vertex_bytes": 8192,
        "vertex_ms": 20.5,
        "texture_calls": 600,
        "texture_ms": 30.0,
        "snapshots": 12,
        "snapshot_bytes": 4096,
        "snapshot_ms": 1.25,
        "lookups": 600,
        "lookup_ms": 2.5,
        "exact_checks": 500,
        "exact_bytes": 2048,
        "exact_ms": 3.75,
        "uploads": 4,
        "upload_ms": 5.0,
        "descriptors": 300,
        "descriptor_ms": 6.25,
        "command_ms": 7.5,
        "readbacks": 300,
        "readback_bytes": 368640000,
        "readback_ms": 400.0,
        "waits": 300,
        "wait_ms": 350.0,
        "reports": 120,
        "report_ms": 8.0,
        "report_polls": 20,
        "report_poll_ms": 1.0,
        "report_deferred": 15,
        "report_completes": 100,
        "report_complete_ms": 4.0,
        "fence_polls": 30,
        "fence_poll_ms": 2.0,
        "end_flip": 600,
        "interval_flips": 300,
    }]
    assert diagnostics["validation_intervals"]["guest_word"][0]["rejected"] == 1
    assert diagnostics["validation_intervals"]["readable_guest_range"][0]["regions"] == 22
    assert diagnostics["texture_intervals"][0]["probes"] == 450
    assert diagnostics["texture_intervals"][0]["exact_ms"] == 0.7
    assert diagnostics["texture_intervals"][0]["snapshot_evictions"] == 2
    assert "index_runs" not in diagnostics
    assert diagnostics["shader_cache"] == {
        "compiled": {"count": 2, "total_ms": 19.75, "max_ms": 12.5},
        "hits": {"count": 1, "total_ms": 0.375, "max_ms": 0.375},
    }
    assert diagnostics["vulkan_pipelines"] == {
        "count": 2, "total_ms": 13.75, "max_ms": 11.25,
        "events": [
            {"index": 1, "flip": 0, "elapsed_ms": 2.5},
            {"index": 2, "flip": 8123, "elapsed_ms": 11.25},
        ],
    }
    assert diagnostics["pfb_flush_wait"] == {
        "enabled": True,
        "snapshots": [
            {
                "waits": 100,
                "acks": 100,
                "event_wakes": 95,
                "timer_wakes": 20,
                "spurious_wakes": 0,
                "rechecks": 15,
                "safe_points": 115,
            },
            {
                "waits": 220,
                "acks": 220,
                "event_wakes": 210,
                "timer_wakes": 42,
                "spurious_wakes": 0,
                "rechecks": 32,
                "safe_points": 252,
            },
        ],
        "latest": {
            "waits": 220,
            "acks": 220,
            "event_wakes": 210,
            "timer_wakes": 42,
            "spurious_wakes": 0,
            "rechecks": 32,
            "safe_points": 252,
        },
    }


def test_summary_groups_by_label():
    results = [
        {"label": "a", "stationary": {"fps": 3.0}, "movement_known_black": {"percent": 10.0}},
        {"label": "b", "stationary": {"fps": 5.0}},
        {"label": "a", "stationary": {"fps": 4.0}, "movement_known_black": {"percent": 30.0}},
    ]
    table = bench.summarize(results)
    assert list(table) == ["a", "b"]
    assert table["a"]["stationary_fps"] == {"mean": 3.5, "min": 3.0, "max": 4.0, "n": 2}
    assert table["a"]["movement_known_black_pct"] == {
        "mean": 20.0, "min": 10.0, "max": 30.0, "n": 2}
    assert table["b"]["movement_fps"] is None
    assert table["b"]["movement_known_black_pct"] is None


def test_summary_excludes_failed_runs():
    table = bench.summarize([
        {"label": "gpu", "stationary": {"fps": 30}},
        {"label": "gpu", "stationary": {"fps": 999}, "error": "process exited"},
    ])
    assert table["gpu"]["runs"] == 1 and table["gpu"]["failed"] == 1
    assert table["gpu"]["stationary_fps"]["mean"] == 30


def test_summary_counts_failed_attempts_including_retries():
    table = bench.summarize([
        {"label": "gpu", "attempts": 2, "stationary": {"fps": 30}},
        {"label": "gpu", "attempts": 3, "error": "process stalled"},
        {"label": "gpu", "stationary": {"fps": 28}},
    ])
    assert table["gpu"]["runs"] == 2 and table["gpu"]["failed"] == 1
    assert table["gpu"]["failed_attempts"] == 4
    assert table["gpu"]["stationary_fps"]["mean"] == 29


def test_retry_failure_is_persisted_and_reported(monkeypatch, tmp_path, capsys):
    import json

    calls = []

    def run_once(out_dir, label, *_args):
        out_dir.mkdir()
        calls.append(out_dir)
        if len(calls) == 1:
            return {"label": label, "state": "world", "error": "stalled"}
        return {
            "label": label,
            "state": "finishing",
            "stationary": {"fps": 30},
            "movement_known_black": {"matched_frames": 2, "percent": 50.0},
        }

    monkeypatch.setattr(bench, "run_once", run_once)
    out = tmp_path / "campaign"
    assert bench.main(["--runs", "1", "--retries", "1", "--variant", "gpu:",
                       "--out", str(out)]) == 0
    summary = json.loads((out / "summary.json").read_text(encoding="utf-8"))
    result = json.loads((calls[1] / "result.json").read_text(encoding="utf-8"))
    assert summary["table"]["gpu"]["failed_attempts"] == 1
    assert summary["table"]["gpu"]["movement_known_black_pct"]["mean"] == 50.0
    assert result["attempts"] == 2
    assert result["attempt_errors"] == [{"attempt": 1, "error": "stalled",
                                          "out_dir": str(calls[0])}]
    captured = capsys.readouterr()
    assert "1 failed attempts" in captured.out
    assert "50.0% of hashed movement frames match known black signatures" in captured.err


def test_compare_frames_counts_and_locates_differences(tmp_path):
    import compare_frames
    from PIL import Image

    a = Image.new("RGB", (64, 32), (10, 20, 30))
    b = a.copy()
    for x in range(40, 44):
        for y in range(8, 12):
            b.putpixel((x, y), (200, 20, 30))
    b.putpixel((0, 0), (12, 20, 30))                 # within tolerance
    a.save(tmp_path / "a.bmp")
    b.save(tmp_path / "b.bmp")
    result = compare_frames.compare(tmp_path / "a.bmp", tmp_path / "b.bmp", 8, 16,
                                    tmp_path / "diff.png")
    assert result["pixels_over_tolerance"] == 16
    assert result["histogram"]["1-2"] == 1 and result["histogram"]["33-255"] == 16
    assert result["largest_regions"][0] == {"x": 32, "y": 0, "pixels": 16}
    assert (tmp_path / "diff.png").is_file()
