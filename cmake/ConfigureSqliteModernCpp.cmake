# Upstream's 'CMakeLists.txt' is a test harness,
# so define a minimal 'INTERFACE' target here instead of using 'add_subdirectory()'.
add_library(libsqlite_modern_cpp INTERFACE)

set_target_properties(libsqlite_modern_cpp PROPERTIES FOLDER ${BUNDLED_TARGETS_FOLDER})

# sqlite_modern_cpp is header-only (its target compiles no files of its own
# and only forwards include paths to targets that link it).
# Do NOT link cxx_compiler_opts_w0 here: on an 'INTERFACE' library its warning-suppression
# flag (-w on GCC/Clang, /W0 on MSVC) would be forwarded to every consumer,
# disabling all warnings in our own code.
# Instead, mark its include directory as 'SYSTEM': this hides warnings
# from inside its headers while keeping warnings enabled in our code.
target_include_directories(libsqlite_modern_cpp SYSTEM INTERFACE
	"$<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/third_party/sqlite_modern_cpp/hdr>")
