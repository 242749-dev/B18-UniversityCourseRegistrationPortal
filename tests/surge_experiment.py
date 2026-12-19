"""Run the Phase 7D paired workloads serially through the Qt integration fixture."""

import argparse
import csv
import os
from pathlib import Path
import subprocess
import tempfile


TRIAL_FIELDS = (
    "elapsed_s", "active_s", "registration_rps", "allocation_s", "allocation_rps",
    "validation_s", "validation_rps", "peak_allocation_queue", "peak_validation_backlog",
    "allocated", "waitlisted",
)
PAUSE_FIELDS = (
    "target_percent", "resolved_before_pause", "confirmed_hold_ms", "gui_timer_ms",
    "allocator_recovery_ms", "validator_recovery_ms", "registration_recovery_ms",
)


def run(executable, size, mode, environment):
    process = subprocess.run(
        [executable, str(size), f"integration-{mode}"], env=environment,
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=110,
    )
    if process.returncode:
        raise RuntimeError(f"{size} {mode} failed ({process.returncode})\n{process.stdout}")

    rows = list(csv.reader(process.stdout.splitlines()))
    trials = [row[1:] for row in rows if row and row[0] == "TRIAL"]
    pauses = [row[1:] for row in rows if row and row[0] == "PAUSE"]
    expected_pauses = [10, 30, 55] if mode == "paused" else []
    if (len(trials) != 1 or len(trials[0]) != len(TRIAL_FIELDS)
            or any(len(row) != len(PAUSE_FIELDS) for row in pauses)
            or [int(row[0]) for row in pauses] != expected_pauses):
        raise RuntimeError(f"Incomplete measurements for {size} {mode}\n{process.stdout}")
    return trials[0], pauses


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path, help="path to b18_registration_surge_test")
    parser.add_argument("output", type=Path, help="directory for the two measurement CSV files")
    parser.add_argument("--trial", type=int, choices=(1, 2, 3), help="run just one of the three paired trials")
    args = parser.parse_args()
    executable = args.executable.resolve()
    args.output.mkdir(parents=True, exist_ok=True)
    trial_numbers = [args.trial] if args.trial else range(1, 4)
    with tempfile.TemporaryDirectory(prefix="b18-surge-qt-") as runtime, \
            (args.output / "trials.csv").open("w", newline="") as trial_file, \
            (args.output / "checkpoints.csv").open("w", newline="") as pause_file:
        environment = {**os.environ, "QT_QPA_PLATFORM": "offscreen", "XDG_RUNTIME_DIR": runtime}
        trial_writer = csv.writer(trial_file, lineterminator="\n")
        pause_writer = csv.writer(pause_file, lineterminator="\n")
        prefix = ("trial", "requests", "mode")
        trial_writer.writerow((*prefix, *TRIAL_FIELDS))
        pause_writer.writerow((*prefix, *PAUSE_FIELDS))
        for trial in trial_numbers:
            modes = ("baseline", "paused") if trial % 2 else ("paused", "baseline")
            for size in (100, 500, 1000):
                for mode in modes:
                    measurement, checkpoints = run(executable, size, mode, environment)
                    key = (trial, size, mode)
                    trial_writer.writerow((*key, *measurement))
                    pause_writer.writerows((*key, *row) for row in checkpoints)
                    trial_file.flush()
                    pause_file.flush()
                    print(f"Trial {trial}, {size} {mode}, {measurement[2]} registrations/s", flush=True)


if __name__ == "__main__":
    main()
