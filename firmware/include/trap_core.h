// trap_core.h - Phần lõi thuần C++ (KHÔNG phụ thuộc Arduino) của Bẫy côn trùng thông minh.
// Tách riêng để kiểm thử được trên máy tính (host test) mà không cần phần cứng/Wokwi.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace trap {

// ---------------------------------------------------------------- Phân loại
enum Species : uint8_t { HARMFUL = 0, BENEFICIAL = 1, UNCERTAIN = 2 };

struct Features {          // đặc trưng trích từ ảnh camera (ESP32-CAM) - ở bản mô phỏng được sinh ảo
  float   size_mm;         // kích thước thân ước lượng
  uint8_t r, g, b;         // màu trung bình vùng côn trùng
};

struct Classification {
  Species cls;
  uint8_t conf;            // độ tin cậy 0..100 (%)
  float   score;           // [-1..+1]; âm = có hại, dương = có lợi
};

// Thuật toán đơn giản dựa trên kích thước + độ bão hoà màu (đúng phạm vi giai đoạn 2)
Classification classify(const Features& f, float uncertainBand = 0.25f);

// Bộ sinh số giả ngẫu nhiên xorshift32 (dùng cho camera ảo, tái lập được khi test)
class Rng {
 public:
  explicit Rng(uint32_t seed = 2463534242u) : s_(seed ? seed : 1u) {}
  uint32_t next() { s_ ^= s_ << 13; s_ ^= s_ >> 17; s_ ^= s_ << 5; return s_; }
  float f(float lo, float hi) { return lo + (hi - lo) * ((next() >> 8) / 16777216.0f); }
 private:
  uint32_t s_;
};

// "Camera ảo": sinh đặc trưng như kết quả trích xuất từ ảnh ESP32-CAM.
// wantBeneficial=true -> kiểu ong/bướm; false -> kiểu muỗi/ruồi. ambiguousPct% số mẫu rơi vào vùng nhập nhằng.
Features synthFeatures(Rng& rng, bool wantBeneficial, uint8_t ambiguousPct = 8);

// Chạy thử hàng loạt: thả nHarm con có hại + nBen con có lợi qua bộ phân loại, thống kê ma trận nhầm lẫn.
struct TrialResult {
  uint16_t nHarm, nBen;
  uint16_t hAsH, hAsB, hAsU;   // thật = có hại, máy nói: có hại / có lợi / không chắc
  uint16_t bAsH, bAsB, bAsU;   // thật = có lợi, máy nói: có hại / có lợi / không chắc
};
TrialResult runTrial(Rng& rng, uint16_t nHarm, uint16_t nBen, uint8_t ambiguousPct = 8);

// ---------------------------------------------------------------- Pin
// SOC (%) từ điện áp Li-ion 1 cell (đường cong xả điển hình, nội suy tuyến tính)
uint8_t socFromVoltage(float v);

// ---------------------------------------------------------------- Bộ lọc nhiễu phần mềm
float median3(float a, float b, float c);
float median5(const float* x);           // x[5]

class Ema {                               // lọc thông thấp bậc 1
 public:
  explicit Ema(float alpha = 0.2f) : a_(alpha), y_(0), init_(false) {}
  float update(float x) { if (!init_) { y_ = x; init_ = true; } else y_ += a_ * (x - y_); return y_; }
  float value() const { return y_; }
 private:
  float a_, y_; bool init_;
};

// Chống rung / chống nhiễu PIR: chỉ chấp nhận khi mức CAO ổn định >= confirmMs,
// sau mỗi sự kiện bỏ qua kích mới trong lockoutMs.
class PirFilter {
 public:
  PirFilter(uint32_t confirmMs = 50, uint32_t lockoutMs = 3000)
    : confirm_(confirmMs), lockout_(lockoutMs), highSince_(0), lastEvt_(0), wasHigh_(false), armed_(true), haveEvt_(false) {}
  // trả true đúng 1 lần cho mỗi sự kiện hợp lệ
  bool update(bool rawHigh, uint32_t nowMs);
 private:
  uint32_t confirm_, lockout_, highSince_, lastEvt_;
  bool wasHigh_, armed_, haveEvt_;
};

// ---------------------------------------------------------------- Bản ghi + Ring buffer
enum RecType : uint8_t { REC_TELEMETRY = 0, REC_EVENT = 1, REC_ALERT = 2 };
enum AlertCode : uint8_t { AL_NONE = 0, AL_LOW_BATT = 1, AL_BIN_FULL = 2, AL_CRITICAL = 3, AL_OVERHEAT = 4,
                          AL_KILL_DONE = 5, AL_HEAT_FAIL = 6, AL_HEAT_CUTOFF = 7 };   // 5: sấy xong (thông tin), 6: sấy không đạt nhiệt, 7: quá nhiệt khoang - ngắt khẩn
enum Flags : uint8_t { F_UV = 1, F_FAN = 2, F_BIN_FULL = 4, F_LOW_BATT = 8, F_POWER_SAVE = 16, F_SERVO_OPEN = 32, F_SENSOR_ERR = 64, F_HEATING = 128 };

// ---------------------------------------------------------------- Môi trường: ngày/đêm, mưa, nóng, lạnh
// Thứ tự ưu tiên: MƯA > NÓNG > LẠNH > ĐÊM/NGÀY
enum EnvMode : uint8_t { MODE_NIGHT = 0, MODE_DAY = 1, MODE_RAIN = 2, MODE_HOT = 3, MODE_COLD = 4 };
const char* modeName(EnvMode m);                 // tên không dấu cho Serial/OLED

struct EnvReading {
  float   tempC, hum;      // DHT22
  bool    tempOk;          // false = đọc DHT lỗi -> bỏ qua luật nóng/lạnh
  uint8_t lightPct;        // 0..100 (LDR)
  uint8_t rainPct;         // 0..100 (cảm biến mưa, 0 = khô)
};
struct EnvConfig {
  uint8_t darkPct, brightPct;          // trễ ngày/đêm (vd 30/45)
  uint8_t rainOnPct, rainOffPct;       // trễ mưa (vd 60/40)
  float   hotOnC, hotOffC;             // vd 40/37
  float   coldOnC, coldOffC;           // vd 15/17
  uint32_t dryHoldMs;                  // tạnh mưa phải khô liên tục bấy lâu mới bỏ chế độ mưa (cánh quạt, mạch còn ướt)
};
// Cách bẫy hành xử ở từng chế độ
struct ModePolicy {
  bool    uv;              // được bật đèn UV dẫn dụ
  bool    trapActive;      // có xử lý côn trùng vào bẫy không (false: bỏ qua kích PIR)
  bool    fan;             // được bật quạt hút
  uint8_t minTrapConf;     // độ tin cậy tối thiểu để HÚT con có hại (ban ngày cao hơn vì ong/bướm hay bay)
};
ModePolicy policyFor(EnvMode m, uint8_t dayMinConf);

class EnvState {           // giữ trạng thái + trễ để không nhảy chế độ liên tục
 public:
  explicit EnvState(const EnvConfig& c) : c_(c), dark_(false), rain_(false), hot_(false), cold_(false), lastWet_(0), mode_(MODE_DAY) {}
  EnvMode update(const EnvReading& r, uint32_t nowMs);
  EnvMode mode() const { return mode_; }
  void forceDry() { rain_ = false; }      // bỏ thời gian chờ khô (dùng khi chỉnh thời tiết từ dashboard để trình diễn)
  bool dark() const { return dark_; }
 private:
  EnvConfig c_; bool dark_, rain_, hot_, cold_; uint32_t lastWet_; EnvMode mode_;
};

// ---------------------------------------------------------------- Sấy diệt côn trùng trong khoang (theo MẺ, không sấy từng con)
// Mỗi ngày tối đa 1 mẻ, vào lúc nắng (dùng điện dư của tấm pin): nung khoang tới targetC rồi GIỮ đủ holdMs ở điểm nguội nhất.
enum HeatState : uint8_t { HEAT_IDLE = 0, HEAT_WARMING = 1, HEAT_HOLDING = 2 };
enum HeatEvent : uint8_t { HE_NONE = 0, HE_STARTED, HE_REACHED, HE_DONE, HE_ABORT_ENV, HE_ABORT_BATT, HE_TIMEOUT, HE_CUTOFF, HE_SENSOR };
struct HeatConfig {
  float    targetC, hystC, cutoffC;  // vd 60 / 2 / 75
  uint32_t holdMs;                    // giữ >= target-hyst bấy lâu là diệt xong (thực tế 15 phút)
  uint32_t maxWarmMs;                 // quá lâu không đạt nhiệt -> báo lỗi (tấm sưởi hỏng / hở nắp)
  uint32_t minIntervalMs;             // tối thiểu giữa hai mẻ (thực tế ~20 giờ)
  uint8_t  minSoc, abortSoc;          // pin >= minSoc mới bắt đầu; tụt < abortSoc thì dừng
};
const char* heatEventName(HeatEvent e);
class Sterilizer {
 public:
  explicit Sterilizer(const HeatConfig& c) : c_(c), st_(HEAT_IDLE), on_(false), ran_(false), start_(0), last_(0), lastEnd_(0), held_(0) {}
  // startAllowed: đang NGÀY nắng (và trong khung giờ trưa nếu có NTP); abortEnv: mưa/đêm xuống...
  // alive: số côn trùng có hại trong khoang chưa diệt; force: lệnh "sấy ngay" (vẫn phải đủ pin + cảm biến tốt)
  HeatEvent update(uint32_t now, float chamberC, bool sensorOk, bool startAllowed, bool abortEnv, uint8_t soc, uint16_t alive, bool force = false);
  bool heaterOn() const { return on_; }
  HeatState state() const { return st_; }
  bool active() const { return st_ != HEAT_IDLE; }
  bool due(uint32_t now) const { return !ran_ || now - lastEnd_ >= c_.minIntervalMs; }   // đã đủ khoảng cách từ mẻ trước
  uint32_t waitLeftMs(uint32_t now) const { return due(now) ? 0 : c_.minIntervalMs - (now - lastEnd_); }
  uint32_t heldMs() const { return held_; }
 private:
  HeatEvent stop(uint32_t now, HeatEvent e) { st_ = HEAT_IDLE; on_ = false; lastEnd_ = now; ran_ = true; return e; }
  HeatConfig c_; HeatState st_; bool on_, ran_; uint32_t start_, last_, lastEnd_, held_;
};

// Nhiệt độ từ module NTC 10k (beta 3950, NTC nối GND, điện trở 10k lên VCC) theo tỉ lệ điện áp 0..1
float ntcCelsius(float ratio, float beta = 3950.0f);

// ---------------------------------------------------------------- Buồng chờ hai cửa: quyết định cho CẢ ĐỢT côn trùng trong buồng
// Cửa vào đóng -> camera phân loại từng con -> nếu tất cả chắc chắn là có hại thì hút cả đợt xuống khoang,
// chỉ cần một con có lợi / không chắc thì thả cả đợt (con có hại sẽ bị đèn dụ quay lại lần sau).
enum BatchAction : uint8_t { BATCH_SUCK = 0, BATCH_RELEASE = 1 };
struct BatchResult { BatchAction action; uint8_t harmful, beneficial, uncertain, lowConf; };
BatchResult decideBatch(const Classification* c, uint8_t n, uint8_t minTrapConf, bool uncertainReleases);

// Mức đầy khoang (%) từ khoảng cách siêu âm: khoang rỗng = emptyCm, đầy = fullCm
uint8_t binFillPct(float distanceCm, float emptyCm, float fullCm);

struct Record {            // POD - đặt được trong RTC memory
  uint32_t seq;
  uint32_t ts;             // epoch (s), 0 nếu chưa đồng bộ NTP
  uint32_t uptime_s;
  uint16_t harmful, beneficial;
  uint16_t vbat_mv;
  uint16_t dropped;        // số bản ghi bị ghi đè do tràn bộ đệm
  uint16_t boot;           // mã phiên khởi động (ngẫu nhiên mỗi lần cấp nguồn) -> (boot,seq) không trùng khi seq quay về 1
  int8_t   rssi;
  uint8_t  type, cls, conf, soc, flags, alert, bin;   // bin = số côn trùng có hại đã hút vào khoang (thống kê)
  int16_t  temp_dC;        // nhiệt độ x10 (°C)
  uint8_t  hum, light, rain, mode, binPct;           // độ ẩm %, ánh sáng %, mưa %, EnvMode, mức đầy khoang %
  int16_t  chamber_dC;     // nhiệt độ khoang x10 (°C)
  uint8_t  heat;           // HeatState
  uint16_t alive;          // số côn trùng có hại trong khoang chưa được sấy diệt
  uint16_t entries;        // tổng số côn trùng đã vào buồng chờ (đếm bằng cảm biến lối vào)
  uint8_t  stage;          // trạng thái buồng chờ (StageState trong main.cpp)
  uint8_t  intake;         // 1 = quạt hút nhẹ đang chạy
  uint8_t  waiting;        // số con đang chờ ngoài cửa vào (cửa đang đóng)
};

// Ring buffer POD (không constructor) -> dùng được với RTC_DATA_ATTR.
// Khi đầy: loại bản TELEMETRY cũ nhất trước (số đo lặp lại, mất ít giá trị);
// chỉ khi không còn telemetry mới loại bản cũ nhất (sự kiện/cảnh báo). Tăng bộ đếm dropped.
template <size_t N>
struct RingBuffer {
  Record   buf[N];
  uint16_t head, count, dropped;
  void init() { head = 0; count = 0; dropped = 0; }
  size_t capacity() const { return N; }
  size_t size() const { return count; }
  bool   empty() const { return count == 0; }
  void push(const Record& r) {
    if (count == N) {
      size_t victim = 0;
      for (size_t i = 0; i < count; i++) if (buf[(head + i) % N].type == REC_TELEMETRY) { victim = i; break; }
      if (victim == 0) head = (head + 1) % N;
      else for (size_t i = victim; i + 1 < count; i++) buf[(head + i) % N] = buf[(head + i + 1) % N];
      count--; dropped++;
    }
    buf[(head + count) % N] = r; count++;
  }
  const Record* peek() const { return count ? &buf[head] : nullptr; }
  const Record* at(size_t i) const { return i < count ? &buf[(head + i) % N] : nullptr; }   // phần tử thứ i tính từ cũ nhất
  void pop() { if (count) { head = (head + 1) % N; count--; } }
};

// ---------------------------------------------------------------- Lịch bật UV (hỗ trợ cả khung giờ qua nửa đêm)
inline bool inWindow(int hour, int onHour, int offHour) {
  return onHour <= offHour ? (hour >= onHour && hour < offHour) : (hour >= onHour || hour < offHour);
}

// ---------------------------------------------------------------- Mã hoá gói tin
// JSON gọn (khoá ngắn). Trả về số byte (không tính '\0'), hoặc -1 nếu không đủ chỗ.
int encodeJson(const Record& r, const char* deviceId, bool replayed, char* out, size_t cap);
// Protobuf (wire format viết tay, khớp proto/trap.proto). Trả số byte, hoặc 0 nếu không đủ chỗ.
size_t encodeProto(const Record& r, bool replayed, uint8_t* out, size_t cap);

// ---------------------------------------------------------------- Kết nối lại (Exponential backoff + jitter)
class Backoff {
 public:
  Backoff(uint32_t baseMs = 1000, uint32_t maxMs = 60000) : base_(baseMs), max_(maxMs), cur_(baseMs) {}
  uint32_t next(uint32_t jitterSeed) {      // thời gian chờ trước lần thử kế tiếp
    uint32_t w = cur_ + (jitterSeed % (cur_ / 4 + 1));
    cur_ = (cur_ * 2 > max_) ? max_ : cur_ * 2;
    return w;
  }
  void reset() { cur_ = base_; }
  uint32_t current() const { return cur_; }
 private:
  uint32_t base_, max_, cur_;
};

}  // namespace trap
