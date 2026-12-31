import uuid

def uid():
    return str(uuid.uuid4())

nets = [
    (0, ""), (1, "GND"), (2, "+5V"), (3, "+3V3"),
    (4, "TFT_CS"), (5, "TFT_RST"), (6, "TFT_DC"),
    (7, "SPI_MOSI"), (8, "SPI_SCK"), (9, "SPI_MISO"), (10, "TOUCH_CS"),
    (11, "STEP_3V3"), (12, "DIR_3V3"), (13, "ENA_3V3"),
    (14, "PUL_PLUS"), (15, "DIR_PLUS"), (16, "ENA_PLUS"),
    (17, "ENC_CLK"), (18, "ENC_DT"), (19, "ENC_SW"),
    (20, "LIM_UPPER_RAW"), (21, "LIM_UPPER_3V3"),
    (22, "LIM_LOWER_RAW"), (23, "LIM_LOWER_3V3"),
    (24, "ESTOP_RAW"), (25, "ESTOP_3V3"),
]
net_map = {name: idx for idx, name in nets}

def net_str(name):
    return f'(net {net_map[name]} "{name}")'

lines = [
    '(kicad_pcb (version 20211014) (generator pcbnew)',
    '  (general (thickness 1.6))',
    '  (paper "A4")',
    '  (layers',
    '    (0 "F.Cu" signal)',
    '    (31 "B.Cu" signal)',
    '    (36 "B.SilkS" user "B.Silkscreen")',
    '    (37 "F.SilkS" user "F.Silkscreen")',
    '    (38 "B.Mask" user)',
    '    (39 "F.Mask" user)',
    '    (44 "Edge.Cuts" user)',
    '  )',
    '  (setup (pad_to_mask_clearance 0.05))',
]

for idx, name in nets:
    lines.append(f'  (net {idx} "{name}")')

# 95mm x 60mm Board Outline: (100, 100) to (195, 160)
x0, y0, x1, y1 = 100.0, 100.0, 195.0, 160.0
for (sx, sy), (ex, ey) in [((x0, y0), (x1, y0)), ((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)), ((x0, y1), (x0, y0))]:
    lines.append(f'  (gr_line (start {sx} {sy}) (end {ex} {ey}) (layer "Edge.Cuts") (width 0.15) (tstamp {uid()}))')

def add_fp(ref, val, x, y, rot, layer, pads, silk=None):
    sl = "F.SilkS" if layer == "F.Cu" else "B.SilkS"
    lines.append(f'  (footprint "Custom:{ref}" (layer "{layer}") (tedit {uid()}) (tstamp {uid()})')
    lines.append(f'    (at {x} {y} {rot})')
    lines.append(f'    (fp_text reference "{ref}" (at 0 -2.5) (layer "{sl}") (effects (font (size 1 1) (thickness 0.15))))')
    lines.append(f'    (fp_text value "{val}" (at 0 2.5) (layer "{sl}") (effects (font (size 1 1) (thickness 0.15))))')
    if silk:
        for (sx, sy), (ex, ey) in silk:
            lines.append(f'    (fp_line (start {sx} {sy}) (end {ex} {ey}) (layer "{sl}") (width 0.15))')
    for num, px, py, drill, sx, sy, shape, nname in pads:
        ns = net_str(nname) if nname else ""
        lines.append(f'    (pad "{num}" thru_hole {shape} (at {px} {py}) (size {sx} {sy}) (drill {drill}) (layers *.Cu *.Mask) {ns})')
    lines.append('  )')

# M3 Mounting Holes (4mm inset from corners)
for href, hx, hy in [("H1", 104.0, 104.0), ("H2", 191.0, 104.0), ("H3", 104.0, 156.0), ("H4", 191.0, 156.0)]:
    add_fp(href, "M3_Hole", hx, hy, 0, "F.Cu", [("1", 0, 0, 3.2, 6.0, 6.0, "circle", "GND")])

# J2: 1x14 TFT Header on TOP LAYER (F.Cu), RIGHT EDGE (x = 191.5, y = 130.0)
tft_nets = ["+3V3", "GND", "TFT_CS", "TFT_RST", "TFT_DC", "SPI_MOSI", "SPI_SCK", "+3V3", "SPI_MISO", "SPI_SCK", "TOUCH_CS", "SPI_MOSI", "SPI_MISO", ""]
j2_pads = [(str(i + 1), 0, round((i - 6.5) * 2.54, 3), 1.0, 1.7, 1.7, "rect" if i == 0 else "oval", n) for i, n in enumerate(tft_nets)]
add_fp("J2", "ILI9341_1x14", 191.5, 130.0, 0, "F.Cu", j2_pads, [((-1.27, -17.78), (1.27, -17.78)), ((1.27, -17.78), (1.27, 17.78)), ((1.27, 17.78), (-1.27, 17.78)), ((-1.27, 17.78), (-1.27, -17.78))])

# U1: Narrow 38-Pin ESP32 (22.86mm row spacing) on BOTTOM LAYER (B.Cu), USB at LEFT EDGE (x = 101.0)
# Top-view orientation (looking at screen; ESP32 mounted underneath with USB pointing left):
# Top row (y - 11.43): Pins 38 (left) -> 20 (right)
# Bottom row (y + 11.43): Pins 1 (left, square pad) -> 19 (right)
row_top = [("38","GND"),("37","SPI_MOSI"),("36",""),("35",""),("34",""),("33","TOUCH_CS"),("32","GND"),("31","SPI_MISO"),("30","SPI_SCK"),("29",""),("28",""),("27",""),("26","TFT_RST"),("25",""),("24","TFT_DC"),("23","TFT_CS"),("22",""),("21",""),("20","")]
row_bot = [("1","+3V3"),("2","ESTOP_3V3"),("3",""),("4",""),("5","LIM_UPPER_3V3"),("6","LIM_LOWER_3V3"),("7","ENC_CLK"),("8","ENC_DT"),("9","STEP_3V3"),("10","DIR_3V3"),("11","ENC_SW"),("12","ENA_3V3"),("13",""),("14","GND"),("15",""),("16",""),("17",""),("18",""),("19","+5V")]

u1_pads = [(p, round((i - 9) * 2.54, 3), -11.43, 1.0, 1.7, 1.7, "oval", n) for i, (p, n) in enumerate(row_top)]
u1_pads += [(p, round((i - 9) * 2.54, 3), 11.43, 1.0, 1.7, 1.7, "rect" if p == "1" else "oval", n) for i, (p, n) in enumerate(row_bot)]
add_fp("U1", "ESP32_38Pin_Narrow_USB_Left", 126.5, 130.0, 0, "B.Cu", u1_pads, [((-25.5, -12.7), (25.5, -12.7)), ((25.5, -12.7), (25.5, 12.7)), ((25.5, 12.7), (-25.5, 12.7)), ((-25.5, 12.7), (-25.5, -12.7))])

# U2: SN74AHCT125N (DIP-14) on BOTTOM LAYER (B.Cu) - centered between ESP32 and right TFT header
u2_l = [("1","GND"),("2","STEP_3V3"),("3","PUL_PLUS"),("4","GND"),("5","DIR_3V3"),("6","DIR_PLUS"),("7","GND")]
u2_r = [("14","+5V"),("13","GND"),("12","GND"),("11",""),("10","GND"),("9","ENA_3V3"),("8","ENA_PLUS")]
u2_pads = [(p, -3.81, round((3 - i) * 2.54, 3), 0.85, 1.6, 1.6, "rect" if p == "1" else "oval", n) for i, (p, n) in enumerate(u2_l)]
u2_pads += [(p, 3.81, round((3 - i) * 2.54, 3), 0.85, 1.6, 1.6, "oval", n) for i, (p, n) in enumerate(u2_r)]
add_fp("U2", "74AHCT125N", 168.0, 130.0, 0, "B.Cu", u2_pads, [((-4.5, -8.89), (4.5, -8.89)), ((4.5, -8.89), (4.5, 8.89)), ((4.5, 8.89), (-4.5, 8.89)), ((-4.5, 8.89), (-4.5, -8.89))])

# 5.08mm Screw Terminals on BOTTOM LAYER (B.Cu) - Top & Bottom Edges (Left edge kept completely clear for USB)
def term_pads(nl):
    return [(str(i + 1), round((i - (len(nl) - 1) / 2.0) * 5.08, 3), 0, 1.3, 2.4, 2.4, "rect" if i == 0 else "oval", n) for i, n in enumerate(nl)]

# Top Edge: J1 (5V Power), J3 (DM556 Driver), J6 (E-Stop Sense NC)
add_fp("J1", "PWR_5V_5.08mm", 118.0, 104.5, 0, "B.Cu", term_pads(["+5V", "GND"]), [((-5.08, -3.8), (5.08, -3.8)), ((5.08, -3.8), (5.08, 3.8)), ((5.08, 3.8), (-5.08, 3.8)), ((-5.08, 3.8), (-5.08, -3.8))])
add_fp("J3", "DM556_5.08mm", 145.0, 104.5, 0, "B.Cu", term_pads(["PUL_PLUS", "DIR_PLUS", "ENA_PLUS", "GND"]), [((-10.16, -3.8), (10.16, -3.8)), ((10.16, -3.8), (10.16, 3.8)), ((10.16, 3.8), (-10.16, 3.8)), ((-10.16, 3.8), (-10.16, -3.8))])
add_fp("J6", "ESTOP_5.08mm", 172.0, 104.5, 0, "B.Cu", term_pads(["ESTOP_RAW", "GND"]), [((-5.08, -3.8), (5.08, -3.8)), ((5.08, -3.8), (5.08, 3.8)), ((5.08, 3.8), (-5.08, 3.8)), ((-5.08, 3.8), (-5.08, -3.8))])

# Bottom Edge: J4 (Rotary Encoder) & J5 (Upper/Lower Limit Switches)
add_fp("J4", "ENC_5.08mm", 125.0, 155.5, 0, "B.Cu", term_pads(["ENC_CLK", "ENC_DT", "ENC_SW", "GND"]), [((-10.16, -3.8), (10.16, -3.8)), ((10.16, -3.8), (10.16, 3.8)), ((10.16, 3.8), (-10.16, 3.8)), ((-10.16, 3.8), (-10.16, -3.8))])
add_fp("J5", "LIMITS_5.08mm", 165.0, 155.5, 0, "B.Cu", term_pads(["LIM_UPPER_RAW", "GND", "LIM_LOWER_RAW", "GND"]), [((-10.16, -3.8), (10.16, -3.8)), ((10.16, -3.8), (10.16, 3.8)), ((10.16, 3.8), (-10.16, 3.8)), ((-10.16, 3.8), (-10.16, -3.8))])

# Through-Hole Resistors (7.62mm pitch) & Capacitors (2.54mm pitch) on BOTTOM LAYER
def add_2pin(ref, val, x, y, rot, pitch, n1, n2):
    add_fp(ref, val, x, y, rot, "B.Cu", [("1", round(-pitch/2.0, 3), 0, 0.85, 1.6, 1.6, "oval", n1), ("2", round(pitch/2.0, 3), 0, 0.85, 1.6, 1.6, "oval", n2)])

for ref, val, x, y, rot, p, n1, n2 in [
    ("R1", "10k", 116.0, 148.0, 0, 7.62, "ENC_CLK", "+3V3"),
    ("R2", "10k", 126.0, 148.0, 0, 7.62, "ENC_DT", "+3V3"),
    ("R3", "10k", 136.0, 148.0, 0, 7.62, "ENC_SW", "+3V3"),
    ("R4", "10k", 156.0, 148.0, 0, 7.62, "LIM_UPPER_RAW", "+3V3"),
    ("R5", "10k", 174.0, 148.0, 0, 7.62, "LIM_LOWER_RAW", "+3V3"),
    ("R6", "1k", 156.0, 145.0, 0, 7.62, "LIM_UPPER_RAW", "LIM_UPPER_3V3"),
    ("R7", "1k", 174.0, 145.0, 0, 7.62, "LIM_LOWER_RAW", "LIM_LOWER_3V3"),
    ("R8", "10k", 172.0, 113.0, 0, 7.62, "ESTOP_RAW", "+3V3"),
    ("R9", "1k", 172.0, 117.0, 0, 7.62, "ESTOP_RAW", "ESTOP_3V3"),
    ("C1", "100nF", 116.0, 145.0, 0, 2.54, "ENC_CLK", "GND"),
    ("C2", "100nF", 126.0, 145.0, 0, 2.54, "ENC_DT", "GND"),
    ("C3", "100nF", 136.0, 145.0, 0, 2.54, "ENC_SW", "GND"),
    ("C4", "100nF", 148.0, 145.0, 0, 2.54, "LIM_UPPER_3V3", "GND"),
    ("C5", "100nF", 182.0, 145.0, 0, 2.54, "LIM_LOWER_3V3", "GND"),
    ("C6", "100nF", 184.0, 112.0, 0, 2.54, "+3V3", "GND"),
    ("C7", "100nF", 160.0, 130.0, 90, 2.54, "+5V", "GND"),
    ("C8", "100uF", 128.0, 104.5, 0, 2.54, "+5V", "GND"),
    ("C9", "100nF", 172.0, 121.0, 0, 2.54, "ESTOP_3V3", "GND"),
]:
    add_2pin(ref, val, x, y, rot, p, n1, n2)

# Bottom GND Copper Pour
lines.append(f'  (zone (net 1) (net_name "GND") (layer "B.Cu") (tstamp {uid()}) (hatch edge 0.508) (connect_pads (clearance 0.3)) (min_thickness 0.25) (fill yes (thermal_gap 0.3) (thermal_bridge_width 0.4)) (polygon (pts (xy {x0} {y0}) (xy {x1} {y0}) (xy {x1} {y1}) (xy {x0} {y1}))))')
lines.append(')')

with open("DW735_Planer_DRO_Controller.kicad_pcb", "w") as f:
    f.write("\n".join(lines))
print("Created DW735_Planer_DRO_Controller.kicad_pcb with USB on the left edge")
