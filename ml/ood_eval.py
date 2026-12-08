"""So sánh cách nhận biết "côn trùng lạ" trên mô hình đã huấn luyện:
  MSP  = xác suất cao nhất (softmax)            KNN = độ giống (cosine) với ảnh train gần nhất trong không gian đặc trưng
Chạy:  python3 ood_eval.py --out out
"""
import argparse, json, os
import numpy as np, torch, timm, torch.nn.functional as F
from sklearn.metrics import roc_auc_score
from torch.utils.data import DataLoader
from train import Imgs, tf_eval


@torch.no_grad()
def feats(m, root, items):
    Z, P = [], []
    for x, _ in DataLoader(Imgs(root, items, tf_eval()), batch_size=64, num_workers=2):
        f = m.forward_head(m.forward_features(x), pre_logits=True)
        Z.append(F.normalize(f, dim=1)); P.append(F.softmax(m.get_classifier()(f), 1))
    return torch.cat(Z).numpy(), torch.cat(P).numpy()


def main():
    ap = argparse.ArgumentParser(); ap.add_argument("--out", default="out"); ap.add_argument("--splits", default="splits.json"); ap.add_argument("--k", type=int, default=5)
    a = ap.parse_args(); S = json.load(open(a.splits)); sp, root = S["split"], S["data_root"]
    m = timm.create_model("mobilenetv3_large_100", pretrained=False, num_classes=len(S["classes"]))
    m.load_state_dict(torch.load(os.path.join(a.out, "insect_mnv3.pt"), map_location="cpu")); m.eval()
    Z = {k: feats(m, root, sp[k]) for k in ("train", "test", "unknown_tune", "unknown_test")}
    bank = Z["train"][0]
    knn = lambda z: np.sort(z @ bank.T, axis=1)[:, -a.k:].mean(1)
    res = {}
    for name, score in (("MSP", lambda k: Z[k][1].max(1)), ("KNN", lambda k: knn(Z[k][0]))):
        st, su, sx = score("test"), score("unknown_tune"), score("unknown_test")
        thr = np.sort(su)[int(np.ceil(0.95 * len(su))) - 1]          # <= 5% côn trùng lạ (tập chọn ngưỡng) bị bắt
        res[name] = {"auroc_known_vs_unknown": round(float(roc_auc_score(np.r_[np.ones(len(st)), np.zeros(len(sx))], np.r_[st, sx])), 4),
                     "threshold": round(float(thr), 4), "pest_trapped": round(float((st > thr).mean()), 4),
                     "unknown_trapped": round(float((sx > thr).mean()), 4)}
    print(json.dumps(res, indent=1)); json.dump(res, open(os.path.join(a.out, "ood_compare.json"), "w"), indent=1)


if __name__ == "__main__":
    main()
