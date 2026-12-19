from collections import Counter
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time
import unittest

from ipc_fixture import FORMAT, Frames, open_fifo_writer


WORKER = sys.argv.pop(1)
CONTROL = b"B18S"
MESSAGE = b"B18P"
SET_POLICY, COMPARE, STATS, COURSE_STATS, QUEUED, NOTICE, COMPARISON, OUTPUT_STATS = range(1, 9)
BAD_GUI, BAD_VALIDATION, UNKNOWN_COURSE, DUPLICATE_ID, DUPLICATE_STUDENT, CLASH_DISCONNECTED = range(1, 7)
RECEIVER, BUSY, _, PORTAL_CONNECTED = (1, 2, 4, 8)
ALLOCATED, WAITLISTED, SKIPPED = range(1, 4)


def validation(request, student, course=101, clash=False):
    return FORMAT.pack(MESSAGE, 1, 2, 2 if clash else 1, 0, request, student, course)


class SeatHarness:
    def __enter__(self):
        self.directory = tempfile.TemporaryDirectory(prefix="b18-seat-fixture-")
        self.clash = Path(self.directory.name) / "clash_to_seat"
        self.portal = Path(self.directory.name) / "seat_to_portal"
        os.mkfifo(self.clash, 0o600)
        os.mkfifo(self.portal, 0o600)
        self.descriptors = set()
        self.child = subprocess.Popen([WORKER, self.directory.name], stdin=subprocess.PIPE,
                                      stdout=subprocess.PIPE, bufsize=0)
        self.gui = Frames(self.child.stdout.fileno())
        return self

    def __exit__(self, *ignored):
        if self.child.poll() is None:
            self.child.kill()
            self.child.wait(timeout=3)
        self.child.stdin.close()
        self.child.stdout.close()
        for fd in self.descriptors:
            os.close(fd)
        self.directory.cleanup()

    def expect(self, predicate):
        deadline = time.monotonic() + 4
        while True:
            frame = self.gui.read(deadline - time.monotonic())
            if predicate(frame):
                return frame

    def control(self, kind, detail=None):
        return self.expect(lambda frame: frame[0] == CONTROL and frame[2] == kind
                           and (detail is None or frame[3] == detail))

    def outcome(self):
        return self.expect(lambda frame: frame[0] == MESSAGE and frame[2] == 3)

    def command(self, kind, policy=0):
        data = FORMAT.pack(CONTROL, 1, kind, policy, 0, 0, 0, 0)
        assert self.child.stdin.write(data) == len(data)

    def snapshot(self):
        self.child.send_signal(signal.SIGUSR2)
        return self.control(STATS)

    def course(self, course_id=101):
        self.snapshot()
        return self.expect(lambda frame: frame[0] == CONTROL and frame[2] == COURSE_STATS
                           and frame[5] == course_id)[6:]

    def connect_clash(self):
        fd = open_fifo_writer(self.clash)
        self.descriptors.add(fd)
        return fd

    def connect_portal(self):
        fd = os.open(self.portal, os.O_RDONLY | os.O_NONBLOCK)
        self.descriptors.add(fd)
        return Frames(fd)

    def close(self, fd):
        self.descriptors.remove(fd)
        os.close(fd)

    def interrupt(self):
        self.child.send_signal(signal.SIGINT)
        return self.child.wait(timeout=3)


class SeatIntegration(unittest.TestCase):
    def test_hundred_eligible_requests_for_ten_seats(self):
        with SeatHarness() as seat:
            initial = seat.control(STATS)
            self.assertEqual(initial[3] & RECEIVER, RECEIVER)
            self.assertEqual(initial[7], 1024 * 1024)
            self.assertEqual(len(list(Path(f"/proc/{seat.child.pid}/task").iterdir())), 3)
            portal = seat.connect_portal()
            clash = seat.connect_clash()
            for request in range(1, 101):
                self.assertEqual(os.write(clash, validation(request, 700000 + request)), FORMAT.size)

            outcomes = [seat.outcome() for _ in range(100)]
            self.assertEqual(outcomes, [portal.read() for _ in range(100)])
            self.assertCountEqual([frame[5:] for frame in outcomes],
                                  [(request, 700000 + request, 101) for request in range(1, 101)])
            self.assertEqual(Counter(frame[4] for frame in outcomes), {ALLOCATED: 10, WAITLISTED: 90})
            self.assertEqual(seat.snapshot()[5:7], (0, 100))
            self.assertEqual(seat.course(), (10, 90))

            waitlisted = next(frame[6] for frame in outcomes if frame[4] == WAITLISTED)
            os.write(clash, validation(101, waitlisted))
            self.assertEqual(seat.control(NOTICE, DUPLICATE_STUDENT)[5], 101)
            repeated = seat.outcome()
            self.assertEqual(repeated, portal.read())
            self.assertEqual(repeated[4:], (WAITLISTED, 101, waitlisted, 101))
            self.assertEqual(seat.course(), (10, 90))
            self.assertEqual(seat.interrupt(), 0)

    def test_invalid_and_duplicate_requests(self):
        with SeatHarness() as seat:
            seat.control(STATS)
            portal = seat.connect_portal()
            clash = seat.connect_clash()
            seat.command(SET_POLICY, 7)
            seat.control(NOTICE, BAD_GUI)
            for frame in (b"?" * FORMAT.size, validation(1, 0),
                          FORMAT.pack(MESSAGE, 1, 1, 0, 0, 1, 701, 101)):
                os.write(clash, frame)
                seat.control(NOTICE, BAD_VALIDATION)
            os.write(clash, validation(1, 701, 999))
            self.assertEqual(seat.control(NOTICE, UNKNOWN_COURSE)[5], 1)
            self.assertEqual(seat.course(), (0, 0))

            os.write(clash, validation(1, 701, clash=True))
            self.assertEqual(seat.outcome()[3:], (2, SKIPPED, 1, 701, 101))
            self.assertEqual(portal.read()[4], SKIPPED)
            os.write(clash, validation(1, 702))
            self.assertEqual(seat.control(NOTICE, DUPLICATE_ID)[5], 1)
            os.write(clash, validation(2, 701))
            self.assertEqual(seat.outcome()[4:], (ALLOCATED, 2, 701, 101))
            self.assertEqual(portal.read()[5], 2)
            os.write(clash, validation(3, 701))
            self.assertEqual(seat.control(NOTICE, DUPLICATE_STUDENT)[5], 3)
            self.assertEqual(seat.outcome()[4:], (ALLOCATED, 3, 701, 101))
            self.assertEqual(portal.read()[5], 3)
            self.assertEqual(seat.snapshot()[5:7], (0, 3))
            self.assertEqual(seat.course(), (1, 0))

    def test_fifo_disconnect_and_delivery_after_reconnect(self):
        with SeatHarness() as seat:
            seat.control(STATS)
            clash = seat.connect_clash()
            portal = seat.connect_portal()
            os.write(clash, validation(1, 701))
            self.assertEqual(seat.outcome(), portal.read())
            seat.close(portal.fd)

            os.write(clash, validation(2, 702)[:12])
            seat.close(clash)
            seat.control(NOTICE, BAD_VALIDATION)
            seat.control(NOTICE, CLASH_DISCONNECTED)
            clash = seat.connect_clash()
            os.write(clash, validation(2, 702))
            expected = seat.outcome()
            self.assertEqual(seat.snapshot()[3] & PORTAL_CONNECTED, 0)
            self.assertEqual(seat.control(OUTPUT_STATS)[5], 1)
            portal = seat.connect_portal()
            self.assertEqual(portal.read(), expected)
            self.assertEqual(expected[4:], (ALLOCATED, 2, 702, 101))
            self.assertEqual(seat.interrupt(), 0)

    def test_scheduling_order_and_measured_comparison(self):
        for policy, completion_order in ((0, [2, 1, 4, 3]), (1, [3, 1, 4, 2])):
            with self.subTest(policy=policy), SeatHarness() as seat:
                seat.control(STATS)
                clash = seat.connect_clash()
                seat.command(SET_POLICY, policy)
                # The benchmark keeps the allocator occupied while the receiver admits all four jobs.
                seat.command(COMPARE)
                for request, course in enumerate((101, 103, 102, 104), start=1):
                    os.write(clash, validation(request, 700 + request, course))
                for request in range(1, 5):
                    admitted = seat.expect(lambda frame: frame[0] == CONTROL and frame[2] in (QUEUED, COMPARISON))
                    self.assertEqual(admitted[2:6], (QUEUED, 0, 0, request))
                for measured_policy in (0, 1):
                    comparison = seat.control(COMPARISON, measured_policy)[5:]
                    waiting, turnaround, throughput = comparison
                    self.assertGreater(waiting, 0)
                    self.assertGreater(turnaround, waiting)
                    self.assertGreater(throughput, 0)
                self.assertEqual([seat.outcome()[5] for _ in range(4)], completion_order)
                self.assertEqual(seat.interrupt(), 0)

    def test_graceful_shutdown_with_work_in_progress_and_pipe_loss(self):
        with SeatHarness() as seat:
            seat.control(STATS)
            seat.command(COMPARE)
            deadline = time.monotonic() + 3
            while True:
                if seat.snapshot()[3] & BUSY:
                    break
                self.assertLess(time.monotonic(), deadline, "Allocator did not start the benchmark")
                time.sleep(0.01)
            self.assertEqual(seat.interrupt(), 0)
            self.assertFalse(Path(f"/proc/{seat.child.pid}").exists())

        with SeatHarness() as seat:
            seat.control(STATS)
            seat.child.stdin.write(b"B18S")
            seat.child.stdin.close()
            seat.control(NOTICE, BAD_GUI)
            self.assertEqual(seat.child.wait(timeout=3), 0)

        with SeatHarness() as seat:
            seat.control(STATS)
            seat.child.stdout.close()
            self.assertEqual(seat.child.wait(timeout=3), 0)


if __name__ == "__main__":
    unittest.main(verbosity=2)
