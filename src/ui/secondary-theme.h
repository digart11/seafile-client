#ifndef SEAFILE_SECONDARY_THEME_H
#define SEAFILE_SECONDARY_THEME_H

#include <QApplication>
#include <QWidget>
#include "graphite-appearance.h"

#ifdef Q_OS_WIN
#include <QDialog>
#include <QEvent>
#include <QFile>
#include <QFont>
#include <QMenu>
#include <QPalette>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#endif

namespace SecondaryTheme {

// Local styles are reused by the real dashboard, the offline build, Issues
// and older dialogs. Retain their source so successive edits never remap
// an already themed color. The app-level theme stays outside the popup.
inline void localStyle(QWidget *widget, const QString &original)
{
    const QString sheet = GraphiteAppearance::css(original);
    widget->setProperty("_graphiteSource",original);
    widget->setProperty("_graphiteRendered",sheet);
    if (widget->styleSheet()!=sheet) widget->setStyleSheet(sheet);
}
inline void retint(QWidget *widget)
{
    const auto current=widget->styleSheet();
    if (current.isEmpty() || (!current.contains('#') && !current.contains("rgba("))) return;
    const bool known=widget->property("_graphiteRendered").toString()==current;
    localStyle(widget,known ? widget->property("_graphiteSource").toString() : current);
}

#ifdef Q_OS_WIN
inline bool enabled()
{
    static const bool useTheme = [] {
        HIGHCONTRASTW contrast = {};
        contrast.cbSize = sizeof(contrast);
        return SystemParametersInfoW(SPI_GETHIGHCONTRAST, contrast.cbSize, &contrast, 0)
            && !(contrast.dwFlags & HCF_HIGHCONTRASTON);
    }();
    return useTheme;
}

inline void surfacePalette(QWidget *widget)
{
    QPalette palette = widget->palette();
    const QColor text=GraphiteAppearance::color(QColor("#EEEEF1"));
    palette.setColor(QPalette::Window, GraphiteAppearance::color(QColor("#202228")));
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Base, GraphiteAppearance::color(QColor("#191B20")));
    palette.setColor(QPalette::AlternateBase, GraphiteAppearance::color(QColor("#24272D")));
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Button, GraphiteAppearance::color(QColor("#30333A")));
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::Light, GraphiteAppearance::color(QColor("#56657A")));
    palette.setColor(QPalette::Midlight, GraphiteAppearance::color(QColor("#46566B")));
    palette.setColor(QPalette::Mid, GraphiteAppearance::color(QColor("#3F434C")));
    palette.setColor(QPalette::Dark, GraphiteAppearance::color(QColor("#191B20")));
    palette.setColor(QPalette::Shadow, GraphiteAppearance::color(QColor("#11151B")));
    palette.setColor(QPalette::BrightText, GraphiteAppearance::color(QColor("#FF8078")));
    palette.setColor(QPalette::Link, GraphiteAppearance::color(QColor("#89E2CC")));
    palette.setColor(QPalette::LinkVisited, GraphiteAppearance::color(QColor("#B9AEF0")));
    palette.setColor(QPalette::Highlight, GraphiteAppearance::color(QColor("#33544F")));
    palette.setColor(QPalette::HighlightedText, text);
    palette.setColor(QPalette::PlaceholderText, GraphiteAppearance::color(QColor("#B4B8C5")));
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        palette.setColor(QPalette::Disabled, role, GraphiteAppearance::color(QColor("#A1A9B7")));
    widget->setPalette(palette);
}

inline void caption(QDialog *dialog)
{
    const auto window = reinterpret_cast<HWND>(dialog->winId());
    auto native=[](const QColor &original) {
        const auto c=GraphiteAppearance::color(original);
        return RGB(c.red(),c.green(),c.blue());
    };
    const COLORREF bg=native(QColor("#202228")), fg=native(QColor("#eeeef1"));
    DwmSetWindowAttribute(window,DWMWA_CAPTION_COLOR,&bg,sizeof(bg));
    DwmSetWindowAttribute(window,DWMWA_TEXT_COLOR,&fg,sizeof(fg));
}

class WindowTheme : public QObject {
public:
    explicit WindowTheme(QApplication& app) : QObject(&app) {}

protected:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() != QEvent::Polish && event->type() != QEvent::Show)
            return false;
        auto* dialog = qobject_cast<QDialog*>(object);
        auto *widget=qobject_cast<QWidget*>(object);
        if (!widget) return false;
        // Late-created rows in Issues enter their parent window after Polish.
        if (!(GraphiteAppearance::current()==GraphiteAppearance::Options{}) && !widget->styleSheet().isEmpty())
            retint(widget);
        if (event->type()==QEvent::Show) {
            if (dialog && dialog->isWindow()) caption(dialog);
            return false;
        }
        const bool surface = dialog || qobject_cast<QMenu*>(widget);
        // With application QSS, changing a window's font during Polish does
        // not propagate to all child controls. Scope the floor to this window.
        if (!surface && !qobject_cast<QDialog*>(widget->window()) &&
            !qobject_cast<QMenu*>(widget->window()))
            return false;

        QFont font = widget->font();
        if (surface)
            font.setFamily(QStringLiteral("Segoe UI"));
        // Menus and dialogs are separate windows. Keep larger system/user fonts
        // and leave the dashboard, application defaults and explicit titles alone.
        if (font.pixelSize() > 0)
            font.setPixelSize(qMax(15, font.pixelSize()));
        else
            font.setPointSizeF(qMax(11.0, font.pointSizeF()));
        if (font != widget->font())
            widget->setFont(font);
        if (!surface)
            return false;

        surfacePalette(widget);
        return false;
    }
};

inline void install(QApplication& app)
{
    if (!enabled())
        return;
    // Use Qt's application-owned file and confirmation dialogs on Windows.
    app.setAttribute(Qt::AA_DontUseNativeDialogs);
    app.installEventFilter(new WindowTheme(app));
    QFile stylesheet(":/qt-secondary.css");
    if (stylesheet.open(QIODevice::ReadOnly | QIODevice::Text))
        app.setStyleSheet(QString::fromUtf8(stylesheet.readAll()));
}
inline void apply(const GraphiteAppearance::Options &options)
{
    using namespace GraphiteAppearance;
    if (!enabled() || current()==options) return;
    const auto previous=palette().map;
    palette()=Palette(options);
    // Most transparency changes, and all blur-only changes, can use the
    // existing stylesheet. The popup still repaints its backdrop immediately.
    if (previous==palette().map) return;

    const QString sheet=qApp->styleSheet();
    const QString source=qApp->property("_graphiteRendered").toString()==sheet
        ? qApp->property("_graphiteSource").toString() : sheet;
    const auto start=source.indexOf("/* Windows secondary surfaces.");
    const QString output=start<0 ? source : source.left(start)+css(source.mid(start));
    qApp->setProperty("_graphiteSource",source);
    qApp->setProperty("_graphiteRendered",output);
    if (sheet!=output) qApp->setStyleSheet(output);
    QList<QPointer<QWidget>> all;
    for (auto *w:QApplication::allWidgets()) all.push_back(w);
    for (const auto &guard:all) {
        auto *widget=guard.data();
        if (!widget) continue;
        if (!widget->styleSheet().isEmpty()) retint(widget);
        if (auto *dialog=qobject_cast<QDialog*>(widget)) {
            surfacePalette(dialog);
            if (dialog->isWindow() && dialog->isVisible()) caption(dialog);
        } else if (qobject_cast<QMenu*>(widget)) surfacePalette(widget);
        widget->update();
    }
}
#else
inline bool enabled() { return false; }
inline void apply(const GraphiteAppearance::Options&) {}
inline void install(QApplication&) {}
#endif

}

#endif
