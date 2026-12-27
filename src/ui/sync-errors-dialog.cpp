#include <QtGlobal>

#include <QtWidgets>
#include <QTableView>
#include <algorithm>
#include <utility>
#include <QTimer>
#include <QDesktopServices>
#include <QCloseEvent>
#include <QAction>

#include "QtAwesome.h"
#include "i18n.h"
#include "utils/utils.h"
#include "seafile-applet.h"
#include "rpc/rpc-client.h"
#include "rpc/sync-error.h"
#include "rpc/local-repo.h"
#include "sync-errors-dialog.h"
#include "graphite-issue-info.h"
#include "ui/tray-icon.h"
#include "sync-error-service.h"

class SeafileTrayIcon;

namespace {

const int kUpdateErrorsIntervalMSecs = 3000;

enum {
    INDEX_EMPTY_VIEW = 0,
    INDEX_TABLE_VIEW
};

enum {
    COLUMN_REPO_NAME = 0,
    COLUMN_SERVER,
    COLUMN_PATH,
    COLUMN_ERROR_STR,
    COLUMN_TIMESTAMP,
    MAX_COLUMN,
};

QString libraryLabel(const SyncError& error)
{
    const QString name = GraphiteIssues::safeLabel(error.repo_name);
    return name.isEmpty() ? QObject::tr("Unknown library") : name;
}

QString serverLabel(const SyncError& error)
{
    // Display only the host and optional port. Never show transfer routes,
    // credentials, signed queries or fragments from the raw endpoint.
    const QString raw = error.server.trimmed();
    const QUrl url(raw.contains("://") ? raw : QStringLiteral("https://") + raw, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http" && url.scheme() != "https"))
        return QObject::tr("Unavailable");
    return url.adjusted(QUrl::RemoveUserInfo).authority();
}

QString pathLabel(const SyncError& error)
{
    const QString path = GraphiteIssues::pathText(error.path, error.repo_id);
    return path.isEmpty() ? QObject::tr("Path unavailable") : QDir::toNativeSeparators(path);
}

QString summary(const SyncError& error)
{
    return QStringList{libraryLabel(error), pathLabel(error), QString(),
                       GraphiteIssues::reason(error.error_id),
                       GraphiteIssues::guidance(error.error_id)}.join('\n');
}

void showRecord(QWidget* parent, const SyncError& error)
{
    QMessageBox box(parent);
    box.setTextFormat(Qt::PlainText);
    box.setWindowTitle(QObject::tr("Sync error history"));
    box.setText(GraphiteIssues::category(error.error_id));
    box.setInformativeText(summary(error));
    const auto recorded = QDateTime::fromSecsSinceEpoch(error.timestamp);
    const QString libraryId = GraphiteIssues::safeLabel(error.repo_id);
    box.setDetailedText(QStringList{
        QObject::tr("Error code: %1").arg(error.error_id),
        QObject::tr("Record ID: %1").arg(error.id),
        QObject::tr("Library ID: %1").arg(libraryId.isEmpty() ? QObject::tr("Unavailable") : libraryId),
        QObject::tr("Server: %1").arg(serverLabel(error)),
        QObject::tr("Recorded: %1").arg(error.timestamp > 0 && recorded.isValid()
            ? recorded.toString(Qt::ISODate) : QObject::tr("Unavailable")),
        QObject::tr("Path: %1").arg(pathLabel(error))}.join('\n'));
    box.setStandardButtons(QMessageBox::Close);
    box.exec();
}

} // namespace

// TODO: There are lots of common logic used in FileBrowserDialog and
// SyncErrorsDialog. We should refactor out a base dialog class.
SyncErrorsDialog::SyncErrorsDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Sync error history"));
    resize(930, 440);
    setWindowIcon(QIcon(":/images/seafile.png"));

    Qt::WindowFlags flags =
        (windowFlags() & ~Qt::WindowContextHelpButtonHint & ~Qt::Dialog) |
        Qt::Window | Qt::WindowSystemMenuHint | Qt::CustomizeWindowHint |
        Qt::WindowMinimizeButtonHint | Qt::WindowCloseButtonHint |
        Qt::WindowMaximizeButtonHint;

    setWindowFlags(flags);

    createEmptyView();

    table_ = new SyncErrorsTableView;
    model_ = new SyncErrorsTableModel(this);
    table_->setModel(model_);
    table_->setAccessibleName(tr("Recorded sync errors"));
    table_->setColumnWidth(COLUMN_REPO_NAME, 145);
    table_->setColumnWidth(COLUMN_SERVER, 145);
    table_->setColumnWidth(COLUMN_PATH, 205);
    table_->setColumnWidth(COLUMN_TIMESTAMP, 135);
    table_->horizontalHeader()->setSectionResizeMode(COLUMN_ERROR_STR, QHeaderView::Stretch);

    connect(table_, SIGNAL(refreshModel()), model_, SLOT(updateErrors()));

    QWidget* widget = new QWidget;
    widget->setObjectName("mainWidget");
    QVBoxLayout* layout = new QVBoxLayout;
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    setLayout(layout);
    layout->addWidget(widget);

    QVBoxLayout *vlayout = new QVBoxLayout;
    vlayout->setContentsMargins(1, 0, 1, 0);
    vlayout->setSpacing(0);
    widget->setLayout(vlayout);

    stack_ = new QStackedWidget;
    stack_->insertWidget(INDEX_EMPTY_VIEW, empty_view_);
    stack_->insertWidget(INDEX_TABLE_VIEW, table_);
    stack_->setContentsMargins(20, 20, 20, 0);

    QString text;
    if (I18NHelper::getInstance()->isChinese()) {
        text = "<a href=\"https://cloud.seafile.com/wiki/publish/seafile-user-manual/7he2/\">" + tr("Descriptions for sync errors") + "</a>";
    } else {
        text = "<a href=\"https://help.seafile.com/faq/#meaning-file-syncing-errors\">" + tr("Descriptions for sync errors") + "</a>";
    }
    QLabel *label = new QLabel(text);
    label->setTextFormat(Qt::RichText);
    label->setMargin(6);

    connect(label, SIGNAL(linkActivated(QString)), this, SLOT(onLinkActivated(QString)));

    vlayout->addWidget(stack_);
    read_status_ = new QLabel;
    read_status_->setWordWrap(true);
    read_status_->setTextFormat(Qt::PlainText);
    read_status_->setMargin(6);
    vlayout->addWidget(read_status_);
    auto* footer = new QHBoxLayout;
    footer->setContentsMargins(14, 4, 20, 12);
    footer->addWidget(label);
    footer->addStretch();
    details_button_ = new QPushButton(tr("View issue details"));
    details_button_->setEnabled(false);
    footer->addWidget(details_button_);
    vlayout->addLayout(footer);
    connect(table_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& current) { details_button_->setEnabled(current.isValid()); });
    connect(details_button_, &QPushButton::clicked, this, [this] {
        const auto current = table_->currentIndex();
        if (current.isValid())
            showRecord(this, model_->errorAt(current.row()));
    });

    onModelReset();
    connect(model_, SIGNAL(modelReset()), this, SLOT(onModelReset()));
    connect(model_, SIGNAL(availabilityChanged()), this, SLOT(onModelReset()));
}

void SyncErrorsDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (model_->historyAvailable()) {
        // Opening the history acknowledges the tray indicator only. Keep library flags.
        seafApplet->trayIcon()->setSyncErrorStatus(false);
    }
}

void SyncErrorsDialog::closeEvent(QCloseEvent *event)
{
    event->ignore();
    this->hide();
}

void SyncErrorsDialog::updateErrors()
{
    model_->updateErrors();
}

const std::vector<SyncError>& SyncErrorsDialog::recordedIssues() const
{
    return model_->recordedIssues();
}

bool SyncErrorsDialog::issuesAvailable() const
{
    return model_->historyAvailable();
}

void SyncErrorsDialog::onModelReset()
{
    details_button_->setEnabled(table_->currentIndex().isValid());
    const bool available = issuesAvailable();
    empty_label_->setText(available ? tr("No recorded sync errors.") : tr("Synchronization error history is unavailable."));
    read_status_->setText(available ? QString() : tr("Could not refresh error history. Any records shown may be out of date. Seafile will try again automatically."));
    read_status_->setVisible(!available);
    if (model_->rowCount() == 0) {
        stack_->setCurrentIndex(INDEX_EMPTY_VIEW);
    } else {
        stack_->setCurrentIndex(INDEX_TABLE_VIEW);
    }
}

void SyncErrorsDialog::onLinkActivated(const QString& link)
{
    openUrl(QUrl(link));
}

void SyncErrorsDialog::createEmptyView()
{
    empty_view_ = new QWidget(this);

    QVBoxLayout *layout = new QVBoxLayout;
    empty_view_->setLayout(layout);

    empty_label_ = new QLabel(tr("Synchronization error history is unavailable."));
    empty_label_->setAlignment(Qt::AlignCenter);
    layout->addWidget(empty_label_);
}

SyncErrorsTableView::SyncErrorsTableView(QWidget *parent)
    : QTableView(parent)
{
    verticalHeader()->hide();
    verticalHeader()->setDefaultSectionSize(36);
    horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    horizontalHeader()->setMinimumSectionSize(100);
    horizontalHeader()->setHighlightSections(false);
    horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    setGridStyle(Qt::NoPen);
    setShowGrid(false);
    setContentsMargins(0, 0, 0, 0);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setWordWrap(false);
    setTextElideMode(Qt::ElideMiddle);

    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setMouseTracking(true);

    connect(this, SIGNAL(doubleClicked(const QModelIndex&)),
            this, SLOT(onItemDoubleClicked(const QModelIndex&)));
}

void SyncErrorsTableView::contextMenuEvent(QContextMenuEvent *event)
{
    const bool keyboard = event->reason() == QContextMenuEvent::Keyboard;
    const auto index = keyboard ? currentIndex() : indexAt(event->pos());
    if (!index.isValid())
        return;
    if (!selectionModel()->isSelected(index))
        selectRow(index.row());

    // A timer may refresh the model while the menu or confirmation is open.
    // Snapshot records by value, never reuse a row number after exec().
    auto* history = static_cast<SyncErrorsTableModel*>(model());
    const SyncError clicked = history->errorAt(index.row());
    QList<SyncError> selected;
    for (const auto& row : selectionModel()->selectedRows())
        selected.append(history->errorAt(row.row()));

    QMenu menu(this);
    QAction* details = menu.addAction(tr("View issue details"));
    menu.addSeparator();
    QAction* remove = menu.addAction(tr("Remove selected records from history…"));
    remove->setEnabled(history->historyAvailable() && !selected.isEmpty());
    const QPoint pos = keyboard ? viewport()->mapToGlobal(visualRect(index).center()) : event->globalPos();
    QAction* choice = menu.exec(pos);
    if (choice == details) {
        showRecord(this, clicked);
        return;
    }
    if (choice != remove || selected.isEmpty())
        return;
    if (QMessageBox::question(this, tr("Remove history records?"),
            tr("This will permanently remove the selected history records (%1). "
               "Files and library warnings will stay in place. Removing a record does not resolve the issue.")
                .arg(selected.size()),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;

    const auto& records = history->recordedIssues();
    for (const auto& error : selected) {
        if (!history->historyAvailable() || std::find(records.begin(), records.end(), error) == records.end()) {
            seafApplet->messageBox(tr("The history changed. Review the latest records and select them again."));
            return;
        }
    }
    for (const auto& error : selected) {
        if (!seafApplet->rpcClient()->deleteFileAsyncErrorById(error.id)) {
            seafApplet->messageBox(tr("Could not remove all selected history records."));
            break;
        }
    }
    emit refreshModel();
}

void SyncErrorsTableView::onItemDoubleClicked(const QModelIndex& index)
{
    SyncErrorsTableModel *model = (SyncErrorsTableModel *)this->model();
    SyncError error = model->errorAt(index.row());

    if (!error.repo_id.isEmpty()) {
        LocalRepo repo;
        seafApplet->rpcClient()->getLocalRepo(error.repo_id, &repo);
        if (repo.isValid()) {
            openUrl(QUrl::fromLocalFile(repo.worktree));
        }
    }
}

SyncErrorsTableModel::SyncErrorsTableModel(QObject *parent)
    : QAbstractTableModel(parent)
{
    update_timer_ = new QTimer(this);
    connect(update_timer_, SIGNAL(timeout()), this, SLOT(updateErrors()));
    update_timer_->start(kUpdateErrorsIntervalMSecs);

    connect(this, SIGNAL(sigSyncErrorUpdated()), seafApplet->trayIcon(), SLOT(slotSyncErrorUpdate()));
    LastSyncError::instance()->start();
    current_id_ = LastSyncError::instance()->getLastSyncErrorID();
    updateErrors();
}

void SyncErrorsTableModel::updateErrors()
{
    std::vector<SyncError> errors;
    bool success = seafApplet->rpcClient()->getSyncErrors(&errors, 0, 50);
    if (!success) {
        if (history_available_) { history_available_ = false; emit availabilityChanged(); }
        qDebug("failed to get sync errors");
        return;
    }
    const bool recovered = !history_available_;
    history_available_ = true;
    if (errors_ != errors) {
        // Even a same-size update may insert a different record at row zero.
        // Do not carry a user's old selection to unrelated records.
        beginResetModel();
        errors_ = std::move(errors);
        endResetModel();
    }
    seafApplet->trayIcon()->reconcileReports(errors_);
    if (errors_.empty())seafApplet->trayIcon()->setSyncErrorStatus(false);
    if (recovered)
        emit availabilityChanged();

    if (!errors_.empty() && current_id_ != errors_.front().id) {
        current_id_ = errors_.front().id;
        LastSyncError::instance()->saveLatestErrorID(current_id_);
        emit sigSyncErrorUpdated();
    }
}

int SyncErrorsTableModel::rowCount(const QModelIndex& parent) const
{
    return errors_.size();
}

int SyncErrorsTableModel::columnCount(const QModelIndex& parent) const
{
    return MAX_COLUMN;
}

QVariant SyncErrorsTableModel::data(const QModelIndex & index, int role) const
{
    if (!index.isValid() || index.row() >= rowCount()) {
        return QVariant();
    }

    int column = index.column();

    if (role == Qt::TextAlignmentRole)

#if(QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    return static_cast<Qt::Alignment::Int>(Qt::AlignLeft | Qt::AlignVCenter);
#else
    return Qt::AlignLeft + Qt::AlignVCenter;
#endif

    const SyncError& error = errors_[index.row()];
    if (role == Qt::ToolTipRole) {
        const QString text = summary(error) + "\n\n" + tr("Double-click to open the local library.");
        return QStringLiteral("<qt>") + text.toHtmlEscaped().replace("\n", "<br>") + "</qt>";
    }
    if (role == Qt::AccessibleDescriptionRole)
        return summary(error);

    if (role != Qt::DisplayRole) {
        return QVariant();
    }

    if (column == COLUMN_REPO_NAME) {
        return libraryLabel(error);
    } else if (column == COLUMN_SERVER) {
        return serverLabel(error);
    } else if (column == COLUMN_PATH) {
        return pathLabel(error);
    } else if (column == COLUMN_ERROR_STR) {
        return GraphiteIssues::category(error.error_id);
    } else if (column == COLUMN_TIMESTAMP) {
        return error.timestamp > 0 ? ::translateCommitTime(error.timestamp) : tr("Unavailable");
    }

    return QVariant();
}

QVariant SyncErrorsTableModel::headerData(int section,
                                          Qt::Orientation orientation,
                                          int role) const
{
    if (orientation == Qt::Vertical) {
        return QVariant();
    }

    if (role == Qt::TextAlignmentRole)
#if(QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    return static_cast<Qt::Alignment::Int>(Qt::AlignLeft | Qt::AlignVCenter);
#else
    return Qt::AlignLeft + Qt::AlignVCenter;
#endif

    if (role != Qt::DisplayRole)
        return QVariant();

    if (section == COLUMN_REPO_NAME) {
        return tr("Library");
    } else if (section == COLUMN_SERVER) {
        return tr("Server");
    } else if (section == COLUMN_PATH) {
        return tr("Path");
    } else if (section == COLUMN_ERROR_STR) {
        return tr("Issue");
    } else if (section == COLUMN_TIMESTAMP) {
        return tr("Time");
    }


    return QVariant();
}
