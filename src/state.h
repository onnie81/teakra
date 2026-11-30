// Copyright © 2026 Danele Murua
// SPDX-License-Identifier: MIT

#pragma once

#include <algorithm>
#include <atomic>
#include <cstring>
#include <queue>
#include <type_traits>
#include <unordered_set>
#include <vector>
#include "common_types.h"

namespace Teakra {

class StateWriter {
public:
    template <typename T>
    void Write(const T& value) {
        static_assert(std::is_trivially_copyable_v<T>);
        const auto* bytes = reinterpret_cast<const u8*>(&value);
        data.insert(data.end(), bytes, bytes + sizeof(T));
    }

    template <typename T>
    void Write(const std::atomic<T>& value) {
        Write(value.load());
    }

    template <typename T>
    void Write(const std::queue<T>& queue) {
        auto copy = queue;
        Write(static_cast<u32>(copy.size()));
        for (; !copy.empty(); copy.pop()) {
            Write(copy.front());
        }
    }

    template <typename T>
    void Write(const std::unordered_set<T>& set) {
        std::vector<T> sorted(set.begin(), set.end());
        std::sort(sorted.begin(), sorted.end());
        Write(static_cast<u32>(sorted.size()));
        for (const T& value : sorted) {
            Write(value);
        }
    }

    std::vector<u8> data;
};

class StateReader {
public:
    StateReader(const u8* data, std::size_t size) : data(data), size(size) {}

    template <typename T>
    void Read(T& value) {
        static_assert(std::is_trivially_copyable_v<T>);
        if (position + sizeof(T) > size) {
            ok = false;
            return;
        }
        std::memcpy(&value, data + position, sizeof(T));
        position += sizeof(T);
    }

    template <typename T>
    void Read(std::atomic<T>& value) {
        T plain{};
        Read(plain);
        value = plain;
    }

    template <typename T>
    void Read(std::queue<T>& queue) {
        queue = {};
        u32 count = 0;
        Read(count);
        for (u32 i = 0; ok && i < count; ++i) {
            T value{};
            Read(value);
            queue.push(value);
        }
    }

    template <typename T>
    void Read(std::unordered_set<T>& set) {
        set.clear();
        u32 count = 0;
        Read(count);
        for (u32 i = 0; ok && i < count; ++i) {
            T value{};
            Read(value);
            set.insert(value);
        }
    }

    bool ok = true;

private:
    const u8* data;
    std::size_t size;
    std::size_t position = 0;
};

} // namespace Teakra
