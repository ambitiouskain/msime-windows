"""Check that offline prerequisites run before product installation changes."""
from pathlib import Path
import unittest

SCRIPT = (Path(__file__).resolve().parents[1] / 'msime_setup.iss').read_text(encoding='utf-8')


def body(name):
    start = SCRIPT.index(f'function {name}(')
    return SCRIPT[start:SCRIPT.index('\nend;', start)]


class VCRuntimeTests(unittest.TestCase):
    def test_runtime_minimum_matches_the_msvc_toolchain(self):
        self.assertIn('VCRuntimeMinMinor = 44;', SCRIPT)
        self.assertIn('VCRuntimeVersionSatisfiesMinimum(Installed, Major, Minor)', body('VCRuntimeInstalledInView'))

    def test_redist_is_bundled_for_temporary_extraction(self):
        files = SCRIPT[SCRIPT.index('[Files]'):SCRIPT.index('[Icons]')]
        self.assertIn('Source: "{#MySourceRoot}\\prerequisites\\vc_redist.x64.exe"; Flags: dontcopy', files)

    def test_runtime_is_installed_before_product_mutation(self):
        prepare = body('PrepareToInstall')
        self.assertLess(prepare.index('ConfigMigrationProblem('), prepare.index('EnsureVCRuntime('))
        self.assertLess(prepare.index('EnsureVCRuntime('), prepare.index('StopImeProcesses;'))

    def test_only_missing_runtime_is_run_offline_and_checked_afterwards(self):
        ensure = body('EnsureVCRuntime')
        self.assertLess(ensure.index('if VCRuntimeIsInstalled'), ensure.index('ExtractTemporaryFile('))
        self.assertIn("'/install /quiet /norestart'", ensure)
        self.assertIn('ewWaitUntilTerminated', ensure)
        self.assertIn('VCRuntimeInstallProblem(Launched, ExitCode, VCRuntimeIsInstalled, NeedsRestart)', ensure)
        self.assertNotIn('OpenDownloadPage', SCRIPT)


if __name__ == '__main__':
    unittest.main()
