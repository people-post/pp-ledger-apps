# The Admin app

The admin set (the genesis account's keys) mints new tokens, changes the chain's settings, replaces
itself, and certifies the beacon's keys. Each of these is an operation the admins sign, like any
other ([Signing](signing.md)).

## Mint

New tokens go to the reserve only. The chain allows at most a set amount per epoch, the fee
included. At the start that limit is 0, so no minting happens until a config change raises it.

## Config

Each setting the chain lets you change is listed with its current value and what it is for. Type new
values for the ones you mean to (changed ones are highlighted), and *Make the update…* (off until
something is changed). The change applies from the next epoch; only one change can wait at a time.
The slot length and the epoch length are fixed at the start. When others review a change in a role
app, they see exactly what it changes against the chain as it is now.

While the network's nodes run two pp-ledger libraries (an upgrade under way), only a change of the
heartbeat slots is tested on it: make any other change once every node runs one build
([pp-ledger RELEASE.md § Networks and formats](https://github.com/people-post/pp-ledger/blob/main/docs/ops/RELEASE.md#networks-and-formats)).
An update that would change the network's name is refused: it is shown REFUSED and cannot be signed.
Heartbeat slots 0 is warned of before the update is made: wallets then cannot tell an old tip from a quiet chain
([The wallet](wallet.md#what-proven-means)).

## Admin set

Choose the keys of the next admin set (at least 3) and how many must sign (at least 2). The set in
force signs the change, and it applies at once. New admins hand their key cards to you first. The
current admins are ticked.

## Beacon

When the beacon's operator moves to a new signing key, they give you its key card (role "beacon").
Choose it and *Make the certificate…*: once signed and submitted, the beacon signs with the new key.
Do this only together with the beacon's operator.
A card that is the beacon's current key, an admin key or a recovery key is refused when chosen.
