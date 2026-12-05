# 第三方静态库

Linux 与 Windows x86_64 静态归档分别位于 `linux/`、`windows/`。
依赖包括 SOUI、libvterm、SQLite、libssh2、mbedTLS（含 everest/p256m）、zlib 和 SDL2。
SOUI 头文件位于 `include/vendor/soui/`，其他头文件位于 `include/vendor/<平台>/`。
各平台 `SHA256SUMS` 用于校验归档；第三方许可证保存在 `third_party/licenses/`。
日常构建直接使用这些静态归档和头文件。

## SOUI

使用 [SOUI 5.3.2.1](https://github.com/soui4/soui/tree/8c0458c5b6d99be0de97a1678425e01e3c5edde0)
及其固定的 [SwinX](https://github.com/soui4/swinx/tree/3fd715568db06a391514888a47651322ba38798e) 子模块。
许可证见 [`third_party/licenses/soui/`](../third_party/licenses/soui/)；SOUI 和 SwinX 的授权条款独立于 JianSSH 的 MIT 许可证。

| 路径 | Zig 目标 |
| --- | --- |
| `linux/soui/` | `x86_64-linux-gnu.2.35` |
| `windows/soui/` | `x86_64-windows-gnu` |

SOUI 使用项目固定的 Zig `0.17.0-dev.1683+5ceec001b` 和 CMake Release 构建，
启用 `SOUI_ENABLE_CORE_LIB`、`SOUI_ENABLE_COM_LIB`；关闭演示、工具、游戏、HTTP、SVG 和 RichEdit 初始化。
Linux 的 XCB、Xau、Xdmcp 和 UUID 静态库来自 Ubuntu 22.04（Jammy）开发包；
其余 SOUI 归档来自上游 SOUI/SwinX 源码。JianSSH 通过 `tools/soui_link.sh` 列出的归档链接，
不依赖旁置 SOUI `.so` 或 DLL。

使用 `bash tools/build_soui_deps.sh` 可从固定版本重建；构建暂存于 `deps/soui/`，
脚本使用 `tools/soui-no-richedit.patch` 关闭本项目不使用的 RichEdit 服务，并用
`tools/soui-direct2d.patch` 构建 Windows Direct2D 渲染库。

使用项目根目录中的 `lib/<平台>/SHA256SUMS` 检查归档：

```bash
(cd lib/linux && sha256sum -c SHA256SUMS)
(cd lib/windows && sha256sum -c SHA256SUMS)
```
