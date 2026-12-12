#pragma once

#include <stdint.h>

class Backoff {
 public:
  Backoff(uint32_t baseMs, uint32_t maxMs) : baseMs_(baseMs), maxMs_(maxMs), currentMs_(0) {}
  uint32_t next() {
    if (currentMs_ == 0) currentMs_ = baseMs_;
    else if (currentMs_ < maxMs_) currentMs_ = currentMs_ > maxMs_ / 2 ? maxMs_ : currentMs_ * 2;
    return currentMs_;
  }
  void reset() { currentMs_ = 0; }
  uint32_t current() const { return currentMs_; }
 private:
  uint32_t baseMs_;
  uint32_t maxMs_;
  uint32_t currentMs_;
};
