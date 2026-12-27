#ifndef SEAFILE_DASHBOARD_LAYOUT_H
#define SEAFILE_DASHBOARD_LAYOUT_H
#include <QtWidgets>
#include "dashboard-typography.h"

// Presentation widgets shared by the native dashboard and isolated layout tests.
class DashboardScrollArea : public QScrollArea {
public:
    explicit DashboardScrollArea(QWidget *parent = nullptr) : QScrollArea(parent) {
        setFrameShape(QFrame::NoFrame);
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setStyleSheet("QScrollArea{background:transparent;border:0}");
        viewport()->setAutoFillBackground(false);
        auto *content = new QWidget;
        auto *body = new QVBoxLayout(content);
        body->setContentsMargins(0, 0, 0, 0);
        body->setSpacing(10);
        body->setAlignment(Qt::AlignTop);
        content->setMinimumWidth(0);
        setWidget(content);
        content->setAutoFillBackground(false);
        content->installEventFilter(this);
    }
    QVBoxLayout *bodyLayout() const { return static_cast<QVBoxLayout*>(widget()->layout()); }
    int preferredHeight(int width) const {
        QLayout *body = widget()->layout();
        return body->hasHeightForWidth() ? body->totalHeightForWidth(qMax(1, width)) : body->totalSizeHint().height();
    }
    QSize sizeHint() const override { return QSize(458, preferredHeight(viewport()->width())); }
    QSize minimumSizeHint() const override { return QSize(0, 0); }
protected:
    void resizeEvent(QResizeEvent *event) override { QScrollArea::resizeEvent(event); constrainContent(); }
    bool eventFilter(QObject *object, QEvent *event) override {
        if (object == widget() && event->type() == QEvent::LayoutRequest) {
            widget()->layout()->activate();
            constrainContent();
            updateGeometry();
        }
        return QScrollArea::eventFilter(object, event);
    }
private:
    void constrainContent() {
        const int height = qMax(0, preferredHeight(viewport()->width()));
        if (widget()->minimumHeight() != height) widget()->setMinimumHeight(height);
    }
};

class RecentFilesSection : public QWidget {
public:
    QToolButton *toggle;
    QPushButton *viewAll;
    QLabel *scope;
    QWidget *body;
    QVBoxLayout *bodyLayout;
    explicit RecentFilesSection(QWidget *parent = nullptr) : QWidget(parent) {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(2);
        auto *heading = new QHBoxLayout;
        auto *title = new QLabel(tr("Recent activity"));
        title->setStyleSheet("color:#eeeef1;font-size:13px;font-weight:500;background:transparent");
        scope = new QLabel(tr("Server activity"));
        scope->setFont(dashboardSecondaryFont(scope->font()));
        scope->setMinimumWidth(0);
        scope->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        scope->setStyleSheet("color:#b9bdc9;font-size:11px;background:transparent");
        heading->setSpacing(3);
        heading->addWidget(title);
        viewAll = new QPushButton(tr("View all")); viewAll->setMinimumHeight(23);
        viewAll->setObjectName("viewAllActivity");
        viewAll->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Fixed);
        viewAll->setStyleSheet("QPushButton{color:#89e2cc;background:transparent;font-size:11px;border:1px solid transparent;padding:1px 2px;border-radius:5px}"
                               "QPushButton:hover{background:rgba(255,255,255,18)}"
                               "QPushButton:focus{border-color:#89e2cc}"
                               "QPushButton:disabled{color:#9196a0}");
        toggle = new QToolButton;
        toggle->setCheckable(true); toggle->setChecked(true);
        toggle->setArrowType(Qt::DownArrow); toggle->setFixedSize(22, 23);
        toggle->setObjectName("recentToggle");
        toggle->setFocusPolicy(Qt::StrongFocus);
        toggle->setToolTip(tr("Collapse recent activity")); toggle->setAccessibleName(toggle->toolTip());
        toggle->setStyleSheet("QToolButton{color:#c7d0de;background:transparent;border:1px solid transparent;border-radius:6px}"
                             "QToolButton:hover{background:rgba(162,184,210,48);border-color:#8e9bad}"
                             "QToolButton:pressed{background:rgba(99,122,151,65)}"
                             "QToolButton:focus{border-color:#89e2cc}");
        heading->addWidget(toggle); heading->addWidget(scope, 1); heading->addWidget(viewAll);
        layout->addLayout(heading);
        body = new QWidget;
        bodyLayout = new QVBoxLayout(body);
        bodyLayout->setContentsMargins(0, 0, 0, 0); bodyLayout->setSpacing(8);
        layout->addWidget(body);
        connect(toggle, &QToolButton::toggled, this, [this](bool expanded) {
            body->setVisible(expanded);
            toggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
            toggle->setToolTip(expanded ? tr("Collapse recent activity") : tr("Expand recent activity"));
            toggle->setAccessibleName(toggle->toolTip());
            updateGeometry();
        });
    }
    static QString hint(int rows, bool hasEvents, bool received, const QString& status) {
        if (rows > 0) return {};
        if (!status.isEmpty()) return status;
        if (hasEvents) return tr("No recent files match the current filter. Use View all for server activity.");
        return received ? tr("No individual file entries in the fetched server history.") : tr("Server activity has not been loaded.");
    }
};

class CompactStorageRow : public QWidget {
public:
    QLabel *details, *percentage;
    QProgressBar *bar;
    explicit CompactStorageRow(QWidget *parent = nullptr) : QWidget(parent) {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(5);
        bar = new QProgressBar;
        bar->setRange(0, 1000);
        bar->setTextVisible(false);
        bar->setFixedHeight(8);
        bar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        bar->setAccessibleName(tr("Account storage usage"));
        bar->setStyleSheet("QProgressBar{border:0;border-radius:4px;background:rgba(180,198,220,55)}"
                           "QProgressBar::chunk{border-radius:4px;background:#ed9638}");
        layout->addWidget(bar);
        auto *bottom = new QHBoxLayout;
        bottom->setContentsMargins(0, 0, 0, 0);
        bottom->setSpacing(6);
        auto *title = new QLabel(tr("Account storage"));
        title->setStyleSheet("color:#c4cede;font-size:12px;background:transparent");
        bottom->addWidget(title);
        details = new QLabel;
        details->setMinimumWidth(0);
        details->setWordWrap(false);
        details->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        details->setStyleSheet("color:#afbdd0;font-size:12px;background:transparent");
        bottom->addWidget(details, 1);
        percentage = new QLabel;
        percentage->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        percentage->setMinimumWidth(95);
        percentage->setStyleSheet("color:#c4cede;font-size:12px;font-weight:600;background:transparent");
        bottom->addWidget(percentage, 0);
        layout->addLayout(bottom);
    }
};
#endif
