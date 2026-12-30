#include "receive_files.hpp"

#include <QByteArray>
#include <QChar>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QLatin1String>
#include <QMessageLogger>
#include <QRandomGenerator>
#include <QStringBuilder>
#include <QStringLiteral>
#include <array>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <qtypes.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace Taildrop
{
namespace
{
constexpr int MaxNumberedNames = 99;
// Received files are not readable by "others".
constexpr mode_t FileMode = 0640;
constexpr mode_t StagingMode = 0700;

auto tr(const char *text) -> QString
{
    return QCoreApplication::translate("Taildrop", text);
}

auto errnoMessage(int error) -> QString
{
    return qt_error_string(error);
}

// Returns 0 or an errno value.
auto writeAll(int fd, const char *data, ssize_t size) -> int
{
    for (ssize_t done = 0; done < size;) {
        const ssize_t written = ::write(fd, data + done, static_cast<size_t>(size - done));
        if (written < 0) {
            return errno;
        }
        done += written;
    }
    return 0;
}

// Returns 0 or an errno value.
auto copyContent(int input, int output, const std::stop_token &stop) -> int
{
    std::array<char, 64 * 1024> buffer{};
    while (!stop.stop_requested()) {
        const ssize_t read = ::read(input, buffer.data(), buffer.size());
        if (read <= 0) {
            return read == 0 ? 0 : errno;
        }
        if (const int error = writeAll(output, buffer.data(), read); error != 0) {
            return error;
        }
    }
    return ECANCELED;
}

// Exclusive copy for filesystems without hard links. Returns 0 or an errno value. Unlike QFile::copy() it can be interrupted and reaches the disk.
auto copyNewFile(const QByteArray &source, const QByteArray &target, const std::stop_token &stop) -> int
{
    const int input = ::open(source.constData(), O_RDONLY | O_CLOEXEC);
    if (input < 0) {
        return errno;
    }
    const int output = ::open(target.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, FileMode);
    if (output < 0) {
        const int error = errno;
        ::close(input);
        return error;
    }

    int error = copyContent(input, output, stop);
    if (error == 0 && ::fsync(output) != 0) {
        error = errno;
    }
    if (::close(output) != 0 && error == 0) {
        error = errno;
    }
    ::close(input);
    if (error != 0) {
        ::unlink(target.constData());
    }
    return error;
}

// The new name has to survive a power cut too, because the inbox copy is deleted next.
auto syncDirectory(const QString &directory) -> int
{
    const int fd = ::open(QFile::encodeName(directory).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        return errno;
    }
    // Some filesystems cannot sync directories and say EINVAL.
    const int error = (::fsync(fd) != 0 && errno != EINVAL) ? errno : 0;
    ::close(fd);
    return error;
}
} // namespace

auto isSafeFileName(const QString &name) -> bool
{
    return !name.isEmpty() && name != QLatin1String(".") && name != QLatin1String("..") && !name.contains(u'/') && !name.contains(u'\\')
        && !name.contains(QChar(u'\0'));
}

auto numberedName(const QString &name, int number) -> QString
{
    const qsizetype dot = name.lastIndexOf(u'.');
    const qsizetype split = dot > 0 ? dot : name.size();
    return name.left(split) + QStringLiteral(" (%1)").arg(number) + name.mid(split);
}

auto pathExists(const QString &path) -> bool
{
    struct stat info{};
    return ::lstat(QFile::encodeName(path).constData(), &info) == 0;
}

auto sameContent(const QString &path, const QString &other) -> bool
{
    constexpr qint64 chunkSize = 64 * 1024;
    const QFileInfo info(other);
    QFile first(path);
    QFile second(other);
    if (info.isSymLink() || !info.isFile() || !first.open(QIODevice::ReadOnly) || !second.open(QIODevice::ReadOnly) || first.size() != second.size()) {
        return false;
    }
    while (!first.atEnd()) {
        const QByteArray chunk = first.read(chunkSize);
        if (chunk.isEmpty() || chunk != second.read(chunkSize)) {
            return false;
        }
    }
    return true;
}

auto stagingDirectory(const QString &directory) -> QString
{
    return QDir(directory).filePath(QStringLiteral(".ktailctl-receive"));
}

auto createPartFile(const QString &directory) -> std::expected<PartFile, QString>
{
    const QString staging = stagingDirectory(directory);
    const QByteArray encoded = QFile::encodeName(staging);
    if (::mkdir(encoded.constData(), StagingMode) != 0 && errno != EEXIST) {
        return std::unexpected(tr("Cannot create a file in %1: %2").arg(directory, errnoMessage(errno)));
    }
    // Others who can write to the directory may have put something else there.
    struct stat info{};
    if (::lstat(encoded.constData(), &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != ::geteuid()) {
        return std::unexpected(tr("%1 is not a directory of yours").arg(staging));
    }
    if ((info.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        ::chmod(encoded.constData(), StagingMode);
    }
    const QString path = QDir(staging).filePath(QStringLiteral(".ktailctl-receive-%1.part").arg(QRandomGenerator::global()->generate64(), 0, 36));
    const int fd = ::open(QFile::encodeName(path).constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, FileMode);
    if (fd < 0) {
        return std::unexpected(tr("Cannot create a file in %1: %2").arg(directory, errnoMessage(errno)));
    }
    return PartFile{.path = path, .fd = fd};
}

auto commitFile(const QString &partPath, // NOSONAR: complexity slightly above the threshold, ok
                const QString &directory,
                const QString &name,
                ConflictStrategy strategy,
                const std::stop_token &stop) -> std::expected<QString, QString>
{
    const QByteArray source = QFile::encodeName(partPath);
    const QDir dir(directory);
    const auto failure = [&name](const QString &reason) {
        return std::unexpected(tr("Cannot save %1: %2").arg(name, reason));
    };
    const auto synced = [&](const QString &path) -> std::expected<QString, QString> {
        if (const int error = syncDirectory(directory); error != 0) {
            return failure(errnoMessage(error));
        }
        return path;
    };

    if (strategy == ConflictStrategy::Overwrite) {
        const QString path = dir.filePath(name);
        // rename() replaces the directory entry, so a symlink at the name is not followed.
        if (std::rename(source.constData(), QFile::encodeName(path).constData()) != 0) {
            return failure(errnoMessage(errno));
        }
        return synced(path);
    }

    const int attempts = strategy == ConflictStrategy::Rename ? MaxNumberedNames : 0;
    for (int number = 0; number <= attempts; ++number) {
        const QString path = dir.filePath(number == 0 ? name : numberedName(name, number));
        const QByteArray target = QFile::encodeName(path);
        // Not QFile::link(), which makes a symlink.
        int error = ::link(source.constData(), target.constData()) == 0 ? 0 : errno;
        if (error != 0 && error != EEXIST) {
            // No hard links (FAT, for example): unlike a copy, a rename cannot leave a cut-off file.
            error = ::renameat2(AT_FDCWD, source.constData(), AT_FDCWD, target.constData(), RENAME_NOREPLACE) == 0 ? 0 : errno;
        }
        if (error != 0 && error != EEXIST) {
            error = copyNewFile(source, target, stop);
        }
        if (error == 0) {
            auto result = synced(path);
            if (!result) {
                // Left in place, every retry would add another copy.
                ::unlink(target.constData());
            }
            return result;
        }
        if (error != EEXIST) {
            return failure(errnoMessage(error));
        }
    }
    return failure(tr("a file with this name exists already"));
}
} // namespace Taildrop
