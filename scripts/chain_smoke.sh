#!/usr/bin/env bash
# Chain smoke (development builds, PP_APPS_DEV_HOOKS=ON): drive the role apps against pp-ledger's
# local smoke network and check the chain after —
#   pp-ledger-reserve: the network pinned from the card and a node besides the card's added, checked back to
#   block 0; a reserve → registrar transfer (the registrar's balance);
#   pp-ledger-admin: a config update raising the mint cap (the config in force), a mint to the
#   reserve (the reserve's balance), a rotation of the admin set (2 of 4);
#   pp-ledger-registrar: an issued account for an owner key, with its domain, funded by the registrar;
#   pp-ledger-token: that account as a token issuer — issues to the registrar (both balances of its
#   token), replaces its signers (2 of 2), sends native tokens signed by both (the registrar's balance);
#   pp-ledger-fees: the first fee round — the period from the chain, a relay paid to that account,
#   the payouts as one batch from the fee account, signed 3 of 3 (balances, the round file, the mark);
#   pp-ledger-wallet: the network pinned from a card, accounts (one added by its domain) proven back to block 0's hash, their symbols shown, a send to REG,
#   a payment request (pp-pay-v1:) to the registrar paid, its reference the transfer's meta; an account
#   given a recovery set, its recovery announced from a second wallet holding the set (the account shown
#   frozen), and withdrawn by the set; a user account opened and funded for a friend's key card, which the
#   friend's wallet finds theirs (an unopened number absent, the owner's account someone else's); every account a
#   wallet proves checked against the wallet's own rule (WL015): the owner's two-key account asked about and kept,
#   and asked again once its recovery set is named; the friend's account passing, asked about once the friend names
#   a set and kept, and in a new wallet with the friend's key asked about and removed from its list;
#   pp-ledger-genesis: a recovery announcing a new admin set (the authority's pending recovery) — last,
#   as it freezes the admin set until it applies.
# Every app pins the network from one card (block 0's hash) and builds only from what it checks back to it.
# Each made from the chain, signed with the smoke keys (3 of 3), submitted, seen in a block.
# Amounts are typed in the token's units (6 decimals) and checked on chain in base units.
# Usage: chain_smoke.sh <build dir> <pp-ledger checkout, built with its apps> [<output dir>]
set -euo pipefail
build=$(cd "$1" && pwd)
ledger=$(cd "$2" && pwd)
out=${3:-$(mktemp -d)}
here=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
client="$ledger/build/app/pp-client"
smoke="$ledger/build/test-smoke"
amount=$((50000 + RANDOM))
mkdir -p "$out"

"$ledger/scripts/test/pp_ledger_network.sh" stop >/dev/null 2>&1 || true
"$ledger/scripts/test/pp_ledger_network.sh" up >"$out/network.log" 2>&1 || { echo "FAIL: network up"; exit 1; }
trap '"$ledger/scripts/test/pp_ledger_network.sh" stop >/dev/null 2>&1 || true' EXIT
node=$(cat "$smoke/relay/listen.multiaddr")
second=$(cat "$smoke/multiaddrs/beacon") # a node not on the card, added on the Reserve's Network page

balance() { # account $1's native balance
  "$client" -b --host "$node" account "$1" 2>/dev/null | tr -d ' \n' | sed -n 's/.*"mBalances":{"0":\(-\{0,1\}[0-9]*\).*/\1/p'
}
units() { # base units $1 as typed in a token's units: every token has 6 decimals today (AD011)
  local whole=$(($1 / 1000000)) fraction
  fraction=$(printf "%06d" $(($1 % 1000000)) | sed 's/0*$//')
  echo "$whole${fraction:+.$fraction}"
}
run_app() { # <app> <home> <script>: amounts typed in units, every check after in base units
  local app=$1 home=$2 script=$3
  sed -e "s|@OUT@|$out|g" -e "s|@NODE@|$node|g" -e "s|@SECOND@|$second|g" -e "s|@AMOUNT@|$(units "$amount")|g" \
    -e "s|@MINT@|$(units "$mint")|g" -e "s|@CAP@|$(units "$cap")|g" \
    -e "s|@ACCOUNT@|$account|g" -e "s|@FUND@|$(units "$fund")|g" -e "s|@ISSUE@|$(units "$issue")|g" -e "s|@SEND@|$(units "$send")|g" \
    -e "s|@DOMAIN@|$domain|g" -e "s|@PAYREQ@|$payRequest|g" -e "s|@DOMAIN_LC@|${domain,,}|g" -e "s|@NETWORK@|${networkId:-}|g" -e "s|@FRIEND@|${friend:-}|g" \
    -e "s|@MINE@|${mine:-}|g" -e "s|@OWNER_FP@|${ownerFp:-}|g" "$here/tests/ui/$script" >"$out/$script"
  PP_LEDGER_APPS_HOME="$home" timeout 300 xvfb-run -a -s "-screen 0 1280x900x24" \
    "$build/src/apps/$app/pp-ledger-$app" --script "$out/$script" >"$out/$app.log" 2>&1 ||
    { grep -a "script:" "$out/$app.log"; echo "FAIL: the $app app run"; exit 1; }
}
mint=$((5000 + RANDOM))
account=$(((1 << 20) + 1000 + RANDOM))
domain=$(n=$account; letters=ABCDEFGHIJKLMNOPQRSTUVWXYZ; out=""; for _ in 1 2 3 4; do out="${letters:$((n % 26)):1}$out"; n=$((n / 26)); done; echo "S$out")
fund=$((20000 + RANDOM % 900))
issue=$((1000 + RANDOM))
send=$((10 + RANDOM % 90))
cap=$((700000 + RANDOM))
payRequest="" # the wallet's payment request (6.)

# The network card every app checks from: block 0's hash and the network id, the smoke's node.
genesisHash=$("$client" -b --host "$node" block 0 2>/dev/null | tr -d ' \n' | sed -n 's/^{"hash":"0x\([0-9a-f]*\)".*/\1/p')
networkId=$("$client" -b --host "$node" status 2>/dev/null | tr -d ' \n' | sed -n 's/.*"networkId":"\([^"]*\)".*/\1/p')
test -n "$genesisHash" && test -n "$networkId" || { echo "FAIL: cannot read block 0's hash or the network id"; exit 1; }
cat >"$out/network-card.json" <<CARD
{"format": "pp-ledger-network-card", "version": 1, "networkId": "$networkId", "genesisHash": "$genesisHash",
 "nodes": ["$node"], "notes": "the chain smoke"}
CARD

# 1. Reserve: a transfer to the registrar.
before=$(balance 2)

rm -rf "$out/home"
"$build/src/apps/devfixture/pp-ledger-devfixture" import "$out/home" "reserve passphrase" reserve \
  "$smoke/keys/reserve1.key" "$smoke/keys/reserve2.key" "$smoke/keys/reserve3.key"
run_app reserve "$out/home" reserve-chain.script
after=$(balance 2)
test "$after" -eq $((before + amount)) || { echo "FAIL: registrar balance $before → $after, expected +$amount"; exit 1; }
echo "✓ Reserve: the registrar received $amount"

# 2. Admin: a config update raising the mint cap, then a mint.
reserveBefore=$(balance 1)
rm -rf "$out/admin-home" "$out/admin-new".*
"$client" keygen -o "$out/admin-new" >/dev/null # the fourth admin of the rotation
"$build/src/apps/devfixture/pp-ledger-devfixture" import "$out/admin-home" "admin passphrase" admin \
  "$smoke/keys/genesis1.key" "$smoke/keys/genesis2.key" "$smoke/keys/genesis3.key" "$out/admin-new.key"
run_app admin "$out/admin-home" admin-chain.script
reserveAfter=$(balance 1)
test "$reserveAfter" -eq $((reserveBefore + mint)) ||
  { echo "FAIL: reserve balance $reserveBefore → $reserveAfter, expected +$mint"; exit 1; }
"$client" -b --host "$node" config 2>/dev/null | grep -q "^Config in force:.*maxIssuancePerEpoch: $cap," ||
  { echo "FAIL: the config in force does not carry maxIssuancePerEpoch $cap"; exit 1; }
echo "✓ Admin: the mint cap is $cap"
echo "✓ Admin: minted $mint to the reserve"
"$client" -b --host "$node" config 2>/dev/null | grep -q "^Admin keys: 2 of 4:" ||
  { echo "FAIL: the admin set is not 2 of 4"; exit 1; }
echo "✓ Admin: the admin set is 2 of 4"

# 3. Registrar: an issued account for an owner, funded by the registrar.
rm -rf "$out/registrar-home" "$out/owner".*
"$client" keygen -o "$out/owner" >/dev/null
"$build/src/apps/devfixture/pp-ledger-devfixture" import "$out/registrar-home" "registrar passphrase" registrar \
  "$smoke/keys/registrar1.key" "$smoke/keys/registrar2.key" "$smoke/keys/registrar3.key"
run_app registrar "$out/registrar-home" registrar-chain.script
# Renewals take their fee (a few units on the smoke chain) from it from then on.
held=$(balance "$account")
test -n "$held" && test "$held" -le "$fund" && test "$held" -gt $((fund - 100)) ||
  { echo "FAIL: account $account holds ${held:-nothing}, expected $fund less renewals"; exit 1; }
"$client" -b --host "$node" account "$account" 2>/dev/null | tr -d ' \n' | grep -qi "$(tr -d ' \n' <"$out/owner.pub")" ||
  { echo "FAIL: account $account is not the owner's key"; exit 1; }
"$client" -b --host "$node" account "$account" 2>/dev/null | tr -d ' \n' | grep -q "\"domain\":\"$domain\"" ||
  { echo "FAIL: account $account does not have its domain $domain"; exit 1; }
echo "✓ Registrar: account $account ($domain) created for the owner's key, holding $held of $fund"

# 4. Token: the new account issues its token, replaces its signers, sends from them both.
rm -rf "$out/token-home" "$out/owner2".*
"$client" keygen -o "$out/owner2" >/dev/null
"$build/src/apps/devfixture/pp-ledger-devfixture" import "$out/token-home" "token passphrase" owner \
  "$out/owner.key" "$out/owner2.key"
registrarBefore=$(balance 2)
run_app token "$out/token-home" token-chain.script
account_json() { "$client" -b --host "$node" account "$1" 2>/dev/null | tr -d ' \n'; }
account_json 2 | grep -q "\"$account\":$issue[,}]" || { echo "FAIL: the registrar does not hold $issue of token $account"; exit 1; }
account_json "$account" | grep -q "\"$account\":-$issue[,}]" || { echo "FAIL: token $account's supply is not $issue"; exit 1; }
account_json "$account" | grep -q '"minSignatures":2' || { echo "FAIL: account $account is not 2 of 2"; exit 1; }
test "$(balance 2)" -eq $((registrarBefore + send)) ||
  { echo "FAIL: registrar balance $registrarBefore → $(balance 2), expected +$send"; exit 1; }
echo "✓ Token: account $account issued $issue to the registrar, is 2 of 2, sent $send signed by both"

# 5. Fees: the first round. The fee account is topped up from the reserve first (the smoke chain's fees
# are few), with pp-client's operation files.
op_flow() { # <name> <keys…> -- <op args…>: make, sign apart, merge, submit
  local name=$1 keys=() i=0 copies=()
  shift
  while [[ $1 != "--" ]]; do keys+=("$1"); shift; done
  shift
  rm -f "$out/$name".*
  "$client" -b --host "$node" op "$@" -o "$out/$name.json" >/dev/null || { echo "FAIL: op $1 ($name)"; exit 1; }
  for key in "${keys[@]}"; do
    i=$((i + 1))
    cp "$out/$name.json" "$out/$name.copy$i.json"
    "$client" op sign "$out/$name.copy$i.json" -k "$key" >/dev/null || { echo "FAIL: op sign ($name)"; exit 1; }
    copies+=("$out/$name.copy$i.json")
  done
  "$client" op merge "${copies[@]}" -o "$out/$name.signed.json" >/dev/null || { echo "FAIL: op merge ($name)"; exit 1; }
  "$client" -b --host "$node" op submit "$out/$name.signed.json" >/dev/null || { echo "FAIL: op submit ($name)"; exit 1; }
}
feeBefore=$(balance 3)
op_flow fee-top-up "$smoke/keys/reserve1.key" "$smoke/keys/reserve2.key" "$smoke/keys/reserve3.key" -- \
  transfer --from 1 --to 3 --amount 200000 -f 1
for _ in $(seq 60); do
  [[ "$(balance 3)" -ge $((feeBefore + 200000)) ]] && break
  sleep 1
done
[[ "$(balance 3)" -ge $((feeBefore + 200000)) ]] || { echo "FAIL: the fee account was not topped up"; exit 1; }
rm -rf "$out/fees-home"
"$build/src/apps/devfixture/pp-ledger-devfixture" import "$out/fees-home" "fees passphrase" fee \
  "$smoke/keys/fee1.key" "$smoke/keys/fee2.key" "$smoke/keys/fee3.key"
relayBefore=$(balance "$account")
feeBefore=$(balance 3)
run_app fees "$out/fees-home" fees-chain.script
test -f "$out/payouts.round.json" || { echo "FAIL: no round file beside the payouts"; exit 1; }
relayPaid=$(tr -d ' \n' <"$out/payouts.round.json" | grep -o "\"account\":$account,\"who\":\"relay-smoke\",\"amount\":[0-9]*" |
  sed 's/.*"amount"://')
test -n "$relayPaid" && test "$relayPaid" -gt 0 || { echo "FAIL: the round pays the relay nothing"; exit 1; }
relayAfter=$(balance "$account")
# The relay's account renews meanwhile (a fee or two on the smoke chain).
test "$relayAfter" -gt $((relayBefore + relayPaid - 10)) ||
  { echo "FAIL: relay account $account $relayBefore → $relayAfter, expected +$relayPaid"; exit 1; }
total=$(tr -d ' \n' <"$out/payouts.round.json" | sed -n 's/.*"total":\([0-9]*\),"fees".*/\1/p')
# Fees keep coming in meanwhile (a few units each on the smoke chain).
test "$(balance 3)" -le $((feeBefore - total + 1000)) ||
  { echo "FAIL: the fee account paid less than the round's $total"; exit 1; }
"$client" -b --host "$node" transactions 3 >"$out/fee-transactions.json" 2>&1 || true
grep -q "pp-fee-round/1 1 " "$out/fee-transactions.json" ||
  { echo "FAIL: the payouts do not carry the round's mark ($out/fee-transactions.json)"; exit 1; }
echo "✓ Fees: round 1 paid $total (the relay $relayPaid), one batch signed 3 of 3, each payout marked"

# 6. Wallet: the network pinned from the card (block 0's hash), accounts proven back to it.
rm -rf "$out/wallet-home"
"$build/src/apps/devfixture/pp-ledger-devfixture" import "$out/wallet-home" "wallet passphrase" owner \
  "$out/owner.key" "$out/owner2.key"
registrarBefore=$(balance 2)
# A payment request to the registrar (pp-specs contracts/relay/PAYMENT.md): 7, a fresh reference, an hour to pay it.
payReference=$(python3 -c 'import base64,os; print("pp-pay/1:" + base64.urlsafe_b64encode(os.urandom(16)).decode().rstrip("="))')
payRequest=$(python3 -c 'import base64,json,sys,time
print("pp-pay-v1:" + base64.urlsafe_b64encode(json.dumps({"network": sys.argv[1], "pay_to": "2", "amount": "7",
      "reference": sys.argv[2], "expires_at": int(time.time() * 1000) + 3600000}, separators=(",", ":")).encode()).decode().rstrip("="))' \
  "$networkId" "$payReference")
run_app wallet "$out/wallet-home" wallet-chain.script
echo "✓ Wallet: network $networkId pinned from its card; accounts $domain (by its domain) and 2 proven, their symbols shown; an absent one proven absent; the network id and account $account copied as they are"
test "$(balance 2)" -eq $((registrarBefore + 5 + 7)) ||
  { echo "FAIL: registrar balance $registrarBefore → $(balance 2), expected +5 and +7 from the wallet"; exit 1; }
echo "✓ Wallet: sent 5 from account $account to the registrar, typed as REG, signed with its two keys"
"$client" -b --host "$node" transactions 2 >"$out/paid-transactions.json" 2>&1 || true
grep -qF "$payReference" "$out/paid-transactions.json" ||
  { echo "FAIL: no transfer to the registrar carries the request's reference ($out/paid-transactions.json)"; exit 1; }
echo "✓ Wallet: paid a pasted request — 7 to the registrar, the request's reference its meta; pasted again, said paid before and not paid twice"
"$client" -b --host "$node" account "$account" 2>/dev/null | tr -d ' \n' >"$out/evacuated.json"
grep -q '"minSignatures":1' "$out/evacuated.json" && test "$(grep -o '"publicKeys":\[[^]]*\]' "$out/evacuated.json" | grep -o '"0x' | wc -l)" -eq 1 ||
  { echo "FAIL: account $account's keys were not replaced by one new key ($out/evacuated.json)"; exit 1; }
echo "✓ Wallet: account $account evacuated — its keys replaced by a new one made in the wallet"

# 6b. Wallet: account recovery — the account's key names a recovery set (2 of 2, a day); a second
# wallet holding the set announces a new key; the owner's wallet shows the account frozen and Send makes
# nothing; the set withdraws it.
for i in 1 2; do
  "$client" keygen -o "$out/guardian$i" >/dev/null
  rm -f "$out/guardian$i.ppcard"
  "$build/src/apps/devfixture/pp-ledger-devfixture" card-file owner "Guardian $i" "$out/guardian$i.key" \
    "$out/guardian$i.ppcard"
done
account_json() { "$client" -b --host "$node" account "$account" 2>/dev/null | tr -d ' \n'; }
run_app wallet "$out/wallet-home" wallet-recovery-set.script
account_json >"$out/recovery-set.json"
grep -q '"recovery":{[^}]*"minSignatures":2' "$out/recovery-set.json" ||
  { echo "FAIL: account $account has no recovery set of 2 ($out/recovery-set.json)"; exit 1; }
echo "✓ Wallet: account $account's key named its recovery set (2 of 2) and a day's delay"
rm -rf "$out/guardian-home"
"$build/src/apps/devfixture/pp-ledger-devfixture" import "$out/guardian-home" "guardian passphrase" owner \
  "$out/guardian1.key" "$out/guardian2.key"
run_app wallet "$out/guardian-home" wallet-recover.script
account_json >"$out/recovery-announced.json"
grep -q '"pending":{' "$out/recovery-announced.json" ||
  { echo "FAIL: no recovery announced for account $account ($out/recovery-announced.json)"; exit 1; }
echo "✓ Wallet: account $account's recovery set announced a new key"
frozenBalance=$(balance "$account")
run_app wallet "$out/wallet-home" wallet-recovery-frozen.script
test "$(balance "$account")" -le "$frozenBalance" ||
  { echo "FAIL: account $account's balance rose while frozen"; exit 1; }
echo "✓ Wallet: the owner's wallet asks about account $account again (its new recovery set) and keeps it; shows it frozen, proven; Send makes nothing"
run_app wallet "$out/guardian-home" wallet-recover-withdraw.script
account_json >"$out/recovery-withdrawn.json"
! grep -q '"pending"' "$out/recovery-withdrawn.json" && grep -q '"recovery":{' "$out/recovery-withdrawn.json" ||
  { echo "FAIL: account $account's recovery was not withdrawn ($out/recovery-withdrawn.json)"; exit 1; }
echo "✓ Wallet: the recovery set withdrew it; the set stays"

# 6c. Wallet: an account opened for someone — the owner's wallet opens a user account for a friend's key card,
# funded with 90 from account $account; the friend's wallet finds it theirs, a number not opened yet absent, and the
# owner's account someone else's.
friend=$(((1 << 30) + 2000 + RANDOM))
rm -rf "$out/friend-home" "$out/friend".*
"$client" keygen -o "$out/friend" >/dev/null
"$build/src/apps/devfixture/pp-ledger-devfixture" card-file owner "Friend" "$out/friend.key" "$out/friend.ppcard"
"$build/src/apps/devfixture/pp-ledger-devfixture" import "$out/friend-home" "friend passphrase" owner "$out/friend.key"
ownerBefore=$(balance "$account")
run_app wallet "$out/wallet-home" wallet-open.script
"$client" -b --host "$node" account "$friend" 2>/dev/null | tr -d ' \n' >"$out/friend.json"
"$client" -b --host "$node" transactions "$friend" 2>/dev/null | tr -d ' \n' >"$out/friend-transactions.json"
# Opened with 90: the record says so; the balance is 90 less any renewal since (the smoke's epochs are short).
grep -q '"typeId":2,' "$out/friend-transactions.json" && grep -q '"amount":90[,}]' "$out/friend-transactions.json" &&
  test "$(balance "$friend")" -ge 1 && test "$(balance "$friend")" -le 90 && grep -q '"minSignatures":1' "$out/friend.json" &&
  test "$(grep -o '"publicKeys":\[[^]]*\]' "$out/friend.json" | grep -o '"0x' | wc -l)" -eq 1 &&
  grep -qiF "$(tr -d ' \n' <"$out/friend.pub")" "$out/friend.json" ||
  { echo "FAIL: account $friend was not opened for the friend's key alone with 90 ($out/friend.json)"; exit 1; }
test "$(balance "$account")" -lt $((ownerBefore - 90)) ||
  { echo "FAIL: account $account paid less than 90 and a fee ($ownerBefore → $(balance "$account"))"; exit 1; }
echo "✓ Wallet: account $account opened account $friend for the friend's key alone, funded with 90; its number copied"
# An account opened for a key the wallet holds itself (owner.key, in its vault since step 6): the person's own.
mine=$(((1 << 30) + 4000 + RANDOM))
ownerFp=$("$build/src/apps/devfixture/pp-ledger-devfixture" fingerprint "$out/owner.pub") # the row the script picks
run_app wallet "$out/wallet-home" wallet-open-own.script
"$client" -b --host "$node" account "$mine" 2>/dev/null | tr -d ' \n' >"$out/mine.json"
grep -q '"minSignatures":1' "$out/mine.json" && grep -qiF "$(tr -d ' \n' <"$out/owner.pub")" "$out/mine.json" ||
  { echo "FAIL: account $mine was not opened for the wallet's own key ($out/mine.json)"; exit 1; }
echo "✓ Wallet: account $account opened account $mine for a key of its own, from its page; added to the wallet, proven, not asked about"
run_app wallet "$out/friend-home" wallet-friend.script
echo "✓ Wallet: the friend's wallet proves account $friend theirs, an unopened number absent, account $account someone else's"
"$client" -b --host "$node" account "$friend" 2>/dev/null | tr -d ' \n' >"$out/friend-recovery.json"
grep -q '"recovery":{[^}]*"minSignatures":1' "$out/friend-recovery.json" ||
  { echo "FAIL: account $friend has no recovery set of 1 ($out/friend-recovery.json)"; exit 1; }
echo "✓ Wallet: account $friend's key named a recovery set (a guardian's key); asked about once and kept"
rm -rf "$out/friend-new-home"
"$build/src/apps/devfixture/pp-ledger-devfixture" import "$out/friend-new-home" "friend passphrase" owner "$out/friend.key"
run_app wallet "$out/friend-new-home" wallet-friend-new.script
echo "✓ Wallet: a new wallet with the friend's key asked about account $friend (someone else can take it over) and removed it from its list"

# 7. Genesis: the recovery set announces a new admin set.
rm -rf "$out/genesis-home" "$out/next-admin"*
for i in 1 2 3; do "$client" keygen -o "$out/next-admin$i" >/dev/null; done
"$build/src/apps/devfixture/pp-ledger-devfixture" import "$out/genesis-home" "genesis passphrase" recovery \
  "$smoke/keys/recovery1.key"
"$build/src/apps/devfixture/pp-ledger-devfixture" import "$out/genesis-home" "genesis passphrase" admin \
  "$out/next-admin1.key" "$out/next-admin2.key" "$out/next-admin3.key"
run_app genesis "$out/genesis-home" recovery-chain.script
"$client" -b --host "$node" config 2>/dev/null | grep -q "pendingRecovery: {adminKeys: 3, adminMinSignatures: 2" ||
  { echo "FAIL: no recovery pending for the new admin set"; exit 1; }
echo "✓ Genesis: a recovery for a new admin set (2 of 3) is pending"

echo "Chain smoke passed (screenshots in $out)"
