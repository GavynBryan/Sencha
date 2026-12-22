#include <assets/data/DataSourceScope.h>

#include <gtest/gtest.h>

#include <memory>
#include <utility>

TEST(DataSourceScope, KeepsTheReaderItWasGivenAlive)
{
    auto token = std::make_shared<int>(0);
    const std::weak_ptr<int> alive = token;
    DataSourceScope scope{ DataRootProvider([held = std::move(token)](std::string_view) {
        return DataSourceRoot{ JsonValue(true), {} };
    }) };
    ASSERT_FALSE(alive.expired());
    EXPECT_NE(scope.Reader()("asset://any.sdata").Root, nullptr);
}
