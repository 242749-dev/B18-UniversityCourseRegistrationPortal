import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time


def wait_until(predicate, message):
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        if predicate():
            return
        time.sleep(0.02)
    raise AssertionError(message)


def stopped(pid):
    try:
        return Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0] == "T"
    except FileNotFoundError:
        return False


def check(executable):
    with tempfile.TemporaryDirectory(prefix="b18-surge-interrupt-") as temporary:
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", TMPDIR=temporary)
        gui = subprocess.Popen([executable], env=env, start_new_session=True)
        children = Path(f"/proc/{gui.pid}/task/{gui.pid}/children")
        workers = []

        def ready():
            if gui.poll() is not None:
                return False
            workers[:] = [int(pid) for pid in children.read_text().split()]
            return len(workers) == 3 and all(len(list(Path(f"/proc/{pid}/task").glob("*"))) == 3
                                            for pid in workers)

        try:
            wait_until(ready, "GUI did not start three workers")
            group = os.getpgid(workers[0])
            assert group in workers and group != os.getpgid(gui.pid)
            assert all(os.getpgid(pid) == group for pid in workers)
            directories = list(Path(temporary).glob("b18-portal-*"))
            assert len(directories) == 1 and len(list(directories[0].iterdir())) == 3

            os.killpg(group, signal.SIGSTOP)
            wait_until(lambda: all(stopped(pid) for pid in workers), "worker group did not stop")
            assert not stopped(gui.pid), "GUI stopped with the worker group"
            os.killpg(gui.pid, signal.SIGINT)
            assert gui.wait(timeout=5) == 0, "Ctrl+C did not shut down the GUI gracefully"
            assert all(not Path(f"/proc/{pid}").exists() for pid in workers), "worker was not reaped"
            assert not directories[0].exists(), "FIFO directory survived Ctrl+C"
            print("Ctrl+C reached the GUI while all three workers were stopped. All workers and FIFOs cleaned up.")
        finally:
            if gui.poll() is None:
                for pid in workers:
                    try:
                        os.kill(pid, signal.SIGCONT)
                    except ProcessLookupError:
                        pass
                gui.send_signal(signal.SIGINT)
                try:
                    gui.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    for pid in workers:
                        try:
                            os.kill(pid, signal.SIGKILL)
                        except ProcessLookupError:
                            pass
                    gui.kill()
                    gui.wait(timeout=3)


if __name__ == "__main__":
    check(sys.argv[1])
