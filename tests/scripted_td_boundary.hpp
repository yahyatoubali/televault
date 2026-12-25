#pragma once
// F-13(e) Seam B — SPIKE: scripted TDLib boundary for fault injection.
//
// Rules are keyed by td_api function type id. A rule returns the
// response to enqueue for that query, or std::nullopt to DROP the
// query (a dead query: no response ever arrives — the N2 shape).
// Updates (id == 0) are pushed into the same receive queue, so a rule
// can advance the client's auth state machine as a side effect.
// A dropped query can be answered later with respond_late(), which
// is how the spike observes a blocked caller without waiting out
// the production timeout.

#include "../src/telegram/td_boundary.hpp"

#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

namespace tv::test {

class ScriptedTdBoundary : public TdBoundary {
public:
    using Response = ::td::Client::Response;
    using Responder = std::function<std::optional<Response>(std::uint64_t query_id)>;

    void on(std::int32_t function_id, Responder rule) {
        std::lock_guard lock(m_);
        rules_[function_id] = std::move(rule);
    }

    // Enqueue an update (a response with id 0) for client_loop.
    void push_update(::td::td_api::object_ptr<::td::td_api::Object> obj) {
        enqueue(Response{0, std::move(obj)});
    }

    // Answer a previously dropped query.
    void respond_late(std::uint64_t query_id,
                      ::td::td_api::object_ptr<::td::td_api::Object> obj) {
        enqueue(Response{query_id, std::move(obj)});
    }

    void send(::td::Client::Request request) override {
        std::int32_t fid = request.function ? request.function->get_id() : 0;
        Responder rule;
        {
            std::lock_guard lock(m_);
            sent_.push_back(fid);
            query_ids_[fid] = request.id;
            auto it = rules_.find(fid);
            if (it != rules_.end()) rule = it->second;
        }
        if (rule) {
            if (auto resp = rule(request.id)) enqueue(std::move(*resp));
            // nullopt = DROP: the query is never answered.
        }
    }

    Response receive(double timeout_seconds) override {
        std::unique_lock lock(m_);
        if (!cv_.wait_for(lock, std::chrono::duration<double>(timeout_seconds),
                          [&] { return !queue_.empty(); })) {
            return Response{};
        }
        Response r = std::move(queue_.front());
        queue_.pop_front();
        return r;
    }

    std::vector<std::int32_t> sent_log() const {
        std::lock_guard lock(m_);
        return sent_;
    }

    std::uint64_t query_id_for(std::int32_t function_id) const {
        std::lock_guard lock(m_);
        auto it = query_ids_.find(function_id);
        return it == query_ids_.end() ? 0 : it->second;
    }

private:
    void enqueue(Response r) {
        {
            std::lock_guard lock(m_);
            queue_.push_back(std::move(r));
        }
        cv_.notify_all();
    }

    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<Response> queue_;
    std::map<std::int32_t, Responder> rules_;
    std::map<std::int32_t, std::uint64_t> query_ids_;
    std::vector<std::int32_t> sent_;
};

}  // namespace tv::test
