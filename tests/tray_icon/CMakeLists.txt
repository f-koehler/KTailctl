add_ktailctl_test(test_tray_icon_exclusive_action_list
    SOURCES
        test_exclusive_action_list.cpp
    LIBS Qt6::Widgets)
set_property(TEST test_tray_icon_exclusive_action_list APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
