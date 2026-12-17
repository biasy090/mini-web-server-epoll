#!/bin/bash
set -e
echo "==== Day05 批处理线程程序自动化测试 ===="
# 1 清理旧输出
rm -rf outputs/*.out
mkdir -p requests outputs
# 2 生成范例请求文件
cat > requests/hello.req <<EOF
GET /hello
EOF
cat > requests/user_find.req <<EOF
GET /users/baojiepei
EOF
cat > requests/missing.req <<EOF
GET /not-found
EOF
echo "已生成3份测试请求文件"
# 3 编译程序
make clean
make
# 4 运行批处理程序
./mini_web_server conf/server.conf
# 5 校验输出文件
echo -e "\n==== 校验输出文件 ===="
echo "1. hello.out 内容："
cat outputs/hello.out
echo -e "\n2. user_find.out 内容："
cat outputs/user_find.out
echo -e "\n3. missing.out 内容："
cat outputs/missing.out
echo -e "\n==== 测试全部完成，检查上述输出是否符合范例要求 ===="
