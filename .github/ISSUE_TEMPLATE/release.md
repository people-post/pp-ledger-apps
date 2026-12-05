---
name: Release
about: Release pp-ledger-apps X.Y.Z (docs/RELEASE.md § Process)
title: "Release pp-ledger-apps X.Y.Z"
---

- **Version:** X.Y.Z · **Candidates:** `vX.Y.Z-rc.N` on `main` · **Release owner:** @yhw1630
- **Go / no-go:** pending <!-- go or no-go, the date, who decided, why -->

### Candidate
- [ ] `vX.Y.Z-rc.N` tagged on `main`; its prerelease exists
- [ ] CI green on the candidate's commit (Linux, macOS: every test, the UI smoke, the chain smoke)
- [ ] pp-ledger and pp-node pins are library tags a release of theirs contains (the guard checks it at the release)

### Test
- [ ] The packages install and start: the .debs on Ubuntu 24.04, an AppImage, the disk images on macOS
- [ ] By hand on a fresh vault: make a key, save its key card, add a card, sign and merge an operation
- [ ] What changed for key holders written (formats, fingerprints, steps), for the release's notes

### Release
- [ ] Go recorded above
- [ ] `vX.Y.Z` tagged on the candidate's commit; the release's notes say what changed for key holders
- [ ] Key holders told, with the release's link
