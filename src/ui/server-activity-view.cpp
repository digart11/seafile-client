#include <QLocale>
#include "server-activity-view.h"
#include "dashboard-layout.h"
#include <QtWidgets>
#include "graphite-history.h"
#include "graphite-issue-info.h"
#include "message-poller.h"
#include "ui/tray-icon.h"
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
const int kRowHeight = GraphiteHistory::RowHeight;
const int kRecentFileLimit = 3;
const int kRefreshIntervalMs = 15000;
const int kUnavailableRetryMs = 300000;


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
QString identity(const SeafEvent& e)
{
    // JSON strings cannot contain an embedded NUL in the C-string parser.
    return QStringList{e.repo_id.toLower(), e.author, e.commit_id, e.path, e.file_name,
                       e.object_type, e.etype, e.desc, e.op_desc,
                       QString::number(e.timestamp)}.join(QChar::Null);
}

bool directoryEvent(const SeafEvent& e)
{
    return e.object_type == "dir" || e.object_type == "folder" || e.object_type == "path";
}

bool canOpen(const QFileInfo& item, const SeafEvent& event)
{
    return event.etype != "delete" && item.isReadable()
        && (event.object_type == "item" ? (item.isFile() || item.isDir())
                                       : directoryEvent(event) ? item.isDir() : item.isFile());
}
} // namespace

ServerActivityView::ServerActivityView(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0); layout->setSpacing(8);
    section_ = new RecentFilesSection;
    // Keep storage and actions anchored when loading, empty, offline or
    // receiving fewer than three records. The disclosure still collapses.
    section_->body->setFixedHeight(kRowHeight * kRecentFileLimit);
    section_->bodyLayout->setAlignment(Qt::AlignTop);
    layout->addWidget(section_);
    scope_ = section_->scope;
    scope_->setToolTip(tr("Changes reported by this account's server across libraries. These are not confirmed local uploads or downloads."));
    view_all_ = section_->viewAll;
    recent_ = new QListWidget; GraphiteHistory::configureList(recent_);
    recent_->setFixedHeight(kRowHeight * kRecentFileLimit);
    section_->bodyLayout->addWidget(recent_); installActions(recent_);
    hint_ = new QLabel(tr("Server activity has not been loaded."));
    hint_->setTextFormat(Qt::PlainText); hint_->setWordWrap(true);
    hint_->setStyleSheet("color:#b5b9c4;font-size:13px;background:transparent");
    section_->bodyLayout->addWidget(hint_); recent_->hide();
    connect(view_all_, &QPushButton::clicked, this, [this] { showAll(); });
    connect(section_->toggle, &QToolButton::toggled, this, [this](bool expanded) {
        if (expanded && isVisible()) refresh();
    });
    auto *accounts = seafApplet->accountManager();
    account_ = accounts->currentAccount();
    auto *poller = seafApplet->messagePoller();
    connect(poller, &MessagePoller::syncCompleted, this, [this](const QString& repoId, const QString& commitId) {
        recordLocal(repoId, "synced", {}, tr("The daemon finished a synchronization task. Inspect Issues for any remaining file reports."), commitId);
    });
    connect(poller, &MessagePoller::syncProblem, this, [this](const QString& repoId, const QString& path,
                                                           const QString& message, bool conflict) {
        recordLocal(repoId, conflict ? "conflict" : "failed", path, message, {});
    });
    connect(accounts, &AccountManager::beforeAccountSwitched, this, [this] { reset(); });
    connect(accounts, &AccountManager::accountsChanged, this, [this] {
        if (currentAccountMatches()) return;
        reset();
        account_ = seafApplet->accountManager()->currentAccount();
        if (isVisible()) refresh();
    });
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
    if (dialog_) {
        dialog_->close();
        dialog_ = nullptr;
        full_list_ = nullptr;
        source_ = nullptr;
        issue_details_ = nullptr;
    }
    account_ = Account(); entries_.clear(); local_entries_.clear(); next_page_ = 1;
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
    // Protect the user's search, already loaded pages and selection from
    // periodic replacement while the detailed history window is open.
    if (!force && dialog_ && dialog_->isVisible() && received_) return;
    if (!force && !section_->toggle->isChecked() && !dialog_) return;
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
            SeafEvent parsed = entry;
            // V2 records have dedicated path and name fields. Refuse to show
            // transport strings as names, including in tooltips and actions.
            if (GraphiteIssues::safeLabel(parsed.path).isEmpty() ||
                (!parsed.file_name.isEmpty() && GraphiteIssues::safeLabel(parsed.file_name).isEmpty())) continue;
            parsed.repo_name = GraphiteIssues::safeLabel(parsed.repo_name);
            parsed.nick = GraphiteIssues::safeLabel(parsed.nick);
            parsed.desc = GraphiteIssues::safeLabel(parsed.desc);
            if (directoryEvent(parsed)) {
                if (parsed.path.size() > 1 && parsed.path.endsWith('/')) parsed.path.chop(1);
                if (parsed.file_name.isEmpty()) parsed.file_name = parsed.path.section('/', -1);
            }
            if ((parsed.object_type != "file" && !directoryEvent(parsed)) || parsed.file_name.isEmpty() || parsed.path.isEmpty()
                || entry.timestamp <= 0 || !repoId.match(entry.repo_id).hasMatch() || seen.contains(identity(parsed))) continue;
            seen.insert(identity(parsed)); entries_.push_back(parsed);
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
    if (!safeRelativePath(event.path,&relative) || relative.section('/', -1) != event.file_name) return QString();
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
        const bool present = !canonical.isEmpty() && canOpen(candidate,event);
        if (bestPrefix >= 0 && ((!present && bestAvailable) || (present == bestAvailable && prefix <= bestPrefix))) continue;
        bestPrefix=prefix; bestAvailable=present; selectedRoot=root; selectedRelative=mapped;
    }
    if (selectedRoot.isEmpty()) return QString();
    const QString mapped = QDir(selectedRoot).absoluteFilePath(selectedRelative);
    const QFileInfo file(mapped);
    const QString canonical = file.canonicalFilePath();
    if (!canonical.isEmpty() && !within(selectedRoot,canonical)) return QString();
    *available = !canonical.isEmpty() && canOpen(file,event);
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
void ServerActivityView::recordLocal(const QString& repoId, const QString& operation,
                                     const QString& path, const QString& message, const QString& commitId)
{
    if (repoId.isEmpty() || !currentAccountMatches()) return;
    // The daemon is shared by all accounts. Fail closed if its cached mapping
    // cannot uniquely associate this notification with the visible account.
    const LocalRepo *owner = nullptr;
    for (const auto& repo : RepoService::instance()->localRepos()) {
        if (repo.id != repoId) continue;
        if (owner || repo.account != account_) return;
        owner = &repo;
    }
    if (!owner) return;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (const SeafEvent& existing : local_entries_) {
        if (existing.repo_id != repoId || existing.etype != operation) continue;
        if (!commitId.isEmpty() && existing.commit_id == commitId) return;
        if (existing.path == path && existing.op_desc == message && existing.commit_id == commitId
            && now >= existing.timestamp && now - existing.timestamp < 5) return;
    }
    SeafEvent event{};
    event.repo_id = repoId;
    event.repo_name = GraphiteIssues::safeLabel(owner->name);
    if (event.repo_name.isEmpty()) event.repo_name = tr("Library");
    // The poller supplies a sanitized library path or nothing. The daemon
    // can report the original path, not necessarily a separate conflict copy.
    event.path = path;
    event.file_name = path.isEmpty() ? event.repo_name : path.section('/',-1);
    event.object_type = path.isEmpty() ? "repo" : "item";
    event.etype = operation;
    event.timestamp = now; // daemon receipt time, never presented as a commit timestamp
    event.op_desc = message;
    event.commit_id = commitId;
    local_entries_.insert(local_entries_.begin(), event);
    if (local_entries_.size() > 100) local_entries_.pop_back();
    if (showingLocal() && !local_render_pending_) {
        local_render_pending_ = true;
        QTimer::singleShot(50, this, [this] {
            local_render_pending_ = false;
            if (showingLocal() && currentAccountMatches()) renderHistory();
        });
    }
}

bool ServerActivityView::showingLocal() const
{
    return source_ && source_->currentIndex() == 1;
}

void ServerActivityView::fillList(QListWidget *list, int limit)
{
    const bool compact = list == recent_;
    const bool local = !compact && showingLocal();
    const auto& events = local ? local_entries_ : entries_;
    const QString filter = !compact && search_ ? search_->text().trimmed() : QString();
    const QString op = !compact && operation_ ? operation_->currentData().toString() : QString();
    const QString selected = list->currentItem()
        ? identity(list->currentItem()->data(Qt::UserRole).value<SeafEvent>()) : QString();
    const int scroll = list->verticalScrollBar()->value();
    list->setUpdatesEnabled(false);
    list->clear();
    QSet<QString> recentPaths;
    for (const auto& entry : events) {
        if (list->count() >= limit) break;
        if (compact) {
            if (hiddenFromRecent(entry)) continue;
            QString path;
            if (!safeRelativePath(entry.path,&path)) continue;
            const QString key = entry.repo_id.toLower() + QChar::Null + path;
            if (recentPaths.contains(key)) continue;
            recentPaths.insert(key);
        }
        if (!op.isEmpty() && op != entry.etype) continue;
        if (!filter.isEmpty()) {
            const QStringList fields{entry.file_name, entry.repo_name, entry.path, entry.desc, entry.nick, entry.op_desc};
            if (!fields.join('\n').contains(filter, Qt::CaseInsensitive)) continue;
        }

        QString parent = entry.path.section('/',0,-2);
        if (parent.startsWith('/')) parent.remove(0,1);
        const bool issue = local && (entry.etype == "conflict" || entry.etype == "failed");
        const QString reason = issue ? entry.op_desc.section('\n',0,0) : QString();
        QString location = entry.repo_name;
        if (local && entry.path.isEmpty())
            location = issue ? tr("File path unavailable") : tr("Library");
        if (!compact && !parent.isEmpty()) location += " / " + parent;
        if (!compact && entry.etype == "rename" && !entry.desc.isEmpty())
            location += "  ·  " + entry.desc;
        // The current local file may have changed. Never use it for historical size.
        const QString size = GraphiteHistory::byteSize(entry.file_size);
        auto *item = GraphiteHistory::addRow(list,entry.file_name,location,entry.etype,
            entry.timestamp,size,directoryEvent(entry) || entry.object_type == "repo",entry.path,reason);
        item->setData(Qt::UserRole,QVariant::fromValue(entry));
        QStringList info;
        const QString stamp = QDateTime::fromSecsSinceEpoch(entry.timestamp).toString(Qt::ISODate);
        info << (local ? tr("Received on this PC at %1") : tr("Server event at %1")).arg(stamp);
        info << GraphiteHistory::pathText(entry.repo_name,entry.path);
        if (issue && entry.path.isEmpty()) info << tr("File path unavailable");
        if (entry.etype == "rename" && !entry.desc.isEmpty()) info << entry.desc;
        info << (entry.op_desc.isEmpty() ? GraphiteHistory::operationLabel(entry.etype) : entry.op_desc);
        if (!size.isEmpty()) info << tr("%1 (%2 bytes)").arg(size).arg(entry.file_size);
        if (!local && !entry.anonymous && !entry.nick.isEmpty()) info << entry.nick;
        if (issue) item->setData(Qt::AccessibleDescriptionRole,info.join('\n'));
        info << tr("Right-click for actions. Local actions use the current copy.");
        item->setToolTip("<qt>" + info.join('\n').toHtmlEscaped().replace("\n","<br>") + "</qt>");
        if (identity(entry) == selected) list->setCurrentItem(item);
    }
    list->verticalScrollBar()->setValue(scroll);
    list->setUpdatesEnabled(true);
}

void ServerActivityView::updateIssueDetails()
{
    if (!issue_details_) return;
    auto *item = full_list_ && showingLocal() ? full_list_->currentItem() : nullptr;
    const bool issue = item && !item->data(GraphiteHistory::ReasonRole).toString().isEmpty();
    const QString text = issue ? item->data(Qt::AccessibleDescriptionRole).toString() : QString();
    if (issue_details_->toPlainText() != text) issue_details_->setPlainText(text);
    issue_details_->setVisible(!text.isEmpty());
}

void ServerActivityView::renderHistory()
{
    if (!full_list_) return;
    const bool local = showingLocal();
    full_list_->setAccessibleName(local ? tr("Activity on this PC") : tr("Server activity"));
    fillList(full_list_,100);
    updateIssueDetails();
    const QString count = tr("%1 of %2 records").arg(full_list_->count()).arg(
        int(local ? local_entries_.size() : entries_.size()));
    if (local) {
        full_status_->setText(count + tr(" · Received on this PC this session. Select an issue for details. Past issues may already be resolved."));
    } else {
        full_status_->setText(count + " · " + (!status_.isEmpty() ? status_
            : tr("Server changes across libraries. A change here does not confirm a local transfer.")));
    }
    more_->setVisible(!local);
    more_->setEnabled(next_page_>0 && !request_ && !unavailable_ && currentAccountMatches());
    refresh_button_->setVisible(!local);
    refresh_button_->setEnabled(!request_);
}

void ServerActivityView::render()
{
    fillList(recent_,kRecentFileLimit);
    recent_->setVisible(recent_->count()>0);
    hint_->setText(RecentFilesSection::hint(recent_->count(), !entries_.empty(), received_, status_));
    hint_->setVisible(recent_->count() == 0 && !hint_->text().isEmpty());
    scope_->setText(!entries_.empty() && !status_.isEmpty() ? tr("Server · cached") : tr("Server activity"));
    scope_->setToolTip(status_.isEmpty() ? tr("Server changes across libraries. Local transfer completion is unconfirmed.") : status_);
    if (!showingLocal() || !account_.isValid()) renderHistory();
}
void ServerActivityView::updateTimes()
{
    if (recent_->isVisible()) recent_->viewport()->update();
    if (full_list_ && full_list_->isVisible()) full_list_->viewport()->update();
    if (isVisible() && section_->toggle->isChecked()) refresh();
}
void ServerActivityView::openFile(const SeafEvent& event)
{
    bool available=false;
    const QString path=localPath(event,&available);
    if (!available) {
        QMessageBox::information(window(),tr("Local copy"),tr("No current local copy was verified. Right-click to visit the library on the server."));
    } else if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
        QMessageBox::warning(window(),tr("Open local copy"),tr("Could not open the current local copy."));
    }
}
void ServerActivityView::installActions(QListWidget *list)
{
    connect(list,&QListWidget::itemActivated,this,[this](QListWidgetItem *item) {
        if (!item || !currentAccountMatches()) return;
        const auto entry = item->data(Qt::UserRole).value<SeafEvent>();
        if (entry.path.isEmpty() && issue_details_ && !item->data(GraphiteHistory::ReasonRole).toString().isEmpty()) {
            issue_details_->setFocus();
            return;
        }
        openFile(entry);
    });
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(list,&QWidget::customContextMenuRequested,this,[this,list](const QPoint& position) {
        auto *item=list->itemAt(position);
        if (!item || !currentAccountMatches()) return;
        const quint64 generation = generation_;
        const SeafEvent entry=item->data(Qt::UserRole).value<SeafEvent>();
        bool available=false;
        localPath(entry,&available);
        QMenu menu;
        auto *open=menu.addAction(tr("Open current local copy")); open->setEnabled(available);
        auto *show=menu.addAction(tr("Show in Explorer")); show->setEnabled(available);
        auto *copy=menu.addAction(tr("Copy local path")); copy->setEnabled(available);
        auto *source=menu.addAction(tr("Copy library path")); source->setEnabled(!entry.path.isEmpty());
        menu.addSeparator(); auto *server=menu.addAction(tr("View library on server"));
        QAction *chosen=menu.exec(list->viewport()->mapToGlobal(position));
        if (!chosen || generation!=generation_ || !currentAccountMatches()) return;
        if (chosen==server) openUrl(account_.getAbsoluteUrl("repo/"+entry.repo_id));
        else if (chosen==source) QApplication::clipboard()->setText(entry.path);
        else if (chosen==open) openFile(entry);
        else {
            bool stillAvailable=false;
            const QString path=localPath(entry,&stillAvailable);
            if (stillAvailable && chosen==show) showInGraphicalShell(path);
            else if (stillAvailable && chosen==copy) QApplication::clipboard()->setText(QDir::toNativeSeparators(path));
        }
    });
}

void ServerActivityView::showAll()
{
    if (dialog_ && dialog_->isVisible()) { dialog_->raise(); dialog_->activateWindow(); return; }
    auto *dialog=new QDialog(window()); dialog_=dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Activity history")); dialog->resize(680,490);
    auto *layout=new QVBoxLayout(dialog);
    source_=new QTabBar;
    source_->setDrawBase(false);
    source_->addTab(tr("Server activity"));
    source_->addTab(tr("This PC"));
    source_->setExpanding(false);
    layout->addWidget(source_);
    auto *filters = new QHBoxLayout;
    search_=new QLineEdit;
    search_->setPlaceholderText(tr("Search loaded files, paths or libraries"));
    search_->setAccessibleName(search_->placeholderText());
    search_->setClearButtonEnabled(true);
    filters->addWidget(search_,1);
    operation_=new QComboBox;
    operation_->setAccessibleName(tr("Operation filter"));
    operation_->addItem(tr("All operations"));
    for (const QString& op : QStringList{"create","edit","rename","move","delete","recover",
                                         "upload","download","synced","conflict","failed"})
        operation_->addItem(GraphiteHistory::operationLabel(op),op);
    filters->addWidget(operation_);
    layout->addLayout(filters);
    full_list_=new QListWidget;
    GraphiteHistory::configureList(full_list_,false);
    installActions(full_list_); layout->addWidget(full_list_);
    // A keyboard-accessible, selectable explanation stays available even
    // when a long path or recovery suggestion cannot fit in a row or toast.
    issue_details_ = new QPlainTextEdit;
    issue_details_->setAccessibleName(tr("Reported issue and suggested next steps"));
    issue_details_->setReadOnly(true);
    issue_details_->setTabChangesFocus(true);
    issue_details_->setFixedHeight(132);
    issue_details_->hide();
    layout->addWidget(issue_details_);
    connect(full_list_.data(),&QListWidget::currentItemChanged,this,[this] { updateIssueDetails(); });
    full_status_=new QLabel; full_status_->setWordWrap(true); full_status_->setTextFormat(Qt::PlainText); layout->addWidget(full_status_);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Close);
    refresh_button_=buttons->addButton(tr("Refresh"),QDialogButtonBox::ActionRole);
    more_=buttons->addButton(tr("Load more"),QDialogButtonBox::ActionRole);
    auto *errors=buttons->addButton(tr("Sync issues"),QDialogButtonBox::ActionRole);
    errors->setToolTip(tr("Review issues and device history across accounts."));
    connect(errors,&QPushButton::clicked,this,[]{ seafApplet->trayIcon()->showIssues(); });
    connect(refresh_button_.data(),&QPushButton::clicked,this,[this] { refresh(true); });
    connect(more_.data(),&QPushButton::clicked,this,[this] { fetchPage(next_page_); });
    connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject); layout->addWidget(buttons);
    connect(search_.data(),&QLineEdit::textChanged,this,[this] { renderHistory(); });
    connect(operation_.data(),&QComboBox::currentIndexChanged,this,[this] { renderHistory(); });
    connect(source_.data(),&QTabBar::currentChanged,this,[this] {
        const QSignalBlocker block(operation_.data());
        operation_->setCurrentIndex(0);
        renderHistory();
    });
    renderHistory();
    if (!received_) refresh();
    dialog->show();
    search_->setFocus();
}
