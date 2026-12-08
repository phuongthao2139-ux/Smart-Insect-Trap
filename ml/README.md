# ml/ - Bộ nhận diện sâu hại trên ẢNH THẬT

Thay bộ phân loại "luật kích thước + màu" trên dữ liệu ảo bằng mạng MobileNetV3-Large huấn luyện trên ảnh côn trùng thật.

| Thư mục | Nội dung |
|---|---|
| `model/` | **Mô hình đang dùng**: IP102, 96 loài sâu hại (backend `/api/classify` đọc thư mục này) |
| `model_xie24/` | Mô hình trước: Xie24, 18 loài (giữ lại để so sánh, đổi sang bằng `$env:MODEL_DIR="..\ml\model_xie24"`) |
| `colab/` | Notebook huấn luyện trên Google Colab (GPU miễn phí) + hướng dẫn từng bước |
| `prepare.py`, `train.py`, ... | Quy trình huấn luyện Xie24 trên CPU (mục "Mô hình Xie24" bên dưới) |

## Mô hình đang dùng: IP102 (huấn luyện trên Google Colab)
- **Dữ liệu:** IP102 (Wu và cộng sự, CVPR 2019), 102 loài sâu hại cây trồng (lúa, ngô, lúa mì, củ cải, cỏ linh lăng, nho, cam quýt, xoài), khoảng 75.000 ảnh chụp ngoài đồng.
  Bản dùng: Kaggle `rtlmhjbn/ip02-dataset`, giữ nguyên chia train/val/test của bộ dữ liệu.
- **Tiền xử lý (tự động trong notebook):** bỏ ảnh hỏng, bỏ ảnh trùng y hệt (MD5), gom ảnh gần trùng/lật/xoay (dHash qua 8 phép biến đổi) thành nhóm và giữ trọn nhóm trong một tập, tối đa 1.500 ảnh mỗi loài, thu nhỏ về cạnh ngắn 256 px.
- **Côn trùng lạ:** 6 loài giữ riêng, không đưa vào học (yellow cutworm, Locustoidea, blister beetle, Apolygus lucorum, Cicadella viridis, Cicadellidae): một nửa để chọn ngưỡng, một nửa để đánh giá.
- **Huấn luyện:** MobileNetV3-Large khởi tạo ImageNet, tinh chỉnh toàn mạng 12 vòng, AdamW + OneCycle, label smoothing 0,1, lấy mẫu cân bằng, tăng cường lật/xoay/cắt/màu/mờ, GPU T4.
- **Ngưỡng BẮT:** 0,835 (chọn tự động sao cho <= 5% côn trùng lạ ở tập chọn ngưỡng bị bắt). Đổi bằng `CLASSIFY_THRESHOLD`.
- **Kết quả trên tập test:** xem `model/metrics.json` (chép từ Google Drive `My Drive/insect_trap/model/metrics.json`).
- **Thử chéo trên ảnh Xie24 (mẫu tiêu bản nền đen, 15 ảnh/loài):** Laodelphax được đoán là "brown plant hopper" (cùng họ rầy), Pieris rapae được đoán là "Pieris canidia" (loài chị em, bắt 9/15); các loài sâu bướm như Chilo suppressalis và Mythimna separata hay bị nhầm thành "flax budworm" và bị thả.
  Mô hình học trên ảnh ngoài đồng nên kém tự tin với ảnh tiêu bản. Muốn nhận được cả hai kiểu ảnh thì huấn luyện kết hợp IP102 + Xie24 (notebook hỗ trợ sẵn).
- **Chạy lại:** mở `colab/HUONG_DAN_TRAIN_COLAB.txt`.

## Mô hình Xie24 (trước đây, trong `model_xie24/`)
### Dữ liệu
- **Xie24** (trong repo `natgeo_insect`, tệp `classification/Xie dataset.zip`): 24 loài sâu hại cây trồng, 6.892 ảnh 227x227.
- **Phát hiện quan trọng:** bộ dữ liệu có rất nhiều ảnh trùng và bản lật/xoay của cùng một ảnh:
  6.892 tệp -> 5.097 ảnh khác nhau -> khoảng 1.400 ảnh gốc. Nếu chia train/test theo từng tệp, bản lật của ảnh test có sẵn trong train,
  nên độ chính xác bị thổi phồng (đây là lý do nhiều bài báo đạt ~99% trên Xie24).
  `prepare.py` bỏ trùng, gom bản lật/xoay thành nhóm và **chia theo nhóm** nên kết quả ở đây phản ánh ảnh thật sự chưa thấy.
- Xie24 **chỉ có sâu hại, không có côn trùng có lợi.** Vì vậy hệ thống dùng nguyên tắc:
  **BẮT khi nhận ra một loài sâu hại đã học với độ tin cậy >= ngưỡng; còn lại THẢ** (khớp `UNCERTAIN_RELEASES` của firmware).
  Để đo khả năng không bắt nhầm côn trùng chưa từng thấy, 6 loài được giữ riêng: 2 loài để chọn ngưỡng, 4 loài chỉ để đánh giá cuối.

### Kết quả (mô hình trong `model_xie24/`, tinh chỉnh toàn bộ mạng, 37 phút trên CPU 2 nhân)
| Chỉ số | Giá trị |
|---|---|
| Dữ liệu train / val / test (ảnh) | 2.743 / 498 / 591 (18 loài, chia theo ảnh gốc) |
| Đúng loài trên ảnh test chưa thấy | 66,7% |
| Ngưỡng BẮT (chọn sao cho <= 5% côn trùng lạ ở tập chọn ngưỡng bị bắt) | 0,89 |
| Sâu hại bị bắt ở ngưỡng mặc định | 24% |
| Côn trùng lạ (4 loài chưa từng thấy, 835 ảnh) bị bắt nhầm | 0,2% |
| AUROC phân biệt sâu đã học / côn trùng lạ | 0,83 |

Ngưỡng mặc định rất thận trọng. Đường đánh đổi đo trên tập test (`docs/figures/fig_ml_tradeoff.png`):
ngưỡng 0,8 bắt khoảng 44% sâu hại và bắt nhầm khoảng 2,4% côn trùng lạ; ngưỡng 0,7 bắt khoảng 57% và bắt nhầm khoảng 9%.
Số liệu ở các ngưỡng khác ngưỡng mặc định được đọc từ chính tập test, nên chỉ dùng để tham khảo khi chọn `CLASSIFY_THRESHOLD`.
Cách thay thế (`ood_eval.py`): đo độ giống với ảnh train gần nhất (KNN) cho 49% sâu hại bị bắt, 3,2% côn trùng lạ bị bắt nhầm với cùng quy tắc chọn ngưỡng.

**Giới hạn:** ảnh Xie24 là mẫu vật đã tách nền đen, ảnh ESP32-CAM ngoài đồng sẽ khác (nền lá, ánh sáng, mờ). Cần chụp thêm ảnh thật từ bẫy để tinh chỉnh trước khi dùng ngoài thực tế. Mỗi loài chỉ có khoảng 40-90 ảnh gốc nên kết quả còn dao động (val 76,5% so với test 66,7%).

### Chạy lại (CPU)
```
pip install torch torchvision timm onnx onnxruntime scikit-learn matplotlib
# trọng số ImageNet: https://github.com/rwightman/pytorch-image-models/releases/download/v0.1-weights/mobilenetv3_large_100_ra-f55367f5.pth
python3 prepare.py --data "<thư mục Xie dataset>" --out splits.json
python3 train.py --splits splits.json --weights mobilenetv3_large_100_ra-f55367f5.pth --out out --ft-all --epochs-head 2 --epochs-ft 14 --lr 6e-4
python3 report_figs.py --out out          # hình cho báo cáo
python3 ood_eval.py --out out             # so sánh cách nhận biết côn trùng lạ
```
CPU 2 nhân: khoảng 30-40 phút. Kết quả nằm trong `out/`; bản dùng cho cloud được chép vào `model_xie24/` (insect_mnv3.onnx + labels.json).

## Thêm côn trùng có lợi (bước tiếp theo nên làm)
1. Thêm thư mục ảnh cho các loài có lợi (ong mật, bọ rùa, chuồn chuồn, bọ cánh lưới, ong ký sinh...), ví dụ từ bộ INSECT204 của cùng nhóm tác giả hoặc tự chụp.
2. Sửa `prepare.py`: đặt `role: "beneficial"` cho các lớp đó (trường `role` trong `classes`).
3. Huấn luyện lại. Backend tự áp dụng: chỉ bắt khi lớp dự đoán là `harmful` và đủ tin cậy.

## Dùng mô hình
- Cloud: `POST /api/classify` (thân yêu cầu là ảnh JPEG; cần JWT hoặc header `X-Device-Key`) -> `{"decision":"trap|release","species","prob","threshold","top":[...]}`. Đổi ngưỡng: biến môi trường `CLASSIFY_THRESHOLD`.
- Dashboard: mục "Thử ảnh côn trùng thật".
- ESP32-CAM thật: chụp JPEG khi có côn trùng vào buồng, POST lên `/api/classify`, làm theo `decision`. Mất mạng thì dùng bộ luật dự phòng trong firmware (luôn THẢ khi không chắc).
