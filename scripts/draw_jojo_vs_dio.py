#!/usr/bin/env python3
"""Draw the iconic 'JoJo (Jotaro) vs DIO' Cairo street confrontation in Krita via Krita MCP."""

import math
import sys
from pathlib import Path

sys.path.insert(0, "/storage/emulated/0/Documents/Mod/krita-mcp")
from krita_mcp_server import send_krita_command

W, H = 1200, 1600
VP_X, VP_Y = 565, 1055  # 1-point perspective vanishing point between DIO and Jotaro


def mcp(cmd: str, params: dict) -> dict:
    return send_krita_command(cmd, params, timeout=60.0)


def build_sky_and_screentone() -> None:
    mcp("create_layer", {"name": "01_Sky_And_Screentone", "type": "paintlayer"})
    shapes = [
        # Dramatic JoJo twilight-to-ochre sky gradient
        {
            "kind": "fill",
            "gradient": {
                "type": "linear",
                "x1": 0,
                "y1": 0,
                "x2": 0,
                "y2": 1120,
                "stops": [
                    {"pos": 0.0, "color": "#160d2e"},
                    {"pos": 0.35, "color": "#3c1e5c"},
                    {"pos": 0.68, "color": "#9b3b6e"},
                    {"pos": 0.88, "color": "#e07a5f"},
                    {"pos": 1.0, "color": "#f4c97a"},
                ],
            },
        },
        # Lower ground base wash
        {
            "kind": "rect",
            "x": 0,
            "y": 1040,
            "width": W,
            "height": H - 1040,
            "fill_color": "#262230",
        },
        # Distant golden horizon glow behind vanishing point
        {
            "kind": "ellipse",
            "x": VP_X - 280,
            "y": VP_Y - 220,
            "width": 560,
            "height": 340,
            "opacity": 0.65,
            "gradient": {
                "type": "radial",
                "cx": VP_X,
                "cy": VP_Y - 60,
                "radius": 280,
                "stops": [
                    {"pos": 0.0, "color": "#fff3b0"},
                    {"pos": 0.5, "color": "#f7b267"},
                    {"pos": 1.0, "color": "#9b3b6e"},
                ],
            },
        },
    ]

    # Procedural manga halftone screentone dots in upper sky
    for row_idx, y in enumerate(range(60, 740, 26)):
        t = 1.0 - (y - 60) / 680.0
        r = 1.8 + 4.8 * (t ** 1.3)
        offset_x = 13 if (row_idx % 2 == 1) else 0
        for x in range(55 + offset_x, W - 55, 26):
            shapes.append(
                {
                    "kind": "ellipse",
                    "x": x - r,
                    "y": y - r,
                    "width": 2 * r,
                    "height": 2 * r,
                    "fill_color": "#0b0714",
                    "opacity": 0.32 * t + 0.08,
                }
            )

    mcp("draw_shapes", {"layer_name": "01_Sky_And_Screentone", "shapes": shapes})


def build_cairo_street_bg() -> None:
    # 1-point perspective Cairo street, buildings, arches, balconies, streetlamps, cast shadows
    svg = f"""<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">
      <!-- Distant Cairo minaret & skyline silhouette -->
      <polygon points="465,1055 465,865 505,865 505,795 520,740 535,795 535,880 585,880 585,830 635,830 635,1055"
               fill="#2d1d3d" stroke="#110b1c" stroke-width="4"/>
      <polygon points="415,1055 415,910 470,910 470,1055" fill="#3a254d" stroke="#110b1c" stroke-width="3"/>

      <!-- Left Cairo building facade (perspective toward VP) -->
      <polygon points="35,45 430,835 430,1135 35,1340" fill="#d8b98a" stroke="#120e17" stroke-width="6" stroke-linejoin="round"/>
      <!-- Left building side shadow wall -->
      <polygon points="35,45 145,190 145,1275 35,1340" fill="#8f6f52" stroke="#120e17" stroke-width="5"/>
      <!-- Left arched windows (perspective rows) -->
      <polygon points="180,310 250,435 250,595 180,500" fill="#231a2c" stroke="#120e17" stroke-width="4"/>
      <polygon points="285,500 340,595 340,720 285,645" fill="#231a2c" stroke="#120e17" stroke-width="4"/>
      <polygon points="362,645 402,715 402,815 362,765" fill="#231a2c" stroke="#120e17" stroke-width="3"/>

      <polygon points="180,620 250,715 250,895 180,825" fill="#1e1526" stroke="#120e17" stroke-width="4"/>
      <polygon points="285,765 340,835 340,980 285,930" fill="#1e1526" stroke="#120e17" stroke-width="4"/>
      <polygon points="362,860 402,910 402,1025 362,990" fill="#1e1526" stroke="#120e17" stroke-width="3"/>

      <!-- Left balcony -->
      <polygon points="155,545 360,770 360,810 155,605" fill="#5e4638" stroke="#120e17" stroke-width="4"/>
      <line x1="155" y1="510" x2="360" y2="745" stroke="#120e17" stroke-width="4"/>
      <line x1="190" y1="525" x2="190" y2="575" stroke="#120e17" stroke-width="3"/>
      <line x1="235" y1="575" x2="235" y2="630" stroke="#120e17" stroke-width="3"/>
      <line x1="280" y1="630" x2="280" y2="685" stroke="#120e17" stroke-width="3"/>
      <line x1="325" y1="685" x2="325" y2="735" stroke="#120e17" stroke-width="3"/>

      <!-- Right Cairo building facade (perspective toward VP) -->
      <polygon points="1165,45 685,835 685,1135 1165,1340" fill="#c79e6b" stroke="#120e17" stroke-width="6" stroke-linejoin="round"/>
      <polygon points="1030,190 1165,45 1165,1340 1030,1275" fill="#70523c" stroke="#120e17" stroke-width="5"/>
      <!-- Right arched windows -->
      <polygon points="915,340 995,220 995,420 915,515" fill="#231a2c" stroke="#120e17" stroke-width="4"/>
      <polygon points="810,505 875,410 875,580 810,645" fill="#231a2c" stroke="#120e17" stroke-width="4"/>
      <polygon points="730,635 778,565 778,710 730,755" fill="#231a2c" stroke="#120e17" stroke-width="3"/>

      <polygon points="915,630 995,540 995,780 915,835" fill="#1b1424" stroke="#120e17" stroke-width="4"/>
      <polygon points="810,765 875,695 875,895 810,940" fill="#1b1424" stroke="#120e17" stroke-width="4"/>

      <!-- Street asphalt & sidewalks -->
      <polygon points="35,1340 430,1135 475,1135 120,1560 35,1560" fill="#6f6778" stroke="#120e17" stroke-width="5"/>
      <polygon points="1165,1340 685,1135 645,1135 1060,1560 1165,1560" fill="#605869" stroke="#120e17" stroke-width="5"/>
      <polygon points="120,1560 475,1135 645,1135 1060,1560" fill="#322d3d" stroke="#120e17" stroke-width="5"/>

      <!-- Perspective road dashed center line & cracks -->
      <polygon points="558,1135 568,1135 552,1230 532,1230" fill="#e5d4a1" opacity="0.7"/>
      <polygon points="520,1290 546,1290 515,1430 475,1430" fill="#e5d4a1" opacity="0.7"/>
      <line x1="565" y1="1055" x2="170" y2="1560" stroke="#1a1522" stroke-width="3" opacity="0.6"/>
      <line x1="565" y1="1055" x2="980" y2="1560" stroke="#1a1522" stroke-width="3" opacity="0.6"/>

      <!-- Vintage Cairo streetlamp on left sidewalk -->
      <line x1="92" y1="1360" x2="92" y2="790" stroke="#120e17" stroke-width="9"/>
      <path d="M 92 795 Q 92 745 142 750" fill="none" stroke="#120e17" stroke-width="7"/>
      <polygon points="128,750 160,750 151,788 137,788" fill="#fff1a8" stroke="#120e17" stroke-width="4"/>

      <!-- Heavy ink cross-hatching on building shadows -->
      <line x1="55" y1="220" x2="135" y2="300" stroke="#120e17" stroke-width="3"/>
      <line x1="55" y1="260" x2="135" y2="340" stroke="#120e17" stroke-width="3"/>
      <line x1="55" y1="300" x2="135" y2="380" stroke="#120e17" stroke-width="3"/>
      <line x1="55" y1="340" x2="135" y2="420" stroke="#120e17" stroke-width="3"/>
      <line x1="1045" y1="220" x2="1145" y2="310" stroke="#120e17" stroke-width="3"/>
      <line x1="1045" y1="260" x2="1145" y2="350" stroke="#120e17" stroke-width="3"/>
      <line x1="1045" y1="300" x2="1145" y2="390" stroke="#120e17" stroke-width="3"/>

      <!-- Dramatic long cast shadows from DIO & Jotaro -->
      <polygon points="245,1235 450,1235 550,1360 180,1410" fill="#120d1a" opacity="0.65"/>
      <polygon points="680,1510 1050,1510 1160,1560 560,1560" fill="#0d0914" opacity="0.75"/>
    </svg>"""
    mcp("add_vector_svg", {"layer_name": "02_Cairo_Street_BG", "svg": svg})


def build_action_speedlines() -> None:
    mcp("create_layer", {"name": "03_Action_Speedlines", "type": "paintlayer"})
    cx, cy = 565, 830
    shapes = []
    num_lines = 78
    for i in range(num_lines):
        ang = (2.0 * math.pi * i) / num_lines
        r_inner = 190 + (i % 4) * 55
        r_outer = 980
        x1 = cx + math.cos(ang) * r_inner
        y1 = cy + math.sin(ang) * r_inner
        x2 = cx + math.cos(ang) * r_outer
        y2 = cy + math.sin(ang) * r_outer
        is_white = (i % 5 == 0)
        shapes.append(
            {
                "kind": "line",
                "x1": x1,
                "y1": y1,
                "x2": x2,
                "y2": y2,
                "stroke_color": "#fff8e8" if is_white else "#0c0912",
                "stroke_width": 2.0 if is_white else (2.5 + (i % 3) * 1.8),
                "opacity": 0.42 if is_white else 0.55,
            }
        )
    mcp("draw_shapes", {"layer_name": "03_Action_Speedlines", "shapes": shapes})


def build_dio_vector() -> None:
    # DIO in midground-left, arrogant wide-armed stance facing Jotaro
    svg = """<svg xmlns="http://www.w3.org/2000/svg" width="1200" height="1600" viewBox="0 0 1200 1600">
      <!-- Menacing Golden-Violet Aura behind DIO -->
      <polygon points="340,460 390,520 450,490 435,585 520,630 465,715 505,825 445,910 475,1050 430,1245 255,1245 215,1060 235,900 165,805 210,700 155,610 245,565 235,495 300,520"
               fill="#f5b700" opacity="0.28"/>
      <polygon points="340,495 375,540 420,525 415,600 475,645 435,720 465,820 420,905 445,1040 410,1230 275,1230 240,1045 260,900 200,810 235,710 190,630 265,595 260,525 310,545"
               fill="#b5179e" opacity="0.22"/>

      <!-- DIO Back Jacket Coattails -->
      <polygon points="275,785 405,785 455,955 415,995 340,940 260,995 225,955"
               fill="#d9a404" stroke="#110e16" stroke-width="6" stroke-linejoin="round"/>

      <!-- DIO Left Leg (viewer's left) -->
      <polygon points="285,840 345,845 318,1040 285,1205 232,1200 250,1035"
               fill="#1e1b26" stroke="#110e16" stroke-width="6" stroke-linejoin="round"/>
      <!-- DIO Right Leg (viewer's right, planted forward) -->
      <polygon points="342,845 408,840 428,1030 458,1212 402,1218 370,1035"
               fill="#17141d" stroke="#110e16" stroke-width="6" stroke-linejoin="round"/>

      <!-- Green Heart Kneepads -->
      <polygon points="268,1015 292,1000 310,1018 286,1048 264,1028" fill="#2ec4b6" stroke="#110e16" stroke-width="4"/>
      <polygon points="382,1015 406,1000 424,1018 400,1048 378,1028" fill="#2ec4b6" stroke="#110e16" stroke-width="4"/>

      <!-- DIO Golden Curled Boots -->
      <polygon points="232,1185 288,1190 292,1232 198,1235 190,1212 224,1204"
               fill="#f4c430" stroke="#110e16" stroke-width="6" stroke-linejoin="round"/>
      <polygon points="400,1195 458,1190 495,1222 485,1238 396,1236"
               fill="#f4c430" stroke="#110e16" stroke-width="6" stroke-linejoin="round"/>

      <!-- DIO Dark Tank Top & Muscular Torso -->
      <polygon points="278,655 402,655 390,845 290,845"
               fill="#1a1721" stroke="#110e16" stroke-width="6" stroke-linejoin="round"/>
      <!-- Muscular chest/abs ink lines -->
      <path d="M 302 695 Q 340 720 378 695" fill="none" stroke="#453d56" stroke-width="4"/>
      <line x1="340" y1="712" x2="340" y2="815" stroke="#453d56" stroke-width="4"/>
      <line x1="316" y1="748" x2="364" y2="748" stroke="#453d56" stroke-width="3"/>
      <line x1="318" y1="778" x2="362" y2="778" stroke="#453d56" stroke-width="3"/>

      <!-- Green Heart Belt Buckle & Yellow Belt -->
      <rect x="288" y="828" width="104" height="22" fill="#e09f1f" stroke="#110e16" stroke-width="4"/>
      <polygon points="325,826 340,836 355,826 358,844 340,860 322,844" fill="#2ec4b6" stroke="#110e16" stroke-width="4"/>

      <!-- DIO Cropped Golden-Yellow Jacket (Left & Right halves + wide shoulders) -->
      <polygon points="242,648 312,640 315,792 268,788" fill="#f7c831" stroke="#110e16" stroke-width="6" stroke-linejoin="round"/>
      <polygon points="368,640 438,648 412,788 365,792" fill="#e0ab16" stroke="#110e16" stroke-width="6" stroke-linejoin="round"/>
      <!-- Jacket angular shade folds -->
      <polygon points="265,670 296,675 288,765 268,755" fill="#b8860b" opacity="0.65"/>
      <polygon points="382,670 422,665 405,765 376,770" fill="#9c7006" opacity="0.65"/>

      <!-- DIO Left Arm (outstretched arrogantly) -->
      <polygon points="244,650 185,712 162,795 198,805 225,735 270,685"
               fill="#f4c430" stroke="#110e16" stroke-width="6" stroke-linejoin="round"/>
      <polygon points="162,795 148,832 182,842 198,805" fill="#f2c6a0" stroke="#110e16" stroke-width="5"/>

      <!-- DIO Right Arm (raised/bent menacingly toward Jotaro) -->
      <polygon points="436,650 492,705 516,785 478,798 456,732 412,685"
               fill="#e0ab16" stroke="#110e16" stroke-width="6" stroke-linejoin="round"/>
      <polygon points="478,798 492,835 524,822 516,785" fill="#e3b188" stroke="#110e16" stroke-width="5"/>

      <!-- DIO Neck & Collar -->
      <polygon points="318,615 362,615 368,655 312,655" fill="#e8b890" stroke="#110e16" stroke-width="5"/>
      <polygon points="300,638 320,618 324,656" fill="#f7c831" stroke="#110e16" stroke-width="4"/>
      <polygon points="380,638 360,618 356,656" fill="#e0ab16" stroke="#110e16" stroke-width="4"/>

      <!-- DIO Wild Swept-Up Golden Blonde Hair -->
      <polygon points="292,555 272,515 304,522 308,482 336,506 355,472 372,508 402,486 394,528 422,522 396,568"
               fill="#ffd13b" stroke="#110e16" stroke-width="6" stroke-linejoin="round"/>

      <!-- DIO Head & Sharp Araki Face -->
      <polygon points="305,548 375,548 380,598 355,628 325,628 300,598"
               fill="#f5cba7" stroke="#110e16" stroke-width="5" stroke-linejoin="round"/>
      <!-- Emerald Headband + Heart Emblem -->
      <rect x="302" y="544" width="76" height="14" fill="#2ec4b6" stroke="#110e16" stroke-width="4"/>
      <polygon points="332,542 340,548 348,542 348,554 340,562 332,554" fill="#10988c" stroke="#110e16" stroke-width="3"/>
      <!-- Deep brow shadow, piercing eyes, smirk & cheek hatching -->
      <polygon points="306,558 374,558 370,574 310,574" fill="#231a29" opacity="0.72"/>
      <polygon points="315,575 332,578 328,585 316,582" fill="#ffffff" stroke="#110e16" stroke-width="2"/>
      <polygon points="348,578 365,575 364,582 352,585" fill="#ffffff" stroke="#110e16" stroke-width="2"/>
      <circle cx="324" cy="580" r="3" fill="#c9184a"/>
      <circle cx="356" cy="580" r="3" fill="#c9184a"/>
      <path d="M 326 608 Q 342 616 358 604" fill="none" stroke="#110e16" stroke-width="4" stroke-linecap="round"/>
      <line x1="310" y1="595" x2="322" y2="612" stroke="#110e16" stroke-width="2.5"/>
      <line x1="370" y1="595" x2="358" y2="612" stroke="#110e16" stroke-width="2.5"/>
    </svg>"""
    mcp("add_vector_svg", {"layer_name": "04_DIO_Vector", "svg": svg})


def build_jotaro_vector() -> None:
    # Jotaro in massive foreground-right 3/4 rear view striding toward DIO
    svg = """<svg xmlns="http://www.w3.org/2000/svg" width="1200" height="1600" viewBox="0 0 1200 1600">
      <!-- Deep Cool Indigo Aura behind Jotaro -->
      <polygon points="820,305 975,355 1075,540 1165,920 1150,1410 850,1555 620,1555 660,1150 615,780 650,520 710,360"
               fill="#3a0ca3" opacity="0.22"/>

      <!-- Jotaro Left Striding Leg (stepping forward toward DIO) -->
      <polygon points="735,1120 845,1135 795,1375 765,1540 655,1540 695,1350"
               fill="#151521" stroke="#08070d" stroke-width="7" stroke-linejoin="round"/>
      <!-- Jotaro Left Boot -->
      <polygon points="650,1495 768,1500 778,1552 605,1552 615,1520"
               fill="#0d0d14" stroke="#08070d" stroke-width="7" stroke-linejoin="round"/>

      <!-- Jotaro Right Trailing Leg -->
      <polygon points="865,1140 995,1120 1055,1370 1085,1545 965,1550 920,1360"
               fill="#10101a" stroke="#08070d" stroke-width="7" stroke-linejoin="round"/>
      <polygon points="960,1505 1085,1500 1105,1552 945,1552"
               fill="#08080e" stroke="#08070d" stroke-width="7" stroke-linejoin="round"/>

      <!-- Jotaro Billowing Long Dark Gakuran Coat (main silhouette) -->
      <polygon points="720,540 965,525 1065,635 1135,965 1148,1365 985,1415 885,1320 770,1370 675,1215 665,860 675,620"
               fill="#191926" stroke="#07060b" stroke-width="8" stroke-linejoin="round"/>

      <!-- Sharp Angular Coat Folds & Cyan/Slate Rim Highlights -->
      <polygon points="720,540 810,555 775,860 725,1180 675,1215 665,860 675,620"
               fill="#2a2d42" stroke="#07060b" stroke-width="5"/>
      <polygon points="965,525 1065,635 1135,965 1148,1365 1035,1385 1005,980 945,675"
               fill="#0e0e17" stroke="#07060b" stroke-width="5"/>
      <!-- Coat vertical crease ink strokes -->
      <polyline points="825,640 865,920 820,1260" fill="none" stroke="#07060b" stroke-width="6"/>
      <polyline points="905,620 965,940 985,1380" fill="none" stroke="#07060b" stroke-width="6"/>
      <polyline points="725,600 710,910 692,1185" fill="none" stroke="#4cc9f0" stroke-width="3" opacity="0.55"/>

      <!-- Jotaro Left Arm (reaching/striding forward) -->
      <polygon points="682,585 628,740 632,905 698,895 705,765 735,635"
               fill="#212233" stroke="#07060b" stroke-width="7" stroke-linejoin="round"/>
      <polygon points="632,905 625,960 678,968 698,895" fill="#d9ad8b" stroke="#07060b" stroke-width="6"/>

      <!-- Jotaro Tall Collar & Draped Heavy Gold Shoulder Chain -->
      <polygon points="728,510 895,500 925,585 715,595" fill="#14141f" stroke="#07060b" stroke-width="7"/>
      <!-- Gold Chain Links (iconic Jotaro detail) -->
      <path d="M 730 578 Q 770 670 845 640" fill="none" stroke="#07060b" stroke-width="18" stroke-linecap="round"/>
      <path d="M 730 578 Q 770 670 845 640" fill="none" stroke="#f4c430" stroke-width="11" stroke-linecap="round"/>
      <circle cx="744" cy="605" r="7" fill="#ffd166" stroke="#07060b" stroke-width="3"/>
      <circle cx="772" cy="634" r="7" fill="#ffd166" stroke="#07060b" stroke-width="3"/>
      <circle cx="806" cy="645" r="7" fill="#ffd166" stroke="#07060b" stroke-width="3"/>
      <circle cx="836" cy="640" r="7" fill="#ffd166" stroke="#07060b" stroke-width="3"/>

      <!-- Jotaro Neck & Jawline Profile (looking left at DIO) -->
      <polygon points="738,445 835,445 848,525 742,525" fill="#cfa07e" stroke="#07060b" stroke-width="6"/>
      <polygon points="718,415 768,410 778,475 732,482 710,455" fill="#e2b493" stroke="#07060b" stroke-width="5"/>

      <!-- Jotaro Iconic Hat Merging Into Jagged Hair Spikes -->
      <polygon points="712,388 795,352 888,365 925,425 908,485 872,468 865,505 828,472 802,508 772,465 720,425"
               fill="#151520" stroke="#07060b" stroke-width="7" stroke-linejoin="round"/>
      <!-- Angled Cap Brim pointing menacingly toward DIO -->
      <polygon points="658,415 765,388 780,418 672,438" fill="#0d0d14" stroke="#07060b" stroke-width="6" stroke-linejoin="round"/>
      <!-- Gold Cap Emblem Pins -->
      <circle cx="745" cy="392" r="9" fill="#f4c430" stroke="#07060b" stroke-width="3"/>
      <polygon points="764,376 782,374 784,394 766,396" fill="#f4c430" stroke="#07060b" stroke-width="3"/>
      <!-- Sharp white rim highlight on cap -->
      <polyline points="722,385 796,356 882,369" fill="none" stroke="#72efdd" stroke-width="3" opacity="0.65"/>
    </svg>"""
    mcp("add_vector_svg", {"layer_name": "05_Jotaro_Vector", "svg": svg})


def gogogo_path(x: float, y: float, s: float, rot: float = 0.0) -> str:
    # Hand-crafted jagged JoJo katakana ゴ + dakuten ゛
    # Base box ~ 100x100 scaled by s and rotated
    return f"""<g transform="translate({x},{y}) rotate({rot}) scale({s})">
      <!-- Main ゴ body -->
      <polygon points="6,10 82,4 74,78 4,84 8,66 56,62 60,24 10,28"
               fill="#c026d3" stroke="#09050f" stroke-width="6" stroke-linejoin="miter"/>
      <!-- Inner highlight bevel -->
      <polyline points="14,17 72,12 67,68" fill="none" stroke="#f5d0fe" stroke-width="2.5" opacity="0.8"/>
      <!-- Dakuten ゛ -->
      <polygon points="84,0 98,-8 104,14 88,20" fill="#d946ef" stroke="#09050f" stroke-width="5"/>
      <polygon points="94,24 108,16 114,38 98,44" fill="#d946ef" stroke="#09050f" stroke-width="5"/>
    </g>"""


def build_menacing_gogogo() -> None:
    svg = f"""<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">
      {gogogo_path(95, 585, 0.95, -12)}
      {gogogo_path(130, 860, 0.72, -6)}
      {gogogo_path(965, 215, 1.35, 9)}
      {gogogo_path(930, 420, 0.95, 14)}
      {gogogo_path(555, 560, 0.85, -8)}
      {gogogo_path(470, 1285, 1.05, -10)}
    </svg>"""
    mcp("add_vector_svg", {"layer_name": "06_Menacing_Gogogo", "svg": svg})


def build_panel_and_dialogue() -> None:
    # 1. Manga white margin + bold black panel frame
    mcp("create_layer", {"name": "07_Panel_And_Dialogue", "type": "paintlayer"})
    shapes = [
        # Outer white manga page borders (42px margin)
        {"kind": "rect", "x": 0, "y": 0, "width": W, "height": 42, "fill_color": "#ffffff"},
        {"kind": "rect", "x": 0, "y": H - 42, "width": W, "height": 42, "fill_color": "#ffffff"},
        {"kind": "rect", "x": 0, "y": 0, "width": 42, "height": H, "fill_color": "#ffffff"},
        {"kind": "rect", "x": W - 42, "y": 0, "width": 42, "height": H, "fill_color": "#ffffff"},
        # Crisp black manga panel frame
        {
            "kind": "rect",
            "x": 42,
            "y": 42,
            "width": W - 84,
            "height": H - 84,
            "stroke_color": "#09070d",
            "stroke_width": 10,
        },
        # DIO Speech Bubble (Top-Left, clear of DIO's head)
        {
            "kind": "ellipse",
            "x": 68,
            "y": 78,
            "width": 500,
            "height": 235,
            "fill_color": "#ffffff",
            "stroke_color": "#09070d",
            "stroke_width": 7,
        },
        # Bubble pointer toward DIO
        {
            "kind": "polygon",
            "points": [{"x": 285, "y": 302}, {"x": 355, "y": 455}, {"x": 352, "y": 295}],
            "fill_color": "#ffffff",
            "stroke_color": "#09070d",
            "stroke_width": 6,
        },
        # Cover inner stroke line where pointer meets bubble
        {
            "kind": "ellipse",
            "x": 74,
            "y": 84,
            "width": 488,
            "height": 223,
            "fill_color": "#ffffff",
        },
        {
            "kind": "text",
            "x": 152,
            "y": 116,
            "width": 370,
            "height": 50,
            "text": "Oh? You're",
            "color": "#0b0910",
            "font_size": 40,
            "bold": True,
        },
        {
            "kind": "text",
            "x": 152,
            "y": 168,
            "width": 370,
            "height": 50,
            "text": "approaching me?",
            "color": "#0b0910",
            "font_size": 38,
            "bold": True,
        },
        {
            "kind": "text",
            "x": 156,
            "y": 230,
            "width": 360,
            "height": 40,
            "text": "Instead of running away?",
            "color": "#4b4459",
            "font_size": 24,
            "italic": True,
        },
        # Jotaro Speech Bubble (Bottom-Left/Center, clear of Jotaro's coat)
        {
            "kind": "rect",
            "x": 75,
            "y": 1350,
            "width": 470,
            "height": 185,
            "radius": 45,
            "fill_color": "#ffffff",
            "stroke_color": "#09070d",
            "stroke_width": 7,
        },
        {
            "kind": "polygon",
            "points": [{"x": 530, "y": 1410}, {"x": 650, "y": 1345}, {"x": 535, "y": 1465}],
            "fill_color": "#ffffff",
            "stroke_color": "#09070d",
            "stroke_width": 6,
        },
        {
            "kind": "rect",
            "x": 82,
            "y": 1357,
            "width": 456,
            "height": 171,
            "radius": 40,
            "fill_color": "#ffffff",
        },
        {
            "kind": "text",
            "x": 108,
            "y": 1380,
            "width": 415,
            "height": 48,
            "text": "I can't beat the",
            "color": "#0b0910",
            "font_size": 34,
            "bold": True,
        },
        {
            "kind": "text",
            "x": 108,
            "y": 1425,
            "width": 415,
            "height": 48,
            "text": "crap out of you",
            "color": "#0b0910",
            "font_size": 34,
            "bold": True,
        },
        {
            "kind": "text",
            "x": 108,
            "y": 1470,
            "width": 415,
            "height": 52,
            "text": "without getting closer.",
            "color": "#8b1e3f",
            "font_size": 34,
            "bold": True,
        },
    ]
    mcp("draw_shapes", {"layer_name": "07_Panel_And_Dialogue", "shapes": shapes})


def main() -> None:
    print("Creating JoJo vs DIO document...")
    mcp(
        "create_document",
        {
            "name": "JoJo_vs_DIO_Manga",
            "width": W,
            "height": H,
            "resolution": 300,
            "background_color": "#ffffff",
        },
    )
    build_sky_and_screentone()
    build_cairo_street_bg()
    build_action_speedlines()
    build_dio_vector()
    build_jotaro_vector()
    build_menacing_gogogo()
    build_panel_and_dialogue()
    mcp("control_ui_and_view", {"reset_zoom": True})
    print("Done rendering all 7 layers.")


if __name__ == "__main__":
    main()
