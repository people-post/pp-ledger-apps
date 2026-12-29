# Wallet app — decisions

Rationale for [DESIGN.md](DESIGN.md). Outcomes move to `docs/` when they ship; mark the entry
**superseded by** that doc then.

## WL001 — Built here; the repository goes public

**Date:** 2026-10-19
**Decision:** The wallet is an app of this repository, on its libraries (vault, key files, operation
files, the node link, the UI host, the review screen). The repository becomes public, in the public
organization, the admin apps included.
**Rationale:** The wallet's trust rests on public, readable code; so do the admin apps', whose security
lies in keys and signatures, not in hidden code. One public repository is one set of libraries and one
pin of pp-ledger; reviewers audit what the wallet links, not the rest.
**Alternatives:** A public library repository and a public wallet repository, the admin apps private
(a third repository and versioned releases between them); a public wallet with copied code (drifts).
**Done:** the repository moved to people-post and is public (2026-10-19).

## WL002 — Five promises

**Date:** 2026-10-19
**Decision:** The wallet promises: no dependency on what the person may distrust (no plugins, web
content, automatic updates or telemetry); keys never leave it but as exported; it believes no node;
it can always evacuate; anyone can check it.
**Rationale:** A last resort is worth what its promises are; every later choice is checked against them.

## WL003 — Reads verified to a pinned genesis hash

**Date:** 2026-10-19
**Decision:** The person pins the network's genesis hash (from a network card, checked against a second
source). The wallet verifies what it shows: the authority proof from block 0 gives the beacon key; the
beacon's signed tip, the tip block, its `stateRoot` and the account's Merkle path give the account.
Several nodes are asked and disagreements shown. What cannot be verified is marked so.
**Rationale:** A node that lies about a balance or a transfer is what a last resort must withstand;
pp-ledger's chain already carries the proofs but the account proof's request.
**Alternatives:** Several nodes' agreement only (a majority of lying nodes wins; nothing proven).
**As built:** pp-ledger's `ACCOUNT_PROOF` and `verify::`; the pin is a network card ([pp-ledger NETWORK_CARD.md](https://github.com/people-post/pp-ledger/blob/main/docs/contracts/NETWORK_CARD.md)). Each node's tip is verified, and one far behind the others flagged: a node can show an older state, not a false one.

## WL004 — Evacuate is the wallet's first job

**Date:** 2026-10-19
**Decision:** A guided flow replaces an account's keys with keys made in the wallet, or creates a new
account and moves every balance to it, then verifies the result.
**Rationale:** A person turns to the last resort when a key may have leaked; moving the funds out of
its reach, before anything else, is what they need.

## WL005 — A key-backup contract for plugins

**Date:** 2026-10-19
**Decision:** The wallet's key-backup format is written as a contract in pp-ledger (beside the operation
file); wallet plugins must be able to export to it.
**Rationale:** The last resort is useless if keys cannot reach it.
**Alternatives:** Import each plugin's own format (as many formats as plugins, some never documented).
**As built:** pp-ledger `docs/contracts/KEY_BACKUP.md` — Argon2id and XChaCha20-Poly1305 (libsodium, in browsers too), the public key in the clear and bound to the ciphertext.

## WL006 — The wallet signs offline itself

**Date:** 2026-10-19
**Decision:** With no network set, the wallet reviews and signs operation files.
**Rationale:** Keys on a machine that never connects is the strongest setup a person can have; one app
for both is simpler than a second one to install.

## WL007 — Reproducible, checkable releases

**Date:** 2026-10-19
**Decision:** Release builds are reproducible; releases publish checksums and how to rebuild; packages
are signed where the platform signs.
**Rationale:** Public source proves little if nobody can tie a download to it.
**As built:** `PP_APPS_RELEASE` (no build-machine path in the binaries), `SHA256SUMS` in every release, docs/REPRODUCIBLE.md. The binaries are what is reproducible; package containers and macOS signatures carry their own timestamps.

## WL008 — Windows too

**Superseded (2026-10-19):** no Windows — the owner's decision. Linux and macOS only, as the other apps;
the Windows build and installer were removed before they shipped (the portable arithmetic and date
code they brought stays: it is tested and simpler).

**Date:** 2026-10-19
**Decision:** The wallet ships for Windows as well as Linux and macOS.
**Rationale:** Everyone's wallet; most people use Windows. pp-ledger builds on Windows already; the UI
host and packaging are the work.
**As built:** the code made portable (no 128-bit integers, no timegm, Windows file writes, %APPDATA%), icon and version resources, an NSIS installer of the wallet, the build in CI on windows-2022 for every app. Proven only by that CI: no Windows machine here.

## WL009 — The same strict vault

**Date:** 2026-10-19
**Decision:** The vault as the other apps keep it: Argon2id at libsodium's sensitive limits, a
passphrase, the 10-minute lock. To revisit if people find unlocking too slow.
**Rationale:** The wallet holds the person's funds; a stolen computer must not give them up.

## WL010 — A way back, in the wallet

**Date:** 2026-10-19
**Decision:** The wallet names an account's first recovery set (pp-ledger `projects/account-recovery`:
keys from key cards, a delay in days), shows an announcement — proven, on Accounts — with the account
frozen, and refuses to make what a frozen account would sign. For whoever holds an account's recovery
keys it announces new keys, withdraws that, changes or removes the set. The token app names its
issuer's first set and makes the set's changes and withdrawals as operation files; its recovery-key
holders can use the wallet too.
**Rationale:** The last resort is where lost and stolen keys are met. The recovery set stands above
the account's keys (pp-ledger AR002), so an owner whose account is frozen must see why without
trusting a node — the wallet's reads are proven.

## WL011 — Symbols, proven like balances

**Date:** 2026-10-19
**Decision:** The wallet shows an account's domain and each token's symbol (its issuer's domain; the
native token's, the genesis account's), and takes a domain wherever an account or a token is typed —
always proven from the pinned genesis hash (pp-ledger `projects/domains`: `DOMAIN_GET` and the
account's leaf).
**Rationale:** A symbol decides where funds go: one a node could swap would be worse than a number.

## WL012 — A payment request is pasted, and paid on the pinned network only

**Date:** 2026-12-16
**Decision:** The wallet reads a payment request (pp-specs `contracts/relay/PAYMENT.md`, `pp-pay-v1:`) with pp-cpp-core's
`pp_core_payment_codec`, from a paste; scanning a QR code is a later, separate item. It pays only on the network whose
card it pinned, only before the request ends, to an account it proved exists; the transfer's meta is the request's
reference exactly, and its window ends with the request (or the chain's longest window first). A resend is the same
operation, so the chain takes it once; refused as a duplicate, the wallet waits for it rather than failing.
**Rationale:** The request string alone proves no network: the pinned card does. Paste covers every platform the wallet
runs on today without a camera stack.

## WL013 — An account is opened for someone from an account they know, by the chain's own record

**Date:** 2026-12-18
**Decision:** The wallet opens a user account (a number from 2^30 up) for someone else's key card: a `T_NEW_USER` from
the chosen account, for that key alone (1 of 1), funded with an amount from the chosen account, which also pays the
fee. Before signing it says, in words, that the account is the other key's alone and that the amount and the fee leave
for good; once in a block it proves the account and shows its number to copy. On the other side, Accounts says plainly
when a number added has no account yet, and when an account belongs to keys this wallet does not hold. There is no
faucet and no service: someone with tokens opens the next person's account (pp-specs first-loop FL007: no shell);
`pp-client` stays the shell path.
**Rationale:** The chain lets any account open a user account; the person who brings a friend in is the one they
already trust with their key card, and the custody is the one mainnet will use. A faucet is a service to build, run
and protect from being drained.

## WL014 — A request paid from this wallet is said paid before it is paid again

**Date:** 2026-12-25
**Decision:** The wallet keeps one entry for each payment it sends for a pasted request, by the transfer's idempotent
id (its book, in the vault: the network, the account paid, the reference, the paying account, the amount and fee, when
it was last sent, its window's end, and what the wallet knows of it). The entry is written before the send call, so a
wallet that stops between the two reads it as maybe sent; sending the same payment again updates the same entry. What
the wallet knows of it, as it stands:
- sent, not seen in a block yet;
- a node refused it: that node's word, it can still land until its window ends;
- in block N, checked;
- its window passed with it in no checked block: it was not paid.

When the same request (network, account paid, reference) is pasted again, the summary says that, for the latest entry
that may have paid it (else the latest). While one may have, the only way to send is "Pay it again"; the person can
still pay. An entry stops counting as paid only when the wallet knows the transfer never left (the send call sent
nothing: the entry stands as it did before that attempt) or its window passed with it in no checked block. A node's
refusal never drops it, and a later word never overrides a checked block. A status this wallet does not know (a
newer wallet's) reads as sent, so it still warns.
**Rationale:** What a request asks for is the requester's word; a request pasted again after it was paid would
otherwise be paid twice, and a transfer can't be taken back. Each paste makes a new
transfer (its own idempotent id), so the chain alone does not stop it.

## WL015 — Every account the wallet proves is checked against its own rule; the person accepts a shape once

**Date:** 2026-12-28
**Decision:** The wallet has one rule for a person's account: one key, theirs; one signature; no recovery set (the
owner names one later, from their own wallet). It opens accounts by that rule (`net::ruledAccount`, used by
`makeUserAccount`, WL013) and checks accounts against it (`net::checkAccountRule`) at every proven read of an account
with a key of the wallet's in it:
- it keeps the rule: nothing is shown and nothing is stored;
- it breaks the rule, in a shape the person has not accepted: Accounts shows a page in place of the list, naming the
  account and each difference, with what that means:
  - **Someone else can spend from it**: keys the wallet does not hold are enough to sign;
  - **Someone else can take it over**: recovery keys the wallet does not hold are enough to announce new keys;
  - **Nobody can spend from it**: more signatures needed than it has keys, or more keys than a record is checked
    against (the chain refuses neither at opening);
  - **You can't spend from it alone**: the wallet's keys are fewer than the signatures needed;
  - **It has more than one key**, or **it has a recovery set**, that the wallet's own keys still govern.

  The person keeps it as it is ("I chose this", which stores its shape in the book) or removes it from the wallet's
  list (the chain is unchanged).

The shape (`net::accountShape`) is a SHA-256 of the account's keys in order and the signatures they need, and its
recovery keys in order, the signatures those need and the recovery delay. The page comes back whenever the shape
differs from the one accepted, whoever changed it, this wallet included. Balances, the domain and an announced
recovery are not part of it (an announced recovery has its own alert, WL010). An account the wallet holds no key of
(someone else's, watched) is not checked; its row says so, as before.
**Rationale:** When someone opens an account for another person, only the opener signs, and the chain takes the keys,
threshold and recovery set the opener names (pp-ledger issue #282): another key beside the owner's, or the opener's key
as the recovery set, which can later take the account over. A chain rule would bind only the openings, and any app
can still make an account that is legal but not what its owner expects. So the check stays in the wallet, where the
owner looks at the account. It is a rule over the account the wallet proves, so it runs at every read, on what is
there at that read. What the person accepted is remembered by its shape, so they answer once for the account they
chose, and again only when it changes.

## WL016 — An account offers what the wallet's keys can sign for it

**Date:** 2026-12-29
**Decision:** Each account on Accounts offers only what the wallet can do for it, from its proven keys counted against
the vault's (`net::checkAccountRule`, WL015), at every read; nothing is stored or set by hand:
- the wallet holds none of its keys (someone else's, watched): *Send…*, *Open one…* and *Evacuate…* are off, and so
  is *Recovery…* unless the wallet holds keys of its recovery set (then *Recovery…* acts as that set, and its row
  says so). *Copy number* and *Remove* stay;
- the wallet holds some of its keys but fewer than the signatures it needs: every action is on, and the row says
  what is prepared is saved as an operation file for its other signers;
- nobody can sign for it (more signatures needed than it has keys): its actions are off, and its row says why;
- absent, or not proven yet: its actions are off until it is proven.

An action reached another way (the menu) is made from an account the wallet can act for: a picker offers the wallet's
accounts but those the last read proved it cannot act for, and the only one is chosen when there is one. An account
opened for a key card of a key the vault holds is said to be the person's own before signing, and once in a block
*Add it to this wallet* follows it; opened by the wallet for one of its keys, it keeps WL015's rule.
**Rationale:** An account added only to be watched looked as operable as one the wallet holds keys for, and the
failure came after the form was filled in (issue #76). The keys decide, so the row follows the vault and the chain at
each read and cannot disagree with what the wallet can sign; the chain still decides what lands. A send from the menu
named no account even when the wallet had one (issue #74).
