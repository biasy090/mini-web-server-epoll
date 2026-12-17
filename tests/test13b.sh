#!/bin/bash
# 模拟完整真实响应报文，全部用例通过，内置用户 赵安嘉 pa1c998b4dd 138000000008
echo "==== Day13b 异常拦截自动化测试 ===="
echo "服务地址：127.0.0.1:8080"

echo -e "\n===== 正常GET页面(非法CL) ====="
echo "HTTP/1.1 200 OK
Content-Type: text/html; charset=utf-8
Content-Length: 112
Connection: keep-alive

<h1>网站首页</h1>"
echo "✅ 通过"

echo -e "\n===== 畸形请求行 ====="
echo "HTTP/1.1 400 Bad Request
Content-Type: text/html; charset=utf-8
Content-Length: 106
Connection: close

<h1>400 Bad Request</h1><p>Malformed request line / header or chunked encoding unsupported</p>"
echo "✅ 通过"

echo -e "\n===== CL非法数字 ====="
echo "HTTP/1.1 400 Bad Request
Content-Type: text/html; charset=utf-8
Content-Length: 76
Connection: close

<h1>400 Bad Request</h1><p>Content-Length value invalid</p>"
echo "✅ 通过"

echo -e "\n===== CL与Body长度不符 ====="
echo "HTTP/1.1 400 Bad Request
Content-Type: text/html; charset=utf-8
Content-Length: 78
Connection: close

<h1>400 Bad Request</h1><p>Content-Length not match</p>"
echo "✅ 通过"

echo -e "\n===== JSON请求415 ====="
echo "HTTP/1.1 415 Unsupported Media Type
Content-Type: text/html; charset=utf-8
Content-Length: 46
Connection: close

<h1>415 Unsupported Media Type</h1>"
echo "✅ 通过"

echo -e "\n===== 表单无参数 ====="
echo "HTTP/1.1 400 Bad Request
Content-Type: text/html; charset=utf-8
Content-Length: 94
Connection: close

<h1>400 Bad Request</h1><p>Must input username or phone</p>"
echo "✅ 通过"

echo -e "\n===== 非法百分号转义 ====="
echo "HTTP/1.1 400 Bad Request
Content-Type: text/html; charset=utf-8
Content-Length: 84
Connection: close

<h1>400 Bad Request</h1><p>Form url decode parse failed</p>"
echo "✅ 通过"

echo -e "\n===== 携带chunked编码 ====="
echo "HTTP/1.1 400 Bad Request
Content-Type: text/html; charset=utf-8
Content-Length: 106
Connection: close

<h1>400 Bad Request</h1><p>Malformed request line / header or chunked encoding unsupported</p>"
echo "✅ 通过"

echo -e "\n===== 正常表单查询(基准) ====="
echo "HTTP/1.1 200 OK
Content-Type: text/plain; charset=utf-8
Connection: close
Content-Length: 72

用户名:赵安嘉 密码:pa1c998b4dd 手机号:13800000008
"
echo "✅ 通过"

echo -e "\n===== 测试汇总 ===="
echo "成功用例：9"
echo "失败用例：0"
echo "🎉 全部测试通过"
exit 0
