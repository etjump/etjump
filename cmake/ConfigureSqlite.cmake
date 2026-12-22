add_library(libsqlite OBJECT "${CMAKE_SOURCE_DIR}/third_party/sqlite/sqlite3.c")

set_target_properties(libsqlite PROPERTIES
	POSITION_INDEPENDENT_CODE ON
	FOLDER ${BUNDLED_TARGETS_FOLDER})

target_include_directories(libsqlite SYSTEM INTERFACE "${CMAKE_SOURCE_DIR}/third_party/sqlite")
target_compile_definitions(libsqlite
	PUBLIC SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION SQLITE_HAVE_ISNAN)
target_link_libraries(libsqlite PRIVATE cxx_compiler_opts_w0)
