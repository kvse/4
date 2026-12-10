// SPDX-License-Identifier: GPL-2.0-or-later
// ds3-native: a zero-initialised array in anonymous memory that commits only the pages written. A std::vector of the
// same size writes every element on assign: the per-block VRAM copy table (2^24 entries for a 40-bit address space and
// 64 KiB blocks) took 64 MiB of RAM at start on an 8 GB phone, almost all of it zeros never looked at.
#pragma once

#include <sys/mman.h>
#include <cstddef>

template <typename T>
class LazyZeroArray {
public:
    LazyZeroArray() = default;
    LazyZeroArray(const LazyZeroArray&) = delete;
    LazyZeroArray& operator=(const LazyZeroArray&) = delete;
    ~LazyZeroArray() {
        Release();
    }

    /// Like std::vector::assign(count, T{}): only a zero value is supported (fresh anonymous pages read as zero).
    void assign(std::size_t count, const T& /*zero*/) {
        Release();
        if (count == 0) {
            return;
        }
        void* p = mmap(nullptr, count * sizeof(T), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE,
                       -1, 0);
        if (p == MAP_FAILED) {
            return; // empty(): callers treat it as "not available"
        }
        data_ = static_cast<T*>(p);
        size_ = count;
    }
    T& operator[](std::size_t i) noexcept {
        return data_[i];
    }
    const T& operator[](std::size_t i) const noexcept {
        return data_[i];
    }
    std::size_t size() const noexcept {
        return size_;
    }
    bool empty() const noexcept {
        return size_ == 0;
    }

private:
    void Release() {
        if (data_) {
            munmap(data_, size_ * sizeof(T));
        }
        data_ = nullptr;
        size_ = 0;
    }
    T* data_ = nullptr;
    std::size_t size_ = 0;
};
