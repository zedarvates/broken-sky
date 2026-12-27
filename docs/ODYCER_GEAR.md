# Character equipment

Press C in West Field to open the compact sheet with 15 equipment slots.
The right panel starts closed. Use Details to show or hide it.
The bag, active item IDs, right-click removal and refresh all use the same
confirmed inventory. An empty frame does not create an item or grant stats.

| Area | From top to bottom or left to right |
|---|---|
| Left | Head 0, neck 1, shoulders 2, chest 3, wrists 7, hands 8 |
| Right | Waist 4, legs 5, feet 6, rings 9 and 10, trinket 12 |
| Below | Artifact (trinket 11), main hand 13, off hand 14 or archer quiver |

Artifact is the proposed display name for the first trinket position.
Zig also defines artifact as a quality, which is independent of slot 11.
The archer bow remains a main hand item. The class accessory uses
SM_ArcherQuiver on Gear_BackQuiver. There is no Zig quiver slot yet.
Do not store it as ranged 15, invent an inventory record, or show an
unverified arrow balance. The private kit currently admits the badge,
main weapon, knight shield, gloves, chest, trousers and boots. Additional
frames are reserved for future item templates and meshes.

The arrow service needs a server decision for both West Field quick_shot
and the native attack inside the private copy. Test depletion, no consumption
on cooldown, rejection, duplicate input, interrupted reload and reconnect
before enabling a balance or blocking shots in the UI.

## Compact character sheet

By default, C opens a 460-unit equipment frame. Details opens
a separate 332-unit panel on the right, with a gap of 8 units. Press
Details again or click the side cross to collapse it. The main cross
closes the character sheet. The model, slots and bag stay in place.
Reputations, currencies, titles and achievements keep their existing area.

The development probe -BSOdycerDetailsProbe supplements the armour
scenario. It clicks the real Slate controls, checks the hidden area,
captures Compact, Details and Closed, and then runs equipment removal
and re-equipping. Use the same character and camera within a run.
