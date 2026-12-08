"""Vẽ hình cho báo cáo từ kết quả train.py:  python3 report_figs.py --out out
 - fig_ml_confusion.png : ma trận nhầm lẫn trên tập test (loài đã biết, ảnh chưa thấy)
 - fig_ml_threshold.png : phân bố độ tin cậy - sâu hại đã biết vs côn trùng lạ, và ngưỡng bắt
 - fig_ml_samples.png   : ví dụ ảnh thật + quyết định của máy
"""
import argparse, json, os
import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from PIL import Image

plt.rcParams.update({"font.family": "DejaVu Sans", "font.size": 9, "axes.spines.top": False, "axes.spines.right": False})
INK, MUTED, RED, GREEN, BLUE = "#222222", "#777777", "#c0392b", "#1e8449", "#2c6fbb"


def main():
    ap = argparse.ArgumentParser(); ap.add_argument("--out", default="out"); ap.add_argument("--splits", default="splits.json")
    a = ap.parse_args()
    M = json.load(open(os.path.join(a.out, "metrics.json"))); L = json.load(open(os.path.join(a.out, "labels.json")))
    S = json.load(open(a.splits)); cm = np.load(os.path.join(a.out, "confusion.npy")); sc = np.load(os.path.join(a.out, "scores.npz"))
    names = [c["species"] for c in L["classes"]]; thr = M["threshold"]

    # 1. ma trận nhầm lẫn (chuẩn hoá theo hàng)
    cmn = cm / np.maximum(1, cm.sum(1, keepdims=True))
    fig, ax = plt.subplots(figsize=(7.2, 6.2))
    ax.imshow(cmn, cmap="Blues", vmin=0, vmax=1)
    ax.set_xticks(range(len(names))); ax.set_yticks(range(len(names)))
    ax.set_xticklabels(names, rotation=70, ha="right", fontsize=7); ax.set_yticklabels(names, fontsize=7)
    for i in range(len(names)):
        for j in range(len(names)):
            if cm[i, j]: ax.text(j, i, cm[i, j], ha="center", va="center", fontsize=6, color="white" if cmn[i, j] > 0.5 else INK)
    ax.set_xlabel("Máy dự đoán"); ax.set_ylabel("Loài thật")
    ax.set_title(f"Nhận diện {len(names)} loài sâu hại trên ảnh thật chưa thấy: đúng {M['test_top1']*100:.0f}%", loc="left", fontsize=10)
    fig.tight_layout(); fig.savefig(os.path.join(a.out, "fig_ml_confusion.png"), dpi=170); plt.close(fig)

    # 2. phân bố độ tin cậy và ngưỡng
    fig, ax = plt.subplots(figsize=(7.2, 3.4)); bins = np.linspace(0, 1, 26)
    ax.hist(sc["test_conf"], bins=bins, color=RED, alpha=0.75, label=f"Sâu hại đã học (test, n={len(sc['test_conf'])})", density=True)
    ax.hist(sc["unk_conf"], bins=bins, color=GREEN, alpha=0.6, label=f"Côn trùng lạ chưa từng học (n={len(sc['unk_conf'])})", density=True)
    ax.axvline(thr, color=INK, lw=1.2, ls="--"); ax.text(thr - 0.01, ax.get_ylim()[1] * 0.97, f"ngưỡng {thr:.2f}", color=INK, ha="right", va="top")
    ax.set_xlabel("Độ tin cậy cao nhất của mô hình"); ax.set_yticks([]); ax.legend(frameon=False, loc="upper left")
    ax.set_title(f"Trên ngưỡng mới BẮT: bắt {(M['test_trapped_correct']+M['test_trapped_wrong_species'])*100:.0f}% sâu hại, bắt nhầm {M['unknown_test_false_trap']*100:.1f}% côn trùng lạ",
                 loc="left", fontsize=10)
    fig.tight_layout(); fig.savefig(os.path.join(a.out, "fig_ml_threshold.png"), dpi=170); plt.close(fig)

    # 3. đánh đổi theo ngưỡng
    ts = np.linspace(0.3, 0.98, 69)
    fig, ax = plt.subplots(figsize=(7.2, 3.6))
    ax.plot(ts, [(sc["test_conf"] >= t).mean() * 100 for t in ts], color=RED, lw=2, label="Sâu hại bị bắt (%)")
    ax.plot(ts, [(sc["unk_conf"] >= t).mean() * 100 for t in ts], color=GREEN, lw=2, label="Côn trùng lạ bị bắt nhầm (%)")
    ax.axvline(thr, color=INK, lw=1, ls="--"); ax.text(thr - 0.01, 97, f"mặc định {thr:.2f}", ha="right", va="top", color=INK)
    ax.set_xlabel("Ngưỡng độ tin cậy để BẮT"); ax.set_ylabel("%"); ax.set_ylim(0, 100); ax.legend(frameon=False, loc="upper center", bbox_to_anchor=(0.5, -0.22), ncol=2)
    ax.set_title("Hạ ngưỡng: bắt nhiều sâu hơn nhưng bắt nhầm nhiều côn trùng lạ hơn", loc="left", fontsize=10)
    fig.tight_layout(); fig.savefig(os.path.join(a.out, "fig_ml_tradeoff.png"), dpi=170); plt.close(fig)

    # 4. ảnh mẫu
    import torch, timm
    from train import tf_eval
    m = timm.create_model("mobilenetv3_large_100", pretrained=False, num_classes=len(names))
    m.load_state_dict(torch.load(os.path.join(a.out, "insect_mnv3.pt"), map_location="cpu")); m.eval()
    rng = np.random.default_rng(3); root = S["data_root"]
    picks = [("test", it) for it in rng.choice(S["split"]["test"], 8, replace=False)] + \
            [("unk", it) for it in rng.choice(S["split"]["unknown_test"], 4, replace=False)]
    fig, axs = plt.subplots(2, 6, figsize=(10, 4.2))
    for ax, (kind, it) in zip(axs.flat, picks):
        im = Image.open(os.path.join(root, it["path"])).convert("RGB")
        with torch.no_grad(): p = torch.softmax(m(tf_eval()(im)[None]), 1)[0].numpy()
        k = int(p.argmax()); trap = p[k] >= thr
        truth = names[it["label"]] if kind == "test" else it["species"] + " (lạ)"
        ax.imshow(im); ax.set_xticks([]); ax.set_yticks([])
        for s in ax.spines.values(): s.set_visible(False)
        ax.set_title(f"Thật: {truth}\n{'BẮT' if trap else 'THẢ'} - {names[k] if trap else 'không rõ'} {p[k]*100:.0f}%",
                     fontsize=6.5, color=RED if trap else GREEN)
    fig.tight_layout(); fig.savefig(os.path.join(a.out, "fig_ml_samples.png"), dpi=170); plt.close(fig)
    print("đã vẽ 4 hình trong", a.out)


if __name__ == "__main__":
    main()
