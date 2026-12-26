#include <gtest/gtest.h>

#include "../src/game/etj_time_utilities.h"

class TimeUtilitiesTests : public testing::Test {
  void SetUp() override {}

  void TearDown() override {}
};

TEST_F(TimeUtilitiesTests, Date_fromString_shouldParseDateCorrectly) {
  TimeUtils::Date expected{2021, 3, 5};
  ASSERT_EQ(TimeUtils::Date::fromString("2021-03-05"), expected);
}

TEST_F(TimeUtilitiesTests, Date_fromString_shouldThrowIfDateIsNotNumerical) {
  ASSERT_THROW(TimeUtils::Date::fromString("foobar"), std::invalid_argument);
}

TEST_F(TimeUtilitiesTests, Date_fromString_shouldThrowIfDayIsMissing) {
  ASSERT_THROW(TimeUtils::Date::fromString("2021-03"), std::invalid_argument);
}

TEST_F(TimeUtilitiesTests, Time_fromInt_shouldConvertTimestampToUTC) {
  const auto time = TimeUtils::Time::fromInt(86400 + 3600 + 60 + 1);

  ASSERT_EQ(time.toDateTimeString(), "1970-01-02 01:01:01");
}
