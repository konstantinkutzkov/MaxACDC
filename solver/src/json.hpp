#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace accusolver {

// The string as a JSON string literal, with quotes and escapes.
std::string json_quote(std::string_view s);

// Builds one flat JSON object, key by key, in insertion order.
class JsonObject {
public:
    JsonObject& add_string(std::string_view key, std::string_view value);
    JsonObject& add_int(std::string_view key, std::int64_t value);
    JsonObject& add_uint(std::string_view key, std::uint64_t value);
    // Non-finite numbers become null, which JSON can represent.
    JsonObject& add_real(std::string_view key, double value);
    JsonObject& add_bool(std::string_view key, bool value);
    std::string str() const { return "{" + body_ + "}"; }

private:
    void key(std::string_view k);
    std::string body_;
};

}  // namespace accusolver
