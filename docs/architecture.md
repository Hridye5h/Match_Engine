# Architecture

```mermaid
flowchart LR
    subgraph feed["Feed thread (producer)"]
        SRC["order file / generator"] --> PARSE["protocol parser"]
    end

    PARSE -->|orders| RING["lock-free SPSC ring"]

    subgraph match["Matching thread (single-threaded, deterministic)"]
        ENGINE["OrderBook"]
        IDX["order_id index<br/>O(1) cancel"]
        BIDS["bids: ticked array<br/>+ best-bid index"]
        ASKS["asks: ticked array<br/>+ best-ask index"]
        LVL["PriceLevel<br/>intrusive FIFO list"]
        POOL["OrderPool<br/>object pool"]

        ENGINE --- IDX
        ENGINE --> BIDS
        ENGINE --> ASKS
        BIDS --> LVL
        ASKS --> LVL
        LVL --> POOL
    end

    RING -->|orders| ENGINE
    ENGINE -->|trades| TRADES["trades"]
    ENGINE -->|BBO / depth / snapshot| QUERIES["queries"]
    STRAT["backtester + strategy"] -. observes .-> ENGINE
```

## Components

| Box | File | What it is |
|-----|------|------------|
| protocol parser | `src/OrderProtocol.cpp` | parses `LIMIT/MARKET/CANCEL/MODIFY` text into commands; `replay()` is the file feed handler |
| lock-free SPSC ring | `include/matchengine/SpscRing.hpp` | bounded single-producer/single-consumer queue (acquire/release ordering, cache-line padded) |
| OrderBook | `include/matchengine/OrderBook.hpp` | the two-sided matching core |
| ticked arrays | *(in `OrderBook`)* | flat `vector<PriceLevel>` per side, indexed by tick; best bid/ask tracked as running indices → **O(1) BBO** |
| PriceLevel | `include/matchengine/PriceLevel.hpp` | intrusive FIFO list of resting orders at one price (the "time" in price-time priority) |
| OrderPool | `include/matchengine/OrderPool.hpp` | object pool for order nodes — **zero per-order heap allocation** |
| order_id index | *(in `OrderBook`)* | `unordered_map<OrderId, node>` → **O(1) cancel / modify** |
| backtester | `include/matchengine/Backtest.hpp` | replays a market, runs a strategy via a `Router`, tracks mark-to-market P&L |

## Key properties

- **Single-threaded, deterministic matching.** The feed thread only produces; the
  SPSC ring hands orders to the one matching thread. Matching is never
  parallelized (that would break determinism); real venues shard *across* symbols
  and stay single-threaded *within* a book.
- **Integer-tick prices**, sequence-numberable events — exact and replayable.
- **Never-crossed invariant:** matching always runs before resting, so a resting
  remainder is, by construction, worse than every remaining opposite level.

See [`design-decisions.md`](design-decisions.md) for the reasoning and the Phase 3
performance ledger.
