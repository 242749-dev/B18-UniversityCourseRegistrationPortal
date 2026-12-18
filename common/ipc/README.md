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

## Connections

| Transport | Direction | Registration traffic |
|---|---|---|
| Unnamed pipes | GUI ↔ Student Portal | RegistrationRequest, AllocationResult, and portal control frames |
| `portal_to_clash` | Student Portal → Timetable Clash Checker | RegistrationRequest |
| `clash_to_seat` | Timetable Clash Checker → Seat Allocator | ValidationResult |
| `seat_to_portal` | Seat Allocator → Student Portal | AllocationResult |

The GUI creates `portal_to_clash` and `seat_to_portal` in a private per-run directory printed in the Student Portal event log. It starts `b18_portal_worker` with `fork()` and `execv()`; the two unnamed pipe ends become worker stdin and stdout. Unused pipe descriptors are close-on-exec or closed after fork. Other workers and `clash_to_seat` are planned connections.

The Student Portal retries unsent requests when a clash reader is unavailable. Once a request is written, the portal waits for a matching result and does not retransmit it. Seat input can reconnect after EOF. The portal discards a partial frame at disconnect and ignores full frames with invalid contents, wrong message types, mismatched IDs, or duplicate results. Each FIFO has one expected producer writing an entire frame atomically.

Linux `signalfd` delivers `SIGINT` to the GUI and `SIGINT` / `SIGUSR1` to the worker outside signal-handler context. The worker refreshes its statistics on `SIGUSR1`. On shutdown or GUI pipe loss, it wakes both POSIX threads, joins them, and releases its synchronization resources. The GUI closes the pipes, signals the worker, reaps it with `waitpid()`, and removes the FIFO directory. A bounded shutdown grace period precedes escalation to `SIGKILL`.

### Student Portal control frames

The GUI pipes also carry 32-byte frames with magic `B18T`, version 1, a type byte, a detail byte, one zero byte, and three big-endian unsigned 64-bit fields. FIFO peers use only the `B18P` format described above.

| Type | Flow | Detail | Three numeric fields |
|---|---|---|---|
| 1 SetPolicy | GUI → worker | 0 FCFS, 1 SJF | Unused |
| 2 Compare | GUI → worker | Unused | Unused |
| 3 Stats | Worker → GUI | Receiver active, scheduler busy, clash connected, seat data seen (bits 0–3) | Queue size, locally serviced count, scheduler stack bytes |
| 4 Serviced | Worker → GUI | Unused | Request ID, waiting in μs, turnaround in μs |
| 5 Forwarded | Worker → GUI | Unused | Request ID, unused, unused |
| 6 Rejected | Worker → GUI | Unused | Request ID, unused, unused |
| 7 Notice | Worker → GUI | Frame or channel event code | Unused |
| 8 Comparison | Worker → GUI | 0 FCFS, 1 SJF | Mean waiting in μs, mean turnaround in μs, throughput in thousandths of a request per second |
