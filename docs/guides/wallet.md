# The Wallet

**PP Ledger Wallet** is your last resort: a wallet that depends on nothing you may have stopped
trusting — no plugins, no web pages, no automatic updates — and that believes no node. Use it to see
what you hold, to send it, and above all to **move your funds away from keys that may have leaked**
(through a browser plugin, a lost computer, a doubtful app).

Install it on its own: the `pp-ledger-wallet` package or AppImage (Linux), its disk image (macOS).
Check the download against the release's `SHA256SUMS` ([how to rebuild it](../REPRODUCIBLE.md)).

## The first time

1. **Create your vault** — your keys, encrypted with a passphrase only you know
   ([Getting started](getting-started.md#your-vault)).
2. **Pin your network** (Network): import the **network card** its operators publish — its name, the
   hash of its first block, a few nodes — or type them. **Check that hash against a second source** you
   trust (the operators' site, someone you know): the wallet checks everything it shows back to it, so a
   wrong hash means a wrong chain.
3. **Check the nodes**: each one's latest block, signed by the network's beacon and checked back to the
   first block. A node far behind the others is flagged. A node that gives *no answer* is only down; one
   whose *answer does not check* serves another chain or a forged one: don't use it, and tell its operators.
4. **Bring your keys** (Keys): *Import a key backup…* — the file your other wallet exports (a
   `.ppkey`, under its passphrase) — or a key file from `pp-client keygen`. Then **back the vault up**.
5. **Add your accounts** (Accounts) by number — or, a token issuer's, by its domain (`acme`).

## What "proven" means

Next to each account: *proven at block N, the tip*. The node you asked gave the account with a proof — the
block's signed hash back to the first block, and the account's place in that block's state — and the
wallet checked it. A node can refuse to answer, or answer late; it cannot make the wallet show a balance
the chain does not hold. The wallet takes a proof only at the tip the beacon signed, or a block or two under
it while the node catches up (*2 blocks under the tip*), so a node cannot pick an older block to show an
older balance. Nor can it keep giving an old tip: the chain makes a block at least every heartbeat (a setting
of the chain), so a tip older than two heartbeats and two minutes on this computer's clock is shown *OLDER than
this chain allows*, the node *Behind* (Network), and nothing is made from a balance under it: no send, payment,
evacuation or account opened. The same holds for every other proof an operation rests on: the account it pays,
the number it takes, a domain typed for an account. Choose another node, or, if the computer's clock is wrong, set it; a tip ahead of
the clock by more than two minutes says the clock is behind, and is refused the same way. A chain that sets no
heartbeat is the exception: its tip's age says nothing, and the wallet says so. An account that does not exist
is *proven absent*. What the wallet cannot prove
(the renewal fee, from the node's settings) it marks as *the node's word*.

## Send and receive

- **Receive**: give the payer your account's number. *Copy number* (Accounts) puts it on the clipboard as plain
  digits, without the commas the screen groups it with. *Copy id* (Network) copies the network's id exactly as
  its card has it — the id a payment request names.
- **Send** (Send… on an account): the account it goes to and the amount, and the token from a list: the native
  token, then each token the account holds (as Accounts proved it), shown by its symbol (`ACME`) or its number. If
  the account has not been read, or the read failed, only the native token is offered, and the screen says why. The
  account it goes to can be typed by its domain; the wallet proves which account that is. The wallet proves both
  accounts, then shows a confirmation: the paying and receiving accounts, the token, the amount, the fee (the chain's
  minimum, not selectable), the total taken, both balances before and after (*unknown* when not proven), the
  signatures needed and held by this wallet, and when the signers' window ends. If this wallet holds
  enough of the account's keys: *Sign and send*; it follows the transfer into a block and proves the
  balance again. If others must sign too: *Save as an operation file…* and hand it to them
  ([Signing](signing.md)). Send from the menu offers the accounts this wallet can send from, and takes the only one
  when there is one.
- **What an account offers**: only what this wallet's keys can sign for. An account you only watch (someone else's,
  none of its keys here) offers no *Send…*, *Open one…* or *Evacuate…*, and *Recovery…* only if this wallet holds
  keys of its recovery set. If it needs more signatures than this wallet holds, what you prepare is saved as an
  operation file for its other signers, and its row says so.
- **Pay a request** (Send… on the account that pays): paste the payment request a service gave you — the text
  starting `pp-pay-v1:` — and *Read and prepare*. The wallet pays only on the network it pinned, and only before the
  request ends. It proves the account the request pays and shows the request's fields: who it pays, the amount, its
  reference and when it ends, then the same confirmation, with the fee on top of the amount. Sent again (after an error), it
  is the same payment: the chain takes it once, and the wallet says it was sent before and waits for it.

## Open an account for someone

A friend with no account yet: they make a key in their own wallet (Keys, *Make a new key*), save its key card and give
it to you. On Accounts, *Open one…* on the account that pays, then:

1. *Choose their key card…* and check its fingerprint with them, by phone or in person.
2. A number for the account (*Pick a free one*, or one you agreed), and what it starts with.
3. *Check and prepare*: the wallet proves your account and that the number is free, and shows the same confirmation (the receiving account is *new*). The account
   is **their key's alone**: you cannot sign for it or take anything back. The amount and the fee leave your
   account for good.
4. *Sign and send*. Once it is in a block, the wallet proves the new account; *Copy number* and give it to them.

They add the number under Accounts. If it says no account has that number yet, they read again once you say it is
open; if it says the account belongs to other keys, the number or the card was wrong.

If the card is for a key this wallet holds (a second account of your own), the wallet says so before you sign, and
once it is open *Add it to this wallet* puts it under Accounts.

### When the wallet asks about an account

The chain takes an account as whoever opened it made it, and only the opener signs. This wallet opens an account with
one key, the owner's, and no recovery set, and checks every account it proves with one of your keys in it against that.
If an account is made otherwise, Accounts shows what differs and what it means: for example, **someone else can spend
from it** (another key, not yours, can sign alone), or **someone else can take it over** (its recovery keys are not
yours). If you did not ask for that, don't put money in it: ask for a new account opened for your key alone, and
*Remove it from this wallet*. If you chose it, *I chose this, keep it*: the wallet asks again only if the account's
keys or recovery set change, including a change you make yourself.

## Evacuate

If a key of an account may have leaked, act at once (Evacuate… on the account):

- **Replace its keys with a new one**: a new key, made in this wallet, becomes the account's only key;
  the old keys sign the change and nothing after it.
- **Or move everything** to another account of yours, whose keys never were where the leak was: every
  token it holds, then the native token less the fees.

Either way the wallet proves the result when it is in a block. **Back the vault up afterwards**: the new
key exists nowhere else.

## A way back: Recovery

If every key of an account is lost — a dead disk, a forgotten passphrase — or stolen, the account is
lost with them. Give it a **recovery set** before that happens (Recovery… on the account): keys that
stand above the account's own.

- **Recovery keys**: people you trust, or a backup key you keep apart from this wallet (another
  wallet on another computer, kept offline). Each gives you their key's card (Keys → *Save key
  card…*); *Add a key card…* for each.
- **How many must sign**, and **the days the account waits** for new keys.
- *Set the recovery*: the account's keys sign it. After that **only the recovery keys change it** —
  whoever steals the account's keys cannot.

If you lose your keys, or they may be stolen: make a new vault and key, send its card to your
recovery keys' holders. In their wallets, Recovery → *As an account's recovery set*: the account's
number, your key card (or *Make a new key here*, if the recovery key is your own backup), and
*Announce its new keys*. **The account is frozen at once** — its old keys sign nothing — and your new
key takes over at the first epoch start after the days you chose.

Accounts shows an announcement, proven, in yellow, with the account frozen. If you did not ask for
it, ask your recovery keys' holders to *Withdraw an announcement*. They can also change the set or
remove it. Choose them with care: together, they can take the account.

## Keys in and out

- **Save key backup…** (Keys) writes one key to a `.ppkey` file under the backup passphrase: any wallet
  that reads key backups ([the format](https://github.com/people-post/pp-ledger/blob/main/docs/contracts/KEY_BACKUP.md))
  takes it.
- **Import a key backup…** brings one in.
- A key backup is as strong as its passphrase: keep the file and the passphrase apart.

## Offline

On a computer that never connects, the wallet signs without a network: open an operation file
(*Review and sign*), sign, and carry the signed copy back to the connected wallet to send.
