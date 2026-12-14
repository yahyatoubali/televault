// test_index_isolation — the §2 index-isolation invariant suite
// (QA test-plan §5; deliverable of F-13a, running on the FakeTransport).
//
// Invariant: the pinned message is exclusively the primary VaultIndex;
// snapshots live in a separate tree tracked by snapshot_index_msg_id; no
// snapshot operation may overwrite, edit, re-pin, or be mistaken for the
// vault index — and symmetrically for vault operations.
//
// Gate composition (QA §5.5 as amended): ISO-01…06, ISO-08, ISO-09, ISO-10,
// and — since F-21 landed — the Iso07* pair at 100%: the vault-direction
// case now asserts the dual-shape REJECTION on all three acceptance
// paths (pinned deserialize, sync merge, recovery scan), the
// snapshot-direction case asserts the strict rejection that always
// held, and the F21Predicate* cases pin the compatibility boundary
// (typeless messages — the shape this tree's own writer produces —
// keep loading). Since F-27 landed, the Iso09Remove case is also
// inverted and in the gate (Iso09RemoveStaysRemovedAfterSave plus
// the F27* cases): this suite now runs with NO filter exclusions.

#include "fake_transport.hpp"

#include "backup/engine.hpp"
#include "chunker/hash.hpp"
#include "core/index.hpp"
#include "core/vault.hpp"
#include "models/file_metadata.hpp"
#include "models/snapshot.hpp"
#include "models/vault_index.hpp"
#include "util/config.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;
using namespace tv;
using tv::test::FakeTransport;

static constexpr int64_t CHAT = -1001234567890LL;
static constexpr int64_t VAULT_MSG = 100;
static constexpr int64_t SNAP_MSG = 300;

// ── Config isolation: point XDG at a scratch root before ConfigManager's
// singleton is first constructed (it resolves its paths once, at startup).
struct IsoEnvironment : ::testing::Environment {
    fs::path root;
    void SetUp() override {
        root = fs::temp_directory_path() / "televault_iso_env";
        fs::remove_all(root);
        fs::create_directories(root / "config");
        fs::create_directories(root / "data");
        setenv("XDG_CONFIG_HOME", (root / "config").c_str(), 1);
        setenv("XDG_DATA_HOME", (root / "data").c_str(), 1);
        setenv("HOME", root.c_str(), 1);
    }
};
static bool iso_env_registered = [] {
    ::testing::AddGlobalTestEnvironment(new IsoEnvironment);
    return true;
}();

class IndexIsolation : public ::testing::Test {
protected:
    fs::path dir;
    std::unique_ptr<FakeTransport> fake;
    std::string vault_bytes; // msg 100's exact seeded text
    std::string snap_bytes;  // msg 300's exact seeded text

    static std::string dump_vault_index() {
        VaultIndex idx;
        idx.version = 1;
        idx.files = {{"fileA", 201}, {"fileB", 202}};
        return nlohmann::json(idx).dump();
    }
    static std::string dump_snapshot_index() {
        SnapshotIndex idx;
        idx.version = 2;
        idx.snapshots = {{"snap1", 301}};
        return nlohmann::json(idx).dump();
    }
    static std::string dump_metadata(const std::string& id, const std::string& name,
                                     const std::string& hash = "") {
        FileMetadata m;
        m.id = id;
        m.name = name;
        m.size = 5;
        m.hash = hash.empty() ? "hash-" + id : hash;
        return nlohmann::json(m).dump();
    }
    static std::string dump_snapshot() {
        Snapshot s;
        s.id = "snap1";
        s.name = "snap-one";
        return nlohmann::json(s).dump();
    }

    void seed_fixture() {
        fake->seed_message(VAULT_MSG, dump_vault_index());
        // F-14b alignment: the incremental-create cases back up a
        // local a.txt whose content is "hello". Under the
        // hash-based unchanged rule, the seeded entry only counts
        // as already-backed-up if its recorded hash is the real
        // Blake3 of that content — a placeholder hash can no
        // longer prove "unchanged" (that was the name-only era's
        // assumption, and it is what F-14b removed).
        const std::string hello = "hello";
        fake->seed_message(201, dump_metadata("fileA", "a.txt",
            tv::hash_data(std::span<const uint8_t>(
                reinterpret_cast<const uint8_t*>(hello.data()), hello.size()))));
        fake->seed_message(202, dump_metadata("fileB", "b.txt"));
        fake->seed_message(SNAP_MSG, dump_snapshot_index());
        fake->seed_message(301, dump_snapshot());
        fake->seed_pinned(VAULT_MSG);
        vault_bytes = fake->find(VAULT_MSG)->text;
        snap_bytes = fake->find(SNAP_MSG)->text;

        Config cfg;
        cfg.channel_id = CHAT;
        cfg.index_msg_id = VAULT_MSG;
        cfg.snapshot_index_msg_id = SNAP_MSG;
        ConfigManager::instance().set(cfg);
        ConfigManager::instance().save();
    }

    void SetUp() override {
        dir = fs::temp_directory_path() /
              ("tv_iso_" + std::to_string(::getpid()) + "_" +
               ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::create_directories(dir);
        fake = std::make_unique<FakeTransport>(dir / "files");
        seed_fixture();
    }
    void TearDown() override { fs::remove_all(dir); }

    // ── Shared assertions ───────────────────────────────────────────────
    void expect_vault_index_untouched() const {
        auto* m = fake->find(VAULT_MSG);
        ASSERT_NE(m, nullptr);
        EXPECT_EQ(m->text, vault_bytes) << "vault index message bytes changed";
        EXPECT_EQ(fake->pinned_id, VAULT_MSG);
        for (const auto& c : fake->calls) {
            EXPECT_FALSE(c.op == "edit_message" && c.msg_id == VAULT_MSG)
                << "an edit targeted the vault index";
            EXPECT_NE(c.op, "pin_message") << "a pin call was made";
        }
        EXPECT_EQ(ConfigManager::instance().get().index_msg_id, VAULT_MSG);
    }
    void expect_snapshot_index_untouched() const {
        auto* m = fake->find(SNAP_MSG);
        ASSERT_NE(m, nullptr);
        EXPECT_EQ(m->text, snap_bytes) << "snapshot index message bytes changed";
        EXPECT_EQ(ConfigManager::instance().get().snapshot_index_msg_id, SNAP_MSG);
        for (const auto& c : fake->calls) {
            EXPECT_FALSE(c.msg_id == SNAP_MSG && c.op != "get_message" &&
                         c.op != "get_chat_history")
                << "call " << c.op << " targeted the snapshot index";
        }
    }
    std::string write_source_file(const std::string& name, const std::string& content) {
        auto src = dir / "src";
        fs::create_directories(src);
        auto p = src / name;
        std::ofstream(p, std::ios::binary) << content;
        return p.string();
    }
    static bool log_has_op_on(const FakeTransport& f, const char* op, int64_t msg_id) {
        for (const auto& c : f.calls)
            if (c.op == op && c.msg_id == msg_id) return true;
        return false;
    }
};

// ── ISO-01: backup create does not touch the vault index ────────────────
// The create runs incrementally over a file already in the vault, so the
// snapshot machinery is exercised end-to-end (list, reference, snapshot
// message, snapshot-index save) with no vault push in the path — a push
// legitimately rewrites the vault index through the vault's own save path
// and is not a snapshot operation. (Interpretation recorded for QA in the
// F-13a evidence pack.)
TEST_F(IndexIsolation, Iso01BackupCreateDoesNotTouchVaultIndex) {
    TeleVault vault(*fake);
    ASSERT_TRUE(vault.initialize(CHAT, false));
    BackupEngine engine(vault, *fake);
    auto src = write_source_file("a.txt", "hello");
    fake->clear_log();
    ASSERT_TRUE(engine.create_snapshot("iso1", {src}, "pw", /*incremental=*/true));
    expect_vault_index_untouched();
    // Anti-vacuity: the snapshot side really did work.
    auto snaps = engine.list_snapshots();
    EXPECT_EQ(snaps.size(), 2u); // snap1 + the new one
}

// ── ISO-01 extension (S-3 condition, Final Check): ISO-01's create
// runs over a SEEDED vault entry. This companion case covers the
// interplay the seed cannot: the file arrives via a real
// TeleVault::push over the fake first, and only then does snapshot
// create run against it. The push legitimately rewrites the vault
// index through the vault's own save path; the invariant is that
// the snapshot create AFTER it does not. Runs on a seam+F-8
// composed state (the push uses the configured chunk size).
TEST_F(IndexIsolation, Iso01PushInterplaySnapshotOverPushedFiles) {
    TeleVault vault(*fake);
    ASSERT_TRUE(vault.initialize(CHAT, false));
    BackupEngine engine(vault, *fake);

    // 1. The file arrives via push over the fake.
    auto src = write_source_file("pushed.txt", "pushed-via-fake");
    VaultOptions vopts;
    vopts.password = "pw";
    ASSERT_TRUE(vault.push(src, vopts));
    // Anti-vacuity: the push must land in the vault index. The files
    // map is keyed by file id (not name), so find the new entry and
    // check its metadata message carries the pushed file's name.
    auto files_after = nlohmann::json::parse(fake->find(VAULT_MSG)->text)["files"];
    ASSERT_EQ(files_after.size(), 3u) << "anti-vacuity: seeded pair + the pushed file";
    std::string pushed_id;
    for (auto& [k, v] : files_after.items())
        if (k != "fileA" && k != "fileB") pushed_id = k;
    ASSERT_FALSE(pushed_id.empty());
    auto* meta_msg = fake->find(files_after[pushed_id].get<int64_t>());
    ASSERT_NE(meta_msg, nullptr);
    EXPECT_NE(meta_msg->text.find("pushed.txt"), std::string::npos)
        << "anti-vacuity: the new index entry's metadata names pushed.txt";

    // 2. Snapshot create (incremental, name-matched to the pushed
    // entry) must not touch the vault index from here on.
    vault_bytes = fake->find(VAULT_MSG)->text;
    fake->clear_log();
    ASSERT_TRUE(engine.create_snapshot("iso1push", {src}, "pw", /*incremental=*/true));
    expect_vault_index_untouched();
    // Anti-vacuity: the snapshot side really did work.
    auto snaps = engine.list_snapshots();
    EXPECT_EQ(snaps.size(), 2u);  // snap1 + the new one
}

// ── ISO-02: backup list/restore/delete/prune do not touch it ────────────
TEST_F(IndexIsolation, Iso02ListDoesNotTouchVaultIndex) {
    TeleVault vault(*fake);
    BackupEngine engine(vault, *fake);
    fake->clear_log();
    auto snaps = engine.list_snapshots();
    ASSERT_EQ(snaps.size(), 1u);
    EXPECT_EQ(snaps[0].id, "snap1");
    expect_vault_index_untouched();
}

TEST_F(IndexIsolation, Iso02RestoreDoesNotTouchVaultIndex) {
    TeleVault vault(*fake);
    BackupEngine engine(vault, *fake);
    fake->clear_log();
    auto out = (dir / "restore_out").string();
    EXPECT_TRUE(engine.restore_snapshot("snap1", out, "pw"));
    expect_vault_index_untouched();
}

TEST_F(IndexIsolation, Iso02DeleteDoesNotTouchVaultIndex) {
    TeleVault vault(*fake);
    BackupEngine engine(vault, *fake);
    fake->clear_log();
    ASSERT_TRUE(engine.delete_snapshot("snap1"));
    expect_vault_index_untouched();
    // The snapshot index itself changed as the op defines: snap1 is gone.
    EXPECT_TRUE(engine.list_snapshots().empty());
    EXPECT_EQ(fake->find(301), nullptr);
}

TEST_F(IndexIsolation, Iso02PruneDoesNotTouchVaultIndex) {
    TeleVault vault(*fake);
    BackupEngine engine(vault, *fake);
    RetentionPolicy keep_everything;
    keep_everything.daily = 36500;
    keep_everything.weekly = 5200;
    keep_everything.monthly = 1200;
    fake->clear_log();
    ASSERT_TRUE(engine.prune_snapshots(keep_everything));
    expect_vault_index_untouched();
    EXPECT_EQ(engine.list_snapshots().size(), 1u);
}

// ── ISO-03: vault save does not touch the snapshot index ────────────────
TEST_F(IndexIsolation, Iso03VaultSaveDoesNotTouchSnapshotIndex) {
    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    mgr.add_file("fileC", 999);
    fake->clear_log();
    ASSERT_TRUE(mgr.save(CHAT));
    expect_snapshot_index_untouched();
    // Anti-vacuity: the vault edit DID land on msg 100.
    auto j = nlohmann::json::parse(fake->find(VAULT_MSG)->text);
    EXPECT_TRUE(j["files"].contains("fileC"));
}

// ── ISO-04: vault load ignores the snapshot index ───────────────────────
TEST_F(IndexIsolation, Iso04VaultLoadIgnoresSnapshotIndex) {
    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    const auto& files = mgr.index().files;
    ASSERT_EQ(files.size(), 2u);
    EXPECT_EQ(files.at("fileA"), 201);
    EXPECT_EQ(files.at("fileB"), 202);
    EXPECT_EQ(mgr.index_message_id(), VAULT_MSG);
}

// ── ISO-05: snapshot load ignores the vault index ───────────────────────
TEST_F(IndexIsolation, Iso05SnapshotLoadIgnoresVaultIndex) {
    // Zero the config pointer: discovery must find msg 300 by its exact
    // type and must never adopt the vault index (msg 100).
    auto cfg = ConfigManager::instance().get();
    cfg.snapshot_index_msg_id = 0;
    ConfigManager::instance().set(cfg);
    ConfigManager::instance().save();

    TeleVault vault(*fake);
    BackupEngine engine(vault, *fake);
    auto snaps = engine.list_snapshots();
    ASSERT_EQ(snaps.size(), 1u);
    EXPECT_EQ(snaps[0].id, "snap1");
    // Discovery wrote back the SNAPSHOT index's id, not the vault's.
    EXPECT_EQ(ConfigManager::instance().get().snapshot_index_msg_id, SNAP_MSG);
}

// ── ISO-06: discovery with a missing config pointer (vault side) ───────
TEST_F(IndexIsolation, Iso06DiscoveryWithMissingConfigPointer) {
    auto cfg = ConfigManager::instance().get();
    cfg.index_msg_id = 0;
    ConfigManager::instance().set(cfg);
    ConfigManager::instance().save();
    fake->pinned_id = 0; // pinned message removed

    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    // The recovery scan finds the vault index in history — never msg 300.
    EXPECT_EQ(mgr.index_message_id(), VAULT_MSG);
    const auto& files = mgr.index().files;
    EXPECT_EQ(files.size(), 2u);
    EXPECT_TRUE(files.contains("fileA"));
    EXPECT_TRUE(files.contains("fileB"));
}

// ── ISO-07 (IN THE GATE since F-21) ─────────────────────────────────────
// Vault direction: a message declaring type "snapshot_index" while
// carrying files+version must be rejected on every acceptance path.
// This case drives the sync-merge path (the crafted message is the
// newest in the recent window; load() runs sync_internal over it).
TEST_F(IndexIsolation, Iso07VaultDirectionDualShapeRejected) {
    fake->seed_message(400, R"({"type":"snapshot_index","version":2,"files":{"evil":999},"snapshots":{"snap1":301}})");
    auto cfg = ConfigManager::instance().get();
    cfg.index_msg_id = 0;
    ConfigManager::instance().set(cfg);
    ConfigManager::instance().save();
    fake->pinned_id = 0;

    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    // F-21: the dual-shape message is NOT adopted; the scan moves
    // past it and resolves the real vault index.
    EXPECT_FALSE(mgr.index().files.contains("evil"));
    EXPECT_TRUE(mgr.index().files.contains("fileA"));
    EXPECT_TRUE(mgr.index().files.contains("fileB"));
    EXPECT_EQ(mgr.index_message_id(), VAULT_MSG);
}

// F-21 path case — deserialize via the pinned message: the crafted
// message IS the pinned one; load()'s step 1 must reject it and the
// real index must win via the later steps.
TEST_F(IndexIsolation, F21PredicatePinnedDualShapeRejected) {
    fake->seed_message(400, R"({"type":"snapshot_index","version":2,"files":{"evil":999},"snapshots":{"snap1":301}})");
    auto cfg = ConfigManager::instance().get();
    cfg.index_msg_id = 0;
    ConfigManager::instance().set(cfg);
    ConfigManager::instance().save();
    fake->pinned_id = 400;

    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    EXPECT_FALSE(mgr.index().files.contains("evil"));
    EXPECT_TRUE(mgr.index().files.contains("fileA"));
    EXPECT_EQ(mgr.index_message_id(), VAULT_MSG);
}

// F-21 path case — the recovery scan (load step 4): the crafted
// message is buried under 60 fillers, outside sync_internal's
// recent-50 window, so only the full-history scan can reach it;
// the scan must skip it and adopt the real index.
TEST_F(IndexIsolation, F21PredicateRecoveryScanDualShapeRejected) {
    fake->seed_message(400, R"({"type":"snapshot_index","version":2,"files":{"evil":999},"snapshots":{"snap1":301}})");
    for (int i = 0; i < 60; ++i) {
        fake->seed_message(500 + i, "filler message " + std::to_string(i));
    }
    auto cfg = ConfigManager::instance().get();
    cfg.index_msg_id = 0;
    ConfigManager::instance().set(cfg);
    ConfigManager::instance().save();
    fake->pinned_id = 0;

    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    EXPECT_FALSE(mgr.index().files.contains("evil"));
    EXPECT_TRUE(mgr.index().files.contains("fileA"));
    EXPECT_TRUE(mgr.index().files.contains("fileB"));
    EXPECT_EQ(mgr.index_message_id(), VAULT_MSG);
}

// F-21 compatibility — a TYPELESS files+version message still
// loads on shape. This is the production population, not just
// legacy: this tree's VaultIndex serialisation writes no type
// field at all (models/vault_index.hpp to_json).
TEST_F(IndexIsolation, F21PredicateTypelessLegacyStillAccepted) {
    fake->seed_message(400, R"({"version":1,"files":{"legacy":222}})");
    auto cfg = ConfigManager::instance().get();
    cfg.index_msg_id = 0;
    ConfigManager::instance().set(cfg);
    ConfigManager::instance().save();
    fake->pinned_id = 400;

    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    EXPECT_TRUE(mgr.index().files.contains("legacy"));
    EXPECT_EQ(mgr.index_message_id(), 400);
}

// F-21 compatibility — a message typed "vault_index" with no
// files/version still passes clause 1 (type precedence only
// rejects a PRESENT, conflicting type).
TEST_F(IndexIsolation, F21PredicateTypedWithoutFilesAccepted) {
    fake->seed_message(400, R"({"type":"vault_index","version":7})");
    auto cfg = ConfigManager::instance().get();
    cfg.index_msg_id = 0;
    ConfigManager::instance().set(cfg);
    ConfigManager::instance().save();
    fake->pinned_id = 400;

    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    EXPECT_EQ(mgr.index().version, 7);
    EXPECT_EQ(mgr.index_message_id(), 400);
}

// Snapshot direction: BackupEngine::load_index accepts only the exact
// type "snapshot_index", so the symmetric craft is already rejected.
// Expected to PASS before and after F-21.
TEST_F(IndexIsolation, Iso07SnapshotDirectionDualShapeRejected) {
    fake->seed_message(401, R"({"type":"vault_index","snapshots":{"evilSnap":999}})");
    auto cfg = ConfigManager::instance().get();
    cfg.snapshot_index_msg_id = 0;
    ConfigManager::instance().set(cfg);
    ConfigManager::instance().save();

    TeleVault vault(*fake);
    BackupEngine engine(vault, *fake);
    auto snaps = engine.list_snapshots();
    ASSERT_EQ(snaps.size(), 1u);
    EXPECT_EQ(snaps[0].id, "snap1");
    EXPECT_EQ(ConfigManager::instance().get().snapshot_index_msg_id, SNAP_MSG);
}

// ── ISO-08: history-window pressure ─────────────────────────────────────
// 60 filler messages after both indexes push the snapshot index outside
// the last-50 scan window; both sides still resolve their own index via
// their pointers, and neither adopts the other's messages.
TEST_F(IndexIsolation, Iso08HistoryWindowPressure) {
    for (int i = 0; i < 60; ++i) {
        fake->seed_message(1000 + i, "filler message " + std::to_string(i));
    }
    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    EXPECT_EQ(mgr.index_message_id(), VAULT_MSG);
    EXPECT_TRUE(mgr.index().files.contains("fileA"));
    EXPECT_TRUE(mgr.index().files.contains("fileB"));

    TeleVault vault(*fake);
    BackupEngine engine(vault, *fake);
    auto snaps = engine.list_snapshots();
    ASSERT_EQ(snaps.size(), 1u);
    EXPECT_EQ(snaps[0].id, "snap1");
}

// ── ISO-09: interleaved operations ──────────────────────────────────────
TEST_F(IndexIsolation, Iso09InterleavedOperations) {
    TeleVault vault(*fake);
    ASSERT_TRUE(vault.initialize(CHAT, false));
    BackupEngine engine(vault, *fake);
    auto src = write_source_file("a.txt", "hello");

    // 1. backup create (incremental, as ISO-01)
    fake->clear_log();
    ASSERT_TRUE(engine.create_snapshot("iso9", {src}, "pw", /*incremental=*/true));
    expect_vault_index_untouched();
    std::string snap_after_create = fake->find(SNAP_MSG)->text;
    std::string created_id;
    for (auto& s : engine.list_snapshots())
        if (s.id != "snap1") created_id = s.id;
    ASSERT_FALSE(created_id.empty());

    // 2. vault add_file + save
    {
        IndexManager mgr(*fake);
        ASSERT_TRUE(mgr.load(CHAT));
        mgr.add_file("fileC", 999);
        ASSERT_TRUE(mgr.save(CHAT));
    }
    EXPECT_EQ(fake->find(SNAP_MSG)->text, snap_after_create);
    EXPECT_TRUE(nlohmann::json::parse(fake->find(VAULT_MSG)->text)["files"].contains("fileC"));

    // 3. backup prune (keep everything)
    // F-14a alignment: this step used to express "keep everything"
    // by setting the alias fields (daily/weekly/monthly) to huge
    // values. Retention now reads keep_* only — the aliases are
    // deprecated-for-read, so that construction silently became
    // the default {7,4,6} policy and pruned snap1 (same-day
    // bucket, not the newest). keep_all is the correct post-F-14
    // way to say "keep everything".
    RetentionPolicy keep_everything;
    keep_everything.keep_all = true;
    std::string vault_after_save = fake->find(VAULT_MSG)->text;
    ASSERT_TRUE(engine.prune_snapshots(keep_everything));
    EXPECT_EQ(fake->find(VAULT_MSG)->text, vault_after_save);
    EXPECT_EQ(fake->find(SNAP_MSG)->text, snap_after_create);

    // 4. backup delete of the created snapshot
    ASSERT_TRUE(engine.delete_snapshot(created_id));
    auto remaining = engine.list_snapshots();
    ASSERT_EQ(remaining.size(), 1u);
    EXPECT_EQ(remaining[0].id, "snap1");

    // Final state: both indexes load cleanly in fresh managers; the
    // vault side still holds exactly the fixture pair plus fileC.
    // (Removal across save is asserted by the F-27 cases below.)
    IndexManager fresh_mgr(*fake);
    ASSERT_TRUE(fresh_mgr.load(CHAT));
    EXPECT_EQ(fresh_mgr.index().files.size(), 3u);
    EXPECT_TRUE(fresh_mgr.index().files.contains("fileC"));
}

// ── ISO-09b / F-27 (IN THE GATE): removal survives save() ─────────────
// IndexManager::save() syncs first, and the union merge used to
// re-adopt the removed entry from the not-yet-edited remote index.
// F-27 makes deletion a mergeable fact: remove_file records a
// durable tombstone in the index itself, and the merge honours it.
TEST_F(IndexIsolation, Iso09RemoveStaysRemovedAfterSave) {
    {
        IndexManager mgr(*fake);
        ASSERT_TRUE(mgr.load(CHAT));
        mgr.add_file("fileC", 999);
        ASSERT_TRUE(mgr.save(CHAT));
    }
    {
        IndexManager mgr(*fake);
        ASSERT_TRUE(mgr.load(CHAT));
        mgr.remove_file("fileC");
        ASSERT_TRUE(mgr.save(CHAT));
    }
    auto written = nlohmann::json::parse(fake->find(VAULT_MSG)->text);
    EXPECT_EQ(written["files"].size(), 2u);
    EXPECT_FALSE(written["files"].contains("fileC"));
    // The deletion is carried in the index as a tombstone.
    ASSERT_TRUE(written.contains("removed"));
    EXPECT_TRUE(written["removed"].contains("fileC"));
}

// F-27 vector 2 — the remove_index_entry shape: the fid's
// FileMetadata message stays on the channel by design; sync's
// discovery must not resurrect the removed entry from it.
TEST_F(IndexIsolation, F27RemoveIndexEntryShapeNotRediscovered) {
    fake->seed_message(999, R"({"id":"fileC","name":"c.txt","chunks":[]})");
    {
        IndexManager mgr(*fake);
        ASSERT_TRUE(mgr.load(CHAT));
        ASSERT_TRUE(mgr.index().files.contains("fileC")) << "setup: discovery should have found fileC";
        mgr.remove_file("fileC");
        ASSERT_TRUE(mgr.save(CHAT));
    }
    auto written = nlohmann::json::parse(fake->find(VAULT_MSG)->text);
    EXPECT_FALSE(written["files"].contains("fileC"));
    IndexManager fresh(*fake);
    ASSERT_TRUE(fresh.load(CHAT));
    EXPECT_FALSE(fresh.index().files.contains("fileC"));
    EXPECT_TRUE(fresh.index().files.contains("fileA"));
}

// F-27 decisive case — a second machine holding the entry cannot
// resurrect it by saving: its pre-sync adopts the tombstone and
// drops the entry from its own write. (The session-only
// alternative fails this by construction.)
TEST_F(IndexIsolation, F27SecondMachineCannotResurrect) {
    {
        IndexManager mgr(*fake);
        ASSERT_TRUE(mgr.load(CHAT));
        mgr.add_file("fileC", 999);
        ASSERT_TRUE(mgr.save(CHAT));
    }
    IndexManager a(*fake), b(*fake);
    ASSERT_TRUE(a.load(CHAT));
    ASSERT_TRUE(b.load(CHAT));
    ASSERT_TRUE(b.index().files.contains("fileC"));
    a.remove_file("fileC");
    ASSERT_TRUE(a.save(CHAT));
    ASSERT_TRUE(b.save(CHAT));
    auto written = nlohmann::json::parse(fake->find(VAULT_MSG)->text);
    EXPECT_EQ(written["files"].size(), 2u);
    EXPECT_FALSE(written["files"].contains("fileC"));
    EXPECT_FALSE(b.index().files.contains("fileC"));
}

// F-27 re-add, newer writer: the manager HOLDS the tombstone
// when a remote index whose version is NEWER than the tombstone
// carries the fid again — the merge accepts the entry and drops
// the tombstone (rule b, accept branch).
TEST_F(IndexIsolation, F27ReAddByNewerWriterAccepted) {
    int64_t tombstone_version = 0;
    {
        IndexManager mgr(*fake);
        ASSERT_TRUE(mgr.load(CHAT));
        mgr.add_file("fileC", 999);
        ASSERT_TRUE(mgr.save(CHAT));
    }
    {
        IndexManager mgr(*fake);
        ASSERT_TRUE(mgr.load(CHAT));
        mgr.remove_file("fileC");
        ASSERT_TRUE(mgr.save(CHAT));
    }
    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    ASSERT_TRUE(mgr.index().removed.contains("fileC"));
    tombstone_version = mgr.index().removed.at("fileC");
    // A newer writer re-adds fileC (its index post-dates the
    // deletion and carries no tombstone).
    auto crafted = nlohmann::json::parse(fake->find(VAULT_MSG)->text);
    crafted["version"] = tombstone_version + 5;
    crafted["files"]["fileC"] = 999;
    crafted.erase("removed");
    fake->messages.at(VAULT_MSG).text = crafted.dump();

    ASSERT_TRUE(mgr.sync(CHAT));
    EXPECT_TRUE(mgr.index().files.contains("fileC"));
    EXPECT_FALSE(mgr.index().removed.contains("fileC"));
}

// F-27 stale remote: a remote index OLDER than the tombstone
// still carrying the fid (a stale writer's state surfacing as
// the newest candidate) — the merge skips the entry (rule b,
// skip branch) and keeps the tombstone.
TEST_F(IndexIsolation, F27StaleRemoteCannotResurrect) {
    {
        IndexManager mgr(*fake);
        ASSERT_TRUE(mgr.load(CHAT));
        mgr.add_file("fileC", 999);
        ASSERT_TRUE(mgr.save(CHAT));
    }
    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    mgr.remove_file("fileC");
    ASSERT_TRUE(mgr.save(CHAT));
    ASSERT_TRUE(mgr.index().removed.contains("fileC"));
    // The channel's index reverts to the pre-removal content
    // (older version, fid present, no tombstone).
    auto crafted = nlohmann::json::parse(fake->find(VAULT_MSG)->text);
    crafted["version"] = mgr.index().removed.at("fileC") - 1;
    crafted["files"]["fileC"] = 999;
    crafted.erase("removed");
    fake->messages.at(VAULT_MSG).text = crafted.dump();

    mgr.sync(CHAT);  // merges nothing — the stale entry is skipped
    EXPECT_FALSE(mgr.index().files.contains("fileC"));
    EXPECT_TRUE(mgr.index().removed.contains("fileC"));
}

// F-27 re-add, local: add_file after a removal clears the
// tombstone, and the re-added entry is what the next save writes.
TEST_F(IndexIsolation, F27AddFileClearsTombstone) {
    {
        IndexManager mgr(*fake);
        ASSERT_TRUE(mgr.load(CHAT));
        mgr.add_file("fileC", 999);
        ASSERT_TRUE(mgr.save(CHAT));
    }
    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    mgr.remove_file("fileC");
    ASSERT_TRUE(mgr.save(CHAT));
    mgr.add_file("fileC", 555);
    ASSERT_TRUE(mgr.save(CHAT));
    auto written = nlohmann::json::parse(fake->find(VAULT_MSG)->text);
    EXPECT_TRUE(written["files"].contains("fileC"));
    EXPECT_EQ(written["files"]["fileC"].get<int64_t>(), 555);
    if (written.contains("removed")) {
        EXPECT_FALSE(written["removed"].contains("fileC"));
    }
}

// ── ISO-10: pin discipline ──────────────────────────────────────────────
// Across a mixed operation sequence, pin_message is called only by the
// vault-index path and only with the vault index's id.
TEST_F(IndexIsolation, Iso10PinDiscipline) {
    TeleVault vault(*fake);
    ASSERT_TRUE(vault.initialize(CHAT, false));
    BackupEngine engine(vault, *fake);
    auto src = write_source_file("a.txt", "hello");
    ASSERT_TRUE(engine.create_snapshot("iso10", {src}, "pw", /*incremental=*/true));
    std::string created_id;
    for (auto& s : engine.list_snapshots())
        if (s.id != "snap1") created_id = s.id;
    ASSERT_FALSE(created_id.empty());
    ASSERT_TRUE(engine.delete_snapshot(created_id));

    // A legitimate pin: unpin, then a fresh vault load re-pins the index.
    fake->pinned_id = 0;
    IndexManager mgr(*fake);
    ASSERT_TRUE(mgr.load(CHAT));
    EXPECT_EQ(fake->pinned_id, VAULT_MSG);

    int pin_calls = 0;
    for (const auto& c : fake->calls) {
        if (c.op == "pin_message") {
            ++pin_calls;
            EXPECT_EQ(c.msg_id, VAULT_MSG)
                << "pin_message called with a non-vault-index id";
        }
    }
    EXPECT_GE(pin_calls, 1) << "no pin call observed — discipline assert would be vacuous";
}
