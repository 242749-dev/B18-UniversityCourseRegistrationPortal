# IPC protocol

Each registration message is exactly 32 bytes. Offsets are in bytes, starting from zero. All three IDs are nonzero unsigned 64-bit integers in big-endian byte order. Student and course IDs refer to application records. A displayed course code can be resolved to its numeric ID before submission. The GUI assigns a request ID unique within its session, and workers copy all three IDs through each stage.

| Offset | Size | Field | Encoding |
|---:|---:|---|---|
| 0 | 4 | Magic | ASCII `B18P` |
| 4 | 1 | Version | 1 |
| 5 | 1 | Message type | See the table below |
| 6 | 1 | Validation | 0 Pending, 1 Clear, 2 Clash |
| 7 | 1 | Allocation | 0 Pending, 1 Allocated, 2 Waitlisted, 3 Skipped, 4 Cancelled, 5 LeftWaitlist, 6 RemovalRejected |
| 8 | 8 | Request ID | Assigned by the GUI |
| 16 | 8 | Student ID | Student record identifier |
| 24 | 8 | Course ID | Course record identifier |

| Message | Validation | Allocation |
|---|---|---|
| 1 RegistrationRequest | Pending | Pending |
| 2 ValidationResult | Clear or Clash | Pending |
| 3 AllocationResult | Clear | Allocated or Waitlisted |
| 3 AllocationResult | Clash | Skipped |
| 4 RemovalRequest | Pending | Expected status of Allocated or Waitlisted |
| 5 RegistrationUpdate | Clear | Allocated (promoted), Cancelled, LeftWaitlist, or RemovalRejected |
| 6 TimetableRelease | Pending | Pending |
| 7 PromotionRequest | Pending | Pending |
| 8 PromotionValidation | Clear or Clash | Pending |
| 9 PromotionSettlement | Clear | Allocated or Waitlisted |

The codec rejects unknown headers, message types, and status combinations, as well as zero IDs. Transport readers must collect a full frame even when `read()` returns fewer bytes. EOF within a frame or a rejected frame is a protocol error. Each FIFO frame fits within `PIPE_BUF` and should be sent in one write so bytes from concurrent writers cannot interleave within a frame. If interrupted before transfer or a nonblocking pipe lacks room, retry the complete frame after handling `EINTR` or waiting for writability. Handle a closed peer through `EPIPE` with `SIGPIPE` suppressed.

## Connections

| Transport | Direction | Registration traffic |
|---|---|---|
| Unnamed pipes | GUI ↔ Student Portal | RegistrationRequest, seat-to-portal messages, and portal control frames |
| Unnamed pipes | GUI ↔ Seat Allocator | RemovalRequest, AllocationResult, RegistrationUpdate, and seat control frames |
| Unnamed pipes | GUI ↔ Timetable Clash Checker | ValidationResult, AllocationResult, TimetableRelease, PromotionRequest, PromotionValidation, PromotionSettlement, and clash control frames |
| `portal_to_clash` | Student Portal → Timetable Clash Checker | RegistrationRequest |
| `clash_to_seat` | Timetable Clash Checker → Seat Allocator | ValidationResult, TimetableRelease acknowledgment, PromotionValidation |
| `seat_to_portal` | Seat Allocator → Student Portal | AllocationResult, RegistrationUpdate, TimetableRelease, PromotionRequest, PromotionSettlement |

The GUI creates all three FIFOs in a private per-run directory printed in the Student Portal event log. It starts `b18_portal_worker`, `b18_clash_worker` and `b18_seat_worker` with `fork()` and `execv()`. Each worker has a separate pair of unnamed pipes for stdin and stdout. Unused pipe descriptors are close-on-exec or closed after fork. After the Student Portal receives a seat outcome over its FIFO and matches all three IDs, the GUI relays that outcome to the clash worker to settle the provisional reservation.

The Student Portal retries unsent requests when a clash reader is unavailable. Once a request is written, the portal waits for a matching result and does not retransmit it. Seat input can reconnect after EOF. The portal discards a partial frame at disconnect and ignores full frames with invalid contents, wrong message types, mismatched IDs, or duplicate results. Each FIFO has one expected producer writing an entire frame atomically.

The Seat Allocator discards incomplete validation frames when the timetable peer disconnects and reopens the FIFO. Results that could not be written to the Student Portal FIFO stay queued for another attempt when a reader reconnects. A result already written to the FIFO is not retransmitted.

The GUI sends removal requests to the seat worker. It relays timetable releases, promotion requests and promotion settlements from the portal worker to the clash worker in FIFO order with initial allocation results. The clash worker acknowledges a timetable release after clearing the allocated reservation. The seat worker confirms cancellation after that acknowledgment. A promotion check reserves the candidate's timetable provisionally. PromotionSettlement commits the reservation for a promoted candidate and releases it when the allocator continues checking the waitlist. The seat worker holds the vacancy during revalidation and checks a course's waitlist in order. A conflicting candidate retains their position.

Linux `signalfd` receives `SIGINT` for graceful shutdown. The Student Portal registers a `sigaction()` handler for `SIGUSR1`, the Seat Allocator for `SIGUSR2`, and the Timetable Clash Checker for `SIGALRM`. Each handler sets a flag. The main worker thread unmasks its refresh signal while waiting in `ppoll()` and performs the refresh in normal execution. Each worker wakes and joins its two POSIX threads on shutdown or GUI pipe loss. The Seat Allocator gives both threads a 1 MiB stack, uses a semaphore to wake the allocator for work, and protects queues and course state with a mutex. The GUI closes the pipes, signals the workers, and reaps them with `waitpid()` before removing the FIFO directory. A bounded shutdown grace period precedes escalation to `SIGKILL`.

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

### Seat Allocator control frames

Seat control messages use the same layout with magic `B18S`. The worker also sends each completed `B18P` allocation result to the GUI so the Seat Allocator tab can display it while FIFO delivery is pending.

| Type | Flow | Detail | Three numeric fields |
|---|---|---|---|
| 1 SetPolicy | GUI → worker | 0 Priority, 1 Round Robin | Unused |
| 2 Compare | GUI → worker | Unused | Unused |
| 3 Stats | Worker → GUI | Receiver active, allocator busy, clash peer seen, portal connected (bits 0–3) | Queue size, processed count, allocator stack bytes |
| 4 CourseStats | Worker → GUI | Unused | Course ID, occupied seats, waiting students |
| 5 Queued | Worker → GUI | Unused | Request ID, student ID, course ID |
| 6 Notice | Worker → GUI | Malformed control frame (1), malformed validation (2), unknown course (3), repeated request ID (4), repeated student registration (5), or clash peer disconnected (6) | Request ID when available, unused, unused |
| 7 Comparison | Worker → GUI | 0 Priority, 1 Round Robin | Mean waiting in μs, mean turnaround in μs, throughput in thousandths of a request per second |
| 8 OutputStats | Worker → GUI | Unused | Results awaiting FIFO delivery, unused, unused |
| 9 WaitlistPosition | Worker → GUI | Unused | Request ID, one-based position within the course, unused |

### Timetable Clash Checker control frames

The unnamed pipes use the same 32-byte control layout with magic `B18C` and version 1. SetPolicy travels from the GUI to the worker. The receiver retries disconnected FIFOs, discards partial requests at EOF and keeps complete unsent validations in order. A semaphore wakes the validator, whose POSIX stack is 1 MiB. The `SIGALRM` handler flags a cache refresh, and the worker loop rearms the periodic alarm.

| Type | Detail | Three unsigned fields |
|---|---|---|
| 1 SetPolicy | 0 FIFO, 1 LRU | All zero |
| 2 Stats | Active policy | Hits, misses, simulated faults |
| 3 Activity | Bits 1 receiver running, 2 validator has work, 4 seat connected | Validated count, pending deliveries, validator stack bytes |
| 4 Conflict | Zero | Request ID, conflicting course ID, zero. Precedes the corresponding validation on the GUI pipe |
| 5 Invalid | Zero | All zero |
