"""Check the production install order that protects user configuration."""

from pathlib import Path
import unittest
import re


SCRIPT = (Path(__file__).resolve().parents[1] / "msime_setup.iss").read_text(encoding="utf-8")


def function_body(name: str, kind: str = "function") -> str:
    start = re.search(rf"\b{kind} {name}(?:\(|;)", SCRIPT).start()
    return SCRIPT[start : SCRIPT.index("\nend;", start)]


class LiteInstallationTests(unittest.TestCase):
    def test_removed_cloud_candidate_choice_has_no_installer_entry(self):
        self.assertNotIn("inputtools.google.com", SCRIPT)
        self.assertNotIn("NetworkPage :=", SCRIPT)
        self.assertNotIn("ApplyNetworkChoiceToUserConfig;", SCRIPT)

    def test_migration_conflict_is_checked_before_stop_and_migration(self):
        prepare = function_body("PrepareToInstall")
        migrate = function_body("MigrateUserDataDir")

        self.assertLess(prepare.index("ConfigMigrationProblem("), prepare.index("StopImeProcesses;"))
        self.assertLess(migrate.index("ConfigMigrationProblem("), migrate.index("Log('Migrating user data"))
        self.assertIn("ConfigMigrationFailure(", migrate)
        self.assertIn("TranslationMigrationFailure(", migrate)

    def test_conflict_is_rejected_on_the_data_dir_page(self):
        self.assertIn("ConfigMigrationProblem(", function_body("NextButtonClick"))

    def test_cleanup_preserves_unknown_files_and_user_data(self):
        cleanup = function_body("CleanAppDataExceptUserFiles", "procedure")
        uninstall = function_body("RemoveDataDir", "procedure")
        self.assertNotIn("Exclusive or IsKnownAppDataItem", cleanup)
        self.assertIn("not IsPreservedAppDataItem", cleanup)
        self.assertIn("not IsPreservedAppDataItem", uninstall)
        self.assertNotIn("TryDeleteTree(Directory)", uninstall)
        self.assertIn("config.pre-lite.toml", SCRIPT)


if __name__ == "__main__":
    unittest.main()
