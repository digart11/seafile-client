#ifndef SEAFILE_GLASS_MAIN_VIEW_H
#define SEAFILE_GLASS_MAIN_VIEW_H

#include <QWidget>
#include <QMap>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QElapsedTimer>

class QAction;
class DashboardStorageBar;
class QLabel;
class QMenu;
class QVBoxLayout;
class GraphiteRing;
class QPushButton;
class QToolButton;
class QComboBox;
class QTimer;
class QProgressBar;
class CloudView;
class RepoTreeModel;
class RepoItem;
class ServerActivityView;
class DashboardScrollArea;

// Dashboard presentation only. Account/library operations remain in CloudView,
// ReposTab, RepoTreeModel and their existing Seafile services.
class GlassMainView : public QWidget
{
public:
    explicit GlassMainView(CloudView *cloud, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QString selectedLocalFolder() const;
    void applyMaterial();
    void nativeSettingsChanged();
    void syncCaptionButtons();

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void updateAccount();
    void updateConnection();
    void setLibraryPath(const QString &path, bool active);
    void setNotice(const QString &text);
    void updateStorage();
    // SEAFILE_MANUAL_CAPACITY_V1
    bool eventFilter(QObject *watched, QEvent *event) override;
    void editManualStorageCapacity();
    void populateStorageMenu(QMenu *menu);
    void showStorageMenu();
    void openSettingsPage(const QString &page);
    void setAvatar(const QIcon &image);
    void initPreview(QVBoxLayout *middle);
    void populatePreviewTray(QMenu *menu);
    void resetLibraries();
    void queueLibraryUpdate();
    void updateLibraries();
    void updateRates();
    void updatePauseButton();
    void showSettingsMenu();
    void editAppearance();
    const RepoItem* selectedLibrary() const;
    QString configuredLocalFolder() const;

    CloudView *cloud_;
    QPointer<RepoTreeModel> model_;
    QTimer *rates_timer_;
    QTimer *model_update_timer_;
    QToolButton *avatar_;
    QLabel *identity_;
    QLabel *server_;
    QLabel *connection_;
    QLabel *library_name_;
    QLabel *library_status_;
    QLabel *library_details_;
    QLabel *library_path_;
    QLabel *last_sync_;
    GraphiteRing *ring_;
    QProgressBar *progress_;
    QString library_state_, library_tone_;
    int block_progress_ = -1;
    QElapsedTimer library_check_;
    bool refresh_failed_ = false;
    qint64 last_synchronized_ = 0;
    qint64 displayed_minute_ = -1;
    QToolButton *storage_picker_ = nullptr;
    void updateHero();
    QByteArray local_avatar_;
    QString avatar_scope_;
    QLabel *upload_;
    QLabel *download_;
    QLabel *library_size_;
    QWidget *library_info_;
    QLabel *storage_mode_;
    QLabel *storage_details_;
    QLabel *storage_total_;
    QLabel *storage_free_;
    QLabel *storage_percentage_;
    DashboardStorageBar *storage_bar_;
    QLabel *notice_;
    QPushButton *pause_;
    QAction *refresh_;
    QPushButton *manage_;
    QPushButton *library_actions_;
    QPushButton *errors_;
    ServerActivityView *activity_;
    DashboardScrollArea *body_scroll_ = nullptr;
    QPushButton *open_;
    QPushButton *sync_;
    QComboBox *libraries_;
    QMap<QString, QPersistentModelIndex> library_indexes_;
    QString selected_library_id_;
    bool libraries_ready_ = false;
    bool cached_libraries_ = false;
    bool daemon_available_ = true;
    QString material_mode_ = QStringLiteral("Opaque fallback");
};

#endif
