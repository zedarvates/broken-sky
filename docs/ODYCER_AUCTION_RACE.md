# West Field · one seller and two buyers

Use a private PostgreSQL test database, an isolated Zig world with durable settlement,
the local accounts service and three disposable accounts. Do not point the probe
at existing characters. The probe posts real items and spends test currency.

## Prepare the three clients

1. Use the same West Field grid and catalog for all three heroes. On separate
   sessions complete Hegga's welcome quest at Maera. Check that each hero has
   five silver and one stack of two Millwheel Loaves. Away from Alder, a normal
   player's market request must return `distant`.
2. Walk to Alder using the route in `server/odycer/zone.py`. Log out and re-enter
   with the same heroes. Check identity, position, quest journal and inventory.
   Start the probe with fresh economic sequences, no open listings and empty
   inboxes. Use the default deposit and secure-zone sale rates.
3. Pass three independent `LocalAccount` objects to the probe in seller, buyer A,
   buyer B order. The callback must log out all clients, sign in again, select
   the same characters in the same order, and return the new clients before
   any shop or auction request. The callback can check the journal and inventory.

```python
from server.odycer.auction_race import exercise

report = exercise(clients, reconnect, disposable=True)
```

The two buyer threads wait at a barrier after both see the same listing. This
synchronizes requests at the client. The server may serialize them. The probe
never resubmits a purchase after a missing response. If interrupted, inspect the
escrow, purchase receipt, mail attachments and bags before another run.

| After claiming and reconnecting | Silver | Loaves |
| --- | ---: | ---: |
| Seller | 6 | 0 |
| Successful buyer | 3 | 4 |
| Other buyer | 5 | 2 |

The seller pays a one-silver deposit. The two-silver sale rounds down to zero
sale tax. The winner must receive the original instance. Check that exactly one
sold escrow and one buyout link the expected characters, that both attachments
have claim timestamps, and that no third attachment exists in the fresh database.
The unsuccessful buyer must receive neither parcel. Repeating each legitimate
claim must leave all three inventories unchanged.

Run the scripted response tests with
`python -B -m unittest server.odycer.test_auction_race`. These cover both winners
and injected faults. They do not start Zig or verify the UI.

## Further integration

> In a private West Field fixture, keep the same checks and run twenty distinct
> lots. Test a lost response after purchase, a full bag, concurrent withdrawal,
> and a cold restart separately. Compare the three Unreal screens to the server
> receipts. Keep immediate buyout separate from unsupported bidding modes. Use
> fresh test accounts, retain evidence and do not deploy.
