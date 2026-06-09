# Match Engine

A price-time-priority **limit-order-book matching engine** in modern C++ (C++20).

> 🚧 **Status: work in progress.** Built incrementally — see the roadmap below.

## What it does (target)

Ingests a stream of orders (LIMIT / MARKET / CANCEL / MODIFY), maintains a
two-sided order book with **price-time priority** — best price first, and FIFO
(earliest order first) within a price level — matches crossing orders into
trades, and supports partial fills. The matching core is **single-threaded and
deterministic**.

## Design highlights (planned)

- **O(1) cancel** via an `order_id → node` hash map into an intrusive FIFO list
  at each price level.
- **Arena / object-pool allocator** so the hot path does zero per-order heap
  allocation; cache-friendly node layout.
- **Benchmark harness** reporting throughput (orders/sec) and a latency
  histogram (p50 / p99 / p999).
- **Integer-tick prices** (never floating point) and **sequence-numbered events**
  for exact determinism and replay.

## Build

**Toolchain:** GCC (MinGW-w64, UCRT) · CMake · Ninja. GoogleTest is fetched
automatically at configure time (no manual install).

```powershell
# Windows / PowerShell. The first line puts the toolchain on PATH for an
# already-open shell (new shells get it automatically after a restart):
. .\scripts\dev-env.ps1

cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

## Layout

| Path                   | Contents                                        |
|------------------------|-------------------------------------------------|
| `include/matchengine/` | Public API headers                              |
| `src/`                 | Engine implementation                           |
| `tests/`               | GoogleTest unit tests                           |
| `bench/`               | Throughput + latency benchmark harness          |
| `docs/`                | Architecture diagram, design-decisions notes    |

## Roadmap

- [x] **Phase 0** — toolchain, CMake + GoogleTest, CI skeleton.
- [ ] **Phase 1** — core data model + single-side limit matching, partial fills.
- [ ] **Phase 2** — two-sided book, O(1) cancel, market orders, modify, BBO/depth.
- [ ] **Phase 3** — arena allocator, cache-friendly layout, benchmark harness + numbers.
- [ ] **Phase 4** — lock-free SPSC feed thread, binary/FIX-lite parser, tiny backtester.
