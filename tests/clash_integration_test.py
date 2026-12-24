import concurrent.futures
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


def request(number, course=101):
    return FORMAT.pack(b"B18P", 1, 1, 0, 0, number, 555, course)


class ClashTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.source = Path(directory.name, "portal_to_clash")
        self.target = Path(directory.name, "clash_to_seat")
        for path in (self.source, self.target):
            os.mkfifo(path)
        self.worker = subprocess.Popen([WORKER, directory.name], stdin=subprocess.PIPE,
                                       stdout=subprocess.PIPE)
        self.addCleanup(self.shutdown)
        self.gui = Frames(self.worker.stdout.fileno())
        self.writer = open_fifo_writer(self.source)
        self.reader = os.open(self.target, os.O_NONBLOCK | os.O_RDONLY)

    def shutdown(self):
        if self.worker.poll() is None:
            self.worker.send_signal(signal.SIGINT)
        try:
            self.assertEqual(self.worker.wait(timeout=3), 0)
        finally:
            if self.worker.poll() is None:
                self.worker.kill()
                self.worker.wait()
            self.worker.stdin.close()
            self.worker.stdout.close()
            for fd in (self.writer, self.reader):
                if fd is not None:
                    os.close(fd)

    def until(self, matches):
        deadline = time.monotonic() + 4
        while time.monotonic() < deadline:
            frame = self.gui.read()
            if matches(frame):
                return frame
        self.fail("Expected worker event missing")

    def test_concurrent_requests(self):
        with concurrent.futures.ThreadPoolExecutor(2) as pool:
            list(pool.map(lambda data: os.write(self.writer, data), [request(1), request(2, 102)]))
        frames = Frames(self.reader)
        results = [frames.read(), frames.read()]
        self.assertEqual([r[3] for r in results], [1, 2])
        self.assertEqual({r[5] for r in results}, {1, 2})
        self.until(lambda f: f[:3] == (b"B18C", 1, 3) and f[5] == 2 and f[7] == 1048576)
        self.until(lambda f: f[:3] == (b"B18C", 1, 2) and f[5:] == (1, 1, 1))
        self.worker.stdin.write(FORMAT.pack(b"B18C", 1, 1, 1, 0, 0, 0, 0))
        self.worker.stdin.flush()
        self.until(lambda f: f[:4] == (b"B18C", 1, 2, 1) and f[5:] == (0, 0, 0))
        os.write(self.writer, request(3, results[1][7]))
        self.assertEqual(frames.read()[3], 2)

    def test_invalid_and_reconnect(self):
        os.close(self.reader)
        self.reader = None
        os.write(self.writer, bytes(32) + request(1, 999) + request(2)[:7])
        os.close(self.writer)
        self.writer = None
        for _ in range(3):
            self.until(lambda f: f[:3] == (b"B18C", 1, 5))
        self.writer = open_fifo_writer(self.source)
        os.write(self.writer, request(3) + request(3) + request(4, 102))
        self.until(lambda f: f[:3] == (b"B18C", 1, 3) and f[6] == 2)
        self.reader = os.open(self.target, os.O_NONBLOCK | os.O_RDONLY)
        frames = Frames(self.reader)
        self.assertEqual(frames.read(), (b"B18P", 1, 2, 1, 0, 3, 555, 101))
        self.assertEqual(frames.read(), (b"B18P", 1, 2, 2, 0, 4, 555, 102))

    def test_validation_queue_metrics(self):
        # One atomic write lets the receiver enqueue the batch under its lock
        # before the validator can take its first job.
        batch = b"".join(request(number, 101 if number % 2 else 102) for number in range(1, 65))
        self.assertEqual(os.write(self.writer, batch), len(batch))
        seat = Frames(self.reader)
        deliveries = [seat.read() for _ in range(64)]
        self.assertEqual([item[5] for item in deliveries], list(range(1, 65)))
        self.assertEqual([item[3] for item in deliveries], [1, 2] * 32)
        totals = self.until(lambda f: f[:3] == (b"B18C", 1, 7) and f[5:7] == (32, 32))
        snapshot = self.until(lambda f: f[:3] == (b"B18C", 1, 8))
        self.assertGreater(totals[7], 0)
        self.assertGreaterEqual(snapshot[5], snapshot[6])
        self.assertGreater(snapshot[6], 0)
        self.assertEqual(snapshot[7], 64)
        self.until(lambda f: f[:3] == (b"B18C", 1, 6) and f[5:] == (64, 0, 0))

    def test_gui_loss(self):
        self.worker.stdin.close()
        self.assertEqual(self.worker.wait(timeout=3), 0)


if __name__ == "__main__":
    unittest.main()
