# B18 University Course Registration Portal

Operating Systems Lab (CS-325L). The Qt Widgets application includes the Student Portal and Seat Allocator workers and the shared C++17 IPC protocol. Automated tests use a timetable validation fixture to connect the two workers.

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

## Seat Allocator

The Seat Allocator tab displays the worker PID, thread activity, per-course capacity, request outcomes, and waiting lists. The worker receives validated registrations through `clash_to_seat` and sends the outcomes back to the Student Portal through `seat_to_portal`. Until a timetable validation peer is connected, Student Portal submissions wait for validation.

Priority scheduling selects the highest-priority ready course and keeps arrival order among equal priorities. Round Robin rotates ready requests after a 4 ms time slice. Course 101 has 10 seats. Once a course is full, new eligible students join its waiting list. A repeated request ID is ignored, and another request ID for the same student and course reuses that student's current allocation status without consuming another place. A timetable clash is returned as skipped.

Use **Run benchmark** to compare both policies on the same 12 jobs. The graph shows measured mean waiting time across all ready-queue visits, mean turnaround, and throughput using the worker's monotonic clock. Simulated service uses timed waits and leaves live course capacity and waiting lists untouched.

CTest verifies that 100 eligible registrations for course 101 produce 10 allocations and 90 waitlisted requests. It also covers both scheduling orders, duplicate and invalid input, FIFO reconnection, unnamed pipe loss, SIGINT shutdown, and worker failure. The Qt test routes Student Portal submissions through a validation fixture to the Seat Allocator and back, then writes the measured graph to `build/seat-performance.png`.

## Directory layout

| Path | Responsibility |
|---|---|
| `app/` | Shared Qt main window, Student Portal and Seat Allocator tabs, worker supervision, and performance charts |
| `common/ipc/` | Qt-independent IPC types, serialization, and [protocol](common/ipc/README.md) |
| `modules/student_portal/` | Student registration queue, scheduler, worker process, and Qt control frames |
| `modules/seat_allocator/` | Seat allocation and waiting list worker with Priority and Round Robin |
| `modules/timetable_clash_checker/` | Planned timetable validation worker with FIFO/LRU caching |
| `tests/` | Shared infrastructure tests |
| `xv6/` | Planned kernel experiments with a separate build |
