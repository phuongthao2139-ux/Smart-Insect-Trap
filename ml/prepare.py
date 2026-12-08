"""Chuẩn bị dữ liệu thật (Xie24) cho bộ phân loại côn trùng.

Vấn đề của bộ Xie24 gốc: rất nhiều ảnh là BẢN SAO (trùng y hệt) hoặc bản LẬT/XOAY của cùng một ảnh.
Nếu chia train/test ngẫu nhiên theo từng tệp, bản lật của ảnh test nằm sẵn trong train -> độ chính xác ảo (~99%).
Script này:
  1. bỏ ảnh trùng y hệt (md5)
  2. gom các ảnh là bản lật/xoay của nhau thành một NHÓM (dHash bất biến theo 8 phép lật/xoay)
  3. chia train/val/test theo NHÓM, không theo tệp
  4. giữ riêng một số loài làm "côn trùng lạ" (mô hình không được học) để đo khả năng TỪ CHỐI loài chưa biết

Chạy:  python3 prepare.py --data "<thư mục Xie dataset>" --out splits.json
"""
import argparse, collections, hashlib, json, os, random, re
import numpy as np
from PIL import Image, ImageOps

# Loài giữ riêng, KHÔNG dùng để huấn luyện (chọn trải đều các bộ: bướm/ngài, rầy, bọ xít, bọ cánh cứng)
UNKNOWN_TUNE = ["15_Pieris rapae", "13_Eurydema dominulus"]                       # dùng chọn ngưỡng từ chối
UNKNOWN_TEST = ["12_Mythimna separta", "10_Laodelphax striatellua", "17_Erthesina fullo", "14_Colaphellus bowvingi"]   # chỉ dùng để đánh giá cuối


def dhash(im: Image.Image, n: int = 16) -> np.ndarray:          # 256 bit
    a = np.asarray(im.convert("L").resize((n + 1, n), Image.BILINEAR), dtype=np.int16)
    return (a[:, 1:] > a[:, :-1]).flatten()


def dihedral(im: Image.Image):
    out = []
    for k in range(4):
        r = im.rotate(90 * k, expand=True)
        out += [r, ImageOps.mirror(r)]
    return out


def species_name(folder: str) -> str:
    return re.sub(r"^\d+[-_]", "", folder).strip()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", required=True)
    ap.add_argument("--out", default="splits.json")
    ap.add_argument("--max-dist", type=int, default=12, help="khoảng cách Hamming tối đa (trên 256 bit) để coi là cùng một ảnh gốc")
    ap.add_argument("--seed", type=int, default=12)
    a = ap.parse_args()
    rng = random.Random(a.seed)

    folders = sorted(d for d in os.listdir(a.data) if os.path.isdir(os.path.join(a.data, d)))
    stats, split = {}, {"train": [], "val": [], "test": [], "unknown_tune": [], "unknown_test": []}
    known = [f for f in folders if f not in UNKNOWN_TUNE + UNKNOWN_TEST]

    for folder in folders:
        files = sorted(os.path.join(folder, f) for f in os.listdir(os.path.join(a.data, folder)) if f.lower().endswith((".jpg", ".jpeg", ".png")))
        seen, uniq = set(), []
        for f in files:                                               # 1. bỏ trùng y hệt
            h = hashlib.md5(open(os.path.join(a.data, f), "rb").read()).hexdigest()
            if h not in seen: seen.add(h); uniq.append(f)
        H = [np.array([dhash(v) for v in dihedral(Image.open(os.path.join(a.data, f)))]) for f in uniq]
        parent = list(range(len(uniq)))                               # 2. gom bản lật/xoay (union-find)
        def find(x):
            while parent[x] != x: parent[x] = parent[parent[x]]; x = parent[x]
            return x
        base = np.array([h[0] for h in H])
        for i, h in enumerate(H):
            d = (base[None, :, :] != h[:, None, :]).sum(2).min(0)       # khoảng cách nhỏ nhất qua 8 phép biến đổi
            for j in np.where(d <= a.max_dist)[0]:
                if j != i: parent[find(i)] = find(j)
        groups = collections.defaultdict(list)
        for i, f in enumerate(uniq): groups[find(i)].append(f)
        groups = list(groups.values()); rng.shuffle(groups)
        stats[folder] = {"files": len(files), "unique": len(uniq), "groups": len(groups)}

        if folder in UNKNOWN_TUNE: split["unknown_tune"] += [{"path": f, "species": species_name(folder)} for g in groups for f in g]; continue
        if folder in UNKNOWN_TEST: split["unknown_test"] += [{"path": f, "species": species_name(folder)} for g in groups for f in g]; continue
        n = len(groups); nv = max(1, round(n * 0.15)); nt = max(1, round(n * 0.15))   # 3. chia theo NHÓM 70/15/15
        label = known.index(folder)
        for part, gs in (("test", groups[:nt]), ("val", groups[nt:nt + nv]), ("train", groups[nt + nv:])):
            split[part] += [{"path": f, "label": label, "group": f"{folder}#{k}"} for k, g in enumerate(gs) for f in g]

    classes = [{"id": i, "folder": f, "species": species_name(f), "role": "harmful"} for i, f in enumerate(known)]
    json.dump({"data_root": os.path.abspath(a.data), "classes": classes, "split": split, "stats": stats,
               "unknown_tune": UNKNOWN_TUNE, "unknown_test": UNKNOWN_TEST}, open(a.out, "w"), ensure_ascii=False, indent=1)
    tot = {k: sum(s[k] for s in stats.values()) for k in ("files", "unique", "groups")}
    print(f"Tổng: {tot['files']} tệp -> {tot['unique']} ảnh khác nhau -> {tot['groups']} ảnh gốc (nhóm)")
    for k, v in split.items(): print(f"  {k:13s} {len(v):5d} ảnh")


if __name__ == "__main__":
    main()
