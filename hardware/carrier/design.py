"""MerlinCCU carrier board: every part and every connection, in one place.

The schematic (and later the board) is generated from this file, so a change
to the circuit is made here and both are regenerated. Each part lists its
pins by name (or by number where names repeat) and the net each one joins.

Parts are grouped into the blocks the README describes. Positions are on the
schematic sheet, in millimetres on the 2.54 mm grid.

Sources for the values chosen here:
- Planar EL320.256-F6/-FD6 Operations Manual 020-0352-00A (display J1/J2).
- WCH CH224 datasheet V2.0, section 5.2.1 (CFG1 56 kOhm = 15 V request) and
  section 7 (CH224A is the drop-in for the CH224K footprint).
- Microchip MCP45HVX1 datasheet DS20005304A (pinout table 3-1, I2C address
  '01111' + A1:A0, V+ >= VL).
- docs/schematic-pinout.md (keypad matrix pins and their Pico GPIO).
"""

from __future__ import annotations

from dataclasses import dataclass, field

G = 2.54  # Schematic grid.


@dataclass
class Part:
    """One symbol on the schematic and one footprint on the board."""

    ref: str
    lib_id: str
    value: str
    footprint: str
    at: tuple[float, float]
    pins: dict[str, str]
    rotation: int = 0
    no_connect: tuple[str, ...] = ()
    dnp: bool = False
    fields: dict[str, str] = field(default_factory=dict)


PARTS: list[Part] = []
NOTES: list[tuple[float, float, str]] = []


def add(*args, **kwargs) -> Part:
    part = Part(*args, **kwargs)
    PARTS.append(part)
    return part


R0603 = "Resistor_SMD:R_0603_1608Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"


def resistor(ref, value, x, y, a, b, **kw):
    """A horizontal resistor: net a on the left, net b on the right."""
    return add(ref, "Device:R", value, R0603, (x, y), {"1": a, "2": b}, rotation=90, **kw)


def capacitor(ref, value, x, y, a, b, footprint=C0603, **kw):
    """A horizontal capacitor: net a on the left, net b (usually GND) on the right."""
    return add(ref, "Device:C", value, footprint, (x, y), {"1": a, "2": b}, rotation=90, **kw)


# --- Power in: USB-C, PD request, protection ---------------------------------

NOTES.append((25.4, 22.86, "POWER IN\nUSB-C PD charger, 27 W or more. U2 asks for 15 V (R1 = 56k)."))

add("J1", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C power",
    "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12", (45.72, 66.04),
    {"VBUS": "VBUS", "CC1": "CC1", "CC2": "CC2", "D+": "USB_DP", "D-": "USB_DM",
     "GND": "GND", "SHIELD": "GND"},
    no_connect=("SBU1", "SBU2"))
add("F1", "Device:Polyfuse", "1.5A hold", "Fuse:Fuse_1812_4532Metric", (88.9, 50.8),
    {"1": "VBUS", "2": "VIN"}, rotation=90)
add("D2", "Diode:SMAJ20A", "SMAJ20CA", "Diode_SMD:D_SMA", (88.9, 63.5),
    {"1": "VIN", "2": "GND"})
capacitor("C1", "10u 25V", 88.9, 73.66, "VIN", "GND", footprint=C0805)
add("#FLG1", "power:PWR_FLAG", "PWR_FLAG", "", (101.6, 45.72), {"1": "VIN"})

add("U2", "Interface_USB:CH224K", "CH224A",
    "Package_SO:SSOP-10-1EP_3.9x4.9mm_P1mm_EP2.1x3.3mm", (139.7, 66.04),
    {"VDD": "VIN", "VBUS": "VIN", "CC1": "CC1", "CC2": "CC2", "DP": "USB_DP",
     "DM": "USB_DM", "CFG1": "PD_CFG1", "PG": "PD_GOOD_N", "GND": "GND"},
    no_connect=("CFG2", "CFG3"))
capacitor("C2", "1u 50V", 119.38, 96.52, "VIN", "GND")
resistor("R1", "56k", 119.38, 106.68, "PD_CFG1", "GND")

# --- 15 V switch for the display --------------------------------------------

NOTES.append((180.34, 22.86, "15 V TO THE DISPLAY\nQ1 closes only when U2 reports power good,\n"
              "so the display never sees 5 V on its 11-30 V input."))
add("Q1", "Transistor_FET:AO3401A", "AO3401A", "Package_TO_SOT_SMD:SOT-23", (203.2, 55.88),
    {"S": "VIN", "D": "V15", "G": "Q1_GATE"}, rotation=0)
resistor("R2", "10k", 185.42, 71.12, "VIN", "Q1_GATE")
resistor("R3", "10k", 185.42, 81.28, "Q1_GATE", "PD_GOOD_N")
add("C3", "Device:C_Polarized", "100u 25V", "Capacitor_SMD:CP_Elec_6.3x7.7", (226.06, 81.28),
    {"1": "V15", "2": "GND"}, rotation=90)

# --- 5 V regulator, Pico supply, supply sense -------------------------------

NOTES.append((25.4, 129.54, "5 V AND THE PICO\nU3 makes 5 V for the display logic (J2 pins 3-4) and the Pico.\n"
              "D1 lets the Pico's own USB be plugged in at the same time.\n"
              "R4/R5 scale VIN to GPIO26: 15 V reads 1.36 V."))
add("U3", "Converter_DCDC:R-78E5.0-1.0", "R-78E5.0-1.0",
    "Converter_DCDC:Converter_DCDC_RECOM_R-78E-0.5_THT", (50.8, 154.94),
    {"IN": "VIN", "OUT": "+5V", "GND": "GND"})
capacitor("C4", "10u 25V", 30.48, 172.72, "VIN", "GND", footprint=C0805)
capacitor("C5", "10u 25V", 71.12, 172.72, "+5V", "GND", footprint=C0805)
add("D1", "Diode:SS14", "SS14", "Diode_SMD:D_SMA", (96.52, 154.94),
    {"A": "+5V", "K": "VSYS"}, rotation=180)
add("#FLG2", "power:PWR_FLAG", "PWR_FLAG", "", (109.22, 147.32), {"1": "VSYS"})
resistor("R4", "100k", 50.8, 190.5, "VIN", "VIN_SENSE")
resistor("R5", "10k", 50.8, 200.66, "VIN_SENSE", "GND")
capacitor("C6", "100n", 50.8, 210.82, "VIN_SENSE", "GND")

# --- Pico 2 W (the Waveshare board plugs in between) -------------------------

NOTES.append((223.52, 129.54, "PICO 2 W\nThe Waveshare environment board plugs into these sockets\n"
              "and the Pico plugs on top of it; both use I2C on GPIO20/21."))
# Keypad connector pin -> Pico GPIO, as wired by the carrier. The firmware's
# default table (src/core/input.cpp) and docs/schematic-pinout.md match it.
# The order makes the tracks fan out without crossing: the ten pins on the
# keypad header's left run down the Pico's left side to GPIO15 (lowest)
# up to GPIO6, the five on its right down the right side to GPIO22 then
# GPIO19, 18, 17, 16.
KEYPAD_PIN_GPIO = {5: 15, 6: 14, 7: 13, 8: 12, 9: 11, 10: 10, 11: 9, 15: 8, 16: 7, 17: 6,
                   18: 22, 19: 19, 20: 18, 21: 17, 22: 16}
PICO = add("U1", "MCU_Module:RaspberryPi_Pico", "Pico 2 W + Waveshare sensor board",
           "Module:RaspberryPi_Pico_Common_THT", (279.4, 200.66),
           {"GPIO0": "DISP_ENABLE", "GPIO1": "DISP_LOWPOW", "GPIO2": "DISP_VID_MCU",
            "GPIO3": "DISP_VCLK_MCU", "GPIO4": "DISP_HS_MCU", "GPIO5": "DISP_VS_MCU",
            **{f"GPIO{gpio}": f"KP{pin:02d}_MCU" for pin, gpio in KEYPAD_PIN_GPIO.items()},
            "GPIO20": "I2C_SDA", "GPIO21": "I2C_SCL",
            "GPIO26_ADC0": "VIN_SENSE", "GPIO27_ADC1": "LAMP1_ON", "GPIO28_ADC2": "LAMP2_ON",
            "VSYS": "VSYS", "3V3": "+3V3", "GND": "GND", "AGND": "GND"},
           no_connect=("RUN", "3V3_EN", "VBUS", "ADC_VREF"))
resistor("R15", "4k7", 342.9, 154.94, "I2C_SDA", "+3V3", dnp=True)
resistor("R16", "4k7", 342.9, 165.1, "I2C_SCL", "+3V3", dnp=True)

# --- Display J1 ribbon -------------------------------------------------------

NOTES.append((391.16, 22.86, "DISPLAY J1 (16-way ribbon, pin n to pin n)\n"
              "Planar manual table 1. Inputs are HCT with 100R inside: 3.3 V is a valid high.\n"
              "_ENABLE: low or open = on. R12 holds it on while the Pico boots."))
add("J2", "Connector_Generic:Conn_02x08_Odd_Even", "Display J1",
    "Connector_IDC:IDC-Header_2x08_P2.54mm_Vertical", (515.62, 71.12),
    {"1": "V15", "2": "V15", "3": "+5V", "4": "+5V", "5": "DISP_EN_N",
     "6": "GND", "7": "DISP_TVID", "8": "GND", "9": "DISP_VS", "10": "GND",
     "11": "DISP_HS", "12": "GND", "13": "DISP_VCLK", "14": "GND", "15": "DISP_VID",
     "16": "GND"})
resistor("R7", "33R", 414.02, 50.8, "DISP_VID_MCU", "DISP_VID")
resistor("R8", "33R", 414.02, 60.96, "DISP_VCLK_MCU", "DISP_VCLK")
resistor("R9", "33R", 414.02, 71.12, "DISP_HS_MCU", "DISP_HS")
resistor("R10", "33R", 414.02, 81.28, "DISP_VS_MCU", "DISP_VS")
resistor("R6", "10k", 414.02, 91.44, "DISP_TVID", "GND")
resistor("R11", "1k", 414.02, 101.6, "DISP_ENABLE", "DISP_EN_N")
resistor("R12", "100k", 414.02, 111.76, "DISP_EN_N", "GND")

# --- Display J2: brightness and low power ------------------------------------

NOTES.append((391.16, 132.08, "DISPLAY J2 (4-way lead to Hirose DF1-4S-2.5R, pin n to pin n)\n"
              "U4 replaces the 50k log pot between LCa and LCb (manual p7).\n"
              "Open = full brightness. I2C address 0x3C (A1 = A0 = 0)."))
add("U4", "Potentiometer_Digital:MCP45HV51-ST", "MCP45HV51-503E/ST",
    "Package_SO:TSSOP-14_4.4x5mm_P0.65mm", (444.5, 190.5),
    {"VL": "+3V3", "V+": "VIN", "V-": "GND", "DGND": "GND", "SCL": "I2C_SCL",
     "SDA": "I2C_SDA", "A0": "GND", "A1": "GND", "~{WLAT}": "GND", "~{SHDN}": "+3V3",
     "NC": "GND", "P0A": "DISP_LCA", "P0W": "DISP_LCB"},
    no_connect=("P0B",))
capacitor("C7", "100n", 414.02, 228.6, "+3V3", "GND")
capacitor("C8", "100n 50V", 414.02, 238.76, "VIN", "GND")
add("J3", "Connector_Generic:Conn_01x04", "Display J2",
    "Connector_JST:JST_XH_B4B-XH-A_1x04_P2.50mm_Vertical", (535.94, 190.5),
    {"1": "DISP_LCA", "2": "DISP_LCB", "3": "GND", "4": "DISP_LOWPOW_N"})
add("Q2", "Transistor_FET:2N7002", "2N7002", "Package_TO_SOT_SMD:SOT-23", (510.54, 228.6),
    {"G": "DISP_LOWPOW", "D": "DISP_LOWPOW_N", "S": "GND"})
resistor("R13", "100k", 482.6, 243.84, "DISP_LOWPOW", "GND")

# --- Keypad ------------------------------------------------------------------

NOTES.append((25.4, 266.7, "KEYPAD (30-way 1.27 x 1.27 mm; cable to the TE 1-111196-9 at the keypad)\n"
              "Matrix lines per docs/schematic-pinout.md, each through 220R for protection.\n"
              "The unidentified pins go to J5 until #229 says what they are."))
KEYPAD_GPIO = KEYPAD_PIN_GPIO
SPARE_KEYPAD_PINS = (1, 2, 3, 4, 12, 13, 14, 23, 24, 25, 26, 27, 28, 29, 30)
keypad_pins = {}
for pin in range(1, 31):
    keypad_pins[str(pin)] = f"KP{pin:02d}"
add("J4", "Connector_Generic:Conn_02x15_Odd_Even", "Keypad",
    "Connector_PinHeader_1.27mm:PinHeader_2x15_P1.27mm_Vertical", (60.96, 322.58),
    keypad_pins)
for index, (pin, gpio) in enumerate(sorted(KEYPAD_GPIO.items())):
    column, row = divmod(index, 8)
    resistor(f"R{20 + index}", "220R", 116.84 + column * 71.12, 289.56 + row * 10.16,
             f"KP{pin:02d}", f"KP{pin:02d}_MCU")
spare = {}
for index, pin in enumerate(SPARE_KEYPAD_PINS):
    spare[str(index + 1)] = f"KP{pin:02d}"
spare["16"] = "GND"
add("J5", "Connector_Generic:Conn_02x08_Odd_Even", "Keypad spare pins",
    "Connector_PinHeader_2.54mm:PinHeader_2x08_P2.54mm_Vertical", (299.72, 322.58), spare)

# --- Lamp drivers ------------------------------------------------------------

NOTES.append((391.16, 274.32, "LAMP DRIVERS (fit once #229 identifies the lamps)\n"
              "Q3/Q4 switch the lamp's return to GND. JP1 picks the lamp supply:\n"
              "1-2 = 5 V, 2-3 = 15 V. Lamp current up to 1 A per channel."))
add("Q3", "Transistor_FET:AO3400A", "AO3400A", "Package_TO_SOT_SMD:SOT-23", (444.5, 317.5),
    {"G": "LAMP1_ON", "D": "LAMP1_N", "S": "GND"})
add("Q4", "Transistor_FET:AO3400A", "AO3400A", "Package_TO_SOT_SMD:SOT-23", (444.5, 350.52),
    {"G": "LAMP2_ON", "D": "LAMP2_N", "S": "GND"})
resistor("R17", "100k", 414.02, 337.82, "LAMP1_ON", "GND")
resistor("R18", "100k", 414.02, 370.84, "LAMP2_ON", "GND")
add("J6", "Connector_Generic:Conn_01x04", "Lamps",
    "Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical", (535.94, 325.12),
    {"1": "LAMP_V", "2": "LAMP1_N", "3": "LAMP2_N", "4": "GND"})
add("JP1", "Connector_Generic:Conn_01x03", "Lamp supply",
    "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical", (535.94, 358.14),
    {"1": "+5V", "2": "LAMP_V", "3": "V15"})

# --- Test points -------------------------------------------------------------

NOTES.append((101.6, 375.92, "TEST POINTS for bring-up before the Pico and the CCU are fitted.\n"
              "The supplies are otherwise only on the shrouded display header or the\n"
              "Pico socket; PD_GOOD_N is nowhere else. GND pads take a wire loop for a clip."))
TEST_POINT_PAD = "TestPoint:TestPoint_Pad_D1.5mm"
TEST_POINT_LOOP = "TestPoint:TestPoint_THTPad_D2.5mm_Drill1.2mm"
TEST_POINTS = (
    ("TP1", "GND", TEST_POINT_LOOP),
    ("TP2", "VBUS", TEST_POINT_PAD),
    ("TP3", "VIN", TEST_POINT_PAD),
    ("TP4", "PD_GOOD_N", TEST_POINT_PAD),
    ("TP5", "V15", TEST_POINT_PAD),
    ("TP6", "+5V", TEST_POINT_PAD),
    ("TP7", "VSYS", TEST_POINT_PAD),
    ("TP8", "+3V3", TEST_POINT_PAD),
    ("TP9", "GND", TEST_POINT_LOOP),
)
for index, (ref, net, footprint) in enumerate(TEST_POINTS):
    add(ref, "Connector:TestPoint", net, footprint, (101.6 + index * 15.24, 393.7), {"1": net})

# --- Mounting ----------------------------------------------------------------

for index in range(4):
    add(f"H{index + 1}", "Mechanical:MountingHole", "M3", "MountingHole:MountingHole_3.2mm_M3",
        (25.4 + index * 12.7, 388.62), {})

# --- What JLCPCB fits ----------------------------------------------------------

# LCSC part numbers, by (value, footprint). Checked against LCSC on 2026-11-30;
# stock moves, so confirm each when ordering. JLCPCB "basic" parts (no setup
# fee) are used where one fits.
LCSC_PARTS = {
    ("USB-C power", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12"): "C165948",
    ("1.5A hold", "Fuse:Fuse_1812_4532Metric"): "C20810",
    ("SMAJ20CA", "Diode_SMD:D_SMA"): "C223987",
    ("10u 25V", C0805): "C15850",
    ("CH224A", "Package_SO:SSOP-10-1EP_3.9x4.9mm_P1mm_EP2.1x3.3mm"): "C42459160",
    ("1u 50V", C0603): "C90540",
    ("56k", R0603): "C23206",
    ("AO3401A", "Package_TO_SOT_SMD:SOT-23"): "C15127",
    ("10k", R0603): "C25804",
    ("100u 25V", "Capacitor_SMD:CP_Elec_6.3x7.7"): "C970685",
    # YLPTEC's pin-compatible R-78E5.0-1.0 (7-36 V in); RECOM's own is out of stock.
    ("R-78E5.0-1.0", "Converter_DCDC:Converter_DCDC_RECOM_R-78E-0.5_THT"): "C22371890",
    ("SS14", "Diode_SMD:D_SMA"): "C2480",
    ("100k", R0603): "C25803",
    ("100n", C0603): "C1591",
    ("100n 50V", C0603): "C1591",
    ("4k7", R0603): "C23162",
    ("33R", R0603): "C23140",
    ("1k", R0603): "C21190",
    ("220R", R0603): "C22962",
    ("Display J1", "Connector_IDC:IDC-Header_2x08_P2.54mm_Vertical"): "C3406",
    ("MCP45HV51-503E/ST", "Package_SO:TSSOP-14_4.4x5mm_P0.65mm"): "C637120",
    ("Display J2", "Connector_JST:JST_XH_B4B-XH-A_1x04_P2.50mm_Vertical"): "C144395",
    ("2N7002", "Package_TO_SOT_SMD:SOT-23"): "C8545",
    ("Keypad", "Connector_PinHeader_1.27mm:PinHeader_2x15_P1.27mm_Vertical"): "C343640",
    ("Keypad spare pins", "Connector_PinHeader_2.54mm:PinHeader_2x08_P2.54mm_Vertical"): "C68234",
    ("AO3400A", "Package_TO_SOT_SMD:SOT-23"): "C20917",
    ("Lamps", "Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical"): "C32713270",
    ("Lamp supply", "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical"): "C49257",
}

# Not fitted by JLCPCB: the Pico and sensor board plug into sockets you fit.
NOT_ASSEMBLED = {"U1"}
# Symbols that are only a footprint, with no part to buy: mounting holes and
# test points.
BARE_FOOTPRINT_SYMBOLS = ("Mechanical:", "Connector:TestPoint")

for _part in PARTS:
    if (_part.value, _part.footprint) in LCSC_PARTS:
        _part.fields["LCSC"] = LCSC_PARTS[(_part.value, _part.footprint)]
