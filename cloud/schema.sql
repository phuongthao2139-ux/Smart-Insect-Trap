-- Smart Insect Trap - mô hình CSDL lai (hybrid) cho tầng Cloud
-- PostgreSQL 15+ ; phần chuỗi thời gian dùng TimescaleDB (hypertable). Không có Timescale vẫn chạy (bỏ 3 lệnh create_hypertable).
-- Quan hệ (Relational): người dùng, vai trò, vị trí, thiết bị  -> ít thay đổi, cần ràng buộc & JOIN
-- Chuỗi thời gian (Time-series): telemetry, events, alerts      -> ghi liên tục, truy vấn theo khoảng thời gian

CREATE TABLE sites (
  site_id      SERIAL PRIMARY KEY,
  name         TEXT NOT NULL,                 -- vd: "Vườn rau Củ Chi - luống A"
  lat          DOUBLE PRECISION, lon DOUBLE PRECISION
);

CREATE TABLE devices (
  device_id    TEXT PRIMARY KEY,              -- "trap01" (khớp topic MQTT)
  site_id      INT REFERENCES sites(site_id),
  fw_version   TEXT,
  cert_fpr     TEXT UNIQUE,                   -- vân tay chứng chỉ X.509 của thiết bị (xác thực mTLS)
  created_at   TIMESTAMPTZ NOT NULL DEFAULT now(),
  last_seen    TIMESTAMPTZ,
  online       BOOLEAN NOT NULL DEFAULT false -- cập nhật từ topic status (LWT)
);

CREATE TABLE users (
  user_id      SERIAL PRIMARY KEY,
  username     TEXT UNIQUE NOT NULL,
  pw_hash      TEXT NOT NULL,                 -- băm có muối (argon2id/bcrypt/PBKDF2), KHÔNG lưu mật khẩu rõ
  role         TEXT NOT NULL CHECK (role IN ('viewer','operator','admin'))
);

-- Phân quyền theo thiết bị: người dùng chỉ thấy thiết bị được gán (admin thấy tất cả)
CREATE TABLE user_devices (
  user_id      INT  REFERENCES users(user_id) ON DELETE CASCADE,
  device_id    TEXT REFERENCES devices(device_id) ON DELETE CASCADE,
  PRIMARY KEY (user_id, device_id)
);

-- Hypertable buộc khoá duy nhất phải chứa cột thời gian (ts), nên KHÔNG dùng được để khử trùng lặp.
-- Dịch vụ thu nhận ghi khoá vào bảng thường này trước: chèn thành công mới ghi dữ liệu.
CREATE TABLE ingest_seen (
  device_id TEXT NOT NULL, boot INT NOT NULL, seq BIGINT NOT NULL, kind SMALLINT NOT NULL,
  seen_at TIMESTAMPTZ NOT NULL DEFAULT now(),
  PRIMARY KEY (device_id, boot, seq, kind)
);
-- INSERT INTO ingest_seen(device_id,boot,seq,kind) VALUES ($1,$2,$3,$4) ON CONFLICT DO NOTHING RETURNING 1;  -- rỗng = trùng, bỏ qua
-- Dọn khoá cũ: DELETE FROM ingest_seen WHERE seen_at < now() - interval '30 days';

-- ---------- chuỗi thời gian ----------
CREATE TABLE telemetry (
  ts           TIMESTAMPTZ NOT NULL,          -- thời điểm đo (epoch của thiết bị, nếu 0 thì giờ nhận)
  device_id    TEXT NOT NULL REFERENCES devices(device_id),
  boot         INT    NOT NULL,               -- mã phiên khởi động (đổi mỗi lần mất điện)
  seq          BIGINT NOT NULL,               -- số thứ tự trong phiên; khoá khử trùng lặp là (device_id, boot, seq)
  vbat         REAL, soc SMALLINT, flags SMALLINT, rssi SMALLINT, bin_count SMALLINT,
  harmful_total INT, beneficial_total INT, dropped INT, replayed BOOLEAN NOT NULL DEFAULT false,
  temp_c       REAL, humidity SMALLINT, light_pct SMALLINT, rain_pct SMALLINT,   -- môi trường (DHT22, LDR, cảm biến mưa)
  mode         SMALLINT,                      -- 0 đêm, 1 ngày, 2 mưa, 3 nóng, 4 lạnh
  bin_pct      SMALLINT,                      -- mức đầy khoang (siêu âm)
  PRIMARY KEY (device_id, boot, seq, ts)
);
CREATE TABLE events (
  ts           TIMESTAMPTZ NOT NULL,
  device_id    TEXT NOT NULL REFERENCES devices(device_id),
  boot         INT NOT NULL,
  seq          BIGINT NOT NULL,
  cls          SMALLINT NOT NULL CHECK (cls IN (0,1,2)),   -- 0 có hại, 1 có lợi, 2 chưa chắc
  conf         SMALLINT, replayed BOOLEAN NOT NULL DEFAULT false,
  image_ref    TEXT,                          -- (mở rộng) đường dẫn ảnh JPEG trong object storage, gửi Cloud Object Detection
  verified_cls SMALLINT,                      -- (mở rộng) kết quả xác minh từ Cloud Object Detection
  PRIMARY KEY (device_id, boot, seq, ts)
);
CREATE TABLE alerts (
  ts           TIMESTAMPTZ NOT NULL,
  device_id    TEXT NOT NULL REFERENCES devices(device_id),
  boot         INT NOT NULL,
  seq          BIGINT NOT NULL,
  code         SMALLINT NOT NULL,             -- 1 pin yếu, 2 khoang đầy, 3 pin cạn
  acked_by     INT REFERENCES users(user_id), acked_at TIMESTAMPTZ,
  PRIMARY KEY (device_id, boot, seq, ts)
);
SELECT create_hypertable('telemetry','ts', chunk_time_interval => INTERVAL '7 days');
SELECT create_hypertable('events',   'ts', chunk_time_interval => INTERVAL '30 days');
SELECT create_hypertable('alerts',   'ts', chunk_time_interval => INTERVAL '30 days');

CREATE INDEX ON events (device_id, ts DESC);
CREATE INDEX ON telemetry (device_id, ts DESC);

-- Nén & vòng đời dữ liệu (Timescale): telemetry thô giữ 90 ngày, gộp theo giờ giữ vô hạn
-- ALTER TABLE telemetry SET (timescaledb.compress, timescaledb.compress_segmentby='device_id');
-- SELECT add_compression_policy('telemetry', INTERVAL '14 days');
-- SELECT add_retention_policy('telemetry', INTERVAL '90 days');

-- ---------- truy vấn mẫu cho dashboard ----------
-- 1) Số côn trùng theo loại, mỗi 10 phút, 24 giờ gần nhất (biểu đồ cột)
-- SELECT time_bucket('10 minutes', ts) AS b, cls, count(*) FROM events
--  WHERE device_id = 'trap01' AND ts > now() - interval '24 hours' GROUP BY b, cls ORDER BY b;
-- 2) Điện áp pin mới nhất của mọi thiết bị
-- SELECT DISTINCT ON (device_id) device_id, ts, vbat, soc FROM telemetry ORDER BY device_id, ts DESC;
-- 3) Cảnh báo chưa xử lý
-- SELECT * FROM alerts WHERE acked_at IS NULL ORDER BY ts DESC;
