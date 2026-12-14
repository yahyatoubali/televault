# Security Protocol

**File contents are encrypted on your machine before upload: each chunk is compressed with Zstandard, then encrypted with AES-256-GCM (OpenSSL) using a key derived from your vault password with Scrypt (N=131072, r=8, p=1) and a fresh random salt per chunk.** Your password and your encryption keys never leave your machine, and Telegram never receives your file contents in plaintext. What Telegram — and anyone who can read your storage channel — *can* see is the vault's metadata: file names, sizes, timestamps, snapshot file paths, and the Blake3 hashes of both the ciphertext and the original plaintext, all stored as readable JSON in the channel's index and metadata messages. A channel reader can therefore list what you store and confirm whether a specific known file is in your vault, but cannot read any file's contents. Keeping your storage channel private is part of the security model, not an optional extra.

---

## The Encrypt-then-Upload Pipeline

```
┌──────────────┐
│  Local File  │
└──────┬───────┘
       │ Streaming reader (bounded memory)
       ▼
┌──────────────┐
│  Raw Chunk   │ (32 MB to 256 MB)
└──────┬───────┘
       ├──────────────────────────────────────────┐
       │                                          ▼
       │                               ┌──────────────────────┐
       │                               │ Blake3 Raw Hash      │ (ci.original_hash)
       ▼                               └──────────────────────┘
┌────────────────────────────────────────┐
│ Zstandard Compression (Level 3)       │
│ * Auto-bypassed for incompressible media
└──────┬─────────────────────────────────┘
       ▼
┌────────────────────────────────────────┐
│ OpenSSL 3 AES-256-GCM Encryption       │
│ • Key: 256-bit, Scrypt-derived (N=2^17, r=8, p=1) │
│ • Nonce: 12-byte cryptographic random  │
│ • Tag: 16-byte authentication tag      │
│ • Header: 44 bytes prepended           │
└──────┬─────────────────────────────────┘
       ├──────────────────────────────────────────┐
       │                                          ▼
       │                               ┌──────────────────────┐
       │                               │ Blake3 Cipher Hash   │ (ci.hash)
       ▼                               └──────────────────────┘
┌────────────────────────────────────────┐
│ Telegram MTProto Document Upload       │
│ (Replying to parent FileMetadata msg)  │
└────────────────────────────────────────┘
```

---

## Cryptographic Primitives

| Component | Implementation | Parameters |
|---|---|---|
| **Symmetric Cipher** | OpenSSL 3 `EVP_CIPHER_CTX` | AES-256-GCM (Galois/Counter Mode) |
| **Authentication Tag** | GCM GMAC | 128-bit (16 bytes) tag verified during decryption |
| **Nonce / IV** | OpenSSL `RAND_bytes` | 96-bit (12 bytes) unique random per chunk |
| **Key Derivation** | Scrypt (OpenSSL `EVP_PBE_scrypt`) | N=131072 (2^17), r=8, p=1, maxmem 256 MiB; 16-byte random salt per chunk, stored in the chunk header |
| **Cryptographic Hash** | Multithreaded Blake3 | 256-bit (32 bytes / 64 hex characters) |
| **Compression** | `libzstd` | Streaming Zstandard Level 3 with content size hints |

---

## Wire Format & Chunk Header

Each chunk uploaded to Telegram has a 44-byte binary security header prepended to the ciphertext:

```
+-------------------+------------------+-----------------------+-------------------+
|  Salt (16 bytes)  | Nonce (12 bytes) | Ciphertext (variable) | Auth Tag (16 B)   |
+-------------------+------------------+-----------------------+-------------------+
|<------------ 44-Byte Overhead -------------->|
```

During download:
1. The 16-byte salt and 12-byte nonce are read from the first 28 bytes.
2. The 16-byte GCM authentication tag is read from the end of the chunk stream.
3. Decryption decrypts and authenticates the ciphertext in a single pass. Any tampering or bit-flip instantly aborts before passing data to decompression.

---

## Backward-Compatible Decryption

Chunks written by the current version carry their random salt in the chunk header, and the key is derived from that salt. Two older forms remain readable: chunks encrypted under a key derived from the deterministic channel salt (`"televault" + channel_id`), and the legacy 28-byte format `[nonce][ciphertext][tag]`. Decryption tries the header salt first, then the channel salt, then the legacy form — all with Scrypt. There is no KDF negotiation and no second KDF: Argon2id and PBKDF2 are not used by TeleVault in production.

---

## Memory Safety & RAII Guarantees

In the C++23 native core:
- **EVP RAII Wrappers**: `EVP_CIPHER_CTX` pointers are managed via custom unique pointers with automatic `EVP_CIPHER_CTX_free` cleanup, preventing memory leaks on exceptions or cancellations.
- **Zero Raw Pointers in Public API**: All memory buffers use `std::vector<uint8_t>` or `std::span<const uint8_t>`.
- **Sensitive Memory**: Passwords and keys are held in memory only for the lifetime of the objects that use them; TeleVault does not currently scrub key memory on destruction.
