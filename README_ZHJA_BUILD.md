# MSIME v0.11.1-zhja-lite Build Notes

This fork of [metasequoiaime/MSIME-Windows](https://github.com/metasequoiaime/MSIME-Windows) is branched from upstream's signed `v0.11.1` release (`dd018f79858314ed542a47c528608752b13bd261`) and keeps:

- Simplified Chinese Quanpin, word-lattice (`sc.lm`), local Google Pinyin sentence decoder, user frequency learning, and user dictionary.
- Offline Chinese-to-Japanese glosses (`localization/english.db`, 248,216 indexed SQLite rows, verified against `localization/lock.json`).
- Optional online Japanese fallback translation (disabled by default; Azure AI Translator or self-hosted OpenAI Chat Completions with DPAPI key protection).
- Lightweight resident footprint (WARP rendering, idle render-cache release, shared helpcode tables, hidden tray menu host until opened, focus-steal composition recovery, Microsoft accent-blue skin).
- Removed unused schemes and background services: Shuangpin, Wubi, Japanese Romaji, handwriting, emoji panel, built-in on-screen keyboard, clipboard history monitoring, voice input, AI assistants, neural reranking, and Google cloud candidates.

## Reproducible CI Releases (GitHub Actions)

All public releases are built from source on GitHub-hosted `windows-2025` runners via [`.github/workflows/release.yml`](.github/workflows/release.yml):

1. Stamps `version.txt` into `windows/src/IME/MetasequoiaIME.rc` and embeds matching `VERSIONINFO` (`ProductName = "Metasequoia IME zh-ja lite"`, `ProductVersion = "<version>.0"`) across all four Server executables, both TSF DLLs (x64 & Win32), and the Inno Setup installer.
2. Runs native CTest suites for TSF (x64 & Win32) and Server with locked dictionaries (`product-lock.json`) and verified offline zh-ja glossary (`localization/lock.json`).
3. Embeds `uiAccess="true"` into `MetasequoiaImeServer.exe`.
4. When SignPath Foundation signing is configured (`WINDOWS_SIGNING_PROVIDER=signpath`), submits payload binaries and installer to SignPath.io using [`installer/signpath/payload.xml`](installer/signpath/payload.xml) and [`installer/signpath/installer.xml`](installer/signpath/installer.xml).
5. Attaches a GitHub build provenance attestation and publishes the installer with SHA-256 checksums to GitHub Releases.

See [docs/code-signing-policy.md](docs/code-signing-policy.md) and [PRIVACY.md](PRIVACY.md) for signing and privacy policies.

## Local Development Build

1. Initialize submodules (`git submodule update --init --recursive`).
2. Configure and build `windows` (x64 & Win32 static vcpkg triplets) and `server` (x64 dynamic vcpkg triplet + static-md Boost).
3. Fetch pinned dictionaries (`python scripts/product_lock.py fetch-dictionaries --staging-root .`), build `sc.lm` (`./scripts/build-language-model.ps1`), and fetch the offline VC++ runtime (`./scripts/fetch-prerequisites.ps1`).
4. Embed the Server `uiAccess` manifest (`./scripts/ci/embed-server-manifest.ps1`), stage the package (`installer/Prepare-PackageFiles.ps1 -TargetVersion 0.11.1`), and compile with Inno Setup (`installer/Compile-Installer.ps1`).
