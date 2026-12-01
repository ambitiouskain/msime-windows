#include "ipc/lost_composition_guard.h"
#include "tests/includes/test_framework.h"

TEST_CASE(lost_composition_returns_to_its_owner_on_exact_match)
{
    FanyImeIpc::LostCompositionGuard guard;
    guard.remember(7, "bir");
    REQUIRE(guard.take_for_key(7, "", false, "bir", false) == "bir");
    // Taken once: a second empty-session key does not bring it back.
    REQUIRE(guard.take_for_key(7, "", false, "bir", false).empty());
}

TEST_CASE(lost_composition_is_not_restored_on_mismatch_or_live_session)
{
    FanyImeIpc::LostCompositionGuard guard;
    guard.remember(7, "bir");
    // Another client's key leaves the owner's memory alone.
    REQUIRE(guard.take_for_key(9, "", false, "bir", false).empty());
    // The owner's spelling moved on (host ended the composition, new one started).
    REQUIRE(guard.take_for_key(7, "", false, "ni", false).empty());
    // ...and that key discarded the memory.
    REQUIRE(guard.take_for_key(7, "", false, "bir", false).empty());

    guard.remember(7, "bir");
    // A session that still has input is never overwritten.
    REQUIRE(guard.take_for_key(7, "b", false, "bir", false).empty());
    REQUIRE(guard.take_for_key(7, "", false, "bir", false).empty());

    guard.remember(7, "bir");
    // The creating-word state keeps an empty raw on purpose.
    REQUIRE(guard.take_for_key(7, "", true, "bir", false).empty());
}

TEST_CASE(lost_composition_resume_request_rebuilds_without_memory)
{
    FanyImeIpc::LostCompositionGuard guard;
    REQUIRE(guard.take_for_key(7, "", false, "nihao", true) == "nihao");
    // Resume still never overwrites a live session or accepts special-mode input.
    REQUIRE(guard.take_for_key(7, "ni", false, "nihao", true).empty());
    REQUIRE(guard.take_for_key(7, "", false, "Uabc", true).empty());
}

TEST_CASE(lost_composition_accepts_plain_pinyin_only)
{
    REQUIRE(FanyImeIpc::LostCompositionGuard::IsRestorableRaw("xi'an"));
    REQUIRE(!FanyImeIpc::LostCompositionGuard::IsRestorableRaw(""));
    REQUIRE(!FanyImeIpc::LostCompositionGuard::IsRestorableRaw("'a"));
    REQUIRE(!FanyImeIpc::LostCompositionGuard::IsRestorableRaw("Rni"));
    REQUIRE(!FanyImeIpc::LostCompositionGuard::IsRestorableRaw("ni`a"));
    FanyImeIpc::LostCompositionGuard guard;
    guard.remember(7, "U12");
    REQUIRE(guard.take_for_key(7, "", false, "U12", false).empty());
}
