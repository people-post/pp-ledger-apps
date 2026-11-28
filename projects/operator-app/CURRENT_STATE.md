# Current state — operator app

| Capability | Status | Notes |
|------------|--------|-------|
| Design (op0) | Proposed | [DESIGN.md](DESIGN.md): services of three kinds (relay, node, ledger relay), each with its own operator set and certificates; the same six screens for every kind; the certificate operation file; OP001–OP007 |
| op1 (the codec) | In progress | The codec is pp-cpp-core's (pp-browser's capabilities repository, OP008): pinned in `cmake/PpPins.cmake` (v0.1.2), net's `pp_lib_net` built here with people and base (`cmake/PpCore.cmake`); `src/operator/tests` reads pp-specs' relay certificate vectors through it, every case with its verdict and outcome. Next in op1: the certificate operation file and the signing log in `apps_core` |
| Everything else (op2–op6) | Not started | The relay kind first, after op1. Release 1's staging and prod relay ceremonies use pp-relay-apis' `relay-operator.mjs`, not this app |

**Waiting on others:**
- pp-browser: the node certificate's format (with its signed node records, N031), after its release 1. (The relay
  certificate code is in pp-cpp-core since 2026-11-28, OP008.)
- pp-ledger: the ledger relay certificate's format, and `pp-relay operator request` / `install`.

**Open (defaults until decided):**
- The app's name: `pp-ledger-operator` ("PP Operator"), in the `system` package.
- Node and ledger relay certificates: the relay certificate's envelope, each kind under its own signing domain (OP007).
- Expiry for nodes and ledger relays: 90 days, with the Services list warning from 14 days before; relays keep release
  1's "none".
