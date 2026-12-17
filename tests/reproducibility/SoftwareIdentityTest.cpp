#include <gtest/gtest.h>
#include "../../src/reproducibility/SoftwareIdentity.h"

using namespace ahs::reproducibility;

TEST(SoftwareIdentityTest, CurrentIsNotEmpty) {
    auto id = SoftwareIdentity::current();
    EXPECT_FALSE(id.projectVersion.empty());
    EXPECT_FALSE(id.compiler.empty());
    EXPECT_FALSE(id.cppStandard.empty());
    EXPECT_FALSE(id.os.empty());
    // gitCommit may be unknown in some envs, but should not be empty
    EXPECT_FALSE(id.gitCommit.empty());
    EXPECT_FALSE(id.buildTimestamp.empty());
}

TEST(SoftwareIdentityTest, CanonicalExcludesTimestamp) {
    auto a = SoftwareIdentity::current();
    auto b = SoftwareIdentity::current();
    // Even if timestamps differ, canonical should be same if other fields same
    // Force same values except timestamp
    b.buildTimestamp = "2099-01-01T00:00:00Z";
    EXPECT_EQ(a.canonicalString(), b.canonicalString().substr(0, a.canonicalString().size()) == a.canonicalString() ? a.canonicalString() : "");
    // Actually test that canonical does not contain timestamp
    EXPECT_EQ(a.canonicalString().find("buildTimestamp"), std::string::npos);
    EXPECT_NE(a.toString().find("buildTimestamp"), std::string::npos);
}

TEST(SoftwareIdentityTest, ToStringContainsAllFields) {
    auto id = SoftwareIdentity::current();
    auto s = id.toString();
    EXPECT_NE(s.find("projectVersion"), std::string::npos);
    EXPECT_NE(s.find("gitCommit"), std::string::npos);
    EXPECT_NE(s.find("compiler"), std::string::npos);
}
