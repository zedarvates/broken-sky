# Auction house · Hôtel des ventes

For the separate Odycer server, see [Alder, administration and mail](HDV_ODYCER.md). In realm mode enter **/auction** or **/hdv** followed by an optional item name. The bag has no market shortcut. Escape leaves search editing first, then closes the window. Solo is a read-only preview. Trading requires a joined Unreal realm running the same code.

## Player rules

* Buy a whole lot at its posted price in silver. Click the action and confirm. Use Refresh for listings from other players. The chart shows up to twelve current unit prices in ascending order.
* Sell from a bag slot. Pick quantity, unit price and 2, 8 or 24 hours. Quick undercuts the lowest price by one silver, with a floor of one. Market uses the upper median. Patient uses the highest ask. No fee or deposit.
* Keep the stack in place and stay connected. A listing is an offer, with no escrow. The realm checks the slot again on request. Disconnect, pawn change, insufficient stock at validation, expiry or realm restart ends the offer. Withdraw it from My listings. Limit of one lot per slot, eight per seller and 48 per world.
* Favorites are local to the window instance. History shows the last 50 confirmed purchases and sales in this world session. There are no timed bids or historical price feeds. A failed save can remove an offer. Check the bag and refresh before relisting.

## Verification

Run the standard build, then from the repository root:

    pwsh -File game/Tools/run_game.ps1 -Test Tools/Tests/market.txt -Width 1280 -Height 720 -Extra -culture=fr
    pwsh -File game/Tools/run_game.ps1 -Test Tools/Tests/smoke.txt -Extra -RenderOffscreen

Inspect all shots, completion, errors and BSUIExpect. Compare the bag header with the same setup on the baseline. Verify focus, search, close and disabled posting. Repeat with two disposable realm characters. Post three tusks at four silver, verify a 12 silver transfer in both directions and three tusks transferred exactly once after reconnect. Test a stale second purchase, own withdrawal, another player attempting withdrawal, seller disconnect, stack changes, full bag, insufficient silver, busy save and active P2P trade. Verify failed requests leave both balances unchanged.

## Odycer integration prompt

> Read docs/ODYCER_FULL_AUTHORITY.md and inspect the active Zig Server V2 auction handlers, catalogue and bridge. Map Broken Sky item IDs, stacks and silver to the authenticated hero. Implement and test capability discovery, listing snapshots, idempotent escrow, purchase, cancellation, expiry and recovery with two clients and reconnects. Keep unadvertised capabilities disabled. Never settle an Odycer trade in Unreal. Verify the availability and semantics of bidding, fees and historical samples before exposing them. Document evidence and remaining gaps without deploying.
