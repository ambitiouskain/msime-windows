# Privacy policy

**This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it.**

Metasequoia IME zh-ja lite converts keystrokes, composition text, candidates, and Chinese-to-Japanese glosses locally on your machine using the in-tree C++ engine and local SQLite databases stored under `%LOCALAPPDATA%\metasequoiaime\` (or the data directory selected during installation).

Every claim below can be verified directly against the source code and default configuration (`installer/default_config/config.default.toml`) in this repository.

## Offline by default

Unlike upstream Metasequoia IME, this lite fork **removes** Google cloud candidates, AI candidate assistants (DeepSeek / OpenAI / SiliconFlow / Groq / Jev), Tencent Cloud TMT, voice input, clipboard history monitoring, and neural reranking.

- Local Simplified Chinese Quanpin decoding, word-lattice sentence conversion, local Google Pinyin decoder, and user frequency learning run 100% offline.
- The shipped offline Chinese-to-Japanese glossary (`english.db`, 248,216 indexed entries) is queried read-only locally and never sends queries over the network.

## Optional network features (all off by default)

1. **Online Japanese fallback translation (`[translation] online_enabled = false`)**
   - Disabled by default. No network request is made unless **all** of the following are true:
     1. Candidate Japanese glosses are enabled;
     2. Online translation is explicitly enabled by the user in Settings;
     3. The user configures either Azure AI Translator credentials or a self-hosted OpenAI Chat Completions compatible endpoint; and
     4. The local offline Chinese-to-Japanese dictionary has no entry for that candidate word.
   - Only the single unglossed candidate word is sent to the endpoint you configured (never your full typing history or document content). The third-party or self-hosted endpoint's own privacy terms apply.
   - Results are cached locally in `zhja_online_cache.db`.
   - API keys entered by the user are encrypted on disk using **Windows DPAPI** (`server/src/config/credential_protection.cpp`) bound to the current Windows user account.

2. **Manual update check**
   - Only runs when explicitly triggered by the user from Settings → About. There is no background telemetry or automatic phone-home.

## No telemetry

There is no analytics, telemetry, crash reporting, or usage tracking sent off this machine. No third-party analytics SDK is linked.

## Local data & uninstallation

- Configuration (`config.toml`), learned user dictionary (`msime_user.db`), and optional online translation cache (`zhja_online_cache.db`) are stored under `%LOCALAPPDATA%\metasequoiaime\` (or your chosen data directory).
- Standard Windows uninstallation is provided via **Settings → Apps → Installed apps** (Inno Setup uninstaller), which cleanly unregisters both 32-bit and 64-bit TSF DLLs and removes installed binaries and scheduled tasks while keeping user backup/custom data guidance transparent.

## Security & privacy contact

Please report security or privacy issues via [SECURITY.md](SECURITY.md).
