import array
import fcntl
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import termios
import time

from ipc_fixture import FORMAT


def check(worker, action):
    with tempfile.TemporaryDirectory(prefix="b18-shutdown-") as directory:
        with subprocess.Popen([worker, directory], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, bufsize=0) as child:
            try:
                pid = Path("/proc", str(child.pid))
                # Use one page so the test controls exactly when output stalls.
                capacity = fcntl.fcntl(child.stdout, getattr(fcntl, "F_SETPIPE_SZ", 1031), 4096)
                unread = array.array("i", [0])
                deadline = time.monotonic() + 4
                if action != "output-eof":
                    # Every malformed control produces a notice. Keep the
                    # read side open and leave extra notices waiting to write.
                    data = memoryview(bytes(capacity + 8 * FORMAT.size))
                    while data:
                        data = data[os.write(child.stdin.fileno(), data):]
                while time.monotonic() < deadline:
                    fcntl.ioctl(child.stdout, termios.FIONREAD, unread)
                    threads = list((pid / "task").glob("*"))
                    if len(threads) == 3 and (unread[0] == capacity or action == "output-eof"):
                        break
                    time.sleep(0.01)
                else:
                    raise AssertionError(f"{worker}: worker never reached shutdown test preconditions")
                if action == "interrupt":
                    child.send_signal(signal.SIGINT)
                elif action == "input-eof":
                    child.stdin.close()
                else:
                    child.stdout.close()
                assert child.wait(timeout=3) == 0, (worker, action, child.returncode)
                assert not pid.exists(), f"{worker}: process survived shutdown"
            finally:
                if child.poll() is None:
                    child.kill()
                    child.wait(timeout=3)


for executable in sys.argv[1:]:
    for scenario in ("input-eof", "output-eof", "interrupt"):
        check(executable, scenario)
