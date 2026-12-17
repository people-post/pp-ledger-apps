# Releasing

The apps release from `main` by tag: `.github/workflows/release.yml` builds the packages and publishes them on
GitHub. Release owner: Hongwei.

## Process

1. **Open a release issue** (*New issue → Release*): its checklist is the one below.
2. **Candidate:** tag `vX.Y.Z-rc.N` on `main` (`git tag -a v0.2.0-rc.1 -m "pp-ledger-apps 0.2.0 rc.1"`, push it). It
   publishes the packages as a GitHub **prerelease**, named `X.Y.Z-rc.N` (inside, the .debs' version is `X.Y.Z~rc.N`,
   which sorts below `X.Y.Z`).
3. **Test the candidate** (the issue's list). A fix lands on main and gets the next candidate.
4. **Release:** tag `vX.Y.Z` on **the candidate's commit**. The workflow's guard refuses a release tag that is not on
   a candidate's commit, and one whose pp-ledger or pp-node pins are not library tags, `lib-vX.Y.Z` (pp-ledger
   [RL013](https://github.com/people-post/pp-ledger/blob/main/projects/release/DECISIONS.md#rl013--the-library-has-its-own-tags-lib-vxyz-consumers-pin-those),
   amended 2026-12-17: a library tag is the library's release; the apps' own candidates test what they ship).
5. **Tell the key holders** what changed for them (a file format, a fingerprint, a step), with the release's link.

The release issue's checklist:

- [ ] CI green on the candidate's commit (Linux, macOS: every test, the UI smoke, the chain smoke)
- [ ] pp-ledger and pp-node pins are library tags, lib-vX.Y.Z (the guard checks it at the release)
- [ ] The packages install and start: the .debs on Ubuntu 24.04, an AppImage, the disk images on macOS
- [ ] By hand on a fresh vault: make a key, save its key card, add a card, sign and merge an operation
- [ ] What changed for key holders written (formats, fingerprints, steps), for the release's notes
- [ ] Go / no-go recorded, then `vX.Y.Z` tagged on the candidate's commit

## Packages

| Package | Built on |
|---------|----------|
| `pp-ledger-signer_<v>_amd64.deb`: the Signer and the shared assets, under `/usr` | ubuntu-24.04: needs glibc 2.38+ (the C++ runtime is linked in) |
| `pp-ledger-system_<v>_amd64.deb`: Genesis, Admin, Reserve, Registrar, Fees; depends on `pp-ledger-signer` | Same |
| `pp-ledger-token_<v>_amd64.deb`: the Token app; depends on `pp-ledger-signer` | Same |
| `pp-ledger-wallet_<v>_amd64.deb`: the Wallet, standing alone (its own copy of the assets) | Same |
| `PP_Ledger_<App>-<v>-x86_64.AppImage`, one per app | ubuntu-24.04 (`scripts/linux_appimages.sh`) |
| `pp-ledger-system-<v>-macos-arm64.dmg`: the Signer and the five system apps | macos-15: Apple silicon, macOS 14+ (`CMAKE_OSX_DEPLOYMENT_TARGET` 14.0; `scripts/macos_dmg.sh`) |
| `pp-ledger-token-<v>-macos-arm64.dmg`: the Signer and the Token app | Same |
| `pp-ledger-wallet-<v>-macos-arm64.dmg`: the Wallet alone | Same |
| `SHA256SUMS`: every file's SHA-256 | The publish job |

Release builds set `PP_APPS_RELEASE`: no path of the build machine goes into the binaries, so they can
be rebuilt and compared ([REPRODUCIBLE.md](REPRODUCIBLE.md)).

The sets are CMake install components (`cmake/AppsPackaging.cmake`: `signer`, `system`, `token`, `wallet`;
each app names its own in `pp_apps_app`).

A pull request touching packaging builds them too, without publishing.

## macOS signing

The bundles are signed (Developer ID, hardened runtime) and the disk image notarized and stapled
when the repository's Actions secrets are set:

| Secret | What |
|--------|------|
| `APPLE_CERTIFICATE_BASE64` | The Developer ID Application certificate, `.p12`, base64 |
| `APPLE_CERTIFICATE_PASSWORD` | Its export password |
| `APPLE_SIGNING_IDENTITY` | `Developer ID Application: <Org> (<TEAMID>)` |
| `APPLE_TEAM_ID` | The team id |
| `APPLE_NOTARY_KEY_ID`, `APPLE_NOTARY_ISSUER_ID` | The App Store Connect API key for notarization |
| `APPLE_NOTARY_P8_BASE64` | That key's `.p8`, base64 |

Without them the apps are unsigned (macOS asks before opening them). The same certificate and key
as pp-browser's serve: bundle ids are `dev.pp-ledger-apps.<app>`. Local signing:
`packaging/macos/signing.env.example`, `scripts/macos_sign_and_notarize.sh`.

## Icons

`scripts/make_icons.py` draws `assets/icons/<app>.png` (no imaging library needed); the PNGs are
committed.
