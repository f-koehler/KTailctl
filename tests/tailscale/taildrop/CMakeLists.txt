add_ktailctl_test(test_taildrop_receive_job
    SOURCES
        test_taildrop_receive_job.cpp
        ${CMAKE_SOURCE_DIR}/src/tailscale/taildrop/taildrop_job.cpp
        ${CMAKE_SOURCE_DIR}/src/tailscale/taildrop/taildrop_receive_job.cpp
    LIBS KF6::CoreAddons
)

find_package(
    KF6
    ${KF6_MIN_VERSION}
    REQUIRED
    COMPONENTS Config Notifications CoreAddons
)

# The receiver against a stub of the Go wrapper, so no test can reach tailscaled.
set(_taildrop ${CMAKE_SOURCE_DIR}/src/tailscale/taildrop)
add_ktailctl_test(test_taildrop_receiver
    SOURCES
        test_taildrop_receiver.cpp
        ${_taildrop}/taildrop_job.cpp
        ${_taildrop}/taildrop_receive_job.cpp
        ${_taildrop}/taildrop_receive_files.cpp
        ${_taildrop}/taildrop_receiver.cpp
        ${_taildrop}/taildrop_receive_loop.cpp
    LIBS KF6::CoreAddons KF6::ConfigCore KF6::ConfigGui KF6::Notifications
)
ecm_qt_declare_logging_category(test_taildrop_receiver
    HEADER logging_taildrop.hpp
    IDENTIFIER "Logging::Taildrop"
    CATEGORY_NAME "org.fkoehler.KTailctl.Taildrop"
)
kconfig_target_kcfg_file(test_taildrop_receiver
    FILE ${CMAKE_SOURCE_DIR}/src/config/ktailctl_config.kcfg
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
target_include_directories(
    test_taildrop_receiver
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src/tailscale
        ${_taildrop}
        ${CMAKE_CURRENT_BINARY_DIR}
)
# Plain string literals keep the test readable.
target_compile_options(test_taildrop_receiver PRIVATE -UQT_NO_CAST_FROM_ASCII)
