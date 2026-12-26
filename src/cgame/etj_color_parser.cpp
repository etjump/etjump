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

#include "etj_color_parser.h"

#include <cstdlib>

#include "../game/etj_string_utilities.h"

namespace ETJump {
void ColorParser::parseColorString(const std::string &colorString, vec4_t &color) {
  Vector4Set(color, 0.0f, 0.0f, 0.0f, 1.0); // set defaults

  std::string token{StringUtils::toLowerCase(StringUtils::trim(colorString))};

  if (std::regex_match(token, alphaRegex)) {
    parseNamedColorString(token, color);
    return;
  }

  if (std::regex_match(token, digitRegex)) {
    parseRGBAValuedColorString(token, color);
    normalizeColorIfRequired(color);
  } else if (std::regex_match(token, hexedRegex)) {
    parseHexValuedColorString(token.substr(2, 8), color);
  } else if (std::regex_match(token, hashdRegex)) {
    parseHexValuedColorString(token.substr(1, 8), color);
  }
}

void ColorParser::parseNamedColorString(const std::string &token, vec4_t &color) {
  const auto it = validColorNames.find(token);

  // no-op on invalid token, don't change anything (defaults to black)
  if (it == validColorNames.cend()) {
    // exclude error message on tests
#if defined(CGAMEDLL) || defined(UIDLL)
    std::string msg = StringUtils::format("Invalid color name ^3'%s'^7, valid color names are:\n", token);

    for (const auto &[name, rgba] : validColorNames) {
      msg += StringUtils::format(" %-10s (%.2f %.2f %.2f)\n", name, (*rgba)[0], (*rgba)[1], (*rgba)[2]);
    }

    Com_Printf("%s", msg.c_str());
#endif

    return;
  }

  VectorCopy(*it->second, color);
}

void ColorParser::parseRGBAValuedColorString(const std::string &colorString, vec4_t &color) {
  std::istringstream tokenStream{colorString};
  std::string token;
  int32_t colorChannel = 0;

  while (tokenStream >> token) {
    if (colorChannel > 3) {
      break;
    }

    // std::stof throws on values that are out of range for a float
    const auto value    = std::min(std::max(std::strtof(token.c_str(), nullptr), 0.f), 255.0f);
    color[colorChannel] = value;
    colorChannel++;
  }
}

void ColorParser::parseHexValuedColorString(const std::string &token, vec4_t &color) {
  const int64_t colorValue  = std::stoll(token, nullptr, 16);
  const size_t channelCount = ((token.size() - 1) >> 1) + 1;
  const size_t maxShift     = 8 * channelCount;

  for (size_t i = 0; i < channelCount; i++) {
    color[i] = static_cast<float>((colorValue >> (maxShift - 8 * (i + 1))) & 0xff) / 255.f;
  }
}

void ColorParser::normalizeColorIfRequired(vec4_t &v) {
  float max = 0.f;
  for (auto i = 0; i < 3; i++) {
    max = std::max(v[i], max);
  }

  // non-normalized color
  if (max > 1.0f) {
    for (auto i = 0; i < 3; i++) {
      v[i] /= 255.f;
    }
  }

  // handle alpha separately
  if (v[3] > 1.0) {
    v[3] /= 255.f;
  }
}

} // namespace ETJump
