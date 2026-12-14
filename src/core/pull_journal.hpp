#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace tv {

// F-19a: pull-side resume journal — the download analogue of
// UploadJournal. UploadJournal is keyed by file hash in a global
// journal directory and records uploaded ChunkInfos; a pull
// journal instead binds ONE destination path to the temp file
// that pull is filling, plus the plaintext hash of every chunk
// region already written there. It therefore lives next to the
// destination as "<output>.tvt_pull.json" and records the temp's
// path inside.
//
// Trust model: a journaled chunk is never trusted on resume.
// Pull re-hashes the temp region and compares against the hash
// recorded here; a mismatch (or a missing/short region) means
// the chunk is downloaded again. The journal only ever saves
// work, it never vouches for bytes.
class PullJournal {
public:
    PullJournal() = default;
    PullJournal(std::string output_path, std::string temp_path,
                std::string file_hash, int64_t metadata_message_id,
                uint64_t file_size);

    // The journal file for a destination path.
    static std::string journal_path_for(const std::string& output_path);

    // Load the journal for `output_path`, but only when it is
    // bound to THIS file (hash + metadata message id match) —
    // a journal left by a different vault file at the same
    // destination is stale and must not resume into it.
    static std::optional<PullJournal> load_for(const std::string& output_path,
                                               const std::string& file_hash,
                                               int64_t metadata_message_id);

    // Record one completed chunk region: its index, byte offset
    // and length in the temp file, and the hash of the decoded
    // (plaintext) bytes that were written there.
    void record_chunk(size_t chunk_index, uint64_t offset, uint64_t size,
                      std::string plain_hash);
    bool save() const;
    void remove() const;

    bool has_chunk(size_t chunk_index) const;

    struct Region {
        uint64_t offset{0};
        uint64_t size{0};
        std::string plain_hash;
    };
    std::optional<Region> region(size_t chunk_index) const;

    const std::string& output_path() const { return output_path_; }
    const std::string& temp_path() const { return temp_path_; }
    const std::string& file_hash() const { return file_hash_; }
    uint64_t file_size() const { return file_size_; }

private:
    std::string output_path_;
    std::string temp_path_;
    std::string file_hash_;
    int64_t metadata_message_id_{0};
    uint64_t file_size_{0};
    std::map<size_t, Region> chunks_;
};

} // namespace tv
