#include <gtest/gtest.h>

#include "../src/cgame/etj_route_store.h"

using namespace ETJump;

class RouteStoreTests : public testing::Test {
protected:
  static RouteSystem::Route makeRoute(const std::string &name,
                                      const RouteSystem::Source source = RouteSystem::Source::LOCAL) {
    RouteSystem::Route route{};
    route.name   = name;
    route.source = source;
    route.segments.emplace_back();
    route.segments[0].points.push_back(makePoint(0, 0, 0));
    return route;
  }

  static RouteSystem::Point makePoint(const float x, const float y, const float z, const float vx = 0,
                                      const float vy = 0, const float vz = 0,
                                      const RouteSystem::PointType type = RouteSystem::PointType::GROUND) {
    RouteSystem::Point point{};
    point.type = type;
    VectorSet(point.pos, x, y, z);
    VectorSet(point.velocity, vx, vy, vz);
    return point;
  }

  static std::vector<std::string> routeNames(const RouteStore &store) {
    std::vector<std::string> names;

    for (const auto &route : store.getRoutes()) {
      names.push_back(route.name);
    }

    return names;
  }

  static void expectVec3Eq(const vec3_t a, const vec3_t b) {
    EXPECT_FLOAT_EQ(a[0], b[0]);
    EXPECT_FLOAT_EQ(a[1], b[1]);
    EXPECT_FLOAT_EQ(a[2], b[2]);
  }
};

TEST_F(RouteStoreTests, AddRoute_ProcessesBoundsAndSpeedRange) {
  RouteStore store;
  RouteSystem::Route route = makeRoute("bounds");
  route.segments[0].points.clear();
  route.segments[0].points.push_back(makePoint(10, -5, 3, 3, 4, 100));
  route.segments[0].points.push_back(makePoint(2, 8, 1, 0, 0, 999));

  store.addRoute(std::move(route));

  ASSERT_EQ(store.getRoutes().size(), 1);
  const auto &segment = store.getRoutes()[0].segments[0];
  const vec3_t expectedMins{2, -5, 1};
  const vec3_t expectedMaxs{10, 8, 3};
  expectVec3Eq(segment.mins, expectedMins);
  expectVec3Eq(segment.maxs, expectedMaxs);
  EXPECT_FLOAT_EQ(segment.minSpeed, 0.0f);
  EXPECT_FLOAT_EQ(segment.maxSpeed, 5.0f);
}

TEST_F(RouteStoreTests, AddRoute_ProcessesEachSegmentIndependently) {
  RouteStore store;
  RouteSystem::Route route    = makeRoute("segments");
  route.segments[0].points[0] = makePoint(0, 0, 0, 3, 4, 0);

  route.segments.emplace_back();
  route.segments[1].points.push_back(makePoint(10, 20, 30, 0, 0, 0));
  route.segments[1].points.push_back(makePoint(-1, 5, 7, 6, 8, 0));

  // an empty segment must not affect the other segments
  route.segments.emplace_back();

  store.addRoute(std::move(route));

  const auto &segments = store.getRoutes()[0].segments;
  ASSERT_EQ(segments.size(), 3);

  EXPECT_FLOAT_EQ(segments[0].minSpeed, 5.0f);
  EXPECT_FLOAT_EQ(segments[0].maxSpeed, 5.0f);

  const vec3_t expectedMins{-1, 5, 7};
  const vec3_t expectedMaxs{10, 20, 30};
  expectVec3Eq(segments[1].mins, expectedMins);
  expectVec3Eq(segments[1].maxs, expectedMaxs);
  EXPECT_FLOAT_EQ(segments[1].minSpeed, 0.0f);
  EXPECT_FLOAT_EQ(segments[1].maxSpeed, 10.0f);
}

TEST_F(RouteStoreTests, AddRoute_ReplacesLocalRoutePreservingPosition) {
  RouteStore store;
  store.addRoute(makeRoute("Alpha"));
  store.addRoute(makeRoute("Beta"));

  RouteSystem::Route replacement    = makeRoute("alpha");
  replacement.segments[0].points[0] = makePoint(100, 200, 300);
  store.addRoute(std::move(replacement));

  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"alpha", "Beta"}));
  EXPECT_EQ(store.getRoutes()[0].source, RouteSystem::Source::LOCAL);
  EXPECT_EQ(store.getLocalRouteCount(), 2);
  const vec3_t expectedPos{100, 200, 300};
  expectVec3Eq(store.getRoutes()[0].segments[0].mins, expectedPos);
}

TEST_F(RouteStoreTests, AddRoute_LocalRouteOverridesBundledWhileKeepingPosition) {
  RouteStore store;
  store.addRoute(makeRoute("B1", RouteSystem::Source::BUNDLED));
  store.addRoute(makeRoute("B2", RouteSystem::Source::BUNDLED));
  EXPECT_EQ(store.getLocalRouteCount(), 0);

  store.addRoute(makeRoute("b2", RouteSystem::Source::LOCAL));

  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"B1", "b2"}));
  EXPECT_EQ(store.getRoutes()[0].source, RouteSystem::Source::BUNDLED);
  EXPECT_EQ(store.getRoutes()[1].source, RouteSystem::Source::LOCAL_OVERRIDE);
  EXPECT_EQ(store.getLocalRouteCount(), 1);

  // replacing an override with another local route keeps it as an override
  store.addRoute(makeRoute("B2", RouteSystem::Source::LOCAL));
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"B1", "B2"}));
  EXPECT_EQ(store.getRoutes()[1].source, RouteSystem::Source::LOCAL_OVERRIDE);
  EXPECT_EQ(store.getLocalRouteCount(), 1);

  store.addRoute(makeRoute("L1", RouteSystem::Source::LOCAL));
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"B1", "B2", "L1"}));
  EXPECT_EQ(store.getRoutes()[2].source, RouteSystem::Source::LOCAL);
  EXPECT_EQ(store.getLocalRouteCount(), 2);
}

TEST_F(RouteStoreTests, DeleteRouteByName_RemovesLocalRouteAndReturnsIt) {
  RouteStore store;
  store.addRoute(makeRoute("Alpha"));
  store.addRoute(makeRoute("Beta"));

  const auto removed = store.deleteRouteByName("aLPha");
  ASSERT_TRUE(removed.has_value());
  EXPECT_EQ(removed->name, "Alpha");
  EXPECT_EQ(removed->source, RouteSystem::Source::LOCAL);
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"Beta"}));

  EXPECT_FALSE(store.deleteRouteByName("Alpha").has_value());
}

TEST_F(RouteStoreTests, DeleteRouteByName_BundledRouteIsReturnedButNotRemoved) {
  RouteStore store;
  store.addRoute(makeRoute("Bundled", RouteSystem::Source::BUNDLED));

  const auto removedByName = store.deleteRouteByName("bundled");
  ASSERT_TRUE(removedByName.has_value());
  EXPECT_EQ(removedByName->name, "Bundled");
  EXPECT_EQ(removedByName->source, RouteSystem::Source::BUNDLED);
  EXPECT_EQ(store.getRoutes().size(), 1);
}

TEST_F(RouteStoreTests, DeleteRoutesByIndices_UsesOriginalIndices) {
  RouteStore store;
  store.addRoute(makeRoute("Alpha"));
  store.addRoute(makeRoute("Beta"));
  store.addRoute(makeRoute("Gamma"));
  store.addRoute(makeRoute("Delta"));

  const auto result = store.deleteRoutesByIndices({2, 4});
  EXPECT_EQ(result.error, RouteStore::DeleteResult::Error::NONE);
  ASSERT_EQ(result.removed.size(), 2);
  EXPECT_EQ(result.removed[0].name, "Beta");
  EXPECT_EQ(result.removed[1].name, "Delta");
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"Alpha", "Gamma"}));
}

TEST_F(RouteStoreTests, DeleteRoutesByIndices_IgnoresDuplicateIndices) {
  RouteStore store;
  store.addRoute(makeRoute("Alpha"));
  store.addRoute(makeRoute("Beta"));
  store.addRoute(makeRoute("Gamma"));

  const auto result = store.deleteRoutesByIndices({3, 1, 3});
  EXPECT_EQ(result.error, RouteStore::DeleteResult::Error::NONE);
  ASSERT_EQ(result.removed.size(), 2);
  EXPECT_EQ(result.removed[0].name, "Alpha");
  EXPECT_EQ(result.removed[1].name, "Gamma");
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"Beta"}));
}

TEST_F(RouteStoreTests, DeleteRoutesByIndices_OutOfRangeDoesNotMutateStore) {
  RouteStore store;
  store.addRoute(makeRoute("Alpha"));
  store.addRoute(makeRoute("Beta"));

  const auto result = store.deleteRoutesByIndices({1, 3});
  EXPECT_EQ(result.error, RouteStore::DeleteResult::Error::OUT_OF_RANGE);
  EXPECT_EQ(result.badIndex, 3u);
  EXPECT_TRUE(result.removed.empty());
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"Alpha", "Beta"}));

  const auto zero = store.deleteRoutesByIndices({0});
  EXPECT_EQ(zero.error, RouteStore::DeleteResult::Error::OUT_OF_RANGE);
  EXPECT_EQ(zero.badIndex, 0u);
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"Alpha", "Beta"}));
}

TEST_F(RouteStoreTests, DeleteRoutesByIndices_BundledRouteDoesNotMutateStore) {
  RouteStore store;
  store.addRoute(makeRoute("Alpha"));
  store.addRoute(makeRoute("Bundled", RouteSystem::Source::BUNDLED));

  const auto result = store.deleteRoutesByIndices({1, 2});
  EXPECT_EQ(result.error, RouteStore::DeleteResult::Error::BUNDLED);
  EXPECT_EQ(result.badIndex, 2u);
  EXPECT_TRUE(result.removed.empty());
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"Alpha", "Bundled"}));

  const auto empty = store.deleteRoutesByIndices({});
  EXPECT_EQ(empty.error, RouteStore::DeleteResult::Error::NONE);
  EXPECT_TRUE(empty.removed.empty());
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"Alpha", "Bundled"}));
}

TEST_F(RouteStoreTests, RenameRouteByName_RenamesLocalRoute) {
  RouteStore store;
  store.addRoute(makeRoute("Alpha"));
  store.addRoute(makeRoute("Beta"));

  const auto result = store.renameRouteByName("alpha", "Renamed");
  ASSERT_TRUE(result.route.has_value());
  EXPECT_EQ(result.oldName, "Alpha");
  EXPECT_EQ(result.route->name, "Renamed");
  EXPECT_EQ(result.route->source, RouteSystem::Source::LOCAL);
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"Renamed", "Beta"}));
  EXPECT_FALSE(store.routeExists("Alpha"));
  EXPECT_TRUE(store.routeExists("renamed"));

  const auto missing = store.renameRouteByName("missing", "Other");
  EXPECT_FALSE(missing.route.has_value());
  EXPECT_TRUE(missing.oldName.empty());
}

TEST_F(RouteStoreTests, RenameRouteByIndex_UsesOneBasedIndex) {
  RouteStore store;
  store.addRoute(makeRoute("Alpha"));
  store.addRoute(makeRoute("Beta"));

  EXPECT_FALSE(store.renameRouteByIndex(0, "Renamed").route.has_value());
  EXPECT_FALSE(store.renameRouteByIndex(3, "Renamed").route.has_value());
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"Alpha", "Beta"}));

  const auto result = store.renameRouteByIndex(2, "Gamma");
  ASSERT_TRUE(result.route.has_value());
  EXPECT_EQ(result.oldName, "Beta");
  EXPECT_EQ(result.route->name, "Gamma");
  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"Alpha", "Gamma"}));
}

TEST_F(RouteStoreTests, RenameRoute_BundledRouteIsReturnedButNotMutated) {
  RouteStore store;
  store.addRoute(makeRoute("Bundled", RouteSystem::Source::BUNDLED));

  const auto byName = store.renameRouteByName("bundled", "Renamed");
  ASSERT_TRUE(byName.route.has_value());
  EXPECT_EQ(byName.route->name, "Bundled");
  EXPECT_EQ(byName.route->source, RouteSystem::Source::BUNDLED);
  EXPECT_TRUE(byName.oldName.empty());

  const auto byIndex = store.renameRouteByIndex(1, "Renamed");
  ASSERT_TRUE(byIndex.route.has_value());
  EXPECT_EQ(byIndex.route->name, "Bundled");
  EXPECT_EQ(byIndex.route->source, RouteSystem::Source::BUNDLED);
  EXPECT_TRUE(byIndex.oldName.empty());

  EXPECT_EQ(routeNames(store), (std::vector<std::string>{"Bundled"}));
  EXPECT_TRUE(store.routeExists("Bundled"));
  EXPECT_FALSE(store.routeExists("Renamed"));
}

TEST_F(RouteStoreTests, ExistenceChecks_AreCaseInsensitiveAndDistinguishBundledFromLocal) {
  RouteStore store;
  store.addRoute(makeRoute("Bundled", RouteSystem::Source::BUNDLED));
  store.addRoute(makeRoute("Local", RouteSystem::Source::LOCAL));

  EXPECT_TRUE(store.routeExists("bundled"));
  EXPECT_TRUE(store.routeExists("LOCAL"));
  EXPECT_FALSE(store.routeExists("missing"));
  EXPECT_FALSE(store.localRouteExists("bundled"));
  EXPECT_TRUE(store.localRouteExists("local"));

  store.addRoute(makeRoute("BUNDLED", RouteSystem::Source::LOCAL));

  EXPECT_TRUE(store.localRouteExists("bundled"));
  EXPECT_EQ(store.getRoutes()[0].source, RouteSystem::Source::LOCAL_OVERRIDE);
  EXPECT_EQ(store.getLocalRouteCount(), 2);
}
