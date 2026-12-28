#include "taildrop_job.hpp"
#include <KJob>
#include <QAtomicInteger>
#include <kjob.h>
#include <qatomic.h>
#include <qtmetamacros.h>
#include <qtypes.h>

[[nodiscard]] auto nextTaildropJobId() -> quint64
{
    static QAtomicInteger<quint64> next{1};
    return next.fetchAndAddOrdered(1);
}

TaildropJob::TaildropJob(QObject *parent)
    : KJob(parent)
{
}

Q_INVOKABLE void TaildropJob::dismiss()
{
    if (failed()) {
        Q_EMIT dismissed();
    }
}

[[nodiscard]] auto TaildropJob::currentFileName() const noexcept -> const QString &
{
    return mCurrentFileName;
}
[[nodiscard]] auto TaildropJob::progress() const -> double
{
    const qulonglong total = totalAmount(KJob::Bytes);
    return total > 0 ? static_cast<double>(processedAmount(KJob::Bytes)) / static_cast<double>(total) : 0.0;
}
[[nodiscard]] auto TaildropJob::failed() const -> bool
{
    return (error() != KJob::NoError) && (error() != KJob::KilledJobError);
}
[[nodiscard]] auto TaildropJob::errorMessage() const noexcept -> const QString &
{
    return mErrorMessage;
}

void TaildropJob::setCurrentFileName(const QString &name)
{
    const bool changed = (mCurrentFileName != name);
    mCurrentFileName = name;
    if (changed) {
        Q_EMIT progressChanged();
    }
}

void TaildropJob::fail(const QString &errorText, const QString &errorMessage)
{
    setError(KJob::UserDefinedError);
    setErrorText(errorText);
    mErrorMessage = errorMessage;
    setAutoDelete(false);
    Q_EMIT failedChanged();
    emitResult();
}
