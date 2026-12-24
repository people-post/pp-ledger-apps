# Reviewing and signing

Operations that need several people's signatures travel as files (`.ppop`; ones saved before, `.json`, still open): one person makes it,
each signer signs their own copy, and the person who made it combines the copies and submits.
Nobody waits for anybody.

## Sign an operation

1. Open **PP Ledger Signer**, unlock your vault, and *Open an operation file…*.
2. **Read what it does.** The app works this out from the transaction itself, so it is what will
   happen. Check:
   - what it does: the amount, who pays, who receives, the settings it changes;
   - **the deadline** ("Sign by …"): after it, the operation can no longer go through and must be
     made again;
   - **who must sign**, and who has signed. People are named from your address book.
3. **The notes** are the words of whoever made the operation. They may help, but what the operation
   does is shown above them. If the two disagree, do not sign: ask.
4. If one of your keys is asked to sign, press *Sign and save a copy…* and save the copy. Send that
   file back to whoever collects the signatures, by any means (USB stick, email, chat). It holds
   no secret.

The app refuses a file carrying a signature by someone who is not a signer. Such a file was changed,
or mixed up with another: ask for a fresh copy.

## Combine signed copies

Whoever collects the signatures opens one copy, presses *Add signed copies…* and picks the others,
then *Save the merged operation…*. Once there are enough signatures, it says so. A copy of a
different operation is refused.

## Submit (role apps)

In the Reserve, Admin, Registrar or Genesis app, a complete operation shows *Submit to the chain*.
The app sends it first, then looks for it in blocks it checks back to the network card's block 0 itself, so a
node cannot say it landed when it did not. It reads down from the beacon's signed tip, page by page, each page
linked by hash to the one above, to the last block before the operation's window opened, showing how far it
has got; then it follows new blocks up until the window has passed. The chain admits a record only into a block
whose slot lies in its window, so the app compares slots, as the chain does.

- Found: "In a block, checked back to block 0: done." A new block is not final yet; the chain makes it final as
  it goes on.
- Not found in any block from before its window opened to past its end: it did not land, and you can make it
  again.
- Not all the blocks could be checked (the node stopped answering, or more than half an hour passed after the
  window ended): it says it does not know. Check on another node before making it again.
- A batch with only some of its transfers in a block names the ones that landed and the ones that did not. Make
  only the missing ones again, never the whole batch.
- The node refuses a record when it is sent (short of funds, say): that is the node's word, and the record can
  still land until its window ends. The app watches the records the node took and names the refused ones with
  the node's reason. Check on another node before making them again.
- A record with no idempotent id has no window the chain checks, so the app never says it did not land.

A recovery is looked for on the chain itself: its new admin set pending or applied. It did not land once the
checked tip's slot is past the window's end. Sending again is harmless: it is the same record, and the chain
refuses the copy. Without a network card (a file reviewed only), the app can say only what the node says, and
says so.
