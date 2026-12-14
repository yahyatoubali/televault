#pragma once
// F-13(e) Seam B — SPIKE (time-boxed, branch spike/f13e-td-boundary).
//
// The fault-injection seam at TelegramClient's TDLib query boundary.
// Code reading (stage1-fix-specs, F-13(e)) established that the whole
// client talks to TDLib through exactly two calls:
//   td::Client::send({id, fn})          (send_query_async)
//   td::Client::receive(1.0)            (client_loop)
// This header abstracts those two calls. The production implementation
// wraps a real td::Client unchanged; a test implementation can script
// responses, errors, and drops (dead queries) per function type.
//
// This header is TDLib-heavy by nature: it is included only by
// client.cpp and by tests that link TDLib — client.hpp stays
// tdlib-free (it forward-declares TdBoundary).

#include <td/telegram/Client.h>
#include <td/telegram/td_api.h>

#include <memory>

namespace tv {

class TdBoundary {
public:
    virtual ~TdBoundary() = default;
    virtual void send(::td::Client::Request request) = 0;
    virtual ::td::Client::Response receive(double timeout_seconds) = 0;
};

// Production boundary: a thin wrapper over a real td::Client.
class RealTdBoundary final : public TdBoundary {
public:
    RealTdBoundary() : client_(std::make_unique<::td::Client>()) {}

    void send(::td::Client::Request request) override {
        client_->send(std::move(request));
    }

    ::td::Client::Response receive(double timeout_seconds) override {
        return client_->receive(timeout_seconds);
    }

private:
    std::unique_ptr<::td::Client> client_;
};

}  // namespace tv
