#ifndef KTAILCTL_UTIL_HPP
#define KTAILCTL_UTIL_HPP

#include <QDateTime>
#include <QJSEngine>
#include <QObject>
#include <QQmlEngine>
#include <QString>
#include <QUrl>
#include <QtQmlIntegration/qqmlintegration.h>
#include <qtmetamacros.h>

class Util : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    inline static Util *s_instance = nullptr;
    static auto create(QQmlEngine * /*engine*/, QJSEngine * /*jsEngine*/) -> Util *
    {
        return s_instance;
    }
    static void setQmlInstance(Util *instance)
    {
        s_instance = instance;
    }

    explicit Util(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    [[nodiscard]] Q_INVOKABLE static QString formatDurationHumanReadable(const QDateTime &dateTime); // NOLINT(modernize-use-trailing-return-type)
    Q_INVOKABLE static void setClipboardText(const QString &text);
    [[nodiscard]] Q_INVOKABLE static QString systemUser(); // NOLINT(modernize-use-trailing-return-type)
    [[nodiscard]] Q_INVOKABLE auto urlToPath(const QUrl &url) const -> QString;
};

#endif // KTAILCTL_UTIL_HPP
