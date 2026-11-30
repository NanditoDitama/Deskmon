set(UNIT_TEST_ENV
    "QT_QPA_PLATFORM=offscreen"
    "QT_QUICK_CONTROLS_STYLE=Material"
    "QT_ASSUME_STDERR_HAS_CONSOLE=1"
)
if(WIN32)
    get_filename_component(_qt_bin_dir "${Qt6_DIR}/../../../bin" ABSOLUTE)
    get_filename_component(_qt_plugins_dir "${Qt6_DIR}/../../../plugins" ABSOLUTE)
    get_filename_component(_qt_qml_dir "${Qt6_DIR}/../../../qml" ABSOLUTE)
    file(TO_NATIVE_PATH "${_qt_bin_dir}" _qt_bin_dir_native)
    file(TO_NATIVE_PATH "${_qt_plugins_dir}" _qt_plugins_dir_native)
    file(TO_NATIVE_PATH "${_qt_qml_dir}" _qt_qml_dir_native)
    string(REPLACE ";" "\\;" _escaped_path "$ENV{PATH}")
    set(UNIT_TEST_ENV
        "QT_QPA_PLATFORM=offscreen"
        "QT_QUICK_CONTROLS_STYLE=Material"
        "QT_ASSUME_STDERR_HAS_CONSOLE=1"
        "QT_PLUGIN_PATH=${_qt_plugins_dir_native}"
        "QML2_IMPORT_PATH=${_qt_qml_dir_native}"
        "PATH=${_qt_bin_dir_native}\\;${_escaped_path}"
    )
endif()

function(add_deskmon_unit_test target_name source_file)
    qt_add_executable(${target_name} ${source_file})
    target_link_libraries(${target_name} PRIVATE DeskmonCore Qt6::Test)
    add_test(NAME ${target_name} COMMAND ${target_name})
    set_tests_properties(${target_name} PROPERTIES ENVIRONMENT "${UNIT_TEST_ENV}")
endfunction()

add_deskmon_unit_test(test_database_and_repos test_database_and_repos.cpp)
add_deskmon_unit_test(test_task_management test_task_management.cpp)
add_deskmon_unit_test(test_services_idle_auth test_services_idle_auth.cpp)
add_deskmon_unit_test(test_updater test_updater.cpp)
add_deskmon_unit_test(test_app_controller_and_platform test_app_controller_and_platform.cpp)

qt_add_executable(test_qml_components test_qml_components.cpp)
target_compile_definitions(test_qml_components PRIVATE
    QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/qml"
)
qt_add_resources(test_qml_components "test_qml_images"
    PREFIX "/"
    BASE "${CMAKE_SOURCE_DIR}/resources/images"
    FILES
        "${CMAKE_SOURCE_DIR}/resources/images/icon.ico"
        "${CMAKE_SOURCE_DIR}/resources/images/icon.png"
)
qt_add_resources(test_qml_components "test_qml_icons"
    PREFIX "/icons"
    BASE "${CMAKE_SOURCE_DIR}/resources/icons"
    FILES
        "${CMAKE_SOURCE_DIR}/resources/icons/search.svg"
        "${CMAKE_SOURCE_DIR}/resources/icons/check.svg"
        "${CMAKE_SOURCE_DIR}/resources/icons/close.svg"
        "${CMAKE_SOURCE_DIR}/resources/icons/settings.svg"
        "${CMAKE_SOURCE_DIR}/resources/icons/refresh.svg"
        "${CMAKE_SOURCE_DIR}/resources/icons/website.svg"
        "${CMAKE_SOURCE_DIR}/resources/icons/light_mode.svg"
        "${CMAKE_SOURCE_DIR}/resources/icons/dark_mode.svg"
)
target_link_libraries(test_qml_components PRIVATE
    DeskmonCore
    Qt6::Test
    Qt6::QuickTest
    Qt6::QuickControls2
)
add_test(NAME test_qml_components COMMAND test_qml_components)
set_tests_properties(test_qml_components PROPERTIES ENVIRONMENT "${UNIT_TEST_ENV}")
