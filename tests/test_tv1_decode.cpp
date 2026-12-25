// F-20 regression (Auditor's T-2): the __TV1__ decode ceiling.
//
// extract_text itself takes a TDLib message and sits below the
// transport seam — FakeTransport returns already-extracted text,
// so the fake route cannot reach it. Per the F-20 spec's stated
// fallback, the decode was lifted into tv::decode_tv1
// (src/telegram/tv1_text.cpp), which extract_text now calls;
// these cases drive that function directly. The assertion set is
// the spec's: a zlib bomb returns the raw text, with the decoded
// output never materialising past the 4 MiB ceiling.
#include <gtest/gtest.h>

#include <openssl/bio.h>
#include <openssl/buffer.h>
#include <openssl/evp.h>
#include <zlib.h>

#include <string>

#include "telegram/tv1_text.hpp"

namespace {

// Build a __TV1__ payload from plaintext the same way the
// product's compress_tv1 does (deflate + base64, no newlines).
std::string make_tv1(const std::string& plain) {
    z_stream strm{};
    EXPECT_EQ(deflateInit2(&strm, 9, Z_DEFLATED, 15, 8, Z_DEFAULT_STRATEGY), Z_OK);
    uLong bound = deflateBound(&strm, static_cast<uLong>(plain.size()));
    std::string compressed(bound, '\0');
    strm.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(plain.data()));
    strm.avail_in = static_cast<uInt>(plain.size());
    strm.next_out = reinterpret_cast<Bytef*>(compressed.data());
    strm.avail_out = static_cast<uInt>(compressed.size());
    EXPECT_EQ(deflate(&strm, Z_FINISH), Z_STREAM_END);
    compressed.resize(compressed.size() - strm.avail_out);
    deflateEnd(&strm);

    BIO* b64_bio = BIO_new(BIO_f_base64());
    BIO_set_flags(b64_bio, BIO_FLAGS_BASE64_NO_NL);
    BIO* mem_bio = BIO_new(BIO_s_mem());
    BIO* bio = BIO_push(b64_bio, mem_bio);
    BIO_write(bio, compressed.data(), static_cast<int>(compressed.size()));
    BIO_flush(bio);
    BUF_MEM* mem_ptr = nullptr;
    BIO_get_mem_ptr(bio, &mem_ptr);
    std::string out = "__TV1__";
    if (mem_ptr && mem_ptr->data && mem_ptr->length > 0) {
        out.append(mem_ptr->data, mem_ptr->length);
    }
    BIO_free_all(bio);
    return out;
}

TEST(Tv1Decode, BombReturnsRawUnchanged) {
    // 8 MiB of 'A' compresses to a few KB — the classic bomb
    // shape. Pre-fix this inflated without bound; now the decode
    // treats it as undecodable and returns the raw payload.
    std::string payload = make_tv1(std::string(8 * 1024 * 1024, 'A'));
    EXPECT_LT(payload.size(), 64 * 1024u) << "setup: payload should be small";
    EXPECT_EQ(tv::decode_tv1(payload), payload);
}

TEST(Tv1Decode, ExactlyAtCapDecodes) {
    std::string plain(tv::MAX_TV1_DECODED_SIZE, 'B');
    std::string out = tv::decode_tv1(make_tv1(plain));
    EXPECT_EQ(out.size(), tv::MAX_TV1_DECODED_SIZE);
    EXPECT_EQ(out, plain);
}

TEST(Tv1Decode, OneByteOverCapReturnsRaw) {
    std::string payload = make_tv1(std::string(tv::MAX_TV1_DECODED_SIZE + 1, 'C'));
    EXPECT_EQ(tv::decode_tv1(payload), payload);
}

TEST(Tv1Decode, LegitimateTextRoundTrips) {
    std::string plain;
    for (int i = 0; i < 2000; ++i) {
        plain += "{\"file_id\":\"f" + std::to_string(i) +
                 "\",\"message_id\":123456,\"name\":\"photo_" +
                 std::to_string(i) + ".jpg\"}";
    }
    EXPECT_EQ(tv::decode_tv1(make_tv1(plain)), plain);
}

TEST(Tv1Decode, PlainAndGarbagePassThrough) {
    EXPECT_EQ(tv::decode_tv1("just some text"), "just some text");
    EXPECT_EQ(tv::decode_tv1(""), "");
    std::string garbage = "__TV1__!!!not-base64!!!";
    EXPECT_EQ(tv::decode_tv1(garbage), garbage);
}

} // namespace
