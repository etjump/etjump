# Only build JsonCpp's object library (no tests, static/shared libs or install)
set(JSONCPP_WITH_TESTS OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_POST_BUILD_UNITTEST OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_PKGCONFIG_SUPPORT OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_CMAKE_PACKAGE OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_EXAMPLE OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_OBJECT_LIBS ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/jsoncpp EXCLUDE_FROM_ALL)

set_target_properties(jsoncpp_object PROPERTIES
	POSITION_INDEPENDENT_CODE ON
	FOLDER ${BUNDLED_TARGETS_FOLDER})

# Mark JsonCpp's headers as 'SYSTEM' for targets that include them,
# so warnings coming from inside JsonCpp's headers are hidden while our own code keeps all warnings enabled.
target_include_directories(jsoncpp_object SYSTEM PUBLIC
	"$<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/third_party/jsoncpp/include>")

# Turn off warnings while compiling JsonCpp's own source files.
# 'PRIVATE' means the warning flags apply only to JsonCpp, not to targets that link it.
target_link_libraries(jsoncpp_object PRIVATE cxx_compiler_opts_w0)
