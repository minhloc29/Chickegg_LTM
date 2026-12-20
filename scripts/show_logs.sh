#!/bin/bash
# show_logs.sh - xem log của các thiết bị trong config.txt, gộp theo thời gian.
#
#   ./scripts/show_logs.sh              toàn bộ, mới nhất ở cuối
#   ./scripts/show_logs.sh FAN          chỉ một loại (SENSOR EGG FEEDER DRINKER FAN HEATER MIST)
#   ./scripts/show_logs.sh --tail 20    chỉ 20 dòng gần nhất
#   ./scripts/show_logs.sh FAN --tail 5
#
# Kết quả mỗi dòng:  <ngày giờ>  [LOẠI]  app=...  SỰ KIỆN  mã  ý nghĩa | chi tiết
# Chạy từ bất kỳ đâu; đọc config.txt và logs/ ở thư mục gốc repo.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LOGS="$ROOT/logs"

TAIL=100000
FILTER=""
while [ $# -gt 0 ]; do
    case "$1" in
        --tail) TAIL=$2; shift 2 ;;
        *)      FILTER=$(echo "$1" | tr 'a-z' 'A-Z'); shift ;;
    esac
done

# Với mỗi thiết bị trong config.txt: chèn "[LOẠI]" sau cột giờ rồi gộp, sắp theo thời gian.
while read -r id type _rest; do
    [ -z "${id:-}" ] && continue
    case "$id" in \#*) continue ;; esac
    [ -f "$LOGS/$id.log" ] || continue
    if [ -z "$FILTER" ] || [ "$FILTER" = "$type" ]; then
        awk -v L="$type" '{ printf "%s %s  [%-7s]", $1, $2, L; $1 = $2 = ""; print $0 }' "$LOGS/$id.log"
    fi
done < "$ROOT/config.txt" | LC_ALL=C sort | tail -n "$TAIL"
