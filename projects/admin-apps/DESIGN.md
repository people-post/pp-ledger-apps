# Admin apps — design

**Status:** design (ad0). Phases: [PHASES.md](PHASES.md) · decisions: [DECISIONS.md](DECISIONS.md) ·
status today: [CURRENT_STATE.md](CURRENT_STATE.md).

Desktop apps (Linux, macOS) for the people who hold a pp-ledger chain's system keys. They are not
engineers: every step is a form or a file, never a command line or a JSON edit.

## Who uses them, for what

The chain's authority sits in a few multi-signature accounts and key sets
([pp-ledger WIRE_SCHEMA § Account / ledger model](https://github.com/people-post/pp-ledger/blob/main/docs/contracts/WIRE_SCHEMA.md),
[BEACON_AUTHORITY.md](https://github.com/people-post/pp-ledger/blob/main/docs/contracts/BEACON_AUTHORITY.md)). Each group of holders
gets an app for what only they may start:

| App | For | Starts (creates operations) | Records on chain |
|-----|-----|-----------------------------|------------------|
| **Genesis** | The people who kick the chain off and hold the restore (recovery) keys | Key cards; the genesis plan, signed offline; replacing the admin set after its keys are lost or stolen | `T_GENESIS` (and the genesis block's system accounts, miners); `T_RECOVERY` |
| **Admin** | The holders of the admin (genesis account) keys | Minting to the reserve; chain config updates; certifying a new beacon key; rotating the admin keys | `T_DEFAULT` genesis → reserve; `T_CONFIG`; `T_BEACON_CERT` |
| **Reserve** | The holders of the reserve account | Transfers out of the treasury (to the registrar, to users, …) | `T_DEFAULT` from reserve |
| **Registrar** | The holders of the account-creation (registrar) account | Creating operator-issued accounts (ids 2^20 … 2^30), funding them | `T_NEW_USER` from the registrar |
| **Signer** | Every key holder | Nothing: opens an operation, shows what it does, signs it, merges signed copies | — |

The four role apps **create** operations and **submit** them once signed; the Signer only reviews
and signs, **offline**. A person holding several roles installs several apps; all of them use the
same vault on that machine (§ Vault).

## How an operation travels

```
 role app (online or not)        each signer (offline)           role app (online)
 ─────────────────────────       ──────────────────────          ──────────────────
 fill a form ──► operation file ──► Signer: review, sign ──┐
                     │                                      ├──► merge copies ──► submit ──► included ✓
                     └──────────────► Signer: review, sign ─┘
```

1. **Create.** A role app turns a form into an operation file: the transaction, built with pp-ledger's
   own code, plus who must sign and by when. It needs no network, except to read what the form
   shows of the chain (a config's current values, a balance).
2. **Hand out.** The file holds no secret: USB stick, email or chat all do. Each signer gets a copy.
3. **Sign, in parallel.** In the Signer, a holder opens the file, reads what it does (recomputed from
   the transaction itself), checks who has signed, and signs with a key from their vault. Nobody waits
   for anybody: each signs their own copy.
4. **Merge.** Any app combines signed copies of the same operation into one (signatures of the same
   transaction bytes, nothing else may differ).
5. **Submit.** Once the quorum is met, the operator of the role app — whoever collected the
   signatures — sends it to a relay or the beacon (same bytes on retry: pp-ledger's
   `Client::submitTransaction`) and follows it into a block. The app submits only a complete
   operation (AD008).

## The operation file

The normative format lives in pp-ledger as a contract (`docs/contracts/OPERATION_FILE.md`), with a
library that reads, builds, verifies and merges it; `pp-client` speaks it too, so engineers and
operators exchange the same files. In outline, JSON:

| Field | Holds |
|-------|-------|
| `format` | `pp-ledger-operation`, version |
| `network` | network id and genesis hash: it cannot be submitted to another chain |
| `kind` | `mint`, `config-update`, `beacon-cert`, `recovery`, `transfer`, `new-account`, `genesis`, … |
| `transaction` | the record's exact bytes (base64): what is signed |
| `signers` | the account (or key set) that must sign: its public keys and threshold |
| `signatures` | collected so far: key fingerprint, signature |
| `notes` | free text from the creator (shown as theirs, never as the operation's meaning) |

Rules the apps hold to:

- **The meaning comes from the bytes.** What an app shows ("Mint 1.5 to Reserve, valid until
  Tue 14:00") is recomputed from `transaction`; nothing else in the file is trusted. Any change to
  the bytes breaks every signature, so tampering shows.
- **Every signature is checked** against `signers` on opening; a copy with a bad one is refused.
- **A deadline.** A transaction is valid for a window the chain caps (`maxValidationTimespanSeconds`,
  default one day). Apps create the widest window allowed and show the deadline everywhere; an
  expired operation is made again. A network whose signers need days asks the admins to raise the
  cap (a config update).
- **Submitting twice is harmless**: the pool keeps one copy, the chain one transaction per payer and
  idempotent id.

## The genesis ceremony (offline-signed genesis)

Today `pp-beacon --init` signs the genesis block itself, with two genesis private keys on the beacon
host (`PP_GENESIS_KEY_FILES`). The ceremony keeps every system key offline instead; pp-ledger gains
an init from a genesis signed elsewhere:

1. **Key cards.** Each participant creates their keys in their vault (Genesis app, or the role app
   they will use) and exports a *key card*: a `.ppcard` (pp-specs
   [contracts/sharing/CARD.md](https://github.com/people-post/pp-specs/blob/main/contracts/sharing/CARD.md)) with
   their name and the key, its role, signed by the key itself. People still compare its fingerprint.
2. **The plan.** A coordinator collects the cards and builds the genesis plan in the Genesis app:
   the network id, the chain config (defaults explained in plain words), the system accounts
   (genesis/admin set and its threshold, reserve, registrar, fee, recycle), the recovery set, the
   genesis miners, the first beacon key. The plan is an operation file of kind `genesis`.
3. **Signing.** The admin set signs it in the Signer, like any operation.
4. **Start.** The beacon operator runs `pp-beacon --init` with the signed file: the beacon checks it
   and writes block 0. No system private key ever touches the beacon host.

The key cards double as the **address book**: apps show names, not account ids or key hex.

## Vault

From pp-browser's at-rest encryption ([AT_REST_ENCRYPTION.md](https://github.com/people-post/pp-dude/blob/main/docs/contracts/AT_REST_ENCRYPTION.md)),
for keys of higher value:

- **One vault per person per machine**, shared by the apps (`~/.pp-ledger-apps/` on Linux,
  `~/Library/Application Support/pp-ledger-apps/` on macOS). Each key carries a label and a role;
  an app lists the keys of its role, the Signer any.
- **A passphrase, always** — no default PIN. Argon2id derives the key that wraps a random 32-byte
  data key; XChaCha20-Poly1305 encrypts each key file under it; writes are atomic (temp, fsync,
  rename). Argon2id at libsodium's *sensitive* limits: unlock is rare and the keys are worth it.
- **Private keys are never shown.** They leave the vault only in an encrypted backup.
- **Backup**: an export of the vault re-encrypted under its own passphrase, to a USB stick; restore
  on a new machine. Losing an admin key is far worse than losing a chat profile — the app asks for a
  backup when a key is created and reminds until one exists.

## Shape of the code

One repo, one CMake build, five executables:

| Piece | What | Depends on |
|-------|------|-----------|
| `apps_core` | Vault, key cards / address book, operation workflow (open, verify, sign, merge), app settings | pp-ledger operation library, pp-cpp-crypto |
| `apps_net` | Reading chain state, submitting, following inclusion | pp-ledger `pp::client` |
| `apps_ui` | Shared screens: vault unlock, key list, operation review (the same view in every app), file open/save | pp-cpp-ui (SDL3 + OpenGL, RML documents) |
| `pp-ledger-genesis`, `pp-ledger-admin`, `pp-ledger-reserve`, `pp-ledger-registrar` | Their forms | core, net, ui |
| `pp-ledger-signer` | Review, sign, merge | core, ui — **not** `apps_net`: the Signer has no network code at all |

The stack follows pp-browser (C++, pp-cpp-ui, pp-cpp-crypto); pp-ledger comes in as a library
(`PP_LEDGER_BUILD_APPS=OFF`), so every transaction is built and checked by the chain's own code.
Packages: AppImage / `.deb` on Linux, a signed and notarized `.dmg` on macOS.

## Amounts and units

An amount on chain is an integer: base units of one token. Every app shows and takes amounts in the
token's own units, from its decimals (AD011):

- **One lookup.** The apps ask one place for a token's decimals, every time they show or take an
  amount: the native token for fees, mint, stakes, config amounts and new accounts' funding; the
  token itself for its balances and transfers. It answers 6 for every token today.
- **A token's decimals never change.** "1.5" of a token with 6 decimals is 1,500,000 base units.
  The whole part is grouped ("1,234.5"), trailing zeros are dropped, and a whole amount has no point.
- **Input refuses extra digits.** An amount is typed with or without grouping (",", " ", "_") and at
  most the token's decimals after one "."; more is refused, never rounded ("This token has 6
  decimals"), and so is anything past the most a balance holds.
- **Every amount field names its unit.** Its label says the unit ("Fee, in PP tokens"; "in the chosen
  token's units" where the form picks the token), and a line below it gives the token's decimals and
  one amount in base units ("1.5 PP tokens is 1,500,000 base units"). The line follows the token the
  field takes: the one chosen or typed, the issuer's own on Issue. A config or plan row that is an
  amount names the unit beside its field.
- **Two names, held once.** An amount of the native token in its units is followed by its unit's
  name, "PP token" ("1 PP token", "1.5 PP tokens"); another token's by its symbol, else "of token N".
  The smallest unit of any token is a "base unit". The chain's symbol for the native token names the
  token (a token list, an account's domain), never the unit beside an amount. Both names live in
  `src/core/UnitNames.h`, and `scripts/check_unit_names.py` fails on either spelled anywhere else.
- **Numbers are not amounts.** Account numbers, token ids, blocks, epochs, counts and sizes are
  whole numbers, never in units.
- **A number that names something is plain.** An account, a token, a block, an epoch or a slot is
  written in plain digits ("account 1075425", "block 1052"), as people type and copy it and as the
  chain writes it (`plainNumber`). Counts, sizes and amounts are grouped ("4,194,304 bytes",
  "1,500,000 base units"; `formatNumber`).
- **Sign screens show base units too.** What an operation does reads in units; the same amounts in
  base units, as the chain holds them, are one tap away on every review (the wallet lists them as
  rows), so a signer can check the exact number signed.
- **Words from elsewhere are in base units.** A refusal in a library's or a node's words that holds a
  number is followed by "Amounts in this message are in base units."
- **Kept operations keep no text.** The vault's list reads each operation's headline from the
  operation itself, in units, each time it lists.

## Languages

Every app reads in English or Simplified Chinese (`zh-Hans`), and more languages are one catalog each:

- **One catalog per language.** `assets/locales/<tag>.json` holds a key's text ("vault.unlock": "Unlock"), plain
  text with `{name}` placeholders, keyed by the view it belongs to (`<view>.<what>`, `common.*` for words every view
  shares). English is the source of the keys and is built into the apps (every screen and test reads it with no file at
  hand); another catalog holds them all, or the check fails, and the app reads only the chosen one's file.
  `scripts/check_locales.py` runs in CI: the same keys and placeholders in every catalog, no `{{` in a text, no
  `{{i18n:key}}` in a view that English lacks, no token where it would not read as text, and no key
  the C++ asks for (`.text("key"`) that English lacks.
- **Views take their words before they are parsed.** A view writes `{{i18n:key}}`. As the engine reads a view's file
  (and its templates), the app puts the key's text there, escaped (`& < > "`), with each `{name}` as the view's own
  `{{name}}` binding, so a sentence and the value inside it stay one text in any word order. Nothing else passes
  through this: what a model binds (a name, a note, a file name) shows as written. A token sits in element text or
  in a plain attribute in double quotes, never in a `data-*` attribute (those hold expressions), and a text with
  placeholders only in element text (an attribute does not bind); the check refuses the others. Screens' own words in
  C++ take `i18n::catalog().text(key, {{name, value}})`.
- **What an operation does, in the language.** pp-ledger says a summary as keyed phrases with English templates
  (`summaryKeys()`); a catalog holds its own templates under the same `op.*` keys, and English holds none (its English
  is the library's). `saySummary` says a summary from them, all or nothing: when any phrase does not say, the whole
  summary is the library's English, never a mix. Its text is bound as it is, never through a view's pass. Code finds
  a summary line by its key (`op.line.network`), never by its words. `src/core/tests/summary_words_test.cpp` links
  the library and fails when a catalog lacks a phrase or its placeholders differ. Words that another layer writes
  freely (errors, names, notes) are shown as written, in its language.
- **A missing text is English.** A key a catalog lacks shows its English text, never the key or nothing.
- **The catalogs ship inside the app** and are never fetched: a sign screen's words tell a person what they sign.
- **The choice.** The Language choice on the vault's page (System, English, 简体中文) is kept in `settings.json`
  beside the vault's folder, for every app on the computer, and takes effect at the next start. System means the
  first of the system's preferred languages the apps ship (any `zh` other than Traditional reads as `zh-Hans`),
  else English.
- **The font.** Noto Sans SC (Regular, 8 MB, OFL) is loaded after Lato and Noto Sans Mono as a fallback face: Latin
  text stays in Lato, and the glyphs Lato lacks come from it. No bold faces ship, in either language.
- **Text from elsewhere stays as it came.** A library's or a node's words (a refusal, an operation's summary lines)
  are English until those give data the apps can name in their own words.

## What it does not do

- Serve the owners of the accounts the registrar creates (token issuers): that is the token app,
  [projects/token-app](../token-app/DESIGN.md) — in this repository, on this code, with a package of
  its own (it replaced the planned pp-token-admin).
- Hold keys of ordinary users or miners (wallets are pp-browser's).
- Hold keys on hardware tokens: ML-DSA-65 is not common on them yet; keys live in the vault (AD010).
- Talk to a node from the Signer.
- Edit an operation after it is created: a change is a new operation (old signatures would not hold).

## Open questions

None at this stage.
