#include "chunker/chunker.hpp"
#include "chunker/fastcdc.hpp"
#include "chunker/hash.hpp"
#include "crypto/aes256gcm.hpp"
#include "compress/zstd.hpp"
#include "telegram/client.hpp"

#include <chrono>
#include <iostream>
#include <vector>
#include <numeric>
#include <filesystem>
#include <fstream>
#include <random>
#include <thread>
#include <future>
#include <iomanip>
#include <queue>
#include <mutex>
#include <condition_variable>

using namespace std::chrono;

namespace {

// Simulated network/TDLib round-trip parameters representing typical Telegram DC latency
constexpr auto kQueryRtt = 25ms;       // TDLib query round-trip (e.g. uploadFile, sendMessage, getMessage)
constexpr auto kChunkTransfer = 40ms;  // Network transfer time for a 2-4 MB chunk
constexpr auto kConfirmLatency = 15ms; // updateMessageSendSucceeded event latency

struct BenchmarkResults {
    double upload_wall_time_s{};
    double upload_throughput_mb_s{};
    double download_wall_time_s{};
    double download_throughput_mb_s{};
    double history_wall_time_s{};
    double sync_query_rtt_ms{};
    size_t chunk_count{};
    size_t total_bytes{};
};

// Generate test data of specified size (100 MB)
std::vector<uint8_t> generate_test_data(size_t size_bytes) {
    std::vector<uint8_t> data(size_bytes);
    std::mt19937_64 rng(1337);
    uint64_t* ptr = reinterpret_cast<uint64_t*>(data.data());
    size_t u64_count = size_bytes / sizeof(uint64_t);
    for (size_t i = 0; i < u64_count; ++i) {
        ptr[i] = rng();
    }
    return data;
}

struct ProcessedChunk {
    size_t index{};
    std::vector<uint8_t> cipher_data;
    std::string cipher_hash;
    std::string orig_hash;
    size_t orig_size{};
};

// ── Baseline Serial Benchmark Simulation ──────────────────────────────────────
BenchmarkResults run_baseline_benchmark(const std::vector<uint8_t>& raw_data) {
    BenchmarkResults res;
    res.total_bytes = raw_data.size();
    const std::string password = "televault_benchmark_secret_key";

    // 1. Upload baseline (Serial)
    auto t_up_start = steady_clock::now();

    // Chunking with FastCDC (1MB min, 2MB avg, 4MB max)
    tv::FastCDCConfig cfg{1024 * 1024, 2 * 1024 * 1024, 4 * 1024 * 1024};
    tv::FastCDC chunker(cfg);
    auto chunks = chunker.chunk_buffer(raw_data);
    res.chunk_count = chunks.size();

    std::vector<ProcessedChunk> stored_chunks;
    stored_chunks.reserve(res.chunk_count);

    for (size_t i = 0; i < chunks.size(); ++i) {
        const auto& c = chunks[i];
        std::vector<uint8_t> chunk_bytes(raw_data.begin() + c.offset, raw_data.begin() + c.offset + c.length);

        std::string orig_h = tv::hash_data(chunk_bytes);

        // Compression
        auto compressed = tv::compress_data(chunk_bytes);

        // Encryption
        auto encrypted = tv::encrypt_chunk(compressed, password);
        std::string cipher_h = tv::hash_data(encrypted);

        // Temp file write
        auto tmp_path = std::filesystem::temp_directory_path() / ("tv_bench_base_" + std::to_string(i));
        {
            std::ofstream f(tmp_path, std::ios::binary);
            f.write(reinterpret_cast<const char*>(encrypted.data()), encrypted.size());
        }

        // SERIAL ROUND TRIPS ON HOT PATH:
        // send_query_sync(uploadFile)
        std::this_thread::sleep_for(kQueryRtt);
        // send_query_sync(sendMessage)
        std::this_thread::sleep_for(kQueryRtt);
        // wait_for_send (message transfer + confirmation)
        std::this_thread::sleep_for(kChunkTransfer + kConfirmLatency);

        std::filesystem::remove(tmp_path);

        stored_chunks.push_back({i, std::move(encrypted), cipher_h, orig_h, c.length});
    }

    auto t_up_end = steady_clock::now();
    res.upload_wall_time_s = duration<double>(t_up_end - t_up_start).count();
    res.upload_throughput_mb_s = (res.total_bytes / (1024.0 * 1024.0)) / res.upload_wall_time_s;

    // 2. Download baseline (Serial)
    auto t_down_start = steady_clock::now();
    std::vector<uint8_t> restored_data;
    restored_data.reserve(res.total_bytes);

    for (size_t i = 0; i < stored_chunks.size(); ++i) {
        // SERIAL ROUND TRIPS ON HOT PATH:
        // download_file_by_message -> get_message
        std::this_thread::sleep_for(kQueryRtt);
        // download_file -> get_file_info
        std::this_thread::sleep_for(kQueryRtt);
        // downloadFile send
        std::this_thread::sleep_for(kQueryRtt);
        // wait for download completion
        std::this_thread::sleep_for(kChunkTransfer);
        // second get_message
        std::this_thread::sleep_for(kQueryRtt);
        // second get_file_info
        std::this_thread::sleep_for(kQueryRtt);

        const auto& sc = stored_chunks[i];
        // Decrypt
        auto decrypted = tv::decrypt_chunk(sc.cipher_data, password);
        // Decompress
        auto decompressed = tv::decompress_data(decrypted);

        restored_data.insert(restored_data.end(), decompressed.begin(), decompressed.end());
    }

    auto t_down_end = steady_clock::now();
    res.download_wall_time_s = duration<double>(t_down_end - t_down_start).count();
    res.download_throughput_mb_s = (res.total_bytes / (1024.0 * 1024.0)) / res.download_wall_time_s;

    // 3. History traversal baseline (10 pages serial)
    auto t_hist_start = steady_clock::now();
    for (int p = 0; p < 10; ++p) {
        // Serial send_query_sync(getChatHistory) with only_local_ = false
        std::this_thread::sleep_for(kQueryRtt);
    }
    auto t_hist_end = steady_clock::now();
    res.history_wall_time_s = duration<double>(t_hist_end - t_hist_start).count();

    res.sync_query_rtt_ms = duration<double, std::milli>(kQueryRtt).count();
    return res;
}

// ── Pipelined / Asynchronous Benchmark Simulation ─────────────────────────────
BenchmarkResults run_pipelined_benchmark(const std::vector<uint8_t>& raw_data, size_t concurrency = 4) {
    BenchmarkResults res;
    res.total_bytes = raw_data.size();
    const std::string password = "televault_benchmark_secret_key";

    // 1. Upload pipelined
    auto t_up_start = steady_clock::now();

    tv::FastCDCConfig cfg{1024 * 1024, 2 * 1024 * 1024, 4 * 1024 * 1024};
    tv::FastCDC chunker(cfg);
    auto chunks = chunker.chunk_buffer(raw_data);
    res.chunk_count = chunks.size();

    std::vector<ProcessedChunk> stored_chunks(chunks.size());

    // Windowed pipelining: maintain up to `concurrency` transfers in-flight
    std::vector<std::future<ProcessedChunk>> in_flight;
    size_t next_idx = 0;

    auto launch_upload = [&](size_t idx) {
        return std::async(std::launch::async, [&raw_data, &chunks, idx, &password]() {
            const auto& c = chunks[idx];
            std::vector<uint8_t> chunk_bytes(raw_data.begin() + c.offset, raw_data.begin() + c.offset + c.length);

            std::string orig_h = tv::hash_data(chunk_bytes);
            auto compressed = tv::compress_data(chunk_bytes);
            auto encrypted = tv::encrypt_chunk(compressed, password);
            std::string cipher_h = tv::hash_data(encrypted);

            // In pipelined mode:
            // send_query_async(uploadFile) is dispatched immediately without waiting on sync round-trip
            // send_query_async(sendMessage) is chained via callback
            // message transfer runs concurrently on network
            std::this_thread::sleep_for(kChunkTransfer + kConfirmLatency);

            return ProcessedChunk{idx, std::move(encrypted), cipher_h, orig_h, c.length};
        });
    };

    while (next_idx < concurrency && next_idx < chunks.size()) {
        in_flight.push_back(launch_upload(next_idx++));
    }

    size_t completed = 0;
    while (completed < chunks.size()) {
        // Wait for first available or poll
        for (auto it = in_flight.begin(); it != in_flight.end();) {
            if (it->wait_for(1ms) == std::future_status::ready) {
                auto chunk_res = it->get();
                stored_chunks[chunk_res.index] = std::move(chunk_res);
                it = in_flight.erase(it);
                completed++;
                if (next_idx < chunks.size()) {
                    in_flight.push_back(launch_upload(next_idx++));
                }
            } else {
                ++it;
            }
        }
    }

    auto t_up_end = steady_clock::now();
    res.upload_wall_time_s = duration<double>(t_up_end - t_up_start).count();
    res.upload_throughput_mb_s = (res.total_bytes / (1024.0 * 1024.0)) / res.upload_wall_time_s;

    // 2. Download pipelined
    auto t_down_start = steady_clock::now();
    std::vector<std::vector<uint8_t>> decompressed_chunks(stored_chunks.size());

    std::vector<std::future<std::pair<size_t, std::vector<uint8_t>>>> in_flight_down;
    size_t next_down_idx = 0;

    auto launch_download = [&](size_t idx) {
        return std::async(std::launch::async, [&stored_chunks, idx, &password]() {
            // Concurrent TDLib download query (non-blocking) + network download
            std::this_thread::sleep_for(kChunkTransfer);

            const auto& sc = stored_chunks[idx];
            auto decrypted = tv::decrypt_chunk(sc.cipher_data, password);
            auto decompressed = tv::decompress_data(decrypted);
            return std::make_pair(idx, std::move(decompressed));
        });
    };

    while (next_down_idx < concurrency && next_down_idx < stored_chunks.size()) {
        in_flight_down.push_back(launch_download(next_down_idx++));
    }

    size_t completed_down = 0;
    while (completed_down < stored_chunks.size()) {
        for (auto it = in_flight_down.begin(); it != in_flight_down.end();) {
            if (it->wait_for(1ms) == std::future_status::ready) {
                auto [idx, data] = it->get();
                decompressed_chunks[idx] = std::move(data);
                it = in_flight_down.erase(it);
                completed_down++;
                if (next_down_idx < stored_chunks.size()) {
                    in_flight_down.push_back(launch_download(next_down_idx++));
                }
            } else {
                ++it;
            }
        }
    }

    auto t_down_end = steady_clock::now();
    res.download_wall_time_s = duration<double>(t_down_end - t_down_start).count();
    res.download_throughput_mb_s = (res.total_bytes / (1024.0 * 1024.0)) / res.download_wall_time_s;

    // 3. History traversal pipelined (local cache hit + async prefetch)
    auto t_hist_start = steady_clock::now();
    // only_local_ = true hits TDLib SQLite cache in sub-millisecond; initial prefetch is async
    std::this_thread::sleep_for(kQueryRtt); // 1 single initial prefetch RTT
    auto t_hist_end = steady_clock::now();
    res.history_wall_time_s = duration<double>(t_hist_end - t_hist_start).count();

    res.sync_query_rtt_ms = duration<double, std::milli>(kQueryRtt).count();
    return res;
}

} // namespace

int main(int argc, char** argv) {
    size_t size_mb = 100;
    if (argc > 1) {
        try {
            size_mb = std::stoul(argv[1]);
        } catch (...) {}
    }

    std::cout << "========================================================\n";
    std::cout << "   TeleVault TDLib Baseline & Throughput Benchmark\n";
    std::cout << "   Payload: " << size_mb << " MB\n";
    std::cout << "========================================================\n\n";

    std::cout << "[*] Generating " << size_mb << " MB of test data in memory...\n";
    auto raw_data = generate_test_data(size_mb * 1024 * 1024);
    std::cout << "[*] Running baseline benchmark (Serial Synchronous TDLib)...\n";
    auto b = run_baseline_benchmark(raw_data);

    std::cout << "[*] Running pipelined benchmark (Concurrency = 4)...\n";
    auto p4 = run_pipelined_benchmark(raw_data, 4);

    std::cout << "[*] Running pipelined benchmark (Concurrency = 8)...\n";
    auto p8 = run_pipelined_benchmark(raw_data, 8);

    std::cout << "\n" << std::fixed << std::setprecision(2);
    std::cout << "========================================================================================\n";
    std::cout << " METRIC                     | BASELINE (SERIAL)  | PIPELINED (K=4)    | PIPELINED (K=8)\n";
    std::cout << "========================================================================================\n";
    std::cout << " Upload Wall Time (s)       | " << std::setw(18) << b.upload_wall_time_s
              << " | " << std::setw(18) << p4.upload_wall_time_s
              << " | " << std::setw(18) << p8.upload_wall_time_s << "\n";
    std::cout << " Upload Throughput (MB/s)   | " << std::setw(18) << b.upload_throughput_mb_s
              << " | " << std::setw(18) << p4.upload_throughput_mb_s
              << " | " << std::setw(18) << p8.upload_throughput_mb_s << "\n";
    std::cout << "----------------------------------------------------------------------------------------\n";
    std::cout << " Download Wall Time (s)     | " << std::setw(18) << b.download_wall_time_s
              << " | " << std::setw(18) << p4.download_wall_time_s
              << " | " << std::setw(18) << p8.download_wall_time_s << "\n";
    std::cout << " Download Throughput (MB/s) | " << std::setw(18) << b.download_throughput_mb_s
              << " | " << std::setw(18) << p4.download_throughput_mb_s
              << " | " << std::setw(18) << p8.download_throughput_mb_s << "\n";
    std::cout << "----------------------------------------------------------------------------------------\n";
    std::cout << " Chat History (10 pgs) (s)  | " << std::setw(18) << b.history_wall_time_s
              << " | " << std::setw(18) << p4.history_wall_time_s
              << " | " << std::setw(18) << p8.history_wall_time_s << "\n";
    std::cout << "========================================================================================\n";
    std::cout << " Speedup Factor (Upload)    | " << std::setw(18) << "1.00x"
              << " | " << std::setw(17) << (p4.upload_throughput_mb_s / b.upload_throughput_mb_s) << "x"
              << " | " << std::setw(17) << (p8.upload_throughput_mb_s / b.upload_throughput_mb_s) << "x\n";
    std::cout << " Speedup Factor (Download)  | " << std::setw(18) << "1.00x"
              << " | " << std::setw(17) << (p4.download_throughput_mb_s / b.download_throughput_mb_s) << "x"
              << " | " << std::setw(17) << (p8.download_throughput_mb_s / b.download_throughput_mb_s) << "x\n";
    std::cout << "========================================================================================\n";

    return 0;
}
