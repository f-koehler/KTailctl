#ifndef KTAILCTL_TAILSCALE_HPP
#define KTAILCTL_TAILSCALE_HPP

#include <QJSEngine>
#include <QMap>
#include <QMutex>
#include <QObject>
#include <QQmlEngine>
#include <QString>
#include <QTimer>
#include <QtQmlIntegration/qqmlintegration.h>
#include <qproperty.h>
#include <qtmetamacros.h>
#include <qttypetraits.h>

#include "ktailctl_config.h"
#include "ping/pinger.hpp"
#include "preferences/preferences.hpp"
#include "property_list_model.hpp"
#include "status/login_profile.hpp"
#include "status/status.hpp"
#include "taildrop/receiver.hpp"
#include "taildrop/sender.hpp"

using LoginProfileModelBase = PropertyListModel<LoginProfile, PropertyListModelOwnership::External>;

class LoginProfileModel : public LoginProfileModelBase
{
    Q_OBJECT
    QML_ANONYMOUS
public:
    using LoginProfileModelBase::LoginProfileModelBase;
};

class Tailscale : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    using LoginProfileModel = ::LoginProfileModel;

    inline static Tailscale *s_instance = nullptr;
    static auto create(QQmlEngine * /*engine*/, QJSEngine * /*jsEngine*/) -> Tailscale *
    {
        // main() keeps using it after the engine is gone, so the engine must not delete it.
        QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
        return s_instance;
    }
    static void setQmlInstance(Tailscale *instance)
    {
        s_instance = instance;
    }

    Q_PROPERTY(Status *status READ status CONSTANT FINAL)
    Q_PROPERTY(Preferences *preferences READ preferences CONSTANT FINAL)
    Q_PROPERTY(Taildrop::Sender *taildropSender READ taildropSender CONSTANT FINAL)
    Q_PROPERTY(Taildrop::Receiver *taildropReceiver READ taildropReceiver CONSTANT FINAL)
    Q_PROPERTY(LoginProfileModel *loginProfiles READ loginProfileModel CONSTANT FINAL)
    Q_PROPERTY(QString currentLoginProfileId READ currentLoginProfileId BINDABLE bindableCurrentLoginProfileId NOTIFY currentLoginProfileIdChanged FINAL)

Q_SIGNALS:
    void currentLoginProfileIdChanged();

private:
    QMutex mMutexLoginProfiles;

    Status *mStatus;
    Preferences *mPreferences;
    Taildrop::Sender *mTaildropSender;
    Taildrop::Receiver *mTaildropReceiver;
    QMap<QString, LoginProfile *> mLoginProfiles;
    LoginProfileModel *mLoginProfileModel;
    QMap<QString, Pinger *> mPingers;
    QTimer *mRefreshTimer;
    Q_OBJECT_BINDABLE_PROPERTY(Tailscale, QString, mCurrentLoginProfileId, &Tailscale::currentLoginProfileIdChanged)

public:
    // No default argument: QML would construct a second instance of its own instead of calling create().
    explicit Tailscale(QObject *parent)
        : QObject(parent)
        , mStatus(new Status(this))
        , mPreferences(new Preferences(this))
        , mTaildropSender(new Taildrop::Sender(this))
        , mTaildropReceiver(new Taildrop::Receiver(this))
        , mLoginProfileModel(new LoginProfileModel(this))
        , mRefreshTimer(new QTimer(this))
    {
        refreshLoginProfiles();

        // The inbox belongs to the login profile, and access to it depends on the operator.
        connect(this, &Tailscale::currentLoginProfileIdChanged, mTaildropReceiver, &Taildrop::Receiver::scheduleRestart);
        connect(mPreferences, &Preferences::operatorUserChanged, mTaildropReceiver, &Taildrop::Receiver::retryIfDenied);

        mRefreshTimer->setInterval(Config::refreshInterval());
        connect(mRefreshTimer, &QTimer::timeout, this, [this] {
            mStatus->refresh();
            mPreferences->refresh();
            refreshLoginProfiles();
        });
        connect(Config::self(), &Config::refreshIntervalChanged, this, [this] {
            mRefreshTimer->setInterval(Config::refreshInterval());
        });
        mRefreshTimer->start();
    }

    [[nodiscard]] auto status() const noexcept -> Status *
    {
        return mStatus;
    }

    [[nodiscard]] auto preferences() const noexcept -> Preferences *
    {
        return mPreferences;
    }

    [[nodiscard]] auto taildropSender() const noexcept -> Taildrop::Sender *
    {
        return mTaildropSender;
    }

    [[nodiscard]] auto taildropReceiver() const noexcept -> Taildrop::Receiver *
    {
        return mTaildropReceiver;
    }

    [[nodiscard]] auto loginProfileModel() const noexcept -> LoginProfileModel *
    {
        return mLoginProfileModel;
    }

    [[nodiscard]] auto currentLoginProfileId() const noexcept -> const QString &
    {
        return mCurrentLoginProfileId;
    }

    [[nodiscard]] auto bindableCurrentLoginProfileId() -> QBindable<QString>
    {
        return {&mCurrentLoginProfileId};
    }

    Q_INVOKABLE LoginProfile *loginProfileWithId(const QString &loginProfileId) const noexcept; // NOLINT(modernize-use-trailing-return-type)
    Q_INVOKABLE void refreshLoginProfiles();

    // Returns the (lazily created, cached) Pinger for the given Tailscale
    // address. Pingers live for the lifetime of the application so their
    // history survives navigating away from and back to a peer.
    Q_INVOKABLE Pinger *pinger(const QString &address); // NOLINT(modernize-use-trailing-return-type)

    Q_SLOT Q_INVOKABLE void up() const noexcept;
    Q_SLOT Q_INVOKABLE void down() const noexcept;
    Q_SLOT Q_INVOKABLE void toggle() const noexcept;
    Q_INVOKABLE void switchAccount(const QString &profileId) noexcept;
};

#endif // KTAILCTL_TAILSCALE_HPP
