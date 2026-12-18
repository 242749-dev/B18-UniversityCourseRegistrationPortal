# IPC protocol

Each registration message is exactly 32 bytes. Offsets are in bytes, starting from zero. All three IDs are nonzero unsigned 64-bit integers in big-endian byte order. Student and course IDs refer to application records. A displayed course code can be resolved to its numeric ID before submission. The GUI assigns a request ID unique within its session, and workers copy all three IDs through each stage.

| Offset | Size | Field | Encoding |
|---:|---:|---|---|
| 0 | 4 | Magic | ASCII `B18P` |
| 4 | 1 | Version | 1 |
| 5 | 1 | Message type | 1 RegistrationRequest, 2 ValidationResult, 3 AllocationResult |
| 6 | 1 | Validation | 0 Pending, 1 Clear, 2 Clash |
| 7 | 1 | Allocation | 0 Pending, 1 Allocated, 2 Waitlisted, 3 Skipped |
| 8 | 8 | Request ID | Assigned by the GUI |
| 16 | 8 | Student ID | Student record identifier |
| 24 | 8 | Course ID | Course record identifier |

| Message | Validation | Allocation |
|---|---|---|
| RegistrationRequest | Pending | Pending |
| ValidationResult | Clear or Clash | Pending |
| AllocationResult | Clear | Allocated or Waitlisted |
| AllocationResult | Clash | Skipped |

The codec rejects unknown headers, message types, and status combinations, as well as zero IDs. Transport readers must collect a full frame even when `read()` returns fewer bytes. EOF within a frame or a rejected frame is a protocol error. Each FIFO frame fits within `PIPE_BUF` and should be sent in one write so bytes from concurrent writers cannot interleave within a frame. If interrupted before transfer or a nonblocking pipe lacks room, retry the complete frame after handling `EINTR` or waiting for writability. Handle a closed peer through `EPIPE` with `SIGPIPE` suppressed.

## Planned connections

| Transport | Direction | Registration traffic |
|---|---|---|
| Unnamed pipes | GUI ↔ each worker | GUI submits to Student Portal and receives results from it |
| `portal_to_clash` | Student Portal → Timetable Clash Checker | RegistrationRequest |
| `clash_to_seat` | Timetable Clash Checker → Seat Allocator | ValidationResult |
| `seat_to_portal` | Seat Allocator → Student Portal | AllocationResult |

The GUI will create the FIFOs in a private per-run directory and launch each worker with `fork()` and `exec()`. It will close unused pipe descriptors in each process and use close-on-exec for descriptors workers should never inherit. Worker initialization must coordinate FIFO opening so that a peer starting late cannot deadlock startup.

For coordinated shutdown, the GUI will stop accepting requests and close input pipes, signal workers still running after a grace period, reap each child with `waitpid()`, and then remove the FIFOs. Workers will use their control pipe EOF or a termination signal to stop their work loops, wake and join their POSIX threads, and release mutexes and semaphores. Lifecycle events use pipe closure and signals outside the registration frame.
