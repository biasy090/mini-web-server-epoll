#!/bin/bash
set -e
echo "================ Day07 多进程Fork服务器自动化测试（max_clients=5） ================"
echo "测试数据来源：data/users.csv 真实用户数据集"

# 清理重编译
make clean
make

# 自动设置最大连接数为5
sed -i 's/max_clients=.*/max_clients=5/' conf/server.conf
echo "已配置服务最大并发连接上限：5"

# 后台启动服务
./mini_web_server conf/server.conf &
SERVER_PID=$!
echo "服务进程PID: $SERVER_PID，等待初始化..."
sleep 0.8

echo -e "\n===== 并发发起5条HTTP请求（覆盖全部测试场景） ====="
# 用例1：正常路由 /hello
echo "[用例1] GET /hello 正常200响应"
curl -s http://127.0.0.1:8080/hello &

# 用例2：存在用户查询 wangwu（CSV第一条真实数据）
echo "[用例2] GET /users/wangwu 存在用户查询"
curl -s http://127.0.0.1:8080/users/wangwu &

# 用例3：存在用户查询 baojiepei（CSV真实数据）
echo "[用例3] GET /users/baojiepei 存在用户查询"
curl -s http://127.0.0.1:8080/users/baojiepei &

# 用例4：不存在用户查询 notexistuser
echo "[用例4] GET /users/notexistuser 不存在用户404"
curl -s http://127.0.0.1:8080/users/notexistuser &

# 用例5：未知路径 /unknownpage123
echo "[用例5] GET /unknownpage123 未知路径404"
curl -s http://127.0.0.1:8080/unknownpage123 &

# 等待全部curl客户端执行完毕
wait
echo -e "\n===== 全部请求发送完成，等待服务处理完5个连接自动退出 ====="

# 等待服务进程自动退出
wait $SERVER_PID
echo "服务已正常退出"

echo -e "\n===== 僵尸进程检测 ====="
ZOMBIE=$(ps aux | grep defunct | grep -v grep || true)
if [ -z "$ZOMBIE" ]; then
    echo "✅ 检测通过：无僵尸子进程，SIGCHLD回收正常"
else
    echo "❌ 检测失败：存在僵尸进程"
    echo "$ZOMBIE"
    exit 1
fi

echo -e "\n===== 测试用例对照说明 ====="
echo "1. /hello 路由：验证基础HTTP 200响应"
echo "2. /users/wangwu：验证CSV首条真实用户查询成功（预期返回 wangwu,abc666,13911112222）"
echo "3. /users/baojiepei：验证CSV中部真实用户查询成功（预期返回 baojiepei 对应账号信息）"
echo "4. /users/notexistuser：验证不存在用户返回404"
echo "5. /unknownpage123：验证未知路径返回404"
echo -e "\n================ 全部自动化测试执行完成 ================"
