# fmt 10.0.0 changed default of FMT_INSTALL from OFF to ON
set(FMT_INSTALL OFF)
add_subdirectory(third_party/fmt EXCLUDE_FROM_ALL)

set_target_properties(fmt PROPERTIES
	POSITION_INDEPENDENT_CODE ON
	FOLDER ${BUNDLED_TARGETS_FOLDER})

target_link_libraries(fmt PRIVATE cxx_compiler_opts_w0)
