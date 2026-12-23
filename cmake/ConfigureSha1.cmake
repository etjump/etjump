add_library(libsha1 OBJECT "${CMAKE_SOURCE_DIR}/third_party/sha-1/sha1.c")

set_target_properties(libsha1 PROPERTIES
	POSITION_INDEPENDENT_CODE ON
	FOLDER ${BUNDLED_TARGETS_FOLDER})

target_include_directories(libsha1 SYSTEM INTERFACE "${CMAKE_SOURCE_DIR}/third_party/sha-1")
target_link_libraries(libsha1 PRIVATE cxx_compiler_opts_w0)
