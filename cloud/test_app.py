import json, os, time, tempfile
os.environ["DB_PATH"] = os.path.join(tempfile.mkdtemp(), "t.db")
import jwt
from fastapi.testclient import TestClient
import app as A
c = TestClient(A.app)
ROOT = A.TOPIC_ROOT

def tok(u, p): r = c.post("/auth/login", json={"username": u, "password": p}); return r
def H(t): return {"Authorization": "Bearer " + t}

def load_stream():
    new = dup = 0
    for line in open(os.path.join(os.path.dirname(__file__), "sample_stream.jsonl")):
        r = json.loads(line)
        if A.db.ingest(r["topic"], json.dumps(r["payload"]) if not isinstance(r["payload"], str) else r["payload"], now=1_800_000_000 + r["t_ms"] / 1000): new += 1
        else: dup += 1
    return new, dup

def test_ingest_dedup_and_counts():
    new, dup = load_stream(); assert new == 45 and dup == 0
    new2, dup2 = load_stream(); assert new2 == 2 and dup2 == 43       # gửi lại toàn bộ (broker phát lại): 43 bản ghi bị khử trùng lặp (2 bản "status" luôn cập nhật)
    assert not A.db.ingest(f"{ROOT}/trap01/event", "không phải json")
    assert not A.db.ingest(f"{ROOT}/trap01/event", json.dumps({"d": "x"}))    # thiếu seq

def test_login_and_jwt():
    assert tok("viewer", "sai").status_code == 401
    r = tok("viewer", "viewer123"); assert r.status_code == 200 and r.json()["role"] == "viewer"
    assert c.get("/api/devices").status_code == 401
    assert c.get("/api/devices", headers=H("rac")).status_code == 401
    expired = jwt.encode({"sub": "viewer", "role": "viewer", "exp": int(time.time()) - 5}, A.JWT_SECRET, algorithm="HS256")
    assert c.get("/api/me", headers=H(expired)).status_code == 401
    forged = jwt.encode({"sub": "x", "role": "admin", "exp": int(time.time()) + 99}, "khoa-gia", algorithm="HS256")
    assert c.get("/api/me", headers=H(forged)).status_code == 401         # sai chữ ký

def test_rbac():
    load_stream()
    v = tok("viewer", "viewer123").json()["access_token"]; o = tok("operator", "operator123").json()["access_token"]
    assert c.get("/api/devices", headers=H(v)).json()[0]["device_id"] == "trap01"
    s = c.get("/api/summary?device_id=trap01", headers=H(v)).json()
    assert s["by_class"] == {"0": 20, "1": 2, "2": 2}                     # khớp nhật ký mô phỏng: 20 có hại, 2 có lợi, 2 không chắc
    assert len(c.get("/api/events?device_id=trap01&limit=5", headers=H(v)).json()) == 5
    assert c.post("/api/devices/trap01/cmd", json={"cmd": "uv", "v": 0}, headers=H(v)).status_code == 403   # viewer không được điều khiển
    assert c.post("/api/devices/trap01/cmd", json={"cmd": "uv", "v": 0}, headers=H(o)).status_code == 503   # chưa có MQTT
    sent = []; A.publisher = lambda t, p: sent.append((t, p))
    assert c.post("/api/devices/trap01/cmd", json={"cmd": "uv", "v": 0}, headers=H(o)).json()["sent"]
    assert sent == [(f"{ROOT}/trap01/cmd", '{"cmd": "uv", "v": 0}')]
    assert c.post("/api/devices/trap01/cmd", json={"cmd": "rm -rf"}, headers=H(o)).status_code == 400    # lệnh ngoài danh sách trắng


def test_reboot_does_not_collide():
    """Mất điện -> seq về 1 nhưng boot id khác: KHÔNG được coi là trùng lặp."""
    t = f"{ROOT}/devX/event"
    mk = lambda boot, seq: json.dumps({"d": "devX", "s": seq, "bo": boot, "t": 1_800_000_000 + seq, "u": seq, "k": 1, "c": 0, "cf": 90, "h": seq, "n": 0, "bn": 1, "v": 3.9, "p": 70, "fl": 1})
    assert A.db.ingest(t, mk(111, 1)) and not A.db.ingest(t, mk(111, 1))
    assert A.db.ingest(t, mk(222, 1))            # cùng seq=1, phiên khởi động khác -> bản ghi mới
    assert len(A.db.rows("SELECT 1 FROM events WHERE device_id='devX'")) == 2

def test_replayed_without_epoch_gets_reconstructed_time():
    """Thiết bị chưa có NTP (t=0): bản gửi bù phải được đặt đúng giờ theo uptime, không phải giờ nhận."""
    t = f"{ROOT}/devY/event"
    base = {"d": "devY", "bo": 7, "t": 0, "k": 1, "c": 0, "cf": 80, "h": 1, "n": 0, "bn": 1, "v": 3.9, "p": 70, "fl": 1}
    A.db.ingest(t, json.dumps({**base, "s": 1, "u": 100}), now=10_000.0)                 # trực tiếp: mốc = 10000 - 100 = 9900
    A.db.ingest(t, json.dumps({**base, "s": 2, "u": 130, "bf": 1}), now=10_500.0)       # gửi bù, nhận trễ 470 s -> phải là 9900+130 = 10030
    r = A.db.rows("SELECT seq, ts FROM events WHERE device_id='devY' ORDER BY seq")
    assert r[0]["ts"] == 10_000.0 and r[1]["ts"] == 10_030.0


def test_login_lockout_after_5_failures():
    for _ in range(5): assert tok("admin", "sai").status_code == 401
    assert tok("admin", "admin123").status_code == 429          # đang bị khoá, kể cả khi đúng mật khẩu
    A._fails["admin"] = (0, 0.0)                                # hết thời gian khoá
    assert tok("admin", "admin123").status_code == 200

def test_cmd_token_added_when_configured():
    o = tok("operator", "operator123").json()["access_token"]
    sent = []; A.publisher = lambda t, p: sent.append(p); A.CMD_TOKEN = "bi-mat"
    try: c.post("/api/devices/trap01/cmd", json={"cmd": "fan"}, headers=H(o))
    finally: A.CMD_TOKEN = ""
    assert json.loads(sent[0]) == {"cmd": "fan", "tok": "bi-mat"}     # khớp CMD_TOKEN trong config.h của firmware

def test_malformed_payloads_do_not_crash():
    t = f"{ROOT}/devY/event"
    for bad in ({"d": "devY", "s": 1, "bo": "abc"}, {"d": "devY", "s": 1, "u": "x"}, {"d": "devY", "s": 1, "t": "x"}, {"d": "devY", "s": -5}):
        assert A.db.ingest(t, json.dumps(bad)) is False
    assert A.db.ingest(t, json.dumps({"d": "devY", "s": 1, "x": "a" * 600})) is False       # quá dài


def test_ack_for_device():
    t = f"{ROOT}/trap01/event"; p = json.dumps({"d": "trap01", "s": 7, "bo": 55, "k": 1})
    assert A.make_ack(t, p) == (f"{ROOT}/trap01/ack", '{"bo":55,"s":7}')
    assert A.make_ack(f"{ROOT}/trap01/status", '{"online":true}') is None          # status không cần ack
    assert A.make_ack(t, json.dumps({"d": "khac", "s": 1})) is None               # d không khớp topic
    assert A.make_ack(t, "khong phai json") is None
    A.CMD_TOKEN = "bi-mat"
    try: assert json.loads(A.make_ack(t, p)[1])["tok"] == "bi-mat"
    finally: A.CMD_TOKEN = ""

# ---------------- Phân loại ảnh thật (/api/classify) - bỏ qua nếu chưa có mô hình trong ml/model
import io, pytest
import classifier as CL
need_model = pytest.mark.skipif(not CL.available(), reason="chưa có ml/model/insect_mnv3.onnx")

def _jpeg(color=(120, 110, 90)):
    from PIL import Image
    b = io.BytesIO(); Image.new("RGB", (227, 227), color).save(b, "JPEG"); return b.getvalue()

def test_classify_requires_auth():
    assert c.post("/api/classify", content=_jpeg()).status_code == 401
    assert c.post("/api/classify", content=_jpeg(), headers={"X-Device-Key": "sai"}).status_code == 401

@need_model
def test_classify_rejects_bad_input():
    v = tok("viewer", "viewer123").json()["access_token"]
    assert c.post("/api/classify", content=b"", headers=H(v)).status_code == 400
    assert c.post("/api/classify", content=b"khong phai anh", headers=H(v)).status_code == 400
    assert c.post("/api/classify", content=b"0" * (600 * 1024), headers=H(v)).status_code == 413

@need_model
def test_classify_blank_image_is_released():
    v = tok("viewer", "viewer123").json()["access_token"]
    r = c.post("/api/classify", content=_jpeg(), headers=H(v)); j = r.json()
    assert r.status_code == 200 and j["decision"] == "release"          # ảnh trống: không được bắt
    assert {"species", "prob", "threshold", "top"} <= set(j)

@need_model
def test_classify_device_key(monkeypatch):
    monkeypatch.setattr(A, "DEVICE_KEY", "khoa-thiet-bi-demo")
    r = c.post("/api/classify", content=_jpeg(), headers={"X-Device-Key": "khoa-thiet-bi-demo"})
    assert r.status_code == 200 and r.json()["by"] == "device"

# ---------------- Môi trường (ngày/đêm/mưa/nóng/lạnh)
def test_env_series():
    v = tok("viewer", "viewer123").json()["access_token"]
    rec = {"d": "trapEnv", "s": 1, "t": 0, "u": 5, "k": 0, "c": 2, "cf": 0, "a": 0, "h": 0, "n": 0, "bn": 0, "v": 3.9, "p": 70, "fl": 1, "r": -60,
           "dr": 0, "bo": 9, "bf": 0, "tc": 28.7, "hu": 82, "lx": 12, "rn": 0, "md": 0, "bp": 35}
    assert A.db.ingest(f"{ROOT}/trapEnv/telemetry", json.dumps(rec), now=1_800_000_100)
    rec2 = dict(rec, s=2, u=15, rn=75, md=2)
    assert A.db.ingest(f"{ROOT}/trapEnv/telemetry", json.dumps(rec2), now=1_800_000_110)
    r = c.get("/api/env?device_id=trapEnv", headers=H(v)).json()
    assert [x["md"] for x in r] == [0, 2] and r[1]["rn"] == 75 and r[0]["tc"] == 28.7
    assert c.get("/api/env?device_id=trapEnv").status_code == 401

def test_sterilize_command():
    o = tok("operator", "operator123").json()["access_token"]; v = tok("viewer", "viewer123").json()["access_token"]
    sent = []; A.publisher = lambda t, p: sent.append((t, p))
    try:
        assert c.post("/api/devices/trap01/cmd", json={"cmd": "sterilize"}, headers=H(v)).status_code == 403     # viewer không được ra lệnh sấy
        assert c.post("/api/devices/trap01/cmd", json={"cmd": "sterilize"}, headers=H(o)).status_code == 200
        assert c.post("/api/devices/trap01/cmd", json={"cmd": "heat_auto", "v": 0}, headers=H(o)).status_code == 200
        assert sent[0][0].endswith("/trap01/cmd") and json.loads(sent[0][1])["cmd"] == "sterilize" and json.loads(sent[1][1])["v"] == 0
    finally:
        A.publisher = None

def test_home_page():
    r = c.get("/"); assert r.status_code == 200 and "đang chạy" in r.text and "/docs" in r.text
    assert c.get("/favicon.ico").status_code == 204
