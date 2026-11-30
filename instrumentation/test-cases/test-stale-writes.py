"""Check memory-access instrumentation and pointer-metadata regressions."""

from pathlib import Path
import os
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
INSTRUMENTATION = ROOT / "instrumentation"
RUNTIME = ROOT / "analysis-runtime"


def run(*args, **kwargs):
    try:
        return subprocess.run(args, check=True, **kwargs)
    except subprocess.CalledProcessError as error:
        if error.stdout:
            print(error.stdout)
        if error.stderr:
            print(error.stderr)
        raise


def run_fixture(source):
    with tempfile.TemporaryDirectory(prefix="stale-writes-") as temporary:
        work = Path(temporary)
        run(
            "clang-19", "-O0", "-fno-builtin", "-Xclang", "-disable-O0-optnone",
            "-I", str(RUNTIME), "-emit-llvm", "-c",
            str(Path(__file__).with_name(source)),
            "-o", str(work / "test.bc"),
        )
        run(
            "opt-19", f"-load-pass-plugin={INSTRUMENTATION / 'build/libCallScan.so'}",
            "-passes=call-scan", "-verify-each", str(work / "test.bc"),
            "-o", str(work / "instrumented.bc"),
        )
        run(
            "clang-19", "-g", "-fsanitize=address,undefined",
            str(work / "instrumented.bc"),
            *(str(RUNTIME / name) for name in (
                "analysis-runtime.c", "pointer_analysis.c", "event_log.c"
            )),
            "-o", str(work / "test"),
        )
        # LeakSanitizer cannot run under the workspace's tracing environment.
        result = run(
            str(work / "test"), cwd=work, capture_output=True, text=True,
            env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0",
                 "UBSAN_OPTIONS": "halt_on_error=1"},
        )
        assert "runtime error:" not in result.stderr, result.stderr
        return [
            dict(field.split("=", 1) for field in line.strip("[]").split(","))
            for line in (work / "event_log.bin").read_text().splitlines()
        ]


def check_stale_writes(events):
    writes = [event for event in events if event["EventType"] == "msw"]
    assert [int(event["Access_Size"]) for event in writes] == [
        1, 2, 4, 4, 8, 4, 8, 4, 8, 4, 8, 4
    ], writes
    assert [int(event["Attempted_Generation"]) for event in writes] == [
        0, 1, 2, 2, 4, 5, 6, 5, 6, 7, 6, 8
    ], writes
    assert [event["Intended_Generation"] for event in writes] == [
        "UNKNOWN", "UNKNOWN", "3", "3", "UNKNOWN", "UNKNOWN",
        "UNKNOWN", "UNKNOWN", "UNKNOWN", "UNKNOWN", "UNKNOWN", "UNKNOWN"
    ], writes
    # Indexed stores log the actual accessed address, preserving base metadata.
    assert int(writes[2]["Stale_Pointer"], 16) == (
        int(writes[3]["Stale_Pointer"], 16) + 8
    ), writes
    assert any(event["EventType"] == "mw" for event in events), events
    reads = [event for event in events if event["EventType"] == "msr"]
    assert [event["Attempted_Generation"] for event in reads] == [
        "2", "6", "6", "6", "6"
    ], reads
    assert reads[0]["Intended_Generation"] == "3", reads
    assert reads[0]["Access_Size"] == "4", reads
    print("Passed stale-write widths, indexed/reused allocations, pointer "
          "propagation, and stale-read regression checks.")


def check_pointer_regressions(events):
    reads = [event for event in events if event["EventType"] == "msr"]
    assert len(reads) == 3, reads
    assert [event["Intended_Generation"] for event in reads] == [
        "UNKNOWN", "1", "2"
    ], reads
    assert all(event["Attempted_Generation"] == "0" for event in reads), reads
    base = int(events[0]["Base"], 16)
    assert all(int(event["Stale_Pointer"], 16) == base + 4 for event in reads), reads
    assert all(event["Access_Size"] == "4" for event in reads), reads
    writes = [event for event in events if event["EventType"] == "msw"]
    assert len(writes) == 1, writes
    assert writes[0]["Attempted_Generation"] == "0", writes
    assert writes[0]["Intended_Generation"] == "2", writes
    assert int(writes[0]["Stale_Pointer"], 16) == base + 4, writes
    print("Passed indexed reads, same-address allocation/destination reuse, "
          "and unknown-assignment invalidation checks.")


def check_framework_features(events):
    assert {event["EventType"] for event in events} == {
        "c", "r", "f", "fn", "fd", "mo", "pp", "mf", "fi", "pa",
        "msr", "mr", "msw", "mw"
    }, events
    for kind in ("msr", "msw"):
        for width in (1, 2, 4, 8, 16):
            matches = [event for event in events
                       if event["EventType"] == kind
                       and int(event["Access_Size"]) == width]
            assert any(event["Intended_Generation"] == "UNKNOWN"
                       for event in matches), (kind, width)
            assert any(event["Intended_Generation"].isdigit()
                       for event in matches), (kind, width)
    print("Passed all 14 event types and stale access widths from 1 to 16 bytes.")


def main():
    run("cmake", "--build", str(INSTRUMENTATION / "build"), "--parallel")
    check_stale_writes(run_fixture("stale-writes.c"))
    check_pointer_regressions(run_fixture("pointer-regressions.c"))
    check_framework_features(run_fixture("framework-features.c"))


if __name__ == "__main__":
    main()
