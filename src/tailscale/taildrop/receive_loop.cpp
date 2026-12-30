#include "receive_loop.hpp"
// IWYU pragma: no_include <compare>
// IWYU pragma: no_include <ratio>

#include <QByteArray>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLoggingCategory>
#include <QStorageInfo>
#include <QStringLiteral>
#include <QUrl>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <libktailctl_wrapper.h>
#include <qscopeguard.h>
#include <unistd.h>

#include "go_string.hpp"
#include "ktailctl_config.h"
#include "logging_taildrop.hpp"

extern "C" void taildropReceiveProgressCallback(void *userdata, int64_t bytes)
{
    static_cast<Taildrop::ReceiveState *>(userdata)->bytes.store(bytes);
}

namespace Taildrop
{

ReceiveState::~ReceiveState()
{
    tailscaleTaildropRelease(id);
}

namespace
{
constexpr std::chrono::seconds ListWait{3600};
constexpr int MaxBackoffFactor = 60; // 5 minutes
}

ReceiveLoop::ReceiveLoop(Receiver *receiver,
                         QString directory,
                         ConflictStrategy strategy,
                         std::chrono::milliseconds retryPause,
                         std::shared_ptr<ReceiveState> run,
                         std::stop_token stop)
    : mReceiver(receiver)
    , mDirectory(std::move(directory))
    , mStrategy(strategy)
    , mRetryPause(retryPause)
    , mRun(std::move(run))
    , mStop(std::move(stop))
    , mStartTime(QDateTime::currentDateTime())
{
}

void ReceiveLoop::run()
{
    if (mStop.stop_requested()) {
        return;
    }
    mStartTime = QDateTime::currentDateTime();
    if (const QString error = checkDirectory(); !error.isEmpty()) {
        end(error, false);
        return;
    }

    std::chrono::seconds wait{0}; // to learn quickly whether the inbox is usable
    while (!mEnded && !mStop.stop_requested()) {
        const InboxResult listing = parseResult(tailscaleTaildropWaitingFiles(mRun->id, wait.count()));
        if (mStop.stop_requested() || listing.kind == u"cancelled") {
            return;
        }
        if (listing.kind == u"accessDenied") {
            end(listing.error, true);
            return;
        }
        if (!listing.error.isEmpty()) {
            setState(Receiver::State::Error, listing.error);
            pause();
            wait = std::chrono::seconds{0};
            continue;
        }

        mProfile = listing.profile;
        forgetGone(listing.files);
        setState(Receiver::State::Waiting);
        for (const InboxFile &file : listing.files) {
            if (mEnded || mStop.stop_requested()) {
                return;
            }
            receive(file);
            setState(Receiver::State::Waiting);
        }

        // Files that are left over keep a blocking wait from blocking.
        if (mRemembered.isEmpty()) {
            wait = ListWait;
        } else {
            pause();
            wait = std::chrono::seconds{0};
        }
    }
}

void ReceiveLoop::setState(Receiver::State state, const QString &error)
{
    post([state, error](Receiver &receiver) {
        receiver.setState(state, error);
    });
}

void ReceiveLoop::end(const QString &error, bool accessDenied)
{
    mEnded = true;
    post([error, accessDenied](Receiver &receiver) {
        receiver.onLoopEnded(error, accessDenied);
    });
}

[[nodiscard]] auto ReceiveLoop::checkDirectory() const -> QString
{
    // Only the default is created: a directory the user chose may be on a disk that is not mounted.
    if (mDirectory == Config::self()->defaultTaildropReceiveDirectoryValue().toLocalFile()) {
        QDir().mkpath(mDirectory);
    }
    if (!QDir::isAbsolutePath(mDirectory) || !QDir(mDirectory).exists()) {
        return QCoreApplication::translate("Taildrop", "The download directory %1 does not exist").arg(mDirectory);
    }
    if (QFileInfo::exists(QStringLiteral("/.flatpak-info")) && QStorageInfo(mDirectory).fileSystemType() == "tmpfs") {
        return QCoreApplication::translate("Taildrop", "Choose a download directory, files in %1 would be lost").arg(mDirectory);
    }
    const auto probe = createPartFile(mDirectory);
    if (!probe) {
        return probe.error();
    }
    ::close(probe->fd);
    QFile::remove(probe->path);

    // remove old partial downloads
    std::ranges::for_each(QDir(stagingDirectory(mDirectory)).entryInfoList({QStringLiteral(".ktailctl-receive-*.part")}, QDir::Files | QDir::Hidden),
                          [this](const QFileInfo &info) {
                              if (info.lastModified() < mStartTime) {
                                  QFile::remove(info.filePath());
                              }
                          });

    return {};
}

void ReceiveLoop::forgetGone(const QList<InboxFile> &files)
{
    mRemembered.removeIf([&files](const auto &entry) {
        return std::ranges::none_of(files, [&entry](const InboxFile &file) {
            return Key{file.name, file.size} == entry.key();
        });
    });
}

void ReceiveLoop::receive(const InboxFile &file)
{
    const Key key{file.name, file.size};
    const auto known = mRemembered.constFind(key);
    const bool announce = known == mRemembered.cend();
    if (!announce && std::chrono::steady_clock::now() < known->retryAt) {
        return;
    }
    // A delete that failed may have happened anyway, and this be a new file of the same name and size. Only the content tells.
    const QString savedAs = announce ? QString() : known->savedAs;

    if (!isSafeFileName(file.name)) {
        failed(file, QCoreApplication::translate("Taildrop", "Invalid file name"), announce, false);
        return;
    }
    if (savedAs.isEmpty() && mStrategy == ConflictStrategy::Skip && pathExists(QDir(mDirectory).filePath(file.name))) {
        failed(file, QCoreApplication::translate("Taildrop", "A file with this name exists already"), announce, false);
        return;
    }

    mRun->bytes.store(0);
    if (savedAs.isEmpty()) {
        post([file](Receiver &receiver) {
            receiver.onFileStarted(file.name, file.size);
        });
    }

    const auto part = createPartFile(mDirectory);
    if (!part) {
        failed(file, part.error(), announce, true);
        return;
    }
    const auto removePart = qScopeGuard([&part] {
        ::close(part->fd);
        QFile::remove(part->path);
    });

    GoStringHolder name(file.name);
    const InboxResult fetched = parseResult(tailscaleTaildropFetch(mRun->id, name.get(), part->fd, &taildropReceiveProgressCallback, mRun.get()));
    if (mStop.stop_requested() || fetched.kind == u"cancelled") {
        return;
    }
    if (fetched.kind == u"accessDenied") {
        end(fetched.error, true);
        return;
    }
    if (!fetched.error.isEmpty()) {
        failed(file, fetched.error, announce, true);
        return;
    }

    if (!savedAs.isEmpty() && sameContent(part->path, savedAs)) {
        post([file](Receiver &receiver) {
            receiver.removeFailedJobsForFile(file.name, file.size);
        });
        remove(file, savedAs);
        return;
    }

    const auto saved = commitFile(part->path, mDirectory, file.name, mStrategy, mStop);
    if (!saved) {
        if (!mStop.stop_requested()) {
            failed(file, saved.error(), announce, true);
        }
        return;
    }
    post([file](Receiver &receiver) {
        receiver.onFileSaved(file.name, file.size);
    });
    remove(file, *saved);
}

void ReceiveLoop::remove(const InboxFile &file, const QString &savedAs)
{
    GoStringHolder name(file.name);
    GoStringHolder profile(mProfile);
    const InboxResult result = parseResult(tailscaleTaildropDeleteFile(name.get(), profile.get()));
    if (result.error.isEmpty()) {
        mRemembered.remove({file.name, file.size});
        return;
    }
    qCWarning(Logging::Taildrop) << "Cannot remove" << file.name << "from the inbox:" << result.error;
    RememberedFile &entry = mRemembered[{file.name, file.size}];
    entry.savedAs = savedAs;
    backOff(entry);
    if (result.kind == u"accessDenied") {
        end(result.error, true);
    }
}

void ReceiveLoop::failed(const InboxFile &file, const QString &error, bool announce, bool backoff)
{
    // cppcheck-suppress variableScope
    RememberedFile &entry = mRemembered[{file.name, file.size}];
    if (backoff) {
        backOff(entry);
    }
    qCWarning(Logging::Taildrop) << "Failed to receive" << file.name << ":" << error;
    if (announce || backoff) {
        post([file, error, announce](Receiver &receiver) {
            receiver.onFileFailed(file.name, file.size, error, announce);
        });
    }
}

void ReceiveLoop::backOff(RememberedFile &entry) const
{
    entry.delay = entry.delay.count() == 0 ? mRetryPause : std::min(entry.delay * 2, mRetryPause * MaxBackoffFactor);
    entry.retryAt = std::chrono::steady_clock::now() + entry.delay;
}

void ReceiveLoop::pause()
{
    std::unique_lock lock(mMutex);
    mWakeUp.wait_for(lock, mStop, mRetryPause, [] {
        return false;
    });
}

auto ReceiveLoop::parseResult(char *json) -> ReceiveLoop::InboxResult
{
    const std::unique_ptr<char, decltype(&free)> owner(json, &free);
    const QJsonObject object = QJsonDocument::fromJson(QByteArray(json)).object();
    if (object.isEmpty()) {
        return {.files = {}, .profile = {}, .error = QStringLiteral("invalid reply"), .kind = QStringLiteral("other")};
    }
    InboxResult result{.files = {},
                       .profile = object.value(u"profile").toString(),
                       .error = object.value(u"error").toString(),
                       .kind = object.value(u"kind").toString()};
    const QJsonArray files = object.value(u"files").toArray();
    for (const auto &value : files) {
        const QJsonObject file = value.toObject();
        result.files.append({.name = file.value(u"name").toString(), .size = file.value(u"size").toInteger()});
    }
    return result;
}

} // namespace Taildrop
