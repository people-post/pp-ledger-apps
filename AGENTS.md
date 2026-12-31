# Agent guide for pp-ledger-apps

Read the [common agent guide](https://github.com/people-post/pp-specs/blob/main/agents/COMMON.md) first. This file adds
what is specific to this repository.

## What this repository is

Desktop apps (Linux and macOS) for the people who hold a pp-ledger chain's keys: the Signer, the role apps (genesis,
admin, reserve, registrar, fees, token) and the Wallet, everyone's last resort, which proves accounts from a pinned
network and believes no node. They are for non-technical people: every step is a form or a file. The chain's rules,
formats and client are pp-ledger's; this repository builds screens and workflows on them.

## What it builds on

Pinned in `cmake/PpPins.cmake`, its one list:

- **pp-ledger** (a `lib-v*` tag): the operation file, the client and the chain's rules (`pp::ledger`).
- **pp-cpp-ui:** the GUI (SDL3, OpenGL, RML views).
- **pp-cpp-common** and **pp-cpp-crypto:** the runtime, JSON, ML-DSA, sodium.
- **pp-cpp-core:** the card and the relay certificate codec; it brings **pp-cpp-mesh-types** (the mesh's vocabulary) for its people module. **pp-cpp-amp** carries pp-ledger's client.
- **pp-specs** (frozen vectors) and **pp-cpp-third-party** (googletest for the tests; zlib for pp-cpp-core's curl).

`-DPP_LEDGER_SOURCE_DIR=…` (each pin likewise) or `-DPP_SIBLINGS_DIR=..` builds against checkouts; never in a release.

## Docs

- [README.md](README.md): the apps, the build, the source folders and what each holds.
- [docs/README.md](docs/README.md): docs for people (key holders' guides, the roles, the network card, releases).
- [projects/README.md](projects/README.md): one project per app, each with its status in `CURRENT_STATE.md`.
- Read first: [projects/admin-apps/DESIGN.md](projects/admin-apps/DESIGN.md) (how the apps are built and why), the
  guide for the app you change (`docs/guides/`), and [docs/RELEASE.md](docs/RELEASE.md) before touching packaging.

## Build, test and checks

```bash
cmake -S . -B build -DPP_APPS_DEV_HOOKS=ON && cmake --build build -j && ctest --test-dir build --output-on-failure
```

On Linux the build needs X11 and OpenGL headers (the list is in the README). Tests live in `src/<library>/tests` and
`tests/ui`; with `PP_APPS_DEV_HOOKS=ON` and `xvfb-run` present, ctest also drives the Signer and the Wallet's Network page
(`scripts/ui_smoke.sh`).
Against a built pp-ledger checkout, `scripts/chain_smoke.sh <build> <pp-ledger>` runs the role apps' operations on its
local smoke network, and `scripts/genesis_smoke.sh` runs the offline genesis ceremony.

Before a pull request, the checks CI runs (`.github/workflows/build.yml`): `scripts/check_release_pins.sh`,
`scripts/check_common_cmake_copies.sh`, `python3 scripts/check_third_party_notices.py` (pp-cpp-common's, copied
unchanged: `THIRD_PARTY_NOTICES.md` in step with `UPSTREAM.json`) and `python3 scripts/check_palette.py` (every colour
in the views and styles comes from the palette at the top of `assets/themes/apps.rcss`). CI then builds Release with
the dev hooks and runs ctest on Linux and macOS.
Docs alone build nothing; a draft, or a change no platform build reads (the smoke and packaging scripts), builds Linux
only, so leave the draft before trusting macOS. The one required check is `required`.

## Rules here

- **An app task has a shell path too.** Whatever an app lets a key holder do, an operator can also do with
  `pp-client` in pp-ledger. A task that has no such path is added to pp-ledger first.
- **pp-ledger's rules, not copies.** Operations are built and checked by pp-ledger's code (`AdminOperations`,
  `TokenOperations`, `FeeOperations` call into it). A rule the apps need is added there and pinned here.
- **The libraries are layered:** `src/core` has no network code; `src/net` is the only link to a node; `src/ui` is the
  window host and shared screens; `src/online` is what role apps add; each app is a folder under `src/apps`.
- **A real vault is never touched by a test or an experiment.** The vault is under `~/.pp-ledger-apps` (Linux) or
  `~/Library/Application Support/pp-ledger-apps` (macOS); set `PP_LEDGER_APPS_HOME` to work elsewhere. Vault and
  shared files are written atomically (`AtomicFile`).
- **Dev hooks never ship.** `PP_APPS_DEV_HOOKS` (the fixture tool, scripted runs, unattended unlock) is for
  development and CI only; `PP_APPS_RELEASE` builds reproducible binaries ([REPRODUCIBLE.md](docs/REPRODUCIBLE.md)).
- **Warnings are errors,** and macOS's Apple clang refuses things GCC accepts (an unused private field). Only a local
  build with an older compiler's false positives (GCC 12) may set `-DPP_APPS_WARNINGS_AS_ERRORS=OFF`.
- **Release pins:** pp-ledger and pp-node are pinned by library tags (`lib-vX.Y.Z`), on `main` and release branches
  alike; never a candidate, dev tag, branch or commit on a release branch. `check_release_pins.sh` enforces it. Releases are tagged on `main` by the maintainers ([RELEASE.md](docs/RELEASE.md)).

## Common tasks

| Task | Where to look |
|------|---------------|
| Change a screen | `assets/` (RML views, RCSS theme), `src/ui/` or `src/online/`, the app's folder in `src/apps/` |
| Change how an operation is made | `src/net/*Operations`, and pp-ledger if the rule is the chain's |
| Change the vault, key cards or fee rounds | `src/core/` and its tests |
| Add an app | `src/apps/`, a project in `projects/`, a guide in `docs/guides/` |
| Script a UI check | `scripts/ui_smoke.sh` (`--script` with the dev hooks) |
| Move a pin | `cmake/PpPins.cmake` |
| Add a font, icon or other third-party file | `UPSTREAM.json` and `THIRD_PARTY_NOTICES.md` in the same pull request |
| Package or release | `packaging/`, `scripts/linux_appimages.sh`, `scripts/macos_dmg.sh`, [docs/RELEASE.md](docs/RELEASE.md) |
