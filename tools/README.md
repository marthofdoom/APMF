# tools

- `verified_addresses/` generates `native/VerifiedAddresses.h` from the unpacked executables (see `Docs/VERIFIED-ADDRESSES.md`).
- `esscheck.py <save.ess> <FFxxxxxx> ...` is the offline acceptance check of INVARIANTS #19: it lists every change form of a save that holds the RefID of a cast proxy id (the ids `APMF.log` prints in `[castproxy] save sweep`). A clean save prints `CLEAN`. Needs Python 3 with `lz4`.
- `weapon_enchant/weapon_enchant_test.cpp` is the host test of `native/core/WeaponEnchant.h` (a weapon hit's enchantment against the ch.8 gate). Build line in the file.
- `move_order/move_order_test.cpp` is the host test of the strict movement order's decision core and of the attack refusal while it travels (`native/core/MoveOrderLogic.h`, `MoveSuppressLogic.h`). Build line in the file.
- `fire_once/fire_once_test.cpp` is the host test of the ch.8b fire-once ledger (`native/core/FireOnce.h`, ABI v47). Build line in the file.
- `hold_activity/hold_activity_test.cpp` is the host test of the held engagement watchdog's activity reader (`native/core/HoldActivity.h`). Build line in the file.
- `carrier/carrier_test.cpp` is the host test of the ch.8b carrier row's decisions (`native/core/CarrierLogic.h`, ABI v50): the call-time flag refusals, the carrier row, the Script item admission and the magicka capacity verdict. Build line in the file.
- `itemless_rebuild/itemless_rebuild_test.cpp` is the host test of the pure parts of `native/core/EquipGate.h` (card 1dfcuabcr7c): the itemless rebuild ask's retry floor and the claim's product match. Build line in the file.
- `row_equip/row_equip_test.cpp` is the host test of the row equip admission's decision (`native/core/RowEquipLogic.h`) and of `native/core/LogDedupe.h`. Build line in the file.
- `self_blast/self_blast_test.cpp` is the host test of the ch.25 self blast party hold (`native/core/SelfBlast.h`). Build line in the file.
- `attack_mix/attack_mix_test.cpp` is the host test of the ch.18 prospective share rule (`native/core/AttackMixRule.h`, `kAtkMix_Prospective`). Its vector table is the one MFO's sim check copies verbatim. Build line in the file.
- `product_grant/product_grant_test.cpp` is the host test of a ch.8b claim's product as the client's own declared item (`native/core/ProductGrant.h`): the grant table, the same-client rule and the product hold (which hands a conjured weapon closes, and to whom). Build line in the file.
- `outfit_hold/outfit_hold_test.cpp` is the host test of the outfit seat's rules (`native/core/OutfitHold.h`): which of the engine's outfit changes wait for a conjured weapon, when each is made, and that none is made twice or lost. Build line in the file.
- `charge_guard/charge_guard_test.cpp` is the host test of the ch.8b charge guard's shape table and its concentration exclusion (`native/core/ChargeGuardLogic.h`). Build line in the file.
- `move_probe/move_probe_test.cpp` is the host test of the movement probes' arithmetic (`native/core/MoveProbeLogic.h`): displacement against the point, attack edges, the first step, the stand line, the line caps. Build line in the file.
- `item_road_census.py` checks which combat items ask the ch.17 deny when the combat AI picks one: it walks the RTTI of each executable and compares every class with the table in `Docs/HOOK-SITE-COVERAGE.md` 1b, with the vtables the seats register and with `native/VerifiedAddresses.h`. It exits 1 when a class has no row. Usage in the file. Needs the executables, so it is a local check.
