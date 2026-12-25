#include "tv1_text.hpp"

#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/buffer.h>
#include <zlib.h>

#include <cstdint>
#include <vector>

namespace tv {

std::string decode_tv1(const std::string& raw) {
    if (raw.empty() || !raw.starts_with("__TV1__")) {
        return raw;
    }

    // Python __TV1__ format: base64-encoded zlib stream
    std::string b64 = raw.substr(7);
    BIO* bio = BIO_new_mem_buf(b64.data(), static_cast<int>(b64.size()));
    BIO* b64_bio = BIO_new(BIO_f_base64());
    BIO_set_flags(b64_bio, BIO_FLAGS_BASE64_NO_NL);
    bio = BIO_push(b64_bio, bio);

    std::vector<uint8_t> compressed(b64.size());
    int decoded_len = BIO_read(bio, compressed.data(), static_cast<int>(compressed.size()));
    BIO_free_all(bio);

    if (decoded_len <= 0) return raw;
    compressed.resize(decoded_len);

    z_stream strm{};
    if (inflateInit(&strm) != Z_OK) return raw;

    strm.next_in = compressed.data();
    strm.avail_in = static_cast<uInt>(compressed.size());

    std::string out;
    char buffer[4096];
    int ret;
    do {
        strm.next_out = reinterpret_cast<Bytef*>(buffer);
        strm.avail_out = sizeof(buffer);
        ret = inflate(&strm, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END) {
            inflateEnd(&strm);
            return raw;
        }
        std::size_t produced = sizeof(buffer) - strm.avail_out;
        if (out.size() + produced > MAX_TV1_DECODED_SIZE) {
            // F-20: decoded-size ceiling — treat as undecodable
            // (return raw), never truncate.
            inflateEnd(&strm);
            return raw;
        }
        out.append(buffer, produced);
    } while (ret != Z_STREAM_END);

    inflateEnd(&strm);
    return out;
}

} // namespace tv
