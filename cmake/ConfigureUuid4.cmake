add_library(libuuid4 OBJECT "${CMAKE_SOURCE_DIR}/third_party/uuid4/uuid4.c")

set_target_properties(libuuid4 PROPERTIES
	POSITION_INDEPENDENT_CODE ON
	FOLDER ${BUNDLED_TARGETS_FOLDER})

target_include_directories(libuuid4 SYSTEM INTERFACE "${CMAKE_SOURCE_DIR}/third_party/uuid4")
target_link_libraries(libuuid4 PRIVATE cxx_compiler_opts_w0)
