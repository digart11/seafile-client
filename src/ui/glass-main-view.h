#ifndef SEAFILE_GLASS_MAIN_VIEW_H
#define SEAFILE_GLASS_MAIN_VIEW_H

#include <QWidget>
#include <QMap>
#include <QPersistentModelIndex>
#include <QPointer>

class QLabel;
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
    void updateStorage();
    // SEAFILE_MANUAL_CAPACITY_V1
    bool eventFilter(QObject *watched, QEvent *event) override;
    void editManualStorageCapacity();
    void resetLibraries();
    void queueLibraryUpdate();
    void updateLibraries();
    void updateRates();
    void updatePauseButton();
    void showSettingsMenu();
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
    QLabel *upload_;
    QLabel *download_;
    QLabel *library_size_;
    QLabel *storage_details_;
    QLabel *storage_percentage_;
    QProgressBar *storage_bar_;
    QLabel *notice_;
    QLabel *material_label_;
    QPushButton *pause_;
    QPushButton *refresh_;
    QPushButton *manage_;
    QPushButton *library_actions_;
    QPushButton *errors_;
    ServerActivityView *activity_;
    DashboardScrollArea *body_scroll_ = nullptr;
    int preferred_height_ = 0;
    bool fit_after_toggle_ = false;
    QPushButton *open_;
    QPushButton *sync_;
    QComboBox *libraries_;
    QMap<QString, QPersistentModelIndex> library_indexes_;
    QString selected_library_id_;
    bool libraries_ready_ = false;
    bool cached_libraries_ = false;
    bool daemon_available_ = true;
    bool effects_ = true;
    double tint_ = .64;
    QString material_mode_ = QStringLiteral("Opaque fallback");
};

#endif
