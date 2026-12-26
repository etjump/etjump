/*
 * MIT License
 *
 * Copyright (c) 2026 ETJump team <zero@etjump.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#pragma once

#include <array>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <string>

#include "etj_string_utilities.h"
#include "q_shared.h"

#ifdef GAMEDLL
  #include "etj_log.h"
#else
void QDECL Com_Printf(const char *msg, ...);
#endif

namespace TimeUtils {
// 'std::localtime' and 'std::gmtime' return a pointer to a shared static
// buffer, which is not safe, as times are read on worker threads as well
inline std::tm toCalendarTime(const std::time_t time, const bool localtime) {
  std::tm result{};

#ifdef _WIN32
  if (localtime) {
    localtime_s(&result, &time);
  } else {
    gmtime_s(&result, &time);
  }
#else
  if (localtime) {
    localtime_r(&time, &result);
  } else {
    gmtime_r(&time, &result);
  }
#endif

  return result;
}

struct Clock {
  int hours;
  int min;
  int sec;
  int ms;
};

struct Date {
  bool operator==(const Date &other) const {
    return year == other.year && mon == other.mon && day == other.day;
  }

  bool operator!=(const Date &other) const {
    return !(*this == other);
  }

  bool operator<(const Date &other) const {
    if (year < other.year)
      return true;
    if (year > other.year)
      return false;

    if (mon < other.mon)
      return true;
    if (mon > other.mon)
      return false;

    return day < other.day;
  }

  bool operator>(const Date &other) const {
    return other < *this;
  }

  bool operator<=(const Date &other) const {
    return !(other < *this);
  }

  bool operator>=(const Date &other) const {
    return !(*this < other);
  }

  static Date fromString(const std::string &dateString) {
    std::string format = "%Y-%m-%d";
    Date date{};
    std::istringstream ss(dateString);

    std::tm t = {};
    ss >> std::get_time(&t, format.c_str());

    if (ss.fail()) {
      throw std::invalid_argument(StringUtils::format("`%s` does not match to format `%s`", dateString, format));
    }

    if (t.tm_year < 70) {
      throw std::invalid_argument(StringUtils::format("`%s` has to be above year 1970", dateString));
    }

    if (t.tm_mday < 1) {
      throw std::invalid_argument(StringUtils::format("Day should be defined"));
    }

    date.year = t.tm_year + 1900;
    date.mon  = t.tm_mon + 1;
    date.day  = t.tm_mday;

    // Parse the date string using std::get_time
    return date;
  }

  std::string toDateString() const {
    return StringUtils::format("%04d-%02d-%02d", this->year, this->mon, this->day);
  }

  int year{}; // year
  int mon{};  // month
  int day{};  // day of the month
  std::array<std::string, 12> abbrevMonths = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
};

struct Time {
  Clock clock{};
  Date date{};

  bool operator==(const Time &other) const {
    return (clock.hours == other.clock.hours && clock.min == other.clock.min && clock.sec == other.clock.sec &&
            clock.ms == other.clock.ms && date.year == other.date.year && date.mon == other.date.mon &&
            date.day == other.date.day);
  }

  bool operator!=(const Time &other) const {
    return !(*this == other);
  }

  bool operator<(const Time &other) const {
    if (date.year != other.date.year) {
      return date.year < other.date.year;
    }
    if (date.mon != other.date.mon) {
      return date.mon < other.date.mon;
    }
    if (date.day != other.date.day) {
      return date.day < other.date.day;
    }
    if (clock.hours != other.clock.hours) {
      return clock.hours < other.clock.hours;
    }
    if (clock.min != other.clock.min) {
      return clock.min < other.clock.min;
    }
    if (clock.sec != other.clock.sec) {
      return clock.sec < other.clock.sec;
    }
    return clock.ms < other.clock.ms;
  }

  bool operator<=(const Time &other) const {
    return (*this < other) || (*this == other);
  }

  bool operator>(const Time &other) const {
    return !(*this <= other);
  }

  bool operator>=(const Time &other) const {
    return !(*this < other);
  }

  std::string toDateTimeString() const {
    return StringUtils::format("%04d-%02d-%02d %02d:%02d:%02d", this->date.year, this->date.mon, this->date.day,
                               this->clock.hours, this->clock.min, this->clock.sec);
  }

  // date with abbreviated month, e.g. 01 Jan 1970
  std::string toAbbrevMonthDateString() const {
    return StringUtils::format("%02d %s %04d", this->date.day, date.abbrevMonths[this->date.mon - 1], this->date.year);
  }

  static Time fromInt(int input) {
    const tm t = toCalendarTime(input, false);

    Time time;
    time.date.year = t.tm_year + 1900;
    time.date.mon  = t.tm_mon + 1;
    time.date.day  = t.tm_mday;

    time.clock.hours = t.tm_hour;
    time.clock.min   = t.tm_min;
    time.clock.sec   = t.tm_sec;

    return time;
  }

  // https://en.cppreference.com/w/cpp/io/manip/get_time
  // if parsing fails, returns timestamp from '1900-01-01 00:00:00'
  static Time fromString(const std::string &input, const std::string &format = "%Y-%m-%d %H:%M:%S") {
    std::istringstream ss(input);
    std::tm t = {};
    ss >> std::get_time(&t, format.c_str());

    if (ss.fail()) {
      const std::string err = StringUtils::format("%s: Failed to parse timestamp string '%s' in given "
                                                  "format '%s', using default timestamp.",
                                                  __func__, input, format);
#ifdef GAMEDLL
      // this is also called on worker threads, which must not call into the engine
      ETJump::Log("time").error("%s", err);
#elif defined(CGAMEDLL) || defined(UIDLL)
      Com_Printf("%s\n", err.c_str());
#else
      // unit tests have no engine print sink to report to
      (void)err;
#endif

      t = {};
      std::istringstream defaultTime("1900-01-01 00:00:00");
      defaultTime >> std::get_time(&t, "%Y-%m-%d %H:%M:%S");
    }

    Time time;
    time.date.year = t.tm_year + 1900;
    time.date.mon  = t.tm_mon + 1;
    time.date.day  = t.tm_mday;

    time.clock.hours = t.tm_hour;
    time.clock.min   = t.tm_min;
    time.clock.sec   = t.tm_sec;

    return time;
  }

  static Time fromDate(const Date &date) {
    Time time;
    time.date.year = date.year;
    time.date.mon  = date.mon;
    time.date.day  = date.day;

    time.clock = {};

    return time;
  }
};

int64_t getCurrentTimestamp();
Clock getCurrentClock(bool localtime);
Clock toClock(int64_t timestamp, bool useHours);
Date getCurrentDate(bool localtime);
Time getCurrentTime(bool localtime);

std::string millisToString(int millis);
std::string diffToString(int selfTime, int otherTime);
} // namespace TimeUtils
