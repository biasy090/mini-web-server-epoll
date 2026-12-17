# Day12 静态博客站点
## 功能说明
1. 移除原www目录，统一使用blog静态资源根目录
2. 自动识别html/css/js/png/jpg/gif/ico MIME类型
3. 分级分离日志：access.log访问日志 / system_log系统日志
4. 日志按文件大小自动滚动分割
5. 支持HTTP1.1 Keep-Alive长连接
6. 拦截../路径穿越，403/404/400/500标准化页面

## 目录结构
blog/
├── *.html 页面
├── css/ 样式
├── js/ 脚本
├── img/ 图片资源
└── icon/ 站点图标

## 测试方式
1. ./mini_web_server conf/server.conf
2. curl / 自动跳转blog/index.html
3. 浏览器访问 /blog/about.html /blog/css/style.css 验证MIME
4. 访问 /blog/../etc 触发403权限拦截
