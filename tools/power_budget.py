"""Tính ngân sách điện năng và dung lượng pin tối thiểu cho Bẫy côn trùng thông minh (Câu 2A-3).
Mọi số liệu đầu vào lấy từ 'Danh sách thiết bị' (thông số điển hình datasheet) - sửa ở dict P rồi chạy lại.
   python tools/power_budget.py
"""
import json

P = dict(
    vbat_nom=3.7,            # V, pin Li-ion 18650
    eff_boost=0.85,          # hiệu suất mạch boost 3.7V -> 5V (MT3608 điển hình 85-90%)
    batt_mah=2500,           # mAh, pin 18650 (dải 2000-3000)
    dod=0.8,                 # chỉ dùng 80% dung lượng để kéo dài tuổi thọ pin
    autonomy_days=3,         # số ngày phải tự chạy không cần nắng
    # --- tải ở rail 5 V (mA)
    i_sleep_3v3=0.15,        # ESP32 deep sleep 10 uA + PIR 50 uA + rò mạch chia áp/relay ~ 90 uA  (mA ở 3.3V)
    i_wifi_3v3=200,          # ESP32 phát Wi-Fi 160-260 mA, lấy 200 mA
    t_wake_s=6,              # thời gian một lần thức: kết nối Wi-Fi/MQTT + gửi
    wakes_per_day_hb=96,     # heartbeat mỗi 15 phút
    events_per_day=60,       # số lần PIR kích hoạt / ngày
    i_cam_5v=250, t_cam_s=2, # ESP32-CAM 180-310 mA, chụp + xử lý 2 s
    i_fan_5v=150, t_fan_s=5, # quạt 0.1-0.25 A, chạy 5 s sau mỗi con có hại
    harmful_ratio=0.7,
    i_servo_5v=250, t_servo_s=3,   # SG90 khi chạy ~100-250 mA (kẹt 650 mA), mở cửa 3 s
    i_relay_5v=70,           # cuộn relay 70 mA khi đóng
    uv_w=1.5,                # công suất đèn UV (1-5 W) -> chọn 1.5 W (5V, 0.3A)
    uv_hours=4,              # chỉ bật UV 4 h/ngày quanh hoàng hôn (đỉnh hoạt động của côn trùng)
    solar_w=2.0, sun_hours=4.0, solar_derate=0.6,   # tấm 2 W, 4 giờ nắng quy đổi, hao hụt 40% (bụi, góc, sạc)
    # --- sấy diệt côn trùng theo mẻ (tấm sưởi PTC 12 V qua mạch boost từ pin)
    heater_w=0,              # 0 = không sấy (kịch bản cơ sở). Đề xuất: 10 W
    heat_warm_min=8,         # nung khoang nhôm mỏng ~100 g + xác côn trùng từ ~35°C (hộp đen ngoài nắng) lên 60°C
    heat_hold_min=15,        # giữ 60°C
    heat_hold_duty=0.4,      # lúc giữ nhiệt, ổn nhiệt bật/tắt ~40% thời gian (khoang có cách nhiệt)
    heat_eff=0.85,           # hiệu suất boost 3.7 V -> 12 V
    heat_per_day=1.0,        # 1 mẻ/ngày nắng
    # --- buồng chờ: quạt hút NHẸ ở cổ phễu + servo cửa vào
    intake_w=0,              # 0 = không có (kịch bản cơ sở). Đề xuất: quạt 40 mm ~0,3 W
    intake_day_h=6,          # ban ngày hút ngắt quãng trong 6 giờ nắng
    intake_day_duty=0.5,     # 50% (10 phút chạy / 10 phút nghỉ)
)

def budget(p):
    v, eff = p["vbat_nom"], p["eff_boost"]
    wh = {}
    # ESP32 + PIR: tính ở 3.3V qua LDO/buck ~ lấy từ pin qua boost 5V -> 3.3V; quy đổi gần đúng: Wh = V*I*t / eff
    wakes = p["wakes_per_day_hb"] + p["events_per_day"]
    wh["esp32_wifi"] = 3.3 * p["i_wifi_3v3"] / 1000 * wakes * p["t_wake_s"] / 3600 / eff
    wh["esp32_sleep"] = 3.3 * p["i_sleep_3v3"] / 1000 * 24 / eff
    wh["camera"] = 5 * p["i_cam_5v"] / 1000 * p["events_per_day"] * p["t_cam_s"] / 3600 / eff
    nh = p["events_per_day"] * p["harmful_ratio"]; nb = p["events_per_day"] - nh
    wh["fan"] = 5 * p["i_fan_5v"] / 1000 * nh * p["t_fan_s"] / 3600 / eff
    wh["servo"] = 5 * p["i_servo_5v"] / 1000 * nb * p["t_servo_s"] / 3600 / eff
    wh["relay_uv"] = 5 * p["i_relay_5v"] / 1000 * p["uv_hours"] / eff        # giữ cuộn relay UV trong lúc bật
    wh["uv_led"] = p["uv_w"] * p["uv_hours"] / eff
    heat_h = (p["heat_warm_min"] + p["heat_hold_min"] * p["heat_hold_duty"]) / 60      # giờ sưởi chạy thực / mẻ
    wh["heater"] = p["heater_w"] * heat_h * p["heat_per_day"] / p["heat_eff"]
    wh["intake_fan"] = p["intake_w"] * (p["uv_hours"] + p["intake_day_h"] * p["intake_day_duty"]) / eff   # đêm chạy liên tục cùng đèn
    total = sum(wh.values())
    return wh, total

def run(p=P):
    wh, total = budget(p)
    v = p["vbat_nom"]
    mah_day = total / v * 1000                                            # mAh/ngày quy về điện áp pin
    need_mah = mah_day * p["autonomy_days"] / p["dod"]
    solar_wh = p["solar_w"] * p["sun_hours"] * p["solar_derate"]
    net = solar_wh - total
    return dict(wh_per_day=wh, total_wh=round(total, 2), mah_per_day=round(mah_day), min_battery_mah=round(need_mah),
                selected_battery_mah=p["batt_mah"], solar_wh_per_day=round(solar_wh, 2), net_wh_per_day=round(net, 2),
                avg_current_ma_at_battery=round(mah_day / 24, 1))

if __name__ == "__main__":
    base = run()
    print("== Kịch bản cơ sở: UV 1.5 W x 4 h/ngày, 60 sự kiện/ngày ==")
    for k, x in base["wh_per_day"].items(): print(f"  {k:12s} {x:6.2f} Wh/ngày  ({100*x/base['total_wh']:4.1f}%)")
    print({k: v for k, v in base.items() if k != "wh_per_day"})
    print("\n== So sánh thời lượng bật UV ==")
    rows = []
    for h in (0, 2, 4, 6, 12):
        q = dict(P, uv_hours=h); r = run(q); rows.append((h, r["total_wh"], r["mah_per_day"], r["min_battery_mah"], r["net_wh_per_day"]))
        print(f"  UV {h:2d} h/ngày: {r['total_wh']:5.2f} Wh/ngày = {r['mah_per_day']:5d} mAh/ngày | pin tối thiểu {r['min_battery_mah']:6d} mAh (3 ngày, DoD 80%) | cân bằng với tấm 2W: {r['net_wh_per_day']:+.2f} Wh")
    rec_p = dict(P, uv_w=1.0, uv_hours=3, i_relay_5v=0, solar_w=5.0, batt_mah=5000)
    rec = run(rec_p)
    print("\n== ĐỀ XUẤT: UV 1 W x 3 h/ngày, đóng cắt UV bằng MOSFET (không giữ cuộn relay), pin 2x18650 song song 5000 mAh, tấm 5 W ==")
    for k, x in rec["wh_per_day"].items(): print(f"  {k:12s} {x:6.2f} Wh/ngày")
    print({k: v for k, v in rec.items() if k != "wh_per_day"})
    print(f"  Số ngày tự chạy khi không nắng = {5000*0.8/rec['mah_per_day']:.1f} ngày")
    heat_p = dict(rec_p, heater_w=10)
    heat = run(heat_p)
    one = heat["wh_per_day"]["heater"]
    print(f"\n== THÊM SẤY DIỆT: tấm sưởi PTC 10 W, 1 mẻ/ngày (nung {heat_p['heat_warm_min']} phút + giữ {heat_p['heat_hold_min']} phút, ổn nhiệt ~{int(heat_p['heat_hold_duty']*100)}%) ==")
    print(f"  Một mẻ sấy: {one:.2f} Wh (dòng ~{10/heat_p['heat_eff']/3.7:.1f} A từ pin khi sưởi chạy -> 2 cell 18650 song song chịu được, mỗi cell ~1.6 A)")
    print(f"  Tổng/ngày: {heat['total_wh']:.2f} Wh (trước {rec['total_wh']:.2f} Wh) | tấm 5 W sạc {heat['solar_wh_per_day']:.1f} Wh/ngày nắng -> còn dư {heat['net_wh_per_day']:+.2f} Wh")
    print(f"  Chỉ sấy lúc NẮNG nên ngày mưa không tốn điện sấy: số ngày tự chạy khi không nắng vẫn = {5000*0.8/rec['mah_per_day']:.1f} ngày")
    print(f"  Sấy SAU MỖI CON (60 con/đêm x {one:.2f} Wh) = {60*one:.0f} Wh/ngày -> gấp {60*one/heat['solar_wh_per_day']:.0f} lần điện tấm pin sạc được: KHÔNG khả thi")
    print("\n== Không dùng deep sleep (ESP32 luôn bật Wi-Fi ~ 80 mA trung bình) ==")
    nosleep = 3.3 * 0.08 * 24 / P["eff_boost"]
    print(f"  ESP32 luôn bật: {nosleep:.2f} Wh/ngày so với {base['wh_per_day']['esp32_wifi']+base['wh_per_day']['esp32_sleep']:.2f} Wh/ngày khi dùng deep sleep -> tiết kiệm {100*(1-(base['wh_per_day']['esp32_wifi']+base['wh_per_day']['esp32_sleep'])/nosleep):.0f}% phần ESP32")
    full_p = dict(heat_p, intake_w=0.3)
    full = run(full_p)
    night_mah = (full_p["intake_w"] * full_p["uv_hours"] / full_p["eff_boost"]) / full_p["vbat_nom"] * 1000
    print(f"\n== THÊM BUỒNG CHỜ: quạt hút nhẹ 0,3 W (đêm {full_p['uv_hours']} giờ liên tục + ngày {full_p['intake_day_h']} giờ x {int(full_p['intake_day_duty']*100)}%) ==")
    print(f"  Quạt hút nhẹ: {full['wh_per_day']['intake_fan']:.2f} Wh/ngày | tổng {full['total_wh']:.2f} Wh/ngày | tấm 5 W dư {full['net_wh_per_day']:+.2f} Wh/ngày nắng")
    print(f"  Ngày mưa chỉ còn phần ban đêm: số ngày tự chạy = {5000*0.8/(rec['mah_per_day'] + night_mah):.1f} ngày (trước {5000*0.8/rec['mah_per_day']:.1f})")
    json.dump(dict(base=base, uv_sweep=rows, recommended=rec, recommended_with_heater=heat, recommended_full=full), open("tools/power_budget_result.json", "w"), indent=1)
