# Enclosure

The wall back box (#231). So far: a printable stand-in for the populated
carrier board, and a fit check that places it behind the panel before the
box is drawn.

![Carrier mock-up](carrier-mockup.png)

## Fit check

![Fit check](fit-check.png)

`fit_check.py` models the back of the panel as blocks measured from
photographs (to a few millimetres; each block is named at the top of the
script) and places the carrier behind the keypad, centred, with its USB-C
socket against the inside of the box's bottom wall.

| Result | mm |
| --- | --- |
| Carrier position, from the panel's top-left seen from behind | x 14.5–129.5, y 178–248 |
| Pico's lower end (air intake), across the bottom wall | x 22.5–46.5 |
| Standoff height above the keypad's back | 7 |
| Carrier board, behind the panel's front face | 27–28.6 |
| Tallest part (Pico stack), behind the front face | 55.6 |
| Display chassis, behind the front face | 47 |
| Box depth behind the front face, with 3 mm to spare | 59 |

`mount-plate.stl` is the matching test print: a 2 mm plate that rests on
the keypad's back, with a window for the keypad plug and four 7 mm
standoffs that take the carrier mock-up (M3 self-tapping). Print both, lay
the plate on the keypad and screw the mock-up on.

## Carrier mock-up

`carrier-mockup.stl` is the carrier's real outline and M3 holes with a plain
block over each part, as tall as the part. It shows the space each part
claims, not its shape. Print it board side down; no supports are needed.

Besides the parts themselves it includes space for:

| What | Block | Height above board |
| --- | --- | --- |
| Pico and sensor board on their sockets | over U1's sockets | 27 mm |
| Display ribbon plug and its fold | over J2 | 21 mm |
| Brightness lead plug and wire bend | over J3 | 17 mm |
| Keypad ribbon socket and its fold | over J4 | 12 mm |

The 5 V regulator U3 is next tallest, at 10.5 mm. Through-hole pins stick out
up to 4.8 mm below the board, so its standoffs must be at least 5 mm tall.
The whole board needs about 33 mm of depth: 4.8 mm below, 1.6 mm of board
and 27 mm above.

The allowances are estimates and are named at the top of
`carrier_mockup.py`, as are the Pico stack's sizes. Change them there and
rebuild.

## Rim gasket

![Rim gasket](gasket.png)

The box meets the panel's back along a rim. `gasket-top.stl` and
`gasket-bottom.stl` print that rim alone, 3 mm thick and 4 mm wide (the box
wall), so the outline and the six edge recesses can be checked against the
real panel in a short print. The panel is taller than the 220 mm bed, so
the rim comes in two halves that overlap in a half-lap across the middle;
glue or clamp them. Both print flat, lap side down, without supports.

Lay the panel face down and the gasket on its back. Check:

- the outline and recesses line up with the panel's edge;
- the rim sits flat on the bezel, clear of the display chassis 5 mm in.

Outline sizes and recess positions are named at the top of `gasket.py`.

## How the files fit together

| File | What it is |
| --- | --- |
| `export_carrier.py` | KiCad Python: writes `build/carrier.step` (the board with every part's 3D model) and `build/carrier-parts.json` (each part's outline). |
| `carrier_mockup.py` | FreeCAD: builds the mock-up from those and prints the heights. **Allowances live here.** |
| `render_mockup.py` | FreeCAD: draws `carrier-mockup.png`. |
| `fit_check.py` | FreeCAD: the panel's back, the carrier in place, the test plate, the clearances. **Panel measurements live here.** |
| `gasket.py` | FreeCAD: the rim gasket halves and `gasket.png`. **Panel outline lives here.** |
| `carrier-mockup.*`, `fit-check.*`, `mount-plate.stl`, `gasket*` | Generated. |

After changing the carrier board or an allowance:

```powershell
& 'C:\Program Files\KiCad\10.0\bin\python.exe' export_carrier.py
& 'C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe' carrier_mockup.py
& 'C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe' render_mockup.py
& 'C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe' fit_check.py
& 'C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe' gasket.py
```

## Still to do

- Confirm the photo measurements by test-fitting the prints.
- Draw the box (two parts on a 220 mm bed) around them, with a vent in the
  bottom wall under the Pico's lower end and one at the top, so air rises
  past the sensor board as a chimney (see the carrier README).
