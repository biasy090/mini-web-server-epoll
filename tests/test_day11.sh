#!/bin/bash
# Day11 HTTP Keep-Alive 长短连接性能对比自动化测试脚本

# ========== 测试配置 ==========
TEST_URL="http://127.0.0.1:8080/"
TOTAL_REQUESTS=10000
CONCURRENCY=20
OUTPUT_LOG="doc/keep_alive_test.log"

mkdir -p doc
> "$OUTPUT_LOG"

# ========== 工具函数（修复数值提取） ==========
get_ab_value() {
    local key="$1"
    local file="$2"
    # 匹配包含关键字的行，提取冒号后的第一个数字字段
    grep "$key" "$file" | head -1 | awk -F'[: ]+' '{print $4}'
}

# ========== 前置检查 ==========
echo "========================================"
echo " Day11 Keep-Alive 性能对比测试"
echo " 目标地址: $TEST_URL"
echo " 总请求数: $TOTAL_REQUESTS"
echo " 并发数: $CONCURRENCY"
echo "========================================"
echo ""

if ! command -v ab &> /dev/null; then
    echo "❌ 未检测到压测工具 ab"
    echo "请先执行: sudo apt install apache2-utils"
    exit 1
fi

echo "⏳ 等待服务数据加载完成..."
for i in $(seq 1 30); do
    if curl -s -o /dev/null --connect-timeout 1 "$TEST_URL"; then
        echo "✅ 服务就绪，开始压测"
        break
    fi
    sleep 1
    if [ "$i" -eq 30 ]; then
        echo "❌ 等待30秒服务仍未就绪，请检查启动日志"
        exit 1
    fi
done
echo ""

# ========== 对照组A：短连接 ==========
echo "----------------------------------------"
echo "📌 对照组A：短连接 Connection: close"
echo "----------------------------------------"
echo "=============== 短连接测试 ===============" >> "$OUTPUT_LOG"

close_tmp=$(mktemp)
ab -n "$TOTAL_REQUESTS" \
   -c "$CONCURRENCY" \
   -H "Connection: close" \
   "$TEST_URL" > "$close_tmp" 2>&1

if [ $? -ne 0 ]; then
    echo "❌ 短连接压测失败"
    cat "$close_tmp"
    rm -f "$close_tmp"
    exit 1
fi

cat "$close_tmp" | tee -a "$OUTPUT_LOG"
echo "" >> "$OUTPUT_LOG"

close_qps=$(get_ab_value "Requests per second:" "$close_tmp")
close_time=$(get_ab_value "Time per request:" "$close_tmp")
non2xx_close=$(get_ab_value "Non-2xx responses:" "$close_tmp")
rm -f "$close_tmp"

if [ "$non2xx_close" -ne 0 ]; then
    echo "⚠️  警告：短连接组存在 $non2xx_close 个非200响应"
fi
echo ""

# ========== 对照组B：长连接 ==========
echo "----------------------------------------"
echo "📌 对照组B：长连接 Connection: keep-alive"
echo "----------------------------------------"
echo "=============== 长连接测试 ===============" >> "$OUTPUT_LOG"

alive_tmp=$(mktemp)
ab -n "$TOTAL_REQUESTS" \
   -c "$CONCURRENCY" \
   -k \
   -H "Connection: keep-alive" \
   "$TEST_URL" > "$alive_tmp" 2>&1

if [ $? -ne 0 ]; then
    echo "❌ 长连接压测失败"
    cat "$alive_tmp"
    rm -f "$alive_tmp"
    exit 1
fi

cat "$alive_tmp" | tee -a "$OUTPUT_LOG"
echo "" >> "$OUTPUT_LOG"

alive_qps=$(get_ab_value "Requests per second:" "$alive_tmp")
alive_time=$(get_ab_value "Time per request:" "$alive_tmp")
non2xx_alive=$(get_ab_value "Non-2xx responses:" "$alive_tmp")
rm -f "$alive_tmp"

if [ "$non2xx_alive" -ne 0 ]; then
    echo "⚠️  警告：长连接组存在 $non2xx_alive 个非200响应"
fi
echo ""

# ========== 最终对比汇总 ==========
echo "========================================"
echo "📊 性能对比汇总"
echo "========================================"
printf "%-15s %-18s %-18s\n" "模式" "QPS (请求/秒)" "平均耗时 (ms)"
printf "%-15s %-18s %-18s\n" "短连接" "$close_qps" "$close_time"
printf "%-15s %-18s %-18s\n" "长连接" "$alive_qps" "$alive_time"
echo ""

qps_improve=$(awk "BEGIN {printf \"%.2f\", ($alive_qps - $close_qps) / $close_qps * 100}")
echo "📈 长连接相比短连接 QPS 提升：${qps_improve}%"
echo ""
echo "📄 完整测试报告已保存至: $OUTPUT_LOG"
echo "========================================"
