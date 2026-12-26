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

#include <fmt/printf.h>
#include <sstream>
#include <string>
#include <vector>

namespace StringUtils {
std::string hash(const std::string &input);
std::string getBestMatch(const std::vector<std::string> &words, const std::string &current);
std::string sanitize(std::string_view text, bool toLower = false, bool removeControlChars = true);
// returns the value if it's specified, else the default value
std::string getValue(const char *value, const std::string &defaultValue = "");
std::string getValue(const std::string &value, const std::string &defaultValue = "");

template <typename... Targs> std::string format(const std::string &format, const Targs &...Fargs) {
  try {
    return fmt::sprintf(format, Fargs...);
  } catch (const fmt::v10::format_error &e) {
#ifdef _DEBUG
    return "^3" + std::string(__func__) + ": ^7" + e.what() + "\n";
#else
    return "^3" + std::string(__func__) + ": ^7" + e.what() + ", please report this error to the developers.\n";
#endif
  }
}

std::string trimStart(const std::string &input);
std::string trimEnd(const std::string &input);
std::string trim(const std::string &input);

std::vector<std::string> wrapWords(const std::string &input, char separator, size_t maxLength);

template <typename T> std::string getPluralizedString(const T &val, const std::string &str) {
  return std::to_string(val) + " " + str + (val == 1 ? "" : "s");
}

std::string getSecondsString(const int &seconds);
std::string getMinutesString(const int &minutes);
std::string getHoursString(const int &hours);
std::string getDaysString(const int &days);
std::string getWeeksString(const int &weeks);
std::string getMonthsString(const int &months);
std::string getYearsString(const int &years);

std::string toLowerCase(const std::string &input);
std::string toUpperCase(const std::string &input);
std::string eraseLast(const std::string &input, const std::string &substring);

template <typename T> std::string join(const T &v, const std::string &delim) {
  std::ostringstream s;
  for (const auto &i : v) {
    if (&i != &v[0]) {
      s << delim;
    }
    s << i;
  }
  return s.str();
}

std::vector<std::string> split(const std::string &input, const std::string &delimiter);
void replaceAll(std::string &input, const std::string &from, const std::string &to);

// replaces all occurrences of specified character
// and the following N characters in the string
// substitution will "eat" the substitution character, so it does need to
// be accounted for when defining how many characters to replace
void stringSubstitute(std::string &input, char character, const std::string &replacement, size_t numChars);

bool startsWith(const std::string &str, const std::string &prefix);
bool endsWith(const std::string &str, const std::string &suffix);

template <typename T> bool contains(const std::string &str, const T &text) {
  return str.find(text) != std::string::npos;
}

// true if string is empty or contains just whitespace
bool isWhiteSpace(std::string_view s);

// case-insensitive string comparison, optionally with sanitized strings
bool iEqual(std::string_view str1, std::string_view str2, bool sanitized = false);

// Counts the padding needed to reach 'targetPadding' when using
// format specifiers like '%-20s' with text that contains ET color codes
int32_t countExtraPadding(const std::string &input, int32_t targetPadding);

// removes any leading and trailing zeroes from a number
// always returns at least 0 even if there are no significant numbers
// e.g. 0000.0000 returns 0
// this expects a valid integer/floating point string as an input
// if input is invalid, returns an empty string
std::string normalizeNumberString(const std::string &input);

// if input contains only chars to remove, result is empty string
void removeTrailingChars(std::string &str, char charToRemove);

// if input contains only chars to remove, result is empty string
void removeLeadingChars(std::string &str, char charToRemove);

// true if the character in the given index is a color string
// std::string version of Q_IsColorString macro from q_shared.h
bool isColorString(std::string_view str, size_t idx);

// truncates a string, preserving any color codes in the string
// color codes are excluded from the truncation length, so this can be used
// to truncate colored strings to display only a certain number of characters
// e.g. truncate("^1foo^2bar", 3) -> "^1foo"
std::string truncate(const std::string &str, size_t len);

// joins arguments into the argument string of a console command,
// so that each one stays a single argument and none of them can start
// another command (with a ';' outside of quotes or a line break)
std::string joinCommandArgs(const std::vector<std::string> &args);

// decodes the Quoted-Printable like encoding of the 'enc_' chat commands,
// malformed escape sequences are dropped
std::string decodeQP(const std::string &str);

// makes decoded text safe to use as a command argument: the engine's
// tokenizer never leaves a quote or a line break inside an argument, so the
// code that handles arguments does not expect them. Control characters are
// removed and quotes are replaced with apostrophes
std::string sanitizeCommandArg(const std::string &arg);

// removes a file extension from the string
// if string contains no file extenstion, no modification is made
void stripExtension(std::string &str);

// sorts strings either with case sensitivity or insensitivity
// identical strings are kept in order
template <typename T> void sortStrings(T &v, const bool noCase) {
  std::sort(v.begin(), v.end(), [&](const std::string &lhs, const std::string &rhs) {
    if (noCase) {
      return StringUtils::toUpperCase(lhs) < StringUtils::toUpperCase(rhs);
    } else {
      return lhs < rhs;
    }
  });
}

void stripLocalizationMarkers(std::string &str);

// escapes color codes in a string that contains carets,
// which are not meant to be used as color codes
void escapeColorCodes(std::string &str, char escapeColor);
} // namespace StringUtils
