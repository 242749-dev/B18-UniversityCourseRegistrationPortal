import errno
import os
import select
import struct
import time


FORMAT = struct.Struct(">4sBBBBQQQ")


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


def open_fifo_writer(path):
    deadline = time.monotonic() + 3
    while time.monotonic() < deadline:
        try:
            return os.open(path, os.O_WRONLY | os.O_NONBLOCK)
        except OSError as error:
            if error.errno != errno.ENXIO:
                raise
            time.sleep(0.01)
    raise AssertionError(f"No reader opened {path}")
