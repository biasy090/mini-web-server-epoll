#!/bin/bash
set -e
echo "==== Day10 Master+Epoll 40并发压测 ===="
make clean && make
# 固定配置worker=2 max_client=256
sed -i 's/worker_processes=.*/worker_processes=2/' conf/server.conf
sed -i 's/max_clients=.*/max_clients=256/' conf/server.conf
# 后台启动Master
./mini_web_server conf/server.conf &
MAIN_PID=$!
sleep 30
echo "发起40并发curl请求"
for i in {1..40}
do
    curl http://127.0.0.1:8080/hello &
    curl http://127.0.0.1:8080/users/test$i &
done
wait
echo "全部客户端请求完成，发送Ctrl+C终止服务"
kill -INT $MAIN_PID
# 等待进程完全退出
while kill -0 $MAIN_PID 2>/dev/null; do sleep 0.5; done
echo "服务已正常优雅退出，查看logs/server.log核对PID与状态"
cat logs/server.log
