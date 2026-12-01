# Enclosure

The wall back box (#231). So far: a printable stand-in for the populated
carrier board, to hold against the panel and see where it fits before the
box is drawn.

![Carrier mock-up](carrier-mockup.png)

## Carrier mock-up

`carrier-mockup.stl` is the carrier's real outline and M3 holes with a plain
block over each part, as tall as the part. It shows the space each part
claims, not its shape. Print it board side down; no supports are needed.

Besides the parts themselves it includes space for:

| What | Block | Height above board |
| --- | --- | --- |
| Pico and sensor board on their sockets | over U1's sockets | 25 mm |
| Display ribbon plug and its fold | over J2 | 21 mm |
| Brightness lead plug and wire bend | over J3 | 17 mm |
| Keypad ribbon socket and its fold | over J4 | 12 mm |

The 5 V regulator U3 is next tallest, at 10.5 mm. Through-hole pins stick out
up to 4.8 mm below the board, so its standoffs must be at least 5 mm tall.
The whole board needs about 31 mm of depth: 4.8 mm below, 1.6 mm of board
and 25 mm above.

The allowances are estimates and are named at the top of
`carrier_mockup.py`, as are the Pico stack's sizes. Change them there and
rebuild.

## How the files fit together

| File | What it is |
| --- | --- |
| `export_carrier.py` | KiCad Python: writes `build/carrier.step` (the board with every part's 3D model) and `build/carrier-parts.json` (each part's outline). |
| `carrier_mockup.py` | FreeCAD: builds the mock-up from those and prints the heights. **Allowances live here.** |
| `render_mockup.py` | FreeCAD: draws `carrier-mockup.png`. |
| `carrier-mockup.stl`, `carrier-mockup.step`, `carrier-mockup.png` | Generated. |

After changing the carrier board or an allowance:

```powershell
& 'C:\Program Files\KiCad\10.0\bin\python.exe' export_carrier.py
& 'C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe' carrier_mockup.py
& 'C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe' render_mockup.py
```

## Still to do

- Measure the back of the panel: outline, the display and keypad boards
  behind it and their connectors, and the free area and depth for the
  carrier.
- Model the panel's back from those measurements and place the carrier on
  its standoffs.
- Draw the box (two parts on a 220 mm bed) around them.
