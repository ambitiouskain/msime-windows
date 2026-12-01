# 本机构建与测量辅助

从原 `.work/` 目录收进仓库的本机脚本，原样保存。`.work/` 的其余内容（vcpkg、日志、测试数据、测量副本）已删除，重建前需要重新准备。

## 构建环境

- `Import-Msvc.ps1`：`. .\scripts\local\Import-Msvc.ps1 x64`（或 `x86`），经 `capture-msvc.cmd` 导入 VS 2022 Build Tools 的 vcvarsall 环境。脚本把 `VCPKG_ROOT` 设为它旁边的 `vcpkg` 目录，该目录已随 `.work` 删除，使用前改成实际的 vcpkg 路径。
- `Ninja-Msvc-Dependencies.cmake`：本机 cl.exe 输出中文 `/showIncludes` 前缀，CMake 识别错误时 Ninja 记录的头文件依赖为空，改头文件后增量构建会混用新旧对象布局（fix2 Edge 崩溃的原因）。每个构建目录配置时都要传 `-DCMAKE_PROJECT_INCLUDE=<本文件绝对路径>`，并用 `ninja -t deps` 确认对象有依赖记录。

## 测量（perf/）

- `edgefix-benchmark.py`：生成隔离的 Server 测量副本（等长改名命名对象，仅副本 uiAccess=false）并采样内存、线程、CPU。
- `latency-probe.cpp`：真实 Server 契约与 IPC 延迟探针源码（编译产物原名 `latency-reference.exe`）。
- `mkbench.py`、`bench.py`：fix3 同机对比用；需要先编译探针、准备数据目录，并按脚本内路径放置。
- `memdiag.py`、`stackcatch.py`：按分配区与线程起始模块归因私有提交；在私有内存跳变时挂起进程并用 dbghelp 打出各线程符号栈。
- `renderbench.cpp`：链接 `msimeui.lib`，比较 WARP 与硬件设备绘制候选样式场景的每帧耗时。
