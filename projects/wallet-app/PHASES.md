# Wallet app — phases

Ordering only; status lives in [CURRENT_STATE.md](CURRENT_STATE.md). Design: [DESIGN.md](DESIGN.md).

- [x] **wl0** Design: the promises, threats, verified reads, evacuation, keys in and out (this folder)
- [x] **wl1** pp-ledger: `ACCOUNT_PROOF`; client verification — authority proof, signed tip, block, account proof
- [x] **wl2** A verified read-only wallet: the network card and pinned genesis hash, several nodes, accounts verified
- [x] **wl3** Send and receive: single- and multi-signature accounts
- [x] **wl4** Evacuate: replace keys, or a new account with everything moved; verified after
- [x] **wl5** Keys in and out: the key-backup contract (pp-ledger), import and export; offline signing
- [x] **wl6** Packages: its own, Linux and macOS; reproducible builds, checksums; the repository public
- [x] **wl7** Account recovery (pp-ledger's): name the set; as a set, announce, withdraw, change; the frozen account shown; the token app's issuer too
- [x] **wl8** Domains: symbols shown and accounts found by domain, proven (WL011)
- [x] **wl9** Pay a request: a pasted `pp-pay-v1:` request (pp-specs `contracts/relay/PAYMENT.md`) paid on the pinned network (WL012)
- [ ] **wl10** Open an account for someone: a user account for their key card, funded from yours (WL013)
