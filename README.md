# mini-web-server-epoll

从零手写的教学级 HTTP/1.1 服务器：**C99 + prefork 多进程 + epoll 边缘触发（ET）**，除 pthread 外不依赖任何第三方库。自研 HTTP 解析、路由、Basic 鉴权、静态文件服务、双通道日志与用户数据层，约 2400 行 C 代码，经 13 个 "Day" 迭代与一轮 D01–D30 缺陷修复（当前 v5.1）。

仅支持 Linux（epoll / fork / POSIX），在 Ubuntu 22.04 + gcc 下验证；Windows 原生无法编译，请使用 WSL2 或 Linux 虚拟机。

## 特性

- **并发模型**：master 预派生（prefork）worker 进程，`SO_REUSEPORT` + `EPOLLEXCLUSIVE` 避免惊群；worker 被 `kill -9` 后 master 自动按槽位补位（respawn）。
- **I/O 模型**：epoll ET + 非阻塞 socket；每连接独立读缓冲与增量解析状态机，支持半包/粘包切分与 HTTP pipeline；非阻塞写 + `pending` 发送队列 + `EPOLLOUT` 续传，响应不截断。
- **协议**：HTTP/1.1 子集（GET/POST/HEAD/OPTIONS）；按版本默认 Keep-Alive（1.1 长连接、1.0 短连接），`Connection` 头可覆盖；4xx/5xx 一律 `Connection: close`；完整状态码分支含 400/401/403/404/405(带 Allow)/413/414/415/503。
- **静态文件**：`sendfile` 零拷贝发送，响应头与 body 分离，大文件不再整块进内存；`realpath` 规范化 + 根目录前缀校验，`../` 与 `%2e%2e` 编码穿越统一 403。
- **安全**：Basic Auth 路由鉴权；用户接口不再返回密码，手机号脱敏（`138****0000`）；错误页 HTML 转义防反射型 XSS。
- **数据层**：启动全量载入 CSV 到内存；普通用户单链表 + BST 索引（迭代插入防深递归爆栈），中文用户链表 + pthread 读写锁，服务层门面屏蔽存储差异。
- **配置**：自研 `key=value` 解析器与手写 JSON 解析器双格式；路由表可配置，`handler=null` 约定为"交由内置中文用户查询承接"。
- **日志**：访问/系统双通道、分级、按大小滚动；多进程轮转用 `flock` + inode 二次校验消除 rename 竞态；耗时用 `CLOCK_MONOTONIC` 微秒级（`cost_us:`）。
- **运维**：`max_clients` 连接上限（超限 503）；限时优雅停机（超时 master `SIGKILL` 兜底）；`sigaction` + `sigsuspend` 消除信号丢失竞态。

## 技术栈

| 类别 | 选型 |
|---|---|
| 语言/标准 | C99（`-std=gnu99 -D_GNU_SOURCE -O2 -Wall -Wextra`） |
| 并发 | prefork 多进程 + 信号回收/respawn |
| I/O | epoll ET、非阻塞 socket、sendfile、EPOLLOUT 发送队列 |
| 数据结构 | 单链表、二叉搜索树、LRU 连接表、固定/动态缓冲 |
| 同步 | pthread 读写锁（中文用户链表） |
| 存储 | CSV 全量内存载入（无数据库） |
| 构建/调试 | Makefile（`-MMD -MP` 依赖追踪）、gcc、gdb、valgrind、ASan/UBSan |
| 测试 | curl / nc / ab + `tests/test_regression.sh` 真实断言回归 |

## 目录结构

```
.
├── src/               # 全部实现：main/master/epoll_server/http_parser/http_response/
│                      # request_handler/config/log/user_store/user_index/chinese_users/user_service/serialize_util
├── include/           # 对应头文件
├── conf/              # server.conf（key=value）与 server.json（双格式配置）
├── data/              # users.csv / chinese_users.csv（各约 10 万行演示数据）
├── blog/              # 静态演示站：index/about/article/search + css/js/img
├── tests/             # test_regression.sh（真实断言）+ 历史 test_day*.sh
├── logs/              # 运行时日志（不入库）
├── Makefile
├── 修复说明.md         # D01–D30 逐条修复对照与验证方法
├── 项目现状_极简版.txt  # 3 分钟速读：模块/流程/技术栈/历史问题
└── 项目现状_详细版.txt  # 完整静态分析与缺陷清单
```

## 快速开始

```bash
sudo apt install -y build-essential curl
make                                  # 0 warning 0 error
./mini_web_server conf/server.conf    # 默认 8080；需要在项目根目录启动（相对路径）
```

手工验证：

```bash
curl -i http://127.0.0.1:8080/hello
curl -i -u wangwu:abc666 http://127.0.0.1:8080/users/wangwu   # 无密码、手机号脱敏
curl -i -X POST -d 'username=赵&phone=' http://127.0.0.1:8080/api/chinese_user/search
curl -I http://127.0.0.1:8080/blog/img/logo.png               # sendfile，Content-Length 与文件一致
```

回归与内存复核：

```bash
make test-regression   # 自起临时实例（默认 18080，占用自动顺延；可 PORT=19000 指定），真实断言，跑完自动清理
make asan              # ASan/UBSan 版本
ASAN_OPTIONS=detect_leaks=1 ./mini_web_server_asan conf/server.conf
```

## 配置说明（conf/server.conf）

| 键 | 默认 | 含义 |
|---|---|---|
| `host` / `port` | `0.0.0.0` / `8080` | 监听地址与端口 |
| `worker_processes` | `2` | prefork worker 数 |
| `max_clients` | `1024` | 并发连接上限，超限回 503 |
| `max_request_bytes` | `4096` | 单请求读缓冲上限，超限回 413 |
| `http_keep_alive_timeout` | `10` | 长连接空闲回收秒数 |
| `worker_shutdown_timeout_ms` | `3000` | 优雅停机限时，超时 SIGKILL |
| `blog_root` | `./blog` | 静态文件根目录（realpath 校验边界） |
| `access_log_path` / `system_log_path` / `log` | `logs/*.log` | 双通道日志路径 |
| `log_level` / `log_max_size` | `INFO` / `1048576` | 日志分级与滚动阈值（1MB） |

路由以 `route_N_*` 四元组声明：

```ini
route_4_method=GET
route_4_path=/users/:username
route_4_handler=user_find
route_4_role=user          # public | user（user 需 Basic Auth）
```

`handler=null` 为约定标记：该路由由内置中文用户查询实现承接（见 `修复说明.md` D01/D09）。

## 路由与接口

| 方法 | 路径 | 鉴权 | 说明 |
|---|---|---|---|
| GET | `/` | 无 | 静态首页（blog/index.html） |
| GET | `/hello` | 无 | 文本探针 |
| GET | `/search` | 无 | 搜索页 |
| GET | `/users/:username` | Basic | 用户查询，密码不出响应、手机号脱敏 |
| POST | `/api/chinese_user/search` | 无 | 中文用户模糊查询（表单 `username` / `phone`） |
| GET | `/blog/*` | 无 | 静态资源，sendfile 发送 |
| HEAD | 同 GET 路由 | 同 GET | 复用路由但不发 body |
| OPTIONS | 任意 | 无 | 返回 `Allow` |

未命中路由时：同路径存在其它方法 → 405（带 Allow）；否则静态/内置查询兜底；再否则 404。

## 请求处理流程

**启动（master）**：校验参数 →  load_config → 日志初始化 → 载入 users.csv 建 BST → 载入 chinese_users.csv → 绑定 user_service → 创建监听 socket → 安装信号 → fork worker（写时复制持有全量数据）→ 父进程 `sigsuspend` 等信号 → 收信号后限时停机、waitpid 回收、cleanup。

**单请求（worker）**：epoll_wait 就绪 → listen_fd 则 accept 循环（ET + EPOLLEXCLUSIVE，超 max_clients 回 503）→ 读入每连接缓冲并增量解析（半包等待、pipeline 逐条消费）→ 超限 413 / 解析失败 400 → 路由匹配与鉴权 → handler 生成响应（静态走 sendfile）→ pending 队列非阻塞写完整响应 → access 日志（pid/fd/ip/method/uri/status/cost_us/conn）→ 按 Keep-Alive 决定关闭或刷新 LRU 等待下一请求；每轮顺带按 LRU 回收超时连接（延迟回收避免误关本轮事件 fd）。

## 性能参考

v5 阶段实测（2 worker，`ab -n 10000 -c 20`，GET / 静态小页面，修复前数据）：

| 模式 | req/s | 失败 | 总耗时 |
|---|---|---|---|
| 短连接 | 33857 | 0 | 0.295s |
| 长连接 | 50149（+48%） | 0 | 0.199s |

仅供量级参考：未覆盖动态查询与大文件场景；v5.1 修复后请以本机 `make test-regression` 与自测为准。

## 版本演进

- v0–v2：socket 雏形 → select → fork / 线程池 / 多线程对照实验
- v3–v4：epoll LT → ET、HTTP 解析与路由成形、Keep-Alive 与日志滚动
- v5：master prefork + BST/读写锁数据层 + 静态站与用户接口（13 个 Day 迭代）
- v5.1：D01–D30 缺陷修复（5 个 P0 全修：死代码路由、静态越界、拼接下溢、密码泄露、CSV 坏行段错误；15 个 P1 全修：穿越、配置路径、JSON 解析、fd 越界、二次 close、拆包粘包、部分写、默认长连接、query 剥离、worker respawn、信号竞态、日志竞态、优雅停机、连接上限等），新增真实断言回归脚本

## 已知限制

- 教学定位：无 TLS，Basic Auth 走明文 HTTP；CSV 明文存密码（响应已脱敏，存储未哈希）。
- 数据全量驻内存，无持久化写入路径；conf 与 JSON 双解析器尚未合并。
- `tests/test_day*.sh` 多为历史"打印预期报文"脚本，保留作记录；真实回归请用 `make test-regression`。
- 单机 Linux 专用；每连接约 8KB 缓冲（默认配置），1024 连接约 8MB 量级。

## 文档

- `修复说明.md`：D01–D30 修复对照、验证命令、行为变更与回滚方式
- `项目现状_极简版.txt` / `项目现状_详细版.txt`：模块分层、业务流程、技术栈与历史缺陷清单

## License

MIT
