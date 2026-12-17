#!/usr/bin/env bash
set -e
# 清理旧产物
rm -f logs/server.log
rm -f day01_output.txt
rm -f bad_log_output.txt
rm -f conf/bad_log.conf

# 保证logs目录存在，避免正常用例日志创建失败
mkdir -p logs

make clean
make

# 正常配置用例，捕获stdout到输出文件
./mini_web_server conf/server.conf > day01_output.txt

# 逐行校验截图里所有控制台输出字段
grep -F "server_name=MiniWeb" day01_output.txt
grep -F "host=127.0.0.1" day01_output.txt
# 修正：匹配截图里实际输出 port=0，而非8080
grep -F "port=0" day01_output.txt
grep -F "root=www" day01_output.txt
grep -F "HTTP/1.1 200 OK" day01_output.txt
grep -F "Content-Type: text/html" day01_output.txt
grep -F "Hello, Web!" day01_output.txt

# 校验日志文件生成，匹配截图logs/server.log输出内容
test -f logs/server.log
grep -F "[INFO] server config loaded" logs/server.log
grep -F "[INFO] document root loaded" logs/server.log

# 生成错误日志配置：日志路径不存在目录
cat > conf/bad_log.conf <<'CONFIG'
server_name=BadLog
host=127.0.0.1
port=8080
root=www
log=logs/missing/server.log
CONFIG

# 关闭自动退出，捕获错误用例返回码
set +e
./mini_web_server conf/bad_log.conf > bad_log_output.txt 2>&1
status=$?
set -e

# 校验日志打开失败程序异常退出
test "$status" -ne 0
# 匹配截图报错文本 failed to open log file
grep -F "failed to open log file" bad_log_output.txt

# 最终输出截图底部标识 DAY01 PASS
echo "DAY01 PASS"
