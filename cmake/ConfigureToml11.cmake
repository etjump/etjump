add_subdirectory(third_party/toml11)

set_target_properties(toml11 PROPERTIES FOLDER ${BUNDLED_TARGETS_FOLDER})

# toml11 is header-only (its target compiles no files of its own
# and only forwards include paths to targets that link it).
# Do NOT link cxx_compiler_opts_w0 here: on an 'INTERFACE' library its warning-suppression
# flag (-w on GCC/Clang, /W0 on MSVC) would be forwarded to every consumer,
# disabling all warnings in our own code.
# Instead, mark toml11's include directory as 'SYSTEM': this hides warnings
# from inside toml11's headers while keeping warnings enabled in our code.
# Upstream declares the include path as non-system, so we add it once more with 'SYSTEM'.
target_include_directories(toml11 SYSTEM INTERFACE
	"$<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/third_party/toml11/include>")
