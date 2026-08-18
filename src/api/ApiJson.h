#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ahs {
namespace api {

/*
 * Phase 20 strict JSON document model.
 *
 * A minimal, dependency-free RFC 8259 JSON implementation with value
 * semantics. Parsing is strict (duplicate keys, unpaired surrogates,
 * leading zeros, trailing content, over-deep nesting, and out-of-range
 * numbers are all rejected) and serialization is deterministic: object
 * keys are written in insertion order, integers as exact decimal text,
 * and doubles with the shortest round-trip representation.
 */

// Structured parse failure with a deterministic 1-based position.
struct JsonParseError {
    std::string message;
    std::size_t line = 1;
    std::size_t column = 1;
};

class JsonValue {
public:
    enum class Type { Null, Boolean, Integer, Double, String, Array, Object };

    // Default-constructed value is Null.
    JsonValue() = default;

    static JsonValue makeNull();
    static JsonValue makeBoolean(bool value);
    static JsonValue makeInteger(std::int64_t value);
    static JsonValue makeDouble(double value);
    static JsonValue makeString(std::string value);
    static JsonValue makeArray();
    static JsonValue makeObject();

    [[nodiscard]] Type type() const { return type_; }
    [[nodiscard]] bool isNull() const { return type_ == Type::Null; }
    [[nodiscard]] bool isBoolean() const { return type_ == Type::Boolean; }
    [[nodiscard]] bool isInteger() const { return type_ == Type::Integer; }
    [[nodiscard]] bool isDouble() const { return type_ == Type::Double; }
    [[nodiscard]] bool isString() const { return type_ == Type::String; }
    [[nodiscard]] bool isArray() const { return type_ == Type::Array; }
    [[nodiscard]] bool isObject() const { return type_ == Type::Object; }

    // Exact-integer access only (a parsed "1.0" is a Double, not Integer).
    [[nodiscard]] std::optional<bool> asBoolean() const;
    [[nodiscard]] std::optional<std::int64_t> asInteger() const;
    // Number access: both Integer and Double values (integers promoted).
    [[nodiscard]] std::optional<double> asNumber() const;
    [[nodiscard]] const std::string* asString() const;  // nullptr otherwise
    [[nodiscard]] const std::vector<JsonValue>* asArray() const;
    [[nodiscard]] const std::map<std::string, JsonValue>* asObject() const;

    // Object access (return nullptr / false when not an object or absent).
    [[nodiscard]] const JsonValue* find(const std::string& key) const;
    [[nodiscard]] bool has(const std::string& key) const;
    // Insertion-ordered keys (empty when not an object).
    [[nodiscard]] const std::vector<std::string>& keys() const;

    // Array length / object key count / 0 for other types.
    [[nodiscard]] std::size_t size() const;

    // Programmatic construction helpers.
    void push(JsonValue value);                            // arrays
    void put(const std::string& key, JsonValue value);     // objects

    // Deterministic canonical serialization; never fails.
    [[nodiscard]] std::string serialize() const;

private:
    Type type_ = Type::Null;
    bool boolean_ = false;
    std::int64_t integer_ = 0;
    double double_ = 0.0;
    std::string string_;
    std::vector<JsonValue> array_;
    std::map<std::string, JsonValue> object_;
    std::vector<std::string> keyOrder_;

    void appendSerialized(std::string& out) const;
    static void appendSerializedString(std::string& out,
                                       const std::string& value);
};

/*
 * Strict RFC 8259 parse of a complete document. Returns true on success.
 * On failure `out` is left untouched and `error` receives a deterministic
 * message plus the 1-based line/column of the offending byte.
 */
[[nodiscard]] bool parseJson(const std::string& text,
                             JsonValue& out,
                             JsonParseError& error);

} // namespace api
} // namespace ahs