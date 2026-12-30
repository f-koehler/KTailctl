ecm_qt_declare_logging_category(
  ktailctl
  HEADER
  "logging_taildrop.hpp"
  IDENTIFIER
  "Logging::Taildrop"
  CATEGORY_NAME
  "org.fkoehler.KTailctl.Taildrop"
  DEFAULT_SEVERITY
  Info
)

target_sources(
    ktailctl
    PRIVATE
        send_job.hpp
        send_job.cpp
        sender.hpp
        sender.cpp
        receive_job.hpp
        receive_job.cpp
        receiver.hpp
        receiver.cpp
        receive_files.hpp
        receive_files.cpp
        job.hpp
        job.cpp
        receive_loop.hpp
        receive_loop.cpp
        send_job_state.hpp
        ${CMAKE_CURRENT_BINARY_DIR}/logging_taildrop.cpp
)
target_include_directories(
    ktailctl
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}
)
target_link_libraries(ktailctl PRIVATE KF6::ThreadWeaver KF6::Notifications)
