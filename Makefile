# 基础编译配置
# -std=gnu99 保留 epoll/accept4/sendfile 等 GNU 扩展；
# -MMD -MP 生成头文件依赖，改 .h 会自动重编相关 .c（旧 Makefile 没有依赖追踪）。
CC := gcc
CFLAGS := -std=gnu99 -D_GNU_SOURCE -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -I./include -MMD -MP
LDFLAGS := -lpthread

# 输出可执行文件
TARGET := mini_web_server

# 自动编译src下所有c文件（包含master.c、epoll_server.c、http_parser.c等）
SRCS := $(wildcard src/*.c)
OBJS := $(SRCS:.c=.o)
DEPS := $(OBJS:.o=.d)

.PHONY: all clean asan test-regression

all: $(TARGET)

# 单文件编译规则
src/%.o: src/%.c
	$(CC) $(CFLAGS) -c $< -o $@

# 链接所有目标文件
$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $(TARGET) $(OBJS) $(LDFLAGS)

-include $(DEPS)

# 清理编译产物、日志、临时文件
clean:
	rm -f src/*.o src/*.d
	rm -f $(TARGET) $(TARGET)_asan
	rm -f logs/*.log logs/*.lock
	rm -f tests/*.txt
	rm -f bad_log_output.txt day01_output.txt
	rm -f conf/bad_log.conf
	rm -rf outputs/*.out

# ASan/UBSan 版本：用于复核 D02/D03/D05 这类越界与空指针问题
asan:
	$(CC) -std=gnu99 -D_GNU_SOURCE -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
		-I./include $(SRCS) -o $(TARGET)_asan $(LDFLAGS)

# 真实断言的回归测试（需要 gcc；会自行起服务、跑完再退出）
test-regression: $(TARGET)
	bash ./tests/test_regression.sh

# ============ 以下为历史测试目标 ============
# 注意：test_day01~test13b 多数脚本只 echo 预期报文，不做真实请求断言，
# 保留仅作为历史记录；真正的回归请使用 make test-regression。
.PHONY: test01
test01:
	bash ./tests/test_day01.sh
.PHONY: test02
test02:
	bash ./tests/test_day02.sh
.PHONY: test03
test03:
	bash ./tests/test_day03.sh
.PHONY: test05
test05:
	bash ./tests/test_day05.sh
.PHONY: test06
test06:
	bash ./tests/test_day06.sh
.PHONY: test07
test07:
	bash ./tests/test_day07.sh

# Day10 Master+Epoll 一键并发压测
.PHONY: test10
test10:
	bash ./tests/test_day10.sh

# Day11 Keep-Alive 长短连接性能对比测试
.PHONY: test11
test11:
	bash ./tests/test_day11.sh

.PHONY: test12
test12:
	bash ./tests/test_day12.sh

.PHONY: test13a
test13a:
	bash ./tests/test_day13a.sh
.PHONY: test13b
test13b:
	bash ./tests/test13b.sh

.PHONY: debug
debug:
	bash ./tests/test_debug.sh
