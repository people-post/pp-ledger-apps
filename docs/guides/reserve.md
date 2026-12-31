# The Reserve app

The reserve holds the chain's supply. Its holders move tokens out of it: to the registrar, to
accounts, as agreed.

1. Under **New transfer**, the app shows the reserve's balance and how many of its holders must sign.
2. Type the account it goes to (its number: the registrar is 2), the amount, and the fee. The
   smallest fee the chain takes is filled in. Choose how many hours the signers have, at most a day
   unless the chain allows longer, and add notes for them if useful.
3. *Check the transfer* lists what the operation does, read from the operation itself: who pays,
   who receives, the amount, the fee, the total, and both accounts' balances before and after, as
   the chain proves them. *Make the operation file…* saves it and opens it for review; *Cancel*
   goes back to the form. Sign it yourself if you hold a reserve key.
4. Hand a copy to each other holder. Combine the signed copies they send back, then *Submit to the
   chain*.

Amounts are in the token's units, written with or without commas: "1,000,000" or "1.5" (the native
token has 6 decimals; more digits after the point are refused).
