#include "ApiJson.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace ahs {
namespace api {

namespace {

// Nesting limit protects the recursive parser from hostile documents.
constexpr std::size_t kMaxNestingDepth = 256;

// Deterministically scales `value` by 10^exponent (clamped to a sane
// range). Locale-independent by construction.
void scaleByPowerOfTen(double& value, int exponent) {
    if (exponent > 400) exponent = 400;
    if (exponent < -400) exponent = -400;
    while (exponent > 0) {
        value *= 10.0;
        --exponent;
    }
    while (exponent < 0) {
        value /= 10.0;
        ++exponent;
    }
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void appendUtf8(std::string& out, unsigned int codePoint) {
    if (codePoint < 0x80) {
        out.push_back(static_cast<char>(codePoint));
    } else if (codePoint < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    } else if (codePoint < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
}

void appendShortestRoundTrip(std::string& out, double value) {
    if (!std::isfinite(value)) {
        // Non-finite doubles cannot be represented in JSON; serialize
        // them deterministically as null.
        out += "null";
        return;
    }
    // Find the shortest decimal representation that round-trips, trying
    // general and fixed notation at every precision (equivalent to
    // std::to_chars shortest output; deterministic across platforms).
    std::string best;
    for (int precision = 1; precision <= 17; ++precision) {
        for (int mode = 0; mode < 2; ++mode) {
            const char* format = mode == 0 ? "%.*g" : "%.*f";
            char buffer[64];
            const int length =
                std::snprintf(buffer, sizeof(buffer), format, precision,
                              value);
            if (length <= 0 ||
                static_cast<std::size_t>(length) >= sizeof(buffer)) {
                continue;
            }
            if (std::strtod(buffer, nullptr) != value) {
                continue;
            }
            if (best.empty() || std::strlen(buffer) < best.size()) {
                best.assign(buffer, static_cast<std::size_t>(length));
            }
        }
    }
    if (best.empty()) {
        char buffer[64];
        const int length =
            std::snprintf(buffer, sizeof(buffer), "%.17g", value);
        best.assign(buffer, static_cast<std::size_t>(length));
    }
    out += best;
}

// Recursive-descent parser over a fixed input string.
class JsonParser {
public:
    explicit JsonParser(const std::string& text) : text_(text) {}

    bool run(JsonValue& out, JsonParseError& error) {
        skipWhitespace();
        if (!parseValue(out, 0)) {
            error = {message_, line_, column_};
            return false;
        }
        skipWhitespace();
        if (!atEnd()) {
            fail("Trailing content after the JSON document.");
            error = {message_, line_, column_};
            return false;
        }
        return true;
    }

private:
    const std::string& text_;
    std::size_t pos_ = 0;
    std::string message_;
    std::size_t line_ = 1;
    std::size_t column_ = 1;

    bool atEnd() const { return pos_ >= text_.size(); }
    char peek() const { return text_[pos_]; }
    bool isDigit(char c) const { return c >= '0' && c <= '9'; }

    void advance() {
        if (!atEnd() && text_[pos_] == '\n') {
            ++line_;
            column_ = 1;
        } else {
            ++column_;
        }
        ++pos_;
    }

    // Records the first failure only; position is whatever the parser has
    // consumed at that point (callers return immediately after failing).
    void fail(const std::string& message) {
        if (message_.empty()) {
            message_ = message;
        }
    }

    void skipWhitespace() {
        while (!atEnd()) {
            const char c = peek();
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
                break;
            }
            advance();
        }
    }

    bool expect(char expected, const std::string& message) {
        if (atEnd() || peek() != expected) {
            fail(message);
            return false;
        }
        advance();
        return true;
    }

    bool parseValue(JsonValue& out, std::size_t depth) {
        if (depth > kMaxNestingDepth) {
            fail("JSON nesting exceeds " +
                 std::to_string(kMaxNestingDepth) + " levels.");
            return false;
        }
        if (atEnd()) {
            fail("Unexpected end of input.");
            return false;
        }
        switch (peek()) {
            case '{': return parseObject(out, depth);
            case '[': return parseArray(out, depth);
            case '"': {
                std::string value;
                if (!parseString(value)) {
                    return false;
                }
                out = JsonValue::makeString(std::move(value));
                return true;
            }
            case 't':
                return parseLiteral(out, "true",
                                    JsonValue::makeBoolean(true));
            case 'f':
                return parseLiteral(out, "false",
                                    JsonValue::makeBoolean(false));
            case 'n':
                return parseLiteral(out, "null",
                                    JsonValue::makeNull());
            default: return parseNumber(out);
        }
    }

    bool parseLiteral(JsonValue& out, const char* literal,
                      JsonValue value) {
        const std::size_t length = std::strlen(literal);
        if (text_.compare(pos_, length, literal) != 0) {
            fail("Invalid literal.");
            return false;
        }
        for (std::size_t i = 0; i < length; ++i) {
            advance();
        }
        out = std::move(value);
        return true;
    }

    bool parseObject(JsonValue& out, std::size_t depth) {
        if (!expect('{', "Expected '{'.")) {
            return false;
        }
        JsonValue object = JsonValue::makeObject();
        skipWhitespace();
        if (!atEnd() && peek() == '}') {
            advance();
            out = std::move(object);
            return true;
        }
        while (true) {
            skipWhitespace();
            if (atEnd() || peek() != '"') {
                fail("Expected an object key string.");
                return false;
            }
            std::string key;
            if (!parseString(key)) {
                return false;
            }
            if (object.has(key)) {
                fail("Duplicate object key '" + key + "'.");
                return false;
            }
            skipWhitespace();
            if (!expect(':', "Expected ':' after the object key.")) {
                return false;
            }
            skipWhitespace();
            JsonValue value;
            if (!parseValue(value, depth + 1)) {
                return false;
            }
            object.put(key, std::move(value));
            skipWhitespace();
            if (atEnd()) {
                fail("Unterminated object.");
                return false;
            }
            if (peek() == ',') {
                advance();
                continue;
            }
            if (peek() == '}') {
                advance();
                out = std::move(object);
                return true;
            }
            fail("Expected ',' or '}' in object.");
            return false;
        }
    }

    bool parseArray(JsonValue& out, std::size_t depth) {
        if (!expect('[', "Expected '['.")) {
            return false;
        }
        JsonValue array = JsonValue::makeArray();
        skipWhitespace();
        if (!atEnd() && peek() == ']') {
            advance();
            out = std::move(array);
            return true;
        }
        while (true) {
            skipWhitespace();
            JsonValue value;
            if (!parseValue(value, depth + 1)) {
                return false;
            }
            array.push(std::move(value));
            skipWhitespace();
            if (atEnd()) {
                fail("Unterminated array.");
                return false;
            }
            if (peek() == ',') {
                advance();
                continue;
            }
            if (peek() == ']') {
                advance();
                out = std::move(array);
                return true;
            }
            fail("Expected ',' or ']' in array.");
            return false;
        }
    }

    // Parses the string token at the opening quote; content is returned
    // decoded (escapes resolved, surrogates paired, raw control
    // characters rejected).
    bool parseString(std::string& out) {
        if (!expect('"', "Expected '\"'.")) {
            return false;
        }
        out.clear();
        while (!atEnd()) {
            const unsigned char c = static_cast<unsigned char>(peek());
            if (c == '"') {
                advance();
                return true;
            }
            if (c < 0x20) {
                fail("Unescaped control character in string.");
                return false;
            }
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                advance();
                continue;
            }
            advance();  // past backslash
            if (atEnd()) {
                fail("Unterminated string escape.");
                return false;
            }
            const char escape = peek();
            advance();
            switch (escape) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    unsigned int codeUnit = 0;
                    for (int i = 0; i < 4; ++i) {
                        if (atEnd()) {
                            fail("Unterminated \\u escape.");
                            return false;
                        }
                        const int digit = hexDigit(peek());
                        if (digit < 0) {
                            fail("Invalid \\u escape digit.");
                            return false;
                        }
                        codeUnit =
                            codeUnit * 16 + static_cast<unsigned int>(digit);
                        advance();
                    }
                    if (codeUnit >= 0xD800 && codeUnit <= 0xDBFF) {
                        // High surrogate: must be followed by a low one.
                        if (atEnd() || peek() != '\\') {
                            fail("Unpaired surrogate in string.");
                            return false;
                        }
                        advance();
                        if (atEnd() || peek() != 'u') {
                            fail("Unpaired surrogate in string.");
                            return false;
                        }
                        advance();
                        unsigned int low = 0;
                        for (int i = 0; i < 4; ++i) {
                            if (atEnd()) {
                                fail("Unterminated \\u escape.");
                                return false;
                            }
                            const int digit = hexDigit(peek());
                            if (digit < 0) {
                                fail("Invalid \\u escape digit.");
                                return false;
                            }
                            low = low * 16 + static_cast<unsigned int>(digit);
                            advance();
                        }
                        if (low < 0xDC00 || low > 0xDFFF) {
                            fail("Unpaired surrogate in string.");
                            return false;
                        }
                        const unsigned int codePoint =
                            0x10000 + ((codeUnit - 0xD800) << 10) +
                            (low - 0xDC00);
                        appendUtf8(out, codePoint);
                    } else if (codeUnit >= 0xDC00 && codeUnit <= 0xDFFF) {
                        fail("Unpaired surrogate in string.");
                        return false;
                    } else {
                        appendUtf8(out, codeUnit);
                    }
                    break;
                }
                default:
                    fail("Invalid escape sequence.");
                    return false;
            }
        }
        fail("Unterminated string.");
        return false;
    }

    bool parseNumber(JsonValue& out) {
        bool negative = false;
        if (!atEnd() && peek() == '-') {
            negative = true;
            advance();
        }
        if (atEnd() || !isDigit(peek())) {
            fail("Invalid number.");
            return false;
        }
        std::string integerDigits;
        if (peek() == '0') {
            advance();
            integerDigits.push_back('0');
            if (!atEnd() && isDigit(peek())) {
                fail("Leading zeros are not allowed.");
                return false;
            }
        } else {
            while (!atEnd() && isDigit(peek())) {
                integerDigits.push_back(peek());
                advance();
            }
        }

        std::string fractionDigits;
        if (!atEnd() && peek() == '.') {
            advance();
            const std::size_t start = pos_;
            while (!atEnd() && isDigit(peek())) {
                advance();
            }
            if (pos_ == start) {
                fail("Expected digits after the decimal point.");
                return false;
            }
            fractionDigits = text_.substr(start, pos_ - start);
        }

        int exponentSign = 1;
        std::string exponentDigits;
        if (!atEnd() && (peek() == 'e' || peek() == 'E')) {
            advance();
            if (!atEnd() && (peek() == '+' || peek() == '-')) {
                exponentSign = (peek() == '-') ? -1 : 1;
                advance();
            }
            const std::size_t start = pos_;
            while (!atEnd() && isDigit(peek())) {
                advance();
            }
            if (pos_ == start) {
                fail("Expected digits in the exponent.");
                return false;
            }
            exponentDigits = text_.substr(start, pos_ - start);
        }

        // Integer part as int64 (with overflow detection).
        std::int64_t integerPart = 0;
        bool integerOverflow = false;
        for (const char c : integerDigits) {
            const std::int64_t digit = static_cast<std::int64_t>(c - '0');
            if (integerPart >
                (std::numeric_limits<std::int64_t>::max() - digit) / 10) {
                integerOverflow = true;
                break;
            }
            integerPart = integerPart * 10 + digit;
        }

        const bool isDouble =
            !fractionDigits.empty() || !exponentDigits.empty();

        if (!isDouble) {
            if (integerOverflow) {
                // INT64_MIN is the one overflow case the grammar permits.
                if (negative && integerDigits == "9223372036854775808") {
                    out = JsonValue::makeInteger(
                        std::numeric_limits<std::int64_t>::min());
                    return true;
                }
                fail("Integer literal is out of range.");
                return false;
            }
            out = JsonValue::makeInteger(negative ? -integerPart
                                                  : integerPart);
            return true;
        }

        double value = 0.0;
        if (integerOverflow) {
            for (const char c : integerDigits) {
                value = value * 10.0 + static_cast<double>(c - '0');
            }
        } else {
            value = static_cast<double>(integerPart);
        }
        double scale = 0.1;
        for (const char c : fractionDigits) {
            value += static_cast<double>(c - '0') * scale;
            scale /= 10.0;
        }
        int exponent = 0;
        for (const char c : exponentDigits) {
            if (exponent > 400) {
                exponent = 401;
                break;
            }
            exponent = exponent * 10 + static_cast<int>(c - '0');
        }
        if (exponent > 400) {
            fail("Number is out of range.");
            return false;
        }
        scaleByPowerOfTen(value, exponentSign * exponent);
        if (!std::isfinite(value)) {
            fail("Number is out of range.");
            return false;
        }
        out = JsonValue::makeDouble(negative ? -value : value);
        return true;
    }
};

} // namespace

JsonValue JsonValue::makeNull() { return JsonValue(); }

JsonValue JsonValue::makeBoolean(bool value) {
    JsonValue json;
    json.type_ = Type::Boolean;
    json.boolean_ = value;
    return json;
}

JsonValue JsonValue::makeInteger(std::int64_t value) {
    JsonValue json;
    json.type_ = Type::Integer;
    json.integer_ = value;
    return json;
}

JsonValue JsonValue::makeDouble(double value) {
    JsonValue json;
    json.type_ = Type::Double;
    json.double_ = value;
    return json;
}

JsonValue JsonValue::makeString(std::string value) {
    JsonValue json;
    json.type_ = Type::String;
    json.string_ = std::move(value);
    return json;
}

JsonValue JsonValue::makeArray() {
    JsonValue json;
    json.type_ = Type::Array;
    return json;
}

JsonValue JsonValue::makeObject() {
    JsonValue json;
    json.type_ = Type::Object;
    return json;
}

std::optional<bool> JsonValue::asBoolean() const {
    if (type_ != Type::Boolean) {
        return std::nullopt;
    }
    return boolean_;
}

std::optional<std::int64_t> JsonValue::asInteger() const {
    if (type_ != Type::Integer) {
        return std::nullopt;
    }
    return integer_;
}

std::optional<double> JsonValue::asNumber() const {
    if (type_ == Type::Integer) {
        return static_cast<double>(integer_);
    }
    if (type_ == Type::Double) {
        return double_;
    }
    return std::nullopt;
}

const std::string* JsonValue::asString() const {
    return type_ == Type::String ? &string_ : nullptr;
}

const std::vector<JsonValue>* JsonValue::asArray() const {
    return type_ == Type::Array ? &array_ : nullptr;
}

const std::map<std::string, JsonValue>* JsonValue::asObject() const {
    return type_ == Type::Object ? &object_ : nullptr;
}

const JsonValue* JsonValue::find(const std::string& key) const {
    if (type_ != Type::Object) {
        return nullptr;
    }
    const auto it = object_.find(key);
    return it == object_.end() ? nullptr : &it->second;
}

bool JsonValue::has(const std::string& key) const {
    return find(key) != nullptr;
}

const std::vector<std::string>& JsonValue::keys() const {
    return keyOrder_;
}

std::size_t JsonValue::size() const {
    if (type_ == Type::Array) {
        return array_.size();
    }
    if (type_ == Type::Object) {
        return keyOrder_.size();
    }
    return 0;
}

void JsonValue::push(JsonValue value) {
    array_.push_back(std::move(value));
}

void JsonValue::put(const std::string& key, JsonValue value) {
    const auto inserted = object_.emplace(key, std::move(value));
    if (inserted.second) {
        keyOrder_.push_back(key);
    } else {
        inserted.first->second = std::move(value);
    }
}

std::string JsonValue::serialize() const {
    std::string out;
    out.reserve(128);
    appendSerialized(out);
    return out;
}

void JsonValue::appendSerialized(std::string& out) const {
    switch (type_) {
        case Type::Null:
            out += "null";
            break;
        case Type::Boolean:
            out += boolean_ ? "true" : "false";
            break;
        case Type::Integer:
            out += std::to_string(integer_);
            break;
        case Type::Double:
            appendShortestRoundTrip(out, double_);
            break;
        case Type::String:
            appendSerializedString(out, string_);
            break;
        case Type::Array:
            out.push_back('[');
            for (std::size_t i = 0; i < array_.size(); ++i) {
                if (i > 0) {
                    out.push_back(',');
                }
                array_[i].appendSerialized(out);
            }
            out.push_back(']');
            break;
        case Type::Object:
            out.push_back('{');
            for (std::size_t i = 0; i < keyOrder_.size(); ++i) {
                if (i > 0) {
                    out.push_back(',');
                }
                appendSerializedString(out, keyOrder_[i]);
                out.push_back(':');
                const auto it = object_.find(keyOrder_[i]);
                it->second.appendSerialized(out);
            }
            out.push_back('}');
            break;
    }
}

void JsonValue::appendSerializedString(std::string& out,
                                       const std::string& value) {
    static const char kHex[] = "0123456789abcdef";
    out.push_back('"');
    for (const char c : value) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    out += "\\u00";
                    out.push_back(kHex[(c >> 4) & 0x0F]);
                    out.push_back(kHex[c & 0x0F]);
                } else {
                    out.push_back(c);
                }
        }
    }
    out.push_back('"');
}

bool parseJson(const std::string& text,
               JsonValue& out,
               JsonParseError& error) {
    JsonParser parser(text);
    return parser.run(out, error);
}

} // namespace api
} // namespace ahs