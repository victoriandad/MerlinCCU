# CCU Variants: Royal Navy and RAF

The Merlin's Cockpit Control Unit (CCU) exists in at least two versions,
told apart by the key legends. The units this firmware drives are the
**Royal Navy** version, which is the layout `keypad_matrix_config.h` and the
web keypad on `/preview` follow.

Reference photos of both are kept locally, not in the repository (their
copyright is not ours): `reference/photos/ccu-raf-variant.png` and
`reference/photos/ccu-rn-variant-for-sale.png`.

## Shared

- Top row: `ALERT`, two blank lamp keys, `TEST`, `BRT`, `DIM`.
- Five line-select keys each side of the display, a lamp above each column.
- `LTRS`, `BACK STEP`, left and right arrows on the function row.
- Letters A to Z with the digits 1 to 9 on J to X, `Ø` on the bottom row.
- `A COMM`, `D AMS`, `E MAINT`, `F IFF`.
- A slide catch either side of the keypad.

## Differences

| Key | Royal Navy (ours) | RAF |
| --- | --- | --- |
| Function row 5 | `/` | `DEL` |
| Function row 6 | `CLR` | `CLEAR` |
| B | `R NAV` | `NAV` |
| C | `PERF` | `PRF` |
| G | `TOTES` | `VUHF1` |
| H | `DSPLY` | `VUHF2` |
| I | `D LINK` | `VUHF3` |
| M | `SONICS` | `HF` |
| N | `RADAR` | `RDNV` |
| O | `ESM` | `DLINK` |
| S | `STORES` | `DF` |
| T | `ADS` | `GPWS` |
| U | (none) | `REC` |
| Y | `T NAV` | `DMG` |
| Z | `T DATA` | `FIX` |
| Bottom row 3 | `T FUNC` | `/` |
| Bottom row 4 | `.` | (blank) |
| Bottom row 6 | `SPC` | `SPACE` |

The Royal Navy legends (sonics, radar, ESM, stores, tactical navigation)
match the anti-submarine Merlin HM1/HM2; the RAF ones (V/UHF and HF radios,
direction finding, GPWS) match the support Merlin HC3.

The RAF bezel also has diagonal guide lines from the line-select keys to
the display; the Royal Navy one has short straight lines.
