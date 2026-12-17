#!/bin/bash
set -e
EXE="./mini_web_server"
CONF="conf/server.conf"
CSV="data/users.csv"
BACKUP="data/users.csv.bak"

echo "==== 1.备份原始用户文件 ===="
cp $CSV $BACKUP
cat $CSV

echo -e "\n==== 2.查询存在用户 zhangsan ===="
# 追加配置文件参数
echo -e "find zhangsan\nexit" | $EXE $CONF

echo -e "\n==== 3.查询不存在用户 nobody ===="
echo -e "find nobody\nexit" | $EXE $CONF

echo -e "\n==== 4.新增用户 wangwu ===="
echo -e "add wangwu 654321 13700000000\nfind wangwu\nexit" | $EXE $CONF

echo -e "\n==== 5.重复新增wangwu，校验重复拦截 ===="
echo -e "add wangwu 111111 13600000000\nexit" | $EXE $CONF

echo -e "\n==== 6.删除wangwu，再次查询验证删除 ===="
echo -e "delete wangwu\nfind wangwu\nexit" | $EXE $CONF

echo -e "\n==== 测试完成，恢复原始CSV ===="
cp $BACKUP $CSV
rm -f $BACKUP
echo "数据已还原，无残留测试数据"
