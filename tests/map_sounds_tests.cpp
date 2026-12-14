#include <gtest/gtest.h>

#include "../src/cgame/etj_map_sounds.h"

using namespace ETJump::MapSounds;

static constexpr int GRASS = 3;
static constexpr int WATER = 5;

TEST(MapSoundsTests, parse_ShouldReadFootstepPaths) {
  const auto result = parse(R"(
[footsteps.grass]
step1 = "sound/a1.wav"
step4 = "sound/a4.wav"
jump = "sound/a_jump.wav"

[footsteps.water]
step2 = "sound/w2.wav"
)");

  EXPECT_TRUE(result.warnings.empty());
  EXPECT_EQ(result.footsteps[GRASS].steps[0], "sound/a1.wav");
  EXPECT_EQ(result.footsteps[GRASS].steps[1], "");
  EXPECT_EQ(result.footsteps[GRASS].steps[3], "sound/a4.wav");
  EXPECT_EQ(result.footsteps[GRASS].jump, "sound/a_jump.wav");
  EXPECT_EQ(result.footsteps[WATER].steps[1], "sound/w2.wav");
  EXPECT_EQ(result.footsteps[0].steps[0], "");
}

TEST(MapSoundsTests, parse_ShouldWarnAboutUnknownEntries) {
  const auto result = parse(R"(
[footstep.grass]
step1 = "sound/a1.wav"

[footsteps.lava]
step1 = "sound/l1.wav"

[footsteps.grass]
step5 = "sound/a5.wav"
jump = 1
)");

  EXPECT_EQ(result.warnings.size(), 4);
  EXPECT_EQ(result.footsteps[GRASS].jump, "");
}

TEST(MapSoundsTests, parse_ShouldWarnOnSyntaxError) {
  const auto result = parse("[footsteps.grass\nstep1 = ");
  EXPECT_EQ(result.warnings.size(), 1);
}
