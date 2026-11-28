#ifndef SEAFILE_SECONDARY_THEME_H
#define SEAFILE_SECONDARY_THEME_H

#include <QApplication>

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

#ifdef Q_OS_WIN
inline bool enabled()
{
    static const bool useTheme = [] {
        HIGHCONTRASTW contrast = {};
        contrast.cbSize = sizeof(contrast);
        return !SystemParametersInfoW(SPI_GETHIGHCONTRAST, contrast.cbSize, &contrast, 0)
            || !(contrast.dwFlags & HCF_HIGHCONTRASTON);
    }();
    return useTheme;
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
        if (event->type() == QEvent::Show) {
            if (dialog && dialog->isWindow()) {
                const auto window = reinterpret_cast<HWND>(dialog->winId());
                const COLORREF caption = RGB(28, 34, 44);
                const COLORREF text = RGB(237, 242, 248);
                DwmSetWindowAttribute(window, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
                DwmSetWindowAttribute(window, DWMWA_TEXT_COLOR, &text, sizeof(text));
            }
            return false;
        }

        QWidget* widget = dialog;
        if (!widget)
            widget = qobject_cast<QMenu*>(object);
        if (!widget)
            return false;

        QFont font = widget->font();
        font.setFamily(QStringLiteral("Segoe UI"));
        widget->setFont(font);

        QPalette palette = widget->palette();
        const QColor text("#EDF2F8");
        palette.setColor(QPalette::Window, QColor("#1C222C"));
        palette.setColor(QPalette::WindowText, text);
        palette.setColor(QPalette::Base, QColor("#151B23"));
        palette.setColor(QPalette::AlternateBase, QColor("#202A36"));
        palette.setColor(QPalette::Text, text);
        palette.setColor(QPalette::Button, QColor("#344050"));
        palette.setColor(QPalette::ButtonText, text);
        palette.setColor(QPalette::Light, QColor("#56657A"));
        palette.setColor(QPalette::Midlight, QColor("#46566B"));
        palette.setColor(QPalette::Mid, QColor("#414C5B"));
        palette.setColor(QPalette::Dark, QColor("#151B23"));
        palette.setColor(QPalette::Shadow, QColor("#11151B"));
        palette.setColor(QPalette::BrightText, QColor("#FF8078"));
        palette.setColor(QPalette::Link, QColor("#82B5FA"));
        palette.setColor(QPalette::LinkVisited, QColor("#B9AEF0"));
        palette.setColor(QPalette::Highlight, QColor("#384C63"));
        palette.setColor(QPalette::HighlightedText, text);
        palette.setColor(QPalette::PlaceholderText, QColor("#A5B4C7"));
        for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
            palette.setColor(QPalette::Disabled, role, QColor("#8593A4"));
        widget->setPalette(palette);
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
#else
inline void install(QApplication&) {}
#endif

}

#endif
