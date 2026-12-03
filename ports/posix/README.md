# Linux Modbus TCP reference adapter (Phase 5 review)

The adapter is optional (`-DEMBMODBUS_BUILD_TCP_PORT=ON`). It requires a Linux
socket interface; the protocol library itself remains portable C11. One
`embmodbus_tcp_port_t`, one RX ADU buffer (260 B), and one TX ADU buffer
(260 B) are supplied for each connected socket. The adapter also owns a 64-byte
receive staging area inside its caller-allocated context, needed to retain
unconsumed bytes when one read includes more than one ADU.

## Integration

1. Application creates a listener on the configured TCP port (502 is the
   standard port). Use a nonblocking listening socket and accept connections
   within a bounded application scheduler budget. The adapter does not listen,
   accept, connect, allocate connection slots, or create threads.
2. Select a free caller-owned connection slot; configure its MBAP RX buffer,
   assembly timeout and data-model callbacks. Supply independent TX storage
   using `embmodbus_tx_t` (`cookie` is unused by this adapter).
3. Call `embmodbus_tcp_attach()` on the exclusively owned established socket.
   Successful attach transfers fd ownership to the adapter; on failure the
   caller closes the fd. Do not copy/move attached storage or access the fd
   elsewhere. Attach sets O_NONBLOCK and disables SO_LINGER.
4. Call `embmodbus_tcp_service()` with a monotonic modulo-2^32 microsecond
   timestamp. Schedule each live connection fairly. The adapter serializes
   requests on each connection. At most one 64-byte receive chunk OR one
   64-byte send chunk is attempted per service, plus at most one core service.
   Temporary errors EAGAIN/EWOULDBLOCK/EINTR do not lose bytes or replay writes.
5. Terminal errors close the fd and fence old parser and TX state. Explicit
   `embmodbus_tcp_close()` is also available for application idle/send deadline
   policy. The adapter has no independent send-stall or idle timeout; the
   application must bound connection lifetime and service latency. Core MBAP
   assembly timeout applies to partially consumed ADUs, not time in the kernel
   or adapter queue. A TCP half-close is treated as session termination when EOF
   is observed. No application write rollback on transport failure.

Do not invoke the adapter's core instance directly while attached. Access to a
shared register model across connections is the application's responsibility.
Do not expose unauthenticated Modbus TCP directly to untrusted networks.

## USB CDC binding

USB CDC ACM can use the same MBAP core without this Linux adapter: initialize
`EMBMODBUS_MBAP`, supply transport callbacks and RX/TX storage, feed the accepted
prefix of the byte stream and retain unconsumed bytes, call service with the
owner clock, and preserve TX ownership through USB completion. Packet boundaries
are not ADU boundaries. On invalid MBAP header/timeout, fence old RX/TX and wait
for an explicit stream/session reset before calling `embmodbus_reset()`. USB
MBAP is project-specific; it is not standard Modbus TCP and is not a USB driver.

See the [USB MBAP binding contract](../usb/README.md) for session fencing and
endpoint ownership requirements.
