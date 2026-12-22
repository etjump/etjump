file(GLOB UI_HEADERS "*.h" "*.hpp")

add_library(ui MODULE
	"etj_colorpicker.cpp"
	"etj_demo_queue.cpp"
	"etj_keep_alive.cpp"
	"etj_main.cpp"
	"etj_menu_integrity_checker.cpp"
	"etj_quick_connect.cpp"
	"etj_utilities.cpp"
	"etj_vid_restart_tracker.cpp"
	"ui_atoms.cpp"
	"ui_gameinfo.cpp"
	"ui_loadpanel.cpp"
	"ui_main.cpp"
	"ui_shared.cpp"
	"ui_syscalls.cpp"
	"ui_util.cpp"
	"../cgame/etj_color_parser.cpp"
	"../game/bg_classes.cpp"
	"../game/bg_misc.cpp"
	"../game/bg_sha1.cpp"
	"../game/q_math.cpp"
	"../game/q_shared.cpp"
	"../game/etj_fatal_error_shared.cpp"
	"../game/etj_file.cpp"
	"../game/etj_filesystem.cpp"
	"../game/etj_json_utilities.cpp"
	"../game/etj_string_utilities.cpp"
	"../game/etj_syscall_ext_shared.cpp"
	${UI_HEADERS}
)

set(CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
include(GenerateMenuHashes)

generate_menu_hashes(ui)

target_compile_definitions(ui PRIVATE UIDLL)

if (USE_TEST_FAULTS)
	target_sources(ui PRIVATE "../game/etj_test_fault.cpp")
	target_compile_definitions(ui PRIVATE USE_TEST_FAULTS)
endif ()

target_link_libraries(ui PRIVATE cxx_compiler_opts jsoncpp_object libsha1 fmt::fmt)
set_target_properties(ui PROPERTIES
	LIBRARY_OUTPUT_DIRECTORY "${BASE_DIR_PATH}"
	LIBRARY_OUTPUT_DIRECTORY_DEBUG "${BASE_DIR_PATH}"
	LIBRARY_OUTPUT_DIRECTORY_RELEASE "${BASE_DIR_PATH}")
set_target_platform_details(ui)
