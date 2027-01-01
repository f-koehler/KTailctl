ecm_qt_declare_logging_category(
        ktailctl
        HEADER
        "logging_main.hpp"
        IDENTIFIER
        "Logging::Main"
        CATEGORY_NAME
        "org.fkoehler.KTailctl"
        DEFAULT_SEVERITY
        Info
)

add_executable(
    ktailctl
    property_list_model.hpp
    main.cpp
    util.hpp
    util.cpp
    string_filter.hpp
    string_filter.cpp
    tailscale/preferences/app_connector.hpp
)
target_link_libraries(
    ktailctl
    PRIVATE
        Qt6::Core
        Qt6::Quick
        Qt6::Widgets
        Qt6::Qml
        KF6::CoreAddons
        KF6::I18n
        KF6::I18nQml
        KF6::DBusAddons
        KF6::GuiAddons
        KF6::IconThemes
        KF6::ConfigCore
        KF6::WindowSystem
)
# qmlcachegen, qmllint and qmlls only search Qt's own QML directory and those
# of packages found via CMake. Distributions that install QML modules elsewhere
# (e.g. Nix, where Kirigami's QML files are not in the same store path as its
# CMake config) list them in QML_IMPORT_PATH or QML2_IMPORT_PATH, which Qt reads
# at runtime. Pass them to the build tools as well, so they can resolve these
# types and compile more bindings to C++. Changes require a reconfigure.
set(_qml_import_paths "")
foreach(_var IN ITEMS QML_IMPORT_PATH QML2_IMPORT_PATH)
    if(DEFINED ENV{${_var}})
        cmake_path(
            CONVERT "$ENV{${_var}}"
            TO_CMAKE_PATH_LIST _qml_import_path_candidates
        )
        foreach(_path IN LISTS _qml_import_path_candidates)
            if(IS_DIRECTORY "${_path}")
                list(APPEND _qml_import_paths "${_path}")
            endif()
        endforeach()
    endif()
endforeach()
list(REMOVE_DUPLICATES _qml_import_paths)
ecm_add_qml_module(ktailctl URI org.fkoehler.KTailctl GENERATE_PLUGIN_SOURCE IMPORT_PATH ${_qml_import_paths})
# All QML is part of the module so that it is compiled ahead of time by
# qmlcachegen. The files are flattened into the module directory, so pages and
# components are available as types, e.g. KTailctl.PeerInfo.
ecm_target_qml_sources(
        ktailctl
        SOURCES
        ui/Main.qml
        ui/components/AuthError.qml
        ui/components/DaemonError.qml
        ui/components/OperatorWarning.qml
        ui/components/PingGraph.qml
        ui/components/TimeGraph.qml
        ui/components/TrafficGraph.qml
        ui/pages/About.qml
        ui/pages/ExitNodeList.qml
        ui/pages/LoginProfileInfo.qml
        ui/pages/LoginProfileList.qml
        ui/pages/PeerInfo.qml
        ui/pages/PeerList.qml
        ui/pages/Settings.qml
        ui/pages/TaildropReceive.qml
)
install(TARGETS ktailctl ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})

add_subdirectory(tailscale)
add_subdirectory(icons)
add_subdirectory(tray_icon)
add_subdirectory(config)

# Must be called here, build breaks if this is done inside config/CMakeLists.txt
kconfig_target_kcfg_file(ktailctl
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/config/ktailctl_config.kcfg
  CLASS_NAME Config
  MUTATORS
  DEFAULT_VALUE_GETTERS
  GENERATE_PROPERTIES
  PARENT_IN_CONSTRUCTOR
  SINGLETON
  NOTIFIERS
  USE_ENUM_TYPES
  GENERATE_MOC
)
