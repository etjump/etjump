#include <gtest/gtest.h>
#include <utility>

#include "../src/cgame/etj_scoreboard_layout.h"

namespace ETJump::ScoreboardLayout {
class ScoreboardLayoutTests : public testing::Test {
public:
  static constexpr float SCREEN_HEIGHT = 480.0f;
  static constexpr float SCREEN_4_3    = 640.0f;
  static constexpr float SCREEN_16_9   = 854.0f;
  static constexpr float TOLERANCE     = 0.001f;

  static Rect centeredBoard(const float w, const float h, const float screenWidth) {
    return {(screenWidth - w) / 2, (SCREEN_HEIGHT - h) / 2, w, h};
  }

  static Rect apply(const Transform &transform, const Rect &board) {
    return {board.x * transform.scaleX + transform.offsetX, board.y * transform.scaleY + transform.offsetY,
            board.w * transform.scaleX, board.h * transform.scaleY};
  }

  static void expectOnScreen(const Rect &rect, const float screenWidth) {
    EXPECT_GE(rect.x, -TOLERANCE);
    EXPECT_GE(rect.y, -TOLERANCE);
    EXPECT_LE(rect.x + rect.w, screenWidth + TOLERANCE);
    EXPECT_LE(rect.y + rect.h, SCREEN_HEIGHT + TOLERANCE);
  }
};

TEST_F(ScoreboardLayoutTests, FitToScreen_LeavesFittingBoardUntouched) {
  // not centered vertically
  const Rect board     = {126.0f, 10.0f, 600.0f, 420.0f};
  const auto transform = fitToScreen(board, SCREEN_16_9, SCREEN_HEIGHT);

  EXPECT_FLOAT_EQ(transform.scaleX, 1.0f);
  EXPECT_FLOAT_EQ(transform.scaleY, 1.0f);
  EXPECT_FLOAT_EQ(transform.offsetX, 0.0f);
  EXPECT_FLOAT_EQ(transform.offsetY, 0.0f);
}

TEST_F(ScoreboardLayoutTests, FitToScreen_LeavesBoardOfScreenSizeUntouched) {
  const auto transform = fitToScreen({0.0f, 0.0f, SCREEN_4_3, SCREEN_HEIGHT}, SCREEN_4_3, SCREEN_HEIGHT);

  EXPECT_FLOAT_EQ(transform.scaleX, 1.0f);
  EXPECT_FLOAT_EQ(transform.scaleY, 1.0f);
  EXPECT_FLOAT_EQ(transform.offsetX, 0.0f);
  EXPECT_FLOAT_EQ(transform.offsetY, 0.0f);
}

TEST_F(ScoreboardLayoutTests, FitToScreen_ShrinksTallBoardEvenly) {
  const Rect board     = centeredBoard(350.0f, 960.0f, SCREEN_16_9);
  const auto transform = fitToScreen(board, SCREEN_16_9, SCREEN_HEIGHT);
  const Rect result    = apply(transform, board);

  EXPECT_FLOAT_EQ(transform.scaleX, 0.5f);
  EXPECT_FLOAT_EQ(transform.scaleY, 0.5f);
  EXPECT_NEAR(result.y, 0.0f, TOLERANCE);
  EXPECT_NEAR(result.h, SCREEN_HEIGHT, TOLERANCE);
  EXPECT_NEAR(result.x + result.w / 2, SCREEN_16_9 / 2, TOLERANCE);
}

TEST_F(ScoreboardLayoutTests, FitToScreen_ShrinksWideBoardEvenly) {
  const Rect board     = centeredBoard(800.0f, 400.0f, SCREEN_4_3);
  const auto transform = fitToScreen(board, SCREEN_4_3, SCREEN_HEIGHT);
  const Rect result    = apply(transform, board);

  EXPECT_FLOAT_EQ(transform.scaleX, 0.8f);
  EXPECT_FLOAT_EQ(transform.scaleY, 0.8f);
  EXPECT_NEAR(result.x, 0.0f, TOLERANCE);
  EXPECT_NEAR(result.y + result.h / 2, SCREEN_HEIGHT / 2, TOLERANCE);
}

TEST_F(ScoreboardLayoutTests, FitToScreen_MovesBoardBackOnScreen) {
  // grows with its rows from a fixed position at the top
  const Rect board     = {20.0f, 10.0f, 600.0f, 475.0f};
  const auto transform = fitToScreen(board, SCREEN_4_3, SCREEN_HEIGHT);
  const Rect result    = apply(transform, board);

  EXPECT_FLOAT_EQ(transform.scaleY, 1.0f);
  EXPECT_NEAR(result.y, 5.0f, TOLERANCE);
}

TEST_F(ScoreboardLayoutTests, FitToScreen_ScalesAroundCenter) {
  const Rect board     = {100.0f, 100.0f, 200.0f, 100.0f};
  const auto transform = fitToScreen(board, SCREEN_4_3, SCREEN_HEIGHT, 0.5f, 0.5f);
  const Rect result    = apply(transform, board);

  EXPECT_NEAR(result.x, 150.0f, TOLERANCE);
  EXPECT_NEAR(result.y, 125.0f, TOLERANCE);
  EXPECT_NEAR(result.w, 100.0f, TOLERANCE);
  EXPECT_NEAR(result.h, 50.0f, TOLERANCE);
}

TEST_F(ScoreboardLayoutTests, FitToScreen_ScalesAxesSeparately) {
  const auto transform = fitToScreen(centeredBoard(200.0f, 100.0f, SCREEN_4_3), SCREEN_4_3, SCREEN_HEIGHT, 0.8f, 1.5f);

  EXPECT_FLOAT_EQ(transform.scaleX, 0.8f);
  EXPECT_FLOAT_EQ(transform.scaleY, 1.5f);
}

TEST_F(ScoreboardLayoutTests, FitToScreen_CapsEqualScalesEvenly) {
  const Rect board     = centeredBoard(300.0f, 400.0f, SCREEN_16_9);
  const auto transform = fitToScreen(board, SCREEN_16_9, SCREEN_HEIGHT, 2.0f, 2.0f);

  EXPECT_FLOAT_EQ(transform.scaleX, 1.2f);
  EXPECT_FLOAT_EQ(transform.scaleY, 1.2f);
}

TEST_F(ScoreboardLayoutTests, FitToScreen_CapsOnlyTheAxisThatIsTooLarge) {
  const Rect board = centeredBoard(300.0f, 400.0f, SCREEN_16_9);

  auto transform = fitToScreen(board, SCREEN_16_9, SCREEN_HEIGHT, 1.0f, 2.0f);
  EXPECT_FLOAT_EQ(transform.scaleX, 1.0f);
  EXPECT_FLOAT_EQ(transform.scaleY, 1.2f);

  transform = fitToScreen(board, SCREEN_16_9, SCREEN_HEIGHT, 1.5f, 1.4f);
  EXPECT_FLOAT_EQ(transform.scaleX, 1.5f);
  EXPECT_FLOAT_EQ(transform.scaleY, 1.2f);
}

TEST_F(ScoreboardLayoutTests, FitToScreen_ShrinksTallBoardBeforeStretching) {
  const Rect board = centeredBoard(300.0f, 960.0f, SCREEN_16_9);

  auto transform = fitToScreen(board, SCREEN_16_9, SCREEN_HEIGHT, 1.0f, 1.5f);
  EXPECT_FLOAT_EQ(transform.scaleX, 0.5f);
  EXPECT_FLOAT_EQ(transform.scaleY, 0.5f);

  transform = fitToScreen(board, SCREEN_16_9, SCREEN_HEIGHT, 1.5f, 1.0f);
  EXPECT_FLOAT_EQ(transform.scaleX, 0.75f);
  EXPECT_FLOAT_EQ(transform.scaleY, 0.5f);
}

TEST_F(ScoreboardLayoutTests, FitToScreen_StaysOnScreenForAnyClientCount) {
  static constexpr std::pair<float, float> SCALES[] = {
    {0.1f, 0.1f},
    {0.5f, 0.5f},
    {1.0f, 1.0f},
    {2.0f, 2.0f},
    {1.0f, 2.0f},
    {2.0f, 1.0f},
    {0.1f, 2.0f},
    {2.0f, 0.1f}
  };

  for (const float screenWidth : {SCREEN_4_3, SCREEN_16_9}) {
    for (const auto &[scaleX, scaleY] : SCALES) {
      for (int clients = 0; clients <= 64; clients++) {
        const auto rowsHeight = static_cast<float>(clients) * 16.0f;

        const Rect centered = centeredBoard(350.0f, 100.0f + rowsHeight, screenWidth);
        expectOnScreen(apply(fitToScreen(centered, screenWidth, SCREEN_HEIGHT, scaleX, scaleY), centered), screenWidth);

        const Rect fromTop = {(screenWidth - 600.0f) / 2, 10.0f, 600.0f, 80.0f + rowsHeight};
        expectOnScreen(apply(fitToScreen(fromTop, screenWidth, SCREEN_HEIGHT, scaleX, scaleY), fromTop), screenWidth);
      }
    }
  }
}
} // namespace ETJump::ScoreboardLayout
