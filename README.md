# AKC-Redis

A Redis-compatible in-memory server written in C++, built while following the
[CodeCrafters "Build your own Redis"](https://codecrafters.io/challenges/redis) challenge.

It speaks the RESP protocol, so the real `redis-cli` can connect to it.

> Status: work in progress. This is a learning project, not a production cache.

## Supported commands

| Command | Notes |
|---|---|
| `PING` | Returns `+PONG` |
| `ECHO msg` | Returns `msg` as a bulk string |
| `SET key value [NX\|XX] [EX s\|PX ms]` | Strings with optional expiry and conditions |
| `GET key` | Lazy expiry: expired keys are removed on access |
| `RPUSH key v...` | Append to a list, returns new length |
| `LPUSH key v...` | Prepend to a list, returns new length |
| `LRANGE key start stop` | Supports negative indexes and clamping |
| `LLEN key` | Returns 0 for a missing key |
| `LPOP key` | Removes and returns the first element, or nil |

## Design

- **Networking:** TCP server using POSIX sockets, one thread per client.
- **Protocol:** hand-written RESP parser (arrays of bulk strings) and response builders.
- **Storage:** `unordered_map` for strings (with expiry timestamps) and
  `unordered_map<string, deque<string>>` for lists. `deque` gives O(1) push/pop at
  both ends and O(1) index access for `LRANGE`.
- **Concurrency:** a single `std::mutex` guards shared state; handlers use `std::lock_guard`.
- **Expiry:** `std::chrono::steady_clock`, so system time changes do not affect TTLs.

## Build and run

Requires Linux (or WSL), a C++17 compiler and CMake.

```bash
./your_program.sh        # builds and starts the server on port 6379
```

In another terminal:

```bash
redis-cli PING
redis-cli SET name akash PX 5000
redis-cli GET name
redis-cli RPUSH mylist a b c
redis-cli LRANGE mylist 0 -1
```

## Known limitations

- Each `recv` is assumed to contain one complete command (no per-client buffer yet,
  so pipelining and split packets are not handled).
- No `WRONGTYPE` errors when a command is used on the wrong value type.
- Expiry is lazy only (no background active expiry).
- Thread-per-client does not scale to very many connections.

## Roadmap

- [ ] `LPOP key count`, `BLPOP`
- [ ] Per-client buffer for pipelining and partial reads
- [ ] `epoll` event loop instead of thread-per-client
- [ ] Active expiry
- [ ] `WRONGTYPE` handling
- [ ] Benchmarks against real Redis (`redis-benchmark`: throughput, p50/p99 latency)
- [ ] Unit tests and a concurrency stress test
- [ ] Streams, transactions, replication, RDB loading (CodeCrafters stages)

## Acknowledgements

Stage structure and test harness by [CodeCrafters](https://codecrafters.io).
The implementation is my own, and I am rewriting parts from scratch to make sure I
understand every line.
