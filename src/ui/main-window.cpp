#include <QtGlobal>

#include <QtWidgets>
#include <QApplication>
#include <QDesktopServices>
#include <QFile>
#include <QTextStream>
#include <QDir>
#include <QCoreApplication>

#include <QDialog>
#include <QTabBar>
#include <QVBoxLayout>

#include "cloud-view.h"
#include "glass-main-view.h"
#include "cloud-folder.h"
#include "utils/utils.h"
#include "seafile-applet.h"
#include "configurator.h"
#include "tray-icon.h"
#include "login-dialog.h"
#include "utils/utils.h"
#include "utils/utils-mac.h"
#include "utils/utils-win.h"
#include "filebrowser/auto-update-mgr.h"

#include "main-window.h"
#if defined(Q_OS_WIN32)
#include <dwmapi.h>
#endif

namespace {

enum WIDGET_INDEX {
    INDEX_CLOUD_VIEW = 0,
    INDEX_LOCAL_VIEW
};

const int kMinimumTopMargin = 20;
const int kPreferredTopMargin = 150;

const int kMinimumRightMargin = 100;
const int kPreferredRightMargin = 150;

QSize getReasonableWindowSize(const QSize &in, QScreen *target = nullptr)
{
    QRect screen;
    if (target) screen = target->availableGeometry();
    else if (!QGuiApplication::screens().isEmpty()) {
         screen = QGuiApplication::screens().at(0)->availableGeometry();
    }
    return QSize(qMin(in.width(), screen.width() - kMinimumRightMargin),
                 qMin(in.height(), screen.height() - kMinimumTopMargin));
}

// Detect if the pos is outside the screens.
bool isOutsideScreens(const QRect &rect) {
    QList<QScreen*> screens = QGuiApplication::screens();
    for (int i = 0; i < screens.size(); ++i) {
        if (screens[i]->availableGeometry().contains(rect))
            return false;
    }
    return true;
}

} // namespace

MainWindow::MainWindow()
{
    setWindowIcon(QIcon(":/images/seafile.png"));
    setWindowTitle(getBrand());

    // Qt::Tool hides the taskbar entry on windows
    // setWindowFlags(Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint);

    // Temporary developer escape hatch; never persisted in user settings.
    bool use_glass = false;
#if defined(Q_OS_WIN32)
    use_glass = qgetenv("SEAFILE_DEV_ORIGINAL_MAIN_WINDOW") != "1";
#endif
    Qt::WindowFlags flags = Qt::Window | Qt::WindowSystemMenuHint;
    if (use_glass || shouldUseFramelessWindow()) {
        flags |= Qt::FramelessWindowHint;
    } else {
        flags |= Qt::CustomizeWindowHint | Qt::WindowMinimizeButtonHint |
            Qt::WindowCloseButtonHint | Qt::WindowMaximizeButtonHint;
    }

    setWindowFlags(flags);

    cloud_view_ = new CloudView;

    QVBoxLayout *layout = new QVBoxLayout;
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(cloud_view_);

    QWidget *wrapper = new QWidget;
    wrapper->setObjectName("mainWrapper");
    wrapper->setLayout(layout);
    if (shouldUseFramelessWindow()) {
        setAttribute(Qt::WA_TranslucentBackground, true);
    } else {
        wrapper->setStyleSheet("QWidget#mainWrapper {border : 0; border-radius: 0px;}");
    }

    if (use_glass) {
        setObjectName("glassMainWindowPhase1");
        setAttribute(Qt::WA_TranslucentBackground, true);
        setStyleSheet("QMainWindow#glassMainWindowPhase1 { background: transparent; border: 0; }");
        // Retain the original controllers/model exactly once, but do not show
        // the old layout behind the translucent dashboard.
        wrapper->setParent(this);
        wrapper->hide();
        glass_view_ = new GlassMainView(cloud_view_, this);
        setCentralWidget(glass_view_);
        setMinimumSize(glass_view_->minimumSize());
        resize(glass_view_->sizeHint().expandedTo(QSize(510, 475)));
        qApp->installEventFilter(this);
    } else {
        setCentralWidget(wrapper);
    }

    createActions();

#if defined(Q_OS_MACOS)
    connect(qApp, SIGNAL(applicationStateChanged(Qt::ApplicationState)),
            this, SLOT(checkShowWindow()));
#endif
}

void MainWindow::hide()
{
    tray_popup_ = false;
    writeSettings();
    QMainWindow::hide();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    event->accept();
    hide();
}

bool MainWindow::event(QEvent *ev)
{
    bool ret = QMainWindow::event(ev);

    if (isMinimized() && ev->type() == QEvent::WindowStateChange) {
        QWindowStateChangeEvent *wev = (QWindowStateChangeEvent *)ev;
        if (wev->oldState() != Qt::WindowMinimized) {
            writeSettings();
        }
    }

    if (ev->type() == QEvent::Hide) {
        writeSettings();
    }

    if (ev->type() == QEvent::WindowDeactivate && tray_popup_)
        QTimer::singleShot(0, this, [this] { dismissTrayDashboard(); });
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    if (ev->type() == QEvent::DevicePixelRatioChange && tray_popup_)
        QTimer::singleShot(0, this, [this] {
            if (tray_popup_) placeTrayDashboard(seafApplet->trayIcon()->geometry());
        });
#endif

    return ret;
}

bool MainWindow::eventFilter(QObject *object, QEvent *event)
{
    if (tray_popup_ && (event->type() == QEvent::ApplicationDeactivate ||
        (event->type() == QEvent::Hide && (qobject_cast<QMenu*>(object) || qobject_cast<QDialog*>(object)))))
        QTimer::singleShot(0, this, [this] { dismissTrayDashboard(); });
    return QMainWindow::eventFilter(object, event);
}

void MainWindow::dismissTrayDashboard()
{
    if (!tray_popup_ || !isVisible() || isActiveWindow() ||
        QApplication::activeModalWidget() || QApplication::activePopupWidget()) return;
    // Clicking the tray is resolved by its activation handler.
    if (seafApplet->trayIcon()->geometry().contains(QCursor::pos())) return;
    for (QWidget *widget : QApplication::topLevelWidgets())
        if (qobject_cast<QDialog*>(widget) && widget->isVisible()) return;
    hide();
}

void MainWindow::toggleTrayDashboard(const QRect& trayGeometry)
{
    if (!glass_view_) { showWindow(); return; }
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget()) return;
    for (QWidget *widget : QApplication::topLevelWidgets())
        if (qobject_cast<QDialog*>(widget) && widget->isVisible()) { widget->raise(); widget->activateWindow(); return; }
    if (isVisible() && !isMinimized()) { hide(); return; }
    showWindow();
    placeTrayDashboard(trayGeometry);
    tray_popup_ = true;
}

void MainWindow::placeTrayDashboard(const QRect& trayGeometry)
{
    // QSystemTrayIcon geometry and QScreen rectangles use Qt logical pixels.
    // No physical-pixel Win32 coordinates are mixed into this placement.
    const QRect anchor = trayGeometry.isValid() ? trayGeometry : QRect(QCursor::pos(), QSize(1, 1));
    QScreen *screen = QGuiApplication::screenAt(anchor.center());
    if (!screen) screen = QGuiApplication::primaryScreen();
    if (screen) {
        const QRect work = screen->availableGeometry();
        resize(size().boundedTo(work.size()));
        const QPoint center = anchor.center();
        const int distance[]{qAbs(center.x()-work.left()), qAbs(center.x()-work.right()),
                             qAbs(center.y()-work.top()), qAbs(center.y()-work.bottom())};
        int edge = 0;
        for (int i = 1; i < 4; ++i) if (distance[i] < distance[edge]) edge = i;
        QPoint position;
        if (edge == 0) position = QPoint(anchor.right()+8, center.y()-height()/2);
        else if (edge == 1) position = QPoint(anchor.left()-width()-8, center.y()-height()/2);
        else if (edge == 2) position = QPoint(center.x()-width()/2, anchor.bottom()+8);
        else position = QPoint(center.x()-width()/2, anchor.top()-height()-8);
        position.setX(qBound(work.left(), position.x(), qMax(work.left(), work.right()-width()+1)));
        position.setY(qBound(work.top(), position.y(), qMax(work.top(), work.bottom()-height()+1)));
        move(position);
    }
}

void MainWindow::openCloudFolder()
{
    QString path = CloudFolder::configuredRoot();
    if (!CloudFolder::validateRoot(path)) path = glass_view_ ? glass_view_->selectedLocalFolder() : QString();
    if (path.isEmpty()) {
        if (QWidget *modal = QApplication::activeModalWidget()) { modal->raise(); modal->activateWindow(); return; }
        CloudFolder::configure(this); return;
    }
    if (!CloudFolder::openInExplorer(path))
        QMessageBox::warning(this, tr("Cloud folder"), tr("Could not open the selected folder in Explorer."));
}

void MainWindow::changeEvent(QEvent *event)
{
    if (glass_view_) {
        QMainWindow::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange) glass_view_->syncCaptionButtons();
        return;
    }
    if (!shouldUseFramelessWindow()) {
        QWidget::changeEvent(event);
    }
// #if defined(Q_OS_WIN32)
//     /*
//      * Solve the problem of restoring a minimized frameless window on Windows
//      * See http://stackoverflow.com/questions/18614661/how-to-not-hide-taskbar-item-during-using-hide
//      */
//     if(event->type() == QEvent::WindowStateChange) {
//         if(windowState() & Qt::WindowMinimized ) {
//             //do something after minimize
//         } else {
//             cloud_view_->hide();
//             cloud_view_->show();
//         }
//     }
// #endif
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
bool MainWindow::nativeEvent(const QByteArray& type, void *message, qintptr *result)
#else
bool MainWindow::nativeEvent(const QByteArray& type, void *message, long *result)
#endif
{
#if defined(Q_OS_WIN32)
    const MSG *msg = static_cast<MSG*>(message);
    if (glass_view_ && (msg->message == WM_DWMCOMPOSITIONCHANGED || msg->message == WM_SETTINGCHANGE))
        glass_view_->nativeSettingsChanged();
#endif
    return QMainWindow::nativeEvent(type, message, result);
}

void MainWindow::showEvent(QShowEvent *event)
{
    readSettings();
#if defined(Q_OS_WIN32)
    /*
     * Another hack to Solve the problem of restoring a minimized frameless window on Windows
     * See http://qt-project.org/forums/viewthread/7081
     */
    if (shouldUseFramelessWindow()) {
        QApplication::postEvent(this, new QEvent(QEvent::UpdateRequest), Qt::LowEventPriority);
    }
#endif
    QWidget::showEvent(event);

}

// handle osx's applicationShouldHandleReopen
// QTBUG-10899 OS X: Add support for ApplicationState capability
void MainWindow::checkShowWindow()
{
    // printf ("app inactive = %s\n", (qApp->applicationState() & Qt::ApplicationInactive) ? "yes" : "no");
#if defined(Q_OS_MACOS)
    if (qApp->applicationState() & Qt::ApplicationActive) {
        if (qApp->activeModalWidget() || qApp->activePopupWidget() || qApp->activeWindow())
            return;
        showWindow();
    }
#endif
}

void MainWindow::createActions()
{
    refresh_qss_action_ = new QAction(QIcon(":/images/toolbar/refresh-gray.png"), tr("Refresh"), this);
    connect(refresh_qss_action_, SIGNAL(triggered()), this, SLOT(refreshQss()));
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_F5) {
        refreshQss();
        return;
    } else if (event->key() == Qt::Key_F6) {
        AutoUpdateManager::instance()->dumpCacheStatus();
        return;
    }

    // if (event->key() == Qt::Key_F6) {
    //     showTestDialog(this);
    //     return;
    // }

    QMainWindow::keyPressEvent(event);
}

void MainWindow::showWindow()
{
    showNormal();
    show();
    raise();
    activateWindow();
    // a hack with UIElement application
#ifdef Q_OS_MACOS
    utils::mac::orderFrontRegardless(seafApplet->mainWindow()->winId());
#endif
}

void MainWindow::refreshQss()
{
    seafApplet->refreshQss();
}

void MainWindow::writeSettings()
{
    QSettings settings;

    settings.beginGroup(glass_view_ ? "GlassMainWindowPhase1" : "MainWindow");
    settings.setValue("size", size());
    settings.setValue("pos", pos());
    settings.endGroup();
}

QPoint MainWindow::getDefaultPosition(const QSize& size)
{
    if (glass_view_) {
        QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
        if (!screen) screen = QGuiApplication::primaryScreen();
        if (screen) return screen->availableGeometry().center() - QPoint(size.width()/2, size.height()/2);
    }
    QRect screen = getScreenSize(0);

    const QPoint top_right = screen.topRight();

    int extra_height = qMax(screen.height() - size.height(), kMinimumTopMargin) / 2;
    int right_margin = rect().width() + qMin(kPreferredRightMargin, (int)(0.1 * screen.width()));
    int top_margin = qMin(qMin(extra_height, kPreferredTopMargin), (int)(0.1 * screen.width()));

    return QPoint(top_right.x() - right_margin, top_right.y() + top_margin);
}

void MainWindow::readSettings()
{
    QPoint pos;
    // The glass dashboard follows its layout/font metrics; the original window
    // retains its existing default from qt.css.
    const QSize default_size = glass_view_
        ? glass_view_->sizeHint().expandedTo(QSize(510, 475)) : QSize(325, 585);
    QSize size;
    QSettings settings;
    settings.beginGroup(glass_view_ ? "GlassMainWindowPhase1" : "MainWindow");

    static bool first_show = true;

    if (first_show && seafApplet->configurator()->firstUse()) {
        size = default_size;
        pos = getDefaultPosition(default_size);
    } else {
        size = settings.value("size").toSize();
        if (!size.isValid()) {
            size = default_size;
        } else {
            size = getReasonableWindowSize(size, glass_view_
                ? QGuiApplication::screenAt(settings.value("pos").toPoint()) : nullptr);
        }

        pos = settings.value("pos", getDefaultPosition(size)).toPoint();

        // we don't want to be out of screen at least 1/10 size
        if (isOutsideScreens(QRect(pos, size / 10))) {
            pos = getDefaultPosition(size);
        }
    }

    // Preserve deliberate saved dimensions; the dashboard body scrolls when
    // its visible content needs more space than the available window height.
    // Migrate previous dashboard defaults; deliberate manual sizes still persist.
    if (first_show && glass_view_ && size.width() == 680) size.setWidth(default_size.width());

    // SEAFILE_FINAL_HEIGHT_V1: one-time migration of previously saved glass height.
    // Avoid repeated shrinking on each launch; leave original window settings alone.
    if (first_show && glass_view_ && !settings.value("heightTrimV1", false).toBool()) {
        size.setHeight(qMax(450, size.height() - 30));
        settings.setValue("heightTrimV1", true);
    }

    // SEAFILE_HEIGHT_RESTORE_25_V2: restore 25px once for profiles
    // previously reduced by 30px. Final net reduction: 5px.
    if (first_show && glass_view_ && settings.value("heightTrimV1", false).toBool() &&
        !settings.value("heightRestore25V2", false).toBool()) {
        size.setHeight(size.height() + 25);
        settings.setValue("heightRestore25V2", true);
    }

    first_show = false;

    move(pos);
    resize(size);
}
