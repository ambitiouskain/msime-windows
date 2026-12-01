# Metasequoia IME zh-ja lite for Windows

[中文 README](README.md) · [Releases](https://github.com/ambitiouskain/msime-windows/releases) · [Privacy policy](PRIVACY.md) · [Code signing policy](docs/code-signing-policy.md) · [Security](SECURITY.md)

[![Release](https://img.shields.io/github/v/release/ambitiouskain/msime-windows?include_prereleases&label=release)](https://github.com/ambitiouskain/msime-windows/releases)
[![License](https://img.shields.io/github/license/ambitiouskain/msime-windows)](LICENSE)
[![Build](https://img.shields.io/github/actions/workflow/status/ambitiouskain/msime-windows/release.yml?branch=zhja-lite&label=release%20workflow)](https://github.com/ambitiouskain/msime-windows/actions/workflows/release.yml)

**Metasequoia IME zh-ja lite** is a free and open-source (GPL-3.0) Windows 10/11 TSF input method fork of [metasequoiaime/MSIME-Windows](https://github.com/metasequoiaime/MSIME-Windows), branched from upstream's signed `v0.11.1` release (`dd018f79858314ed542a47c528608752b13bd261`).

## What it does

- **Offline by default & lightweight**: Removes Google cloud candidates, AI assistants, neural reranking, voice input, clipboard history monitoring, secondary panels, and unused input schemes to minimize memory and background thread usage.
- **Simplified Chinese Quanpin**: Local word-lattice (`sc.lm`) and local Google Pinyin sentence decoding, frequency learning, and user dictionary.
- **Offline Chinese-to-Japanese glosses**: Ships an indexed read-only SQLite glossary (248,216 entries) displaying Japanese glosses alongside Chinese candidates without loading the full table into memory.
- **Optional online Japanese fallback (off by default)**: Supports user-configured Azure AI Translator or self-hosted OpenAI Chat Completions endpoints when the local glossary misses; credentials are encrypted locally via Windows DPAPI.
- **TSF focus & UX improvements**: Preserves in-progress pinyin composition across focus steals, keeps the tray menu host hidden until opened, and includes Windows accent-blue Microsoft skin styling.

## Install and uninstall

- **Download**: Get the installer from [GitHub Releases](https://github.com/ambitiouskain/msime-windows/releases) and verify its published SHA-256 checksum and GitHub build provenance attestation.
- **Install**: Run the Inno Setup installer (requires Administrator privileges to register the x64 and x86 TSF DLLs) and switch input methods with `Win + Space`.
- **Uninstall**: Uninstall cleanly via Windows **Settings → Apps → Installed apps**.

## Privacy policy

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it. See [PRIVACY.md](PRIVACY.md) for details.

## Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

- **Team roles (solo maintainer)**:
  - Committers and reviewers: [ambitiouskain](https://github.com/ambitiouskain)
  - Approvers: [ambitiouskain](https://github.com/ambitiouskain)
- **Privacy policy**: [PRIVACY.md](PRIVACY.md)
- **Full policy & build verification**: See [docs/code-signing-policy.md](docs/code-signing-policy.md) for signed artifacts, build reproducibility, and current application status.

## License

GPL-3.0. See [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).
