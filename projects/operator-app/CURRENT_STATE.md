# Current state — operator app

| Capability | Status | Notes |
|------------|--------|-------|
| Design (op0) | Accepted (Hongwei, 2026-11-28) | [DESIGN.md](DESIGN.md): services of three kinds (relay, node, ledger relay), each with its own operator set and certificates; the same six screens for every kind; the certificate operation file; OP001–OP007 |
| op1 (the codec, the file, the log) | In review | The codec is pp-cpp-core's (pp-browser's capabilities repository, OP008), pinned in `cmake/PpPins.cmake`: net's `pp_lib_net_certificate`, which links no network code, built here with people and base (`cmake/PpCore.cmake`); `src/operator/tests` reads pp-specs' relay certificate vectors through it. `apps_core`: `CertificateOperation` (the file, OP002: made from a body, reviewed from its bytes, signed from the vault, merged, combined into a certificate read as its readers read it, shared as a `.ppcert` file, pp-specs contracts/sharing/FILES.md) and `SigningLog` (OP005, a vault file), with the key role `Operator`; tested with the vectors' bodies and operator seeds, a set change included. The Signer's AD005 is checked by the build (`pp_assert_network_free`). Left in op1: a test against `relay-operator.mjs`' output (pp-relay-apis) |
| Everything else (op2–op6) | Not started | The relay kind first, after op1, with version 2 and pp-node's request and install files (OP009). Release 1's staging and prod relay ceremonies use pp-relay-apis' `relay-operator.mjs`, not this app; a pp-node-plus relay's operator can use `pp-node operator` (pp-node NR012) meanwhile |

**Waiting on others:**
- pp-browser: the node certificate's format (with its signed node records, N031), after its release 1. (The relay
  certificate code is in pp-cpp-core since 2026-11-28, OP008.)
- pp-ledger: the ledger relay certificate's format, and `pp-relay operator request` / `install`.

**Open (defaults until decided):**
- The app's name: `pp-ledger-operator` ("PP Operator"), in the `system` package.
- Node and ledger relay certificates: the relay certificate's envelope, each kind under its own signing domain (OP007).
- Expiry for nodes and ledger relays: 90 days, with the Services list warning from 14 days before; relays keep release
  1's "none".
