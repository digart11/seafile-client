#include <stdlib.h>

#include <QtGlobal>

#include <QtWidgets>
#include <QApplication>
#include <QDesktopServices>
#include <QSet>
#include <QDebug>
#include <QMenuBar>
#include <QRunnable>
#include <QSysInfo>
#include <QCoreApplication>

#include "i18n.h"
#include "rpc/local-repo.h"
#include "utils/utils.h"
#include "utils/utils-mac.h"
#include "utils/file-utils.h"
#include "seafile-applet.h"
#include "configurator.h"
#include "rpc/rpc-client.h"
#include "main-window.h"
#include "settings-dialog.h"
#include "settings-mgr.h"
#include "daemon-mgr.h"
#include "server-status-service.h"
#include "api/commit-details.h"
#include "sync-errors-dialog.h"
#include "account-mgr.h"
#include "filebrowser/progress-dialog.h"

#include "tray-icon.h"
#include "graphite-issues-live.h"
#if defined(Q_OS_MACOS)
#include "traynotificationmanager.h"
// QT's platform apis
// http://qt-project.org/doc/qt-4.8/exportedfunctions.html
extern void qt_mac_set_dock_menu(QMenu *menu);
#endif
#include "utils/utils-mac.h"

#if defined(Q_OS_LINUX)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#endif

#include "src/ui/about-dialog.h"
#if defined(Q_OS_WIN32)
#include "utils/utils-win.h"
#endif

namespace {

const int kRefreshInterval = 1000;
const int kRotateTrayIconIntervalMilli = 250;
const int kMessageDisplayTimeMSecs = 5000;
#if defined(Q_OS_WIN32)
const QString kShellExtFixExecutableName = "shellext-fix.exe";
const QString kShellFixLogName = "shellext-fix.log";
#endif

QString folderToShow(const CommitDetails& details, const QString& worktree)
{
    QString path = worktree;
    if (!details.added_files.empty()) {
        path = pathJoin(worktree, details.added_files[0]);
    } else if (!details.modified_files.empty()) {
        path = pathJoin(worktree, details.modified_files[0]);
    } else if (!details.added_dirs.empty()) {
        path = pathJoin(worktree, details.added_dirs[0]);
    } else if (!details.renamed_files.empty()) {
        path = pathJoin(worktree, details.renamed_files[0].second);
    } else if (!details.deleted_files.empty()) {
        path = getParentPath(pathJoin(worktree, details.deleted_files[0]));
    } else if (!details.deleted_dirs.empty()) {
        path = getParentPath(pathJoin(worktree, details.deleted_dirs[0]));
    }
    return path;
}

// Read the commit diff from daemon rpc. We need to run it in a separate thread
// since this may block for a while.
class DiffReader : public QRunnable
{
public:
    DiffReader(const LocalRepo &repo,
               const QString &previous_commit_id,
               const QString &commit_id)
        : repo_(repo),
          commit_id_(commit_id),
          previous_commit_id_(previous_commit_id){};

    void run()
    {
        CommitDetails details;
        seafApplet->rpcClient()->getCommitDiff(
            repo_.id, previous_commit_id_, commit_id_, &details);
        showInGraphicalShell(folderToShow(details, repo_.worktree));
    }

private:
    const LocalRepo repo_;
    const QString commit_id_;
    const QString previous_commit_id_;
};

} // namespace

SeafileTrayIcon::SeafileTrayIcon(QObject *parent)
    : QSystemTrayIcon(parent),
      nth_trayicon_(0),
      rotate_counter_(0),
      state_(STATE_DAEMON_UP),
      next_message_msec_(0),
      sync_errors_dialog_(nullptr),
      about_dialog_(nullptr),
      log_dir_uploader_(nullptr)
{
    setState(STATE_DAEMON_DOWN);
    rotate_timer_ = new QTimer(this);
    connect(rotate_timer_, SIGNAL(timeout()), this, SLOT(rotateTrayIcon()));

    refresh_timer_ = new QTimer(this);
    connect(refresh_timer_, SIGNAL(timeout()), this, SLOT(refreshTrayIcon()));
    connect(refresh_timer_, SIGNAL(timeout()), this, SLOT(refreshTrayIconToolTip()));
#if defined(Q_OS_WIN32)
    connect(refresh_timer_, SIGNAL(timeout()), this, SLOT(checkTrayIconMessageQueue()));
#endif

    createActions();
    createContextMenu();

    connect(this, SIGNAL(activated(QSystemTrayIcon::ActivationReason)),
            this, SLOT(onActivated(QSystemTrayIcon::ActivationReason)));

#if !defined(Q_OS_LINUX)
    connect(this, SIGNAL(messageClicked()),
            this, SLOT(onMessageClicked()));
#endif

    hide();

    createGlobalMenuBar();
#if defined(Q_OS_MACOS)
    tnm = new TrayNotificationManager(this);
#endif
}

void SeafileTrayIcon::start()
{
    // The tray is constructed inside SeafileApplet's constructor; the global
    // applet pointer is only ready when the existing start lifecycle runs.
    if (!daemon_state_hooks_installed_) {
        connect(seafApplet->daemonManager(), &DaemonManager::daemonDead, this, [this] {
            daemon_available_ = false;
            rotate_timer_->stop();
            refreshTrayIcon();
        });
        connect(seafApplet->daemonManager(), &DaemonManager::daemonRestarted, this, [this] {
            daemon_available_ = true;
            refreshTrayIcon();
        });
#ifdef Q_OS_WIN
        // Reuse observations already made by the library model, without another timer.
        auto *rpc=seafApplet->rpcClient();
        connect(rpc,&SeafileRpcClient::localRepoObserved,this,[this](const QString &id,const LocalRepo &repo){
            if(!repo.isValid() || repo.sync_state==LocalRepo::SYNC_STATE_DONE) failed_repos_.remove(id);
            if(repo.isValid() && (GraphiteIssues::failed(repo) || GraphiteIssues::taskReport(repo.sync_error_code)))
                failed_repos_.insert(id);
        });
        connect(rpc,&SeafileRpcClient::localRepoDisconnected,this,[this](const QString &id){failed_repos_.remove(id);});
        connect(rpc,&SeafileRpcClient::cloneTasksObserved,this,[this](const std::vector<CloneTask> &tasks){
            clone_failed_=clone_pending_=false;
            for(const auto &task:tasks) if(task.isDisplayable()) {
                if(task.state=="error") clone_failed_=true; else clone_pending_=true;
            }
        });
#endif
        daemon_state_hooks_installed_ = true;
    }
    show();
    refresh_timer_->start(kRefreshInterval);
    sync_errors_dialog_ = new SyncErrorsDialog;
    sync_errors_dialog_->updateErrors();
}

void SeafileTrayIcon::createActions()
{
    disable_auto_sync_action_ = new QAction(tr("Disable auto sync"), this);
    connect(disable_auto_sync_action_, SIGNAL(triggered()), this, SLOT(disableAutoSync()));

    enable_auto_sync_action_ = new QAction(tr("Enable auto sync"), this);
    connect(enable_auto_sync_action_, SIGNAL(triggered()), this, SLOT(enableAutoSync()));

    quit_action_ = new QAction(tr("&Quit"), this);
    connect(quit_action_, SIGNAL(triggered()), this, SLOT(quitSeafile()));

    show_main_window_action_ = new QAction(tr("Show main window"), this);
    connect(show_main_window_action_, SIGNAL(triggered()), this, SLOT(showMainWindow()));

    settings_action_ = new QAction(tr("Settings"), this);
    settings_action_->setObjectName("traySettings");
    connect(settings_action_, SIGNAL(triggered()), this, SLOT(showSettingsWindow()));

    open_seafile_folder_action_ = new QAction(tr("Open %1 &folder").arg(getBrand()), this);
    open_seafile_folder_action_->setStatusTip(tr("open %1 folder").arg(getBrand()));
    connect(open_seafile_folder_action_, SIGNAL(triggered()), this, SLOT(openSeafileFolder()));

#if defined(Q_OS_WIN32)
    shellext_fix_action_ = new QAction(tr("Repair explorer extension"), this);
    connect(shellext_fix_action_, SIGNAL(triggered()), this, SLOT(shellExtFix()));
#endif
    open_log_directory_action_ = new QAction(tr("Open &logs folder"), this);
    open_log_directory_action_->setStatusTip(tr("open %1 log folder").arg(getBrand()));
    connect(open_log_directory_action_, SIGNAL(triggered()), this, SLOT(openLogDirectory()));

    upload_log_directory_action_ = new QAction(tr("Upload log files"), this);
    upload_log_directory_action_->setStatusTip(tr("upload %1 log files").arg(getBrand()));
    connect(upload_log_directory_action_, SIGNAL(triggered()), this, SLOT(uploadLogDirectory()));

    show_sync_errors_action_ = new QAction(tr("Device error history…"), this);
    show_sync_errors_action_->setStatusTip(tr("Show file sync errors"));
    connect(show_sync_errors_action_, SIGNAL(triggered()), this, SLOT(showSyncErrorsDialog()));

    about_action_ = new QAction(tr("&About"), this);
    about_action_->setStatusTip(tr("Show the application's About box"));
    connect(about_action_, SIGNAL(triggered()), this, SLOT(about()));

    open_help_action_ = new QAction(tr("&Online help"), this);
    open_help_action_->setStatusTip(tr("open %1 online help").arg(getBrand()));
    connect(open_help_action_, SIGNAL(triggered()), this, SLOT(openHelp()));
}

void SeafileTrayIcon::createContextMenu()
{
    // help_menu_ = new QMenu(tr("Help"), NULL);
    // help_menu_->addAction(about_action_);
    // help_menu_->addAction(open_help_action_);

    context_menu_ = new QMenu(NULL);
    context_menu_->addAction(show_main_window_action_);
    context_menu_->addAction(open_seafile_folder_action_);
    context_menu_->addAction(settings_action_);
    context_menu_->addSeparator();
    context_menu_->addAction(open_log_directory_action_);
 #if defined(Q_OS_WIN32)
    context_menu_->addAction(shellext_fix_action_);
 #endif
    context_menu_->addSeparator();
    //context_menu_->addAction(upload_log_directory_action_);
    connect(context_menu_->addAction(tr("Sync issues…")),&QAction::triggered,this,&SeafileTrayIcon::showIssues);
    context_menu_->addAction(show_sync_errors_action_);
    // context_menu_->addMenu(help_menu_);
    context_menu_->addSeparator();
    context_menu_->addAction(about_action_);
    context_menu_->addAction(open_help_action_);
    context_menu_->addSeparator();
    context_menu_->addAction(enable_auto_sync_action_);
    context_menu_->addAction(disable_auto_sync_action_);
    context_menu_->addSeparator();
    context_menu_->addAction(quit_action_);

    setContextMenu(context_menu_);
    connect(context_menu_, SIGNAL(aboutToShow()), this, SLOT(prepareContextMenu()));
}

void SeafileTrayIcon::prepareContextMenu()
{
    if (seafApplet->settingsManager()->autoSync()) {
        enable_auto_sync_action_->setVisible(false);
        disable_auto_sync_action_->setVisible(true);
    } else {
        enable_auto_sync_action_->setVisible(true);
        disable_auto_sync_action_->setVisible(false);
    }

    std::vector<SyncError> errors;
    bool success = seafApplet->rpcClient()->getSyncErrors(&errors, 0, 1);
    if (!success) {
        qDebug("failed to get sync errors");
        return;
    }

    if (errors.empty()) {
        show_sync_errors_action_->setEnabled(false);
    } else {
        show_sync_errors_action_->setEnabled(true);
    }
}

void SeafileTrayIcon::createGlobalMenuBar()
{
    // support it only on mac os x currently
    // TODO: destroy the objects when seafile closes
#ifdef Q_OS_MACOS
    // create qmenu used in menubar and docker menu
    global_menu_ = new QMenu(tr("File"));
    global_menu_->addAction(show_main_window_action_);
    global_menu_->addAction(open_seafile_folder_action_);
    global_menu_->addAction(settings_action_);
    global_menu_->addAction(open_log_directory_action_);
    //global_menu_->addAction(upload_log_directory_action_);
    global_menu_->addAction(show_sync_errors_action_);
    global_menu_->addSeparator();
    global_menu_->addAction(enable_auto_sync_action_);
    global_menu_->addAction(disable_auto_sync_action_);

    global_menubar_ = new QMenuBar(0);
    global_menubar_->addMenu(global_menu_);
    // TODO fix the line below which crashes under qt5.4.0
    //global_menubar_->addMenu(help_menu_);
    global_menubar_->setNativeMenuBar(true);
    qApp->setAttribute(Qt::AA_DontUseNativeMenuBar, false);

    global_menu_->setAsDockMenu();
#endif // Q_OS_MACOS
}

void SeafileTrayIcon::rotate(bool start)
{
    /* tray icon should not be refreshed on Gnome according to their guidelines */
#if defined(Q_OS_LINUX)
    const char *env = g_getenv("DESKTOP_SESSION");
    if (env != NULL &&
        (strcmp(env, "gnome") == 0 || strcmp(env, "gnome-wayland") == 0)) {
        return;
    }
#endif

    if (start) {
#ifdef Q_OS_WIN
        if (!pending_known_ || !pending_repos_.isEmpty()) return;
#endif
        rotate_counter_ = 0;
        if (!rotate_timer_->isActive()) {
            nth_trayicon_ = 0;
            rotate_timer_->start(kRotateTrayIconIntervalMilli);
        }
    } else {
        rotate_timer_->stop();
    }
}

void SeafileTrayIcon::showMessage(const QString &title,
                                  const QString &message,
                                  const QString &repo_id,
                                  const QString &commit_id,
                                  const QString &previous_commit_id,
                                  MessageIcon icon,
                                  bool is_error_message,
                                  SettingsManager::NotificationType category)
{
    if (!seafApplet->settingsManager()->notificationEnabled(category)) return;
#ifdef Q_OS_MACOS
    is_error_message_ = is_error_message;
    repo_id_ = repo_id;
    commit_id_ = commit_id;
    previous_commit_id_ = previous_commit_id;
    auto current_os_version = QOperatingSystemVersion::current();
    if (current_os_version < QOperatingSystemVersion(QOperatingSystemVersion::MacOS, 10, 8, 0)) {
        // qWarning("using old style notifications");
        QIcon info_icon(":/images/info.png");
        TrayNotificationWidget* trayNotification = new TrayNotificationWidget(info_icon.pixmap(32, 32), title, message);
        tnm->append(trayNotification);
        return;
    }
    // qWarning("using new style notifications");

    QSystemTrayIcon::showMessage(title, message, icon, 0);
#elif defined(Q_OS_LINUX)
    is_error_message_ = is_error_message;
    repo_id_ = repo_id;
    Q_UNUSED(icon);
    QVariantMap hints;
    QString brand = getBrand();
    QString icon_name = "seafile";
    hints["resident"] = QVariant(true);
    hints["desktop-entry"] = QVariant(brand);
    QList<QVariant> args = QList<QVariant>() << brand << quint32(0) << icon_name
                                             << title << message << QStringList () << hints << qint32(-1);
    QDBusMessage method = QDBusMessage::createMethodCall("org.freedesktop.Notifications","/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify");
    method.setArguments(args);
    QDBusConnection::sessionBus().asyncCall(method);
#else
    TrayMessage msg;
    msg.title = title;
    msg.message = message;
    msg.icon = icon;
    msg.repo_id = repo_id;
    msg.commit_id = commit_id;
    msg.previous_commit_id = previous_commit_id;
    msg.is_error_message = is_error_message;
    msg.category = category;
    if (pending_messages_.size() >= 50) pending_messages_.dequeue();
    pending_messages_.enqueue(msg);
#endif
}

void SeafileTrayIcon::rotateTrayIcon()
{
    if (rotate_counter_ >= 8 || !seafApplet->settingsManager()->autoSync()) {
        rotate_timer_->stop();
        refreshTrayIcon();
        return;
    }

    TrayState states[] = { STATE_TRANSFER_1, STATE_TRANSFER_2 };
    int index = nth_trayicon_ % 2;
    setIcon(stateToIcon(states[index]));

    nth_trayicon_++;
    rotate_counter_++;
}

void SeafileTrayIcon::setState(TrayState state, const QString& tip)
{
    // Different warning causes share an icon, but not the tooltip.
    setToolTip(tip.isEmpty() ? getBrand() : tip);
    if (state_ == state) {
        return;
    }

    QString tool_tip = tip.isEmpty() ? getBrand() : tip;

    setIcon(stateToIcon(state));
    setToolTip(tool_tip);
}

void SeafileTrayIcon::reloadTrayIcon()
{
    setIcon(stateToIcon(state_));

#if defined(Q_OS_LINUX)
    hide();
    show();
#endif
}

QIcon SeafileTrayIcon::getIcon(const QString& name)
{
    if (icon_cache_.contains(name)) {
        return icon_cache_[name];
    }

    QIcon icon(name);
#ifdef Q_OS_MACOS
    // The icon style has been changed to monochrome on macOS.
    icon.setIsMask(true);
#endif
    icon_cache_[name] = icon;
    return icon;
}

QIcon SeafileTrayIcon::stateToIcon(TrayState state)
{
    state_ = state;
#if defined(Q_OS_WIN32)
    const QString key=QStringLiteral("graphite/%1").arg(int(state));
    if(icon_cache_.contains(key))return icon_cache_.value(key);
    const QIcon brand(":/images/orange-cloud.ico");
    QIcon icon;
    for(int side:{16,20,24,32,40,48,64}){
        QPixmap pm(side,side);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
        p.scale(side/32.,side/32.);
        const QPixmap cloud=brand.pixmap(QSize(side,side),1.0);
        p.drawPixmap(QRect(0,0,32,32),cloud.isNull()?QPixmap(":/images/seafile-32.png"):cloud);
        if(state!=STATE_DAEMON_UP){
            const bool busy=state==STATE_TRANSFER_1||state==STATE_TRANSFER_2;
            const bool pause=state==STATE_DAEMON_AUTOSYNC_DISABLED;
            const bool offline=state==STATE_SERVERS_NOT_CONNECTED||state==STATE_DAEMON_DOWN;
            p.setPen(QPen(QColor("#202228"),1.5));
            p.setBrush(QColor(busy?"#89e2cc":pause?"#ffe2a3":offline?"#b8bfcd":"#ff8580"));
            p.drawEllipse(QPointF(24,24),7,7);
            p.setPen(QPen(QColor("#16232a"),2.4,Qt::SolidLine,Qt::RoundCap));
            if(busy)p.drawArc(QRectF(20,20,8,8),state==STATE_TRANSFER_1?0:180*16,245*16);
            else if(pause){p.drawLine(22,21,22,27);p.drawLine(26,21,26,27);}
            else if(offline)p.drawLine(21,27,27,21);
            else {p.drawLine(24,20,24,24);p.drawPoint(24,28);}
        }
        p.end();
        icon.addPixmap(pm);
    }
    icon_cache_.insert(key,icon);
    return icon;
#elif defined(Q_OS_MACOS)
    QString icon_name;

    switch (state) {
    case STATE_DAEMON_UP:
        icon_name = ":/images/mac/daemon_up";
        break;
    case STATE_DAEMON_DOWN:
        icon_name = ":/images/mac/daemon_down";
        break;
    case STATE_DAEMON_AUTOSYNC_DISABLED:
        icon_name = ":/images/mac/seafile_auto_sync_disabled";
        break;
    case STATE_TRANSFER_1:
        icon_name = ":/images/mac/seafile_transfer_1";
        break;
    case STATE_TRANSFER_2:
        icon_name = ":/images/mac/seafile_transfer_2";
        break;
    case STATE_SERVERS_NOT_CONNECTED:
        icon_name = ":/images/mac/seafile_warning";
        break;
    case STATE_HAVE_UNREAD_MESSAGE:
        icon_name = ":/images/mac/notification";
        break;
    }
    return getIcon(icon_name + ".png");
#else
    QString icon_name;
    switch (state) {
    case STATE_DAEMON_UP:
        icon_name = ":/images/daemon_up.png";
        break;
    case STATE_DAEMON_DOWN:
        icon_name = ":/images/daemon_down.png";
        break;
    case STATE_DAEMON_AUTOSYNC_DISABLED:
        icon_name = ":/images/seafile_auto_sync_disabled.png";
        break;
    case STATE_TRANSFER_1:
        icon_name = ":/images/seafile_transfer_1.png";
        break;
    case STATE_TRANSFER_2:
        icon_name = ":/images/seafile_transfer_2.png";
        break;
    case STATE_SERVERS_NOT_CONNECTED:
        icon_name = ":/images/seafile_warning.png";
        break;
    case STATE_HAVE_UNREAD_MESSAGE:
        icon_name = ":/images/notification.png";
        break;
    }
    return getIcon(icon_name);
#endif
}

void SeafileTrayIcon::showMainWindow()
{
    MainWindow *main_win = seafApplet->mainWindow();
    main_win->showWindow();
}

void SeafileTrayIcon::about()
{
    if (!about_dialog_) {
        about_dialog_ = new AboutDialog();
    }
    about_dialog_->show();
    about_dialog_->raise();
    about_dialog_->activateWindow();
    return;

//     QMessageBox::about(seafApplet->mainWindow(), tr("About %1").arg(getBrand()),
//                        tr("<h2>%1 Client %2</h2>").arg(getBrand()).arg(
//                            STRINGIZE(SEAFILE_CLIENT_VERSION))
// #if defined(SEAFILE_CLIENT_REVISION)
//                        .append("<h4> REV %1 </h4>")
//                        .arg(STRINGIZE(SEAFILE_CLIENT_REVISION))
// #endif
//                        );
}

void SeafileTrayIcon::openHelp()
{
    QString url;
    if (I18NHelper::getInstance()->isChinese()) {
        url = "https://cloud.seafile.com/published/seafile-user-manual/syncing_client/install_syncing_client.md";
    } else {
        url = "https://help.seafile.com/syncing_client/install_sync/";
    }
    openUrl(QUrl(url));
}

void SeafileTrayIcon::openSeafileFolder()
{
    openUrl(QUrl::fromLocalFile(seafApplet->configurator()->worktreeDir()));
}

void SeafileTrayIcon::shellExtFix()
{
#if defined(Q_OS_WIN32)
    QString application_dir = QCoreApplication::applicationDirPath();
    QString shellext_fix_path = pathJoin(application_dir, kShellExtFixExecutableName);

    QString log_dir = QDir(seafApplet->configurator()->ccnetDir()).absoluteFilePath("logs");
    QString log_path = pathJoin(log_dir, kShellFixLogName);
    QString shellext_fix_arg = QString("\"%1\"").arg(log_path);

    qWarning("will exec shellext fix command is: %s, the log path is: %s",
        toCStr(shellext_fix_path),
        toCStr(log_path));

    DWORD res = utils::win::runShellAsAdministrator(
        reinterpret_cast<LPCWSTR>(shellext_fix_path.utf16()),
        reinterpret_cast<LPCWSTR>(shellext_fix_arg.utf16()),
        SW_HIDE);
    if (res == 0) {
        seafApplet->warningBox(tr("Successfully fixed sync status icons for Explorer"));

    } else {
        seafApplet->warningBox(tr("Failed to fix sync status icons for Explorer"));
        qWarning("failed to fix sync status icons for explorer");
    }

#endif
}

void SeafileTrayIcon::openLogDirectory()
{
    QString log_path = QDir(seafApplet->configurator()->ccnetDir()).absoluteFilePath("logs");
    openUrl(QUrl::fromLocalFile(log_path));
}

void SeafileTrayIcon::uploadLogDirectory()
{
    if (!seafApplet->accountManager()->currentAccount().isValid()) {
        seafApplet->warningBox(tr("Please login first"));
        return;
    }

    if (log_dir_uploader_ == nullptr) {
        log_dir_uploader_ = new LogDirUploader();
        connect(log_dir_uploader_, SIGNAL(finished()), this, SLOT(clearUploader()));
        log_dir_uploader_->start();
    }
}

void SeafileTrayIcon::clearUploader()
{
    log_dir_uploader_ = nullptr;
}

void SeafileTrayIcon::showSettingsWindow()
{
    seafApplet->settingsDialog()->show();
    seafApplet->settingsDialog()->raise();
    seafApplet->settingsDialog()->activateWindow();
}

void SeafileTrayIcon::slotSyncErrorUpdate() {
    setSyncErrorStatus(true);
}

void SeafileTrayIcon::onActivated(QSystemTrayIcon::ActivationReason reason)
{
#if defined(Q_OS_WIN32)
    if (seafApplet->mainWindow()->hasGlassDashboard()) {
        MainWindow *window = seafApplet->mainWindow();
        if (reason == QSystemTrayIcon::DoubleClick) {
            // Qt's Windows tray backend suppresses the second release/Trigger
            // after DoubleClick. Do not suppress the next genuine single click.
            window->hide();
            window->openCloudFolder();
        } else if (reason == QSystemTrayIcon::Trigger) {
            window->toggleTrayDashboard(geometry());
        } else {
            if (reason == QSystemTrayIcon::MiddleClick) showMainWindow();
        }
        return; // Context menus and notifications retain their existing connections.
    }
#endif
#if !defined(Q_OS_MACOS)
    switch(reason) {
    case QSystemTrayIcon::Trigger: // single click
    case QSystemTrayIcon::MiddleClick:
    case QSystemTrayIcon::DoubleClick:
        showMainWindow();
        break;
    default:
        return;
    }
#endif
}

void SeafileTrayIcon::disableAutoSync()
{
    seafApplet->settingsManager()->setAutoSync(false);
}

void SeafileTrayIcon::enableAutoSync()
{
    seafApplet->settingsManager()->setAutoSync(true);
}

void SeafileTrayIcon::quitSeafile()
{
    QCoreApplication::exit(0);
}

void SeafileTrayIcon::refreshTrayIcon()
{
    if (!daemon_available_) {
        setState(STATE_DAEMON_DOWN, tr("Seafile daemon unavailable"));
        return;
    }
#ifdef Q_OS_WIN
    // The popup model may be idle while hidden. Ask the daemon for its in-memory
    // library IDs once per existing tray pass. No server or per-file polling.
    QJsonArray pending;
    QSet<QString> ids;
    auto* rpc = seafApplet->rpcClient();
    pending_known_ = rpc && rpc->getPendingUpdates(QString(), &pending);
    for (const auto& row : pending) {
        const auto id = row.toObject().value("repo_id").toString();
        if (QUuid(id).isNull()) { pending_known_ = false; break; }
        ids.insert(id);
    }
    if (pending_known_) pending_repos_ = ids;
    if (!pending_known_ || !pending_repos_.isEmpty()) {
        rotate_timer_->stop();
        setState(STATE_SYNC_ERROR, issueNotice() + tr(" - Open Sync issues"));
        return;
    }
#endif
    if (rotate_timer_->isActive()) {
        return;
    }

    if (!seafApplet->settingsManager()->autoSync()) {
        setState(STATE_DAEMON_AUTOSYNC_DISABLED,
                 tr("auto sync is disabled"));
        return;
    }

    if (!ServerStatusService::instance()->allServersConnected()) {
        setState(STATE_SERVERS_NOT_CONNECTED, tr("some servers not connected"));
        return;
    }

    const auto notice=issueNotice();
    if (!notice.isEmpty() && notice!=tr("Transfer pending")) {
#ifdef Q_OS_WIN32
        setState(STATE_SYNC_ERROR, notice);
#else
        setState(STATE_SERVERS_NOT_CONNECTED, tr("have some sync error"));
#endif
        return;
    }

    setState(STATE_DAEMON_UP);
}

void SeafileTrayIcon::refreshTrayIconToolTip()
{
    if (!daemon_available_) return;
#ifdef Q_OS_WIN
    if (!pending_known_ || !pending_repos_.isEmpty()) return;
#endif
    if (!seafApplet->settingsManager()->autoSync())
        return;

    int up_rate, down_rate;
    if (seafApplet->rpcClient()->getUploadRate(&up_rate) < 0 ||
        seafApplet->rpcClient()->getDownloadRate(&down_rate) < 0) {
        return;
    }

    if (up_rate <= 0 && down_rate <= 0) {
        return;
    }

    QString uploadStr = tr("Uploading");
    QString downloadStr =  tr("Downloading");
    if (up_rate > 0 && down_rate > 0) {
        setToolTip(QString("%1 %2/s, %3 %4/s\n").
                   arg(uploadStr).arg(readableFileSize(up_rate)).
                   arg(downloadStr).arg(readableFileSize(down_rate)));
    } else if (up_rate > 0) {
        setToolTip(QString("%1 %2/s\n").
                   arg(uploadStr).arg(readableFileSize(up_rate)));
    } else /* down_rate > 0*/ {
        setToolTip(QString("%1 %2/s\n").
                   arg(downloadStr).arg(readableFileSize(down_rate)));
    }

    rotate(true);
}

void SeafileTrayIcon::onMessageClicked()
{
    if (is_error_message_) {
        showIssues();
        return;
    }
    if (repo_id_.isEmpty())
        return;
    LocalRepo repo;
    if (seafApplet->rpcClient()->getLocalRepo(repo_id_, &repo) != 0 ||
        !repo.isValid() || repo.worktree_invalid)
        return;

    DiffReader *reader = new DiffReader(repo, previous_commit_id_, commit_id_);
    QThreadPool::globalInstance()->start(reader);
}

void SeafileTrayIcon::checkTrayIconMessageQueue()
{
    if (pending_messages_.empty()) {
        return;
    }

    qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now < next_message_msec_) {
        return;
    }

    TrayMessage msg = pending_messages_.dequeue();
    // Preferences are checked again at delivery, not only at enqueue time.
    while (!seafApplet->settingsManager()->notificationEnabled(msg.category)) {
        if (pending_messages_.empty()) return;
        msg = pending_messages_.dequeue();
    }
#ifdef Q_OS_WIN32
    // Leave warning and error severity to Windows.
    if (msg.icon == QSystemTrayIcon::Information && !msg.is_error_message)
        QSystemTrayIcon::showMessage(msg.title, msg.message, getIcon(":/images/seafile-32.png"), kMessageDisplayTimeMSecs);
    else
#endif
        QSystemTrayIcon::showMessage(msg.title, msg.message, msg.icon, kMessageDisplayTimeMSecs);
    repo_id_ = msg.repo_id;
    commit_id_ = msg.commit_id;
    previous_commit_id_ = msg.previous_commit_id;
    is_error_message_ = msg.is_error_message;
    next_message_msec_ = now + kMessageDisplayTimeMSecs;
}


void SeafileTrayIcon::rememberReport(int code,const QString& repo,const QString& name,const QString& path)
{
    // A notification can arrive before history, or without a persistent row.
    SyncError row{};
    row.id=-1;
    row.error_id=code;
    row.repo_id=repo;
    row.repo_name=name;
    row.path=path;
    row.timestamp=QDateTime::currentSecsSinceEpoch();
    for(int i=0;i<session_reports_.size();++i) {
        const auto &old=session_reports_.at(i);
        if(old.repo_id==repo && old.error_id==code && old.path==path) {
            session_reports_.removeAt(i);
            break;
        }
    }
    session_reports_.prepend(row);
    if(session_reports_.size()>50)session_reports_.removeLast();
}

void SeafileTrayIcon::reconcileReports(const std::vector<SyncError>& rows)
{
    // Prefer a persistent report once it arrives, so a later explicit history
    // removal cannot resurrect its matching receipt.
    if(session_reports_.isEmpty())return;
    for(const auto &row:rows){
        const auto path=GraphiteIssues::pathText(row.path,row.repo_id);
        if(path.isEmpty() || row.repo_id.isEmpty())continue;
        for(int i=session_reports_.size()-1;i>=0;--i) {
            const auto &receipt=session_reports_.at(i);
            if(row.repo_id==receipt.repo_id && row.error_id==receipt.error_id && path==receipt.path &&
               qAbs(row.timestamp-receipt.timestamp)<=120) session_reports_.removeAt(i);
        }
    }
}

bool SeafileTrayIcon::hasReport(const QString& id) const
{
    if(id.isEmpty())return false;
    if(pendingFor(id) || !sync_errors_dialog_ || !sync_errors_dialog_->issuesAvailable() || failed_repos_.contains(id))return true;
    for(const auto &row:session_reports_) if(row.repo_id==id)return true;
    for(const auto &row:sync_errors_dialog_->recordedIssues())if(row.repo_id==id)return true;
    return false;
}

QString SeafileTrayIcon::issueNotice() const
{
#ifdef Q_OS_WIN
    if (!pending_repos_.isEmpty()) return tr("Incoming update pending");
    if (!pending_known_) return tr("Status unavailable");
#endif
    const auto review=GraphiteIssues::statusOverride(sync_errors_dialog_ && sync_errors_dialog_->issuesAvailable(),
        !failed_repos_.isEmpty() || clone_failed_, !session_reports_.isEmpty() ||
        (sync_errors_dialog_ && !sync_errors_dialog_->recordedIssues().empty()),haveSyncError());
    return review.isEmpty() && clone_pending_?tr("Transfer pending"):review;
}

void SeafileTrayIcon::showIssues()
{
    static QPointer<GraphiteIssues::Dialog> dialog;
    if(!dialog) {
        GraphiteIssues::Hooks hooks;
        hooks.load=[this]{
            const auto result=GraphiteIssues::loadLive(sync_errors_dialog_,session_reports_);
            if(result.reposChecked)failed_repos_=result.failures;
            if(result.clonesChecked){clone_failed_=result.cloneFailure;clone_pending_=result.clonePending;}
            return result;
        };
        hooks.history=[this]{ if(seafApplet->rpcClient()->isConnected())showSyncErrorsDialog();
            else QMessageBox::information(nullptr,tr("Sync issues"),tr("Reconnect the local service to open device history.")); };
        hooks.scan=GraphiteIssues::scanCopies;
        hooks.inspect=GraphiteIssues::inspectLive;
        dialog=new GraphiteIssues::Dialog(hooks);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
    } else dialog->reload();
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void SeafileTrayIcon::showSyncErrorsDialog()
{
    if (sync_errors_dialog_ == nullptr) {
        sync_errors_dialog_ = new SyncErrorsDialog;
    }

    sync_errors_dialog_->updateErrors();
    sync_errors_dialog_->show();
    sync_errors_dialog_->raise();
    sync_errors_dialog_->activateWindow();
    refreshTrayIcon();
}
