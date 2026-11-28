// SEAFILE_HEIGHT_RESTORE_25_V2
// SEAFILE_MANUAL_CAPACITY_V1: dashboard-only manual quota fallback
#include <QCryptographicHash>
#include <QEvent>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSettings>
#include <QCursor>
#include <cmath>
#include <limits>
// Approved glass-prototype/main.cpp visual primitives, integrated with Seafile.
// No daemon, authentication or synchronization implementation lives in this view.
#include "glass-main-view.h"
#include "cloud-folder.h"
#include "server-activity-view.h"
#include "dashboard-layout.h"
#include "sync-paths.h"
#include <QtWidgets>
#include <QIconEngine>
#include <cmath>
#include <functional>
#include "account-mgr.h"
#include "account-info-service.h"
#include "account-storage.h"
#include "avatar-service.h"
#include "daemon-mgr.h"
#include "repo-service.h"
#include "rpc/rpc-client.h"
#include "seafile-applet.h"
#include "connection-state.h"
#include "settings-mgr.h"
#include "account-view.h"
#include "cloud-view.h"
#include "repo-item.h"
#include "repo-tree-model.h"
#include "repos-tab.h"
#include "selective-sync-dialog.h"
#include "tray-icon.h"
#include "api/api-error.h"
#include "utils/utils.h"

#ifdef Q_OS_WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#endif

namespace {
const char kGlassBuildId[] = "Glass P1 / 2026.11.14.1";
#ifdef Q_OS_WIN32
// Native material policy adapted from Trace; rollback follows PastX.
// Tint is painted independently, as in Copy Manager. No global window opacity.
static QString material(HWND w, bool enabled) {
    struct Accent { int state; DWORD flags,color,animation; };
    struct Data { int attribute; void* data; SIZE_T size; };
    using Setter=BOOL(WINAPI*)(HWND,Data*);
    auto set=reinterpret_cast<Setter>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetWindowCompositionAttribute"));
    auto reset=[&]{ DWORD none=1; DwmSetWindowAttribute(w,38,&none,sizeof(none));
        if(set){Accent a{};Data d{19,&a,sizeof(a)};set(w,&d);} MARGINS m{};DwmExtendFrameIntoClientArea(w,&m);};
    reset();
    HIGHCONTRASTW hc{sizeof(hc)};BOOL policyRead=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0);
    DWORD transparency=1,size=sizeof(transparency);RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"EnableTransparency",RRF_RT_REG_DWORD,nullptr,&transparency,&size);
    BOOL composition=FALSE;HRESULT compositionResult=DwmIsCompositionEnabled(&composition);
    if(!enabled || !policyRead || FAILED(compositionResult) || !composition || !transparency || (hc.dwFlags&HCF_HIGHCONTRASTON) || GetSystemMetrics(SM_REMOTESESSION)) return "Opaque fallback";
    MARGINS m{-1,-1,-1,-1};
    if(FAILED(DwmExtendFrameIntoClientArea(w,&m))) {reset();return "Opaque fallback";}
    // Exact GlassLab Mode 3 policy: Accent=3, flags=0, GradientColor=0.
    if(set){Accent a{3,0,0,0};Data d{19,&a,sizeof(a)};if(set(w,&d))return "Native blur · GlassLab Mode 3";}
    // Remove a possibly partial accent request before Desktop Acrylic fallback.
    reset();
    if(FAILED(DwmExtendFrameIntoClientArea(w,&m))) {reset();return "Opaque fallback";}
    DWORD acrylic=3;
    if(SUCCEEDED(DwmSetWindowAttribute(w,38,&acrylic,sizeof(acrylic)))) return "Desktop Acrylic fallback";
    reset();return "Opaque fallback";
}

#endif

// Paint vector paths at the destination's DPI, including fractional scaling.
// All dashboard glyphs share a 24-unit grid and a 1.5-unit rounded stroke.
class DashboardIconEngine : public QIconEngine {
public:
    DashboardIconEngine(const QString& name, const QColor& color)
        : name_(name), color_(color) {}
    QIconEngine *clone() const override { return new DashboardIconEngine(*this); }
    void paint(QPainter *p, const QRect& rect, QIcon::Mode mode, QIcon::State) override
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const qreal side = qMin(rect.width(), rect.height());
        p->translate(rect.x() + (rect.width() - side) / 2., rect.y() + (rect.height() - side) / 2.);
        p->scale(side / 24., side / 24.);
        p->setPen(QPen(mode == QIcon::Disabled ? QColor("#737d8c") : color_,
                       1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(Qt::NoBrush);
        if (name_ == "folder") {
            QPainterPath path;
            path.moveTo(3, 8); path.lineTo(3, 6); path.quadTo(3, 4, 5, 4);
            path.lineTo(9, 4); path.lineTo(12, 7); path.lineTo(19, 7);
            path.quadTo(21, 7, 21, 9); path.lineTo(21, 18);
            path.quadTo(21, 20, 19, 20); path.lineTo(5, 20);
            path.quadTo(3, 20, 3, 18); path.closeSubpath(); p->drawPath(path);
            p->drawLine(QPointF(3, 9), QPointF(21, 9));
        } else if (name_ == "layers") {
            p->drawPolygon(QPolygonF{{3,8},{12,3},{21,8},{12,13}});
            p->drawPolyline(QPolygonF{{3,12},{12,17},{21,12}});
            p->drawPolyline(QPolygonF{{3,16},{12,21},{21,16}});
        } else if (name_ == "refresh") {
            p->drawArc(QRectF(4,4,16,16), 30*16, 285*16);
            // Arrowhead meets the arc tangentially at its upper-right endpoint.
            p->drawPolyline(QPolygonF{{15,7},{19,8},{20,4}});
        } else if (name_ == "settings") {
            QPainterPath gear;
            for (int i = 0; i < 48; ++i) {
                const qreal angle = i * 3.141592653589793 / 24.;
                const qreal radius = (i % 6 == 0 || i % 6 == 5) ? 8. : 10.;
                const QPointF pt(12 + radius * std::cos(angle), 12 + radius * std::sin(angle));
                if (i == 0) gear.moveTo(pt); else gear.lineTo(pt);
            }
            gear.closeSubpath(); p->drawPath(gear); p->drawEllipse(QPointF(12,12),3,3);
        } else if (name_ == "pause") {
            p->drawRoundedRect(QRectF(6,5,3,14),1,1);
            p->drawRoundedRect(QRectF(15,5,3,14),1,1);
        } else if (name_ == "play") p->drawPolygon(QPolygonF{{8,5},{19,12},{8,19}});
        else if (name_ == "up" || name_ == "down") {
            if (name_ == "down") { p->translate(24,24); p->rotate(180); }
            p->drawLine(QPointF(12,20),QPointF(12,4));
            p->drawPolyline(QPolygonF{{6,10},{12,4},{18,10}});
        } else if (name_ == "clock") {
            p->drawEllipse(QRectF(3,3,18,18));
            p->drawPolyline(QPolygonF{{12,7},{12,12},{16,15}});
        } else if (name_ == "check") p->drawPolyline(QPolygonF{{4,12},{10,18},{20,6}});
        else if (name_ == "warning") {
            p->drawPolygon(QPolygonF{{12,3},{22,21},{2,21}});
            p->drawLine(QPointF(12,9), QPointF(12,14));
            p->drawPoint(QPointF(12,17));
        }
        else if (name_ == "plus") {
            p->drawLine(QPointF(5,12),QPointF(19,12));
            p->drawLine(QPointF(12,5),QPointF(12,19));
        } else if (name_ == "manage") {
            for (int y : {6,12,18}) {
                p->drawLine(QPointF(3,y),QPointF(21,y));
                p->setBrush(QColor("#252e3a"));
                p->drawRoundedRect(QRectF(y == 12 ? 14 : 6,y-2,4,4),1,1);
                p->setBrush(Qt::NoBrush);
            }
        } else if (name_ == "more") {
            p->setPen(Qt::NoPen);
            p->setBrush(mode == QIcon::Disabled ? QColor("#737d8c") : color_);
            for (int x : {5, 12, 19})
                p->drawEllipse(QPointF(x, 12), 1.8, 1.8);
        } else {
            QPainterPath file;
            file.moveTo(14,3); file.lineTo(6,3); file.lineTo(6,21);
            file.lineTo(19,21); file.lineTo(19,8); file.closeSubpath();
            p->drawPath(file); p->drawPolyline(QPolygonF{{14,3},{14,8},{19,8}});
            p->drawLine(QPointF(9,12),QPointF(16,12));
            p->drawLine(QPointF(9,16),QPointF(16,16));
        }
        p->restore();
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap pm(size); pm.fill(Qt::transparent);
        QPainter painter(&pm); paint(&painter, QRect(QPoint(), size), mode, state);
        return pm;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override
    {
        QPixmap pm = pixmap(QSize(qCeil(size.width() * scale), qCeil(size.height() * scale)), mode, state);
        pm.setDevicePixelRatio(scale);
        return pm;
    }
#endif
private:
    QString name_;
    QColor color_;
};

QIcon glyph(const QString& name, const QColor& color = QColor("#ff9b32"))
{
    return QIcon(new DashboardIconEngine(name, color));
}

class IconWidget : public QWidget {
public:
    IconWidget(const QString& name, int size, const QColor& color = QColor("#ff9b32"))
        : icon_(glyph(name, color)) { setFixedSize(size, size); }
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        icon_.paint(&painter, rect(), Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
    }
private:
    QIcon icon_;
};

QString dashboardFontFamily()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QStringList families = QFontDatabase::families();
#else
    const QStringList families = QFontDatabase().families();
#endif
    for (const QString& family : {QStringLiteral("Segoe UI Variable Text"),
                                  QStringLiteral("Segoe UI Variable"), QStringLiteral("Segoe UI")})
        if (families.contains(family, Qt::CaseInsensitive)) return family;
    return QApplication::font().family();
}
// Logical-pixel hit targets and geometric glyphs stay independent of font DPI.
class CaptionButton:public QAbstractButton {
    int kind;
public:
    CaptionButton(int k,QWidget* owner):QAbstractButton(owner),kind(k){setFixedSize(46,32);setFocusPolicy(Qt::StrongFocus);sync();}
    void sync(){setToolTip(kind==0?"Minimize":kind==2?"Close":window()->isMaximized()?"Restore":"Maximize");setAccessibleName(toolTip());update();}
protected:
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    void enterEvent(QEnterEvent*e)override{QAbstractButton::enterEvent(e);update();}
#else
    void enterEvent(QEvent*e)override{QAbstractButton::enterEvent(e);update();}
#endif
    void leaveEvent(QEvent*e)override{QAbstractButton::leaveEvent(e);update();}
    void paintEvent(QPaintEvent*)override{QPainter p(this);if(underMouse()||isDown())p.fillRect(rect(),kind==2?QColor(isDown()?"#a82118":"#c42b1c"):QColor(255,255,255,isDown()?20:35));p.translate(width()/2.,height()/2.);p.setPen(QPen(QColor("#e8edf5"),1));if(kind==0)p.drawLine(QPointF(-5,0),QPointF(5,0));else if(kind==2){p.drawLine(QPointF(-5,-5),QPointF(5,5));p.drawLine(QPointF(5,-5),QPointF(-5,5));}else if(window()->isMaximized()){p.drawPolyline(QPolygonF{{-3,-4},{5,-4},{5,4},{3,4}});p.drawRect(QRectF(-5,-2,8,8));}else p.drawRect(QRectF(-5,-5,10,10));if(hasFocus()){p.setPen(QPen(QColor("#9facc0"),1,Qt::DotLine));p.drawRect(QRectF(-20,-13,40,26));}}
};
class Panel : public QWidget {
public:
    enum Surface { Header, Library, Recent, Transfer };
    explicit Panel(Surface surface) : surface_(surface)
    {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    }
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF bounds = QRectF(rect()).adjusted(.625, .625, -.625, -.625);
        QLinearGradient shade(bounds.topLeft(), bounds.bottomRight());
        // Translucent tonal surfaces leave the approved native material visible.
        if (surface_ == Header) {
            shade.setColorAt(0, QColor(112, 133, 158, 82));
            shade.setColorAt(1, QColor(75, 96, 121, 58));
        } else if (surface_ == Library) {
            shade.setColorAt(0, QColor(76, 89, 108, 88));
            shade.setColorAt(1, QColor(49, 61, 79, 72));
        } else if (surface_ == Transfer) {
            shade.setColorAt(0, QColor(9, 17, 29, 88));
            shade.setColorAt(1, QColor(30, 44, 62, 66));
        } else {
            shade.setColorAt(0, QColor(64, 75, 93, 72));
            shade.setColorAt(1, QColor(39, 49, 65, 56));
        }
        QPen border(QColor(196, 211, 230, 76), 1.25);
        p.setPen(border);
        p.setBrush(shade);
        p.drawRoundedRect(bounds, 16, 16);
    }
private:
    Surface surface_;
};

// Keep full live values in QLabel's text/accessibility data. Narrow columns use
// a smaller font instead of clipping transfer units or forcing a wider window.
class MetricValueLabel : public QLabel {
public:
    MetricValueLabel() : QLabel(QString::fromUtf8("—"))
    {
        setTextFormat(Qt::PlainText);
        setAlignment(Qt::AlignCenter);
        setMinimumWidth(0);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setStyleSheet("color:#f5f5f7;font-size:22px;font-weight:600;background:transparent");
    }
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        QFont fitted = font();
        int pixels = fitted.pixelSize();
        while (pixels > 14 && QFontMetrics(fitted).horizontalAdvance(text()) > contentsRect().width())
            fitted.setPixelSize(--pixels);
        p.setFont(fitted);
        style()->drawItemText(&p, contentsRect(), alignment(), palette(), isEnabled(), text(), QPalette::WindowText);
    }
};
static QLabel* label(QString text,int size=14,QString color="#f2f3f6",bool bold=false){auto*l=new QLabel(text);l->setTextFormat(Qt::PlainText);l->setStyleSheet(QString("color:%1;font-size:%2px;font-weight:%3;background:transparent").arg(color).arg(size).arg(bold?600:400));return l;}

QPushButton* button(const QString& text, const QString& icon)
{
    auto *b = new QPushButton(text);
    if (!icon.isEmpty()) b->setIcon(glyph(icon));
    b->setIconSize(QSize(20, 20));
    b->setCursor(Qt::PointingHandCursor);
    b->setMinimumHeight(38);
    b->setFocusPolicy(Qt::StrongFocus);
    return b;
}

// Long real account/library strings must not force the approved window wider.
QLabel* boundedLabel(int size, const QString& color, bool bold = false)
{
    auto *l = label(QString(), size, color, bold);
    l->setMinimumWidth(0);
    l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    return l;
}

void setDetail(QLabel *l, const QString& text)
{
    l->setText(text);
    l->setToolTip(text);
}

QString droppedFolder(const QMimeData *mime)
{
    if (!mime->hasUrls() || mime->urls().size() != 1) return QString();
    const QUrl url = mime->urls().front();
    if (!url.isLocalFile()) return QString();
    const QString path = url.toLocalFile();
    return QFileInfo(path).isDir() ? path : QString();
}
}

QSize GlassMainView::sizeHint() const
{
    if (!layout() || !body_scroll_) return QSize(510, 480);
    const int width = qMax(510, layout()->totalMinimumSize().width());
    const QMargins margins = layout()->contentsMargins();
    const int contentWidth = qMax(1, (isVisible() ? this->width() : width) - margins.left() - margins.right());
    const int height = margins.top() + margins.bottom() + layout()->spacing() +
        layout()->itemAt(0)->widget()->sizeHint().height() + body_scroll_->preferredHeight(contentWidth);
    return QSize(width, qMax(475, height));
}

bool GlassMainView::event(QEvent *event)
{
    const bool handled = QWidget::event(event);
    if (event->type() == QEvent::LayoutRequest && body_scroll_) {
        const int height = sizeHint().height();
        // Fit newly loaded dashboard content without changing its visual layout.
        // Scroll only when the available screen height is insufficient.
        QWidget *host = window();
        QScreen *targetScreen = host->screen();

        if (targetScreen && host->isVisible() &&
            !host->isMaximized() && !host->isMinimized() &&
            !host->isFullScreen()) {

            const QRect work = targetScreen->availableGeometry();
            const int targetHeight =
                qMin(work.height(), qMax(host->minimumHeight(), height));

            const bool needsGrowth = targetHeight > host->height();
            const bool explicitFit = fit_after_toggle_;

            if ((needsGrowth || explicitFit) &&
                targetHeight != host->height()) {

                host->resize(host->width(), targetHeight);
                host->move(host->x(), qBound(
                    work.top(),
                    host->y(),
                    qMax(work.top(), work.bottom() - host->height() + 1)));
            }
        }
        fit_after_toggle_ = false;
        preferred_height_ = height;
    }
    return handled;
}

GlassMainView::GlassMainView(CloudView *cloud, QWidget *parent)
    : QWidget(parent), cloud_(cloud), model_(cloud->reposTab()->libraryModel())
{
    setObjectName("glassDashboard");
    const QString font_family = dashboardFontFamily();
    setFont(QFont(font_family, 10));
    setAutoFillBackground(false);
    setAcceptDrops(true);
    setMinimumSize(460, 475);
    // Styles are local to this view. Existing settings and operation dialogs
    // remain children of the original controllers, outside this style subtree.
    setStyleSheet(QString(
        "QWidget#glassDashboard, QWidget#glassDashboard QWidget{font-family:'%1'}"
        "QPushButton{color:#edf1f7;background:rgba(146,167,194,30);font-size:13px;font-weight:500;"
        "border:1px solid rgba(205,220,239,65);border-radius:9px;padding:0px 14px}"
        "QPushButton:hover:enabled{background:rgba(162,184,210,48);border-color:rgba(220,233,250,110)}"
        "QPushButton:pressed:enabled{background:rgba(99,122,151,65);border-color:#c6a17a}"
        "QPushButton:focus{border-color:#ff9b32}"
        "QPushButton:disabled{color:#788392;background:rgba(255,255,255,4);border-color:rgba(255,255,255,15)}"
        "QPushButton[compact=\"true\"]{padding:0px}"
        "QPushButton[primary=\"true\"]{background:#bf651b;color:#fff5eb;border-color:#ed9b4c}"
        "QPushButton[primary=\"true\"]:hover:enabled{background:#d77924;border-color:#ffbb76}"
        "QPushButton[primary=\"true\"]:pressed:enabled{background:#a75415;border-color:#ffc58b}"
        "QPushButton[primary=\"true\"]:focus{border-color:#ffe0bd}"
        "QPushButton[primary=\"true\"]:disabled{background:#4b3829;color:#968a7e;border-color:#65503e}"
        "QToolTip{color:#eef1f6;background:#202633;border:1px solid #596475;padding:6px}"
        "QComboBox{color:#e2e9f3;background:rgba(146,167,194,30);font-size:13px;"
        "border:1px solid rgba(205,220,239,65);border-radius:8px;padding:4px 10px;min-height:24px}"
        "QComboBox:hover{border-color:#8e9bad}QComboBox:focus{border-color:#ff9b32}"
        "QComboBox:disabled{color:#788392;background:rgba(255,255,255,4);border-color:rgba(255,255,255,15)}"
        "QComboBox QAbstractItemView{color:#eee;background:#222b39;selection-background-color:#465369}").arg(font_family));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(10);
    auto *header = new Panel(Panel::Header);
    auto *header_layout = new QVBoxLayout(header);
    header_layout->setContentsMargins(12, 8, 12, 12);
    header_layout->setSpacing(10);
    auto *title = new QHBoxLayout;
    auto *logo = new QLabel;
    logo->setPixmap(QIcon(":/images/seafile.png").pixmap(32, 32));
    title->addWidget(logo);
    title->addWidget(label(getBrand(), 20, "#f2f3f6", true));
    title->addStretch();
    auto *captions = new QHBoxLayout;
    captions->setSpacing(0);
    captions->setContentsMargins(0, 0, 0, 0);
    for (int k = 0; k < 3; ++k) {
        auto *b = new CaptionButton(k, this);
        captions->addWidget(b);
        connect(b, &QAbstractButton::clicked, this, [this, k] {
            if (k == 0) window()->showMinimized();
            else if (k == 2) window()->close(); // MainWindow retains close-to-tray.
            else if (window()->isMaximized()) window()->showNormal();
            else window()->showMaximized();
        });
    }
    title->addLayout(captions);
    header_layout->addLayout(title);

    auto *account = new QHBoxLayout;
    account->setSpacing(8);
    avatar_ = new QToolButton;
    avatar_->setFixedSize(62, 62);
    avatar_->setIconSize(QSize(56, 56));
    avatar_->setToolTip(tr("Accounts"));
    avatar_->setAccessibleName(tr("Accounts"));
    avatar_->setCursor(Qt::PointingHandCursor);
    avatar_->setStyleSheet("QToolButton{background:#10141b;border:1px solid #69717e;"
                          "border-radius:31px;padding:2px}QToolButton:hover{border-color:#b3bfce}"
                          "QToolButton:pressed{background:#303947}QToolButton:focus{border-color:#ff9b32}"
                          "QToolButton::menu-indicator{image:none}");
    // Share the original menu, including account switching, login and settings.
    avatar_->setMenu(cloud_->accountView()->mAccountBtn->menu());
    avatar_->setPopupMode(QToolButton::InstantPopup);
    account->addWidget(avatar_);
    auto *identity = new QVBoxLayout;
    identity->setSpacing(3);
    identity_ = boundedLabel(21, "#f5f5f7", true);
    server_ = boundedLabel(13, "#c2cede");
    connection_ = boundedLabel(12, "#b8c5d7");
    for (auto *l : {identity_, server_, connection_}) identity->addWidget(l);
    account->addLayout(identity, 1);
    auto *settings = button(QString(), "settings");
    settings->setToolTip(tr("Settings and glass appearance"));
    settings->setAccessibleName(settings->toolTip());
    pause_ = button(QString(), "pause");
    refresh_ = button(QString(), "refresh");
    refresh_->setToolTip(tr("Refresh libraries"));
    refresh_->setAccessibleName(refresh_->toolTip());
    for (auto *b : {settings, pause_, refresh_}) {
        b->setFixedSize(38, 38);
        b->setProperty("compact", true);
        account->addWidget(b);
    }
    settings->setIcon(glyph("settings", QColor("#c7d0de")));
    refresh_->setIcon(glyph("refresh", QColor("#c7d0de")));
    header_layout->addLayout(account);
    root->addWidget(header);
    body_scroll_ = new DashboardScrollArea;
    root->addWidget(body_scroll_, 1);
    auto *body = body_scroll_->bodyLayout();

    auto *library = new Panel(Panel::Library);
    auto *ll = new QVBoxLayout(library);
    ll->setContentsMargins(1, 1, 1, 1);
    ll->setSpacing(0);
    auto *library_info = new QWidget;
    auto *info_layout = new QVBoxLayout(library_info);
    info_layout->setContentsMargins(12, 12, 12, 12);
    info_layout->setSpacing(8);
    auto *heading = new QHBoxLayout;
    auto *layers = new IconWidget("layers", 24);
    heading->addWidget(layers);
    heading->addWidget(label(tr("Libraries"), 16, "#dce5f2", true));
    heading->addStretch();
    errors_ = button(QString(), "warning");
    errors_->setFixedSize(32, 32);
    errors_->setProperty("compact", true);
    errors_->setIcon(glyph("warning", QColor("#a9bad0")));
    errors_->setToolTip(tr("File synchronization errors"));
    errors_->setAccessibleName(errors_->toolTip());
    heading->addWidget(errors_);
    // SEAFILE_WARNING_VISIBILITY_V1: hidden until a real sync error exists.
    errors_->hide();
    connect(errors_, &QPushButton::clicked, seafApplet->trayIcon(), &SeafileTrayIcon::showSyncErrorsDialog);
    libraries_ = new QComboBox;
    libraries_->setFixedWidth(160);
    libraries_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    libraries_->setMinimumContentsLength(8);
    libraries_->setAccessibleName(tr("Selected library"));
    libraries_->setPlaceholderText(tr("No libraries available"));
    heading->addWidget(libraries_);
    info_layout->addLayout(heading);
    auto *lr = new QHBoxLayout;
    lr->setSpacing(10);
    auto *folder = new IconWidget("folder", 26, QColor("#e8b783"));
    lr->addWidget(folder);
    library_name_ = boundedLabel(22, "#ffffff", true);
    lr->addWidget(library_name_, 1);
    library_size_ = label(QString::fromUtf8("—"), 14, "#c3cedf", true);
    library_size_->setAccessibleName(tr("Library size"));
    library_size_->setToolTip(tr("Server-reported total size of the selected library"));
    library_size_->setFixedWidth(132);
    library_size_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    lr->addWidget(library_size_);
    library_status_ = label(QString(), 13, "#c6d1e1");
    library_status_->setFixedWidth(160);
    library_status_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    library_status_->setAlignment(Qt::AlignCenter);
    manage_ = button(tr("Manage"), "manage");
    manage_->setIcon(glyph("manage", QColor("#c7d0de")));
    manage_->setMinimumHeight(32);
    manage_->setIconSize(QSize(16, 16));
    manage_->setFixedWidth(123);
    manage_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    library_actions_ = button(QString(), "more");
    library_actions_->setIcon(glyph("more", QColor("#c7d0de")));
    library_actions_->setIconSize(QSize(16, 16));
    library_actions_->setFixedSize(32, 32);
    library_actions_->setProperty("compact", true);
    library_actions_->setToolTip(tr("More library actions"));
    library_actions_->setAccessibleName(library_actions_->toolTip());
    auto *library_actions_layout = new QHBoxLayout;
    library_actions_layout->setSpacing(5);
    library_actions_layout->addWidget(manage_);
    library_actions_layout->addWidget(library_actions_);
    // A shared grid column keeps the action and passive status equally wide.
    auto *detail_grid = new QGridLayout;
    detail_grid->setContentsMargins(0, 0, 0, 0);
    detail_grid->setHorizontalSpacing(10);
    detail_grid->setVerticalSpacing(8);
    detail_grid->setColumnStretch(0, 1);
    detail_grid->setColumnStretch(1, 0);
    detail_grid->addLayout(lr, 0, 0);
    detail_grid->addLayout(library_actions_layout, 0, 1);
    library_details_ = boundedLabel(14, "#c3cedf");
    detail_grid->addWidget(library_details_, 1, 0);
    detail_grid->addWidget(library_status_, 1, 1);
    info_layout->addLayout(detail_grid);
    library_path_ = boundedLabel(12, "#afbdd0");
    library_path_->setAccessibleName(tr("Local synchronization path"));
    library_path_->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    library_path_->setOpenExternalLinks(false);
    library_path_->hide();
    info_layout->addWidget(library_path_);
    connect(library_path_, &QLabel::linkActivated, this, [this] {
        const QString path = selectedLocalFolder();
        if (!path.isEmpty())
            openUrl(QUrl::fromLocalFile(path));
    });
    last_sync_ = boundedLabel(12, "#afbdd0");
    info_layout->addWidget(last_sync_);
    auto *storage = new CompactStorageRow;
    storage_details_ = storage->details;
    storage_percentage_ = storage->percentage;
    storage_percentage_->installEventFilter(this);
    storage_bar_ = storage->bar;
    info_layout->addWidget(storage);
    ll->addWidget(library_info);

    auto *stats = new QWidget;
    auto *sl = new QHBoxLayout(stats);
    sl->setContentsMargins(12, 0, 12, 12);
    sl->setSpacing(10);
    const QStringList names{tr("Upload"), tr("Download")};
    const QStringList icons{"up", "down"};
    for (int i = 0; i < 2; ++i) {
        auto *card = new Panel(Panel::Transfer);
        auto *v = new QVBoxLayout(card);
        v->setContentsMargins(10, 10, 10, 10);
        v->setSpacing(6);
        auto *caption_row = new QHBoxLayout;
        auto *ic = new IconWidget(icons[i], 20);
        caption_row->addWidget(ic);
        caption_row->addWidget(label(names[i], 13, "#c4cede"));
        caption_row->addStretch();
        v->addLayout(caption_row);
        auto *value = new MetricValueLabel;
        if (i == 0) upload_ = value;
        else download_ = value;
        v->addWidget(value);
        sl->addWidget(card, 1);
    }
    upload_->setToolTip(tr("Current daemon upload rate, across all accounts"));
    download_->setToolTip(tr("Current daemon download rate, across all accounts"));
    ll->addWidget(stats);
    body->addWidget(library);

    auto *files = new Panel(Panel::Recent);
    auto *fl = new QVBoxLayout(files);
    fl->setContentsMargins(12, 10, 12, 12);
    fl->setSpacing(10);
    activity_ = new ServerActivityView(files);
    fl->addWidget(activity_);
    body->addWidget(files);
    connect(activity_->collapseButton(), &QToolButton::toggled, this, [this] {
        fit_after_toggle_ = preferred_height_ > 0 && window()->height() == preferred_height_;
        updateGeometry();
    });
    auto *actions = new QHBoxLayout;
    actions->setSpacing(10);
    open_ = button(tr("Open folder"), "folder");
    sync_ = button(tr("Create library"), "folder");
    sync_->setProperty("primary", true);
    sync_->setIcon(glyph("folder", QColor("#fff2e5")));
    sync_->setToolTip(tr("Create a server library from a local folder"));
    actions->addWidget(open_);
    actions->addWidget(sync_);
    body->addLayout(actions);
    auto *drop = new QWidget;
    drop->setObjectName("folderDropTarget");
    drop->setMinimumHeight(42);
    drop->setAttribute(Qt::WA_StyledBackground);
    drop->setStyleSheet("QWidget#folderDropTarget{border:1px dashed #657183;border-radius:10px;background:transparent}");
    auto *drop_layout = new QHBoxLayout(drop);
    drop_layout->setContentsMargins(14, 8, 14, 8);
    drop_layout->setSpacing(8);
    drop_layout->addStretch();
    drop_layout->addWidget(new IconWidget("plus", 18, QColor("#b6c0d0")));
    drop_layout->addWidget(label(tr("Drop a local folder here to create a library"), 13, "#b6c0d0"));
    drop_layout->addStretch();
    body->addWidget(drop);
    notice_ = label(QString(), 11, "#c6ad8e");
    notice_->setWordWrap(true);
    body->addWidget(notice_);
    material_label_ = label(tr("Version %1 (digART Edition)").arg(STRINGIZE(SEAFILE_CLIENT_VERSION)), 10, "#9cabc0");
    body->addWidget(material_label_);

    rates_timer_ = new QTimer(this);
    rates_timer_->setInterval(1000);
    connect(rates_timer_, &QTimer::timeout, this, &GlassMainView::updateRates);
    model_update_timer_ = new QTimer(this);
    model_update_timer_->setSingleShot(true);
    connect(model_update_timer_, &QTimer::timeout, this, &GlassMainView::updateLibraries);
    connect(model_, &QAbstractItemModel::dataChanged, this, [this] { queueLibraryUpdate(); });
    connect(model_, &QAbstractItemModel::modelReset, this, [this] { queueLibraryUpdate(); });
    connect(model_, &QAbstractItemModel::rowsInserted, this, [this] { queueLibraryUpdate(); });
    connect(model_, &QAbstractItemModel::rowsRemoved, this, [this] { queueLibraryUpdate(); });
    connect(libraries_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        if (libraries_->currentIndex() >= 0) selected_library_id_ = libraries_->currentData().toString();
        queueLibraryUpdate();
    });
    auto *accounts = seafApplet->accountManager();
    connect(accounts, &AccountManager::beforeAccountSwitched, this, &GlassMainView::resetLibraries);
    connect(accounts, &AccountManager::accountsChanged, this, [this] { resetLibraries(); updateAccount(); });
    connect(accounts, &AccountManager::accountInfoUpdated, this, [this] { updateAccount(); });
    connect(AvatarService::instance(), &AvatarService::avatarUpdated, this, [this] { updateAccount(); });
    connect(ConnectionState::instance(), &ConnectionState::changed,
            this, &GlassMainView::updateConnection);
    connect(AccountInfoService::instance(), &AccountInfoService::storageChanged,
            this, &GlassMainView::updateStorage);
    connect(seafApplet->settingsManager(), &SettingsManager::autoSyncChanged,
            this, [this] { updatePauseButton(); queueLibraryUpdate(); });
    connect(RepoService::instance(), &RepoService::refreshSuccess, this, [this] {
        libraries_ready_ = seafApplet->accountManager()->currentAccount().isValid();
        cached_libraries_ = false;
        notice_->clear();
        queueLibraryUpdate();
    });
    connect(RepoService::instance(), &RepoService::refreshFailed, this, [this](const ApiError&) {
        cached_libraries_ = libraries_ready_;
        notice_->setText(libraries_ready_ ? tr("Refresh failed; showing the last library snapshot.")
                                        : tr("Could not load libraries. Use Refresh to retry."));
        queueLibraryUpdate();
    });
    connect(seafApplet->daemonManager(), &DaemonManager::daemonDead, this, [this] {
        daemon_available_ = false; updateAccount(); updateRates(); queueLibraryUpdate();
    });
    connect(seafApplet->daemonManager(), &DaemonManager::daemonRestarted, this, [this] {
        daemon_available_ = true; updateAccount(); updateRates(); queueLibraryUpdate();
    });
    connect(settings, &QPushButton::clicked, this, &GlassMainView::showSettingsMenu);
    connect(refresh_, &QPushButton::clicked, this, [this] {
        notice_->setText(tr("Refreshing libraries..."));
        cloud_->reposTab()->refresh();
        AccountInfoService::instance()->refresh();
        activity_->refresh(true);
    });
    connect(pause_, &QPushButton::clicked, this, [this] {
        const bool previous = seafApplet->settingsManager()->autoSync();
        seafApplet->settingsManager()->setAutoSync(!previous);
        if (seafApplet->settingsManager()->autoSync() == previous)
            notice_->setText(tr("Could not change automatic sync. Check the daemon status."));
        updatePauseButton();
        queueLibraryUpdate();
    });
    connect(manage_, &QPushButton::clicked, this, [this] {
        if (!daemon_available_) return;
        const Account account = seafApplet->accountManager()->currentAccount();
        const auto *item = selectedLibrary();
        const ServerRepo repo = item ? item->repo() : ServerRepo();
        showSyncManager(account, window(), item ? &repo : nullptr);
        queueLibraryUpdate();
    });
    connect(library_actions_, &QPushButton::clicked, this, [this] {
        if (!selectedLibrary()) return;
        if (!cloud_->reposTab()->showLibraryMenu(libraries_->currentData().toString(),
                library_actions_->mapToGlobal(QPoint(0, library_actions_->height()))))
            notice_->setText(tr("Library information changed. Refresh and try again."));
    });
    connect(open_, &QPushButton::clicked, this, [this] {
        const QString path = selectedLocalFolder();
        if (!path.isEmpty())
            openUrl(QUrl::fromLocalFile(path));
    });
    connect(sync_, &QPushButton::clicked, cloud_, &CloudView::chooseFolderToSync);
    resetLibraries();
    updateAccount();
    updatePauseButton();
}

void GlassMainView::resetLibraries()
{
    selected_library_id_.clear();
    libraries_ready_ = false;
    cached_libraries_ = false;
    library_indexes_.clear();
    {
        const QSignalBlocker blocker(libraries_);
        libraries_->clear();
    }
    notice_->setText(tr("Waiting for library information..."));
    updateLibraries();
}

void GlassMainView::queueLibraryUpdate()
{
    if (isVisible() && !model_update_timer_->isActive()) model_update_timer_->start(0);
}

const RepoItem* GlassMainView::selectedLibrary() const
{
    if (!model_ || !libraries_ready_ || !seafApplet->accountManager()->currentAccount().isValid()) return nullptr;
    const QPersistentModelIndex index = library_indexes_.value(libraries_->currentData().toString());
    QStandardItem *item = index.isValid() ? model_->itemFromIndex(index) : nullptr;
    return item && item->type() == REPO_ITEM_TYPE ? static_cast<RepoItem*>(item) : nullptr;
}

QString GlassMainView::configuredLocalFolder() const
{
    const RepoItem *item = selectedLibrary();
    if (!item)
        return {};
    const LocalRepo& local = item->localRepo();
    if (local.isValid())
        return local.worktree;

    const auto& clone = item->cloneTask();
    if (clone.isValid() && clone.isDisplayable())
        return clone.worktree;

    const QString root = RepoService::instance()->selectiveSyncRoot(
        seafApplet->accountManager()->currentAccount(), item->repo().id);

    if (root.isEmpty() || !model_)
        return {};

    // A remembered root is only a dashboard destination while
    // a corresponding local repository or clone task exists.
    std::function<bool(QStandardItem*)> hasActiveChild =
        [&](QStandardItem* node) -> bool {
            if (node->type() == REPO_ITEM_TYPE) {
                const auto* child = static_cast<RepoItem*>(node);

                if (child->repo().isSubfolder() &&
                    child->repo().parent_repo_id == item->repo().id) {
                    const auto& childLocal = child->localRepo();
                    const auto& task = child->cloneTask();

                    const QString path = childLocal.isValid()
                        ? childLocal.worktree
                        : task.isValid() && task.isDisplayable()
                            ? task.worktree : QString();

                    if (!path.isEmpty() &&
                        SyncPaths::contains(
                            QDir::fromNativeSeparators(root),
                            QDir::fromNativeSeparators(path)))
                        return true;
                }
            }

            for (int row = 0; row < node->rowCount(); ++row)
                if (hasActiveChild(node->child(row)))
                    return true;

            return false;
        };

    return hasActiveChild(model_->invisibleRootItem())
        ? root : QString();
}

QString GlassMainView::selectedLocalFolder() const
{
    const RepoItem* item = selectedLibrary();
    if (!item || (item->localRepo().isValid() && item->localRepo().worktree_invalid))
        return {};
    const QString path = configuredLocalFolder();
    if (path.isEmpty())
        return {};
    const QFileInfo folder(path);
    return folder.exists() && folder.isDir() && folder.isReadable() ? folder.absoluteFilePath() : QString();
}

void GlassMainView::updateLibraries()
{
    if (!model_) return;
    QMap<QString, QPersistentModelIndex> indexes;
    QMap<QString, const RepoItem*> subfolders;
    if (libraries_ready_) {
        std::function<void(QStandardItem*)> collect = [&](QStandardItem *item) {
            if (item->type() == REPO_ITEM_TYPE) {
                auto *repo = static_cast<RepoItem*>(item);
                if (repo->repo().isSubfolder())
                    subfolders.insert(repo->repo().id, repo);
                else if (repo->repo().isValid() && !indexes.contains(repo->repo().id))
                    indexes.insert(repo->repo().id, model_->indexFromItem(item));
            }
            for (int row = 0; row < item->rowCount(); ++row) collect(item->child(row));
        };
        collect(model_->invisibleRootItem());
    }
    library_indexes_ = indexes;
    QString selected = selected_library_id_;
    if (!indexes.contains(selected)) {
        selected = indexes.isEmpty() ? QString() : indexes.firstKey();
        // Prefer an actual locally synced library, not a fabricated "Cloud" card.
        for (auto it = indexes.cbegin(); it != indexes.cend(); ++it) {
            auto *item = static_cast<RepoItem*>(model_->itemFromIndex(it.value()));
            if (item->localRepo().isValid() || !RepoService::instance()->selectiveSyncRoot(
                    seafApplet->accountManager()->currentAccount(), item->repo().id).isEmpty()) {
                selected = it.key();
                break;
            }
        }
    }
    if (!indexes.isEmpty()) selected_library_id_ = selected;
    {
        const QSignalBlocker blocker(libraries_);
        // Only rebuild the selector when IDs/names change, preserving focus and selection.
        bool changed = libraries_->count() != indexes.size();
        int row = 0;
        for (auto it = indexes.cbegin(); it != indexes.cend(); ++it, ++row) {
            auto *item = static_cast<RepoItem*>(model_->itemFromIndex(it.value()));
            if (libraries_->itemData(row).toString() != it.key() || libraries_->itemText(row) != item->repo().name) changed = true;
        }
        if (changed) {
            libraries_->clear();
            for (auto it = indexes.cbegin(); it != indexes.cend(); ++it) {
                auto *item = static_cast<RepoItem*>(model_->itemFromIndex(it.value()));
                libraries_->addItem(item->repo().name, it.key());
            }
        }
        libraries_->setCurrentIndex(libraries_->findData(selected));
    }
    libraries_->setEnabled(!indexes.isEmpty());
    model_->setDashboardRepository(selected);
    const RepoItem *item = selectedLibrary();
    library_status_->setVisible(item != nullptr);
    manage_->setEnabled(daemon_available_ && seafApplet->accountManager()->currentAccount().isValid());
    library_actions_->setEnabled(item != nullptr);
    const QString worktree = QDir::toNativeSeparators(configuredLocalFolder());
    const bool canOpenFolder = !selectedLocalFolder().isEmpty();
    open_->setEnabled(canOpenFolder);
    library_path_->setVisible(!worktree.isEmpty());
    library_path_->setTextFormat(canOpenFolder ? Qt::RichText : Qt::PlainText);
    library_path_->setText(canOpenFolder
        ? QStringLiteral("<a href=\"local-folder\" style=\"color:#afbdd0;\">%1</a>").arg(worktree.toHtmlEscaped())
        : worktree);
    library_path_->setToolTip(worktree);
    library_path_->setFocusPolicy(canOpenFolder ? Qt::StrongFocus : Qt::NoFocus);
    if (!item) {
        setDetail(library_name_, libraries_ready_ ? tr("No libraries") : tr("Libraries unavailable"));
        library_status_->clear();
        setDetail(library_details_, seafApplet->accountManager()->currentAccount().isValid()
                  ? (libraries_ready_ ? tr("No libraries available for this account") : tr("Waiting for a successful library refresh"))
                  : tr("Sign in using the account menu"));
        last_sync_->clear();
        library_size_->setText(QString::fromUtf8("—"));
        return;
    }
    const ServerRepo& repo = item->repo();
    const LocalRepo& local = item->localRepo();
    const QString selectiveRoot = local.isValid() ? QString() :
        RepoService::instance()->selectiveSyncRoot(seafApplet->accountManager()->currentAccount(), repo.id);
    setDetail(library_name_, repo.name);
    QString state;
    QString selectiveError;
    qint64 lastSynchronized = local.isValid() ? local.last_sync_time : 0;
    QString color = "#b6bece";
    if (!daemon_available_) state = tr("Daemon unavailable");
    else if (cached_libraries_) state = tr("Cached");
    else if (!selectiveRoot.isEmpty() &&
             !(item->cloneTask().isValid() && item->cloneTask().isDisplayable())) {
        bool offline = !QFileInfo(selectiveRoot).isDir();
        bool paused = !seafApplet->settingsManager()->autoSync();
        bool syncing = false;
        bool error = false;
        int active = 0;
        int done = 0;
        for (const RepoItem* child : subfolders) {
            if (child->repo().parent_repo_id != repo.id)
                continue;
            const auto& childLocal = child->localRepo();
            const auto& task = child->cloneTask();
            const bool queued = task.isValid() && task.isDisplayable();
            const QString worktree = childLocal.isValid() ? childLocal.worktree : queued ? task.worktree : QString();
            if (!SyncPaths::contains(QDir::fromNativeSeparators(selectiveRoot), QDir::fromNativeSeparators(worktree)))
                continue;
            ++active;
            if (childLocal.isValid()) {
                offline |= childLocal.worktree_invalid;
                paused |= !childLocal.auto_sync;
                syncing |= childLocal.sync_state == LocalRepo::SYNC_STATE_ING ||
                           childLocal.sync_state == LocalRepo::SYNC_STATE_INIT;
                done += childLocal.sync_state == LocalRepo::SYNC_STATE_DONE;
                lastSynchronized = qMax(lastSynchronized, childLocal.last_sync_time);
                if (childLocal.sync_state == LocalRepo::SYNC_STATE_ERROR) {
                    error = true;
                    if (selectiveError.isEmpty())
                        selectiveError = childLocal.sync_error_str;
                }
            } else if (task.state == "error") {
                error = true;
                if (selectiveError.isEmpty())
                    selectiveError = task.error_str;
            } else if (queued) {
                syncing = true;
            }
        }
        if (active == 0) {
            state = tr("Not synced locally");
        } else if (error) {
            state = tr("Folder sync error");
            color = "#ff8078";
        } else if (offline) {
            state = tr("Folders offline");
            color = "#e8b45e";
        } else if (syncing) {
            state = tr("Syncing folders");
            color = "#609ef0";
        } else if (paused) {
            state = tr("Folders paused");
            color = "#e8b45e";
        } else if (active == done) {
            state = active == 1 ? tr("Selective sync \u00B7 1 folder") : tr("Selective sync \u00B7 %1 folders").arg(active);
            color = "#7ad694";
        } else {
            state = tr("Folders waiting");
        }
    }
    else if (local.isValid()) {
        if (!seafApplet->settingsManager()->autoSync() || !local.auto_sync) state = tr("Paused");
        else if (local.sync_state == LocalRepo::SYNC_STATE_ERROR) state = tr("Sync error");
        else if (local.sync_state == LocalRepo::SYNC_STATE_DONE) state = tr("Synchronized");
        else { state = local.sync_state_str.isEmpty() ? tr("Status unavailable") : local.sync_state_str; }
        if (local.worktree_invalid) state = tr("Folder unavailable");
        else if (local.sync_state == LocalRepo::SYNC_STATE_DONE && seafApplet->settingsManager()->autoSync() && local.auto_sync) color = "#7ad694";
        else if (local.sync_state == LocalRepo::SYNC_STATE_ERROR) color = "#ff8078";
    } else if (item->cloneTask().isValid() && item->cloneTask().isDisplayable()) {
        const CloneTask& task = item->cloneTask();
        state = task.error_str.isEmpty() ? task.state_str : tr("Download error");
        if (!task.error_str.isEmpty()) color = "#ff8078";
    } else state = tr("Not synced locally");
    // Capitalize presentation text without changing the model's translated state.
    if (!state.isEmpty()) state[0] = state.at(0).toUpper();
    library_status_->setText(state);
    library_status_->setToolTip(!selectiveError.isEmpty() ? selectiveError :
        local.isValid() && !local.sync_error_str.isEmpty() ? local.sync_error_str :
        item->cloneTask().isValid() && !item->cloneTask().error_str.isEmpty() ? item->cloneTask().error_str : state);
    library_status_->setStyleSheet(QString("color:%1;font-size:13px;font-weight:500;"
        "background:rgba(9,17,28,36);border:1px solid rgba(192,211,235,46);"
        "border-radius:7px;padding:3px 8px").arg(color));
    QStringList metadata;
    if (!selectiveRoot.isEmpty() && !worktree.isEmpty() && !(item->cloneTask().isValid() && item->cloneTask().isDisplayable())) metadata << tr("Selected folders only");
    if (repo.isSharedRepo()) metadata << tr("Shared with me");
    else if (repo.isGroupRepo()) metadata << (repo.group_name.isEmpty() ? tr("Group library") : tr("Group: %1").arg(repo.group_name));
    const bool shared = repo.isSharedRepo() || repo.isGroupRepo();
    // Read-only remains meaningful even for an unusual personal library;
    // routine ownership/read-write metadata adds no information to that card.
    if (repo.permission == "r") metadata << tr("Read-only");
    else if (shared && repo.permission == "rw") metadata << tr("Read / write");
    else if (shared && !repo.permission.isEmpty()) metadata << tr("Permission: %1").arg(repo.permission);
    setDetail(library_details_, metadata.join("  |  "));
    setDetail(last_sync_, lastSynchronized > 0
              ? tr("Last synchronized %1").arg(translateCommitTime(lastSynchronized))
              : tr("No local synchronization time available"));
    library_size_->setText(repo.size >= 0 ? tr("Library size %1").arg(readableFileSize(repo.size))
                                         : QString::fromUtf8("—"));
}

void GlassMainView::updateAccount()
{
    const Account account = seafApplet->accountManager()->currentAccount();
    QString name = account.accountInfo.name;
    if (name.isEmpty()) name = account.getDisplayEmail();
    if (name.isEmpty()) name = account.username;
    setDetail(identity_, name.isEmpty() ? tr("No account") : name);
    setDetail(server_, account.serverUrl.host());
    // Show the clean hostname; retain the complete server path/port in its tooltip.
    server_->setToolTip(account.serverUrl.toString(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment));
    const QIcon avatar = !account.isValid() || account.username.isEmpty() ? QIcon(":/images/account.png")
        : QIcon(QPixmap::fromImage(AvatarService::instance()->getAvatar(account.username)));
    // Keep the approved circular avatar, including at fractional/high DPI.
    const qreal ratio = devicePixelRatioF();
    const int pixels = qCeil(56 * ratio);
    QPixmap rounded(pixels, pixels);
    rounded.setDevicePixelRatio(ratio);
    rounded.fill(Qt::transparent);
    {
        QPainter painter(&rounded);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addEllipse(QRectF(0, 0, 56, 56));
        painter.setClipPath(clip);
        painter.drawPixmap(QRect(0, 0, 56, 56), avatar.pixmap(QSize(pixels, pixels)));
    }
    avatar_->setIcon(QIcon(rounded));
    updateConnection();
    sync_->setEnabled(account.isValid() && daemon_available_ && !account.hasDisableSyncWithAnyFolder());
    refresh_->setEnabled(account.isValid() && daemon_available_);
    updatePauseButton();
}

void GlassMainView::updateConnection()
{
    const Account account = seafApplet->accountManager()->currentAccount();
    QString status; // Unknown connection state has no prominent label.
    QString color = "#a7b4c8";
    if (!daemon_available_) status = tr("Daemon unavailable");
    else switch (ConnectionState::instance()->state(account)) {
    case ConnectionState::Connected: status = tr("Connected"); color = "#7ad694"; break;
    case ConnectionState::Connecting: status = tr("Connecting"); break;
    case ConnectionState::Offline: status = tr("Offline"); color = "#ffb36d"; break;
    case ConnectionState::AuthenticationRequired: status = tr("Authentication required"); color = "#ffb36d"; break;
    case ConnectionState::Unknown: break;
    }
    connection_->setText(status);
    connection_->setToolTip(status.isEmpty() ? QString() : tr("%1 — based on recent API requests for this account; no additional network probe.").arg(status));
    connection_->setVisible(!status.isEmpty());
    connection_->setStyleSheet(QString("color:%1;font-size:12px;font-weight:500;background:transparent").arg(color));
    updateStorage();
}

// SEAFILE_MANUAL_CAPACITY_V1
namespace {
QString manualCapacityKey(const Account &account)
{
    // Account identity only: never include the authentication token in settings.
    const QByteArray identity = (account.serverUrl.toString(QUrl::FullyEncoded) + QLatin1Char('\n') + account.username).toUtf8();
    const QByteArray digest = QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex();
    return QStringLiteral("manual-storage-capacity/") + QString::fromLatin1(digest);
}

qint64 manualCapacity(const Account &account)
{
    if (!account.isValid()) return -1;
    QSettings settings(QStringLiteral("digART"), QStringLiteral("Seafile-Client"));
    bool ok = false;
    const qint64 value = settings.value(manualCapacityKey(account)).toString().toLongLong(&ok);
    return ok && value > 0 ? value : -1;
}

QString inputCapacityText(qint64 bytes)
{
    if (bytes <= 0) return QString();
    const double tb = double(bytes) / 1000000000000.0;
    const double gb = double(bytes) / 1000000000.0;
    return tb >= 1.0 ? QString::number(tb, 'g', 7) + QStringLiteral(" TB")
                     : QString::number(gb, 'g', 7) + QStringLiteral(" GB");
}

qint64 parseCapacityText(const QString &text)
{
    const QRegularExpression pattern(QStringLiteral(R"(^\s*(\d+(?:[.,]\d+)?)\s*(GB|TB)\s*$)"),
                                     QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(text);
    if (!match.hasMatch()) return -1;
    QString number = match.captured(1);
    number.replace(QLatin1Char(','), QLatin1Char('.'));
    bool ok = false;
    const double value = number.toDouble(&ok);
    const double multiplier = match.captured(2).compare(QStringLiteral("TB"), Qt::CaseInsensitive) == 0 ? 1e12 : 1e9;
    const double bytes = value * multiplier;
    if (!ok || !std::isfinite(bytes) || bytes < 1.0 || bytes >= double(std::numeric_limits<qint64>::max())) return -1;
    return qint64(bytes);
}
}

bool GlassMainView::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == storage_percentage_ && event->type() == QEvent::MouseButtonRelease &&
        storage_percentage_->isVisible() && storage_percentage_->isEnabled()) {
        editManualStorageCapacity();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void GlassMainView::editManualStorageCapacity()
{
    const Account account = seafApplet->accountManager()->currentAccount();
    if (!account.isValid() || account.accountInfo.totalStorage >= 0) return;
    const qint64 existing = manualCapacity(account);
    bool accepted = false;
    const QString input = QInputDialog::getText(window(), tr("Cloud storage capacity"),
        tr("Enter the storage budget (e.g. 1 TB or 500 GB). Clear the field to remove it."),
        QLineEdit::Normal, inputCapacityText(existing), &accepted);
    if (!accepted) return;
    const QString trimmed = input.trimmed();
    const qint64 bytes = trimmed.isEmpty() ? -1 : parseCapacityText(trimmed);
    if (!trimmed.isEmpty() && bytes <= 0) {
        QMessageBox::warning(window(), tr("Invalid capacity"), tr("Enter a positive capacity such as 1 TB or 500 GB."));
        return;
    }
    QSettings settings(QStringLiteral("digART"), QStringLiteral("Seafile-Client"));
    if (bytes > 0) settings.setValue(manualCapacityKey(account), QString::number(bytes));
    else settings.remove(manualCapacityKey(account));
    updateStorage();
}

void GlassMainView::updateStorage()
{
    const Account account = seafApplet->accountManager()->currentAccount();
    const AccountStorage::Usage reported{account.isValid() ? account.accountInfo.usedStorage : -1,
                                         account.isValid() ? account.accountInfo.totalStorage : -1};
    auto *service = AccountInfoService::instance();
    const auto state = ConnectionState::instance()->state(account);
    const bool cached = service->storageCached(account) || state != ConnectionState::Connected || service->storageFailed(account);
    // Positive server quota always wins. Manual budget is only for unlimited/unavailable quota.
    const qint64 manual = account.isValid() && reported.quota < 0 ? manualCapacity(account) : -1;
    const bool canEdit = account.isValid() && reported.quota < 0;
    const bool hasManual = manual > 0;
    const AccountStorage::Usage effective{reported.used, hasManual ? manual : reported.quota};
    QString details = reported.used >= 0 ? tr("%1 used").arg(readableFileSize(reported.used)) : tr("Usage unavailable");
    if (effective.hasPercentage()) details += tr(" · %1%").arg(effective.percentage(), 0, 'f', 1);
    storage_details_->setText(details);
    QString ending;
    if (canEdit) {
        ending = hasManual ? tr("Manual %1  ✎").arg(inputCapacityText(manual))
                           : tr("Set capacity  ✎");
    } else if (reported.quota >= 0) {
        ending = tr("Quota %1").arg(readableFileSize(reported.quota));
    }
    storage_percentage_->setText(ending);
    storage_percentage_->setVisible(!ending.isEmpty());
    storage_percentage_->setCursor(canEdit ? Qt::PointingHandCursor : Qt::ArrowCursor);
    storage_percentage_->setToolTip(canEdit ? tr("Click to set, edit, or clear the manual cloud capacity") : tr("Server-reported quota"));
    storage_bar_->setValue(effective.barValue());
    // SEAFILE_STORAGE_COLORS_V1: actual usage percentage, not visual minimum fill.
    const double storagePercent = effective.hasPercentage() ? effective.percentage() : -1.0;
    const QString storageColor = storagePercent >= 90.0 ? QStringLiteral("#ED6060")
        : storagePercent >= 70.0 ? QStringLiteral("#EDA044")
        : QStringLiteral("#65C989");
    storage_bar_->setStyleSheet(
        QStringLiteral("QProgressBar{border:0;border-radius:4px;background:rgba(180,198,220,55)}"
                       "QProgressBar::chunk{border-radius:4px;background:%1}")
            .arg(storageColor));
    const QString explanation = hasManual
        ? tr("Manually assigned capacity; percentage is cloud account usage divided by this budget. This is not live Linux free disk space.")
        : reported.unlimited()
            ? tr("Unlimited account quota. Physical server capacity is not exposed by the account API.")
            : reported.quota == 0
                ? tr("Zero account quota. A percentage cannot be calculated with a zero denominator.")
                : tr("Server-reported account usage and quota, across libraries. This is not local disk capacity.");
    const QString tooltip = explanation + (cached ? tr(" Showing the last available account values; they may be out of date.") : QString());
    storage_bar_->setToolTip(tooltip);
    storage_details_->setToolTip(tooltip);
    storage_bar_->setAccessibleDescription(details);
}
void GlassMainView::updateRates()
{
    activity_->updateTimes(); // Label repaint only; never starts a network request.
    // Reevaluate evidence age while the dashboard is visible, using its existing
    // display timer. No new status polling/request loop is introduced.
    updateConnection();
    const RepoItem *item = selectedLibrary();
    const bool warning = seafApplet->trayIcon()->haveSyncError()
        || (item && item->localRepo().isValid() && item->localRepo().sync_state == LocalRepo::SYNC_STATE_ERROR);
    if (errors_->property("hasErrors").toBool() != warning) {
        errors_->setProperty("hasErrors", warning);
        errors_->setIcon(glyph("warning", QColor(warning ? "#ffb36d" : "#a9bad0")));
    }
    QString errorTip = tr("File synchronization error history");
    if (item && item->localRepo().isValid() && item->localRepo().sync_state == LocalRepo::SYNC_STATE_ERROR) {
        const QString detail = item->localRepo().sync_error_str;
        errorTip = detail.isEmpty() ? tr("Library reports a synchronization error. Open file error history for details.")
            : tr("%1\nOpen file error history for details.").arg(detail);
    } else if (warning) errorTip = tr("New synchronization errors — open existing error details");
    errors_->setToolTip(errorTip);
    errors_->setVisible(warning);
    errors_->setEnabled(daemon_available_ && seafApplet->rpcClient()->isConnected());
    int up = -1, down = -1;
    auto *rpc = seafApplet->rpcClient();
    if (!daemon_available_ || !rpc->isConnected() || rpc->getUploadRate(&up) < 0) up = -1;
    if (!daemon_available_ || !rpc->isConnected() || rpc->getDownloadRate(&down) < 0) down = -1;
    upload_->setText(up >= 0 ? readableFileSize(up) + "/s" : QString::fromUtf8("—"));
    download_->setText(down >= 0 ? readableFileSize(down) + "/s" : QString::fromUtf8("—"));
}

void GlassMainView::updatePauseButton()
{
    const bool paused = !seafApplet->settingsManager()->autoSync();
    pause_->setIcon(glyph(paused ? "play" : "pause", QColor(paused ? "#ffa342" : "#c7d0de")));
    pause_->setToolTip(paused ? tr("Resume automatic sync for all accounts") : tr("Pause automatic sync for all accounts"));
    pause_->setAccessibleName(pause_->toolTip());
    pause_->setEnabled(daemon_available_ && seafApplet->rpcClient()->isConnected());
}

void GlassMainView::showSettingsMenu()
{
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    connect(menu->addAction(tr("Seafile settings...")), &QAction::triggered,
            seafApplet->trayIcon(), &SeafileTrayIcon::showSettingsWindow);
    connect(menu->addAction(tr("Cloud folder...")), &QAction::triggered,
            this, [this] { CloudFolder::configure(window()); });
    menu->addSeparator();
    auto *enabled = menu->addAction(tr("Enable native glass"));
    enabled->setCheckable(true);
    enabled->setChecked(effects_);
    connect(enabled, &QAction::toggled, this, [this](bool on) { effects_ = on; applyMaterial(); });
    for (int alpha : {35, 55, 64, 90}) {
        auto *action = menu->addAction(tr("Tint opacity: %1%").arg(alpha));
        connect(action, &QAction::triggered, this, [this, alpha] { tint_ = alpha / 100.; update(); });
    }
    menu->popup(QCursor::pos());
}

void GlassMainView::applyMaterial()
{
#ifdef Q_OS_WIN32
    material_mode_ = material(reinterpret_cast<HWND>(window()->winId()), effects_);
#else
    material_mode_ = "Opaque fallback";
#endif
    material_label_->setToolTip(QString::fromLatin1(kGlassBuildId) + "   /   " + material_mode_);
    update();
}

void GlassMainView::nativeSettingsChanged()
{
    QTimer::singleShot(0, this, [this] { if (isVisible()) applyMaterial(); });
}

void GlassMainView::syncCaptionButtons()
{
    for (auto *b : findChildren<QAbstractButton*>())
        if (auto *caption = dynamic_cast<CaptionButton*>(b)) caption->sync();
}

void GlassMainView::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (!model_) return;
    model_->setDashboardActive(true);
    RepoService::instance()->start(); // Same service lifecycle as the hidden ReposTab.
    rates_timer_->start();
    updateRates();
    updateLibraries();
    applyMaterial();
    syncCaptionButtons();
}

void GlassMainView::hideEvent(QHideEvent *event)
{
    rates_timer_->stop();
    model_update_timer_->stop();
    if (model_) model_->setDashboardActive(false);
    RepoService::instance()->stop();
    QWidget::hideEvent(event);
}

void GlassMainView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(rect(), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    QColor bg(17, 25, 39);
    bg.setAlphaF(material_mode_ == "Opaque fallback" ? 1. : tint_);
    p.setBrush(bg);
    p.setPen(QColor(160, 177, 202, 130));
    p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 20, 20);
}

void GlassMainView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && event->pos().y() < 65 && window()->windowHandle())
        window()->windowHandle()->startSystemMove();
    else QWidget::mousePressEvent(event);
}

void GlassMainView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && event->pos().y() < 65) {
        if (window()->isMaximized()) window()->showNormal(); else window()->showMaximized();
    } else QWidget::mouseDoubleClickEvent(event);
}

void GlassMainView::dragEnterEvent(QDragEnterEvent *event)
{
    if (sync_->isEnabled() && !droppedFolder(event->mimeData()).isEmpty()) event->acceptProposedAction();
}

void GlassMainView::dropEvent(QDropEvent *event)
{
    const QString path = droppedFolder(event->mimeData());
    if (!sync_->isEnabled() || path.isEmpty()) return;
    cloud_->createLibraryFromFolder(path);
    event->setDropAction(Qt::CopyAction);
    event->accept();
}
