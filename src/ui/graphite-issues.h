#pragma once
#include <QtWidgets>
#include <functional>
#include <algorithm>
#include <memory>
#include "graphite-issue-info.h"
#include "graphite-history.h"

namespace GraphiteIssues {

struct Item {
    QString repoId, library, path, host, state, kind, why, next, diagnostic;
    QString localVersion, serverVersion, libraryState;
    QString fullPath, operation, fileId, recoveryDir;
    bool blocked = false, existingCopy = false, cleared = false;
    bool canResolve() const {
        static const QRegularExpression object("^[0-9a-f]{40}$");
        return pending && blocked && operation == "update" && !path.isEmpty() &&
               object.match(fileId).hasMatch() && !recoveryDir.isEmpty();
    }
    QUrl reportedServer, pathSource;
    qint64 time = 0;
    int code = -1, record = -1;
    bool pending = false, history = false;
    QString name() const {
        if (!path.isEmpty()) return path.section('/',-1);
        return library.isEmpty() ? kind : library;
    }
    QString key() const {
        return repoId + "|" + operation + "|" + path + "|" + QString::number(record) + "|" + QString::number(code) + (history?"|reported":"|observed");
    }
};
struct Library { QString id, name, root; };
struct CopyScan { QList<Item> items; bool partial = false; };
struct Snapshot {
    QList<Library> roots;
    QList<Item> items;
    QString note;
    QSet<QString> failures;
    bool reposChecked=false, clonesChecked=false, cloneFailure=false, clonePending=false;
};
struct LiveCheck;
class Actions final : public QObject {
public:
    QLabel *device, *server, *feedback, *technical = nullptr;
    QString reference;
    QHash<QString,QPushButton*> buttons;
    bool busy = false;
    std::shared_ptr<LiveCheck> check;
    explicit Actions(QWidget* body, QLabel* device, QLabel* server, QLabel* feedback)
        : QObject(body), device(device), server(server), feedback(feedback) {}
    QWidget* window() const { return feedback->window(); }
    void evidence(const QString& extra = {}) {
        if (technical) technical->setText(extra.isEmpty() ? reference : reference + "\n" + extra);
    }
    void allow(const QString& name, bool on = true) {
        if (auto* button = buttons.value(name)) button->setEnabled(on);
    }
    void allowKeep(bool on) {
        for (auto name : {"local", "server", "both"}) allow(name, on);
    }
    void wait(const QString& message) {
        busy = true;
        for (auto* button : buttons) button->setEnabled(false);
        feedback->setText(message);
    }
    void finish(const QString& message) {
        busy = false;
        feedback->setText(message);
    }
};

inline bool retryable(int code)
{
    return code == SYNC_ERROR_ID_FILE_LOCKED_BY_APP || code == SYNC_ERROR_ID_FOLDER_LOCKED_BY_APP ||
        code == SYNC_ERROR_ID_FILE_LOCKED || code == SYNC_ERROR_ID_CHECKOUT_FILE ||
        code == SYNC_ERROR_ID_WRITE_LOCAL_DATA || code == SYNC_ERROR_ID_BLOCK_MISSING ||
        isConnection(code) || isPermission(code);
}

inline bool keepAction(const QString& verb)
{
    return verb == "local" || verb == "server" || verb == "both";
}

inline QString choiceName(const QString& verb)
{
    return verb == "local" ? tr("Keep local") : verb == "server" ? tr("Keep server") : tr("Keep both");
}

inline QString confirmation(const QString& verb, const QString& fileName, const QString& destination)
{
    QString choice = verb == "both"
        ? tr("The chosen copies will be in separate “Chosen local” and “Chosen server” folders.")
        : verb == "local" ? tr("The “Chosen” folder will contain the current local file.")
                          : tr("The “Chosen” folder will contain the current server file.");
    return tr("Create a recovery folder for %1?\n\n%2\n\n").arg(fileName, QDir::toNativeSeparators(destination)) +
        tr("Both current originals will be preserved first. ") + choice + "\n\n" +
        tr("Use a private location outside all sync folders. This saves copies only. Your synced files, "
           "other conflict copies and the server stay unchanged. Review the result before applying it.");
}

struct Hooks {
    std::function<Snapshot()> load;
    std::function<CopyScan(const QList<Library>&)> scan;
    std::function<void()> history;
    std::function<void(const Item&,const QString&,Actions*)> inspect;
};

inline Item reported(int code,QString library,QString path,QString repo,int id,qint64 at)
{
    Item item;
    item.code=code;
    if (!QUuid(repo).isNull()) item.repoId=QUuid(repo).toString(QUuid::WithoutBraces);
    item.library=safeLabel(library);
    item.path=pathText(path,repo);
    item.history=true;
    item.record=id;
    item.time=at;
    item.kind=category(code);
    item.why=reason(code);
    item.next=guidance(code);
    item.state=tr("Reported · resolution unknown");
    return item;
}

// Never use a daemon history row or an overlay to claim a current failure.
// The positive status is reserved for a verifiable clear observation.
inline QString statusOverride(bool available,bool current,bool records,bool unread)
{
    if(current) return tr("Needs attention");
    if(!available) return tr("Status unavailable");
    if(records || unread) return tr("Review sync reports");
    return {};
}

class Dialog final : public QDialog {
    Hooks hooks_;
    Snapshot snapshot_;
    QLineEdit *filter_;
    QListWidget *list_;
    QComboBox *compact_=nullptr;
    QLabel *summary_;
    QScrollArea *scroll_;
    QString selected_;
    QPointer<QThread> scan_;
    void scanCopies() {
        if (scan_) scan_->requestInterruption();
        scan_.clear();
        if (!hooks_.scan || snapshot_.roots.isEmpty()) return;
        summary_->setText(snapshot_.note + tr("\nChecking local conflict copies..."));
        const auto result = std::make_shared<CopyScan>();
        auto* worker = QThread::create([roots = snapshot_.roots, scan = hooks_.scan, result] {
            *result = scan(roots);
        });
        scan_ = worker;
        connect(worker, &QThread::finished, this, [this,worker,result] {
            if (scan_.data() != worker) return;
            scan_.clear();
            summary_->setText(snapshot_.note + tr("\n%1 local conflict copies").arg(result->items.size())
                              + (result->partial ? tr(" (some folders unavailable)") : QString()));
            if (result->items.isEmpty()) return;
            const int firstHistory = int(std::find_if(snapshot_.items.cbegin(), snapshot_.items.cend(),
                [](const Item& item) { return item.history; }) - snapshot_.items.cbegin());
            snapshot_.items.insert(firstHistory, result->items.size(), Item{});
            std::copy(result->items.cbegin(), result->items.cend(), snapshot_.items.begin() + firstHistory);
            // A scan can finish while a confirmation is open. Leave its original panel intact.
            rebuild(true);
        });
        connect(worker, &QThread::finished, worker, &QObject::deleteLater);
        worker->start();
    }
    static QLabel *text(QString s,QString color="#eeeef1",int px=15,bool bold=false) {
        auto *w=new QLabel;
        w->setTextFormat(Qt::PlainText);
        w->setText(s);
        w->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
        w->setWordWrap(true);
        w->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        w->setStyleSheet(QString("color:%1;font-size:%2px;font-weight:%3;background:transparent")
                         .arg(color).arg(px).arg(bold?600:400));
        return w;
    }
    void rebuild(bool preservePanel = false) {
        preservePanel = preservePanel && list_->currentItem();
        const QSignalBlocker blocked(list_);
        list_->clear();
        if(compact_){compact_->blockSignals(true);compact_->clear();}
        const auto query=filter_->text().trimmed();
        int target=0;
        for(int i=0;i<snapshot_.items.size();++i){
            const auto &item=snapshot_.items.at(i);
            const QString description=QStringList{item.name(),item.kind,item.library,item.path,item.fullPath,item.state,item.why}.join(" ");
            if(!description.contains(query,Qt::CaseInsensitive))continue;
            if(compact_)compact_->addItem(item.name()+" · "+item.kind);
            auto *row=new QListWidgetItem(list_);
            row->setToolTip(Qt::convertFromPlainText(description));
            row->setData(Qt::AccessibleTextRole,description);
            row->setData(Qt::UserRole,i);
            row->setSizeHint(QSize(0,64));
            auto *box=new QWidget;
            box->setAttribute(Qt::WA_TransparentForMouseEvents);
            auto *line=new QVBoxLayout(box);
            line->setContentsMargins(10,6,8,6);
            line->setSpacing(2);
            auto *name=text(item.name(),"#f1f2f5",15,true);
            name->setWordWrap(false);
            name->ensurePolished();
            name->setText(name->fontMetrics().elidedText(item.name(),Qt::ElideMiddle,199));
            line->addWidget(name);
            QString tone=item.blocked?"#ff9e97":item.pending?"#93b9fa":isConflict(item.code)?"#f1bc77":item.history?"#c4b0fc":"#ff9e97";
            const auto lineText = item.cleared ? tr("Cleared - %1").arg(item.kind) : item.history ? tr("Earlier · %1").arg(item.kind) : item.kind;
            auto *tag=text(lineText,tone,13);
            tag->ensurePolished();
            tag->setText(tag->fontMetrics().elidedText(lineText, Qt::ElideRight, 199));
            tag->setWordWrap(false);
            line->addWidget(tag);
            list_->setItemWidget(row,box);
            if(item.key()==selected_)target=list_->count()-1;
        }
        list_->setCurrentRow(list_->count()?target:-1);
        if(compact_){
            compact_->setCurrentIndex(list_->currentRow());
            compact_->setEnabled(list_->count()>0);
            compact_->blockSignals(false);
        }
        if (!preservePanel || !list_->currentItem() ||
            snapshot_.items.at(list_->currentItem()->data(Qt::UserRole).toInt()).key() != selected_)
            showItem();
    }
    void showItem() {
        if (auto *old=scroll_->takeWidget()) old->deleteLater();
        auto *body=new QWidget;
        body->setObjectName("issueBody");
        auto *column=new QVBoxLayout(body);
        column->setContentsMargins(8,2,9,6);
        column->setSpacing(6);
        column->setAlignment(Qt::AlignTop);
        scroll_->setWidget(body);
        scroll_->verticalScrollBar()->setValue(0);
        const auto *row=list_->currentItem();
        if(!row) {
            column->addWidget(text(filter_->text().isEmpty()?tr("No issues in this snapshot"):tr("No matching issues"),"#89e2cc",19,true));
            column->addWidget(text(tr("Refresh for the latest device reports. A missing report does not confirm that all files have transferred."),"#c2c6d0"));
            body->show();
            return;
        }
        const Item item=snapshot_.items.at(row->data(Qt::UserRole).toInt());
        selected_=item.key();
        const QString title=item.name();
        const auto wrap=[](QString s){
            // Allow unusually long unbroken filenames to wrap. The actual
            // recorded path remains selectable, unmodified, in details.
            static const QRegularExpression run(QStringLiteral("(\\S{26})(?=\\S)"));
            return s.replace(run,QStringLiteral("\\1")+QChar(0x200B));
        };
        const QString location=item.library.isEmpty()?tr("Library not reported"):item.library;
        auto small=[&](const QString &s){column->addWidget(text(s,"#bdc2ce",13));};
        auto heading=[&](const QString &s){column->addWidget(text(s,"#89e2cc",14,true));};
        column->addWidget(text(wrap(title),"#f4f5f7",20,true));
        if (!item.path.isEmpty()) small(wrap(GraphiteHistory::pathText(location,item.path)));
        else small(location+"   ·   "+tr("File path not reported"));
        if (!item.fullPath.isEmpty()) {
            auto *path = new QLineEdit(QDir::toNativeSeparators(item.fullPath));
            path->setObjectName("issueLocalPath");
            path->setAccessibleName(tr("Full local path"));
            path->setReadOnly(true);
            path->setToolTip(Qt::convertFromPlainText(path->text()));
            path->setCursorPosition(0);
            column->addWidget(path);
        }
        const QString stamp=item.time>0?QDateTime::fromSecsSinceEpoch(item.time).toString("yyyy-MM-dd HH:mm:ss t"):tr("Time not reported");
        small(item.state+"   ·   "+stamp);
        if(!item.libraryState.isEmpty())small(tr("Library · %1").arg(item.libraryState));
        heading(item.kind);
        column->addWidget(text(item.why));
        heading(tr("What you can do"));
        column->addWidget(text(item.next));
        auto *local=text(item.localVersion.isEmpty()?tr("Device · not checked"):item.localVersion,"#bdc2ce",13);
        auto *remote=text(item.serverVersion.isEmpty()?tr("Server · not checked"):item.serverVersion,"#bdc2ce",13);
        if(!item.path.isEmpty()){
            heading(tr("Current versions"));
            column->addWidget(local);
            column->addWidget(remote);
        }else{
            local->setParent(body); local->hide();
            remote->setParent(body); remote->hide();
        }
        auto* feedback = text("", "#c0c6d1", 13);
        auto* panel = new Actions(body, local, remote, feedback);
        const bool tiny = screen()->availableGeometry().width() < 430;
        auto rowOfActions = [&] {
            auto* row = new QBoxLayout(tiny ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
            row->setSpacing(6);
            row->setAlignment(Qt::AlignLeft);
            column->addLayout(row);
            return row;
        };
        auto add = [&](QBoxLayout* row, const QString& caption, const QString& verb) {
            auto* button = new QPushButton(caption);
            button->setAutoDefault(false);
            button->setObjectName("issue-" + verb);
            button->setStyleSheet("QPushButton {font-size:13px;padding:4px 9px}");
            button->setEnabled(false);
            row->addWidget(button);
            panel->buttons.insert(verb, button);
            connect(button, &QPushButton::clicked, panel, [this,item,verb,panel] {
                if (verb == "refresh") { reload(); return; }
                if (!panel->busy) hooks_.inspect(item, verb, panel);
            });
        };
        const bool hasPath = !item.path.isEmpty();
        const bool conflict = item.code == SYNC_ERROR_ID_CONFLICT;
        if (!item.repoId.isEmpty()) {
            auto* inspect = rowOfActions();
            if (hasPath) add(inspect, conflict ? tr("Compare versions") : tr("Check access"), "versions");
            add(inspect, hasPath ? tr("Open containing folder") : tr("Open library folder"), "folder");
            auto* actions = rowOfActions();
            add(actions, hasPath ? tr("View server version") : tr("View library online"), "web");
            if (!item.operation.isEmpty() || item.existingCopy) {
                auto* preserve = rowOfActions();
                add(preserve, item.existingCopy ? tr("Save a private copy") : tr("Save local copies"), "export");
                if (item.canResolve()) {
                    add(rowOfActions(), tr("Preserve versions and apply incoming"), "resolve");
                    small(tr("To leave the update pending, close this window."));
                }
            }
            if (!item.recoveryDir.isEmpty()) add(rowOfActions(), tr("Open preserved copies"), "preserved");
            if (!item.pending && !item.cleared && !(item.history && item.code == SYNC_ERROR_ID_CHECKOUT_FILE) &&
                retryable(item.code)) add(actions, tr("Retry library sync"), "retry");
            if (conflict && hasPath) {
                auto* choose = rowOfActions();
                for (auto action : {"local", "server", "both"})
                    add(choose, choiceName(action), action);
            }
        } else if (isConnection(item.code) || item.code == SYNC_ERROR_ID_STOPPED_BY_LOGOUT) {
            auto* actions = rowOfActions();
            add(actions, tr("Recheck status"), "refresh");
        }
        column->addWidget(feedback);
        auto *extra=new QToolButton;
        extra->setObjectName("issueTechnical");
        extra->setText(tr("Technical details"));
        extra->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        extra->setArrowType(Qt::RightArrow);
        extra->setCheckable(true);
        column->addWidget(extra,0,Qt::AlignLeft);
        QStringList lines;
        if(item.record>=0)lines<<tr("Device report #%1").arg(item.record);
        if(item.code>=0)lines<<tr("Daemon error code %1").arg(item.code);
        if(!item.host.isEmpty())lines<<tr("Host  %1").arg(item.host);
        if(!item.repoId.isEmpty())lines<<tr("Library ID  %1").arg(item.repoId);
        if(!item.path.isEmpty())lines<<tr("Path  %1").arg(item.path);
        if (!item.fileId.isEmpty()) lines << tr("Incoming file ID  %1").arg(item.fileId);
        if (!item.recoveryDir.isEmpty()) lines << tr("Preserved copies  %1").arg(QDir::toNativeSeparators(item.recoveryDir));
        if(!item.diagnostic.isEmpty())lines<<item.diagnostic;
        if(lines.isEmpty())lines<<tr("No further diagnostics were supplied.");
        auto *diagnostics=text(lines.join('\n'),"#c6cbd6",13);
        panel->technical = diagnostics;
        panel->reference = diagnostics->text();
        diagnostics->hide();
        hooks_.inspect(item, "probe", panel);
        column->addWidget(diagnostics);
        connect(extra,&QToolButton::toggled,body,[extra,diagnostics,this](bool on){
            extra->setArrowType(on?Qt::DownArrow:Qt::RightArrow);
            diagnostics->setVisible(on);
            if(on) QTimer::singleShot(0,diagnostics,[this,diagnostics]{scroll_->ensureWidgetVisible(diagnostics);});
        });
        body->show();
    }
public:
    explicit Dialog(Hooks hooks):hooks_(std::move(hooks)) {
        setWindowTitle(tr("Sync issues"));
        setObjectName("graphiteIssues");
        auto *main=new QVBoxLayout(this);
        main->setContentsMargins(17,15,17,14);
        main->setSpacing(11);
        auto *title=new QHBoxLayout;
        title->addWidget(text(tr("Sync issues"),"#89e2cc",21,true),1);
        auto *refresh=new QPushButton(tr("Refresh"));
        title->addWidget(refresh);
        main->addLayout(title);
        summary_=text("","#c0c6d1",13);
        main->addWidget(summary_);
        const bool narrow=screen()->availableGeometry().width()<680;
        if(narrow) {
            main->setContentsMargins(12,8,12,9);
            main->setSpacing(6);
            compact_=new QComboBox;
            compact_->setAccessibleName(tr("Select issue"));
            compact_->setObjectName("compactIssuePicker");
            compact_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        }
        auto *panes=new QBoxLayout(narrow?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
        auto *left=new QVBoxLayout;
        filter_=new QLineEdit;
        filter_->setObjectName("issueSearch");
        filter_->setPlaceholderText(tr("Find a file or library"));
        filter_->setClearButtonEnabled(true);
        left->addWidget(filter_);
        list_=new QListWidget;
        list_->setObjectName("issueList");
        list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        if(narrow) {
            list_->hide();
            left->addWidget(compact_);
            connect(compact_,&QComboBox::currentIndexChanged,this,[this](int index){list_->setCurrentRow(index);});
        } else list_->setFixedWidth(232);
        list_->setStyleSheet("QListWidget::item {padding:0;border:0} QListWidget::item:selected {background:#35454c;border-radius:6px}");
        left->addWidget(list_,1);
        panes->addLayout(left);
        scroll_=new QScrollArea;
        scroll_->setFrameShape(QFrame::NoFrame);
        scroll_->setWidgetResizable(true);
        scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll_->setStyleSheet("QScrollArea, QWidget#issueBody {background:#202228;border:0}");
        panes->addWidget(scroll_,1);
        main->addLayout(panes,1);
        auto *bottom=new QHBoxLayout;
        auto *history=new QPushButton(tr("Device error history…"));
        connect(history,&QPushButton::clicked,this,[this]{hooks_.history();});
        bottom->addWidget(history);
        bottom->addStretch();
        auto *close=new QPushButton(tr("Close"));
        connect(close,&QPushButton::clicked,this,&QDialog::close);
        bottom->addWidget(close);
        main->addLayout(bottom);
        connect(refresh,&QPushButton::clicked,this,[this]{reload();});
        connect(filter_,&QLineEdit::textChanged,this,[this]{rebuild();});
        connect(list_,&QListWidget::currentRowChanged,this,[this]{showItem();});
        resize(QSize(790,695).boundedTo(screen()->availableGeometry().size()-QSize(16,48)));
        reload();
    }
    ~Dialog() override { if (scan_) scan_->requestInterruption(); }
    void reload(){
        snapshot_=hooks_.load();
        summary_->setText(snapshot_.note);
        rebuild();
        scanCopies();
    }
};
} // namespace GraphiteIssues
