#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <string>

#include "src/api/ApiJson.h"

namespace ahs {
namespace api {
namespace {

class ApiJsonTest : public ::testing::Test {
protected:
    static JsonValue parseOk(const std::string& text) {
        JsonValue value;
        JsonParseError error;
        EXPECT_TRUE(parseJson(text, value, error))
            << "unexpected parse failure for: " << text << " ("
            << error.message << " at " << error.line << ":" << error.column
            << ")";
        return value;
    }

    static void expectParseError(const std::string& text) {
        JsonValue value;
        JsonParseError error;
        EXPECT_FALSE(parseJson(text, value, error))
            << "expected a parse failure for: " << text;
        EXPECT_FALSE(error.message.empty());
    }
};

TEST_F(ApiJsonTest, ParsesNull) {
    const JsonValue value = parseOk("null");
    EXPECT_TRUE(value.isNull());
    EXPECT_EQ("null", value.serialize());
}

TEST_F(ApiJsonTest, ParsesBooleans) {
    const JsonValue trueValue = parseOk("true");
    EXPECT_TRUE(trueValue.isBoolean());
    EXPECT_EQ(true, trueValue.asBoolean());
    const JsonValue falseValue = parseOk("false");
    EXPECT_FALSE(falseValue.asBoolean().value_or(true));
    EXPECT_EQ("false", falseValue.serialize());
}

TEST_F(ApiJsonTest, ParsesIntegers) {
    EXPECT_EQ(0, parseOk("0").asInteger());
    EXPECT_EQ(0, parseOk("-0").asInteger());
    EXPECT_EQ(42, parseOk("42").asInteger());
    EXPECT_EQ(-17, parseOk("-17").asInteger());
    EXPECT_EQ(std::numeric_limits<std::int64_t>::max(),
              parseOk("9223372036854775807").asInteger());
    EXPECT_EQ(std::numeric_limits<std::int64_t>::min(),
              parseOk("-9223372036854775808").asInteger());
    EXPECT_EQ("42", parseOk("42").serialize());
}

TEST_F(ApiJsonTest, ParsesDoubles) {
    EXPECT_DOUBLE_EQ(1.5, parseOk("1.5").asNumber().value());
    EXPECT_DOUBLE_EQ(-2.5, parseOk("-2.5").asNumber().value());
    EXPECT_DOUBLE_EQ(1000.0, parseOk("1e3").asNumber().value());
    EXPECT_DOUBLE_EQ(150.0, parseOk("1.5e2").asNumber().value());
    EXPECT_DOUBLE_EQ(0.0025, parseOk("2.5e-3").asNumber().value());
    EXPECT_DOUBLE_EQ(0.001, parseOk("0.001").asNumber().value());
    EXPECT_DOUBLE_EQ(1.36333, parseOk("1.36333").asNumber().value());
}

TEST_F(ApiJsonTest, ParsesStrings) {
    EXPECT_EQ("hello", *parseOk("\"hello\"").asString());
    EXPECT_EQ("", *parseOk("\"\"").asString());
    EXPECT_EQ("a\"b\\c\nd", *parseOk("\"a\\\"b\\\\c\\nd\"").asString());
    EXPECT_EQ("\t\r", *parseOk("\"\\t\\r\"").asString());
}

TEST_F(ApiJsonTest, ParsesUnicodeEscapes) {
    EXPECT_EQ("\xC3\xA9", *parseOk("\"\\u00e9\"").asString());
    EXPECT_EQ("\xE2\x82\xAC", *parseOk("\"\\u20ac\"").asString());
    EXPECT_EQ("\xF0\x9F\x98\x80",
              *parseOk("\"\\ud83d\\ude00\"").asString());
    EXPECT_EQ("\xE2\x82\xAC", *parseOk("\"\xE2\x82\xAC\"").asString());
}

TEST_F(ApiJsonTest, RejectsMalformedStrings) {
    expectParseError("\"abc");       // unterminated
    expectParseError("\"a\\");       // unterminated escape
    expectParseError("\"\\x\"");     // invalid escape
    expectParseError("\"\\uZZZZ\""); // invalid hex
    expectParseError("\"\\u00e\"");  // short escape
    expectParseError("\"\\uD800\"");  // lone high surrogate
    expectParseError("\"\\uDC00\"");  // lone low surrogate
    expectParseError("\"\\uD800\\u0041\"");  // high not followed by low
    expectParseError("\"a\nb\"");    // raw control character
    expectParseError("\"a\x01\"");   // raw control character
}

TEST_F(ApiJsonTest, ParsesArrays) {
    const JsonValue array = parseOk(" [ 1 , \"two\" , null , true ] ");
    ASSERT_TRUE(array.isArray());
    ASSERT_EQ(4, array.size());
    EXPECT_EQ(1, (*array.asArray())[0].asInteger());
    EXPECT_EQ("two", *(*array.asArray())[1].asString());
    EXPECT_TRUE((*array.asArray())[2].isNull());
    EXPECT_TRUE((*array.asArray())[3].asBoolean().value());
    EXPECT_EQ("[1,\"two\",null,true]", array.serialize());
}

TEST_F(ApiJsonTest, ParsesEmptyContainers) {
    EXPECT_TRUE(parseOk("{}").isObject());
    EXPECT_EQ(0, parseOk("{}").size());
    EXPECT_TRUE(parseOk("[]").isArray());
    EXPECT_EQ(0, parseOk("[]").size());
}

TEST_F(ApiJsonTest, ObjectKeysKeepInsertionOrder) {
    const JsonValue object = parseOk("{ \"b\": 2, \"a\": 1, \"c\": 3 }");
    ASSERT_TRUE(object.isObject());
    const std::vector<std::string>& keys = object.keys();
    ASSERT_EQ(3, keys.size());
    EXPECT_EQ("b", keys[0]);
    EXPECT_EQ("a", keys[1]);
    EXPECT_EQ("c", keys[2]);
    EXPECT_EQ("{\"b\":2,\"a\":1,\"c\":3}", object.serialize());
    EXPECT_TRUE(object.has("a"));
    EXPECT_EQ(1, object.find("a")->asInteger());
    EXPECT_EQ(nullptr, object.find("missing"));
}

TEST_F(ApiJsonTest, ParsesNestedDocuments) {
    const JsonValue document = parseOk(
        "{ \"scheduler\": \"phase17\", \"cores\": 2, "
        "\"workload\": { \"tasks\": [ { \"id\": 1, \"phases\": "
        "[ { \"type\": \"CPU\", \"duration\": 8 } ] } ] } }");
    ASSERT_TRUE(document.isObject());
    EXPECT_EQ("phase17",
              *document.find("scheduler")->asString());
    EXPECT_EQ(2, document.find("cores")->asInteger());
    const JsonValue* workload = document.find("workload");
    ASSERT_NE(nullptr, workload);
    const JsonValue* tasks = workload->find("tasks");
    ASSERT_NE(nullptr, tasks);
    const JsonValue* first = &(*tasks->asArray())[0];
    EXPECT_EQ(1, first->find("id")->asInteger());
    const JsonValue* phases = first->find("phases");
    EXPECT_EQ("CPU", *(*phases->asArray())[0].find("type")->asString());
}

TEST_F(ApiJsonTest, RoundTripIsByteStable) {
    const std::string documents[] = {
        "{}",
        "[]",
        "null",
        "{\"a\":[1,2,3],\"b\":{\"c\":\"d\"},\"e\":true,\"f\":null}",
        "{\"scheduler\":\"rr\",\"quantum\":7,\"workload\":{}}",
        "[0,-1,1.5,2.5e-3,\"\\u00e9\\n\",false]",
    };
    for (const std::string& text : documents) {
        const JsonValue value = parseOk(text);
        const std::string serialized = value.serialize();
        EXPECT_EQ(serialized, parseOk(serialized).serialize());
    }
}

TEST_F(ApiJsonTest, WhitespaceIsIgnored) {
    const JsonValue value = parseOk(" \t\r\n { } \n\t ");
    EXPECT_TRUE(value.isObject());
    EXPECT_EQ("{}", value.serialize());
}

TEST_F(ApiJsonTest, RejectsMalformedDocuments) {
    expectParseError("");
    expectParseError("{");
    expectParseError("}");
    expectParseError("[");
    expectParseError("x");
    expectParseError("{a:1}");
    expectParseError("{'a':1}");
    expectParseError("{\"a\"}");
    expectParseError("{\"a\":}");
    expectParseError("{\"a\":1,}");
    expectParseError("{\"a\":1,, \"b\":2}");
    expectParseError("{\"a\":1 \"b\":2}");
    expectParseError("{\"a\":1,\"b\":2");
    expectParseError("[1,]");
    expectParseError("[,1]");
    expectParseError("[1 2]");
    expectParseError("01");
    expectParseError("-01");
    expectParseError("1.");
    expectParseError(".5");
    expectParseError("+1");
    expectParseError("1e");
    expectParseError("1e+");
    expectParseError("-");
    expectParseError("--1");
    expectParseError("tru");
    expectParseError("truex");
    expectParseError("nullx");
    expectParseError("{\"a\":1} x");
    expectParseError("1 2");
    expectParseError("9223372036854775808");
    expectParseError("1e400");
    expectParseError("1e-4000");
}

TEST_F(ApiJsonTest, RejectsDuplicateObjectKeys) {
    expectParseError("{\"a\":1,\"a\":2}");
}

TEST_F(ApiJsonTest, RejectsExcessiveNesting) {
    std::string deep(300, '[');
    deep.append(300, ']');
    expectParseError(deep);
    std::string shallow(100, '[');
    shallow.append(100, ']');
    EXPECT_TRUE(parseOk(shallow).isArray());
}

TEST_F(ApiJsonTest, IntegerTypeIsExact) {
    const JsonValue integer = parseOk("1");
    ASSERT_TRUE(integer.isInteger());
    ASSERT_TRUE(integer.asInteger().has_value());
    const JsonValue decimal = parseOk("1.0");
    ASSERT_TRUE(decimal.isDouble());
    EXPECT_FALSE(decimal.asInteger().has_value());
    EXPECT_DOUBLE_EQ(1.0, decimal.asNumber().value());
    EXPECT_DOUBLE_EQ(1.0, integer.asNumber().value());
    EXPECT_EQ(nullptr, integer.asString());
    EXPECT_EQ(std::nullopt, integer.asBoolean());
}

TEST_F(ApiJsonTest, ProgrammaticConstruction) {
    JsonValue document = JsonValue::makeObject();
    document.put("status", JsonValue::makeString("ok"));
    JsonValue inner = JsonValue::makeObject();
    inner.put("code", JsonValue::makeString("invalid_quantum"));
    inner.put("count", JsonValue::makeInteger(-3));
    document.put("error", std::move(inner));
    EXPECT_EQ("{\"status\":\"ok\",\"error\":{\"code\":\"invalid_quantum\","
              "\"count\":-3}}",
              document.serialize());
    JsonValue array = JsonValue::makeArray();
    array.push(JsonValue::makeBoolean(false));
    array.push(JsonValue::makeNull());
    EXPECT_EQ("[false,null]", array.serialize());
}

TEST_F(ApiJsonTest, SerializationEscapesDeterministically) {
    EXPECT_EQ("\"a\\\"b\\\\c\\nd\\re\\tf\\u0001\"",
              JsonValue::makeString("a\"b\\c\nd\re\tf\x01").serialize());
    // Non-ASCII bytes pass through unescaped (same as the Phase 18 writer).
    EXPECT_EQ("\"\xC3\xA9\"",
              JsonValue::makeString("\xC3\xA9").serialize());
    EXPECT_EQ("null", JsonValue::makeDouble(
                          std::numeric_limits<double>::infinity())
                          .serialize());
    EXPECT_EQ("null",
              JsonValue::makeDouble(
                  std::numeric_limits<double>::quiet_NaN())
                  .serialize());
    EXPECT_EQ("1.36333", JsonValue::makeDouble(1.36333).serialize());
    EXPECT_EQ("150", JsonValue::makeDouble(150.0).serialize());
}

TEST_F(ApiJsonTest, SerializationUsesCanonicalNumberForms) {
    EXPECT_EQ("1000", JsonValue::makeDouble(1e3).serialize());
    EXPECT_EQ("0.0025", JsonValue::makeDouble(2.5e-3).serialize());
    EXPECT_EQ("-0.25", JsonValue::makeDouble(-0.25).serialize());
    EXPECT_EQ("0", JsonValue::makeDouble(0.0).serialize());
}

} // namespace
} // namespace api
} // namespace ahs