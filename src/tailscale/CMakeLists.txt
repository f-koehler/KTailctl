add_subdirectory(status)
add_subdirectory(wrapper)
add_subdirectory(preferences)
add_subdirectory(ping)
add_subdirectory(taildrop)

ecm_qt_declare_logging_category(
  ktailctl
  HEADER
  "logging_tailscale.hpp"
  IDENTIFIER
  "Logging::TailscaleMain"
  CATEGORY_NAME
  "org.fkoehler.KTailctl.Tailscale"
  DEFAULT_SEVERITY
  Info
)

target_sources(
    ktailctl
    PRIVATE
        go_buffer.hpp
        tailscale.hpp
        tailscale.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/logging_tailscale.cpp
)
target_include_directories(
    ktailctl
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}
)
