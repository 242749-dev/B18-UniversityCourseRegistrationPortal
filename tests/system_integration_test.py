from collections import Counter
from contextlib import ExitStack
import os
from pathlib import Path
import selectors
import signal
import stat
import subprocess
import sys
import tempfile
import time

from ipc_fixture import FORMAT


REGISTRATION = b"B18P"
FIFO_NAMES = ("portal_to_clash", "clash_to_seat", "seat_to_portal")
CAPACITY = {101: 10, 102: 12, 103: 8, 104: 14}


class Pipeline:
    def __init__(self, binaries, directory, stack):
        self.workers = {}
        self.poll = stack.enter_context(selectors.DefaultSelector())
        self.buffers = {}
        self.pending = {}
        self.events = {worker: [] for worker in ("portal", "clash", "seat")}
        for name in FIFO_NAMES:
            os.mkfifo(directory / name, 0o600)
        for name, executable in zip(self.events, binaries):
            worker = stack.enter_context(subprocess.Popen(
                [executable, directory], stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0))
            self.workers[name] = worker
            stack.callback(self.kill_if_running, worker)
            os.set_blocking(worker.stdin.fileno(), False)
            self.poll.register(worker.stdout, selectors.EVENT_READ, name)
            self.buffers[name] = bytearray()
            self.pending[name] = bytearray()

    @staticmethod
    def kill_if_running(worker):
        if worker.poll() is None:
            worker.kill()

    def send(self, name, data):
        pending = self.pending[name]
        if not pending:
            self.poll.register(self.workers[name].stdin, selectors.EVENT_WRITE, name)
        pending.extend(data)

    def pump_until(self, done, seconds):
        deadline = time.monotonic() + seconds
        while not done():
            remaining = deadline - time.monotonic()
            assert remaining > 0, f"Pipeline stalled with event counts { {k: len(v) for k, v in self.events.items()} }"
            for key, event in self.poll.select(remaining):
                name = key.data
                if event == selectors.EVENT_WRITE:
                    pending = self.pending[name]
                    del pending[:os.write(key.fd, pending)]
                    if not pending:
                        self.poll.unregister(key.fd)
                    continue
                data = os.read(key.fd, 8192)
                assert data, f"{name} worker disconnected"
                buffer = self.buffers[name]
                buffer.extend(data)
                offset = 0
                while offset + FORMAT.size <= len(buffer):
                    frame = FORMAT.unpack_from(buffer, offset)
                    self.events[name].append(frame)
                    if name == "portal" and frame[:3] == (REGISTRATION, 1, 3):
                        # Match the application's feedback path. Portal outcomes
                        # are returned by the actual seat_to_portal FIFO.
                        self.send("clash", buffer[offset:offset + FORMAT.size])
                    offset += FORMAT.size
                del buffer[:offset]

    def message_frames(self, name, message_type):
        return [f for f in self.events[name] if f[:3] == (REGISTRATION, 1, message_type)]

    def run_wave(self, requests, total):
        self.send("portal", b"".join(FORMAT.pack(REGISTRATION, 1, 1, 0, 0, *r) for r in requests))
        self.pump_until(lambda: all(len(self.message_frames(name, kind)) >= total
                                   for name, kind in (("portal", 3), ("seat", 3), ("clash", 2)))
                        and not self.pending["clash"], 10 + len(requests) * 0.08)

    def shutdown(self):
        for worker in self.workers.values():
            worker.send_signal(signal.SIGINT)
        for worker in self.workers.values():
            assert worker.wait(timeout=3) == 0, worker.args
            assert not Path(f"/proc/{worker.pid}").exists(), worker.args


def audit(size, binaries):
    start = time.monotonic()
    # Four equal course cohorts, followed by overlaps for the course-101
    # cohort. Its allocated students must clash, while its waitlisted students
    # can request 102. The last request repeats a waitlisted registration.
    cohort = size // 5
    first = [(i + 1, 10000 + i, 101 + i % 4) for i in range(4 * cohort)]
    second = [(len(first) + i + 1, first[4 * i][1], 102) for i in range(cohort - 1)]
    second.append((size, first[4 * (cohort - 1)][1], 101))
    ids = [row[0] for row in first + second]
    clashing = {r[0] for r in second[:CAPACITY[101]]}

    with ExitStack() as stack:
        directory = Path(stack.enter_context(tempfile.TemporaryDirectory(prefix="b18-pipeline-")))
        pipeline = Pipeline(binaries, directory, stack)
        pipeline.pump_until(lambda: all(pipeline.events.values()), 5)
        for name, worker in pipeline.workers.items():
            proc = Path(f"/proc/{worker.pid}")
            assert len(list((proc / "task").iterdir())) == 3, name
            assert all(os.readlink(proc / "fd" / str(fd)).startswith("pipe:[") for fd in (0, 1)), name
            assert any(os.readlink(fd) == "anon_inode:[signalfd]" for fd in (proc / "fd").iterdir()), name
        assert all(stat.S_ISFIFO((directory / name).stat().st_mode) for name in FIFO_NAMES)

        pipeline.run_wave(first, len(first))
        pipeline.run_wave(second, size)
        validators = pipeline.message_frames("clash", 2)
        results = pipeline.message_frames("portal", 3)
        assert results == pipeline.message_frames("seat", 3), "Seat and portal result streams differ"
        expected_ids = Counter(ids)
        expected_fields = {r[0]: r[1:] for r in first + second}
        for stream in (validators, results):
            assert Counter(f[5] for f in stream) == expected_ids, "Lost or duplicated request ID"
            assert all(f[6:] == expected_fields[f[5]] for f in stream), "Changed student or course ID"
            assert {f[5] for f in stream if f[3] == 2} == clashing, "Unexpected timetable validation"

        position_events = [f for f in pipeline.events["seat"] if f[:3] == (b"B18S", 1, 9)]
        positions = {f[5]: f[6] for f in position_events}
        assert len(positions) == len(position_events), "Duplicate waitlist position event"
        occupied = Counter()
        waiting = {course: {} for course in CAPACITY}
        for frame in results:
            _, _, _, _, outcome, request, student, course = frame
            if request in clashing:
                assert outcome == 3 and request not in positions
            elif occupied[course] < CAPACITY[course]:
                assert outcome == 1 and request not in positions
                occupied[course] += 1
            else:
                assert outcome == 2
                waitlist = waiting[course]
                assert positions.pop(request) == waitlist.setdefault(student, len(waitlist) + 1)
        assert not positions
        assert dict(occupied) == CAPACITY
        # A fresh snapshot checks the allocator's counters independently of
        # the result and position streams.
        previous = len(pipeline.events["seat"])
        pipeline.workers["seat"].send_signal(signal.SIGUSR2)

        def course_stats():
            return {f[5]: f[6:] for f in pipeline.events["seat"][previous:]
                    if f[:3] == (b"B18S", 1, 4)}

        pipeline.pump_until(lambda: set(course_stats()) == set(CAPACITY), 4)
        assert course_stats() == {course: (count, len(waiting[course])) for course, count in CAPACITY.items()}
        pipeline.shutdown()
    assert not directory.exists()
    print(f"{size} requests in {time.monotonic() - start:.2f}s, "
          f"{sum(occupied.values())} allocated, {sum(map(len, waiting.values()))} unique waitlist entries, "
          f"{len(clashing)} clashes")


if __name__ == "__main__":
    audit(int(sys.argv[1]), sys.argv[2:])
