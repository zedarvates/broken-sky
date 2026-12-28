# West Field · Parallel loading and shield feedback

## What changed

During the original two-client load (`r1798464760`), the host lost its session before world entry. The game server recorded an expired connection and a pending final capture. Starting the two clients one after the other worked. A four-second delay before sending the first transport ping left at most one second for the maintenance sweep and scheduling before the five-second game transport timeout.

The gateway now sends transport pings from the first second of inactivity, including before entry. The reply never refreshes the 60-second HTTP inactivity clock. A broken transport still closes independently. The two-link test in [test_odycer_loading.py](../../server/accounts/tests/test_odycer_loading.py) introduces a late sweep at 5.3 seconds and checks both expiry and peer isolation.

The old knight capture (`r1798458882`, `Dawnglade-unarmed.png`) showed **2 Millwheel Loaf** above **Unequipped**. The off-hand shield had moved correctly. A right-click in the character sheet sent the right instance but left the cursor on another row. The [bag](../../game/Source/BrokenSky/Net/BSOdycerBag.cpp) now selects that row so inventory refresh can recover the same instance by ID. Hovering another item shows its own action. Selecting an item or paging through the bag clears the previous result.

## Repeat on a private realm

Use the [visual guide](GUIDE.md) and two disposable West Field accounts. Use a fresh fixture per scenario. Start two unattended offscreen Development clients at 1280 × 720, with separate user directories and both sessions ready. Launch the second immediately, before the first is admitted. Record launch times and the first transport replies without sending extra requests. Require both admissions, no session loss, clean client exits and normal fixture shutdown.

1. Follow the Friends protocol in the guide. Verify refusal without movement or delay, then a confirmed visit with a cooldown on the visitor only.
2. With the knight at Alder, run `-BSOdycerShop -BSOdycerBagInputProbe` alongside `-BSOdycerResumeProbe -BSOdycerOriginalBag`. Compare the off-hand slot, shield, bread count and tooltip in the two Dawnglade captures. Require the two slot 14 confirmations, all four equipment replies and independent inventory readback.
3. Restart the private game server after both heroes have left. Reconnect both accounts over fresh TLS, verify the party and inventories, then run the F1 and F10 paired scenario. Keep time spent waiting for previous sessions to close separate from the launch gap.

## Integration prompt

> In two private West Field clients, compare the account gateway's first transport heartbeat with the first world entry. Keep the 60-second idle limit and the server's admission policy. Test one slow connection while its peer enters. Check shield and consumable feedback in English and French after inventory reordering. Keep credentials and profile data out of the report.
