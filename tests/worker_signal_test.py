import os
from contextlib import ExitStack
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time

from ipc_fixture import FORMAT, Frames, open_fifo_writer


SIGNALS = {"portal": signal.SIGUSR1, "seat": signal.SIGUSR2, "clash": signal.SIGALRM}
STATE = {"portal": (b"B18T", 1, 3), "seat": (b"B18S", 1, 3), "clash": (b"B18C", 1, 2)}
CHANNELS = {
    "portal": ("seat_to_portal", "portal_to_clash"),
    "seat": ("clash_to_seat", "seat_to_portal"),
    "clash": ("portal_to_clash", "clash_to_seat"),
}


def expect(frames, condition, timeout=3):
    deadline = time.monotonic() + timeout
    while True:
        frame = frames.read(deadline - time.monotonic())
        if condition(frame):
            return frame


def signal_bits(status, field):
    return int(next(line.split()[1] for line in status.read_text().splitlines()
                    if line.startswith(field + ":")), 16)


def check_masks(pid, refresh):
    process = Path(f"/proc/{pid}")
    refresh_bit = 1 << (refresh - 1)
    assert signal_bits(process / "status", "SigCgt") & refresh_bit, "refresh has no registered handler"
    worker_threads = [thread for thread in (process / "task").iterdir() if thread.name != str(pid)]
    assert len(worker_threads) == 2, "expected two background threads"
    blocked = refresh_bit | (1 << (signal.SIGINT - 1))
    for thread in worker_threads:
        assert signal_bits(thread / "status", "SigBlk") & blocked == blocked, thread


def exercise_worker(role, executable):
    refresh = SIGNALS[role]
    stats_type = STATE[role]
    with ExitStack() as cleanup:
        directory = Path(cleanup.enter_context(tempfile.TemporaryDirectory(prefix="b18-refresh-")))
        source, target = (directory / name for name in CHANNELS[role])
        os.mkfifo(source)
        os.mkfifo(target)
        child = subprocess.Popen([executable, str(directory)], stdin=subprocess.PIPE,
                                 stdout=subprocess.PIPE, bufsize=0)
        cleanup.callback(child.stdout.close)
        cleanup.callback(child.stdin.close)

        def reap():
            if child.poll() is None:
                child.kill()
                child.wait(timeout=3)

        cleanup.callback(reap)
        gui = Frames(child.stdout.fileno())
        expect(gui, lambda frame: frame[:3] == stats_type)
        check_masks(child.pid, refresh)

        output_fd = os.open(target, os.O_RDONLY | os.O_NONBLOCK)
        cleanup.callback(os.close, output_fd)
        output = Frames(output_fd)
        request = FORMAT.pack(b"B18P", 1, 1, 0, 0, 1, 700001, 101)

        if role == "portal":
            assert child.stdin.write(request) == FORMAT.size
            expect(gui, lambda frame: frame[:3] == (b"B18T", 1, 5) and frame[5] == 1)
            assert output.read()[5:] == (1, 700001, 101)
        else:
            input_fd = open_fifo_writer(source)
            cleanup.callback(os.close, input_fd)
            if role == "seat":
                expect(gui, lambda frame: frame[:3] == (b"B18S", 1, 11))
                validation = FORMAT.pack(b"B18P", 1, 2, 1, 0, 1, 700001, 101)
                assert os.write(input_fd, validation) == FORMAT.size
                outcome = expect(gui, lambda frame: frame[:3] == (b"B18P", 1, 3))
                assert outcome == output.read() and outcome[4:] == (1, 1, 700001, 101)
            else:
                second = FORMAT.pack(b"B18P", 1, 1, 0, 0, 2, 700001, 103)
                assert os.write(input_fd, request + second) == 2 * FORMAT.size
                assert [output.read()[5] for _ in range(2)] == [1, 2]

        def check_refresh():
            if role == "clash":
                return expect(gui, lambda frame: frame[:3] == stats_type and frame[5:] == (1, 1, 1), 0.75)
            snapshot = expect(gui, lambda frame: frame[:3] == stats_type)
            assert snapshot[5:7] == (0, 1), snapshot
            if role == "seat":
                course = expect(gui, lambda frame: frame[:3] == (b"B18S", 1, 4) and frame[5] == 101)
                totals = expect(gui, lambda frame: frame[:3] == (b"B18S", 1, 11))
                assert course[6:] == (1, 0) and totals[5:7] == (1, 0), (course, totals)

        if role == "clash":
            # Consume the report after both validations and synchronize on the
            # next idle alarm. Explicit refreshes must beat the next 1 s tick.
            for _ in range(2):
                expect(gui, lambda frame: frame[:3] == stats_type and frame[5:] == (1, 1, 1))

        child.send_signal(refresh)
        check_refresh()

        child.send_signal(signal.SIGSTOP)
        _, status = os.waitpid(child.pid, os.WUNTRACED)
        assert os.WIFSTOPPED(status) and os.WSTOPSIG(status) == signal.SIGSTOP
        child.send_signal(refresh)
        pending = signal_bits(Path(f"/proc/{child.pid}/status"), "ShdPnd")
        assert pending & (1 << (refresh - 1)), "refresh did not remain pending during pause"
        child.send_signal(signal.SIGCONT)
        check_refresh()

        child.send_signal(signal.SIGINT)
        assert child.wait(timeout=3) == 0, f"{role} did not exit cleanly after SIGINT"
        print(f"{role}: {refresh.name} reported fresh statistics before and after pause, SIGINT exited cleanly")


if __name__ == "__main__":
    exercise_worker(*sys.argv[1:])
