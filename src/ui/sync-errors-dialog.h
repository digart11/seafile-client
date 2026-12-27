#ifndef SEAFILE_CLIENT_SYNC_ERRORS_DIALOG_H
#define SEAFILE_CLIENT_SYNC_ERRORS_DIALOG_H

#include <vector>

#include <QTableView>
#include <QHeaderView>
#include <QAbstractTableModel>
#include <QDialog>

#include "rpc/sync-error.h"

class QTimer;
class QStackedWidget;
class QPushButton;
class QLabel;
class QEvent;

class SyncError;
class SyncErrorsTableView;
class SyncErrorsTableModel;

class SyncErrorsDialog : public QDialog
{
    Q_OBJECT

public:
    SyncErrorsDialog(QWidget *parent=0);
    void updateErrors();

    // UI-thread snapshots from the existing history poll. Copy a record before
    // entering a nested event loop, as the next refresh may replace its row.
    const std::vector<SyncError>& recordedIssues() const;
    bool issuesAvailable() const;

    void showEvent(QShowEvent *event);
    void closeEvent(QCloseEvent *event);

private slots:
    void onModelReset();
    void onLinkActivated(const QString& link);

private:
    void createEmptyView();

    QPushButton *details_button_;
    QStackedWidget *stack_;
    SyncErrorsTableView *table_;
    SyncErrorsTableModel *model_;
    QWidget *empty_view_;
    QLabel *empty_label_;
    QLabel *read_status_;
};

class SyncErrorsTableView : public QTableView
{
    Q_OBJECT

public:
    SyncErrorsTableView(QWidget *parent=0);

    void contextMenuEvent(QContextMenuEvent *event);

signals:
    void refreshModel();

private slots:
    void onItemDoubleClicked(const QModelIndex& index);
};


class SyncErrorsTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    SyncErrorsTableModel(QObject *parent=0);
    bool historyAvailable() const { return history_available_; }
    const std::vector<SyncError>& recordedIssues() const { return errors_; }

    int rowCount(const QModelIndex& parent=QModelIndex()) const;
    int columnCount(const QModelIndex& parent=QModelIndex()) const;
    QVariant data(const QModelIndex & index, int role = Qt::DisplayRole) const;

    QVariant headerData(int section, Qt::Orientation orientation, int role) const;

    SyncError errorAt(size_t i) const { return (i >= errors_.size()) ? SyncError() : errors_[i]; }

signals:
    void sigSyncErrorUpdated();
    void availabilityChanged();

public slots:
    void updateErrors();

private:

    std::vector<SyncError> errors_;
    QTimer *update_timer_;
    int current_id_ = 0;
    bool history_available_ = false;
};

#endif // SEAFILE_CLIENT_SYNC_ERRORS_DIALOG_H
