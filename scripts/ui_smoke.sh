#!/usr/bin/env bash
# UI smoke (development builds, PP_APPS_DEV_HOOKS=ON): drive pp-ledger-signer under a virtual X
# display — create a vault and a key; unlock a fixture vault, sign its transfer, merge a copy signed
# apart, sign its genesis plan, list kept operations it cannot read, lock when left alone — and check
# the results; then drop files on the Wallet's Network page with no card pinned (no chain needed).
# Usage: ui_smoke.sh <build dir> [<output dir>]
set -euo pipefail
build=$(cd "$1" && pwd)
out=${2:-$(mktemp -d)}
mkdir -p "$out"
signer="$build/src/apps/signer/pp-ledger-signer"
fixture="$build/src/apps/devfixture/pp-ledger-devfixture"
wallet="$build/src/apps/wallet/pp-ledger-wallet"
here=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)

run() { # <home> <script> [args...]; the app run is pp-ledger-signer unless app= names another
  local home=$1 script=$2
  shift 2
  sed -e "s|@OUT@|$out|g" -e "s|@FIXTURE@|$out/fixture|g" -e "s|@KIM_FP@|${kimFingerprint:-}|g" "$script" >"$out/$(basename "$script")"
  PP_LEDGER_APPS_HOME="$home" timeout 180 xvfb-run -a -s "-screen 0 1280x900x24" \
    "${app:-$signer}" --script "$out/$(basename "$script")" "$@"
}

# 1. A first run: the vault (real Argon2id limits) and a key appear.
rm -rf "$out/fresh" && mkdir -p "$out/fresh"
run "$out/fresh" "$here/tests/ui/create.script"
test -f "$out/fresh/vault/vault.bin" || { echo "FAIL: no vault created"; exit 1; }
test "$(ls "$out/fresh/vault/keys" | wc -l)" -eq 1 || { echo "FAIL: no key made"; exit 1; }

# 1b. In Chinese: the kept language is read at start, and bound text never passes through the catalog.
rm -rf "$out/chinese" && mkdir -p "$out/chinese"
printf '{"language": "zh-Hans"}' >"$out/chinese/settings.json"
run "$out/chinese" "$here/tests/ui/language.script"

# 2. Signing: the signed copy exported carries the fixture's signature and ours.
rm -rf "$out/fixture"
"$fixture" "$out/fixture" "fixture passphrase" >/dev/null
run "$out/fixture" "$here/tests/ui/sign.script" "$out/fixture/transfer.json"
"$fixture" verify "$out/transfer.signed.json" 2 || { echo "FAIL: the signed copy is not 2 of 2"; exit 1; }

# 3. Merging: the vault kept our signature from step 2, so Alice's file opens with both; Bob's copy added makes all
# three.
run "$out/fixture" "$here/tests/ui/merge.script" "$out/fixture/transfer.json"
"$fixture" verify "$out/transfer.merged.json" 3 || { echo "FAIL: the merged copy does not carry all three signatures"; exit 1; }

# 4. A genesis plan: our admin key signs every record of block 0 (Alice's signature plus ours).
run "$out/fixture" "$here/tests/ui/genesis.script" "$out/fixture/genesis.json"
"$fixture" verify "$out/genesis.signed.json" 2 || { echo "FAIL: the signed genesis is not 2 of 2"; exit 1; }

# 5. Kept operations the app cannot read: a damaged one is listed with Remove, a newer app's one with no button.
"$fixture" kept-unreadable "$out/fixture" "fixture passphrase"
run "$out/fixture" "$here/tests/ui/unreadable.script" ||
  { echo "FAIL: the unreadable kept operations were not listed as they should be"; exit 1; }

# 6. Left alone, the app locks the vault (the idle timeout shortened for the run).
PP_APPS_DEV_IDLE_SECONDS=2 run "$out/fixture" "$here/tests/ui/lock.script" ||
  { echo "FAIL: the app did not lock itself"; exit 1; }

# 7. A key card: previewed (signed by its key, its fingerprint), then added to the people; its fingerprint copied.
rm -f "$out/kim.key" "$out/kim.pub" "$out/kim.ppcard"
"$fixture" keygen "$out/kim"
"$fixture" card-file owner "Kim" "$out/kim.key" "$out/kim.ppcard"
kimFingerprint=$("$fixture" fingerprint "$out/kim.pub")
run "$out/fixture" "$here/tests/ui/key-card.script" ||
  { echo "FAIL: the key card was not previewed and added"; exit 1; }
# 8. A key card dropped on the window is previewed like a chosen one; other drops are refused with a reason.
run "$out/fixture" "$here/tests/ui/drop.script" ||
  { echo "FAIL: the dropped files were not handled"; exit 1; }
# 9. The wallet with no network pinned (no chain needed): drops that are not a network card are refused on its
# Network page.
rm -rf "$out/wallet-home" && cp -r "$out/fixture" "$out/wallet-home"
app="$wallet" run "$out/wallet-home" "$here/tests/ui/network-drop.script" ||
  { echo "FAIL: the Network page did not refuse the drops"; exit 1; }
echo "UI smoke passed (screenshots in $out)"
