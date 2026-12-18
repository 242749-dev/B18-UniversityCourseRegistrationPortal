import errno
import os
from pathlib import Path
import select
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest

WORKER, GUI = sys.argv[1:3]
del sys.argv[1:3]

REGISTRATION = b"B18P"
CONTROL = b"B18T"
FORMAT = struct.Struct(">4sBBBBQQQ")
SET_POLICY, COMPARE, STATS, SERVICED, FORWARDED, REJECTED, NOTICE, COMPARISON = range(1, 9)
BAD_GUI, BAD_SEAT, UNKNOWN_RESULT, CLASH_UNAVAILABLE, SEAT_DISCONNECTED, _, _, DUPLICATE = range(1, 9)
RECEIVER_ACTIVE, SCHEDULER_BUSY = 1, 2


def registration(request, student=700001, course=101):
    return FORMAT.pack(REGISTRATION, 1, 1, 0, 0, request, student, course)


def result(request, student, course, validation, allocation):
    return FORMAT.pack(REGISTRATION, 1, 3, validation, allocation, request, student, course)


def command(kind, detail=0):
    return FORMAT.pack(CONTROL, 1, kind, detail, 0, 0, 0, 0)


def is_control(frame, kind, detail=None):
    return frame[0] == CONTROL and frame[2] == kind and (detail is None or frame[3] == detail)


class Frames:
    def __init__(self, descriptor):
        self.fd = descriptor
        self.buffer = bytearray()

    def read(self, timeout=3):
        deadline = time.monotonic() + timeout
        while len(self.buffer) < FORMAT.size:
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([self.fd], [], [], remaining)[0]:
                raise AssertionError("Timed out reading a complete frame")
            data = os.read(self.fd, 4096)
            if not data:
                raise AssertionError("Frame stream closed")
            self.buffer.extend(data)
        frame = FORMAT.unpack_from(self.buffer)
        del self.buffer[:FORMAT.size]
        return frame


class PortalHarness:
    def __enter__(self):
        self.directory = tempfile.TemporaryDirectory(prefix="b18-portal-fixture-")
        self.clash = os.path.join(self.directory.name, "portal_to_clash")
        self.seat = os.path.join(self.directory.name, "seat_to_portal")
        os.mkfifo(self.clash, 0o600)
        os.mkfifo(self.seat, 0o600)
        self.child = subprocess.Popen([WORKER, self.directory.name], stdin=subprocess.PIPE,
                                      stdout=subprocess.PIPE, bufsize=0)
        self.frames = Frames(self.child.stdout.fileno())
        self.events = []
        self.descriptors = set()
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

    def expect(self, condition, timeout=4):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            frame = self.frames.read(deadline - time.monotonic())
            self.events.append(frame)
            if condition(frame):
                return frame
        raise AssertionError("Expected event was not received")

    def notice(self, detail):
        return self.expect(lambda frame: is_control(frame, NOTICE, detail))

    def write(self, data):
        # A single upstream fixture drives the unnamed pipe. A short write
        # still has to be flushed before testing the next input.
        remaining = memoryview(data)
        while remaining:
            remaining = remaining[os.write(self.child.stdin.fileno(), remaining):]

    def start_clash_fixture(self):
        fd = os.open(self.clash, os.O_RDONLY | os.O_NONBLOCK)
        self.descriptors.add(fd)
        return Frames(fd)

    def start_seat_fixture(self):
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            try:
                fd = os.open(self.seat, os.O_WRONLY | os.O_NONBLOCK)
            except OSError as error:
                if error.errno != errno.ENXIO:
                    raise
                time.sleep(0.01)
            else:
                self.descriptors.add(fd)
                return fd
        raise AssertionError("Worker did not open seat FIFO for reading")

    def close(self, fd):
        self.descriptors.remove(fd)
        os.close(fd)

    def ready(self):
        return self.expect(lambda frame: is_control(frame, STATS))

    def interrupt(self):
        self.child.send_signal(signal.SIGINT)
        return self.child.wait(timeout=3)


class StudentPortalIntegration(unittest.TestCase):
    def test_hundred_requests_through_both_fifos(self):
        with PortalHarness() as portal:
            initial = portal.ready()
            self.assertEqual(initial[3] & RECEIVER_ACTIVE, RECEIVER_ACTIVE)
            self.assertEqual(initial[7], 1024 * 1024)
            self.assertEqual(len(os.listdir(f"/proc/{portal.child.pid}/task")), 3)
            clash = portal.start_clash_fixture()
            seat = portal.start_seat_fixture()

            submitted = {request: (700000 + request, 101 + request % 4)
                         for request in range(1, 101)}
            portal.write(command(SET_POLICY, 1) + b"".join(
                registration(request, student, course)
                for request, (student, course) in submitted.items()
            ))
            first = clash.read()
            portal.child.send_signal(signal.SIGUSR1)
            busy = portal.expect(lambda frame: is_control(frame, STATS))
            self.assertTrue(busy[5] > 0 or busy[3] & SCHEDULER_BUSY)

            seen = set()
            for index in range(len(submitted)):
                wire = first if index == 0 else clash.read()
                self.assertEqual(wire[:5], (REGISTRATION, 1, 1, 0, 0))
                request, student, course = wire[5:]
                self.assertNotIn(request, seen)
                self.assertEqual((student, course), submitted[request])
                seen.add(request)

                validation, allocation = [(1, 1), (1, 2), (2, 3)][request % 3]
                expected = result(request, student, course, validation, allocation)
                self.assertEqual(os.write(seat, expected), len(expected))
                portal.expect(lambda frame: frame == FORMAT.unpack(expected))

            for kind in (SERVICED, FORWARDED):
                tracked = [event[5] for event in portal.events if is_control(event, kind)]
                self.assertCountEqual(tracked, submitted.keys())
            self.assertEqual(seen, set(submitted))
            portal.child.send_signal(signal.SIGUSR1)
            final = portal.expect(lambda frame: is_control(frame, STATS))
            self.assertEqual(final[5:7], (0, 100))
            self.assertFalse(final[3] & SCHEDULER_BUSY)
            self.assertEqual(portal.interrupt(), 0)
            self.assertFalse(Path(f"/proc/{portal.child.pid}").exists())

    def test_partial_malformed_disconnect_and_reconnect(self):
        with PortalHarness() as portal:
            portal.ready()
            request = registration(17)
            portal.write(b"?" * FORMAT.size + request[:9])
            portal.notice(BAD_GUI)
            portal.child.send_signal(signal.SIGUSR1)
            self.assertEqual(portal.ready()[5:7], (0, 0))
            portal.write(request[9:])
            serviced = portal.expect(lambda frame: is_control(frame, SERVICED))
            self.assertEqual(serviced[5], 17)
            portal.notice(CLASH_UNAVAILABLE)

            clash = portal.start_clash_fixture()
            self.assertEqual(clash.read(), FORMAT.unpack(request))
            portal.expect(lambda frame: is_control(frame, FORWARDED) and frame[5] == 17)

            seat = portal.start_seat_fixture()
            portal.close(seat)
            portal.notice(SEAT_DISCONNECTED)

            seat = portal.start_seat_fixture()
            expected = result(17, 700001, 101, 1, 1)
            os.write(seat, expected[:10])
            portal.close(seat)
            portal.notice(BAD_SEAT)
            portal.notice(SEAT_DISCONNECTED)
            seat = portal.start_seat_fixture()
            os.write(seat, b"?" * FORMAT.size)
            portal.notice(BAD_SEAT)
            os.write(seat, result(17, 700001, 102, 1, 1))
            portal.notice(UNKNOWN_RESULT)
            os.write(seat, expected[:13])
            time.sleep(0.05)
            os.write(seat, expected[13:])
            portal.expect(lambda frame: frame == FORMAT.unpack(expected))
            os.write(seat, expected)
            portal.notice(UNKNOWN_RESULT)

            portal.close(clash.fd)
            portal.notice(CLASH_UNAVAILABLE)
            portal.write(request + registration(18, course=999))
            portal.notice(DUPLICATE)
            portal.expect(lambda frame: is_control(frame, REJECTED) and frame[5] == 18)

            portal.write(registration(19))
            portal.expect(lambda frame: is_control(frame, SERVICED) and frame[5] == 19)
            clash = portal.start_clash_fixture()
            self.assertEqual(clash.read(), FORMAT.unpack(registration(19)))
            portal.expect(lambda frame: is_control(frame, FORWARDED) and frame[5] == 19)
            self.assertEqual(portal.interrupt(), 0)

    def test_benchmark_uses_measured_workload_without_fifo_peers(self):
        with PortalHarness() as portal:
            portal.ready()
            portal.write(command(COMPARE))
            fcfs = portal.expect(lambda frame: is_control(frame, COMPARISON, 0))[5:]
            sjf = portal.expect(lambda frame: is_control(frame, COMPARISON, 1))[5:]
            self.assertTrue(all(value > 0 for value in fcfs + sjf))
            self.assertLess(sjf[0], fcfs[0])
            self.assertLess(sjf[1], fcfs[1])
            print(f"Measured FCFS {fcfs[0] / 1000:.2f} ms wait, {fcfs[1] / 1000:.2f} ms "
                  f"turnaround, {fcfs[2] / 1000:.2f} requests/s")
            print(f"Measured SJF {sjf[0] / 1000:.2f} ms wait, {sjf[1] / 1000:.2f} ms "
                  f"turnaround, {sjf[2] / 1000:.2f} requests/s")
            self.assertEqual(portal.interrupt(), 0)

    def test_worker_exits_after_unnamed_pipe_disconnects(self):
        with PortalHarness() as portal:
            portal.ready()
            portal.write(registration(21)[:11])
            portal.child.stdin.close()
            portal.notice(BAD_GUI)
            self.assertEqual(portal.child.wait(timeout=3), 0)
        with PortalHarness() as portal:
            portal.ready()
            portal.child.stdout.close()
            portal.child.send_signal(signal.SIGUSR1)
            self.assertEqual(portal.child.wait(timeout=3), 0)

    def test_gui_ctrl_c_reaps_worker_and_terminates_threads(self):
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
        with tempfile.TemporaryDirectory(prefix="b18-portal-gui-") as tmp:
            env["TMPDIR"] = tmp
            app = subprocess.Popen([GUI], env=env, start_new_session=True)
            try:
                deadline = time.monotonic() + 5
                worker = None
                while time.monotonic() < deadline and app.poll() is None:
                    children = Path(f"/proc/{app.pid}/task/{app.pid}/children").read_text().split()
                    if len(children) == 1:
                        candidate = children[0]
                        if len(list(Path(f"/proc/{candidate}/task").glob("*"))) == 3:
                            worker = candidate
                            break
                    time.sleep(0.02)
                self.assertIsNotNone(worker, "GUI did not launch a worker with two threads")
                os.killpg(app.pid, signal.SIGINT)
                self.assertEqual(app.wait(timeout=4), 0)
                self.assertFalse(Path(f"/proc/{worker}").exists(), "Worker was not reaped")
                self.assertEqual(list(Path(tmp).glob("b18-portal-*")), [], "FIFO directory leaked")
            finally:
                if app.poll() is None:
                    os.killpg(app.pid, signal.SIGKILL)
                    app.wait(timeout=3)


if __name__ == "__main__":
    unittest.main(verbosity=2)
