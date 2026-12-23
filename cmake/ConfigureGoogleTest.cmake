set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(gtest_disable_pthreads ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/googletest)

set_target_properties(gmock gmock_main gtest gtest_main
	PROPERTIES FOLDER ${BUNDLED_TARGETS_FOLDER})

# force MT in Release
foreach (target gtest gtest_main gmock gmock_main)
	target_compile_options(${target} PUBLIC $<$<CXX_COMPILER_ID:MSVC>:$<$<CONFIG:Release>:/MT>>)
endforeach()
