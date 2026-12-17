#!/bin/bash
# 测试脚本：用户链表+BST索引完整流程测试
# 目标程序路径
PROG="./mini_web_server"
CONF="conf/server.conf"
# 测试用账号
TEST_ADD_USER="wangwu"
TEST_ADD_PWD="abc666"
TEST_ADD_PHONE="13911112222"
TEST_DEL_USER="zhaoanou"
TEST_EXIST_USER="baojiepei"

echo "==================== 启动全自动BST索引功能测试 ===================="
echo "测试程序: $PROG $CONF"
echo "=================================================================="

# 写入交互指令管道，批量喂给程序
cat << EOF | $PROG $CONF
# 步骤1：查找已有基准用户
find $TEST_EXIST_USER
# 步骤2：新增不存在用户wangwu
add $TEST_ADD_USER $TEST_ADD_PWD $TEST_ADD_PHONE
# 步骤3：链表查询wangwu
find $TEST_ADD_USER
# 步骤4：BST索引查询wangwu
find-index $TEST_ADD_USER
# 步骤5：删除目标用户zhaoanou
delete $TEST_DEL_USER
# 步骤6：链表查询已删用户
find $TEST_DEL_USER
# 步骤7：BST索引查询已删用户
find-index $TEST_DEL_USER
# 步骤8：中序遍历输出全部树节点（校验有序）
index
# 退出程序
exit
EOF

echo -e "\n==================== 人工校验结果指引 ===================="
echo "【步骤1 基准查询】预期输出：FOUND，打印$TEST_EXIST_USER完整账号信息"
echo "【步骤2 新增用户】预期输出：ADD SUCCESS + [INFO] 新增后索引重建完成"
echo "【步骤3 链表查wangwu】预期输出：FOUND，wangwu账号信息"
echo "【步骤4 树查wangwu】预期输出：FOUND，wangwu账号信息"
echo "【步骤5 删除zhaoanou】预期输出：DELETE SUCCESS + [INFO] 删除后索引重建完成"
echo "【步骤6 链表查zhaoanou】预期输出：NOT_FOUND"
echo "【步骤7 树查zhaoanou】预期输出：NOT_FOUND"
echo "【步骤8 index中序遍历】输出用户名严格字典升序，包含wangwu，无zhaoanou"
echo "【初始化日志校验】打印 [DEBUG] 链表总节点数、BST size、重复用户提示，无严重失败警告"
echo "============================================================"
echo "校验完成标准：8个步骤全部符合预期，无NOT_FOUND反向报错、无乱序、无构建失败警告"
