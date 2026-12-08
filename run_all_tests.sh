#!/usr/bin/env bash
set -e
cd "$(dirname "$0")"
echo "== Firmware: kiểm thử lõi ==";  (cd firmware && make test | tail -3)
echo "== Firmware: cú pháp main.cpp =="; (cd firmware && make syntax)
echo "== Firmware: mô phỏng tích hợp (tóm tắt) =="; (cd firmware && make sim | tail -2)
echo "== Firmware: ack tu cloud =="; (cd firmware && make simack | grep -E "ACK ")
echo "== Firmware: thoi tiet (ngay/dem/mua/nang/nong/lanh, khoang chua) =="; (cd firmware && make simweather | grep -E "OK|FAIL|THOI TIET")
echo "== Firmware: say diet theo me =="; (cd firmware && make simheat | grep -E "OK|FAIL|SAY ")
echo "== Cloud: pytest =="; (cd cloud && python3 -m pytest -q test_app.py 2>&1 | tail -2)
echo "== Tính nguồn =="; python3 tools/power_budget.py | sed -n '/ĐỀ XUẤT/,/KHÔNG khả thi/p'
