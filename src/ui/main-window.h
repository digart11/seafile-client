#ifndef SEAFILE_MAINWINDOW_H
#define SEAFILE_MAINWINDOW_H

#include <QMainWindow>

class QAction;
class QToolBar;
class QResizeEvent;
class QSize;

class CloudView;
class GlassMainView;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow();

    void keyPressEvent(QKeyEvent *event);
    void showWindow();
    void hide();
    bool hasGlassDashboard() const { return glass_view_ != nullptr; }
    void toggleTrayDashboard(const QRect& trayGeometry);
    void openCloudFolder();

    void readSettings();
    void writeSettings();

protected:
    void createActions();
    bool event(QEvent *event);
    bool eventFilter(QObject *object, QEvent *event) override;
    void changeEvent(QEvent *event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    bool nativeEvent(const QByteArray& type, void *message, qintptr *result) override;
#else
    bool nativeEvent(const QByteArray& type, void *message, long *result) override;
#endif

private slots:
    void refreshQss();
    void closeEvent(QCloseEvent *event);
    void showEvent(QShowEvent *event);
    void checkShowWindow(); //dummy slot if qt version is lower than 5.2.0

private:
    Q_DISABLE_COPY(MainWindow)

    QPoint getDefaultPosition(const QSize& size);
    void dismissTrayDashboard();
    void fitDashboard();
    void placeTrayDashboard(const QRect& trayGeometry);

    QAction *refresh_qss_action_;

    // ToolBar
    QToolBar *tool_bar_;

    QTabWidget *main_widget_;

    CloudView *cloud_view_;
    GlassMainView *glass_view_ = nullptr;
    bool tray_popup_ = false;
};

#endif  // SEAFILE_MAINWINDOW_H
