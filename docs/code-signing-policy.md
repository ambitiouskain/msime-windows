# Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

## Current status

This project is an open-source fork of [metasequoiaime/MSIME-Windows](https://github.com/metasequoiaime/MSIME-Windows) (GPL-3.0), branched directly from upstream's signed `v0.11.1` release (`dd018f79858314ed542a47c528608752b13bd261`) on `main`.

We are applying for the SignPath Foundation open-source code signing program. Until the application is approved and SignPath signing is enabled in GitHub Actions (`WINDOWS_SIGNING_PROVIDER=signpath`), GitHub Releases ship unsigned CI builds built exclusively on GitHub-hosted runners and carry GitHub build provenance attestations. Once approved, signed releases will be built and signed exclusively by the GitHub Actions workflow below, never on a developer workstation.

## Source repository and upstream relationship

- **Fork repository:** <https://github.com/ambitiouskain/msime-windows> (default and release branch: `zhja-lite`)
- **Upstream repository:** <https://github.com/metasequoiaime/MSIME-Windows> (publishes signed releases and is accepted into SignPath Foundation)
- **License:** GNU General Public License v3.0 ([LICENSE](../LICENSE))

All changes relative to upstream `v0.11.1` are publicly visible in the commit history on top of upstream commit `dd018f79858314ed542a47c528608752b13bd261`.

## What gets signed

Only binaries compiled from source in this repository are submitted for signing, and every signed binary carries consistent `ProductName` (`Metasequoia IME zh-ja lite`) and `ProductVersion` version-resource metadata verified by CI:

- Server & helper executables:
  - `server_exe/MetasequoiaImeServer.exe`
  - `server_exe/MetasequoiaImeWatchdog.exe`
  - `server_exe/MetasequoiaImeDictionaryReplay.exe`
  - `server_exe/MetasequoiaImeSettings.exe`
- TSF text service DLLs (Win32 and x64):
  - `tsf_dll/32/MetasequoiaImeTsf.dll`
  - `tsf_dll/64/MetasequoiaImeTsf.dll`
- Inno Setup installer:
  - `Output/MetasequoiaIME_Setup_v<version>.exe`

Third-party runtime libraries built via vcpkg (`libcurl.dll`, `sqlite3.dll`, `z.dll`, and the Microsoft Visual C++ redistributable) are shipped as built upstream and are **never** submitted for signing. The exact signing manifest is enforced by [`scripts/ci/signpath-files.ps1`](../scripts/ci/signpath-files.ps1) and matches [`installer/signpath/payload.xml`](../installer/signpath/payload.xml) and [`installer/signpath/installer.xml`](../installer/signpath/installer.xml).

## Team roles

This fork is maintained by a single maintainer:

| Role | Members | Responsibilities |
| --- | --- | --- |
| Authors / Committers | [ambitiouskain](https://github.com/ambitiouskain) | Develop and commit changes to the repository |
| Reviewers | [ambitiouskain](https://github.com/ambitiouskain) | Review all changes and external pull requests before merging into `zhja-lite` |
| Approvers | [ambitiouskain](https://github.com/ambitiouskain) | Manually review and approve every SignPath release signing request |

Multi-factor authentication (MFA) is enforced for GitHub and SignPath accounts.

## Build and release process

Every release is built and packaged transparently in [`.github/workflows/release.yml`](../.github/workflows/release.yml):

1. All build, test, packaging, and signing submission jobs run exclusively on **GitHub-hosted runners** (`windows-2025` / `ubuntu-24.04`). No self-hosted runners or local binaries are ever submitted to SignPath.
2. External inputs are strictly hash-verified before packaging:
   - The offline Chinese-to-Japanese glossary (`localization/english.db`) is verified against `localization/lock.json` (SHA-256 and row count).
   - Upstream Chinese dictionaries and the word-lattice language model are verified against `product-lock.json` and `language-model/lock.json`.
   - The offline VC++ redistributable is verified against `prerequisites/lock.json`.
3. Native CTest suites for TSF (x64 & Win32) and Server, plus binary metadata (`ProductName` / `ProductVersion`) and `uiAccess="true"` manifest checks, must pass before signing or packaging.
4. When `WINDOWS_SIGNING_PROVIDER=signpath` is enabled, the workflow submits two separate SignPath signing requests (`payload` and `installer`) using `signpath/github-action-submit-signing-request`, each requiring explicit manual approval by the Approver.
5. The workflow attaches a [GitHub build provenance attestation](https://docs.github.com/actions/security-for-github-actions/using-artifact-attestations) and publishes the installer with its SHA-256 checksum on the GitHub Release page.

## Privacy policy

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it. See [PRIVACY.md](../PRIVACY.md) for complete details on offline operation, optional user-configured online Japanese translation, local data storage, and uninstallation.

## Reporting a security or signing issue

To report a security issue or a binary that appears inconsistent with this policy, please see [SECURITY.md](../SECURITY.md).
