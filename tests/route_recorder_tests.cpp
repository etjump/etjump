#include <gtest/gtest.h>

#include "../src/cgame/etj_route_recorder.h"

using namespace ETJump;

class RouteRecorderTests : public testing::Test {
protected:
  static RouteSystem::RecorderInput makeInput(const int32_t time, const float x, const float y, const float z,
                                              const bool inAir = false, const PlayerStance stance = PlayerStance::STAND,
                                              const float vx = 0, const float vy = 0, const float vz = 0) {
    RouteSystem::RecorderInput input{};
    input.time   = time;
    input.inAir  = inAir;
    input.stance = stance;
    VectorSet(input.pos, x, y, z);
    VectorSet(input.velocity, vx, vy, vz);
    VectorSet(input.normal, 0, 0, 1);
    return input;
  }

  static void expectVec3Eq(const vec3_t a, const vec3_t b) {
    EXPECT_FLOAT_EQ(a[0], b[0]);
    EXPECT_FLOAT_EQ(a[1], b[1]);
    EXPECT_FLOAT_EQ(a[2], b[2]);
  }
};

TEST_F(RouteRecorderTests, StartAndStop_RecordsRouteWithMarkersAndPoints) {
  RouteRecorder recorder;
  EXPECT_FALSE(recorder.isRecording());

  auto start = makeInput(1000, 1, 2, 3, true, PlayerStance::PRONE, 10, 20, 30);
  recorder.start("my_route", start);

  EXPECT_TRUE(recorder.isRecording());
  EXPECT_FALSE(recorder.isReady(1049));
  EXPECT_TRUE(recorder.isReady(1050));

  auto end = makeInput(1100, 4, 5, 6, false, PlayerStance::CROUCH, 40, 50, 60);
  VectorSet(end.normal, 0, 1, 0);

  const auto result = recorder.stop(end);
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(recorder.isRecording());

  const auto &route = result.value();
  EXPECT_EQ(route.name, "my_route");
  EXPECT_EQ(route.source, RouteSystem::Source::LOCAL);
  ASSERT_EQ(route.segments.size(), 1);

  const auto &segment = route.segments[0];
  ASSERT_EQ(segment.points.size(), 2);
  ASSERT_EQ(segment.markers.size(), 2);

  const auto &firstPoint = segment.points[0];
  EXPECT_EQ(firstPoint.type, RouteSystem::PointType::AIR);
  expectVec3Eq(firstPoint.pos, start.pos);
  expectVec3Eq(firstPoint.velocity, start.velocity);
  EXPECT_EQ(firstPoint.stance, PlayerStance::PRONE);

  const auto &lastPoint = segment.points[1];
  EXPECT_EQ(lastPoint.type, RouteSystem::PointType::GROUND);
  expectVec3Eq(lastPoint.pos, end.pos);
  expectVec3Eq(lastPoint.velocity, end.velocity);
  EXPECT_EQ(lastPoint.stance, PlayerStance::CROUCH);

  const auto &startMarker = segment.markers[0];
  EXPECT_EQ(startMarker.type, RouteSystem::MarkerType::START);
  expectVec3Eq(startMarker.pos, start.pos);
  expectVec3Eq(startMarker.velocity, start.velocity);
  expectVec3Eq(startMarker.normal, start.normal);

  const auto &endMarker = segment.markers[1];
  EXPECT_EQ(endMarker.type, RouteSystem::MarkerType::END);
  expectVec3Eq(endMarker.pos, end.pos);
  expectVec3Eq(endMarker.velocity, end.velocity);
  expectVec3Eq(endMarker.normal, end.normal);

  EXPECT_FALSE(recorder.stop(end).has_value());
}

TEST_F(RouteRecorderTests, Status_TracksRecordingProgress) {
  RouteRecorder recorder;

  const auto &initial = recorder.getStatus();
  EXPECT_TRUE(initial.name.empty());
  EXPECT_EQ(initial.startTime, 0);
  EXPECT_EQ(initial.numPoints, 0);
  EXPECT_EQ(initial.numMarkers, 0);
  EXPECT_EQ(initial.segments, 0);

  recorder.start("status_route", makeInput(1000, 0, 0, 0));

  const auto &started = recorder.getStatus();
  EXPECT_EQ(started.name, "status_route");
  EXPECT_EQ(started.startTime, 1000);
  EXPECT_EQ(started.numPoints, 1);
  EXPECT_EQ(started.numMarkers, 1);
  EXPECT_EQ(started.segments, 1);

  recorder.jump(makeInput(1020, 1, 0, 0));

  const auto &afterJump = recorder.getStatus();
  EXPECT_EQ(afterJump.numPoints, 2);
  EXPECT_EQ(afterJump.numMarkers, 2);
  EXPECT_EQ(afterJump.segments, 1);

  recorder.point(makeInput(1070, 2, 0, 0));

  const auto &afterPoint = recorder.getStatus();
  EXPECT_EQ(afterPoint.numPoints, 3);
  EXPECT_EQ(afterPoint.numMarkers, 2);
  EXPECT_EQ(afterPoint.segments, 1);

  recorder.teleport(makeInput(1150, 3, 0, 0), makeInput(1200, 10, 0, 0));

  const auto &afterTeleport = recorder.getStatus();
  EXPECT_EQ(afterTeleport.numPoints, 5);
  EXPECT_EQ(afterTeleport.numMarkers, 4);
  EXPECT_EQ(afterTeleport.segments, 2);

  ASSERT_TRUE(recorder.stop(makeInput(1300, 11, 0, 0)).has_value());

  const auto &afterStop = recorder.getStatus();
  EXPECT_TRUE(afterStop.name.empty());
  EXPECT_EQ(afterStop.startTime, 0);
  EXPECT_EQ(afterStop.numPoints, 0);
  EXPECT_EQ(afterStop.numMarkers, 0);
  EXPECT_EQ(afterStop.segments, 0);
}

TEST_F(RouteRecorderTests, Status_ResetsOnCancelAndNewRecording) {
  RouteRecorder recorder;

  recorder.start("cancelled", makeInput(1000, 0, 0, 0));
  recorder.jump(makeInput(1010, 1, 0, 0));

  ASSERT_EQ(recorder.getStatus().numPoints, 2);
  ASSERT_EQ(recorder.getStatus().numMarkers, 2);

  recorder.cancel();

  const auto &cancelled = recorder.getStatus();
  EXPECT_TRUE(cancelled.name.empty());
  EXPECT_EQ(cancelled.startTime, 0);
  EXPECT_EQ(cancelled.numPoints, 0);
  EXPECT_EQ(cancelled.numMarkers, 0);
  EXPECT_EQ(cancelled.segments, 0);

  recorder.start("fresh", makeInput(2000, 0, 0, 0));

  const auto &fresh = recorder.getStatus();
  EXPECT_EQ(fresh.name, "fresh");
  EXPECT_EQ(fresh.startTime, 2000);
  EXPECT_EQ(fresh.numPoints, 1);
  EXPECT_EQ(fresh.numMarkers, 1);
  EXPECT_EQ(fresh.segments, 1);
}

TEST_F(RouteRecorderTests, Cancel_DiscardsCurrentRecording) {
  RouteRecorder recorder;
  const auto input = makeInput(1000, 1, 2, 3);

  recorder.start("route", input);
  EXPECT_TRUE(recorder.isRecording());

  recorder.cancel();
  EXPECT_FALSE(recorder.isRecording());
  EXPECT_FALSE(recorder.stop(input).has_value());

  recorder.cancel();
  EXPECT_FALSE(recorder.isRecording());
}

TEST_F(RouteRecorderTests, RestartAfterStop_ClearsPreviousRoute) {
  RouteRecorder recorder;
  const auto input = makeInput(1000, 1, 2, 3);

  recorder.start("first", input);
  ASSERT_TRUE(recorder.stop(input).has_value());

  recorder.start("second", makeInput(2000, 4, 5, 6));
  const auto result = recorder.stop(makeInput(2100, 7, 8, 9));
  ASSERT_TRUE(result.has_value());

  const auto &route = result.value();
  EXPECT_EQ(route.name, "second");
  ASSERT_EQ(route.segments.size(), 1);
  ASSERT_EQ(route.segments[0].points.size(), 2);
  ASSERT_EQ(route.segments[0].markers.size(), 2);
  EXPECT_EQ(route.segments[0].markers[0].type, RouteSystem::MarkerType::START);
  EXPECT_EQ(route.segments[0].markers[1].type, RouteSystem::MarkerType::END);
}

TEST_F(RouteRecorderTests, Point_RespectsTimingAndSkipsUnmovedPositions) {
  RouteRecorder recorder;
  recorder.start("route", makeInput(1000, 0, 0, 0));

  EXPECT_FALSE(recorder.isReady(1049));
  recorder.point(makeInput(1049, 1, 0, 0));
  EXPECT_FALSE(recorder.isReady(1049));

  recorder.point(makeInput(1050, 1, 0, 0));
  EXPECT_FALSE(recorder.isReady(1099));
  EXPECT_TRUE(recorder.isReady(1100));

  // Same position should be skipped without advancing the next node time
  recorder.point(makeInput(1100, 1, 0, 0));
  EXPECT_TRUE(recorder.isReady(1100));

  recorder.point(makeInput(1100, 2, 0, 0));
  EXPECT_FALSE(recorder.isReady(1149));

  const auto result = recorder.stop(makeInput(1200, 3, 0, 0));
  ASSERT_TRUE(result.has_value());

  const auto &points = result.value().segments[0].points;
  ASSERT_EQ(points.size(), 4);
  expectVec3Eq(points[0].pos, makeInput(0, 0, 0, 0).pos);
  expectVec3Eq(points[1].pos, makeInput(0, 1, 0, 0).pos);
  expectVec3Eq(points[2].pos, makeInput(0, 2, 0, 0).pos);
  expectVec3Eq(points[3].pos, makeInput(0, 3, 0, 0).pos);
}

TEST_F(RouteRecorderTests, PointAndJump_DoNothingWhenNotRecording) {
  RouteRecorder recorder;
  const auto input = makeInput(1000, 1, 2, 3);

  recorder.point(input);
  recorder.jump(input);
  recorder.teleport(input, makeInput(1100, 4, 5, 6));

  EXPECT_FALSE(recorder.isRecording());
  EXPECT_FALSE(recorder.stop(input).has_value());
}

TEST_F(RouteRecorderTests, Jump_RecordsMarkerAndPointRegardlessOfTiming) {
  RouteRecorder recorder;
  recorder.start("route", makeInput(1000, 0, 1, 2));
  ASSERT_FALSE(recorder.isReady(1010));

  auto jump = makeInput(1010, 3, 4, 5, true, PlayerStance::PRONE, 300, 400, 0);
  VectorSet(jump.normal, 1, 0, 0);
  recorder.jump(jump);

  EXPECT_FALSE(recorder.isReady(1059));
  EXPECT_TRUE(recorder.isReady(1060));

  recorder.point(makeInput(1060, 6, 7, 8, false, PlayerStance::CROUCH));
  ASSERT_FALSE(recorder.isReady(1100));

  const auto result = recorder.stop(makeInput(1100, 9, 10, 11));
  ASSERT_TRUE(result.has_value());

  const auto &segment = result.value().segments[0];
  ASSERT_EQ(segment.points.size(), 4);
  ASSERT_EQ(segment.markers.size(), 3);

  const auto &jumpMarker = segment.markers[1];
  EXPECT_EQ(jumpMarker.type, RouteSystem::MarkerType::JUMP);
  expectVec3Eq(jumpMarker.pos, jump.pos);
  expectVec3Eq(jumpMarker.velocity, jump.velocity);
  expectVec3Eq(jumpMarker.normal, jump.normal);

  EXPECT_EQ(segment.markers[0].type, RouteSystem::MarkerType::START);
  EXPECT_EQ(segment.markers[2].type, RouteSystem::MarkerType::END);

  EXPECT_EQ(segment.points[0].type, RouteSystem::PointType::GROUND);
  EXPECT_EQ(segment.points[1].type, RouteSystem::PointType::AIR);
  EXPECT_EQ(segment.points[1].stance, PlayerStance::PRONE);
  EXPECT_EQ(segment.points[2].stance, PlayerStance::CROUCH);
}

TEST_F(RouteRecorderTests, Teleport_SplitsRouteIntoSegmentsWithTeleportMarkers) {
  RouteRecorder recorder;
  recorder.start("route", makeInput(1000, 0, 0, 0));

  auto source = makeInput(1100, 1, 2, 3, true, PlayerStance::CROUCH, 10, 20, 30);
  VectorSet(source.normal, 1, 0, 0);
  auto destination = makeInput(1150, 100, 200, 300, false, PlayerStance::PRONE, 40, 50, 60);
  VectorSet(destination.normal, 0, 1, 0);

  recorder.teleport(source, destination);

  EXPECT_FALSE(recorder.isReady(1199));
  EXPECT_TRUE(recorder.isReady(1200));

  recorder.point(makeInput(1200, 101, 201, 301));
  EXPECT_FALSE(recorder.isReady(1249));
  EXPECT_TRUE(recorder.isReady(1250));

  const auto result = recorder.stop(makeInput(1300, 102, 202, 302));
  ASSERT_TRUE(result.has_value());

  const auto &route = result.value();
  ASSERT_EQ(route.segments.size(), 2);

  const auto &firstSegment = route.segments[0];
  ASSERT_EQ(firstSegment.points.size(), 2);
  ASSERT_EQ(firstSegment.markers.size(), 2);
  EXPECT_EQ(firstSegment.markers[0].type, RouteSystem::MarkerType::START);
  EXPECT_EQ(firstSegment.markers[1].type, RouteSystem::MarkerType::TELEPORT_IN);
  expectVec3Eq(firstSegment.points[1].pos, source.pos);
  expectVec3Eq(firstSegment.points[1].velocity, source.velocity);
  EXPECT_EQ(firstSegment.points[1].type, RouteSystem::PointType::AIR);
  EXPECT_EQ(firstSegment.points[1].stance, PlayerStance::CROUCH);
  expectVec3Eq(firstSegment.markers[1].pos, source.pos);
  expectVec3Eq(firstSegment.markers[1].velocity, source.velocity);
  expectVec3Eq(firstSegment.markers[1].normal, source.normal);

  const auto &secondSegment = route.segments[1];
  ASSERT_EQ(secondSegment.points.size(), 3);
  ASSERT_EQ(secondSegment.markers.size(), 2);
  EXPECT_EQ(secondSegment.markers[0].type, RouteSystem::MarkerType::TELEPORT_OUT);
  EXPECT_EQ(secondSegment.markers[1].type, RouteSystem::MarkerType::END);
  expectVec3Eq(secondSegment.markers[0].pos, destination.pos);
  expectVec3Eq(secondSegment.markers[0].velocity, destination.velocity);
  expectVec3Eq(secondSegment.markers[0].normal, destination.normal);
  expectVec3Eq(secondSegment.points[0].pos, destination.pos);
  expectVec3Eq(secondSegment.points[0].velocity, destination.velocity);
  EXPECT_EQ(secondSegment.points[0].type, RouteSystem::PointType::GROUND);
  EXPECT_EQ(secondSegment.points[0].stance, PlayerStance::PRONE);
}
