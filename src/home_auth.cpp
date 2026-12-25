/** @file src/home_auth.cpp */
#include "home_auth.h"

#include <array>
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <stdexcept>

namespace home {
  namespace {
    std::string random_hex() {
      std::array<unsigned char, 32> bytes {};
      if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
        throw std::runtime_error("No secure random numbers available");
      }
      constexpr char digits[] = "0123456789abcdef";
      std::string result;
      for (const auto byte : bytes) {
        result.push_back(digits[byte >> 4]);
        result.push_back(digits[byte & 15]);
      }
      return result;
    }

    bool same(std::string_view left, std::string_view right) {
      return !left.empty() && left.size() == right.size() && CRYPTO_memcmp(left.data(), right.data(), left.size()) == 0;
    }
  }  // namespace

  std::string credentials_t::issue_code(clock::time_point now) {
    auto code = random_hex();
    std::lock_guard lock {mutex_};
    code_ = code;
    code_expires_ = now + code_lifetime;
    return code;
  }

  std::optional<std::string> credentials_t::redeem(std::string_view code, clock::time_point now) {
    std::lock_guard lock {mutex_};
    if (now >= code_expires_ || !same(code, code_)) {
      return std::nullopt;
    }
    code_.clear();
    token_ = random_hex();
    return token_;
  }

  bool credentials_t::authorized(std::string_view token) const {
    std::lock_guard lock {mutex_};
    return same(token, token_);
  }

  void credentials_t::revoke() {
    std::lock_guard lock {mutex_};
    code_.clear();
    token_.clear();
  }

  credentials_t &credentials() {
    static credentials_t value;
    return value;
  }
}  // namespace home
