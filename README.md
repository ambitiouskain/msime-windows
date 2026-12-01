# Metasequoia IME zh-ja lite (水杉输入法中日精简版)

[English README](README.en.md) · [Releases](https://github.com/ambitiouskain/msime-windows/releases) · [Privacy policy](PRIVACY.md) · [Code signing policy](docs/code-signing-policy.md) · [Security](SECURITY.md)

[![Release](https://img.shields.io/github/v/release/ambitiouskain/msime-windows?include_prereleases&label=release)](https://github.com/ambitiouskain/msime-windows/releases)
[![License](https://img.shields.io/github/license/ambitiouskain/msime-windows)](LICENSE)
[![Build](https://img.shields.io/github/actions/workflow/status/ambitiouskain/msime-windows/release.yml?branch=zhja-lite&label=release%20workflow)](https://github.com/ambitiouskain/msime-windows/actions/workflows/release.yml)

**Metasequoia IME zh-ja lite** 是开源 Windows TSF 中文输入法 [metasequoiaime/MSIME-Windows](https://github.com/metasequoiaime/MSIME-Windows) 基于上游 `v0.11.1` 的精简与中日释义派生分支（GPL-3.0）。

## 主要特性

- **纯离线默认运行**：移除谷歌云候选、AI 助手与联想、神经重排、语音输入、剪贴板历史监控、双拼/五笔/日语罗马字输入及独立表情/手写/屏幕键盘面板，显著降低常驻内存与后台线程数。
- **简体中文全拼与本地整句**：保留全拼、词格语言模型（`sc.lm`）、本地 Google 拼音整句解码器、词频学习与用户词典。
- **离线中日释义**：内置 248,216 条离线中文→日文释义（只读 SQLite 索引按需查询，不将整表载入内存）。
- **可选在线日语补译（默认关闭）**：支持用户自行配置 Azure AI Translator 或自建 OpenAI Chat Completions 兼容接口；仅在主动开启且本地词典未命中时联网，API Key 使用 Windows DPAPI 加密保护。
- **焦点与体验修复**：修复后台弹窗抢焦点时拼音组合丢失问题、隐藏常驻托盘菜单宿主窗口，并提供微软强调蓝皮肤。

## 下载、安装与卸载

- **下载**：前往 [GitHub Releases](https://github.com/ambitiouskain/msime-windows/releases) 下载安装程序，并核对发布页提供的 SHA-256 校验值与 GitHub 构建来源证明（Build Provenance Attestation）。
- **系统要求**：Windows 10 / Windows 11 (x64)。安装包已包含离线校验的 Visual C++ 2015–2022 Redistributable (x64)。
- **安装**：运行安装程序（需要管理员权限以注册 32/64 位 TSF 组件），安装后按 `Win + Space` 切换至水杉输入法。
- **卸载**：通过 Windows **设置 → 应用 → 安装的应用** 标准卸载即可完整注销 32/64 位 TSF DLL 与服务组件。

## Privacy policy

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it. 详见 [PRIVACY.md](PRIVACY.md)。

## Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

- **Team roles (solo maintainer)**:
  - Committers and reviewers: [ambitiouskain](https://github.com/ambitiouskain)
  - Approvers: [ambitiouskain](https://github.com/ambitiouskain)
- **Privacy policy**: [PRIVACY.md](PRIVACY.md)
- **Full policy & build verification**: 完整签名范围、GitHub-hosted 构建流水线与当前申请状态见 [Code signing policy](docs/code-signing-policy.md)。

## 从源码构建

详见 [README_ZHJA_BUILD.md](README_ZHJA_BUILD.md) 与 [`.github/workflows/release.yml`](.github/workflows/release.yml)。

## License

GPL-3.0. See [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).
