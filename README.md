# Bẫy côn trùng thông minh (Smart Insect Trap) - Đồ án IoT, Nhóm 12

Hệ thống chạy được gồm: firmware ESP32 (mô phỏng Wokwi), Web Dashboard, backend cloud (JWT/RBAC, phân loại ảnh thật), CSDL, bộ nhận diện côn trùng (ml/), bộ kiểm thử và báo cáo giai đoạn 3. Backend là tuỳ chọn: chỉ cần Wokwi + dashboard là chạy được.

```
smart-insect-trap/
├── docs/BaoCao_GiaiDoan3_BayConTrung_Nhom12.docx   <- báo cáo (Câu 1, 2A, 2B, 2C + ứng dụng/phần cứng/truyền thông/mô phỏng)
├── docs/sim_log.txt                                <- nhật ký chạy thật kịch bản mô phỏng
├── firmware/    PlatformIO + Wokwi (main.cpp, trap_core, diagram.json, test/)
├── cloud/       app.py (FastAPI), classifier.py, schema.sql (PostgreSQL/Timescale), test_app.py
├── dashboard/   index.html (chạy độc lập, đã kèm thư viện trong vendor/)
├── ml/          bộ nhận diện sâu hại trên ẢNH THẬT (MobileNetV3, IP102 96 loài) + notebook Colab trong ml/colab/
├── tools/       power_budget.py (tính pin/nguồn)
└── run_all_tests.sh
```

## Cách 1 - Xem ngay, không cần cài gì (1 phút)
1. Mở `dashboard/index.html` bằng Chrome/Edge.
2. Bấm **Chạy demo (dữ liệu giả)**. Thử nút điều khiển bên phải.

## Cách 2 - Mô phỏng thật trên Wokwi (VS Code)
1. Cài **VS Code** + extension **PlatformIO IDE** và **Wokwi Simulator** (đăng nhập Wokwi để lấy license).
2. Mở thư mục `firmware/` → bấm **Build** (PlatformIO tự tải PubSubClient, ESP32Servo).
3. Nhấn `F1` → **Wokwi: Start Simulator**.
4. Mở `dashboard/index.html`, bấm **Kết nối MQTT** (giữ nguyên broker/topic/mã thiết bị).
5. Trong Wokwi: bấm cảm biến PIR để tạo sự kiện; gạt công tắc "camera" đổi muỗi/ong; nút vàng = mất mạng/có mạng lại; biến trở = điện áp pin; nút xanh = đổ khoang.

Nếu VS Code báo lỗi mạng: vào https://wokwi.com, tạo dự án ESP32, dán `diagram.json`, `src/main.cpp`, `src/trap_core.cpp`, `include/trap_core.h`, `include/config.h` và thêm 2 thư viện ở trên.
Chú ý: `diagram.json` được viết tay; phần DHT22, biến trở mưa, HC-SR04, relay sấy và NTC mới thêm chưa mở thử trên Wokwi; nếu vị trí linh kiện lệch hoặc báo sai tên chân thì chỉ cần sửa tệp này.
Đổi `TOPIC_ROOT` cho khớp nhau ở: `firmware/include/config.h`, `wokwi-web/config.h`, ô "Topic gốc" trên dashboard, và `TOPIC_ROOT` mặc định trong `cloud/app.py` (hoặc đặt biến môi trường khi chạy cloud). Đặt tên riêng của nhóm để không trùng với người khác trên broker công cộng.

## Cách 3 - Kiểm thử tự động (cần g++, make, Python 3; trên Windows dùng WSL)
```
./run_all_tests.sh
```
hoặc từng phần:
- `cd firmware && make test`   : 92 kiểm tra lõi (phân loại, ring buffer, lọc nhiễu, JSON/Protobuf, chế độ môi trường, mức đầy khoang, bộ điều khiển sấy, NTC, quyết định cả đợt trong buồng chờ...)
- `cd firmware && make sim`    : chạy nguyên văn `main.cpp` với phần cứng ảo, in nhật ký 9 kịch bản
- `cd firmware && make simheat` : 6 kịch bản sấy diệt (đêm bắt -> trưa sấy cả mẻ, bỏ qua côn trùng lúc đang sấy, khoảng cách giữa hai mẻ, mưa huỷ sấy, pin yếu)
- `cd firmware && make simweather` : kịch bản thời tiết W1-W12 và buồng chờ S1-S4 (gom đợt, thả cả đợt khi lẫn con có lợi, con chờ ngoài, hút ngắt quãng ban ngày)
- `cd cloud && pip install -r requirements.txt && pytest -q`   : 16 kiểm tra backend (đăng nhập/phân quyền, khử trùng lặp, phân loại ảnh, môi trường, lệnh sấy)
- `python3 tools/power_budget.py` : bảng tính nguồn và dung lượng pin

## Chạy backend cloud (tuỳ chọn) + lịch sử và phân loại ảnh trên dashboard
Windows - mở PowerShell trong thư mục `cloud`:
```
python -m pip install -r requirements.txt      # chỉ lần đầu
$env:MQTT_ENABLE="1"
python -m uvicorn app:app --port 8081
```
Linux/macOS: `cd cloud && pip install -r requirements.txt && MQTT_ENABLE=1 uvicorn app:app --port 8081`.
Bỏ dòng `MQTT_ENABLE` nếu chỉ muốn thử API. Nếu Windows báo lỗi `10013` (cổng bị giữ) thì đổi `8081` sang cổng khác, vd 5050, và sửa ô "URL API" trên dashboard cho khớp.
Mở http://localhost:8081 để kiểm tra (trang "API đang chạy"), http://localhost:8081/docs để xem danh sách API.
Trên dashboard, mục "Lịch sử từ Cloud API": đăng nhập `viewer / viewer123` (chỉ xem), `operator / operator123` (xem + lệnh), `admin / admin123`.
**Đây là tài khoản mẫu để chấm bài; phải xoá và đổi `JWT_SECRET` khi triển khai thật.**

## Nhận diện côn trùng trên ảnh thật (ml/)
Mô hình MobileNetV3-Large đã huấn luyện trên ảnh thật: bộ **IP102** (96 loài sâu hại, ảnh chụp ngoài đồng, huấn luyện trên Google Colab) nằm trong `ml/model/`. Mô hình cũ (Xie24, 18 loài) giữ trong `ml/model_xie24/`. Huấn luyện lại: `ml/colab/HUONG_DAN_TRAIN_COLAB.txt`.
- Kết quả trên ảnh chưa thấy (đã bỏ ảnh trùng, chia theo ảnh gốc): đúng loài 66,7%; ở ngưỡng mặc định bắt 24% sâu hại và bắt nhầm 0,2% côn trùng lạ.
- Quy tắc: chỉ BẮT khi nhận ra loài sâu hại đã học với độ tin cậy >= 0,89; còn lại THẢ.
- Thử: chạy backend như trên rồi dùng mục **"Thử ảnh côn trùng thật"** trên dashboard, hoặc `POST /api/classify` (thân = ảnh JPEG, kèm JWT hoặc `X-Device-Key`). Đổi ngưỡng bằng biến môi trường `CLASSIFY_THRESHOLD`.
- Trên Wokwi firmware vẫn dùng camera ảo + bộ luật dự phòng. Chi tiết, cách train lại và giới hạn: `ml/README.md`.

## Tự thả côn trùng để thử (khỏi bấm PIR)
Mặc định `AUTO_INSECT_MS 3000` trong `config.h`: cứ 3 giây bẫy tự "thả" 1 con (30% có lợi). Tắt/bật lúc đang chạy: gõ `auto 0` / `auto 3` trong Serial Monitor, hoặc nút "Tự thả mỗi 3 giây" / "Dừng tự thả" trên dashboard. Bản nộp hoặc thiết bị thật nên đặt `AUTO_INSECT_MS 0`.
Lưu ý: ở chế độ MƯA/NÓNG hoặc khi khoang đang sấy, côn trùng bị bỏ qua đúng thiết kế; tạnh mưa phải khô 30 giây mới chạy lại (chỉnh từ dashboard thì chạy lại ngay).

## Chạy thử "thả côn trùng" (tự đánh giá độ chính xác)
Mở Serial Monitor (Wokwi hoặc PlatformIO), gõ rồi Enter: `test 20 10` = thả 20 con có hại + 10 con có lợi.
Máy in ma trận nhầm lẫn (nói đúng/sai/không chắc) và 3 chỉ số: bắt đúng sâu hại, thả đúng côn trùng có lợi, **bắt nhầm côn trùng có lợi** (quan trọng nhất). Kết quả cũng gửi JSON lên topic `<root>/<id>/test`. Không cần AI hay build thêm: bộ phân loại là luật kích thước + màu.

## Cách bẫy bắt côn trùng: buồng chờ hai cửa
1. **Đèn dẫn dụ** (thực tế nên dùng LED xanh dương ~460 nm + xanh lá ~520 nm cho rầy; Wokwi: LED tím) đặt ngay trên miệng phễu.
2. **Quạt hút nhẹ** ở cổ phễu (GPIO5, quạt 40 mm ~0,3 W) kéo côn trùng qua **cửa vào một chiều** vào **buồng chờ**. Ban đêm chạy liên tục; ban ngày/lạnh hút ngắt quãng (demo 20 s / 20 s, thực tế 10 / 10 phút) khi pin >= 60%; bắt được cả loài không bị đèn dụ.
3. **Cảm biến lối vào** (thực tế: IR chắn tia; Wokwi: PIR, `BEAM_CONFIRM_MS 20`, khoá 0,3 s) đếm từng con.
4. Có con vào thì **gom thêm 0,8 s** (tối đa 6 con), rồi **đóng cửa vào** (servo GPIO23), tắt quạt nhẹ.
5. Camera phân loại **cả đợt** (`decideBatch` trong `trap_core`): tất cả chắc chắn có hại -> **quạt mạnh** (relay GPIO27) hút cả đợt xuống khoang; có **một** con có lợi / không chắc / (ban ngày) tin cậy < 60% -> **mở cửa thả** cả đợt (con có hại sẽ bị đèn dụ quay lại lần sau).
6. **Mở lại cửa vào**. Con đến lúc cửa đang đóng **chờ ngoài** (tối đa 20) và vào ở đợt sau, không mất.
7. Mưa / quá nóng / đang sấy / khoang đầy -> **giữ cửa vào đóng**, tắt quạt nhẹ.

Trên Wokwi: servo thứ hai = cửa vào, LED xanh ngọc "Hut nhe" = quạt hút nhẹ, OLED dòng 5 hiện `B:gom2` / `B:hut` / `B:tha`. Dashboard: thẻ "Trạng thái chấp hành" có trạng thái buồng chờ, số con đã vào, số con chờ ngoài, tỉ lệ hút/thả. Kiểm thử: `make simweather` (S1-S4). Năng lượng: quạt nhẹ thêm 2,1 Wh/ngày, tấm 5 W vẫn dư 3,3 Wh/ngày nắng, tự chạy 3,0 ngày không nắng.

## Ngày/đêm, mưa/nắng, nóng/lạnh - chỉnh để xem bẫy hoạt động thế nào
Trên Wokwi, trong lúc chạy, bấm vào linh kiện để hiện thanh chỉnh:
| Chỉnh | Linh kiện | Ngưỡng |
|---|---|---|
| Ngày / đêm | LDR (GPIO35) - thanh lux | <= 20 lux: ĐÊM, >= 100 lux: NGÀY (ở giữa giữ chế độ cũ) |
| Mưa / tạnh | biến trở thứ hai (VN/GPIO39) giả lập cảm biến mưa | >= 60%: MƯA; <= 40% liên tục 30 s: tạnh |
| Nóng / lạnh | DHT22 (GPIO4) - nhiệt độ | >= 40°C: NÓNG (hết khi <= 37°C); <= 15°C: LẠNH (hết khi >= 17°C) |
| Khoang đầy | HC-SR04 trên nắp khoang (TRIG GPIO17, ECHO GPIO16) - khoảng cách | 20 cm rỗng, >= 85% (khoảng 6 cm) là đầy |

Ưu tiên: MƯA > NÓNG > LẠNH > ĐÊM/NGÀY. Cách bẫy hành xử:
| Chế độ | Đèn UV | Xử lý côn trùng vào bẫy | Quạt |
|---|---|---|---|
| ĐÊM | bật | hút con có hại, thả con có lợi | có |
| NGÀY | tắt | chỉ hút con có hại khi tin cậy >= 60% (ong/bướm bay nhiều ban ngày) | có |
| MƯA | tắt | bỏ qua kích PIR (giọt mưa kích giả), cửa đóng | không |
| NÓNG | tắt | tạm dừng, gửi cảnh báo quá nhiệt | không |
| LẠNH | tắt (côn trùng ít bay, tiết kiệm pin) | vẫn xử lý nếu có con vào | có |

Màn hình OLED dòng cuối hiện chế độ; gõ `env` trong Serial Monitor để xem chi tiết. Đổi chế độ là gửi ngay telemetry; dashboard có thẻ "Môi trường & chế độ hoạt động" và biểu đồ nhiệt độ/ánh sáng/mưa.
Không có Wokwi: mở `dashboard/index.html?demo=1`, bấm các nút Ngày nắng / Đêm / Mưa / Nóng / Lạnh (hoặc `?demo=1&wx=rain`).
Đèn UV của chính bẫy không làm LDR tưởng trời sáng: khi UV đang bật, cứ 10 s bẫy tắt UV 40 ms để đo ánh sáng.
Khoang chứa đo **mức đầy bằng siêu âm** thay vì đếm 20 con (rầy 4 mm và ngài 30 mm chiếm chỗ rất khác nhau; khoang 1,5 lít chứa được hàng nghìn con rầy).

## Sấy diệt côn trùng trong khoang (theo mẻ)
Côn trùng có hại hút vào khoang được **giữ lại**, mỗi ngày **sấy cả mẻ một lần** lúc nắng. Không sấy sau từng con: 60 con/đêm sẽ tốn khoảng 165 Wh/ngày, gấp 14 lần điện tấm pin sạc được (`tools/power_budget.py`).
- Phần cứng: tấm sưởi PTC 12 V 10 W (relay trên Wokwi, thực tế MOSFET) ở GPIO19; NTC 10k đặt ở **điểm nguội nhất** của khoang ở GPIO36; quạt hút chạy đảo khí cho nhiệt đều; thực tế thêm cầu chì nhiệt 85°C nối tiếp tấm sưởi.
- Tự sấy khi: chế độ NGÀY (nắng, tấm pin dư điện, hộp khoang sơn đen tự nóng thêm), pin >= 50%, khoang có côn trùng chưa diệt, đã qua khoảng cách tối thiểu giữa hai mẻ (thực tế 20 giờ; demo 3 phút), và trong 10h-15h nếu có giờ NTP.
- Quy trình: nung lên 60°C, ổn nhiệt 58-62°C, giữ đủ thời gian (thực tế 15 phút; demo 20 giây) rồi mới tính là diệt xong. Trong lúc sấy: UV tắt, khoang đóng kín, kích PIR bị bỏ qua.
- Dừng sấy khi: mưa / hết nắng, pin tụt dưới 35%, không đạt nhiệt sau thời gian cho phép (báo lỗi tấm sưởi/nắp), khoang >= 75°C (ngắt khẩn), cảm biến nhiệt hỏng. Côn trùng chưa diệt được giữ lại cho mẻ sau.
- Năng lượng: một mẻ khoảng 2,75 Wh; tổng 6,6 Wh/ngày, tấm 5 W vẫn dư khoảng 5,4 Wh/ngày nắng. Ngày mưa không sấy nên số ngày tự chạy không đổi (3,8 ngày).
- Trên Wokwi: đèn cam "Say" = tấm sưởi. Mặc định `CHAMBER_SIM_MODEL 1` dùng mô hình nhiệt ảo (bật sưởi là khoang tự nóng dần) vì Wokwi không mô phỏng nhiệt; đặt 0 để đọc NTC và tự kéo thanh nhiệt độ của NTC. Gõ `say` trong Serial Monitor hoặc bấm "Sấy diệt ngay" trên dashboard để sấy ngay; lệnh `heat_auto` bật/tắt tự sấy.

## Thiết bị phụ trên Wokwi
OLED SSD1306 (SDA 21, SCL 22) hiện: trạng thái mạng, số có hại/có lợi, khoang, pin, UV/quạt/cửa, ánh sáng, số bản ghi đệm. Còi (GPIO25): 2 kHz ngắn = bắt sâu hại, 800 Hz = thả côn trùng có lợi, 1.2 kHz dài = cảnh báo. LDR (GPIO35): đo ánh sáng để chọn chế độ ngày/đêm. Cần thư viện Adafruit SSD1306 + Adafruit GFX (đã có trong `platformio.ini`).

## Xác nhận (ack) từ cloud - không mất dữ liệu khi rớt mạng giữa chừng
Khi chạy backend với `MQTT_ENABLE=1`, cloud trả `{"bo":..,"s":..}` lên topic `<root>/<id>/ack` cho mỗi bản ghi nhận được. Từ lúc thiết bị nhận ack đầu tiên, bản ghi chỉ bị xoá khỏi vòng đệm khi được ack; quá `ACK_TIMEOUT_MS` không thấy ack thì gửi lại (cloud khử trùng lặp). Nếu cloud biến mất (`ACK_MAX_FAILS` lần liên tiếp) thiết bị quay về kiểu "gửi xong là xoá" nên demo chỉ có dashboard vẫn chạy như cũ. Kiểm thử: `make simack` trong `firmware/`.

## Cấu hình chính (`firmware/include/config.h`)
| Tham số | Ý nghĩa |
|---|---|
| `TOPIC_ROOT`, `DEVICE_ID` | Tên topic MQTT |
| `USE_TLS`, `PAYLOAD_PROTOBUF`, `CMD_TOKEN` | Bật TLS (demo `setInsecure`), gửi thêm Protobuf, token lệnh |
| `RING_CAPACITY` | Số bản ghi giữ được khi mất mạng (32) |
| `UV_NIGHT_ONLY`, `UV_ON_HOUR`, `UV_OFF_HOUR` | Lịch bật UV theo giờ (thêm điều kiện ngoài cảm biến ánh sáng; mặc định tắt) |
| `RAIN_*`, `HOT_*`, `COLD_*`, `DAY_MIN_CONF`, `DRY_HOLD_MS` | Ngưỡng các chế độ môi trường |
| `USE_BIN_LEVEL`, `BIN_EMPTY_CM`, `BIN_FULL_CM`, `BIN_FULL_PCT` | Đo mức đầy khoang bằng siêu âm |
| `HEAT_TARGET_C`, `HEAT_HOLD_MS`, `HEAT_MIN_INTERVAL_MS`, `HEAT_MIN_SOC`, `CHAMBER_SIM_MODEL` | Sấy diệt theo mẻ (đang đặt giá trị DEMO; giá trị thực tế ghi ở chú thích) |
| `ENABLE_IDLE_DEEP_SLEEP` | Ngủ sâu khi nhàn rỗi (PIR đánh thức) |
| `SIM_BATTERY_POT` | 1 = biến trở mô phỏng pin |
| `RELAY_ON_LEVEL` | Đổi sang `LOW` nếu relay kích mức thấp |

## Giới hạn đã biết
- Firmware đã build được bằng PlatformIO (espressif32@6.9.0); logic còn được chạy trên máy tính bằng `make sim` / `make simack`.
- Trên Wokwi camera vẫn là "camera ảo" (công tắc) và lệnh `test` trong firmware dùng bộ luật dự phòng trên dữ liệu tổng hợp; mô hình ảnh thật chạy ở cloud (`/api/classify`).
- IP102 là ảnh chụp ngoài đồng từ Internet, khác ảnh ESP32-CAM bên trong buồng bẫy; cần chụp thêm ảnh thật từ bẫy để tinh chỉnh. Mô hình hiện chỉ có sâu hại, chưa có côn trùng có lợi (có thể thêm INSECT204 bằng notebook).
- `cloud/schema.sql` (PostgreSQL) chưa chạy thử; bản chạy được dùng SQLite cùng cấu trúc.
- Thông số linh kiện là giá trị điển hình, cần đối chiếu datasheet.
