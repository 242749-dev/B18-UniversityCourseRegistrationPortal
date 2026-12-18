# B18 University Course Registration Portal

Operating Systems Lab (CS-325L). Phase 1 provides a Qt Widgets window with three module tabs and a shared C++17 IPC codec.

## Build and run

Use GCC/G++ with C++17 support, CMake 3.16 or later, Qt 5.12 or later with Widgets, and POSIX threads. The Ubuntu 20.04 development packages are `build-essential`, `cmake`, and `qtbase5-dev`.

```sh
cmake -S . -B build
cmake --build build
(cd build && ctest --output-on-failure)
./build/b18_portal
```

CTest launches the window with Qt's offscreen platform, checks that all three tabs can be shown, and exercises the IPC wire format.

## Directory layout

| Path | Responsibility |
|---|---|
| `app/` | Shared Qt main window and future GUI-side worker supervision |
| `common/ipc/` | Qt-independent IPC types, serialization, and [protocol](common/ipc/README.md) |
| `modules/student_portal/` | Planned student request queue and FCFS/SJF worker |
| `modules/seat_allocator/` | Planned seat allocation and waiting list worker with Priority/Round Robin |
| `modules/timetable_clash_checker/` | Planned timetable validation worker with FIFO/LRU caching |
| `tests/` | Shared infrastructure tests |
| `xv6/` | Planned kernel experiments with a separate build |

The planned worker directories can be added when their executables are introduced.
