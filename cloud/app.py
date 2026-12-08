"""Cloud backend tối giản cho Smart Insect Trap (FastAPI + SQLite).
 - Thu nhận dữ liệu từ MQTT (paho) hoặc hàm ingest() -> CSDL, khử trùng lặp theo (device_id, seq)
 - Đăng nhập JWT (HS256, hết hạn 15 phút), phân quyền RBAC: viewer < operator < admin
 - REST API cho dashboard; lệnh điều khiển chỉ operator trở lên
Chạy:  pip install -r requirements.txt && uvicorn app:app --port 8081
Biến môi trường: JWT_SECRET, DB_PATH, MQTT_ENABLE=1, MQTT_HOST, MQTT_PORT, TOPIC_ROOT
"""
import hashlib, hmac, json, os, sqlite3, threading, time
from typing import Callable, Optional
import jwt
from fastapi import Depends, FastAPI, Header, HTTPException, Query, Request
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import HTMLResponse, Response
from fastapi.security import HTTPAuthorizationCredentials, HTTPBearer
from pydantic import BaseModel

JWT_SECRET = os.getenv("JWT_SECRET", "doi-secret-nay-khi-trien-khai-that-32+-ky-tu-ngau-nhien")   # phải đổi + lấy từ secret manager
JWT_ALG, JWT_TTL = "HS256", 15 * 60
DB_PATH = os.getenv("DB_PATH", "trap.db")
TOPIC_ROOT = os.getenv("TOPIC_ROOT", "huit/iot/nhom12/thao-demo-7391-smarttrap")
ROLE_RANK = {"viewer": 1, "operator": 2, "admin": 3}
CMD_WHITELIST = {"uv", "fan", "release", "empty_bin", "sterilize", "heat_auto"}   # sterilize: sấy diệt ngay; heat_auto: bật/tắt tự sấy mỗi ngày
CMD_TOKEN = os.getenv("CMD_TOKEN", "")            # trùng với CMD_TOKEN trong config.h của firmware (rỗng = không dùng)
DEVICE_KEY = os.getenv("DEVICE_KEY", "")          # khoá thiết bị cho ESP32-CAM gọi /api/classify (rỗng = chỉ cho người dùng có JWT)
MAX_FAILS, LOCK_S = 5, 60                         # chống dò mật khẩu: sai 5 lần -> khoá 60 giây
_fails: dict = {}

SCHEMA = """
CREATE TABLE IF NOT EXISTS devices(device_id TEXT PRIMARY KEY, fw TEXT, last_seen REAL, online INTEGER DEFAULT 0);
CREATE TABLE IF NOT EXISTS users(user_id INTEGER PRIMARY KEY, username TEXT UNIQUE, pw_hash TEXT, role TEXT CHECK(role IN('viewer','operator','admin')));
CREATE TABLE IF NOT EXISTS anchors(device_id TEXT, boot INTEGER, off REAL, PRIMARY KEY(device_id, boot));   -- giờ_nhận - uptime: dựng lại giờ cho bản ghi gửi bù không có epoch
CREATE TABLE IF NOT EXISTS telemetry(device_id TEXT, boot INTEGER, seq INTEGER, ts REAL, vbat REAL, soc INTEGER, flags INTEGER, rssi INTEGER, bin_count INTEGER,
  harmful_total INTEGER, beneficial_total INTEGER, dropped INTEGER, replayed INTEGER, raw TEXT, PRIMARY KEY(device_id, boot, seq));
CREATE TABLE IF NOT EXISTS events(device_id TEXT, boot INTEGER, seq INTEGER, ts REAL, cls INTEGER, conf INTEGER, replayed INTEGER, raw TEXT, PRIMARY KEY(device_id, boot, seq));
CREATE TABLE IF NOT EXISTS alerts(device_id TEXT, boot INTEGER, seq INTEGER, ts REAL, code INTEGER, raw TEXT, PRIMARY KEY(device_id, boot, seq));
CREATE INDEX IF NOT EXISTS ix_ev ON events(device_id, ts DESC);
"""

# ------------------------------------------------------------------ mật khẩu: PBKDF2-HMAC-SHA256 + muối
def hash_pw(pw: str, salt: Optional[bytes] = None) -> str:
    salt = salt or os.urandom(16)
    return salt.hex() + "$" + hashlib.pbkdf2_hmac("sha256", pw.encode(), salt, 200_000).hex()

def check_pw(pw: str, stored: str) -> bool:
    salt_hex, _ = stored.split("$")
    return hmac.compare_digest(hash_pw(pw, bytes.fromhex(salt_hex)), stored)

# ------------------------------------------------------------------ CSDL
class DB:
    def __init__(self, path: str):
        self.conn = sqlite3.connect(path, check_same_thread=False); self.conn.row_factory = sqlite3.Row
        self.lock = threading.Lock(); self.conn.executescript(SCHEMA)
        if not self.conn.execute("SELECT 1 FROM users LIMIT 1").fetchone():      # tài khoản mẫu cho đồ án
            for u, p, r in [("viewer", "viewer123", "viewer"), ("operator", "operator123", "operator"), ("admin", "admin123", "admin")]:
                self.conn.execute("INSERT INTO users(username,pw_hash,role) VALUES(?,?,?)", (u, hash_pw(p), r))
            self.conn.commit()

    def ingest(self, topic: str, payload: str, now: Optional[float] = None) -> bool:
        """Trả True nếu là bản ghi mới, False nếu trùng/không hợp lệ."""
        now = now or time.time(); kind = topic.rsplit("/", 1)[-1]
        try:
            dev = topic[len(TOPIC_ROOT) + 1:].split("/")[0] if topic.startswith(TOPIC_ROOT) else None
            m = json.loads(payload)
        except Exception:
            return False
        with self.lock:
            if kind == "status":
                if not dev: return False
                self.conn.execute("INSERT INTO devices(device_id,fw,last_seen,online) VALUES(?,?,?,?) ON CONFLICT(device_id) DO UPDATE SET online=excluded.online,last_seen=excluded.last_seen,fw=COALESCE(excluded.fw,fw)",
                                  (dev, m.get("fw"), now, 1 if m.get("online") else 0)); self.conn.commit(); return True
            if kind not in ("telemetry", "event", "alert") or not isinstance(m.get("s"), int) or not m.get("d"):
                return False
            try: boot = int(m.get("bo", 0)); up = m.get("u"); up = None if up is None else float(up)
            except (TypeError, ValueError): return False         # dữ liệu sai kiểu từ broker công cộng: bỏ, không làm sập worker
            d, seq = str(m["d"])[:32], m["s"]
            if len(payload) > 512 or seq < 0: return False
            if not m.get("bf") and up is not None:      # bản ghi trực tiếp: cập nhật mốc thời gian của phiên khởi động này
                self.conn.execute("INSERT INTO anchors VALUES(?,?,?) ON CONFLICT(device_id,boot) DO UPDATE SET off=excluded.off", (d, boot, now - up))
            try: tval = float(m["t"]) if m.get("t") else 0.0
            except (TypeError, ValueError): return False
            if tval: ts = tval
            else:                                       # thiết bị chưa có NTP: dựng giờ từ uptime + mốc, không dùng giờ nhận (sẽ sai với bản gửi bù)
                a = self.conn.execute("SELECT off FROM anchors WHERE device_id=? AND boot=?", (d, boot)).fetchone()
                ts = (a["off"] + up) if (a and up is not None) else now
            self.conn.execute("INSERT INTO devices(device_id,last_seen) VALUES(?,?) ON CONFLICT(device_id) DO UPDATE SET last_seen=excluded.last_seen", (d, now))
            raw = json.dumps(m, separators=(",", ":"))
            if kind == "telemetry":
                cur = self.conn.execute("INSERT OR IGNORE INTO telemetry VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)", (d, boot, seq, ts, m.get("v"), m.get("p"), m.get("fl"), m.get("r"), m.get("bn"), m.get("h"), m.get("n"), m.get("dr"), m.get("bf", 0), raw))
            elif kind == "event":
                cur = self.conn.execute("INSERT OR IGNORE INTO events VALUES(?,?,?,?,?,?,?,?)", (d, boot, seq, ts, m.get("c"), m.get("cf"), m.get("bf", 0), raw))
            else:
                cur = self.conn.execute("INSERT OR IGNORE INTO alerts VALUES(?,?,?,?,?,?)", (d, boot, seq, ts, m.get("a"), raw))
            self.conn.commit(); return cur.rowcount == 1

    def rows(self, sql: str, args=()):
        with self.lock: return [dict(r) for r in self.conn.execute(sql, args).fetchall()]

def make_ack(topic: str, payload: str):
    """Xác nhận cho thiết bị: trả (topic_ack, json) nếu là bản ghi telemetry/event/alert hợp lệ, ngược lại None.
    Ack được gửi cả khi bản ghi bị trùng (thiết bị gửi lại vì chưa thấy ack lần trước) để thiết bị xoá được khỏi vòng đệm."""
    try:
        if topic.rsplit("/", 1)[-1] not in ("telemetry", "event", "alert") or not topic.startswith(TOPIC_ROOT + "/"): return None
        m = json.loads(payload); dev = topic[len(TOPIC_ROOT) + 1:].split("/")[0]
        if not isinstance(m.get("s"), int) or m["s"] < 0 or str(m.get("d")) != dev: return None
        body = {"bo": int(m.get("bo", 0)), "s": m["s"]}
    except Exception:
        return None
    if CMD_TOKEN: body["tok"] = CMD_TOKEN
    return f"{TOPIC_ROOT}/{dev}/ack", json.dumps(body, separators=(",", ":"))

# ------------------------------------------------------------------ Ứng dụng
app = FastAPI(title="Smart Insect Trap API", version="1.0")
app.add_middleware(CORSMiddleware, allow_origins=os.getenv("CORS_ORIGINS", "*").split(","), allow_methods=["*"], allow_headers=["*"])
db = DB(DB_PATH)
publisher: Optional[Callable[[str, str], None]] = None      # gắn bởi worker MQTT (hoặc test)
bearer = HTTPBearer(auto_error=False)

class Login(BaseModel): username: str; password: str
class Cmd(BaseModel): cmd: str; v: Optional[int] = None

def current_user(cred: Optional[HTTPAuthorizationCredentials] = Depends(bearer)) -> dict:
    if not cred: raise HTTPException(401, "thiếu token")
    try: return jwt.decode(cred.credentials, JWT_SECRET, algorithms=[JWT_ALG])
    except jwt.ExpiredSignatureError: raise HTTPException(401, "token hết hạn")
    except jwt.PyJWTError: raise HTTPException(401, "token không hợp lệ")

def require(role: str):
    def dep(u: dict = Depends(current_user)):
        if ROLE_RANK.get(u.get("role"), 0) < ROLE_RANK[role]: raise HTTPException(403, f"cần vai trò {role} trở lên")
        return u
    return dep

@app.get("/", response_class=HTMLResponse, include_in_schema=False)
def home():
    """Trang chủ: cho biết backend đang chạy và chỉ đường tới tài liệu API / dashboard."""
    model = "có" if os.path.exists(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ml", "model", "insect_mnv3.onnx")) else "chưa có"
    mqtt_state = "đang bật" if publisher is not None else "đang tắt (chạy với MQTT_ENABLE=1 để nhận dữ liệu từ bẫy)"
    return f"""<!doctype html><html lang="vi"><meta charset="utf-8"><title>Smart Insect Trap API</title>
<style>body{{font:15px/1.6 system-ui,Segoe UI,sans-serif;max-width:640px;margin:40px auto;padding:0 16px;color:#1d2a22}}
code{{background:#eef2ee;padding:1px 6px;border-radius:4px}} a{{color:#1f6f4a}} li{{margin:4px 0}}</style>
<h2>✅ Smart Insect Trap API đang chạy</h2>
<ul><li>MQTT (nhận dữ liệu từ bẫy, gửi ack): {mqtt_state}</li>
<li>Topic gốc: <code>{TOPIC_ROOT}</code></li><li>Mô hình nhận diện ảnh: {model}</li></ul>
<p><b>Đây là backend, không phải giao diện.</b> Giao diện là file <code>dashboard/index.html</code>: mở bằng trình duyệt,
ô <b>URL API</b> để <code>http://localhost:8081</code>, đăng nhập <code>operator / operator123</code>.</p>
<ul><li><a href="/docs">/docs</a> - danh sách API (thử trực tiếp được)</li><li><a href="/healthz">/healthz</a> - kiểm tra sống</li></ul></html>"""

@app.get("/favicon.ico", include_in_schema=False)
def favicon(): return Response(status_code=204)

@app.get("/healthz")
def healthz(): return {"ok": True}

@app.post("/auth/login")
def login(b: Login):
    n, until = _fails.get(b.username, (0, 0.0))
    if until > time.time(): raise HTTPException(429, "thử sai nhiều lần, vui lòng đợi rồi thử lại")
    rows = db.rows("SELECT * FROM users WHERE username=?", (b.username,))
    ok = bool(rows) and check_pw(b.password, rows[0]["pw_hash"])
    if not rows: check_pw(b.password, hash_pw("x"))      # tốn thời gian như khi user tồn tại, tránh dò tên tài khoản qua độ trễ
    if not ok:
        n += 1; _fails[b.username] = (0, time.time() + LOCK_S) if n >= MAX_FAILS else (n, 0.0)
        raise HTTPException(401, "sai tài khoản hoặc mật khẩu")
    _fails.pop(b.username, None)
    role = rows[0]["role"]; now = int(time.time())
    return {"access_token": jwt.encode({"sub": b.username, "role": role, "iat": now, "exp": now + JWT_TTL}, JWT_SECRET, algorithm=JWT_ALG),
            "token_type": "bearer", "expires_in": JWT_TTL, "role": role}

@app.get("/api/me")
def me(u: dict = Depends(current_user)): return {"user": u["sub"], "role": u["role"]}

@app.get("/api/devices")
def devices(u: dict = Depends(require("viewer"))): return db.rows("SELECT device_id, fw, last_seen, online FROM devices ORDER BY device_id")

@app.get("/api/events")
def events(device_id: str, limit: int = Query(100, ge=1, le=1000), since: float = 0, u: dict = Depends(require("viewer"))):
    r = db.rows("SELECT raw FROM events WHERE device_id=? AND ts>=? ORDER BY ts DESC, boot DESC, seq DESC LIMIT ?", (device_id, since, limit))
    return [json.loads(x["raw"]) for x in r]

@app.get("/api/telemetry")
def telemetry(device_id: str, limit: int = Query(200, ge=1, le=2000), u: dict = Depends(require("viewer"))):
    r = db.rows("SELECT raw FROM telemetry WHERE device_id=? ORDER BY ts DESC, boot DESC, seq DESC LIMIT ?", (device_id, limit))
    return [json.loads(x["raw"]) for x in r]

@app.get("/api/env")
def env_series(device_id: str, limit: int = Query(500, ge=1, le=5000), u: dict = Depends(require("viewer"))):
    """Chuỗi môi trường (nhiệt độ, độ ẩm, ánh sáng, mưa, chế độ, mức đầy khoang) từ telemetry - để vẽ và đối chiếu số sâu bắt được với thời tiết."""
    r = db.rows("SELECT ts, raw FROM telemetry WHERE device_id=? ORDER BY ts DESC, boot DESC, seq DESC LIMIT ?", (device_id, limit))
    out = []
    for x in reversed(r):
        m = json.loads(x["raw"])
        if "md" in m: out.append({"ts": x["ts"], **{k: m.get(k) for k in ("tc", "hu", "lx", "rn", "md", "bp")}})
    return out

@app.get("/api/summary")
def summary(device_id: str, u: dict = Depends(require("viewer"))):
    c = db.rows("SELECT cls, COUNT(*) n FROM events WHERE device_id=? GROUP BY cls", (device_id,))
    last = db.rows("SELECT raw FROM telemetry WHERE device_id=? ORDER BY ts DESC, boot DESC, seq DESC LIMIT 1", (device_id,))
    return {"device_id": device_id, "by_class": {str(x["cls"]): x["n"] for x in c}, "latest": json.loads(last[0]["raw"]) if last else None}

@app.post("/api/devices/{device_id}/cmd")
def send_cmd(device_id: str, c: Cmd, u: dict = Depends(require("operator"))):
    if c.cmd not in CMD_WHITELIST: raise HTTPException(400, "lệnh không hợp lệ")
    if publisher is None: raise HTTPException(503, "chưa kết nối MQTT")
    body = {"cmd": c.cmd}
    if c.v is not None: body["v"] = int(c.v)
    if CMD_TOKEN: body["tok"] = CMD_TOKEN
    publisher(f"{TOPIC_ROOT}/{device_id}/cmd", json.dumps(body))
    return {"sent": True, "by": u["sub"]}

# ------------------------------------------------------------------ Phân loại ảnh thật (ESP32-CAM gửi JPEG -> trả quyết định bắt/thả)
MAX_IMG = 512 * 1024

def classify_caller(authorization: Optional[str] = Header(None), x_device_key: Optional[str] = Header(None)) -> str:
    if DEVICE_KEY and x_device_key and hmac.compare_digest(x_device_key, DEVICE_KEY): return "device"
    if authorization and authorization.lower().startswith("bearer "):
        return current_user(HTTPAuthorizationCredentials(scheme="Bearer", credentials=authorization[7:]))["sub"]
    raise HTTPException(401, "cần JWT hoặc X-Device-Key")

@app.post("/api/classify")
async def classify(request: Request, caller: str = Depends(classify_caller)):
    import classifier
    if not classifier.available(): raise HTTPException(503, "chưa có mô hình (chạy ml/train.py hoặc đặt MODEL_DIR)")
    data = await request.body()
    if not data: raise HTTPException(400, "thân yêu cầu phải là ảnh JPEG/PNG")
    if len(data) > MAX_IMG: raise HTTPException(413, "ảnh quá lớn (tối đa 512 KB)")
    thr = request.query_params.get("threshold")          # dashboard thử ngưỡng khác (0.05-0.99), không đổi cấu hình máy chủ
    try: thr = min(0.99, max(0.05, float(thr))) if thr else None
    except ValueError: raise HTTPException(400, "threshold phải là số 0-1")
    try: r = classifier.classify_bytes(data, threshold=thr)
    except ValueError as e: raise HTTPException(400, str(e))
    r["by"] = caller
    return r

# ------------------------------------------------------------------ Worker MQTT (tuỳ chọn)
def start_mqtt():
    import paho.mqtt.client as mqtt
    global publisher
    cl = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="trap-cloud-" + os.urandom(3).hex())
    cl.on_connect = lambda c, *_: [c.subscribe(f"{TOPIC_ROOT}/+/{t}", 1) for t in ("telemetry", "event", "alert", "status")]
    def on_message(c, _u, msg):
        text = msg.payload.decode("utf-8", "ignore")
        db.ingest(msg.topic, text)
        a = make_ack(msg.topic, text)
        if a: c.publish(a[0], a[1], qos=1)                  # xác nhận đã nhận -> thiết bị mới xoá bản ghi khỏi vòng đệm
    cl.on_message = on_message
    cl.connect_async(os.getenv("MQTT_HOST", "broker.hivemq.com"), int(os.getenv("MQTT_PORT", "1883")), 30); cl.loop_start()
    publisher = lambda t, p: cl.publish(t, p, qos=1)

if os.getenv("MQTT_ENABLE") == "1": start_mqtt()
