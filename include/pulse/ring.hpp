#pragma once

#include <stdexcept>
#include <utility>
#include <vector>

namespace pulse {

template <typename Value>
class RingBuffer {
public:
    explicit RingBuffer(std::size_t capacity) : capacity_(capacity) {
        if (capacity == 0) {
            throw std::invalid_argument("Ring capacity must be positive");
        }
        values_.reserve(capacity);
    }

    void push(Value value) {
        if (values_.size() < capacity_) {
            values_.push_back(std::move(value));
            return;
        }
        values_[oldest_] = std::move(value);
        oldest_ = (oldest_ + 1) % capacity_;
    }

    std::vector<Value> ordered() const {
        std::vector<Value> result;
        result.reserve(values_.size());
        result.insert(result.end(), values_.begin() + oldest_, values_.end());
        result.insert(result.end(), values_.begin(), values_.begin() + oldest_);
        return result;
    }

private:
    std::size_t capacity_;
    std::size_t oldest_{};
    std::vector<Value> values_;
};

} // namespace pulse
