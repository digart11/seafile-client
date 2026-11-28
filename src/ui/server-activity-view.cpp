#include <QLocale>
#include "server-activity-view.h"
#include "dashboard-layout.h"
#include <QtWidgets>
#include <QFileIconProvider>
#include <algorithm>
#include "seafile-applet.h"
#include "account-mgr.h"
#include "repo-service.h"
#include "api/requests.h"
#include "api/api-error.h"
#include "utils/utils.h"

namespace {
const int kPageSize = 25;
const int kLastPage = 4; // At most 100 server records per explicit refresh.
const int kRowHeight = 34;
const int kRecentFileLimit = 3;
const int kRefreshIntervalMs = 15000;
const int kUnavailableRetryMs = 300000;
enum Roles { FolderRole = Qt::UserRole+1, ActivityRole, TimeRole };

bool safeRelativePath(const QString& serverPath, QString *relative)
{
    QString path = serverPath;
    if (path.startsWith('/')) path.remove(0, 1);
    if (path.isEmpty() || QDir::isAbsolutePath(path) || path.contains('\\') || path.contains(':')) return false;
    for (const QString& part : path.split('/'))
        if (part.isEmpty() || part == "." || part == "..") return false;
    *relative = path;
    return true;
}
bool within(const QString& root, const QString& target)
{
    const QString relative = QDir(root).relativeFilePath(target);
    return !QDir::isAbsolutePath(relative) && relative != ".." && !relative.startsWith("../");
}
QString timeText(qint64 timestamp)
{
    if (timestamp <= 0) return QString();
    const QDateTime dt = QDateTime::fromSecsSinceEpoch(timestamp).toLocalTime();
    const QLocale locale;
    const QString time = locale.toString(dt.time(), QLocale::ShortFormat);
    if (dt.date() == QDate::currentDate())
        return time;
    return locale.toString(dt.date(), QStringLiteral("MMM d")) + ", " + time;
}
QString identity(const SeafEvent& event)
{
    return event.repo_id + '\n' + event.author + '\n' + event.commit_id + '\n' + event.path + '\n'
        + event.etype + '\n' + QString::number(event.timestamp);
}
constexpr int OperationRole = Qt::UserRole + 80;
constexpr int OperationColorRole = Qt::UserRole + 81;
constexpr int OperationSymbolRole = Qt::UserRole + 82;

QString operationLabel(const QString& type)
{
    if (type == "create" || type == "recover")
        return QObject::tr("Added");
    if (type == "edit" || type == "rename" || type == "move")
        return QObject::tr("Updated");
    if (type == "delete")
        return QObject::tr("Deleted");
    return QObject::tr("Activity");
}

QColor operationColor(const QString& type)
{
    if (type == "create" || type == "recover")
        return QColor("#54d69a");
    if (type == "edit" || type == "rename" || type == "move")
        return QColor("#93b9fa");
    if (type == "delete")
        return QColor("#f27b83");
    return QColor("#aab7c8");
}

QString operationSymbol(const QString& type)
{
    if (type == "create" || type == "recover")
        return QStringLiteral("+");
    if (type == "edit" || type == "rename" || type == "move")
        return QString::fromUtf8("↻");
    if (type == "delete")
        return QString::fromUtf8("−");
    return QStringLiteral("?");
}
class ActivityDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return QSize(0, kRowHeight); }
    void paint(QPainter *p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        p->save();
        if (option.state & (QStyle::State_Selected | QStyle::State_MouseOver))
            p->fillRect(option.rect, QColor(160,180,205,25));
        const QRect r = option.rect.adjusted(3, 1, -3, -1);
        qvariant_cast<QIcon>(index.data(Qt::DecorationRole)).paint(p, QRect(r.left(), r.top()+7, 18, 18));
        const int left = r.left()+23;
        const int rightWidth = qMin(175, r.width()*2/5);
        const int nameWidth = qMax(0, r.right()-rightWidth-left-8);
        QFont name = option.font; name.setPixelSize(13); name.setWeight(QFont::DemiBold);
        p->setFont(name); p->setPen(QColor("#e9eef6"));
        p->drawText(QRect(left,r.top(),nameWidth,17), Qt::AlignVCenter,
            QFontMetrics(name).elidedText(index.data().toString(),Qt::ElideRight,nameWidth));
        QFont detail = option.font; detail.setPixelSize(10); detail.setWeight(QFont::Normal);
        p->setFont(detail); p->setPen(QColor("#b3bfd0"));
        p->drawText(QRect(left,r.top()+17,nameWidth,14), Qt::AlignVCenter,
            QFontMetrics(detail).elidedText(index.data(FolderRole).toString(),Qt::ElideMiddle,nameWidth));
        const QRect top(r.right()-rightWidth+1,r.top(),rightWidth,16);
        p->drawText(top, Qt::AlignRight|Qt::AlignVCenter,
            QFontMetrics(detail).elidedText(timeText(index.data(TimeRole).toLongLong()),Qt::ElideRight,rightWidth));
        const QString operation = index.data(OperationRole).toString();
        const QString size = index.data(ActivityRole).toString();
        const QString summary = operation + (size.isEmpty() ? QString() : QStringLiteral(" · ") + size);
        QFont operationFont = detail;
        operationFont.setPixelSize(11);
        const QFontMetrics metrics(operationFont);
        const QString display = metrics.elidedText(summary, Qt::ElideRight, qMax(0,rightWidth-23));
        const int textWidth = metrics.horizontalAdvance(display);
        const QRect bottom = top.translated(0,16);
        const int iconX = bottom.right()-textWidth-19;
        const QColor color = index.data(OperationColorRole).value<QColor>();
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        p->translate(iconX - 2, bottom.top() + 0.5);
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(color, 1.65, Qt::SolidLine,
                       Qt::RoundCap, Qt::RoundJoin));

        const QString symbol = index.data(OperationSymbolRole).toString();

        if (symbol == QStringLiteral("+")) {
            p->drawEllipse(QRectF(1,1,12,12));
            p->drawLine(QPointF(4,7), QPointF(10,7));
            p->drawLine(QPointF(7,4), QPointF(7,10));
        } else if (symbol == QString::fromUtf8("↻")) {
            p->drawArc(QRectF(1.5,1.5,11,11), 45*16, 290*16);
            p->drawPolyline(QPolygonF{
                QPointF(8.5,3.5),
                QPointF(12.5,3.5),
                QPointF(12.5,0.5)
            });
        } else if (symbol == QString::fromUtf8("−")) {
            p->drawLine(QPointF(2,3.5), QPointF(12,3.5));
            p->drawLine(QPointF(5,1.5), QPointF(9,1.5));
            p->drawPolyline(QPolygonF{
                QPointF(3.5,3.5),
                QPointF(4.5,13),
                QPointF(9.5,13),
                QPointF(10.5,3.5)
            });
            p->drawLine(QPointF(6,6), QPointF(6,10));
            p->drawLine(QPointF(8,6), QPointF(8,10));
        } else {
            p->drawEllipse(QRectF(1,1,12,12));
            p->drawLine(QPointF(7,6), QPointF(7,10));
            p->drawPoint(QPointF(7,4));
        }

        p->restore();
        p->setFont(operationFont);
        p->setPen(QColor("#b3bfd0"));
        p->drawText(bottom,Qt::AlignRight|Qt::AlignVCenter,display);
        if (option.state & QStyle::State_HasFocus) {
            p->setPen(QPen(QColor("#ff9b32"),1,Qt::DotLine)); p->drawRect(option.rect.adjusted(1,1,-2,-2));
        }
        p->restore();
    }
};
void configureList(QListWidget *list)
{
    list->setItemDelegate(new ActivityDelegate(list));
    list->setMouseTracking(true);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setAccessibleName(QObject::tr("Server file activity, not a local transfer log"));
}
}

ServerActivityView::ServerActivityView(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0); layout->setSpacing(8);
    section_ = new RecentFilesSection;
    layout->addWidget(section_);
    scope_ = section_->scope;
    scope_->setToolTip(tr("Changes reported by this account's server across libraries. These are not confirmed local uploads or downloads."));
    view_all_ = section_->viewAll;
    recent_ = new QListWidget; configureList(recent_);
    recent_->setStyleSheet("QListWidget{background:transparent;border:0;outline:0;padding:0}");
    recent_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    recent_->setFixedHeight(kRowHeight * kRecentFileLimit);
    section_->bodyLayout->addWidget(recent_); installActions(recent_);
    hint_ = new QLabel(tr("Server activity has not been loaded."));
    hint_->setTextFormat(Qt::PlainText); hint_->setWordWrap(true);
    hint_->setStyleSheet("color:#a7b1c2;font-size:12px;background:transparent");
    section_->bodyLayout->addWidget(hint_); recent_->hide();
    connect(view_all_, &QPushButton::clicked, this, [this] { showAll(); });
    auto *accounts = seafApplet->accountManager();
    connect(accounts, &AccountManager::beforeAccountSwitched, this, [this] { reset(); });
    connect(accounts, &AccountManager::accountsChanged, this, [this] { reset(); if (isVisible()) refresh(); });
    connect(accounts, &AccountManager::accountAboutToRelogin, this, [this](const Account& account) {
        if (account == account_) { reset(); status_=tr("Authentication required to read server activity."); render(); }
    });
    connect(RepoService::instance(), &RepoService::refreshSuccess, this, [this] { if (isVisible()) refresh(); });
}
bool ServerActivityView::currentAccountMatches() const
{
    const Account current = seafApplet->accountManager()->currentAccount();
    return current.isValid() && current == account_ && current.token == account_.token;
}
QToolButton *ServerActivityView::collapseButton() const { return section_->toggle; }
void ServerActivityView::reset()
{
    ++generation_;
    if (request_) { request_->disconnect(this); request_->deleteLater(); request_ = nullptr; }
    if (dialog_) dialog_->close();
    account_ = Account(); entries_.clear(); next_page_ = 1;
    view_all_->setEnabled(false);
    unavailable_ = false; received_ = false; fetched_.invalidate(); status_.clear(); render();
}
void ServerActivityView::showEvent(QShowEvent *event) { QWidget::showEvent(event); refresh(); }
void ServerActivityView::refresh(bool force)
{
    const Account current = seafApplet->accountManager()->currentAccount();
    if (current != account_ || current.token != account_.token) { reset(); account_ = current; }
    view_all_->setEnabled(current.isValid());
    if (!current.isValid()) { status_ = tr("Sign in to view server activity."); render(); return; }
    if (request_ || (!force && fetched_.isValid() &&
        fetched_.elapsed() < (unavailable_ ? kUnavailableRetryMs : kRefreshIntervalMs))) return;
    unavailable_ = false; fetchPage(1);
}
void ServerActivityView::fetchPage(int page)
{
    if (request_ || page < 1 || page > kLastPage || !currentAccountMatches()) return;
    const quint64 generation = generation_;
    auto *request = new GetEventsRequestV2(account_,page,kPageSize);
    request->setParent(this); request_ = request;
    fetched_.start(); status_ = tr("Loading server activity..."); render();
    connect(request, &GetEventsRequestV2::success, this, [this,request,generation,page](const std::vector<SeafEvent>& events) {
        request->deleteLater();
        if (generation != generation_ || !currentAccountMatches()) return;
        request_ = nullptr;
        if (page == 1) entries_.clear();
        QSet<QString> seen;
        for (const SeafEvent& entry : entries_) seen.insert(identity(entry));
        const QRegularExpression repoId("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$");
        for (const SeafEvent& entry : events) {
            if (entries_.size() >= 100) break;
            if (entry.object_type != "file" || entry.file_name.isEmpty() || entry.path.isEmpty()
                || entry.timestamp <= 0 || !repoId.match(entry.repo_id).hasMatch() || seen.contains(identity(entry))) continue;
            seen.insert(identity(entry)); entries_.push_back(entry);
        }
        std::stable_sort(entries_.begin(),entries_.end(),[](const SeafEvent& a,const SeafEvent& b) { return a.timestamp>b.timestamp; });
        next_page_ = events.size() == kPageSize && page < kLastPage ? page+1 : 0;
        received_ = true; status_.clear(); render();
        if (recent_->count() < kRecentFileLimit && next_page_)
            fetchPage(next_page_);
    });
    connect(request, &SeafileApiRequest::failed, this, [this,request,generation](const ApiError& error) {
        request->deleteLater();
        if (generation != generation_ || !currentAccountMatches()) return;
        request_ = nullptr;
        unavailable_ = error.type() == ApiError::HTTP_ERROR && (error.httpErrorCode()==404 || error.httpErrorCode()==403);
        status_ = unavailable_ ? tr("Server activity is unavailable or not enabled for this account.")
            : error.type()==ApiError::HTTP_ERROR && error.httpErrorCode()==401 ? tr("Authentication required to read server activity.")
            : tr("Could not refresh server activity.");
        if (!entries_.empty()) status_ += tr(" Showing previously fetched server records.");
        render();
    });
    request->send();
}

QString ServerActivityView::localPath(const SeafEvent& event, bool *available, QString *localRoot) const
{
    *available = false;
    if (localRoot) localRoot->clear();
    if (!currentAccountMatches()) return QString();
    QString relative;
    if (!safeRelativePath(event.path,&relative)) return QString();
    QString selectedRoot, selectedRelative;
    int bestPrefix = -1;
    bool bestAvailable = false;
    for (const LocalRepo& local : RepoService::instance()->localRepos()) {
        if (local.account != account_ || local.worktree_invalid || local.worktree.isEmpty()) continue;
        QString mapped; int prefix = 0;
        if (local.id == event.repo_id) mapped = relative;
        else for (const ServerRepo& sub : RepoService::instance()->serverRepos()) {
            QString parent;
            if (sub.id != local.id || sub.parent_repo_id != event.repo_id || !safeRelativePath(sub.parent_path,&parent)) continue;
            if (relative.startsWith(parent+'/')) { mapped = relative.mid(parent.size()+1); prefix = parent.size(); }
        }
        if (mapped.isEmpty()) continue;
        const QString root = QFileInfo(local.worktree).canonicalFilePath();
        if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
        const QFileInfo candidate(QDir(root).absoluteFilePath(mapped));
        const QString canonical = candidate.canonicalFilePath();
        if (!canonical.isEmpty() && !within(root,canonical)) continue;
        const bool present = event.etype != "delete" && !canonical.isEmpty() && candidate.isFile() && candidate.isReadable();
        if (bestPrefix >= 0 && ((!present && bestAvailable) || (present == bestAvailable && prefix <= bestPrefix))) continue;
        bestPrefix=prefix; bestAvailable=present; selectedRoot=root; selectedRelative=mapped;
    }
    if (selectedRoot.isEmpty()) return QString();
    const QString mapped = QDir(selectedRoot).absoluteFilePath(selectedRelative);
    const QFileInfo file(mapped);
    const QString canonical = file.canonicalFilePath();
    if (!canonical.isEmpty() && !within(selectedRoot,canonical)) return QString();
    *available = event.etype != "delete" && !canonical.isEmpty() && file.isFile() && file.isReadable();
    if (localRoot) *localRoot = selectedRoot;
    return mapped;
}
bool hiddenFromRecent(const SeafEvent& event)
{
    QString path = event.path;
    path.replace('\\', '/');

    const QStringList parts = path.split('/', Qt::SkipEmptyParts);

    // Ignore internal Git directories, but not ordinary .gitignore files.
    for (const QString& part : parts) {
        if (part.compare(QStringLiteral(".git"), Qt::CaseInsensitive) == 0)
            return true;
    }

    QString name = event.file_name;
    if (name.isEmpty() && !parts.isEmpty())
        name = parts.last();

    const QString lower = name.toLower();

    return lower.contains(QStringLiteral(".pre-"))
        || lower.endsWith(QStringLiteral(".tmp"))
        || lower.endsWith(QStringLiteral(".swp"))
        || lower.endsWith(QStringLiteral(".swo"))
        || lower.endsWith(QStringLiteral(".bak"))
        || lower.startsWith(QStringLiteral("~$"));
}
void ServerActivityView::fillList(QListWidget *list, int limit)
{
    list->clear();
    QFileIconProvider icons;
    int added=0;
    QSet<QString> recentPaths;
    for (int i=0; i<int(entries_.size()) && added<limit; ++i) {
        const SeafEvent& entry=entries_[i];
        if (list == recent_) {
            if (hiddenFromRecent(entry))
                continue;
            QString path;
            if (!safeRelativePath(entry.path, &path))
                continue;
            const QString key = entry.repo_id.toLower() + QChar::Null + path;
            if (recentPaths.contains(key))
                continue;
            recentPaths.insert(key);
        }
        const bool plainName = !entry.file_name.contains('/') && !entry.file_name.contains('\\') && !entry.file_name.contains(':');
        auto *item = new QListWidgetItem(plainName ? icons.icon(QFileInfo(entry.file_name)) : icons.icon(QFileIconProvider::File),entry.file_name,list);
        item->setData(Qt::UserRole,i);
        QString parent = QFileInfo(entry.path).path();
        if (parent == "/" || parent == ".") parent.clear();
        if (parent.startsWith('/')) parent.remove(0, 1);
        item->setData(FolderRole, entry.repo_name + (parent.isEmpty() ? QString() : " / " + parent));
        QString activity = tr("Server: %1").arg(entry.op_desc.isEmpty() ? entry.etype : entry.op_desc);
        bool available=false; QString localRoot; const QString local=localPath(entry,&available,&localRoot);
        qint64 fileSize = entry.file_size;
        if (fileSize < 0 && available)
            fileSize = QFileInfo(local).size();
        const QString sizeText = fileSize >= 0 ? readableFileSize(fileSize) : QString::fromUtf8("—");
        item->setData(ActivityRole,sizeText); item->setData(TimeRole,entry.timestamp);
        item->setData(OperationRole,operationLabel(entry.etype));
        item->setData(OperationColorRole,operationColor(entry.etype));
        item->setData(OperationSymbolRole,operationSymbol(entry.etype));
        item->setToolTip(tr("Server path: %1\n%2\nServer time: %3\n%4").arg(entry.path,activity,
            QDateTime::fromSecsSinceEpoch(entry.timestamp).toLocalTime().toString(Qt::ISODate),
            local.isEmpty() ? tr("No verified local location. This is server activity, not a local transfer log.")
                : tr("Local path: %1\n%2").arg(QDir::toNativeSeparators(local),available
                    ? tr("Opens the current local file, which may differ from this server revision.") : tr("File is not available locally."))));
        ++added;
    }
}
void ServerActivityView::render()
{
    fillList(recent_, kRecentFileLimit); recent_->setVisible(recent_->count()>0);
    recent_->setFixedHeight(kRowHeight*recent_->count());
    hint_->setText(RecentFilesSection::hint(recent_->count(), !entries_.empty(), received_, status_));
    // Keep refresh/stale messages in the existing header when rows are shown,
    // rather than adding a new vertical status area to the compact island.
    hint_->setVisible(recent_->count() == 0 && !hint_->text().isEmpty());
    scope_->setText(!entries_.empty() && !status_.isEmpty() ? tr("Server activity (cached)") : tr("Server activity"));
    scope_->setToolTip(status_.isEmpty() ? tr("Server-reported changes, not confirmed local uploads or downloads.") : status_);
    if (full_list_) fillList(full_list_,100);
    if (full_status_) full_status_->setText(!status_.isEmpty() ? status_ : entries_.empty() && received_
        ? tr("No individual file entries in the fetched server history.") : tr("Up to 100 server events per refresh; local transfer completion is not implied."));
    if (more_) more_->setEnabled(next_page_>0 && !request_ && !unavailable_ && currentAccountMatches());
}
void ServerActivityView::updateTimes()
{
    if (recent_->isVisible()) recent_->viewport()->update();
    if (full_list_) full_list_->viewport()->update();
    if (isVisible()) refresh();
}
void ServerActivityView::openFile(const SeafEvent& event)
{
    bool available=false; const QString path=localPath(event,&available);
    if (available && !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        QMessageBox::warning(window(),tr("Open file"),tr("Could not open the current local file."));
}
void ServerActivityView::installActions(QListWidget *list)
{
    connect(list,&QListWidget::itemDoubleClicked,this,[this](QListWidgetItem *item) {
        const int i=item->data(Qt::UserRole).toInt(); if (i>=0 && i<int(entries_.size())) openFile(entries_[i]);
    });
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(list,&QWidget::customContextMenuRequested,this,[this,list](const QPoint& position) {
        auto *item=list->itemAt(position); if (!item || !currentAccountMatches()) return;
        const int i=item->data(Qt::UserRole).toInt(); if (i<0 || i>=int(entries_.size())) return;
        const SeafEvent entry=entries_[i];
        bool available=false; localPath(entry,&available);
        QMenu menu;
        auto *open=menu.addAction(tr("Open current local file")); open->setEnabled(available);
        auto *show=menu.addAction(tr("Show in Explorer")); show->setEnabled(available);
        auto *copy=menu.addAction(tr("Copy local path")); copy->setEnabled(available);
        menu.addSeparator(); auto *server=menu.addAction(tr("View library on server"));
        QAction *chosen=menu.exec(list->viewport()->mapToGlobal(position));
        if (!currentAccountMatches()) return;
        bool stillAvailable=false; const QString path=localPath(entry,&stillAvailable);
        if (chosen==server) openUrl(account_.getAbsoluteUrl("repo/"+entry.repo_id));
        else if (stillAvailable && chosen==open) openFile(entry);
        else if (stillAvailable && chosen==show) showInGraphicalShell(path);
        else if (stillAvailable && chosen==copy) QApplication::clipboard()->setText(QDir::toNativeSeparators(path));
    });
}
void ServerActivityView::showAll()
{
    if (dialog_ && dialog_->isVisible()) { dialog_->raise(); dialog_->activateWindow(); return; }
    auto *dialog=new QDialog(window()); dialog_=dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->setWindowTitle(tr("Server file activity")); dialog->resize(760,480);
    auto *layout=new QVBoxLayout(dialog);
    auto *description=new QLabel(tr("Server-reported changes across this account's libraries. These records do not confirm local uploads or downloads. Local actions open the current file, not necessarily the recorded revision."));
    description->setWordWrap(true); layout->addWidget(description);
    full_list_=new QListWidget; configureList(full_list_); installActions(full_list_); layout->addWidget(full_list_);
    full_status_=new QLabel; full_status_->setWordWrap(true); full_status_->setTextFormat(Qt::PlainText); layout->addWidget(full_status_);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Close);
    auto *refreshButton=buttons->addButton(tr("Refresh"),QDialogButtonBox::ActionRole);
    more_=buttons->addButton(tr("Load more"),QDialogButtonBox::ActionRole);
    connect(refreshButton,&QPushButton::clicked,this,[this] { refresh(true); });
    connect(more_.data(),&QPushButton::clicked,this,[this] { fetchPage(next_page_); });
    connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject); layout->addWidget(buttons);
    render(); dialog->show(); refresh();
}
