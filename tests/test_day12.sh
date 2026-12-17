#!/bin/bash
SERVER_BIN="./mini_web_server"
CONF_PATH="./conf/server.conf"
ADDR="127.0.0.1:8080"
ACCESS_LOG="./logs/access.log"
SYS_LOG="./logs/system.log"

RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m'
pass() { echo -e "${GREEN}[PASS] $1${NC}"; }
fail() { echo -e "${RED}[FAIL] $1${NC}"; TEST_FAIL_CNT=$((TEST_FAIL_CNT+1)); }
info() { echo -e "${YELLOW}[INFO] $1${NC}"; }
TEST_FAIL_CNT=0

pre_clean() {
    info "=== 前置清理旧日志、进程 ==="
    killall -9 mini_web_server 2>/dev/null || true
    sleep 0.5
    rm -rf logs /tmp/*.tmp /tmp/*.txt
}

start_server() {
    info "=== 启动 Web 服务 ==="
    ${SERVER_BIN} ${CONF_PATH} &
    SERVER_PID=$!
    echo "服务PID: ${SERVER_PID}"
    # 延长等待到30秒，给端口完整初始化时间
    sleep 30
    if ! ps -p ${SERVER_PID} >/dev/null; then
        fail "服务启动失败，端口冲突或程序崩溃"
        exit 2
    fi
    pass "服务正常启动"
}

stop_server() {
    info "=== 关闭服务 ==="
    kill ${SERVER_PID} 2>/dev/null || killall mini_web_server
    wait ${SERVER_PID} 2>/dev/null || true
    pass "服务已停止"
}

test_root_redirect() {
    info "测试1：访问 / 自动加载 blog/index.html"
    curl -s -i --connect-timeout 5 http://${ADDR}/ > /tmp/t1.txt
    if grep -q "text/html" /tmp/t1.txt; then
        pass "测试1 通过，根路径返回HTML"
    else
        fail "测试1 根路径未正常返回HTML"
        echo "调试响应内容："
        cat /tmp/t1.txt
    fi
}

test_mime_all() {
    info "测试2：静态资源MIME校验"
    declare -A res=(
        ["/blog/index.html"]="text/html"
        ["/blog/css/style.css"]="text/css"
        ["/blog/js/main.js"]="application/javascript"
        ["/blog/img/logo.png"]="image/png"
        ["/blog/img/banner.jpg"]="image/jpeg"
        ["/blog/img/avatar.gif"]="image/gif"
        ["/blog/icon/favicon.ico"]="image/x-icon"
    )
    for uri in "${!res[@]}"; do
        expect=${res[$uri]}
        curl -s -i --connect-timeout 5 http://${ADDR}${uri} > /tmp/mime.tmp
        if grep -q "Content-Type: ${expect}" /tmp/mime.tmp; then
            continue
        else
            fail "资源${uri} MIME不匹配，预期${expect}"
        fi
    done
    pass "测试2 MIME遍历校验完成"
}

test_path_safe() {
    info "测试3：路径穿越攻击拦截"
    curl -s -i --connect-timeout 5 --path-as-is http://${ADDR}/blog/../conf/server.conf > /tmp/t3.txt
    if grep -q "403" /tmp/t3.txt; then
        pass "测试3 路径防护通过"
    else
        fail "测试3 未拦截../路径穿越"
    fi
}

test_404() {
    info "测试4：不存在资源返回404"
    curl -s -i --connect-timeout 5 http://${ADDR}/blog/none.html > /tmp/t4.txt
    if grep -q "404" /tmp/t4.txt; then
        pass "测试4 通过"
    else
        fail "测试4 未返回404"
    fi
}

test_keepalive() {
    info "测试5 Keep-Alive 长连接"
    curl -s -i -H "Connection: keep-alive" --connect-timeout 5 http://${ADDR}/blog/index.html > /tmp/ka.txt
    if grep -qi "keep-alive" /tmp/ka.txt; then
        pass "测试5 长连接正常"
    else
        fail "测试5 长连接响应头异常"
    fi
}

main() {
    pre_clean
    start_server

    test_root_redirect
    test_mime_all
    test_path_safe
    test_404
    test_keepalive

    stop_server
    echo -e "\n================ 测试汇总 ================"
    if [ ${TEST_FAIL_CNT} -eq 0 ];then
        echo -e "${GREEN}全部用例执行成功${NC}"
    else
        echo -e "${RED}存在${TEST_FAIL_CNT}项测试失败${NC}"
    fi
}

main
