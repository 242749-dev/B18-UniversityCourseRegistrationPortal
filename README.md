# B18 University Course Registration Portal

Operating Systems Lab (CS-325L). The Qt Widgets application includes the Student Portal worker and the shared C++17 IPC protocol. Seat allocation and timetable validation use fixture peers in the automated tests.

## Build and run

Use Linux, GCC/G++ with C++17 support, CMake 3.16 or later, Qt 5.12 or later with Widgets, and POSIX threads. The Ubuntu 20.04 development packages are `build-essential`, `cmake`, and `qtbase5-dev`. The integration tests also use Python 3.

```sh
cmake -S . -B build
cmake --build build
(cd build && ctest --output-on-failure)
./build/b18_portal
```

Run the application from a desktop session. The Student Portal launches `b18_portal_worker` from the same directory as the Qt executable and displays its PID. Enter a student ID, choose a course, and submit one request or a batch of 2–100 distinct requests for that student and course. Scheduling starts as requests arrive, and FCFS/SJF selection applies to the next job the worker dispatches.

The table records local wait and turnaround times. **Pending integration** means local service finished and the worker is waiting to forward the request. **Awaiting allocation** means the request entered the clash FIFO and still needs a seat result. Completed, rejected, and waiting-list rows reflect a matched seat result or a local request validation failure.

**Run benchmark** measures each policy on the same 12 jobs with a common arrival time and course-based service durations. The graph reports mean waiting time (arrival to service start), mean turnaround (arrival to service completion), and throughput (completed jobs per second from first arrival to last completion). Durations are simulated using timed waits, and the statistics use the worker's monotonic clock. The benchmark stays local to the scheduler and sends no registrations downstream.

CTest covers the Phase 1 IPC format and Qt smoke test, deterministic scheduling and metrics, killed-child reaping, a GUI submission and measured graph, and fixture-based integration. The latter sends 100 registrations through both FIFOs and exercises incomplete frames, malformed results, peer loss and reconnection, and Ctrl+C cleanup. The offscreen widget test writes its measured graph to `build/student-portal-performance.png`.

## Directory layout

| Path | Responsibility |
|---|---|
| `app/` | Shared Qt main window, Student Portal tab, and GUI-side worker supervision |
| `common/ipc/` | Qt-independent IPC types, serialization, and [protocol](common/ipc/README.md) |
| `modules/student_portal/` | Student registration queue, scheduler, worker process, and Qt control frames |
| `modules/seat_allocator/` | Planned seat allocation and waiting list worker with Priority/Round Robin |
| `modules/timetable_clash_checker/` | Planned timetable validation worker with FIFO/LRU caching |
| `tests/` | Shared infrastructure tests |
| `xv6/` | Planned kernel experiments with a separate build |
