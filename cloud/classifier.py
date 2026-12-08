"""Bộ phân loại ảnh côn trùng thật (MobileNetV3, huấn luyện trên IP102 bằng ml/colab/train_insect_colab.ipynb), chạy bằng ONNX Runtime.

Quy tắc quyết định (giống UNCERTAIN_RELEASES của firmware):
  trap    nếu loài dự đoán là sâu hại (role == harmful) VÀ độ tin cậy >= ngưỡng
  release mọi trường hợp còn lại (côn trùng lạ / có lợi / ảnh không rõ)
Độ tin cậy = max(xác suất loài, tổng xác suất cả NHÓM của loài đó). IP102 có nhiều loài rất giống nhau
(3 loài bọ trĩ, 4 loài rầy, 7 loài rệp...), mô hình hay chia xác suất cho các loài cùng nhóm nên từng loài
không vượt ngưỡng dù chắc chắn là bọ trĩ. Cả nhóm đều là sâu hại nên biết đúng nhóm là đủ để bắt.
Thư mục mô hình: biến môi trường MODEL_DIR (mặc định ../ml/model) chứa insect_mnv3.onnx + labels.json.
"""
import io, json, os, threading
from typing import Optional

import numpy as np
from PIL import Image

MODEL_DIR = os.getenv("MODEL_DIR", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ml", "model"))
THRESHOLD_OVERRIDE = os.getenv("CLASSIFY_THRESHOLD")   # đổi ngưỡng bắt mà không cần train lại (xem docs/figures/fig_ml_tradeoff.png)
_lock, _sess, _meta = threading.Lock(), None, None


def available() -> bool:
    return os.path.exists(os.path.join(MODEL_DIR, "insect_mnv3.onnx")) and os.path.exists(os.path.join(MODEL_DIR, "labels.json"))


def _load():
    global _sess, _meta
    with _lock:
        if _sess is None:
            import onnxruntime as ort                     # chỉ cần khi dùng tính năng phân loại ảnh
            _meta = json.load(open(os.path.join(MODEL_DIR, "labels.json"), encoding="utf-8"))
            _sess = ort.InferenceSession(os.path.join(MODEL_DIR, "insect_mnv3.onnx"), providers=["CPUExecutionProvider"])
    return _sess, _meta


def preprocess(img: Image.Image, size: int, mean, std) -> np.ndarray:
    """Giống tf_eval() lúc huấn luyện: cạnh ngắn = size, cắt giữa size x size, chuẩn hoá ImageNet."""
    img = img.convert("RGB"); w, h = img.size; s = size / min(w, h)
    img = img.resize((max(size, round(w * s)), max(size, round(h * s))), Image.BILINEAR)
    w, h = img.size; l, t = (w - size) // 2, (h - size) // 2
    x = np.asarray(img.crop((l, t, l + size, t + size)), dtype=np.float32) / 255.0
    x = (x - np.array(mean, np.float32)) / np.array(std, np.float32)
    return x.transpose(2, 0, 1)[None]


# Nhóm sâu hại theo từ khoá trong tên loài IP102 (tên nhóm hiển thị tiếng Việt)
GROUPS = [
    ("bọ trĩ", ["thrips"]),
    ("rầy", ["plant hopper", "leafhopper", "cicadell", "erythroneura", "lawana", "salurnis"]),
    ("rệp muội", ["aphid", "oataphid", "toxoptera", "aphis", "green bug", "viteus"]),
    ("rệp sáp / rệp vảy", ["pseudococcus", "icerya", "unaspis", "ceroplastes", "chrysomphalus", "parlatoria", "nipaecoccus"]),
    ("bọ phấn", ["trialeurodes", "aleurocanthus"]),
    ("nhện / ve hại", ["spider", "mite", "penthaleus", "colomerus", "brevipoalpus", "polyphagotarsonemus", "panonchus", "phyllocoptes"]),
    ("sâu đục thân", ["borer", "stemfly", "stem maggot"]),
    ("sâu xám / sâu keo / sâu khoang", ["cutworm", "army worm", "prodenia"]),
    ("vòi voi / mọt", ["weevil", "deporaus", "sternochetus"]),
    ("ruồi đục quả", ["bactrocera", "dacus", "tetradacus"]),
    ("muỗi năn", ["midge", "dasineura"]),
    ("bọ xít mù", ["plant bug", "miridae", "apolygus"]),
    ("ban miêu", ["blister beetle", "lytta"]),
]


def group_of(species: str) -> Optional[str]:
    s = species.lower()
    return next((g for g, kws in GROUPS if any(k in s for k in kws)), None)


def classify_bytes(data: bytes, threshold: Optional[float] = None, top_k: int = 3) -> dict:
    sess, meta = _load()
    try: img = Image.open(io.BytesIO(data)); img.load()
    except Exception: raise ValueError("không đọc được ảnh")
    prob = sess.run(None, {"image": preprocess(img, meta["input_size"], meta["mean"], meta["std"])})[0][0]
    thr = threshold if threshold is not None else (float(THRESHOLD_OVERRIDE) if THRESHOLD_OVERRIDE else meta["threshold"])
    order = np.argsort(-prob)[:top_k]; best = int(order[0]); cls = meta["classes"][best]
    p_best = float(prob[best]); grp = group_of(cls["species"])
    p_grp = float(sum(prob[i] for i, c in enumerate(meta["classes"]) if grp and group_of(c["species"]) == grp)) if grp else p_best
    conf = max(p_best, p_grp)
    sure = conf >= thr
    trap = cls.get("role") == "harmful" and sure
    return {"decision": "trap" if trap else "release",
            "species": cls["species"] if sure else "khong ro",
            "role": cls.get("role") if sure else "unknown",
            "group": grp, "group_prob": round(p_grp, 4), "confidence": round(conf, 4),
            "guess": cls["species"],
            "prob": round(p_best, 4), "threshold": thr,
            "top": [{"species": meta["classes"][int(i)]["species"], "prob": round(float(prob[i]), 4)} for i in order]}
