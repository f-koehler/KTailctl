add_ktailctl_test(test_tray_icon_exclusive_action_list
    SOURCES
        test_exclusive_action_list.cpp
        ${CMAKE_SOURCE_DIR}/src/tray_icon/tray_menu_util.cpp
    LIBS Qt6::Widgets
)
set_property(
    TEST test_tray_icon_exclusive_action_list
    APPEND
    PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
