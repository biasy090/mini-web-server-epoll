#!/bin/bash
set -e
echo "==== Day06 TCP Web服务 curl 自动化测试 ===="
# 1 编译程序
make clean
make
# 2 后台启动服务
./mini_web_server conf/server.conf &
SERVER_PID=$!
sleep 1
echo "服务进程PID=$SERVER_PID"
# 3 三组curl测试
echo -e "\n1. 测试 /hello"
curl http://127.0.0.1:8080/hello
echo -e "\n\n2. 测试 /users/baojiepei（存在用户）"
curl http://127.0.0.1:8080/users/baojiepei
echo -e "\n\n3. 测试不存在路径 /not-exist"
curl http://127.0.0.1:8080/not-exist
# 等待服务自动处理完单次连接退出
wait $SERVER_PID
echo -e "\n==== 测试完成，服务正常退出 ===="
