# Design decisions — interview cheat-sheet

A revise-before-interviews summary of *why* the engine is built the way it is.
Every entry is a "why did you do it that way?" you should be able to defend.

## 1. Architecture at a glance

- **Single-threaded, deterministic matching core.** Matching is a *total order* of
  events; locks/parallelism would destroy determinism and add latency. Real
  exchanges shard **across** symbols and keep each book single-threaded **within**.
- **Header-only engine** (`include/matchengine/`). The hot path inlines across
  translation units — which matters once we benchmark.
- Pieces: `Order` → `PriceLevel` (one price, FIFO) → `OrderBook` (two sorted sides
  + an order-id index). Matching logic is the free function `match_at_level`.

## 2. Numeric representation

| Choice | Why |
|---|---|
| **Price = `int64` ticks**, never `double` | Exactness (`0.1+0.2 != 0.3`), determinism, faster compares |
| **`Quantity` = *signed* `int64`** | Lets us assert `remaining >= 0` and catch over-fills; unsigned would underflow and hide the bug |
| **`SeqNum` monotonic counter** | This is the "time" in price-**time** priority — deterministic & replayable, unlike wall-clock |

## 3. Data structures & complexity

| Structure | Choice | Why |
|---|---|---|
| Price levels (per side) | `std::map<Price, PriceLevel, Cmp>` (bids `greater`, asks `less`) | Price-sorted; `begin()` = BBO. **Phase 3 candidate:** ticked array for O(1) |
| Orders within a level | `std::list<Order>` (FIFO) | O(1) front-pop / back-push; **stable iterators** → trivial O(1) cancel |
| Order-id index | `unordered_map<OrderId, {side, price, level*, iterator}>` | O(1) locate for cancel/modify |

| Operation | Cost | Notes |
|---|---|---|
| BBO | **O(1)** | `map.begin()` |
| Submit limit | **O(log L + k)** | locate level + k fills |
| Each fill | **O(1)** | front peek + pop/reduce |
| Cancel | **O(1)** unlink | O(log L) only when a level empties |
| Modify | O(log L) | cancel + re-submit |
| Depth (top-k) | **O(k)** | cached `total_quantity` per level |

`L` = distinct active price levels (tens–hundreds), **not** order count.

## 4. Price-time priority — how it's enforced

- **Price:** the side maps are sorted, so the matching walk always takes
  `opposite.begin()` (best price) first, and stops at the first level that no
  longer crosses.
- **Time:** within a level, `std::list` order *is* arrival order — match from the
  front (oldest), append at the back (newest).
- **Execution price = the resting (passive) order's price.** Price improvement
  goes to the aggressor (buy @105 hitting an ask @100 trades at **100**).

## 5. O(1) cancel + the index-sync hook

- `cancel(id)`: O(1) hash lookup → O(1) `list::erase` → O(log L) *only* if the
  level empties. Valid because `std::map` elements never move while in the map
  (`level*` stable) and `std::list` iterators survive until their own node is
  erased (`it` stable).
- **The sync problem:** when matching *fully* fills a resting order it is popped,
  so its index entry must be erased at that instant — done via a **template hook**
  passed into `match_at_level` (zero overhead when unused; one matching
  implementation, no duplication). A *partial* fill leaves the order in place, so
  no hook fires. Skipping this would let a later `cancel` touch a freed node → UB.

## 6. Order types — the one-line insight for each

- **LIMIT:** match, then rest the remainder. Matching *before* resting guarantees
  the book is **never crossed**.
- **MARKET:** an infinitely-aggressive limit (±∞ sentinel price) → reuses the same
  walk; the only difference is it **never rests** the remainder.
- **IOC:** a limit that refuses to rest — match what's available, cancel the rest.
- **FOK:** a non-mutating dry-run (`can_fully_fill`) sums crossable quantity
  best-first; only if it covers the full size do we execute (as IOC). Safe without
  a lock *because* the core is single-threaded.
- **MODIFY:** cancel + re-submit → **forfeits time priority** (re-enters at the
  back), so you can't amend your way to the front of the queue.

## 7. Deliberate simplifications (and how I'd extend them)

- **Unique order ids** are assumed (caller's responsibility), as on real venues.
- **`Trade.sequence` is currently 0** — a global event-sequence counter is the
  natural next step (stamps a total order on all executions).
- **Convenience `submit_*` returns `std::vector<Trade>`** — fine for callers, but
  the hot path uses the `submit_limit(order, out&)` overload to avoid the per-call
  allocation (done in Phase 3 — see §8).
- **Levels: started as `std::map` (O(log L)), now a ticked array (O(1))** — see §8.
  The map remains the right choice for an unbounded / sparse price space.
- **Self-trade prevention, fees, multiple symbols** — out of scope; each is an
  additive layer on this core.

## 8. Performance (Phase 3) — measure first, then optimize

Started from a correct `std::map` + `std::list` engine and optimized against a
baseline. Single thread, 1M limit orders in a bounded tick band, GCC 16.1 `-O3`.
Each row is an independent, reproducible before/after:

| Stage | Throughput | p99 | p999 |
|---|---:|---:|---:|
| Baseline (`std::map` + `std::list`)   | 4.53 M/s      | 800 ns | 2.0 µs |
| + arena pool & intrusive list         | 5.57 M/s      | 700 ns | 1.9 µs |
| + trade-buffer reuse (out-param)      | 9.53 M/s      | 400 ns | 0.9 µs |
| + ticked-array book (O(1) levels)     | **12.99 M/s** | 400 ns | 1.0 µs |

Why each helped:
- **Arena pool + intrusive list** — one `malloc`/`free` per resting order
  vanishes; the hot path is allocation-free and recycled nodes stay cache-warm.
  (The O(1) cancel handle becomes an `OrderNode*` instead of a list iterator.)
- **Trade-buffer reuse** — the biggest single win. Returning `vector<Trade>` per
  call meant ~1M allocations; an out-parameter buffer reuses one block.
- **Ticked array** — O(log L)→O(1) level access, but with L≈201 the real win is
  cache locality: walking a contiguous array beats pointer-chasing a red-black
  tree. Caveat: it relies on a *bounded* band; a sparse/unbounded price space
  favours the map.

Measurement honesty: throughput is timed as one batch; per-op latency uses
`steady_clock` (~100 ns resolution floor → p50 is resolution-limited); the
multi-ms `max` is a Windows scheduler quantum, so we quote percentiles, not max.
