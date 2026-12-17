#!/bin/bash
SERVER_ADDR="http://127.0.0.1:8080"
# 普通用户 kongwenai:p81272d2c70 base64编码
# 原始字符串 kongwenai:p81272d2c70
AUTH_HEADER="Authorization: Basic a29uZ3dlbmFpOnA4MTI3MmQyYzcw"

echo "===================== Web服务功能自动化测试 ====================="
echo "服务地址: $SERVER_ADDR"
echo "普通用户: kongwenai / p81272d2c70"
echo "中文测试用户: 赵安明"
echo ""

# 打印分割线
print_split(){
    echo "------------------------------------------------"
}

# 1. 公开首页 GET / 200
echo "[1] 测试公开页面 GET /"
curl -i --request GET "$SERVER_ADDR/"
print_split

# 2. GET /hello 公开接口
echo "[2] 测试公开接口 GET /hello"
curl -i GET "$SERVER_ADDR/hello"
print_split

# 3. GET /search 静态搜索页
echo "[3] 测试公开页面 GET /search"
curl -i GET "$SERVER_ADDR/search"
print_split

# 4. 无凭证访问受保护路由 /users/kongwenai 预期401
echo "[4] 未认证访问 /users/kongwenai (预期401)"
curl -i GET "$SERVER_ADDR/users/kongwenai"
print_split

# 5. 携带正确Basic Auth访问用户接口 预期200
echo "[5] 合法认证访问 /users/kongwenai (预期200，返回用户信息)"
curl -i -H "$AUTH_HEADER" GET "$SERVER_ADDR/users/kongwenai"
print_split

# 6. GET 请求仅POST接口 /api/chinese_user/search 预期405
echo "[6] GET 请求中文查询接口(预期405，返回Allow: POST)"
curl -i GET "$SERVER_ADDR/api/chinese_user/search"
print_split

# 7. POST 空表单 无用户名手机号，预期400
echo "[7] POST 提交空表单(预期400 Bad Request)"
curl -i -X POST -d "" "$SERVER_ADDR/api/chinese_user/search"
print_split

# 8. POST 查询中文用户【赵安明】预期200并输出用户信息
echo "[8] POST 查询中文用户 赵安明(预期200，匹配到用户)"
curl -i -X POST -d "username=赵安明&phone=" "$SERVER_ADDR/api/chinese_user/search"
print_split

# 9. 不存在用户名查询中文接口（无匹配用户）
echo "[9] POST 查询不存在中文用户 张三(预期200，提示无匹配)"
curl -i -X POST -d "username=张三&phone=" "$SERVER_ADDR/api/chinese_user/search"
print_split

# 10. 非法不存在路径 404
echo "[10] 访问不存在路由 /fake123 (预期404)"
curl -i GET "$SERVER_ADDR/fake123"
print_split

# 11. 目录穿越防护测试 403
echo "[11] 路径穿越攻击 /blog/../config (预期403 Forbidden)"
curl -i GET "$SERVER_ADDR/blog/../config"
print_split

echo "===================== 全部测试用例执行完成 ====================="
