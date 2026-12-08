"""Huấn luyện bộ nhận diện sâu hại trên ảnh thật (Xie24) - MobileNetV3-Large, chạy được trên CPU.

Nguyên tắc quyết định (khớp UNCERTAIN_RELEASES của firmware):
  BẮT  chỉ khi mô hình nhận ra một loài sâu hại ĐÃ BIẾT với độ tin cậy >= ngưỡng
  THẢ  mọi trường hợp còn lại (côn trùng lạ, côn trùng có lợi, ảnh mờ...)
Ngưỡng được chọn trên các loài "lạ" dành riêng (unknown_tune) sao cho tỉ lệ bắt nhầm côn trùng lạ <= --max-false-trap.
Đánh giá cuối trên các loài lạ KHÁC (unknown_test) mà cả lúc huấn luyện lẫn lúc chọn ngưỡng đều không thấy.

Chạy:  python3 train.py --splits splits.json --weights mobilenetv3_large_100_ra-f55367f5.pth --out out/
"""
import argparse, json, os, time
import numpy as np
import torch, torch.nn as nn, torch.nn.functional as F
import timm
from PIL import Image
from torch.utils.data import DataLoader, Dataset
from torchvision import transforms as T

MEAN, STD, SIZE = (0.485, 0.456, 0.406), (0.229, 0.224, 0.225), 224


class Imgs(Dataset):
    def __init__(self, root, items, tf): self.root, self.items, self.tf = root, items, tf
    def __len__(self): return len(self.items)
    def __getitem__(self, i):
        it = self.items[i]
        return self.tf(Image.open(os.path.join(self.root, it["path"])).convert("RGB")), it.get("label", -1)


class RandDihedral:                       # ảnh chụp từ trên xuống: côn trùng có thể nằm theo mọi hướng
    def __call__(self, im):
        im = im.rotate(90 * np.random.randint(4))
        return im.transpose(Image.FLIP_LEFT_RIGHT) if np.random.rand() < 0.5 else im


def tf_train():
    return T.Compose([RandDihedral(), T.RandomResizedCrop(SIZE, scale=(0.6, 1.0), ratio=(0.85, 1.18)),
                      T.ColorJitter(0.35, 0.35, 0.3, 0.04),                 # mô phỏng ánh sáng ngoài trời / đèn UV ám màu
                      T.RandomApply([T.GaussianBlur(5, (0.1, 1.6))], p=0.25),   # ảnh hơi mờ, rung
                      T.ToTensor(), T.Normalize(MEAN, STD)])


def tf_eval(): return T.Compose([T.Resize(SIZE), T.CenterCrop(SIZE), T.ToTensor(), T.Normalize(MEAN, STD)])


@torch.no_grad()
def predict(model, loader):
    model.eval(); P, Y = [], []
    for x, y in loader: P.append(F.softmax(model(x), 1)); Y.append(y)
    return torch.cat(P).numpy(), torch.cat(Y).numpy()


def run_epoch(model, loader, opt, sched=None):
    model.train(); tot, n = 0.0, 0
    for x, y in loader:
        loss = F.cross_entropy(model(x), y, label_smoothing=0.1)
        opt.zero_grad(); loss.backward(); opt.step()
        if sched: sched.step()
        tot += loss.item() * len(y); n += len(y)
    return tot / n


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--splits", default="splits.json"); ap.add_argument("--weights", required=True); ap.add_argument("--out", default="out")
    ap.add_argument("--epochs-head", type=int, default=3); ap.add_argument("--epochs-ft", type=int, default=6)
    ap.add_argument("--bs", type=int, default=32); ap.add_argument("--workers", type=int, default=2)
    ap.add_argument("--max-false-trap", type=float, default=0.05)
    ap.add_argument("--ft-all", action="store_true", help="tinh chỉnh toàn bộ mạng (chậm hơn, thường chính xác hơn)")
    ap.add_argument("--lr", type=float, default=1e-3)
    a = ap.parse_args(); os.makedirs(a.out, exist_ok=True)
    torch.manual_seed(0); np.random.seed(0); torch.set_num_threads(os.cpu_count() or 2)

    S = json.load(open(a.splits)); root, classes, sp = S["data_root"], S["classes"], S["split"]
    nc = len(classes)
    model = timm.create_model("mobilenetv3_large_100", pretrained=False)
    sd = torch.load(a.weights, map_location="cpu"); missing = model.load_state_dict(sd, strict=False)
    assert not missing.missing_keys, missing.missing_keys                   # trọng số ImageNet nạp đủ
    model.reset_classifier(nc)

    dl = lambda items, tf, sh: DataLoader(Imgs(root, items, tf), batch_size=a.bs, shuffle=sh, num_workers=a.workers)
    train_dl = dl(sp["train"], tf_train(), True)
    ev = {k: dl(sp[k], tf_eval(), False) for k in ("val", "test", "unknown_tune", "unknown_test")}
    log, best, t0 = [], (-1, None), time.time()

    def evaluate(tag):
        nonlocal best
        P, Y = predict(model, ev["val"]); acc = float((P.argmax(1) == Y).mean())
        log.append({"stage": tag, "val_acc": acc, "t_min": round((time.time() - t0) / 60, 1)}); print(log[-1], flush=True)
        if acc > best[0]: best = (acc, {k: v.clone() for k, v in model.state_dict().items()})

    # Giai đoạn 1: chỉ học lớp phân loại (thân mạng đóng băng)
    for p in model.parameters(): p.requires_grad = False
    for p in model.get_classifier().parameters(): p.requires_grad = True
    opt = torch.optim.AdamW(model.get_classifier().parameters(), lr=3e-3, weight_decay=1e-4)
    for e in range(a.epochs_head): print("head loss", round(run_epoch(model, train_dl, opt), 4)); evaluate(f"head{e+1}")

    # Giai đoạn 2: tinh chỉnh 3 khối cuối + đầu ra (hoặc toàn bộ mạng với --ft-all)
    trainable = [model] if a.ft_all else [model.blocks[-3:], model.conv_head, model.get_classifier()]
    for m in trainable:
        for p in m.parameters(): p.requires_grad = True
    params = [p for p in model.parameters() if p.requires_grad]
    opt = torch.optim.AdamW(params, lr=a.lr, weight_decay=5e-4 if a.ft_all else 1e-4)
    sched = torch.optim.lr_scheduler.OneCycleLR(opt, max_lr=a.lr, total_steps=a.epochs_ft * len(train_dl), pct_start=0.2)
    for e in range(a.epochs_ft): print("ft loss", round(run_epoch(model, train_dl, opt, sched), 4)); evaluate(f"ft{e+1}")

    model.load_state_dict(best[1]); model.eval()
    torch.save(model.state_dict(), os.path.join(a.out, "insect_mnv3.pt"))

    # ----- Chọn ngưỡng từ chối trên loài lạ dành riêng (unknown_tune)
    Pv, Yv = predict(model, ev["val"]); Pu, _ = predict(model, ev["unknown_tune"])
    cand = np.unique(np.concatenate([Pu.max(1), [0.0, 1.0]]))
    thr = next(t for t in cand if (Pu.max(1) >= t).mean() <= a.max_false_trap)

    # ----- Đánh giá cuối (test: loài đã biết, ảnh chưa thấy; unknown_test: loài chưa từng thấy)
    Pt, Yt = predict(model, ev["test"]); Px, _ = predict(model, ev["unknown_test"])
    conf_t, pred_t = Pt.max(1), Pt.argmax(1)
    cm = np.zeros((nc, nc), int)
    for y, p in zip(Yt, pred_t): cm[y, p] += 1
    per_unknown = {}
    for it, c in zip(sp["unknown_test"], Px.max(1)):
        d = per_unknown.setdefault(it["species"], [0, 0]); d[0] += 1; d[1] += int(c >= thr)
    M = {
        "dataset": "Xie24 (ảnh thật), đã bỏ trùng và chia theo nhóm ảnh gốc",
        "n_train": len(sp["train"]), "n_val": len(sp["val"]), "n_test": len(sp["test"]),
        "n_unknown_tune": len(sp["unknown_tune"]), "n_unknown_test": len(sp["unknown_test"]),
        "known_classes": nc, "threshold": round(float(thr), 4),
        "test_top1": round(float((pred_t == Yt).mean()), 4),
        "test_trapped_correct": round(float(((conf_t >= thr) & (pred_t == Yt)).mean()), 4),
        "test_trapped_wrong_species": round(float(((conf_t >= thr) & (pred_t != Yt)).mean()), 4),
        "test_released": round(float((conf_t < thr).mean()), 4),
        "unknown_test_false_trap": round(float((Px.max(1) >= thr).mean()), 4),
        "unknown_test_by_species": {k: {"n": v[0], "trapped": v[1], "rate": round(v[1] / v[0], 4)} for k, v in per_unknown.items()},
        "per_class_recall": {classes[i]["species"]: round(float(cm[i, i] / max(1, cm[i].sum())), 4) for i in range(nc)},
        "train_log": log,
    }
    json.dump(M, open(os.path.join(a.out, "metrics.json"), "w"), ensure_ascii=False, indent=1)
    np.save(os.path.join(a.out, "confusion.npy"), cm)
    np.savez(os.path.join(a.out, "scores.npz"), test_conf=conf_t, test_ok=(pred_t == Yt), unk_conf=Px.max(1), tune_conf=Pu.max(1))

    # ----- Xuất ONNX (cho backend cloud / máy biên) + nhãn
    class WithSoftmax(nn.Module):
        def __init__(self, m): super().__init__(); self.m = m
        def forward(self, x): return F.softmax(self.m(x), 1)
    torch.onnx.export(WithSoftmax(model), torch.zeros(1, 3, SIZE, SIZE), os.path.join(a.out, "insect_mnv3.onnx"),
                      input_names=["image"], output_names=["prob"], dynamic_axes={"image": {0: "n"}, "prob": {0: "n"}}, opset_version=17)
    json.dump({"input_size": SIZE, "mean": MEAN, "std": STD, "threshold": M["threshold"], "classes": classes,
               "rule": "trap neu role==harmful va prob>=threshold, nguoc lai tha"},
              open(os.path.join(a.out, "labels.json"), "w"), ensure_ascii=False, indent=1)
    print(json.dumps({k: v for k, v in M.items() if k not in ("train_log", "per_class_recall")}, ensure_ascii=False, indent=1))


if __name__ == "__main__":
    main()
