#include "tray_menu_accounts.hpp"
#include "logging_tray_icon.hpp"
#include "tray_menu_util.hpp"
#include <QIcon>
#include <QModelIndex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPixmap>

#include "tray_icon/tray_menu_util.hpp"

TrayMenuAccounts::TrayMenuAccounts(Tailscale *tailscale, QWidget *parent)
    : QMenu(QStringLiteral("Accounts"), parent)
    , mTailscale(tailscale)
    , mRoleIndicesFound(true)
    , mRoleIndexId(tailscale->loginProfileModel()->roleIndexForProperty("id"))
    , mRoleIndexName(tailscale->loginProfileModel()->roleIndexForProperty("name"))
    , mNetworkManager(new QNetworkAccessManager(this))
    , mAccountActions(this, tr("No accounts"), [this](const QString &profileId) {
        mTailscale->switchAccount(profileId);
        // Show the account that is really current, also if switching failed.
        rebuildMenu();
    })
{
    setIcon(QIcon::fromTheme(QStringLiteral("system-users")));
    if (mRoleIndexId == -1) {
        qCCritical(Logging::TrayIcon) << "Failed to find role index for id";
        mRoleIndicesFound = false;
    }
    if (mRoleIndexName == -1) {
        qCCritical(Logging::TrayIcon) << "Failed to find role index for name";
        mRoleIndicesFound = false;
    }
    QTimer *timer = makeRebuildTimer(this, [this] {
        rebuildMenu();
    });
    rebuildOnModelChange(mTailscale->loginProfileModel(), timer);
    connect(mTailscale, &Tailscale::currentLoginProfileIdChanged, timer, [timer] {
        timer->start();
    });
    connect(this, &TrayMenuAccounts::avatarLoaded, timer, [timer] {
        timer->start();
    });
    rebuildMenu();
}

void TrayMenuAccounts::fetchAvatar(const QString &url)
{
    if (url.isEmpty() || mAvatarCache.contains(url)) {
        return;
    }
    mAvatarCache[url] = QIcon::fromTheme(QStringLiteral("user"));
    auto *reply = mNetworkManager->get(QNetworkRequest(QUrl(url)));
    connect(reply, &QNetworkReply::finished, this, [this, url, reply] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            return;
        }
        QPixmap pixmap;
        pixmap.loadFromData(reply->readAll());
        if (!pixmap.isNull()) {
            mAvatarCache[url] = QIcon(pixmap);
            Q_EMIT avatarLoaded();
        }
    });
}

QIcon TrayMenuAccounts::resolveIcon(const QString &picUrl)
{
    if (picUrl.isEmpty()) {
        return QIcon::fromTheme(QStringLiteral("user"));
    }
    if (mAvatarCache.contains(picUrl)) {
        return mAvatarCache[picUrl];
    }
    fetchAvatar(picUrl);
    return QIcon::fromTheme(QStringLiteral("user"));
}

void TrayMenuAccounts::rebuildMenu()
{
    if (!mRoleIndicesFound) {
        return;
    }

    QList<ExclusiveActionList::Entry> accounts;
    const QString currentId = mTailscale->currentLoginProfileId();
    const int rows = mTailscale->loginProfileModel()->rowCount(QModelIndex{});
    for (int row = 0; row < rows; ++row) {
        const QModelIndex index = mTailscale->loginProfileModel()->index(row, 0);
        QString profileId = mTailscale->loginProfileModel()->data(index, mRoleIndexId).toString();
        QString name = mTailscale->loginProfileModel()->data(index, mRoleIndexName).toString();

        QIcon icon = QIcon::fromTheme(QStringLiteral("user"));
        if (const LoginProfile *profile = mTailscale->loginProfileWithId(profileId)) {
            icon = resolveIcon(profile->userProfile()->profilePicUrl());
        }
        accounts.append({.id = std::move(profileId), .text = std::move(name), .icon = std::move(icon)});
    }
    mAccountActions.sync(accounts, currentId);
}
