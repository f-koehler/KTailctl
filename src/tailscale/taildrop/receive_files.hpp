#ifndef KTAILCTL_TAILSCALE_TAILDROP_RECEIVE_FILES_HPP
#define KTAILCTL_TAILSCALE_TAILDROP_RECEIVE_FILES_HPP

#include <QString>
#include <expected>
#include <stop_token>

#include "ktailctl_config.h"

// What the receiver does to files. Free of the receiver itself, so that it can be tested on its own.
namespace Taildrop
{
using ConflictStrategy = Config::EnumTaildropReceiveConflictStrategy::type;

/// The name comes from a remote peer: it must name a file right inside the target directory.
[[nodiscard]] auto isSafeFileName(const QString &name) -> bool;

/// "a.tar.gz" becomes "a.tar (N).gz", ".bashrc" becomes ".bashrc (N)".
[[nodiscard]] auto numberedName(const QString &name, int number) -> QString;

/// Whether anything, including a dangling symlink, is at the path.
[[nodiscard]] auto pathExists(const QString &path) -> bool;

/// Where partial downloads are kept: a private directory on the same filesystem as directory. Only what is in there may be cleaned up.
[[nodiscard]] auto stagingDirectory(const QString &directory) -> QString;

/// Whether other is a regular file with the same bytes as the file at path.
[[nodiscard]] auto sameContent(const QString &path, const QString &other) -> bool;

struct PartFile {
    QString path;
    int fd = -1; // open for writing, the caller closes it
};

/// Creates a new, empty file to receive into, in stagingDirectory(directory). Returns it, or what went wrong.
[[nodiscard]] auto createPartFile(const QString &directory) -> std::expected<PartFile, QString>;

/// Gives the complete file at partPath its final name and makes sure that is on the disk. Returns the final path, or what went wrong. Only Overwrite replaces
/// anything. The caller removes partPath, which may be gone already.
[[nodiscard]] auto
commitFile(const QString &partPath, const QString &directory, const QString &name, ConflictStrategy strategy, const std::stop_token &stop = {})
    -> std::expected<QString, QString>;
} // namespace Taildrop

#endif
