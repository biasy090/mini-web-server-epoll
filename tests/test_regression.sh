#!/bin/bash
# 真实断言的回归测试：起一个测试实例（独立端口/日志），逐条验证缺陷修复点。
# 用法：make test-regression   或   bash tests/test_regression.sh
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT" || exit 1

PORT="${PORT:-18080}"
BASE="http://127.0.0.1:${PORT}"
BIN=./mini_web_server
TMPD="$(mktemp -d)"
SERVER_PID=""
PASS=0
FAIL=0
FAILED_CASES=""

say_pass() { PASS=$((PASS + 1)); printf '\033[0;32mPASS\033[0m  %s\n' "$1"; }
say_fail() { FAIL=$((FAIL + 1)); FAILED_CASES="$FAILED_CASES $1"; printf '\033[0;31mFAIL\033[0m  %s\n' "$1"; }

cleanup() {
  if [ -n "$SERVER_PID" ]; then
    kill -TERM -- "-$SERVER_PID" 2>/dev/null || kill -TERM "$SERVER_PID" 2>/dev/null
    for _ in $(seq 1 30); do kill -0 "$SERVER_PID" 2>/dev/null || break; sleep 0.1; done
    kill -KILL -- "-$SERVER_PID" 2>/dev/null || kill -KILL "$SERVER_PID" 2>/dev/null
  fi
  rm -rf "$TMPD"
}
trap cleanup EXIT

if [ ! -x "$BIN" ]; then
  echo "未找到 $BIN，请先 make"
  exit 1
fi
if ! command -v curl >/dev/null 2>&1; then
  echo "需要 curl"
  exit 1
fi

# 独立配置：换端口、日志写进临时目录，避免污染项目 logs/
# 端口默认 18080，若已被占用则自动向后找一个空闲端口（PORT 环境变量可强制指定）
pick_port() {
  local p="${PORT:-18080}"
  for _ in $(seq 1 40); do
    if ! (exec 3<>"/dev/tcp/127.0.0.1/$p") 2>/dev/null; then
      echo "$p"; return
    fi
    p=$((p + 1))
  done
  echo "$p"
}
PORT="$(pick_port)"
BASE="http://127.0.0.1:${PORT}"

CONF="$TMPD/test.conf"
sed -e "s#^port=.*#port=${PORT}#" \
    -e "s#^access_log_path=.*#access_log_path=${TMPD}/access.log#" \
    -e "s#^system_log_path=.*#system_log_path=${TMPD}/system.log#" \
    -e "s#^log=.*#log=${TMPD}/server.log#" \
    conf/server.conf > "$CONF"

# setsid 让服务独立成组：既不继承本脚本的 stdout（否则后台进程会吊住管道），
# 也便于结束时整组回收
setsid "$BIN" "$CONF" >"$TMPD/server.out" 2>&1 </dev/null &
SERVER_PID=$!

ready=0
died=0
for _ in $(seq 1 150); do
  if ! kill -0 "$SERVER_PID" 2>/dev/null; then died=1; break; fi
  code=$(curl -s -o /dev/null -w '%{http_code}' --max-time 1 "$BASE/hello" || true)
  if [ "$code" = "200" ]; then ready=1; break; fi
  sleep 0.2
done
if [ "$ready" != "1" ]; then
  echo "服务未就绪（port=${PORT}${died:+，master 进程已退出}），诊断信息如下："
  echo "---- server.out ----"; cat "$TMPD/server.out" 2>/dev/null
  echo "---- 进程 ----"; ps -o pid,ppid,stat,cmd -p "$SERVER_PID" 2>/dev/null || echo "(master 已退出)"
  echo "---- 子进程 ----"; pgrep -a -P "$SERVER_PID" 2>/dev/null || echo "(无子进程)"
  echo "---- system.log ----"; tail -n 40 "$TMPD/system.log" 2>/dev/null || echo "(无 system.log)"
  echo "---- server.log ----"; tail -n 40 "$TMPD/server.log" 2>/dev/null || echo "(无 server.log)"
  echo "---- 端口 ${PORT} ----"; (ss -lntp 2>/dev/null || netstat -lntp 2>/dev/null) | grep ":${PORT} " || echo "(端口无人监听)"
  exit 1
fi

# ---- 断言工具 -------------------------------------------------------------
# assert_code <说明> <期望码> <curl 参数...>
assert_code() {
  local desc="$1" expect="$2"; shift 2
  local code
  code=$(curl -s -o "$TMPD/body" -w '%{http_code}' --max-time 5 "$@" 2>/dev/null)
  if [ "$code" = "$expect" ]; then say_pass "$desc (${code})"; else
    say_fail "$desc (got ${code:-none} expect ${expect})"
  fi
}

# assert_body <说明> <期望包含> [不应包含] <curl 参数...>
# 用 grep -F 做字面匹配：脱敏串里的 * 在 BRE 里是重复元字符，
# 用普通 grep 会把 "139****2222" 当成 "139***2222" 之类的模式，导致误判 FAIL
assert_body() {
  local desc="$1" needle="$2" needle2="$3"; shift 3
  local code
  code=$(curl -s -o "$TMPD/body" -w '%{http_code}' --max-time 5 "$@" 2>/dev/null)
  if [ "$code" != "200" ]; then
    say_fail "$desc (status ${code:-none})"; return
  fi
  if ! grep -qF -- "$needle" "$TMPD/body"; then
    say_fail "$desc (body 缺少 [$needle]) 实际: $(head -c 200 "$TMPD/body" 2>/dev/null)"; return
  fi
  if [ -n "$needle2" ] && grep -qF -- "$needle2" "$TMPD/body"; then
    say_fail "$desc (body 不应包含 [$needle2])"; return
  fi
  say_pass "$desc"
}

echo "===== 基础功能 ====="
assert_body "GET /hello 200 且内容正确" "Hello, Web!" "" "$BASE/hello"
assert_body "GET / 返回首页" "<html" "" "$BASE/"
assert_body "GET /hello?x=1 剥离 query 后仍 200" "Hello, Web!" "" "$BASE/hello?x=1"
assert_code "GET /nope 返回 404" 404 "$BASE/nope"

echo
echo "===== 鉴权与凭据（D04） ====="
assert_code "GET /users/wangwu 无凭证 401" 401 "$BASE/users/wangwu"
assert_body "GET /users/wangwu 带 Basic 凭证 200 且不泄露密码" "User:wangwu" "abc666" \
  -u wangwu:abc666 "$BASE/users/wangwu"
assert_code "GET /users/nosuchuser 404" 404 -u wangwu:abc666 "$BASE/users/nosuchuser"
assert_body "GET /users/wangwu 手机号已脱敏" "139****2222" "" -u wangwu:abc666 "$BASE/users/wangwu"

echo
echo "===== 中文用户搜索（D01/D03） ====="
assert_body "POST /api/chinese_user/search 模糊查询 200" "用户名:" "密码" \
  -H 'Content-Type: application/x-www-form-urlencoded' --data-urlencode 'username=赵' --data-urlencode 'phone=' \
  "$BASE/api/chinese_user/search"
assert_body "POST 模糊查询结果含分页提示" "共" "" \
  -H 'Content-Type: application/x-www-form-urlencoded' --data-urlencode 'username=赵' --data-urlencode 'phone=' \
  "$BASE/api/chinese_user/search"
assert_body "POST 手机号精确查询 200" "138****0000" "密码" \
  -H 'Content-Type: application/x-www-form-urlencoded' --data 'username=&phone=13800000000' \
  "$BASE/api/chinese_user/search"
assert_body "POST 无匹配仍 200 且有提示" "未查询到匹配用户" "" \
  -H 'Content-Type: application/x-www-form-urlencoded' --data 'username=&phone=00000000000' \
  "$BASE/api/chinese_user/search"
assert_code "POST 参数全空 400" 400 \
  -H 'Content-Type: application/x-www-form-urlencoded' --data 'username=&phone=' \
  "$BASE/api/chinese_user/search"
assert_code "POST Content-Type 非表单 415" 415 \
  -H 'Content-Type: application/json' --data '{"username":"x"}' \
  "$BASE/api/chinese_user/search"
assert_code "POST 非法 %xx 400" 400 \
  -H 'Content-Type: application/x-www-form-urlencoded' --data 'username=%xx&phone=' \
  "$BASE/api/chinese_user/search"

echo
echo "===== 静态文件与路径安全（D02/D06） ====="
assert_code "GET /blog/img/logo.png 200" 200 "$BASE/blog/img/logo.png"
if curl -s --max-time 5 -o "$TMPD/logo.png" "$BASE/blog/img/logo.png" && cmp -s "$TMPD/logo.png" blog/img/logo.png; then
  say_pass "大文件逐字节一致（sendfile 无截断/越界）"
else
  say_fail "大文件内容与源文件不一致"
fi
assert_code "GET /blog/avatar.gif 200" 200 "$BASE/blog/img/avatar.gif"
assert_code "GET /blog/不存在 404" 404 "$BASE/blog/no_such_file.txt"
assert_code "GET /blog/../conf/server.conf 403" 403 --path-as-is "$BASE/blog/../conf/server.conf"
assert_code "GET /blog/%2e%2e/conf/server.conf 403" 403 --path-as-is "$BASE/blog/%2e%2e/conf/server.conf"
assert_code "GET /blog/ 目录 403" 403 "$BASE/blog/"

echo
echo "===== 方法与状态码 ====="
assert_code "POST /hello 405" 405 -X POST "$BASE/hello"
curl -s -o /dev/null -D "$TMPD/headers" -X POST "$BASE/hello" >/dev/null 2>&1
if grep -qi 'Allow:.*GET' "$TMPD/headers"; then say_pass "405 带 Allow 头"; else say_fail "405 缺少 Allow 头"; fi
assert_code "OPTIONS /hello 200" 200 -X OPTIONS "$BASE/hello"

echo
echo "===== 协议层（半包/粘包/默认长连接/HEAD/413/414/chunked） ====="
python3 - "$PORT" <<'PY'
import socket, sys, time

PORT = int(sys.argv[1])
fails = []
_BUFS = {}

def conn():
    s = socket.create_connection(("127.0.0.1", PORT), timeout=3)
    _BUFS.pop(s.fileno(), None)   # fd 可能被复用，先清掉残留缓冲
    return s

def read_response(s):
    # 关键：一次 recv 可能带回多个响应（pipeline/粘包），
    # 多出来的字节必须缓存到下一次调用，否则第二条响应会被丢弃、测试假超时
    key = s.fileno()
    data = _BUFS.pop(key, b"")
    while b"\r\n\r\n" not in data:
        chunk = s.recv(65536)
        if not chunk:
            return data, b""
        data += chunk
        if len(data) > 1 << 20:
            break
    if b"\r\n\r\n" not in data:
        return data, b""
    head, body = data.split(b"\r\n\r\n", 1)
    cl = 0
    for line in head.split(b"\r\n")[1:]:
        if line.lower().startswith(b"content-length:"):
            try:
                cl = int(line.split(b":", 1)[1].strip())
            except ValueError:
                cl = 0
    while len(body) < cl:
        chunk = s.recv(65536)
        if not chunk:
            break
        body += chunk
    if len(body) > cl:
        _BUFS[key] = body[cl:]
        body = body[:cl]
    return head + b"\r\n\r\n", body

def case(name, fn):
    try:
        fn()
        print("PASS  " + name)
    except Exception as e:
        fails.append(name)
        print("FAIL  %s  (%r)" % (name, e))

def split_header():
    s = conn()
    s.sendall(b"GET /hel")
    time.sleep(0.2)
    s.sendall(b"lo HTTP/1.1\r\nHost: x\r\n\r\n")
    head, body = read_response(s)
    assert head.startswith(b"HTTP/1.1 200"), head[:80]
    assert b"Hello, Web!" in body, body[:80]
    s.close()

def pipeline():
    s = conn()
    s.sendall(b"GET /hello HTTP/1.1\r\nHost: x\r\n\r\nGET /hello HTTP/1.1\r\nHost: x\r\n\r\n")
    h1, b1 = read_response(s)
    h2, b2 = read_response(s)
    assert h1.startswith(b"HTTP/1.1 200"), h1[:80]
    assert h2.startswith(b"HTTP/1.1 200"), h2[:80]
    s.close()

def keepalive_default():
    s = conn()
    s.sendall(b"GET /hello HTTP/1.1\r\nHost: x\r\n\r\n")
    h1, b1 = read_response(s)
    assert h1.startswith(b"HTTP/1.1 200"), h1[:80]
    s.sendall(b"GET /hello HTTP/1.1\r\nHost: x\r\n\r\n")
    h2, b2 = read_response(s)
    assert h2.startswith(b"HTTP/1.1 200"), (h2[:80], b2[:80])
    s.close()

def head_no_body():
    s = conn()
    s.sendall(b"HEAD / HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    head, body = read_response(s)
    assert head.startswith(b"HTTP/1.1 200"), head[:80]
    assert body == b"", "HEAD 不应有响应体: %r" % body[:40]
    s.close()

def bad_method():
    s = conn()
    s.sendall(b"GOT /hello HTTP/1.1\r\nHost: x\r\n\r\n")
    head, _ = read_response(s)
    assert b"400" in head.split(b"\r\n")[0], head[:80]
    s.close()

def chunked_rejected():
    s = conn()
    s.sendall(b"POST /api/chinese_user/search HTTP/1.1\r\nHost: x\r\n"
              b"Content-Type: application/x-www-form-urlencoded\r\n"
              b"Transfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n0\r\n\r\n")
    head, _ = read_response(s)
    assert b"400" in head.split(b"\r\n")[0], head[:80]
    s.close()

def too_large():
    s = conn()
    body = b"A" * 5000
    s.sendall(b"POST /api/chinese_user/search HTTP/1.1\r\nHost: x\r\n"
              b"Content-Type: application/x-www-form-urlencoded\r\n"
              b"Content-Length: 5000\r\n\r\n" + body)
    head, _ = read_response(s)
    assert b"413" in head.split(b"\r\n")[0], head[:80]
    s.close()

def uri_long():
    s = conn()
    s.sendall(b"GET /" + b"a" * 300 + b" HTTP/1.1\r\nHost: x\r\n\r\n")
    head, _ = read_response(s)
    assert b"414" in head.split(b"\r\n")[0], head[:80]
    s.close()

def short_body_close():
    # 声明 CL=10 只发 3 字节就关闭：服务端应回 400（而不是静默挂起）
    s = conn()
    s.sendall(b"POST /api/chinese_user/search HTTP/1.1\r\nHost: x\r\n"
              b"Content-Type: application/x-www-form-urlencoded\r\n"
              b"Content-Length: 10\r\n\r\nabc")
    s.shutdown(socket.SHUT_WR)
    head, _ = read_response(s)
    assert b"400" in head.split(b"\r\n")[0], head[:80]
    s.close()

case("半包（请求头分两次到达）仍 200", split_header)
case("粘包（pipeline 两个请求）都返回 200", pipeline)
case("HTTP/1.1 默认 keep-alive 可复用连接", keepalive_default)
case("HEAD 只返回头部无消息体", head_no_body)
case("非法方法 GOT 返回 400", bad_method)
case("Transfer-Encoding: chunked 返回 400", chunked_rejected)
case("请求超过 max_request_bytes 返回 413", too_large)
case("超长 URI 返回 414", uri_long)
case("body 短于 Content-Length 且连接关闭返回 400", short_body_close)

if fails:
    sys.exit(2)
PY
PY_RC=$?
if [ "$PY_RC" = "0" ]; then
  say_pass "协议层 9 个用例全部通过"
else
  say_fail "协议层存在失败用例"
fi

echo
echo "===== 进程模型（worker 自动拉起，D16） ====="
worker_pid=$(pgrep -P "$SERVER_PID" | head -1)
if [ -n "$worker_pid" ]; then
  kill -9 "$worker_pid" 2>/dev/null
  sleep 0.6
  alive=$(pgrep -P "$SERVER_PID" | wc -l | tr -d ' ')
  code=$(curl -s -o /dev/null -w '%{http_code}' --max-time 3 "$BASE/hello" || true)
  if [ "$alive" -ge 1 ] && [ "$code" = "200" ]; then
    say_pass "worker 被 kill -9 后自动补位且服务仍可用"
  else
    say_fail "worker 未自动补位（alive=${alive} code=${code}）"
  fi
else
  say_fail "未找到 worker 子进程"
fi

echo
echo "===== 日志（微秒耗时，D27） ====="
if grep -q 'cost_us:' "$TMPD/access.log" 2>/dev/null; then
  say_pass "访问日志包含微秒级耗时字段"
else
  say_fail "访问日志缺少 cost_us 字段"
fi

echo
echo "==================== 汇总 ===================="
echo "通过 ${PASS} / 失败 ${FAIL}"
if [ "$FAIL" -gt 0 ]; then
  echo "失败用例：${FAILED_CASES}"
  exit 1
fi
echo "全部回归通过"
exit 0

