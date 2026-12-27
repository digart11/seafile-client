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
#include "digart-version.h"
#include "secondary-theme.h"
#include "graphite-appearance-editor.h"
#include "cloud-folder.h"
#include "server-activity-view.h"
#include "dashboard-layout.h"
#include "dashboard-typography.h"
#ifdef GRAPHITE_PREVIEW
#include "graphite-history.h"
void showGraphiteSample(QWidget *parent, const QString &page, const QString &capture = {});
#endif
#include "sync-paths.h"
#include <QtWidgets>
#include <QIconEngine>
#include <cmath>
#include <functional>
#include "account-mgr.h"
#include "account-info-service.h"
#include "account-storage.h"
#include "account-scope.h"
#include "graphite-capacity.h"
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
#include "graphite-issue-info.h"
#include "sync-error-service.h"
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

#ifdef Q_OS_WIN32
// Native material policy adapted from Trace; rollback follows PastX.
// Tint is painted independently, as in Copy Manager. No global window opacity.
static QString material(HWND w, const GraphiteAppearance::Options &appearance) {
    const bool enabled=appearance.glass && appearance.transparency>0;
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
    if (appearance.blur==GraphiteAppearance::Clear) return "Clear glass";
    MARGINS m{-1,-1,-1,-1};
    if(FAILED(DwmExtendFrameIntoClientArea(w,&m))) {reset();return "Opaque fallback";}
    // Windows exposes distinct compositing materials, not a blur radius.
    // Try stronger Desktop Acrylic first only when explicitly selected.
    if (appearance.blur==GraphiteAppearance::Strong) {
        DWORD acrylic=3;
        if(SUCCEEDED(DwmSetWindowAttribute(w,38,&acrylic,sizeof(acrylic)))) return "Desktop Acrylic";
        if(set) {
            Accent a{4,0,0x01000000,0};
            Data d{19,&a,sizeof(a)};
            if(set(w,&d))return "Acrylic blur";
        }
        reset();
        if(FAILED(DwmExtendFrameIntoClientArea(w,&m))) {reset();return "Opaque fallback";}
    }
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
        p->setPen(QPen(GraphiteAppearance::color(mode == QIcon::Disabled ? QColor("#737d8c") : color_),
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
        } else if (name_ == "pauseControl" || name_ == "resumeControl") {
            // Solid button glyphs, independent of the status ring's outline glyph.
            p->setBrush(p->pen().color());
            p->setPen(Qt::NoPen);
            if (name_ == "pauseControl") {
                p->drawRoundedRect(QRectF(6,4.5,4.2,15),1.25,1.25);
                p->drawRoundedRect(QRectF(13.8,4.5,4.2,15),1.25,1.25);
            } else {
                p->drawPolygon(QPolygonF{{7,4},{20,12},{7,20}});
            }
        } else if (name_ == "pause") {
            p->drawRoundedRect(QRectF(6,5,3,14),1,1);
            p->drawRoundedRect(QRectF(15,5,3,14),1,1);
        } else if (name_ == "play") p->drawPolygon(QPolygonF{{8,5},{19,12},{8,19}});
        else if (name_ == "up" || name_ == "down") {
            if (name_ == "down") { p->translate(24,24); p->rotate(180); }
            p->drawLine(QPointF(12,20),QPointF(12,4));
            p->drawPolyline(QPolygonF{{6,10},{12,4},{18,10}});
        } else if (name_ == "chevron") {
            p->drawPolyline(QPolygonF{{5,9},{12,16},{19,9}});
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
                p->setBrush(GraphiteAppearance::color(QColor("#252e3a")));
                p->drawRoundedRect(QRectF(y == 12 ? 14 : 6,y-2,4,4),1,1);
                p->setBrush(Qt::NoBrush);
            }
        } else if (name_ == "more") {
            p->setPen(Qt::NoPen);
            p->setBrush(GraphiteAppearance::color(mode == QIcon::Disabled ? QColor("#737d8c") : color_));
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

// Keep decimal units consistent with the capacity editor and activity list.
QString dashboardBytes(qint64 bytes)
{
    if (bytes < 0) return QStringLiteral("—");
    static const char *units[] = {"B","KB","MB","GB","TB","PB","EB"};
    double amount = double(bytes);
    int unit = 0;
    while (amount >= 1000 && unit < 6) { amount /= 1000; ++unit; }
    const int precision = unit && qAbs(amount - qRound64(amount)) >= 0.05 ? 1 : 0;
    return QLocale().toString(amount,'f',precision) + QLatin1Char(' ') + units[unit];
}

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
    void sync(){setToolTip(kind==0?tr("Minimize"):tr("Close"));setAccessibleName(toolTip());update();}
protected:
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    void enterEvent(QEnterEvent*e)override{QAbstractButton::enterEvent(e);update();}
#else
    void enterEvent(QEvent*e)override{QAbstractButton::enterEvent(e);update();}
#endif
    void leaveEvent(QEvent*e)override{QAbstractButton::leaveEvent(e);update();}
    void paintEvent(QPaintEvent*)override{QPainter p(this);if(underMouse()||isDown())p.fillRect(rect(),kind==2?QColor(isDown()?"#a82118":"#c42b1c"):QColor(255,255,255,isDown()?20:35));p.translate(width()/2.,height()/2.);p.setPen(QPen((underMouse()||isDown()) && kind==2 ? QColor("#ffffff") : GraphiteAppearance::color(QColor("#e8edf5")),1));if(kind==0)p.drawLine(QPointF(-5,0),QPointF(5,0));else if(kind==2){p.drawLine(QPointF(-4.5,-4.5),QPointF(4.5,4.5));p.drawLine(QPointF(4.5,-4.5),QPointF(-4.5,4.5));}if(hasFocus()){p.setPen(QPen(GraphiteAppearance::color(QColor("#9facc0")),1,Qt::DotLine));p.drawRect(QRectF(-12,-11,24,22));}}
};
// Elide only the painted line. Keep the full name for accessibility and tooltips.
class DashboardLabel final : public QLabel {
public:
    using QLabel::QLabel;
protected:
    void paintEvent(QPaintEvent *event) override {
        if (textFormat()!=Qt::PlainText || fontMetrics().horizontalAdvance(text())<=width())
            return QLabel::paintEvent(event);
        QPainter painter(this);
        painter.setPen(palette().color(QPalette::WindowText));
        painter.drawText(rect(),int(alignment()) | Qt::TextSingleLine,
                         fontMetrics().elidedText(text(),Qt::ElideMiddle,width()));
    }
};

QLabel *label(QString text,int size=14,QString color="#f2f3f6",bool bold=false)
{
    auto *l = new DashboardLabel(text);
    l->setTextFormat(Qt::PlainText);
    if (size==11) l->setFont(dashboardSecondaryFont(l->font()));
    l->setStyleSheet(QString("color:%1;font-size:%2px;font-weight:%3;background:transparent")
                     .arg(color).arg(size).arg(bold?600:400));
    return l;
}

QLabel* boundedLabel(int size, const QString& color, bool bold = false)
{
    auto *l = label({},size,color,bold);
    l->setMinimumWidth(0);
    l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    return l;
}

// Keep native keyboard, popup and accessibility behavior. Only the closed
// face needs custom painting to position the arrow beside the library name.
class LibrarySelector final : public QComboBox {
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor ink=GraphiteAppearance::color(QColor(isEnabled()?"#eeeef1":"#b9bcc7"));
        if (hasFocus() || underMouse()) {
            p.setBrush(GraphiteAppearance::current().light()?QColor(29,53,79,14):QColor(255,255,255,14));
            p.setPen(hasFocus()?GraphiteAppearance::color(QColor("#89e2cc")):QColor(Qt::transparent));
            p.drawRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5),4,4);
        }
        QFont face=font();
        face.setPixelSize(17);
        face.setWeight(QFont::DemiBold);
        p.setFont(face);
        const QFontMetrics fm(face);
        const QString name=currentIndex()<0?placeholderText():currentText();
        const int available=qMax(0,width()-24);
        const QString title=fm.elidedText(name,Qt::ElideMiddle,available);
        p.setPen(ink);
        p.drawText(QRect(3,0,available,height()),Qt::AlignVCenter|Qt::TextSingleLine,title);
        p.setPen(QPen(ink,1.3,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        p.translate(11+qMin(available,fm.horizontalAdvance(title)),height()/2.);
        p.drawPolyline(QPolygonF{{-4,-2},{0,2},{4,-2}});
    }
};

// Keep path measurement and link rendering on the same font.
class LibraryPath final : public QLabel {
public:
    LibraryPath() {
        setObjectName("libraryPath");
        setFont(dashboardSecondaryFont(font()));
        setStyleSheet("color:#afbdd0;font-size:11px;background:transparent");
        setMinimumWidth(0);
        setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Fixed);
        setTextInteractionFlags(Qt::LinksAccessibleByMouse|Qt::LinksAccessibleByKeyboard);
    }
    void setPath(const QString &path, bool active) {
        setToolTip(path);
        setAccessibleName(path);
        setTextFormat(active ? Qt::RichText : Qt::PlainText);
        setFocusPolicy(active ? Qt::StrongFocus : Qt::NoFocus);
        setVisible(!path.isEmpty());
        renderPath();
        updateGeometry();
    }
    QSize sizeHint() const override {
        // Round up once so fractional character spacing never elides a fitting path.
        return {qCeil(QFontMetricsF(font()).horizontalAdvance(toolTip()))+2,fontMetrics().height()+1};
    }
    QSize minimumSizeHint() const override { return {0,sizeHint().height()}; }
    void renderPath() {
        const QString path=width()>=sizeHint().width() ? toolTip()
            : QFontMetricsF(font()).elidedText(toolTip(),Qt::ElideMiddle,qMax(0,width()-1));
        setText(textFormat()==Qt::RichText
            ? QStringLiteral("<a href=\"local-folder\" style=\"text-decoration:none;color:%1;\">%2</a>")
                  .arg(GraphiteAppearance::color(QColor("#afbdd0")).name(),path.toHtmlEscaped())
            : path);
    }
protected:
    void resizeEvent(QResizeEvent *e) override { QLabel::resizeEvent(e); renderPath(); }
};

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

// Keep the original QSS layout insets. Paint one closed ring inside the
// widget instead of joining the stylesheet's four edges to four arcs.
static void paintDashboardPill(QWidget *widget, int fillAlpha, bool focused=false)
{
    QPainter painter(widget);
    painter.setRenderHint(QPainter::Antialiasing);
    // Snap the exclusive outer edges in device space so the widget clip
    // cannot cut a fractional row off the ring. Keep the inset in logical px.
    const auto transform = painter.deviceTransform();
    const auto pixels = transform.mapRect(QRectF(widget->rect()));
    const QRectF aligned(QPointF(qRound(pixels.left()),qRound(pixels.top())),
                         QPointF(qRound(pixels.right()),qRound(pixels.bottom())));
    const auto outer = transform.inverted().mapRect(aligned);
    constexpr qreal inset = 1.75;
    const auto inner = outer.adjusted(inset,inset,-inset,-inset);
    const auto tint = [](int alpha) {
        return GraphiteAppearance::current().light() ? QColor(29,53,79,alpha)
                                                    : QColor(255,255,255,alpha);
    };
    QPainterPath pill;
    pill.setFillRule(Qt::OddEvenFill);
    pill.addRoundedRect(outer,outer.height()/2,outer.height()/2);
    painter.fillPath(pill,tint(fillAlpha));
    pill.addRoundedRect(inner,inner.height()/2,inner.height()/2);
    const auto edge = focused ? GraphiteAppearance::color(QColor("#89e2cc"))
                              : tint(widget->isEnabled() ? 46 : 23);
    painter.fillPath(pill,edge);
}

class OutlinedButton final : public QPushButton {
public:
    OutlinedButton() { setProperty("outlined",true); }
protected:
    void paintEvent(QPaintEvent *event) override {
        const int fill = !isEnabled() ? 8 : isDown() ? 36 : underMouse() ? 25 : 14;
        paintDashboardPill(this,fill,isEnabled() && hasFocus());
        QPushButton::paintEvent(event);
    }
};

class ManageFrame final : public QFrame {
protected:
    void paintEvent(QPaintEvent *) override { paintDashboardPill(this,14); }
};

// A native progress control preserves range, accessibility and tooltips.
// Paint both ends explicitly, even for fills narrower than the 7 px track.
class DashboardStorageBar final : public QProgressBar {
public:
    void setUsage(int amount, const QColor &tone) {
        if (tone_ != tone) {
            tone_ = tone;
            update();
        }
        setValue(amount);
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const QRectF track(rect());
        const qreal radius = track.height()/2.;
        p.setBrush(GraphiteAppearance::current().light() ? QColor(29,53,79,38) : QColor(255,255,255,38));
        p.drawRoundedRect(track,radius,radius);
        if (value() <= minimum() || maximum() <= minimum()) return;
        const qreal length = track.width() * (value()-minimum()) / (maximum()-minimum());
        const qreal x = (layoutDirection()==Qt::RightToLeft) != invertedAppearance()
                      ? track.width()-length : 0.;
        p.setBrush(GraphiteAppearance::color(tone_));
        p.drawRoundedRect(QRectF(x,0,length,track.height()),qMin(radius,length/2.),radius);
    }
private:
    QColor tone_ = QColor("#89e2cc");
};

class GraphiteRing final : public QWidget {
public:
    GraphiteRing() { setFixedSize(52,52); }
    void showStatus(const QString &symbol, const QColor &tone, int percent) {
        if(icon_==symbol && color_==tone && percent_==percent)return;
        if (icon_!=symbol && isVisible() && QApplication::isEffectEnabled(Qt::UI_AnimateCombo)) {
            if (!fade_) {
                fade_ = new QVariantAnimation(this);
                fade_->setDuration(155);
                fade_->setStartValue(.6);
                fade_->setEndValue(1.);
                connect(fade_,&QVariantAnimation::valueChanged,this,[this]{update();});
            }
            fade_->stop();
            fade_->start();
        }
        icon_=symbol; color_=tone; percent_=percent;
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF track(2,2,48,48);
        p.setPen(QPen(GraphiteAppearance::current().light()?QColor(29,53,79,45):QColor(255,255,255,40),3));
        p.drawEllipse(track);
        if (percent_>=0 || icon_!="refresh") {
            p.setPen(QPen(GraphiteAppearance::color(color_),3,Qt::SolidLine,Qt::RoundCap));
            p.drawArc(track,90*16,percent_<0?360*16:-qRound(percent_*57.6));
        }
        if(fade_)p.setOpacity(fade_->currentValue().toReal());
        glyph(icon_,color_).paint(&p,QRect(12,12,28,28));
    }
private:
    QVariantAnimation *fade_ = nullptr;
    QString icon_;
    QColor color_;
    int percent_=-1;
};

QSize GlassMainView::sizeHint() const
{
    return QSize(460,562);
}

bool GlassMainView::event(QEvent *event)
{
    const bool handled = QWidget::event(event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    if (event->type()==QEvent::DevicePixelRatioChange && cloud_ && body_scroll_)
        QTimer::singleShot(0,this,[this]{updateAccount();});
#endif
    // Keep disclosures and dynamic content inside the scroll area.
#ifdef GRAPHITE_PREVIEW
    if(!cloud_ && isWindow() && event->type()==QEvent::WindowStateChange && isMaximized())
        setWindowState(windowState() & ~Qt::WindowMaximized);
#endif
    return handled;
}

GlassMainView::GlassMainView(CloudView *cloud, QWidget *parent)
    : QWidget(parent), cloud_(cloud), model_(cloud ? cloud->reposTab()->libraryModel() : nullptr)
{
    setObjectName("glassDashboard");
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape),this);
    connect(escape,&QShortcut::activated,this,[this]{window()->close();});
    const QString font_family = dashboardFontFamily();
    setFont(QFont(font_family, 11));
    setAutoFillBackground(false);
    setAcceptDrops(true);
#ifndef GRAPHITE_PREVIEW
    if (cloud_ && SecondaryTheme::enabled()) {
        QSettings preferences;
        SecondaryTheme::apply(GraphiteAppearance::read(preferences));
    }
#endif
    setMinimumSize(0,0);
    setStyleSheet(QStringLiteral(
        "QWidget#glassDashboard QWidget{font-family:'%1'}"
        "QPushButton,QToolButton,QComboBox{background:transparent;color:#eeeef1;"
        "font-size:12px;border:1px solid transparent;border-radius:7px;padding:0 5px}"
        "QToolButton::menu-indicator{image:none}"
        "QPushButton:hover,QToolButton:hover,QComboBox:hover{background:rgba(255,255,255,32)}"
        "QPushButton:pressed{background:rgba(255,255,255,42)}"
        "QPushButton:focus,QToolButton:focus,QComboBox:focus{border-color:#89e2cc}"
        "QPushButton:disabled,QComboBox:disabled{color:#94969e;background:rgba(255,255,255,9)}"
        "QPushButton[outlined=true]{outline:none;background:transparent;border:1px solid transparent}"
        "QPushButton[primary=true]{outline:none;border-radius:16px;background:#89e2cc;"
        "color:#142627;font-weight:600;border:1px solid #89e2cc}"
        "QPushButton[primary=true]:hover{background:#a1f2de}"
        "QPushButton[primary=true]:pressed{background:#61cdb3}"
        "QPushButton[primary=true]:focus{border:2px solid #142627}"
        "QPushButton[primary=true]:disabled{background:rgba(255,255,255,8);color:#94969e;"
        "border:1px solid rgba(255,255,255,17)}"
        "QComboBox{font-size:14px;font-weight:600}"
        "QComboBox QAbstractItemView{background:#26292f;color:#eeeef1;selection-background-color:#43535a}"
        "QToolTip{background:#23262d;color:#eeeef1;border:1px solid #51545b;padding:6px}"
        "QProgressBar{border:0;border-radius:2px;background:rgba(255,255,255,32)}"
        "QProgressBar::chunk{background:#89e2cc;border-radius:2px}"
        "QScrollBar:vertical{background:transparent;width:6px}"
        "QScrollBar::handle:vertical{background:#62646a;border-radius:3px;min-height:25px}"
        "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0}"
    ).arg(font_family));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(1,1,1,1);
    root->setSpacing(0);
    auto *header = new QWidget;
    auto *account = new QHBoxLayout(header);
    account->setContentsMargins(16,11,12,11);
    account->setSpacing(2);
    avatar_ = new QToolButton;
    avatar_->setFixedSize(36,36);
    avatar_->setIconSize(QSize(34,34));
    avatar_->setStyleSheet("QToolButton{padding:0;border-radius:18px;background:#47535c;color:#ebf8fc;font-weight:600}");
    avatar_->setToolTip(tr("Accounts"));
    avatar_->setAccessibleName(avatar_->toolTip());
    account->addWidget(avatar_);
    account->addSpacing(7);
    auto *identity = new QVBoxLayout;
    identity->setSpacing(0);
    identity_ = boundedLabel(14,"#eeeef1",true);
    identity->addWidget(identity_);
    auto *serverLine = new QHBoxLayout;
    serverLine->setSpacing(4);
    connection_ = label({},10,"#89e2cc");
    server_ = boundedLabel(11,"#b9bcc7");
    serverLine->addWidget(connection_);
    server_->setObjectName("accountServer");
    serverLine->addWidget(server_,1);
    identity->addLayout(serverLine);
    account->addLayout(identity,1);
    auto action = [](QPushButton *b,QString icon,QString name,int side=29) {
        b->setIcon(glyph(icon,QColor("#c7cad3")));
        b->setFixedSize(side,side);
        b->setIconSize(QSize(15,15));
        b->setToolTip(name);
        b->setAccessibleName(name);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    // Refresh addresses the active account, independently of library selection.
    refresh_ = new QAction(glyph("refresh",QColor("#c7cad3")),tr("Refresh account"),this);
    refresh_->setObjectName("refreshAccount");
    refresh_->setToolTip(tr("Refresh this account’s libraries, storage and recent activity"));
    auto *refreshButton = action(new OutlinedButton,"refresh",tr("Refresh account"));
    refreshButton->setObjectName("refreshAccountButton");
    refreshButton->setStyleSheet("QPushButton{padding:0}");
    refreshButton->setToolTip(refresh_->toolTip());
    refreshButton->setEnabled(refresh_->isEnabled());
    connect(refreshButton,&QPushButton::clicked,refresh_,&QAction::trigger);
    connect(refresh_,&QAction::enabledChanged,refreshButton,&QWidget::setEnabled);
    account->addWidget(refreshButton);
    auto *settings = action(new QPushButton,"settings",tr("Settings and actions"));
    settings->setObjectName("graphiteSettings");
    account->addWidget(settings);
    auto *close = new CaptionButton(2,this);
    close->setFixedSize(29,29);
    close->setObjectName("closeDashboard");
    connect(close,&QAbstractButton::clicked,this,[this]{window()->close();});
    account->addWidget(close);
    root->addWidget(header);
    body_scroll_ = new DashboardScrollArea;
    root->addWidget(body_scroll_,1);
    auto *body = body_scroll_->bodyLayout();
    body->setSpacing(0);
    // Four centered 438 px rules inside the 460 px window.
    body->setContentsMargins(10,0,10,0);
    auto section = [body](int top,int bottom,int inset=5) {
        auto *separator = new QWidget;
        separator->setObjectName("sectionDivider");
        separator->setFixedHeight(1);
        separator->setStyleSheet("background:rgba(255,255,255,27)");
        body->addWidget(separator);
        auto *group = new QVBoxLayout;
        group->setContentsMargins(inset,top,inset,bottom);
        group->setSpacing(0);
        body->addLayout(group);
        return group;
    };
    auto *status = section(11,11);
    auto *hero = new QHBoxLayout;
    hero->setSpacing(10);
    ring_ = new GraphiteRing;
    hero->addWidget(ring_);
    auto *titles = new QVBoxLayout;
    titles->setSpacing(0);
    library_status_ = boundedLabel(18,"#eeeef1",true);
    library_status_->setObjectName("statusTitle");
    last_sync_ = boundedLabel(11,"#b6bac5");
    titles->addWidget(library_status_);
    titles->addWidget(last_sync_);
    // Notices and last-sync information share one baseline, never an extra row.
    notice_ = boundedLabel(11,"#ffca87");
    notice_->hide();
    titles->addWidget(notice_);
    titles->addWidget(label(tr("All accounts"),11,"#a7b4c8"));
    hero->addLayout(titles,1);
    pause_ = action(new OutlinedButton,"pause",tr("Pause automatic sync"),42);
    pause_->setObjectName("pauseButton");
    pause_->setStyleSheet("QPushButton{padding:0}");
    pause_->setIconSize(QSize(27,27));
    hero->addWidget(pause_);
    status->addLayout(hero);
    progress_ = new QProgressBar;
    progress_->setObjectName("transferBlocks");
    progress_->setRange(0,100);
    progress_->setTextVisible(false);
    progress_->setFixedHeight(3);
    progress_->setAccessibleName(tr("Selected library transfer progress"));
    // Unknown or inactive progress remains invisible. Keep its layout slot
    // including the gaps on either side, so the sections never jump.
    auto reserveSlot = [](QWidget *widget) {
        QSizePolicy policy = widget->sizePolicy();
        policy.setRetainSizeWhenHidden(true);
        widget->setSizePolicy(policy);
    };
    reserveSlot(progress_);
    progress_->hide();
    status->addSpacing(4);
    status->addWidget(progress_);
    status->addSpacing(4);
    auto *rates = new QHBoxLayout;
    rates->setSpacing(6);
    for (int i=0; i<2; ++i) {
        auto *block = new QFrame;
        block->setObjectName(i?"downloadBlock":"uploadBlock");
        block->setFixedHeight(36);
        block->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        block->setStyleSheet("QFrame#uploadBlock,QFrame#downloadBlock{"
                             "background:rgba(255,255,255,10);border:1px solid rgba(255,255,255,30);border-radius:10px}");
        auto *rate = new QHBoxLayout(block);
        rate->setContentsMargins(8,0,8,0);
        rate->setSpacing(6);
        rate->addWidget(new IconWidget(i?"down":"up",14,QColor("#89e2cc")));
        auto *caption = boundedLabel(11,"#bec1cc");
        setDetail(caption,i?tr("Download"):tr("Upload"));
        rate->addWidget(caption,1);
        auto *value = label("—",14,"#eeeef1",true);
        value->setMinimumWidth(66);
        value->setMaximumWidth(93);
        value->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        value->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
        value->setObjectName(i?"downloadRate":"uploadRate");
        value->setAccessibleName(i?tr("Download rate"):tr("Upload rate"));
        value->setToolTip(i?tr("Download across all accounts"):tr("Upload across all accounts"));
        (i?download_:upload_) = value;
        rate->addWidget(value,1);
        rates->addWidget(block,1);
    }
    status->addLayout(rates);

    auto *libraryGroup = section(11,10);
    auto *library = new QHBoxLayout;
    library->setSpacing(5);
    library->addWidget(new IconWidget("folder",20,QColor("#89e2cc")));
    auto *selection = new QVBoxLayout;
    selection->setSpacing(0);
    libraries_ = new LibrarySelector;
    libraries_->setMinimumWidth(0);
    libraries_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    libraries_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    libraries_->setFixedHeight(23);
    libraries_->setAccessibleName(tr("Selected library"));
    libraries_->setPlaceholderText(tr("No libraries"));
    selection->addWidget(libraries_);
    auto *path = new QHBoxLayout;
    path->setContentsMargins(3,0,0,0);
    path->setSpacing(4);
    library_path_ = new LibraryPath;
    path->addWidget(library_path_);
    reserveSlot(library_path_);
    path->addStretch();
    selection->addLayout(path);
    library->addLayout(selection,1);

    // A single surface owns the outline. The two native actions keep their
    // keyboard stops, enabled states and separate command handlers.
    auto *manageSplit = new ManageFrame;
    manageSplit->setObjectName("manageSplit");
    manageSplit->setFixedHeight(34);
    manageSplit->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Fixed);
    manageSplit->setStyleSheet(
        "QFrame#manageSplit{border:1px solid transparent;background:transparent}"
        "QFrame#manageSplit QPushButton{outline:none;background:transparent;border:0;padding:0;border-radius:16px}"
        "QFrame#manageSplit QPushButton:hover{background:rgba(255,255,255,13)}"
        "QFrame#manageSplit QPushButton:focus{background:rgba(255,255,255,27);color:#89e2cc}"
        "QFrame#manageSplit QPushButton:pressed{background:rgba(255,255,255,32)}"
        "QFrame#manageSplit QPushButton:disabled{background:transparent;color:#94969e}"
        "QFrame#manageSplit QPushButton#manageLibrary{padding:0 6px;border-top-right-radius:0;border-bottom-right-radius:0}"
        "QFrame#manageSplit QPushButton[menuHalf=true]{border-top-left-radius:0;border-bottom-left-radius:0}");
    auto *split = new QHBoxLayout(manageSplit);
    split->setContentsMargins(0,0,0,0);
    split->setSpacing(0);
    manage_ = new QPushButton(glyph("manage",QColor("#eeeef1")),tr("Manage"));
    manage_->setObjectName("manageLibrary");
    manage_->setFixedHeight(32);
    manage_->setIconSize(QSize(15,15));
    manage_->setFocusPolicy(Qt::TabFocus);
    manage_->setCursor(Qt::PointingHandCursor);
    split->addWidget(manage_);
    auto *splitMark = new QWidget;
    splitMark->setFixedSize(1,14);
    splitMark->setStyleSheet("background:rgba(255,255,255,47)");
    split->addWidget(splitMark,0,Qt::AlignVCenter);
    library_actions_ = action(new QPushButton,"chevron",tr("Library actions and manual synchronization"));
    library_actions_->setProperty("menuHalf",true);
    library_actions_->setFixedSize(25,32);
    library_actions_->setFocusPolicy(Qt::TabFocus);
    split->addWidget(library_actions_);
    library->addWidget(manageSplit);
    libraryGroup->addLayout(library);
    library_info_ = new QWidget;
    auto *detailLayout = new QVBoxLayout(library_info_);
    detailLayout->setSpacing(2);
    detailLayout->setContentsMargins(30,3,0,0);
    library_name_ = boundedLabel(12,"#eeeef1",true);
    library_details_ = boundedLabel(11,"#b9bcc7");
    auto *info = new QHBoxLayout;
    library_size_ = label("—",11,"#b9bcc7");
    library_size_->setObjectName("librarySize");
    library_size_->setAccessibleName(tr("Library size"));
    library_size_->setToolTip(tr("Total server size of this library"));
    info->addWidget(library_name_,1);
    info->addWidget(library_size_);
    detailLayout->addLayout(info);
    detailLayout->addWidget(library_details_);
    library_info_->hide();
    libraryGroup->addWidget(library_info_);
    libraryGroup->addSpacing(11);
    storage_mode_ = boundedLabel(11,"#a7b4c8");
    storage_mode_->setObjectName("storageMode");
    libraryGroup->addWidget(storage_mode_);
    auto *storage = new QHBoxLayout;
    storage->setSpacing(3);
    storage_details_ = label({},18,"#eeeef1",true);
    storage_details_->setObjectName("storageUsed");
    storage_total_ = boundedLabel(11,"#bec1cc");
    storage_total_->setContentsMargins(0,5,0,0);
    storage_percentage_ = label({},18,"#89e2cc",true);
    storage_percentage_->setObjectName("storagePercentage");
    storage_percentage_->installEventFilter(this);
    storage->addWidget(storage_details_);
    storage->addWidget(storage_total_,1);
    storage_percentage_->setMaximumWidth(185);
    storage->addWidget(storage_percentage_);
    storage_picker_ = new QToolButton;
    storage_picker_->setIcon(glyph("chevron",QColor("#89e2cc")));
    storage_picker_->setIconSize(QSize(14,14));
    storage_picker_->setFixedSize(18,20);
    storage_picker_->setStyleSheet("QToolButton{padding:0;border-radius:5px;color:#89e2cc}");
    storage_picker_->setAccessibleName(tr("Storage capacity"));
    storage_picker_->setToolTip(tr("Automatic or manual capacity"));
    storage_picker_->setCursor(Qt::PointingHandCursor);
    connect(storage_picker_, &QToolButton::clicked, this, &GlassMainView::showStorageMenu);
    reserveSlot(storage_picker_);
    storage->addWidget(storage_picker_);
    connect(settings, &QPushButton::clicked, this, &GlassMainView::showSettingsMenu);
    libraryGroup->addLayout(storage);
    libraryGroup->addSpacing(3);
    storage_bar_ = new DashboardStorageBar;
    storage_bar_->setStyleSheet("QProgressBar{border:0;background:transparent}");
    storage_bar_->setObjectName("accountUsage");
    storage_bar_->setRange(0,1000);
    storage_bar_->setFixedHeight(7);
    reserveSlot(storage_bar_);
    storage_bar_->setTextVisible(false);
    storage_bar_->setAccessibleName(tr("Account storage usage"));
    libraryGroup->addWidget(storage_bar_);
    libraryGroup->addSpacing(3);
    storage_free_ = boundedLabel(11,"#bec1cc");
    storage_free_->setObjectName("storageFree");
    storage_free_->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
    reserveSlot(storage_free_);
    libraryGroup->addWidget(storage_free_);

    // Redistribute the existing activity padding across the three taller rows.
    auto *middle = section(5,1);
    if(cloud_){
        activity_ = new ServerActivityView;
        middle->addWidget(activity_);
        connect(activity_->collapseButton(),&QToolButton::toggled,this,[this](bool expanded){
            setProperty("recentCollapsed", !expanded);
            updateGeometry();
        });
    }
    auto *bottom = section(9,8,2);
    bottom->setSpacing(6);
    auto *actions = new QHBoxLayout;
    actions->setSpacing(7);
    open_ = new QPushButton(glyph("folder",QColor("#142627")),tr("Open folder"));
    open_->setObjectName("openFolderButton");
    open_->setProperty("primary",true);
    sync_ = new OutlinedButton;
    sync_->setIcon(glyph("plus",QColor("#eeeef1")));
    sync_->setText(tr("Create library"));
    sync_->setObjectName("createLibrary");
    sync_->setToolTip(tr("Choose or drop a local folder here to create a library"));

    for(auto *b:{open_,sync_}){
        b->setStyleSheet("QPushButton{font-size:13px}");
        b->setFixedHeight(32);
        b->setIconSize(QSize(15,15));
        b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        actions->addWidget(b,1);
    }
    errors_ = action(new OutlinedButton,"warning",tr("Sync issues"),32);
    errors_->setFixedWidth(72);
    errors_->setText(tr("Issues"));
    errors_->setObjectName("syncIssues");
    actions->addWidget(errors_);
    bottom->addLayout(actions);
    auto *version = label(QStringLiteral("Seafile %1 · digART Mod " DIGART_MOD_VERSION)
        .arg(QStringLiteral(STRINGIZE(SEAFILE_CLIENT_VERSION))),10,"#a7b4c8");
    version->setObjectName("graphiteVersion");
    version->setFont(dashboardSecondaryFont(version->font()));
    version->setAlignment(Qt::AlignLeft|Qt::AlignVCenter);
    auto *opacity = new QGraphicsOpacityEffect(version);
    opacity->setOpacity(.70);
    version->setGraphicsEffect(opacity);
    auto *footer = new QHBoxLayout;
    footer->setContentsMargins(3,0,0,0);
    footer->addWidget(version);
    bottom->addLayout(footer);

#ifdef GRAPHITE_PREVIEW
    if (!cloud_) {
        setAcceptDrops(false);
        initPreview(middle);
        return;
    }
#endif
    avatar_->setMenu(cloud_->accountView()->mAccountBtn->menu());
    avatar_->setPopupMode(QToolButton::InstantPopup);
    connect(library_path_,&QLabel::linkActivated,this,[this]{
        const QString path=selectedLocalFolder();
        if(!path.isEmpty())openUrl(QUrl::fromLocalFile(path));
    });
    connect(errors_,&QPushButton::clicked,seafApplet->trayIcon(),&SeafileTrayIcon::showIssues);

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
        library_check_.start();
        refresh_failed_ = false;
        libraries_ready_ = seafApplet->accountManager()->currentAccount().isValid();
        cached_libraries_ = false;
        setNotice({});
        queueLibraryUpdate();
    });
    connect(RepoService::instance(), &RepoService::refreshFailed, this, [this](const ApiError&) {
        library_check_.start();
        refresh_failed_ = true;
        cached_libraries_ = libraries_ready_;
        setNotice(libraries_ready_ ? tr("Refresh failed · showing cached libraries")
                                        : tr("Could not load libraries. Try Refresh."));
        queueLibraryUpdate();
    });
    connect(seafApplet->daemonManager(), &DaemonManager::daemonDead, this, [this] {
        daemon_available_ = false; updateAccount(); updateRates(); queueLibraryUpdate();
    });
    connect(seafApplet->daemonManager(), &DaemonManager::daemonRestarted, this, [this] {
        daemon_available_ = true; updateAccount(); updateRates(); queueLibraryUpdate();
    });
    connect(refresh_, &QAction::triggered, this, [this] {
        setNotice(tr("Refreshing libraries..."));
        cloud_->reposTab()->refresh();
        AccountInfoService::instance()->refresh();
        activity_->refresh(true);
    });
    connect(pause_, &QPushButton::clicked, this, [this] {
        const bool previous = seafApplet->settingsManager()->autoSync();
        seafApplet->settingsManager()->setAutoSync(!previous);
        if (seafApplet->settingsManager()->autoSync() == previous)
            setNotice(tr("Check the daemon to change sync."));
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
            setNotice(tr("Library changed. Try Refresh."));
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

void GlassMainView::setLibraryPath(const QString &path, bool active)
{
    static_cast<LibraryPath*>(library_path_)->setPath(path,active);
}

void GlassMainView::setNotice(const QString &text)
{
    setDetail(notice_,text);
    last_sync_->setVisible(text.isEmpty());
    notice_->setVisible(!text.isEmpty());
}

void GlassMainView::resetLibraries()
{
    selected_library_id_.clear();
    library_check_.invalidate();
    libraries_ready_ = false;
    cached_libraries_ = false;
    library_indexes_.clear();
    {
        const QSignalBlocker blocker(libraries_);
        libraries_->clear();
    }
    setNotice(tr("Waiting for library information..."));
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
    block_progress_ = -1;
    last_synchronized_ = 0;
    manage_->setEnabled(daemon_available_ && seafApplet->accountManager()->currentAccount().isValid());
    library_actions_->setEnabled(item != nullptr);
    const QString worktree = QDir::toNativeSeparators(configuredLocalFolder());
    const QFileInfo localFolder(worktree);
    const bool canOpenFolder = item && (!item->localRepo().isValid() || !item->localRepo().worktree_invalid)
        && !worktree.isEmpty() && localFolder.isDir() && localFolder.isReadable();
    open_->setEnabled(canOpenFolder);
    setLibraryPath(worktree,canOpenFolder);
    libraries_->setToolTip(libraries_->currentText());
    if (!item) {
        setDetail(library_name_, libraries_ready_ ? tr("No libraries") : tr("Libraries unavailable"));
        library_state_ = library_name_->text();
        library_tone_.clear();
        library_status_->setToolTip({});
        last_sync_->setToolTip({});
        updateHero();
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
        bool error = false, reviewFolders = false;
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
                if(childLocal.sync_state==LocalRepo::SYNC_STATE_DONE &&
                   (GraphiteIssues::taskReport(childLocal.sync_error_code) ||
                    LastSyncError::instance()->getRepoSyncError(childLocal.id)>=0)) {
                    reviewFolders=true;
                    if(selectiveError.isEmpty())selectiveError=tr("A selected folder has a sync report. Open Issues for details.");
                }
                lastSynchronized = qMax(lastSynchronized, childLocal.last_sync_time);
                if (seafApplet->trayIcon()->pendingFor(childLocal.id)) {
                    error = true;
                    selectiveError = tr("Incoming update pending. Open Issues for details.");
                } else if (childLocal.sync_state == LocalRepo::SYNC_STATE_ERROR) {
                    error = true;
                    if (selectiveError.isEmpty())
                        selectiveError = GraphiteIssues::reason(childLocal.sync_error_code);
                }
            } else if (task.state == "error") {
                error = true;
                if (selectiveError.isEmpty())
                    selectiveError = GraphiteIssues::reason(task.error_code);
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
        } else if (reviewFolders) {
            state=tr("Review sync reports");
            color="#ff8078";
        } else if (active == done) {
            state = active == 1 ? tr("Selective sync \u00B7 1 folder") : tr("Selective sync \u00B7 %1 folders").arg(active);
            color = "#7ad694";
        } else {
            state = tr("Folders waiting");
        }
    }
    else if (local.isValid()) {
        if (seafApplet->trayIcon()->pendingFor(local.id)) state = tr("Incoming update pending");
        else if (!seafApplet->settingsManager()->autoSync() || !local.auto_sync) state = tr("Paused");
        else if (local.sync_state == LocalRepo::SYNC_STATE_ERROR)
            state = GraphiteIssues::inaccessible(local.sync_error_code)?tr("Access problem"):
                GraphiteIssues::isConflict(local.sync_error_code)?tr("File conflict"):GraphiteIssues::category(local.sync_error_code);
        else if (local.sync_state == LocalRepo::SYNC_STATE_DONE) state = tr("Synchronized");
        else { state = local.sync_state_str.isEmpty() ? tr("Status unavailable") : local.sync_state_str; }
        if (local.worktree_invalid) state = tr("Folder unavailable");
        else if (seafApplet->trayIcon()->pendingFor(local.id)) color = "#ff8078";
        else if (local.sync_state == LocalRepo::SYNC_STATE_DONE && seafApplet->settingsManager()->autoSync() && local.auto_sync) color = "#7ad694";
        else if (local.sync_state == LocalRepo::SYNC_STATE_ERROR) color = "#ff8078";
    } else if (item->cloneTask().isValid() && item->cloneTask().isDisplayable()) {
        const CloneTask& task = item->cloneTask();
        state = task.error_str.isEmpty() ? task.state_str : tr("Download error");
        if (!task.error_str.isEmpty()) color = "#ff8078";
    } else state = tr("Not synced locally");
    // Capitalize presentation text without changing the model's translated state.
    if (!state.isEmpty()) state[0] = state.at(0).toUpper();
    library_state_ = state;
    library_tone_ = color;
    if (!cached_libraries_ && daemon_available_ && seafApplet->settingsManager()->autoSync()) {
        if (local.isValid() && local.auto_sync && !local.worktree_invalid &&
            local.sync_state == LocalRepo::SYNC_STATE_ING && local.has_data_transfer && local.rt_state == "data")
            block_progress_ = local.transfer_percentage;
        else if (!local.isValid() && item->cloneTask().isValid()) {
            const auto &task = item->cloneTask();
            if (task.state == "fetch" && task.rt_state == "data" && task.block_total>0 &&
                task.block_done>=0 && task.block_done<=task.block_total) {
                block_progress_ = int(100.0*double(task.block_done)/double(task.block_total));
                library_state_ = tr("Downloading");
            }
        }
    }
    library_status_->setToolTip(!selectiveError.isEmpty() ? selectiveError :
        local.isValid() && local.sync_state==LocalRepo::SYNC_STATE_ERROR ? GraphiteIssues::reason(local.sync_error_code) :
        item->cloneTask().isValid() && item->cloneTask().state=="error" ? GraphiteIssues::reason(item->cloneTask().error_code) : state);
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
    last_synchronized_ = lastSynchronized;
    setDetail(last_sync_, block_progress_ >= 0 ? tr("%1% of transfer blocks").arg(block_progress_) : lastSynchronized > 0
              ? tr("Last synchronized %1").arg(translateCommitTime(lastSynchronized))
              : tr("No local synchronization time available"));
    updateHero();
    library_size_->setText(tr("Library size · %1").arg(dashboardBytes(repo.size)));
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
    const QString scope = account.isValid() ? AccountScope::identity(account) : QString();
    if (avatar_scope_ != scope) {
        avatar_scope_ = scope;
        local_avatar_ = scope.isEmpty() ? QByteArray() : QSettings().value("Graphite/photo/"+scope).toByteArray();
    }
    QPixmap photo;
    if(!local_avatar_.isEmpty()) photo.loadFromData(local_avatar_,"PNG");
    const QIcon avatar = !photo.isNull() ? QIcon(photo) : !account.isValid() || account.username.isEmpty() ? QIcon(":/images/account.png")
        : QIcon(QPixmap::fromImage(AvatarService::instance()->getAvatar(account.username)));
    setAvatar(avatar);
    updateConnection();
    sync_->setEnabled(account.isValid() && daemon_available_ && !account.hasDisableSyncWithAnyFolder());
    refresh_->setEnabled(account.isValid() && daemon_available_);
    updatePauseButton();
}

void GlassMainView::setAvatar(const QIcon &avatar)
{
    // Keep the approved circular avatar, including at fractional/high DPI.
    const qreal ratio = devicePixelRatioF();
    const int side = avatar_->iconSize().width();
    const int pixels = qCeil(side * ratio);
    QPixmap rounded(pixels, pixels);
    rounded.setDevicePixelRatio(ratio);
    rounded.fill(Qt::transparent);
    {
        QPainter painter(&rounded);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addEllipse(QRectF(0, 0, side, side));
        painter.setClipPath(clip);
        painter.drawPixmap(QRect(0, 0, side, side), avatar.pixmap(QSize(pixels, pixels)));
    }
    avatar_->setIcon(QIcon(rounded));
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
    connection_->setText(status.isEmpty()?QString():QStringLiteral("●"));
    connection_->setAccessibleName(status);
    connection_->setToolTip(status.isEmpty() ? QString() : tr("%1 — based on recent API requests for this account; no additional network probe.").arg(status));
    connection_->setProperty("phase",int(ConnectionState::instance()->state(account)));
    connection_->setVisible(!status.isEmpty());
    SecondaryTheme::localStyle(connection_,QString("color:%1;font-size:10px;font-weight:500;background:transparent").arg(color));
    updateHero();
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
        static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton &&
        storage_percentage_->isVisible() && storage_percentage_->isEnabled()) {
        showStorageMenu();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void GlassMainView::editManualStorageCapacity()
{
    const Account account = cloud_ ? seafApplet->accountManager()->currentAccount() : Account{};
    if (cloud_ && !account.isValid()) return;
    const qint64 existing = cloud_ ? manualCapacity(account) : property("previewBudget").toLongLong();
    bool accepted = false;
    const QString input = QInputDialog::getText(cloud_ ? window() : nullptr, tr("Manual storage capacity"),
        tr("Enter the storage budget (e.g. 1 TB or 500 GB). Clear the field to remove it."),
        QLineEdit::Normal, inputCapacityText(existing), &accepted);
    if (!accepted) return;
    const QString trimmed = input.trimmed();
    const qint64 bytes = trimmed.isEmpty() ? -1 : parseCapacityText(trimmed);
    if (!trimmed.isEmpty() && bytes <= 0) {
        QMessageBox::warning(cloud_ ? window() : nullptr, tr("Invalid capacity"), tr("Enter a positive capacity such as 1 TB or 500 GB."));
        return;
    }
#ifdef GRAPHITE_PREVIEW
    if (!cloud_) {
        setProperty("previewBudget", bytes);
        setProperty("previewManual", bytes > 0);
        updateStorage();
        return;
    }
#endif
    if (manualCapacityKey(seafApplet->accountManager()->currentAccount()) != manualCapacityKey(account)) return;
    QSettings settings(QStringLiteral("digART"), QStringLiteral("Seafile-Client"));
    if (bytes > 0) settings.setValue(manualCapacityKey(account), QString::number(bytes));
    else settings.remove(manualCapacityKey(account));
    settings.setValue(manualCapacityKey(account)+ "-override",bytes>0);
    settings.setValue(manualCapacityKey(account)+"-source",bytes>0?"manual":"automatic");
    updateStorage();
}

void GlassMainView::updateStorage()
{
    AccountStorage::Usage reported{-1,-1};
    bool cached = false, available = false, force = false;
    qint64 manual = -1;
#ifdef GRAPHITE_PREVIEW
    if (!cloud_) {
        reported = {property("previewUsed").toLongLong(),property("previewQuota").toLongLong()};
        cached = property("previewCached").toBool();
        available = true;
        force = property("previewManual").toBool();
        if (force) manual = property("previewBudget").toLongLong();
    } else
#endif
    {
        const Account account = seafApplet->accountManager()->currentAccount();
        available = account.isValid();
        if (available) {
            reported = {account.accountInfo.usedStorage,account.accountInfo.totalStorage};
            auto *service = AccountInfoService::instance();
            cached = service->storageCached(account) || service->storageFailed(account)
                || ConnectionState::instance()->state(account) != ConnectionState::Connected;
            const QString key = manualCapacityKey(account);
            const QSettings prefs("digART","Seafile-Client");
            const QString mode = prefs.value(key+"-source").toString();
            if (mode != "automatic" && mode != "volume") {
                manual = manualCapacity(account);
                force = prefs.value(key+"-override",false).toBool();
            }
        }
    }
    const bool hasManual = manual > 0 && (force || reported.quota < 0);
    const auto effective = GraphiteCapacity::select(reported, manual, force);
    QString mode = hasManual ? tr("Manual") : tr("Automatic");
    if (cached && effective.used>=0) mode += tr(" · Cached");
    storage_mode_->setText(available ? tr("Account storage · %1").arg(mode) : tr("Account storage"));
    const QString used = effective.used>=0 ? dashboardBytes(effective.used) : tr("Unavailable");
    const QString total = effective.quota>=0 ? "/ " + dashboardBytes(effective.quota)
                         : effective.unlimited() ? tr("/ Unlimited") : QString();
    const QString percent = effective.hasPercentage()
        ? tr("%1%").arg(effective.percentage(),0,'f',1)
        : effective.quota>=0 ? tr("Options") : tr("Set capacity");
    const qint64 free = effective.remaining();
    const QString details = storage_mode_->text() + " · " + used + " " + total;
    storage_details_->setText(used);
    storage_total_->setText(total);
    SecondaryTheme::localStyle(storage_percentage_,effective.hasPercentage()
        ? "color:#89e2cc;font-size:18px;font-weight:600;background:transparent"
        : "color:#89e2cc;font-size:13px;font-weight:600;background:transparent");
    storage_percentage_->setText(percent);
    storage_percentage_->setAccessibleName(tr("Storage capacity options · %1").arg(percent));
    storage_free_->setText(free>=0 ? tr("%1 available").arg(dashboardBytes(free)) : QString());
    storage_free_->setVisible(free>=0);
    storage_percentage_->setVisible(available);
    storage_picker_->setVisible(available);
    storage_picker_->setProperty("manual", hasManual);
    storage_percentage_->setCursor(Qt::PointingHandCursor);
    storage_percentage_->setToolTip(tr("Storage source and capacity · %1").arg(percent));
    storage_bar_->setVisible(effective.hasPercentage());
    // SEAFILE_STORAGE_COLORS_V1: actual usage percentage, not visual minimum fill.
    const double storagePercent = effective.hasPercentage() ? effective.percentage() : -1.0;
    const QString storageColor = storagePercent >= 90.0 ? QStringLiteral("#ED6060")
        : storagePercent >= 70.0 ? QStringLiteral("#EDA044")
        : QStringLiteral("#89e2cc");
    storage_bar_->setUsage(effective.barValue(),QColor(storageColor));
    const QString explanation = hasManual
        ? tr("Account usage compared with your manual capacity.")
        : reported.unlimited()
            ? tr("Unlimited account quota. Physical server capacity is not exposed by the account API.")
            : reported.quota == 0
                ? tr("Zero account quota. A percentage cannot be calculated with a zero denominator.")
                : tr("Server-reported account usage and quota, across libraries. This is not local disk capacity.");
    const QString tooltip = details + (effective.hasPercentage() ? tr(" · %1 free").arg(dashboardBytes(free)) : QString()) + "\n" + explanation + (cached ? tr(" Showing the last available account values; they may be out of date.") : QString());
    for (auto *field : {storage_mode_,storage_details_,storage_total_,storage_free_})
        field->setToolTip(tooltip);
    storage_bar_->setToolTip(tooltip);
    storage_bar_->setAccessibleDescription(details);
}
void GlassMainView::updateRates()
{
    activity_->updateTimes();
    const qint64 minute = QDateTime::currentSecsSinceEpoch() / 60;
    if (displayed_minute_ != minute && last_synchronized_ > 0 && block_progress_ < 0 &&
        last_sync_->text()!=tr("Open Issues for details"))
        setDetail(last_sync_, tr("Last synchronized %1").arg(translateCommitTime(last_synchronized_)));
    displayed_minute_ = minute;
    // Reevaluate evidence age while the dashboard is visible, using its existing
    // display timer. No new status polling/request loop is introduced.
    const auto phase = ConnectionState::instance()->state(seafApplet->accountManager()->currentAccount());
    if (connection_->property("phase").toInt() != int(phase)) updateConnection();
    const RepoItem *item = selectedLibrary();
    const QString notice=seafApplet->trayIcon()->issueNotice();
    if(errors_->property("issueNotice").toString()!=notice) {
        errors_->setProperty("issueNotice",notice);
        updateHero();
    }
    const bool warning = !notice.isEmpty() || library_tone_=="#ff8078" ||
        phase==ConnectionState::Offline || phase==ConnectionState::AuthenticationRequired;
    if (errors_->property("hasErrors").toBool() != warning) {
        errors_->setProperty("hasErrors", warning);
        errors_->setIcon(glyph("warning", QColor(warning ? "#ffb36d" : "#a9bad0")));
    }
    QString errorTip = tr("Check sync issues and device history");
    if (item && item->localRepo().isValid() && item->localRepo().sync_state == LocalRepo::SYNC_STATE_ERROR)
        errorTip.prepend(GraphiteIssues::reason(item->localRepo().sync_error_code)+"\n");
    else if (!notice.isEmpty()) errorTip.prepend(notice+"\n");
    errors_->setToolTip(errorTip);
    errors_->setVisible(true);
    errors_->setEnabled(true);
    int up = -1, down = -1;
    auto *rpc = seafApplet->rpcClient();
    if (!daemon_available_ || !rpc->isConnected() || rpc->getUploadRate(&up) < 0) up = -1;
    if (!daemon_available_ || !rpc->isConnected() || rpc->getDownloadRate(&down) < 0) down = -1;
    upload_->setText(up >= 0 ? dashboardBytes(up) + "/s" : QString::fromUtf8("—"));
    download_->setText(down >= 0 ? dashboardBytes(down) + "/s" : QString::fromUtf8("—"));
}

void GlassMainView::updatePauseButton()
{
    const bool paused = !seafApplet->settingsManager()->autoSync();
    pause_->setIcon(glyph(paused ? "resumeControl" : "pauseControl", QColor(paused ? "#ffa342" : "#eeeef1")));
    pause_->setToolTip(paused ? tr("Resume automatic sync for all accounts") : tr("Pause automatic sync for all accounts"));
    pause_->setAccessibleName(pause_->toolTip());
    pause_->setEnabled(daemon_available_ && seafApplet->rpcClient()->isConnected());
}

void GlassMainView::populateStorageMenu(QMenu *menu)
{
    menu->setObjectName("storageSourceMenu");
    auto *automatic = menu->addAction(tr("Automatic · account quota"));
    auto *manual = menu->addAction(tr("Manual capacity…"));
    automatic->setCheckable(true);
    manual->setCheckable(true);
    const bool useBudget = storage_picker_->property("manual").toBool();
    automatic->setChecked(!useBudget);
    manual->setChecked(useBudget);
    const QString scope = cloud_ ? manualCapacityKey(seafApplet->accountManager()->currentAccount()) : QString();
    connect(automatic, &QAction::triggered, this, [this,scope] {
        if (cloud_) {
            const Account account = seafApplet->accountManager()->currentAccount();
            if (!account.isValid() || manualCapacityKey(account) != scope) return;
            QSettings prefs("digART","Seafile-Client");
            prefs.setValue(scope+"-override",false);
            prefs.setValue(scope+"-source","automatic");
        } else {
            setProperty("previewManual",false);
        }
        updateStorage();
    });
    connect(manual, &QAction::triggered, this, [this,scope] {
        if (!cloud_ || manualCapacityKey(seafApplet->accountManager()->currentAccount()) == scope)
            editManualStorageCapacity();
    });
}

void GlassMainView::showStorageMenu()
{
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    populateStorageMenu(menu);
    menu->popup(storage_picker_->mapToGlobal(QPoint(storage_picker_->width()-menu->sizeHint().width(), storage_picker_->height())));
}

void GlassMainView::openSettingsPage(const QString &page)
{
#ifdef GRAPHITE_PREVIEW
    if (!cloud_) { showGraphiteSample(this,page); return; }
#endif
    if (page == "Settings") seafApplet->trayIcon()->showSettingsWindow();
    else CloudFolder::configure(window());
}

void GlassMainView::showSettingsMenu()
{
    auto *menu = new QMenu(this);
    menu->setObjectName("graphiteSettingsMenu");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(refresh_);
    menu->addSeparator();
    connect(menu->addAction(tr("Seafile settings…")), &QAction::triggered, this,
            [this] { openSettingsPage("Settings"); });
    connect(menu->addAction(tr("Cloud folder…")), &QAction::triggered, this,
            [this] { openSettingsPage("Cloud folder"); });
    const Account account = cloud_ ? seafApplet->accountManager()->currentAccount() : Account{};
    if (!cloud_ || account.isValid()) {
        populateStorageMenu(menu->addMenu(tr("Storage source")));
        auto *profile=menu->addMenu(tr("Profile photo"));
        const QString photoKey="Graphite/photo/"+AccountScope::identity(account);
        connect(profile->addAction(tr("Use server avatar")),&QAction::triggered,this,[this,photoKey]{
#ifdef GRAPHITE_PREVIEW
            if (!cloud_) { avatar_->setIcon({}); avatar_->setText("LM"); return; }
#endif
            QSettings().remove(photoKey);
            avatar_scope_.clear(); updateAccount();
        });
        connect(profile->addAction(tr("Choose local image…")),&QAction::triggered,this,[this,photoKey]{
#ifdef GRAPHITE_PREVIEW
            if (!cloud_) { avatar_->setText({}); setAvatar(QIcon(":/images/seafile-32.png")); return; }
#endif
            QString file=QFileDialog::getOpenFileName(window(),tr("Profile photo"),{},tr("Images (*.jpg *.jpeg *.png)"));
            if(file.isEmpty())return;
            QImageReader reader(file);
            reader.setAutoTransform(true);
            const auto size=reader.size();
            QImage image;
            if(size.isValid() && qint64(size.width())*size.height()<=32000000 &&
               (reader.format()=="jpeg"||reader.format()=="png"))image=reader.read();
            if(image.isNull()){
                QMessageBox::warning(window(),tr("Photo unavailable"),tr("Choose a JPEG or PNG up to 32 megapixels."));
                return;
            }
            image=image.scaled(96,96,Qt::KeepAspectRatioByExpanding,Qt::SmoothTransformation);
            QBuffer buffer; buffer.open(QIODevice::WriteOnly);
            if(image.copy((image.width()-96)/2,(image.height()-96)/2,96,96).save(&buffer,"PNG")){
                QSettings().setValue(photoKey,buffer.data());
                avatar_scope_.clear(); updateAccount();
            }
        });
    }
    menu->addSeparator();
    auto *appearance = menu->addAction(tr("Appearance…"));
    appearance->setObjectName("appearanceAction");
    appearance->setEnabled(SecondaryTheme::enabled());
    connect(appearance,&QAction::triggered,this,&GlassMainView::editAppearance);
    menu->addSeparator();
    auto *toggle = menu->addAction(library_info_->isHidden() ? tr("Show library details") : tr("Hide library details"));
    connect(toggle,&QAction::triggered,this,[this]{library_info_->setVisible(library_info_->isHidden());});
    connect(menu->addAction(tr("Minimize")),&QAction::triggered,window(),&QWidget::showMinimized);
    auto *actions = menu->addMenu(tr("Tray actions"));
    actions->setObjectName("trayActions");
    // Reuse the tray actions and update their availability only on demand.
    // "Seafile settings…" already opens the same settings window.
    connect(actions,&QMenu::aboutToShow,this,[this,actions]{
#ifdef GRAPHITE_PREVIEW
        if (!cloud_) { populatePreviewTray(actions); return; }
#endif
        auto *trayIcon = seafApplet->trayIcon();
        if (auto *tray = trayIcon->contextMenu()) {
            QMetaObject::invokeMethod(trayIcon,"prepareContextMenu");
            actions->clear();
            for (auto *a : tray->actions()) {
                if (a->isVisible() && a->objectName()!="traySettings") actions->addAction(a);
            }
        }
    });
    if (auto *anchor = findChild<QPushButton *>("graphiteSettings"))
        menu->popup(anchor->mapToGlobal(QPoint(0,anchor->height())));
    else menu->popup(QCursor::pos());
}

void GlassMainView::editAppearance()
{
    using namespace GraphiteAppearance;
    const Options original=current();
    auto live=[this](const Options &options) {
        const auto old=current();
        SecondaryTheme::apply(options);
        static_cast<LibraryPath*>(library_path_)->renderPath();
        if (old.blur!=options.blur || old.glass!=options.glass ||
            (old.transparency==0)!=(options.transparency==0)) applyMaterial();
        update();
        if (!options.glass || !options.transparency) return tr("Opaque surface");
        if (material_mode_=="Opaque fallback") return tr("Glass is unavailable here. The popup uses a solid tint.");
        return material_mode_;
    };
    auto save=[this](const Options &options) {
#ifndef GRAPHITE_PREVIEW
        if (cloud_) {
            QSettings store;
            return GraphiteAppearance::save(store,options);
        }
#else
        Q_UNUSED(options);
#endif
        return true; // The disconnected preview retains only its in-memory palette.
    };
    GraphiteAppearance::Editor editor(cloud_ ? window() : nullptr,live,save,!cloud_);
    const QRect work=screen()->availableGeometry();
    const QRect host=window()->frameGeometry();
    const int beside=host.right()+18;
    const int x=beside+editor.width()<=work.right()?beside:host.left()-editor.width()-18;
    editor.move(qBound(work.left(),x,qMax(work.left(),work.right()-editor.width()-8)),
                qBound(work.top()+30,host.top(),qMax(work.top()+30,work.bottom()-editor.height()-12)));
    if (editor.exec()!=QDialog::Accepted) live(original);
}

void GlassMainView::applyMaterial()
{
#ifdef Q_OS_WIN32
    material_mode_ = qApp->platformName()=="windows"
        ? material(reinterpret_cast<HWND>(window()->winId()), GraphiteAppearance::current())
        : QStringLiteral("Opaque fallback");
#else
    material_mode_ = "Opaque fallback";
#endif
    if(auto *b=findChild<QPushButton *>("graphiteSettings")) b->setToolTip(tr("Settings and actions")+" · "+material_mode_);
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
    // Brief tray openings restart the service timer. Refresh once if its last
    // observation is overdue, retaining the existing retry interval and RPC guard.
    if (!library_check_.isValid() || library_check_.elapsed() >= (refresh_failed_ ? 10000 : 300000)) {
        library_check_.start();
        RepoService::instance()->refresh();
    }
    AccountInfoService::instance()->refresh(); // gated by account freshness and in-flight state
    updateAccount();
    rates_timer_->start();
    updateRates();
    updateLibraries();
    applyMaterial();
    syncCaptionButtons();
}

void GlassMainView::hideEvent(QHideEvent *event)
{
    if (!cloud_) { QWidget::hideEvent(event); return; }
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
    const auto &appearance=GraphiteAppearance::current();
    QColor bg=GraphiteAppearance::tintColor(appearance);
    bg.setAlphaF(material_mode_=="Opaque fallback" ? 1. : 1.-appearance.transparency/100.);
    p.setBrush(bg);
    p.setPen(appearance.light()?QColor(42,63,84,82):QColor(210,218,231,68));
    p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 16, 16);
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
        event->accept();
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
    if (!cloud_) return;
    cloud_->createLibraryFromFolder(path);
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void GlassMainView::updateHero()
{
    QString state = library_state_;
    QString icon = "clock";
    QColor color("#b9bcc7");
    const auto phase = ConnectionState::instance()->state(seafApplet->accountManager()->currentAccount());
    int percent = block_progress_;
    if (!daemon_available_ || !seafApplet->rpcClient()->isConnected()) {
        state = tr("Daemon unavailable"); color = "#ff928b"; icon = "warning"; percent = -1;
    } else if (phase == ConnectionState::AuthenticationRequired || phase == ConnectionState::Offline) {
        state = phase==ConnectionState::Offline ? tr("Offline") : tr("Sign in required");
        color="#eeae5c"; icon="warning"; percent=-1;
    } else if (!seafApplet->settingsManager()->autoSync()) {
        state=tr("Sync paused"); icon="pause"; color="#eeae5c"; percent=-1;
    } else if (phase == ConnectionState::Connecting) {
        state = tr("Connecting"); icon="refresh"; percent=-1;
    } else if (library_tone_=="#ff8078") {
        icon="warning"; color="#ff928b";
    } else if(cached_libraries_) {
        state=tr("Refresh failed"); icon="warning"; color="#eeae5c"; percent=-1;

    } else if(library_tone_=="#7ad694") {
        const auto review=seafApplet->trayIcon()->issueNotice();
        const auto *item=selectedLibrary();
        const bool flagged=item && review.isEmpty() && (GraphiteIssues::taskReport(item->localRepo().sync_error_code) ||
            LastSyncError::instance()->getRepoSyncError(item->repo().id)>=0);
        if(!review.isEmpty() || flagged || phase==ConnectionState::Unknown) {
            state=!review.isEmpty()?review:flagged?tr("Review sync reports"):tr("Status unavailable");
            icon="warning"; color="#ffbb77";
            library_status_->setToolTip(tr("Open Issues to check the latest device reports."));
        } else {
            icon="check"; color="#89e2cc";
            library_status_->setToolTip(state);
        }
    } else if(state==tr("Paused")||state==tr("Folders paused")) {
        icon="pause"; color="#eeae5c";
    } else if (percent>=0 || library_tone_=="#609ef0" ||
               (selectedLibrary() && selectedLibrary()->localRepo().sync_state==LocalRepo::SYNC_STATE_ING)) {
        color="#89e2cc"; icon="refresh";
    }
    if (state.isEmpty()) state=tr("Status unavailable");
    ring_->showStatus(icon,color,percent);
    library_status_->setText(state);
    if (icon=="warning" && percent<0 && notice_->isHidden()) {
        last_sync_->setText(tr("Open Issues for details"));
    } else if (percent<0 && block_progress_>=0) last_sync_->setText(tr("Progress unavailable"));
    else if(percent<0 && last_synchronized_>0 && last_sync_->text()==tr("Open Issues for details"))
        setDetail(last_sync_,tr("Last synchronized %1").arg(translateCommitTime(last_synchronized_)));
    if (percent>=0) {
        const QString progress=tr("%1% of blocks").arg(percent);
        const auto fm=last_sync_->fontMetrics();
        const int space = qMax(50,last_sync_->width()-fm.horizontalAdvance(" · "+progress));
        last_sync_->setText(fm.elidedText(libraries_->currentText(),Qt::ElideMiddle,space)+" · "+progress);
    }
    progress_->setVisible(percent>=0);
    if(percent>=0)progress_->setValue(percent);
}

#ifdef GRAPHITE_PREVIEW
#include "../../tests/graphite-preview.inc"
#endif
