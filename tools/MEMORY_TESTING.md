# 内存回归验证

## 终端

使用与应用相同的 libvterm 静态库，开启断言构建测试：

```bash
zig c++ -std=c++20 -O2 -UNDEBUG -Iinclude \
  -Iinclude/vendor/linux \
  tools/test_terminal_memory.cpp src/app/terminal.cpp \
  lib/linux/libvterm.a \
  -o /tmp/opencode/test-terminal-memory
/usr/bin/time -v /tmp/opencode/test-terminal-memory
```

测试包含回滚行数、扩窗恢复、带颜色的空白尾部、中文宽字符、组合字符、
禁用回滚，以及 10 个终端各保留 2000 行、400 列的短输出负载。
该负载的最大 RSS 在本次 Linux 测试中从 322412 KiB 降为 24792 KiB。
这是短行场景，不代表填满整行的随机内容也有相同压缩率。

## 桌面

```bash
./build.sh deps-check
./build.sh
./zig-out/bin/JianSSH --smoke-ms 4000 \
  --data-dir /tmp/opencode/jianssh-memory-test
```

可在运行期间采样 `/proc/<pid>/status` 的 `VmRSS` 和 `VmHWM`；
性能对比时使用相同驱动、窗口尺寸和数据目录，不启用截图（截图会额外分配位图）。
实机还应检查浅色/深色界面、中文终端、线框符号和窗口缩放。
