// config.h - Toàn bộ cấu hình của firmware. Sửa tại đây, không sửa trong main.cpp.
#pragma once

// ===== Mạng / MQTT ===========================================================
#define WIFI_SSID        "Wokwi-GUEST"          // mạng ảo của Wokwi (không mật khẩu)
#define WIFI_PASS        ""
#define MQTT_HOST        "broker.hivemq.com"    // broker công cộng để demo; thực tế dùng broker riêng + TLS
#define MQTT_PORT        1883
#define MQTT_USER        NULL
#define MQTT_PASS        NULL
#define USE_TLS          0                      // 1: MQTT over TLS (cổng 8883). Demo dùng setInsecure(); thực tế phải nạp CA/cert
#define DEVICE_ID        "trap01"
#define TOPIC_ROOT       "huit/iot/nhom12/thao-demo-7391-smarttrap"   // đổi cho khác nhóm khác khi dùng broker công cộng
#define CMD_TOKEN        ""                     // khác rỗng -> lệnh điều khiển phải kèm "tok":"<token>"
#define PAYLOAD_PROTOBUF 0                      // 1: gửi thêm bản Protobuf lên topic <root>/<id>/pb (tiết kiệm băng thông NB-IoT)

// ===== Chân GPIO (khớp diagram.json và bảng gán chân của nhóm) ================
#define PIN_PIR          13   // HC-SR501 OUT (RTC GPIO -> đánh thức deep sleep được)
#define PIN_RELAY_UV     26
#define PIN_RELAY_FAN    27
#define PIN_SERVO        18
#define PIN_VBAT_ADC     34   // chỉ đọc
#define PIN_CAM_SWITCH   14   // camera giả lập: LOW = muỗi/ruồi (có hại), HIGH = ong/bướm (có lợi)
#define PIN_BTN_OFFLINE  32   // nút giả lập mất mạng (bấm để vào/ra chế độ offline)
#define PIN_BTN_EMPTY    33   // nút "đổ khoang chứa"
#define PIN_LED_LINK     2    // LED trạng thái kết nối
#define PIN_LED_ALERT    15   // LED cảnh báo (pin yếu / khoang đầy)
#define RELAY_ON_LEVEL   HIGH // đổi sang LOW nếu module relay thật kích mức thấp

// ===== Thiết bị phụ (màn hình, còi, cảm biến ánh sáng) ========================
#define USE_OLED         1    // màn hình SSD1306 128x64 (I2C: SDA 21, SCL 22) hiện trạng thái ngay trên thiết bị
#define PIN_SDA          21
#define PIN_SCL          22
#define USE_BUZZER       1    // còi kêu khi bắt được / cảnh báo
#define PIN_BUZZER       25
#define USE_LDR          1    // cảm biến ánh sáng (quang trở) - chân AO nối GPIO35 (ADC1, chỉ đọc)
#define PIN_LDR          35
#define LDR_DARK_IS_LOW  0    // Wokwi + module LDR thật (LDR nối VCC, 10k xuống GND ở phía còn lại): TỐI -> điện áp AO CAO, nên để 0. ~10 lux = 17%, 100 lux = 50%, 1000 lux = 83%
#define LDR_DARK_PCT     30   // dưới mức % ánh sáng này coi là tối
#define LDR_LIGHT_PCT    45   // trên mức này coi là sáng (trễ 15% tránh nhấp nháy)
#define LDR_BLANK_EVERY_MS 10000  // khi UV đang sáng: cứ 10 s tắt UV 40 ms để đo LDR (tránh LDR "thấy" chính đèn UV rồi tưởng trời sáng)
#define LDR_BLANK_MS     40

// ===== Môi trường: ngày/đêm, mưa, nhiệt độ -> chế độ hoạt động ===============
// Ưu tiên: MƯA > NÓNG > LẠNH > ĐÊM/NGÀY. Trên Wokwi chỉnh trực tiếp: thanh lux của LDR, biến trở "mưa", nhiệt độ/độ ẩm của DHT22.
#define USE_ENV          1
#define PIN_DHT          4    // DHT22 (nhiệt độ, độ ẩm)
#define PIN_RAIN_ADC     39   // cảm biến mưa (Wokwi: biến trở giả lập; thật: module FC-37/YL-83 chân AO). ADC1, chỉ đọc
#define RAIN_WET_IS_LOW  0    // module thật: càng ướt điện áp càng THẤP -> đặt 1
#define RAIN_ON_PCT      60   // >= 60% coi là đang mưa
#define RAIN_OFF_PCT     40   // <= 40% coi là khô
#define DRY_HOLD_MS      30000    // khô liên tục 30 s mới bỏ chế độ mưa (demo; thực tế ~10 phút cho mạch/quạt khô)
#define HOT_ON_C         40.0f    // >= 40°C: chế độ NÓNG (giảm tải, bảo vệ pin Li-ion và quạt)
#define HOT_OFF_C        37.0f
#define COLD_ON_C        15.0f    // <= 15°C: chế độ LẠNH (côn trùng ít bay, tắt UV tiết kiệm pin)
#define COLD_OFF_C       17.0f
#define DAY_MIN_CONF     60       // ban ngày ong/bướm bay nhiều: con "có hại" phải có độ tin cậy >= 60% mới hút, còn lại thả

// ===== Chấp hành ==============================================================
#define SERVO_CLOSED_DEG 0
#define SERVO_OPEN_DEG   100
#define FAN_RUN_MS       5000     // quạt hút chạy bao lâu sau mỗi con côn trùng có hại
#define DOOR_OPEN_MS     3000     // cửa thả mở bao lâu
#define BIN_CAPACITY     500      // chỉ dùng khi USE_BIN_LEVEL 0: đếm số con thay cho đo mức đầy
#define USE_BIN_LEVEL    1        // 1: đo mức đầy khoang bằng siêu âm HC-SR04 (đếm số con vô nghĩa vì rầy 4 mm và ngài 30 mm chiếm chỗ rất khác nhau)
#define PIN_BIN_TRIG     17
#define PIN_BIN_ECHO     16       // HC-SR04 thật chạy 5 V: chân ECHO phải qua cầu chia áp xuống 3,3 V
#define BIN_EMPTY_CM     20.0f    // cảm biến trên nắp: khoang rỗng đo được 20 cm (khoang sâu 20 cm, ~1,5 lít)
#define BIN_FULL_CM      4.0f     // còn 4 cm là đầy
#define BIN_FULL_PCT     85       // >= 85% -> báo đầy, ngừng hút
#define BIN_CLEAR_PCT    70       // <= 70% -> hết đầy (trễ tránh báo liên tục)
#define UNCERTAIN_RELEASES 1      // 1: nếu phân loại không chắc chắn thì THẢ (bảo vệ côn trùng có lợi)
#define UV_NIGHT_ONLY    0        // 1: chỉ bật UV trong khung UV_ON_HOUR..UV_OFF_HOUR (giờ địa phương, cần NTP). Demo để 0.
#define UV_ON_HOUR       18       // khớp phương án tính nguồn: UV 3 giờ/ngày quanh hoàng hôn (18h-21h)
#define UV_OFF_HOUR      21       // đặt UV_OFF_HOUR < UV_ON_HOUR nếu khung giờ qua nửa đêm (vd 18 -> 6)
#define TZ_OFFSET_S      (7 * 3600)

// ===== Sấy diệt côn trùng trong khoang (theo MẺ, mỗi ngày 1 lần lúc nắng) ===
// Không sấy từng con (vài chục lần/đêm sẽ cạn pin). Côn trùng hút vào khoang được giữ lại, trưa hôm sau sấy cả mẻ bằng điện dư của tấm pin.
#define USE_HEATER        1
#define PIN_HEATER        19       // relay (thực tế: MOSFET) đóng cắt tấm sưởi PTC 12 V 10 W
#define PIN_CHAMBER_NTC   36       // module NTC 10k đặt ở ĐIỂM NGUỘI NHẤT của khoang (VP, ADC1, chỉ đọc)
#define CHAMBER_SIM_MODEL 1        // 1: mô hình nhiệt ảo - Wokwi không có "nhiệt" thật, bật sưởi thì khoang tự nóng dần; 0: đọc NTC thật (trên Wokwi: kéo thanh nhiệt độ của NTC)
#define HEAT_TARGET_C     60.0f    // nhiệt độ diệt
#define HEAT_HYST_C       2.0f     // ổn nhiệt 58-62°C
#define HEAT_CUTOFF_C     75.0f    // ngắt khẩn (thực tế thêm cầu chì nhiệt 85°C nối tiếp tấm sưởi - không phụ thuộc phần mềm)
#define HEAT_HOLD_MS      20000UL  // giữ nhiệt bấy lâu là diệt xong. DEMO 20 s; thực tế 15 phút = 900000
#define HEAT_MAX_WARM_MS  120000UL // quá lâu không đạt nhiệt -> báo lỗi. DEMO 2 phút; thực tế 30 phút
#define HEAT_MIN_INTERVAL_MS 180000UL  // khoảng cách tối thiểu giữa hai mẻ. DEMO 3 phút; thực tế 20 giờ = 72000000
#define HEAT_MIN_SOC      50       // pin >= 50% mới sấy (ban ngày tấm pin đang sạc bù)
#define HEAT_ABORT_SOC    35       // pin tụt dưới 35% giữa chừng thì dừng
#define HEAT_USE_CLOCK    0        // 1: chỉ tự sấy trong khung giờ dưới (cần giờ NTP; thiết bị thật nên để 1). DEMO để 0: chỉ cần chế độ NGÀY (kéo ánh sáng lên là sấy, dù giờ thật đang là buổi tối)
#define HEAT_WINDOW_ON    10       // khi HEAT_USE_CLOCK 1: chỉ tự sấy trong 10h-15h (nắng mạnh nhất)
#define HEAT_WINDOW_OFF   15
#define SIM_CHAMBER_TAU_S 25.0f    // mô hình nhiệt ảo: hằng số thời gian nguội (s) - DEMO, thực tế vài phút
#define SIM_HEATER_RATE   1.6f     // mô hình nhiệt ảo: tốc độ nóng khi bật sưởi (°C/s)
#define SIM_SUN_GAIN_C    8.0f     // hộp khoang sơn đen dưới nắng nóng hơn không khí (chỉ ở chế độ NGÀY)

// ===== Buồng chờ hai cửa + quạt hút nhẹ (bắt hiệu quả hơn) ===================
// Đèn dụ côn trùng tới miệng phễu -> quạt hút NHẸ chạy liên tục kéo chúng qua cửa VÀO một chiều vào BUỒNG CHỜ
// -> gom một lúc rồi ĐÓNG cửa vào -> camera phân loại cả đợt -> hút MẠNH xuống khoang, hoặc mở cửa THẢ.
// Không còn cảnh "phát hiện rồi mới bật quạt thì côn trùng đã bay mất".
#define USE_STAGING        1
#define PIN_INLET_SERVO    23     // servo cửa VÀO buồng chờ (servo GPIO18 cũ là cửa THẢ)
#define INLET_OPEN_DEG     0
#define INLET_CLOSED_DEG   90
#define PIN_INTAKE_FAN     5      // quạt hút NHẸ ở cổ phễu (quạt 40 mm ~0,3 W qua MOSFET); quạt relay GPIO27 là quạt MẠNH hút xuống khoang
#define GATHER_MS          800    // có con vào thì gom thêm bấy lâu rồi đóng cửa vào
#define BATCH_MAX          6      // tối đa mỗi đợt
#define DOOR_MOVE_MS       300    // thời gian servo đóng/mở
#define CLASSIFY_MS        300    // thời gian chụp + phân loại
#define SUCK_MS            1500   // quạt mạnh hút cả đợt xuống khoang
#define INTAKE_DAY_ON_MS   20000UL  // ban ngày: hút ngắt quãng (DEMO 20 s chạy / 20 s nghỉ; thực tế 10 phút / 10 phút)
#define INTAKE_DAY_OFF_MS  20000UL
#define INTAKE_DAY_MIN_SOC 60     // ban ngày chỉ hút khi pin >= 60% (điện dư từ tấm pin)
#define BEAM_CONFIRM_MS    20     // cảm biến lối vào (thực tế: IR chắn tia; Wokwi: PIR) - xung >= 20 ms là 1 con
#define BEAM_LOCKOUT_MS    300    // đếm được nhiều con liên tiếp (PIR cũ khoá 3 s)

// ===== Tự thả côn trùng để thử (khỏi bấm PIR trên Wokwi) ====================
#define AUTO_INSECT_MS   3000     // > 0: cứ chừng này ms tự "thả" 1 con vào bẫy. 0 = tắt (bản nộp/thiết bị thật nên để 0)
#define AUTO_BEN_PCT     30       // tỉ lệ con CÓ LỢI trong số con tự thả (%)
// Bật/tắt lúc đang chạy: Serial gõ  auto 3  (mỗi 3 s) / auto 0 (tắt), hoặc nút trên dashboard

// ===== Cảm biến / lọc nhiễu ===================================================
#define PIR_CONFIRM_MS   50       // PIR phải ở mức cao >= 50 ms mới tính (lọc gai nhiễu)
#define PIR_LOCKOUT_MS   3000     // bỏ qua kích mới trong 3 s sau một sự kiện
#define SIM_BATTERY_POT  1        // 1: biến trở mô phỏng pin, ADC 0..3.3V <-> 3.0..4.2V ; 0: mạch chia áp 1:1 thật
#define VBAT_DIVIDER     2.0f     // (R1+R2)/R2 khi dùng mạch chia áp thật (100k/100k)
#define VBAT_LOW_ON      3.55f    // vào chế độ tiết kiệm điện
#define VBAT_LOW_OFF     3.70f    // thoát chế độ tiết kiệm (trễ 0.15 V, tránh nhấp nháy)
#define VBAT_CRITICAL    3.30f    // pin cạn -> deep sleep

// ===== Chu kỳ ================================================================
#define TELEMETRY_MS     10000    // gửi telemetry mỗi 10 s khi mô phỏng (thực tế 60-900 s)
#define SENSE_MS         1000
#define RING_CAPACITY    32       // số bản ghi giữ được khi mất mạng (32 x 28 B ~ 0.9 KB, nằm trong RTC memory)
#define ACK_TIMEOUT_MS   4000     // gửi mà không thấy cloud xác nhận (ack) sau chừng này -> gửi lại (cloud khử trùng lặp nên an toàn)
#define ACK_MAX_FAILS    3        // quá số lần này liên tiếp không có ack -> coi như không có cloud ack, quay về kiểu "gửi xong là xoá"
#define DRAIN_PER_LOOP   3        // mỗi vòng lặp chỉ gửi bù tối đa 3 bản ghi để không làm nghẽn
#define ENABLE_IDLE_DEEP_SLEEP 0  // 1: nhàn rỗi IDLE_SLEEP_S giây thì ngủ sâu (đánh thức bằng PIR hoặc hẹn giờ)
#define IDLE_SLEEP_S     60
#define SLEEP_WAKE_S     600      // ngủ tối đa bao lâu thì tự thức dậy gửi telemetry
