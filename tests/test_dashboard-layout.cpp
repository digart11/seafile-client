#include "../src/ui/dashboard-layout.h"
#include "../src/account-storage.h"
#include "../src/ui/secondary-theme.h"
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>
#include <functional>
namespace {
void check(bool value, const char *message) { if (!value) throw std::runtime_error(message); }
void settle() {
    for (int i = 0; i < 12; ++i) {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QCoreApplication::processEvents();
    }
}
struct Dashboard : QWidget {
    DashboardScrollArea *scroll;
    RecentFilesSection *recent;
    CompactStorageRow *storage;
    QListWidget *rows;
    QLabel *hint;
    QWidget *library, *transfers;
    Dashboard() {
        setMinimumSize(460, 480);
        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(12, 10, 12, 10); root->setSpacing(10);
        auto *header = new QLabel("Header fixture"); header->setFixedHeight(123); root->addWidget(header);
        scroll = new DashboardScrollArea; root->addWidget(scroll, 1);
        library = new QWidget;
        library->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        auto *lib = new QVBoxLayout(library);
        lib->setContentsMargins(12,12,12,12);
        auto *name = new QLabel("Selected library"); name->setMinimumHeight(32); lib->addWidget(name);
        auto *details = new QLabel("Last synchronized just now"); lib->addWidget(details);
        storage = new CompactStorageRow; lib->addWidget(storage);
        storage->details->setText("15.2 GB used · No quota"); storage->bar->setValue(0); storage->percentage->hide();
        transfers = new QWidget;
        auto *transferLayout = new QHBoxLayout(transfers);
        for (const QString& caption : {QString("Upload"), QString("Download")}) {
            auto *card = new QLabel(caption + "\n0 B/s"); card->setMinimumHeight(64); transferLayout->addWidget(card);
        }
        lib->addWidget(transfers); scroll->bodyLayout()->addWidget(library);
        recent = new RecentFilesSection;
        rows = new QListWidget;
        rows->setStyleSheet("QListWidget{border:0;padding:0}");
        rows->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        rows->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        for (int i = 0; i < 3; ++i) {
            auto *row = new QListWidgetItem(QString("Activity fixture %1").arg(i), rows);
            row->setSizeHint(QSize(0,34));
        }
        rows->setFixedHeight(3*34); recent->bodyLayout->addWidget(rows);
        hint = new QLabel; hint->setWordWrap(true); recent->bodyLayout->addWidget(hint); hint->hide();
        scroll->bodyLayout()->addWidget(recent);
        auto *actions = new QPushButton("Existing actions fixture"); actions->setMinimumHeight(38);
        scroll->bodyLayout()->addWidget(actions);
        auto *drop = new QLabel("Existing drop area fixture"); drop->setMinimumHeight(42); scroll->bodyLayout()->addWidget(drop);
        scroll->bodyLayout()->addWidget(new QLabel("Existing footer fixture"));
    }
    int preferredHeight() const { return 20 + 123 + 10 + scroll->preferredHeight(width()-24); }
    void verifyRows() {
        check(recent->toggle->isChecked() && rows->isVisible(), "expanded rows visible");
        check(rows->height() == 102 && rows->count() == 3, "all three rows retained");
        for (int i = 0; i < rows->count(); ++i)
            check(rows->viewport()->rect().contains(rows->visualItemRect(rows->item(i))), "complete row fits list viewport");
    }
};
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    int passed = 0, failed = 0;
    auto test = [&](const char *name, const std::function<void()>& body) {
        try { body(); ++passed; std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& error) { ++failed; std::cerr << "FAIL " << name << ": " << error.what() << '\n'; }
    };
    test("Expanded three-row list at minimum dashboard dimensions", [] {
        Dashboard d; d.resize(460,480); d.show(); settle(); d.verifyRows();
        d.scroll->ensureWidgetVisible(d.recent); settle(); d.verifyRows();
        check(d.scroll->viewport()->rect().contains(QRect(d.rows->mapTo(d.scroll->viewport(), QPoint()), d.rows->size())),
              "all rows can be brought fully into the dashboard viewport");
        check(d.scroll->horizontalScrollBar()->maximum() == 0, "no horizontal scrolling");
        check(d.scroll->widget()->height() >= d.scroll->preferredHeight(d.scroll->viewport()->width()), "body never compressed");
    });
    test("Preferred height fits visible content without a vertical scrollbar", [] {
        Dashboard d; d.resize(510,800); d.show(); settle(); d.resize(510,d.preferredHeight()); settle(); d.verifyRows();
        check(d.scroll->verticalScrollBar()->maximum() == 0, "natural content fits");
        check(d.scroll->widget()->height() == d.scroll->viewport()->height(), "no oversized placeholder");
    });
    test("Manual larger size survives collapse and expansion", [] {
        Dashboard d; d.resize(650,1000); d.show(); settle(); QSize chosen = d.size();
        int preferred = d.preferredHeight(); d.recent->toggle->click(); settle();
        check(!d.rows->isVisible() && d.recent->viewAll->isVisible(), "collapsed body only");
        check(d.preferredHeight() < preferred && d.size() == chosen, "preferred size changes, manual size retained");
        d.recent->toggle->click(); settle(); d.verifyRows(); check(d.size() == chosen, "manual size retained after expansion");
    });
    test("Routine refresh keeps selected window size and disclosure state", [] {
        Dashboard d; d.resize(510,540); d.show(); settle(); QSize chosen = d.size();
        d.recent->toggle->click(); settle();
        d.rows->item(0)->setText("Refreshed fixture"); d.rows->setVisible(true); d.rows->setFixedHeight(102); settle();
        check(!d.rows->isVisible() && !d.recent->toggle->isChecked() && d.size() == chosen, "refresh does not expand or resize");
        d.recent->toggle->click(); settle(); d.verifyRows();
    });
    test("View all remains independent in collapsed mode", [] {
        Dashboard d; int count = 0;
        QObject::connect(d.recent->viewAll, &QPushButton::clicked, [&] { ++count; });
        d.show(); settle(); d.recent->toggle->click(); d.recent->viewAll->click();
        check(count == 1 && !d.recent->toggle->isChecked(), "View all action preserved");
    });
    test("Keyboard disclosure and sensible focus", [] {
        Dashboard d; d.show(); settle(); d.recent->toggle->setFocus();
        check(d.recent->toggle->focusPolicy() == Qt::StrongFocus, "keyboard focus enabled");
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
        QKeyEvent release(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
        QApplication::sendEvent(d.recent->toggle, &press); QApplication::sendEvent(d.recent->toggle, &release); settle();
        check(!d.recent->toggle->isChecked() && d.recent->toggle->arrowType() == Qt::RightArrow, "Space collapses");
        check(d.recent->toggle->accessibleName().contains("Expand"), "accessible action updated");
    });
    test("Filtered entries cannot leave a blank header-only expanded section", [] {
        const QString text = RecentFilesSection::hint(0, true, true, {});
        check(!text.isEmpty() && text.contains("View all"), "truthful filtered-state message");
        Dashboard d; d.rows->clear(); d.rows->hide(); d.rows->setFixedHeight(0);
        d.hint->setText(text); d.hint->show(); d.show(); settle();
        check(d.hint->isVisible() && d.recent->body->isVisible(), "expanded filtered hint visible");
    });
    test("Loading, empty and failed history messages remain available", [] {
        check(!RecentFilesSection::hint(0,false,false,{}).isEmpty(), "not loaded");
        check(!RecentFilesSection::hint(0,false,true,{}).isEmpty(), "empty history");
        check(RecentFilesSection::hint(0,false,true,"Failed") == "Failed", "error message");
        check(RecentFilesSection::hint(3,true,true,"Refreshing").isEmpty(), "existing rows retained during refresh");
    });
    test("Compact quota storage is above transfers and does not span the island", [] {
        Dashboard d; AccountStorage::Usage usage{25,100};
        d.storage->details->setText("25 GB used of 100 GB quota · 75 GB remaining");
        d.storage->percentage->setText("25.0% used"); d.storage->percentage->show(); d.storage->bar->setValue(usage.barValue());
        d.resize(460,650); d.show(); settle();
        check(d.storage->bar->value() == 250 && d.storage->percentage->isVisible(), "real quota fill");
        check(d.storage->bar->width() >= d.library->width() - 35, "full-width storage bar");
        check(d.storage->geometry().bottom() < d.transfers->geometry().top(), "storage above transfer cards");
        check(d.storage->details->geometry().width() > 0 && d.storage->height() >= d.storage->minimumSizeHint().height(), "storage not clipped");
    });
    test("No-quota storage has actual usage, no percentage and no invented fill", [] {
        Dashboard d; d.resize(460,650); d.show(); settle();
        check(d.storage->details->text().contains("15.2 GB used") && d.storage->details->text().contains("No quota"), "usage retained");
        check(d.storage->bar->value() == 0 && !d.storage->percentage->isVisible(), "no fake percentage");
        check(d.storage->bar->palette().color(QPalette::Base).isValid(), "bar has valid rendering palette");
    });
#ifdef Q_OS_WIN
    if (SecondaryTheme::enabled()) {
        test("Windows dark theme covers dialogs and menus while preserving dashboard widgets", [&] {
            const auto arguments = app.arguments();
            const QString stylesheet = arguments.size() > 1 ? arguments.at(1) : QStringLiteral("qt-secondary.css");
            QFile source(stylesheet);
            check(source.open(QIODevice::ReadOnly), "read production secondary stylesheet");
            Dashboard dashboard;
            dashboard.show();
            settle();
            const QColor dashboardBase = dashboard.rows->palette().color(QPalette::Base);
            const int recentHeight = dashboard.rows->height();

            SecondaryTheme::install(app);
            app.setStyleSheet(QString::fromUtf8(source.readAll()));
            QDialog dialog(&dashboard);
            auto* layout = new QVBoxLayout(&dialog);
            auto* password = new QLineEdit;
            password->setEchoMode(QLineEdit::Password);
            layout->addWidget(password);
            dialog.show();
            settle();
            check(dialog.grab().toImage().pixelColor(2, 2) == QColor("#1C222C"), "dialog renders the shared dark background");
            check(password->palette().color(QPalette::Base) == QColor("#151B23") &&
                      password->echoMode() == QLineEdit::Password && password->focusPolicy() == Qt::StrongFocus,
                  "password field keeps masking and keyboard focus on the dark input surface");
            QMenu menu(&dashboard);
            menu.addAction("Menu fixture");
            menu.ensurePolished();
            check(menu.palette().color(QPalette::WindowText) == QColor("#EDF2F8"), "dashboard menu uses the shared text palette");

            QTemporaryDir temp;
            check(temp.isValid(), "create a disposable folder picker location");
            QFileDialog picker(&dialog, "Choose folder", temp.path());
            picker.setFileMode(QFileDialog::Directory);
            picker.show();
            settle();
            check(app.testAttribute(Qt::AA_DontUseNativeDialogs) &&
                      picker.findChild<QLineEdit*>(QStringLiteral("fileNameEdit")),
                  "folder selection uses the themed Qt dialog");
            check(dashboard.rows->palette().color(QPalette::Base) == dashboardBase &&
                      dashboard.rows->height() == recentHeight && dashboard.rows->count() == 3,
                  "theme leaves dashboard activity palette and geometry intact");
        });
    }
#endif
    std::cout << passed << " passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
