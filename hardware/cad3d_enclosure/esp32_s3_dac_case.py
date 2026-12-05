#!/usr/bin/env python3
"""
Vỏ hộp in 3D (2 mảnh: Khay Đáy + Nắp Trên + Bản lắp ghép xem trước)
cho mạch ESP32-S3 SINE GEN v2.0 (100.0 x 76.0 mm).

Quy ước tọa độ CAD (cx, cy):
  - Gốc (0, 0) tại tâm PCB.
  - X: sang phải (-50 .. +50 mm), Y: lên trên (-38 .. +38 mm).
  - Chuyển đổi từ KiCad (kx, ky): cx = kx - 50.0, cy = 38.0 - ky.
  - Z = 0 tại mặt đáy ngoài của Khay Đáy.
"""

from pathlib import Path
from build123d import *

# ==============================================================================
# 1. THÔNG SỐ CƠ KHÍ & DUNG SAI IN 3D (Đơn vị: mm)
# ==============================================================================
PCB_X = 100.0
PCB_Y = 76.0
PCB_THICK = 1.6
PCB_CORNER_R = 3.0

CLEARANCE = 0.5          # Khe hở mỗi bên quanh PCB -> khoang trong 101.0 x 77.0 mm
WALL = 2.4               # Độ dày thành hộp
BASE_FLOOR = 2.0         # Độ dày đáy hộp
STANDOFF_H = 5.0         # Chiều cao trụ đỡ dưới PCB (thoáng chân hàn THT)
ABOVE_PCB_H = 11.5       # Khoảng trống phía trên mặt PCB đến mặt trong nắp
LID_THICK = 2.0          # Độ dày nắp trên
CHAMFER_EXT = 0.6        # Vát mép ngoài chống elephant foot

INNER_X = PCB_X + 2 * CLEARANCE          # 101.0
INNER_Y = PCB_Y + 2 * CLEARANCE          # 77.0
OUTER_X = INNER_X + 2 * WALL             # 105.8
OUTER_Y = INNER_Y + 2 * WALL             # 81.8
CORNER_IN_R = PCB_CORNER_R               # 3.0
CORNER_OUT_R = CORNER_IN_R + WALL        # 5.4

PCB_BOTTOM_Z = BASE_FLOOR + STANDOFF_H   # 7.0
PCB_TOP_Z = PCB_BOTTOM_Z + PCB_THICK     # 8.6
CASE_SPLIT_Z = PCB_TOP_Z + ABOVE_PCB_H   # 20.1 (mặt tiếp xúc Đáy & Nắp)
TOTAL_H = CASE_SPLIT_Z + LID_THICK       # 22.1

# 4 lỗ ốc M3 (H1..H4) - Bắt vít + bulông (ecu M3) cố định PCB trực tiếp vào Khay Đáy
MOUNT_HOLES = [
    (-45.5, 33.5),   # H1 (Trên-Trái)
    (45.5, 33.5),    # H2 (Trên-Phải)
    (-45.5, -33.5),  # H3 (Dưới-Trái)
    (45.5, -33.5),   # H4 (Dưới-Phải)
]
STANDOFF_OD = 6.8
M3_CLEAR_D = 3.4         # Lỗ xuyên M3 ở đáy (dùng vít M3x10 hoặc M3x12 + ecu M3 trên PCB)
M3_CBORE_D = 6.2         # Lỗ chìm đầu vít M3 ở mặt đáy ngoài
M3_CBORE_DEPTH = 2.6

# Cơ chế Nắp cài không cần vít (4 ngàm Snap-Fit + 2 khe cạy móng tay)
SNAP_BACK_XS = [-8.0, 18.0]       # 2 ngàm ở thành sau (+Y)
SNAP_FRONT_XS = [-25.0, 38.0]     # 2 ngàm ở thành trước (-Y)
SNAP_TAB_W = 10.0                 # Bề rộng mỗi lưỡi cài
SNAP_TAB_T = 1.5                  # Độ dày lưỡi cài (đủ dẻo để bóp/ấn tách nhẹ)
SNAP_TAB_LEN = 4.5                # Chiều dài lưỡi thò xuống từ mặt trong nắp
SNAP_CLEAR = 0.25                 # Khe hở lắp ghép giữa lưỡi và thành trong
SNAP_BUMP = 0.65                  # Độ nhô mấu chốt cài
SNAP_Z_CENTER = CASE_SPLIT_Z - 3.0  # Cao độ tâm chốt cài (17.1 mm)
PRY_NOTCH_W = 12.0                # Khe cạy móng tay mở nắp nhanh
PRY_NOTCH_H = 1.4

# LM7805 (U9) bẻ nằm ngang thò ra mép trên (cy = +38)
LM7805_X_MIN = -39.0             # Rộng 16.0 mm (dư ~3 mm mỗi bên thân TO-220 10.2 mm)
LM7805_X_MAX = -23.0
LM7805_Z_BOT = PCB_BOTTOM_Z      # 7.0 mm (hạ bằng đáy PCB tránh cấn chân bẻ chúi)

# J4 (4-CH OUT DC 1x06) - Khoang mở 2 mặt (trên + cạnh trước) cực dễ cắm
J4_X_MIN = 11.35
J4_X_MAX = 31.35
J4_Y_INNER = -28.5
J4_Z_BOT = PCB_BOTTOM_Z          # 7.0 mm (thoáng cho cả header đứng và bẻ góc 90°)

# Cổng J1 (USB-C) cạnh trái & J6 (Jack 3.5mm) cạnh phải
USB_Y_CENTER = 14.50
USB_SLOT_W = 14.0                # Rộng 14.0 mm vừa đầu bọc nhựa cáp USB-C dày
USB_CAP_W = 13.4                 # Gờ chụp trên nắp (dung sai 0.3 mm/bên)
USB_Z_BOT = PCB_BOTTOM_Z - 0.5   # 6.5 mm (hạ thấp tránh cấn mép dưới đầu bọc cáp)
USB_Z_TOP = 15.0                 # Khe cao 8.5 mm (6.5 .. 15.0 mm)

JACK_Y_CENTER = -20.00
JACK_SLOT_W = 10.5               # Rộng 10.5 mm vừa đầu cắm 3.5mm vỏ dày
JACK_CAP_W = 9.9
JACK_Z_BOT = PCB_TOP_Z - 1.5     # 7.1 mm
JACK_Z_TOP = 15.6                # Khe cao 8.5 mm (7.1 .. 15.6 mm)

# EC11 (SW4) & OLED 0.96" (J2)
EC11_POS = (0.0, -24.5)          # Cân hàng ngang với tâm OLED (-24.5)
EC11_HOLE_D = 7.5                # Ôm gọn cổ ren M7 / trục EC11
EC11_RECESS_D = 18.0             # Vòng chìm trang trí cho váy núm vặn Ø15-16mm
EC11_RECESS_DEPTH = 0.8          # Hạ bậc 0.8 mm -> trục nhô lên ~7.3 mm

OLED_POS = (-27.0, -24.5)        # Mở rộng cửa sổ OLED thoáng, không che mép hiển thị
OLED_WIN_W = 28.0
OLED_WIN_H = 22.0
OLED_WIN_R = 1.2

# 4 khe Header đứng (J3, J5, J8, J7): (cx, cy, w, h) - nới rộng 6.4 mm dễ cắm rút Dupont
HEADER_SLOTS = [
    (-45.50, 25.23, 6.4, 9.0),    # J3: VIN 1x02
    (-46.20, -2.12, 6.4, 20.5),   # J5: GPIO 1x07
    (-46.20, -19.90, 6.4, 15.5),  # J8: I2C+PWR 1x05 (còn cầu nhựa 2.0 mm tới OLED)
    (44.94, 9.31, 6.4, 28.5),     # J7: KEYPAD 1x10
]
HEADER_SLOT_R = 0.8

# 2 nút nhấn dẻo tích hợp (SW1 RST, SW2 BOOT) & 2 lỗ LED (D2, D3)
BTN_POSITIONS = [
    (27.85, 27.25),   # SW1 RST
    (38.05, 27.25),   # SW2 BOOT
]
BTN_PAD_SIZE = 6.6
BTN_GAP = 0.8
BTN_PLUNGER_D = 3.8
BTN_PLUNGER_Z_BOT = 14.9  # Đỉnh nút 6mm tại Z = 8.6 + 6.0 = 14.6 -> chừa 0.3 mm

LED_HOLES = [
    (-29.50, 9.50),   # D2 PWR
    (20.00, 30.00),   # D3 STAT
]
LED_HOLE_D = 2.6


# ==============================================================================
# 2. HÀM TIỆN ÍCH CẮT HÌNH CHỮ NHẬT THEO TỌA ĐỘ
# ==============================================================================
def cut_box_bounds(x0: float, x1: float, y0: float, y1: float, z0: float, z1: float):
    """Cắt khối hộp chữ nhật theo khoảng [x0..x1], [y0..y1], [z0..z1]."""
    cx = (x0 + x1) / 2.0
    cy = (y0 + y1) / 2.0
    w = x1 - x0
    h = y1 - y0
    with Locations((cx, cy, z0)):
        Box(w, h, z1 - z0, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)


# ==============================================================================
# 3. DỰNG KHAY ĐÁY (BOTTOM CASE)
# ==============================================================================
def build_bottom_case() -> Part:
    with BuildPart() as p:
        # Thân hộp ngoài + vát đáy Z=0 ngay khi chỉ có viền ngoài
        with BuildSketch(Plane.XY):
            RectangleRounded(OUTER_X, OUTER_Y, CORNER_OUT_R)
        extrude(amount=CASE_SPLIT_Z)
        bottom_edges = p.edges().filter_by_position(Axis.Z, -0.05, 0.05)
        chamfer(bottom_edges, length=CHAMFER_EXT)

        # Khoét lòng hộp
        with BuildSketch(Plane.XY.offset(BASE_FLOOR)):
            RectangleRounded(INNER_X, INNER_Y, CORNER_IN_R)
        extrude(amount=CASE_SPLIT_Z - BASE_FLOOR + 1.0, mode=Mode.SUBTRACT)

        # 4 trụ đỡ PCB (Standoffs)
        with BuildSketch(Plane.XY.offset(BASE_FLOOR)):
            with Locations(*MOUNT_HOLES):
                Circle(STANDOFF_OD / 2.0)
        extrude(amount=STANDOFF_H)

        # Lỗ xuyên M3 + lỗ chìm đầu vít ở đáy
        with BuildSketch(Plane.XY.offset(-0.5)):
            with Locations(*MOUNT_HOLES):
                Circle(M3_CLEAR_D / 2.0)
        extrude(amount=PCB_BOTTOM_Z + 1.0, mode=Mode.SUBTRACT)

        with BuildSketch(Plane.XY.offset(-0.1)):
            with Locations(*MOUNT_HOLES):
                Circle(M3_CBORE_D / 2.0)
        extrude(amount=M3_CBORE_DEPTH + 0.1, mode=Mode.SUBTRACT)

        # 1) Rãnh mở cho LM7805 (U9) ở thành sau (+Y)
        cut_box_bounds(
            LM7805_X_MIN, LM7805_X_MAX,
            INNER_Y / 2.0 - 0.5, OUTER_Y / 2.0 + 1.0,
            LM7805_Z_BOT, CASE_SPLIT_Z + 1.0,
        )

        # 2) Cửa mở cho J4 (4-CH OUT) ở thành trước (-Y)
        cut_box_bounds(
            J4_X_MIN, J4_X_MAX,
            -OUTER_Y / 2.0 - 1.0, -INNER_Y / 2.0 + 0.5,
            J4_Z_BOT, CASE_SPLIT_Z + 1.0,
        )

        # 3) Rãnh USB-C (J1) ở thành trái (-X)
        cut_box_bounds(
            -OUTER_X / 2.0 - 1.0, -INNER_X / 2.0 + 0.5,
            USB_Y_CENTER - USB_SLOT_W / 2.0, USB_Y_CENTER + USB_SLOT_W / 2.0,
            USB_Z_BOT, CASE_SPLIT_Z + 1.0,
        )

        # 4) Rãnh Jack 3.5mm (J6) ở thành phải (+X)
        cut_box_bounds(
            INNER_X / 2.0 - 0.5, OUTER_X / 2.0 + 1.0,
            JACK_Y_CENTER - JACK_SLOT_W / 2.0, JACK_Y_CENTER + JACK_SLOT_W / 2.0,
            JACK_Z_BOT, CASE_SPLIT_Z + 1.0,
        )

        # 5) 4 rãnh hõm cài nắp (Snap-Fit pockets) ở mặt trong thành sau (+Y) & thành trước (-Y)
        pocket_w = SNAP_TAB_W + 1.0
        pocket_d = SNAP_BUMP + 0.15
        pocket_h = 2.2
        for sx in SNAP_BACK_XS:
            with BuildSketch(Plane.YZ.offset(sx - pocket_w / 2.0)):
                with BuildLine():
                    y_in = INNER_Y / 2.0
                    p1 = (y_in - 0.1, SNAP_Z_CENTER - pocket_h / 2.0)
                    p2 = (y_in + pocket_d, SNAP_Z_CENTER - pocket_h / 2.0 + pocket_d)
                    p3 = (y_in + pocket_d, SNAP_Z_CENTER + pocket_h / 2.0 - pocket_d)
                    p4 = (y_in - 0.1, SNAP_Z_CENTER + pocket_h / 2.0)
                    Polyline(p1, p2, p3, p4, close=True)
                make_face()
            extrude(amount=pocket_w, mode=Mode.SUBTRACT)

        for sx in SNAP_FRONT_XS:
            with BuildSketch(Plane.YZ.offset(sx - pocket_w / 2.0)):
                with BuildLine():
                    y_in = -INNER_Y / 2.0
                    p1 = (y_in + 0.1, SNAP_Z_CENTER - pocket_h / 2.0)
                    p2 = (y_in - pocket_d, SNAP_Z_CENTER - pocket_h / 2.0 + pocket_d)
                    p3 = (y_in - pocket_d, SNAP_Z_CENTER + pocket_h / 2.0 - pocket_d)
                    p4 = (y_in + 0.1, SNAP_Z_CENTER + pocket_h / 2.0)
                    Polyline(p1, p2, p3, p4, close=True)
                make_face()
            extrude(amount=pocket_w, mode=Mode.SUBTRACT)

        # 6) 2 khe cạy móng tay mở nắp nhanh ở mép trên thành sau (+Y) & thành trước (-Y)
        cut_box_bounds(
            5.0 - PRY_NOTCH_W / 2.0, 5.0 + PRY_NOTCH_W / 2.0,
            INNER_Y / 2.0 + 0.8, OUTER_Y / 2.0 + 1.0,
            CASE_SPLIT_Z - PRY_NOTCH_H, CASE_SPLIT_Z + 1.0,
        )
        cut_box_bounds(
            -3.0 - PRY_NOTCH_W / 2.0, -3.0 + PRY_NOTCH_W / 2.0,
            -OUTER_Y / 2.0 - 1.0, -INNER_Y / 2.0 - 0.8,
            CASE_SPLIT_Z - PRY_NOTCH_H, CASE_SPLIT_Z + 1.0,
        )

    return p.part


# ==============================================================================
# 4. DỰNG NẮP TRÊN (TOP LID - SNAP-FIT KHÔNG CẦN VÍT)
# ==============================================================================
def build_top_lid_assembled() -> Part:
    with BuildPart() as p:
        # Tấm nắp chính (Z = CASE_SPLIT_Z .. TOTAL_H) + chamfer viền ngoài
        with BuildSketch(Plane.XY.offset(CASE_SPLIT_Z)):
            RectangleRounded(OUTER_X, OUTER_Y, CORNER_OUT_R)
        extrude(amount=LID_THICK)
        top_outer_edges = p.edges().filter_by_position(Axis.Z, TOTAL_H - 0.05, TOTAL_H + 0.05)
        chamfer(top_outer_edges, length=CHAMFER_EXT)

        # 4 lưỡi cài Snap-Fit đàn hồi + mấu chốt vát 45° (thay cho 4 trụ ốc)
        tab_z_bot = CASE_SPLIT_Z - SNAP_TAB_LEN
        for sx in SNAP_BACK_XS:
            y_outer = INNER_Y / 2.0 - SNAP_CLEAR
            y_inner = y_outer - SNAP_TAB_T
            with BuildSketch(Plane.XY.offset(tab_z_bot)):
                with Locations((sx, (y_inner + y_outer) / 2.0)):
                    Rectangle(SNAP_TAB_W, SNAP_TAB_T)
            extrude(amount=SNAP_TAB_LEN + 0.2)
            # Mấu chốt vát 45° hướng ra +Y
            with BuildSketch(Plane.YZ.offset(sx - SNAP_TAB_W / 2.0)):
                with BuildLine():
                    p1 = (y_outer - 0.1, SNAP_Z_CENTER - SNAP_BUMP)
                    p2 = (y_outer + SNAP_BUMP, SNAP_Z_CENTER)
                    p3 = (y_outer - 0.1, SNAP_Z_CENTER + SNAP_BUMP)
                    Polyline(p1, p2, p3, close=True)
                make_face()
            extrude(amount=SNAP_TAB_W)

        for sx in SNAP_FRONT_XS:
            y_outer = -INNER_Y / 2.0 + SNAP_CLEAR
            y_inner = y_outer + SNAP_TAB_T
            with BuildSketch(Plane.XY.offset(tab_z_bot)):
                with Locations((sx, (y_inner + y_outer) / 2.0)):
                    Rectangle(SNAP_TAB_W, SNAP_TAB_T)
            extrude(amount=SNAP_TAB_LEN + 0.2)
            # Mấu chốt vát 45° hướng ra -Y
            with BuildSketch(Plane.YZ.offset(sx - SNAP_TAB_W / 2.0)):
                with BuildLine():
                    p1 = (y_outer + 0.1, SNAP_Z_CENTER - SNAP_BUMP)
                    p2 = (y_outer - SNAP_BUMP, SNAP_Z_CENTER)
                    p3 = (y_outer + 0.1, SNAP_Z_CENTER + SNAP_BUMP)
                    Polyline(p1, p2, p3, close=True)
                make_face()
            extrude(amount=SNAP_TAB_W)

        # Gờ chụp xuống khe USB-C (J1) & Jack 3.5mm (J6) - kiêm định vị X/Y
        with BuildSketch(Plane.XY.offset(USB_Z_TOP)):
            with Locations((-OUTER_X / 2.0 + WALL / 2.0, USB_Y_CENTER)):
                Rectangle(WALL, USB_CAP_W)
        extrude(amount=CASE_SPLIT_Z - USB_Z_TOP + 0.2)

        with BuildSketch(Plane.XY.offset(JACK_Z_TOP)):
            with Locations((OUTER_X / 2.0 - WALL / 2.0, JACK_Y_CENTER)):
                Rectangle(WALL, JACK_CAP_W)
        extrude(amount=CASE_SPLIT_Z - JACK_Z_TOP + 0.2)

        # Chốt nhấn nút dẻo SW1 / SW2 thò xuống mặt trong nắp
        with BuildSketch(Plane.XY.offset(BTN_PLUNGER_Z_BOT)):
            with Locations(*BTN_POSITIONS):
                Circle(BTN_PLUNGER_D / 2.0)
        extrude(amount=CASE_SPLIT_Z - BTN_PLUNGER_Z_BOT + 0.2)

        # --- CÁC CẮT KHOÉT TRÊN MẶT NẮP ---
        z_cut0 = CASE_SPLIT_Z - 0.5
        z_cut_h = LID_THICK + 1.5

        # 1) Cắt hở mép sau LM7805 (U9) + 3 khe tản nhiệt đối lưu phía trên thân IC
        cut_box_bounds(
            LM7805_X_MIN, LM7805_X_MAX,
            INNER_Y / 2.0, OUTER_Y / 2.0 + 1.0,
            z_cut0, z_cut0 + z_cut_h,
        )
        with BuildSketch(Plane.XY.offset(z_cut0)):
            with Locations((-34.5, 30.0), (-31.0, 30.0), (-27.5, 30.0)):
                SlotOverall(10.0, 1.8, rotation=90)
        extrude(amount=z_cut_h, mode=Mode.SUBTRACT)

        # 2) Khoang chữ U mở 2 mặt cho J4 (4-CH OUT) dễ cắm nhất
        j4_w = J4_X_MAX - J4_X_MIN
        j4_cx = (J4_X_MIN + J4_X_MAX) / 2.0
        j4_y_front = -OUTER_Y / 2.0 - 2.0
        j4_h = J4_Y_INNER - j4_y_front
        j4_cy = (J4_Y_INNER + j4_y_front) / 2.0
        with BuildSketch(Plane.XY.offset(z_cut0)):
            with Locations((j4_cx, j4_cy)):
                RectangleRounded(j4_w, j4_h, radius=2.0)
        extrude(amount=z_cut_h, mode=Mode.SUBTRACT)

        # 3) Lỗ trục EC11 (SW4) + vòng bậc chìm cân đối cho núm vặn
        with BuildSketch(Plane.XY.offset(z_cut0)):
            with Locations(EC11_POS):
                Circle(EC11_HOLE_D / 2.0)
        extrude(amount=z_cut_h, mode=Mode.SUBTRACT)

        with BuildSketch(Plane.XY.offset(TOTAL_H - EC11_RECESS_DEPTH)):
            with Locations(EC11_POS):
                Circle(EC11_RECESS_D / 2.0)
        extrude(amount=EC11_RECESS_DEPTH + 0.5, mode=Mode.SUBTRACT)

        # 4) Cửa sổ màn hình OLED 0.96"
        with BuildSketch(Plane.XY.offset(z_cut0)):
            with Locations(OLED_POS):
                RectangleRounded(OLED_WIN_W, OLED_WIN_H, radius=OLED_WIN_R)
        extrude(amount=z_cut_h, mode=Mode.SUBTRACT)

        # 5) 4 khe Header đứng (J3, J5, J8, J7)
        with BuildSketch(Plane.XY.offset(z_cut0)):
            for cx, cy, w, h in HEADER_SLOTS:
                with Locations((cx, cy)):
                    RectangleRounded(w, h, radius=HEADER_SLOT_R)
        extrude(amount=z_cut_h, mode=Mode.SUBTRACT)

        # 6) Khe chữ U tạo nút nhấn dẻo (flexure) cho SW1, SW2 (chừa cạnh dưới làm bản lề)
        with BuildSketch(Plane.XY.offset(z_cut0)):
            for bx, by in BTN_POSITIONS:
                half = BTN_PAD_SIZE / 2.0
                # Cạnh trái
                with Locations((bx - half - BTN_GAP / 2.0, by)):
                    Rectangle(BTN_GAP, BTN_PAD_SIZE + BTN_GAP)
                # Cạnh phải
                with Locations((bx + half + BTN_GAP / 2.0, by)):
                    Rectangle(BTN_GAP, BTN_PAD_SIZE + BTN_GAP)
                # Cạnh trên
                with Locations((bx, by + half + BTN_GAP / 2.0)):
                    Rectangle(BTN_PAD_SIZE + 2 * BTN_GAP, BTN_GAP)
        extrude(amount=z_cut_h, mode=Mode.SUBTRACT)

        # 7) 2 lỗ ngắm LED (D2 PWR, D3 STAT)
        with BuildSketch(Plane.XY.offset(z_cut0)):
            with Locations(*LED_HOLES):
                Circle(LED_HOLE_D / 2.0)
        extrude(amount=z_cut_h, mode=Mode.SUBTRACT)

    return p.part


# ==============================================================================
# 5. XUẤT FILE STL, STEP & BẢN LẮP GHÉP
# ==============================================================================
def main() -> None:
    import io

    out_dir = Path(__file__).resolve().parent

    bottom = build_bottom_case()
    bb_b = bottom.bounding_box()
    if abs(bb_b.min.Z) > 1e-6:
        bottom = bottom.moved(Location((0, 0, -bb_b.min.Z)))

    lid_asm = build_top_lid_assembled()

    # Lật úp nắp trên 180 độ quanh trục X và đặt mặt phẳng in xuống Z = 0
    lid_print = lid_asm.rotate(Axis.X, 180)
    bb_lp = lid_print.bounding_box()
    if abs(bb_lp.min.Z) > 1e-6:
        lid_print = lid_print.moved(Location((0, 0, -bb_lp.min.Z)))

    # Bản lắp ghép (Assembly) để xem tổng thể
    assembly = Compound(children=[bottom, lid_asm])

    def safe_export_step(shape, dest: Path):
        buf = io.BytesIO()
        export_step(shape, buf)
        dest.write_bytes(buf.getvalue())

    safe_export_step(bottom, out_dir / "bottom_case.step")
    export_stl(bottom, str(out_dir / "bottom_case.stl"), tolerance=0.05, angular_tolerance=0.1)

    safe_export_step(lid_print, out_dir / "top_lid.step")
    export_stl(lid_print, str(out_dir / "top_lid.stl"), tolerance=0.05, angular_tolerance=0.1)

    export_stl(assembly, str(out_dir / "assembly_preview.stl"), tolerance=0.05, angular_tolerance=0.1)
    print("EXPORT_ALL_OK")


if __name__ == "__main__":
    main()
