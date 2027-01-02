#include "video_io/standby_sink.h"

#include <exception>
#include <utility>

namespace mimora {

class StandbySink::Lease final : public FrameSink {
public:
    explicit Lease(std::shared_ptr<State> state) : state_(std::move(state)) {}
    ~Lease() override {
        const std::lock_guard<std::mutex> lock(state_->mutex);
        if (state_->sink) state_->sink->send(state_->still);
    }
    Lease(const Lease&) = delete;
    Lease& operator=(const Lease&) = delete;

    void send(const cv::Mat& frame) override {
        const std::lock_guard<std::mutex> lock(state_->mutex);
        if (state_->sink) state_->sink->send(frame);
    }

private:
    std::shared_ptr<State> state_;
};

void StandbySink::State::open() {
    if (sink) return;
    sink = make();
    sink->send(still);
}

StandbySink::StandbySink(Factory make, cv::Mat still) : state_(std::make_shared<State>()) {
    state_->make = std::move(make);
    state_->still = std::move(still);
}

bool StandbySink::open() noexcept {
    try {
        const std::lock_guard<std::mutex> lock(state_->mutex);
        state_->open();
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool StandbySink::reopen() noexcept {
    {
        const std::lock_guard<std::mutex> lock(state_->mutex);
        state_->sink.reset();
    }
    return open();
}

std::unique_ptr<FrameSink> StandbySink::lease() {
    const std::lock_guard<std::mutex> lock(state_->mutex);
    state_->open();
    return std::make_unique<Lease>(state_);
}

}  // namespace mimora
