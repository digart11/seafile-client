#ifndef SEAFILE_SERVER_ACTIVITY_VIEW_H
#define SEAFILE_SERVER_ACTIVITY_VIEW_H

#include <QWidget>
#include <QPointer>
#include <QElapsedTimer>
#include "account.h"
#include "api/event.h"

class QLabel;
class QPushButton;
class QListWidget;
class QDialog;
class GetEventsRequestV2;
class RecentFilesSection;
class QToolButton;

// Bounded, account-scoped server history. Never claims local transfer completion.
class ServerActivityView : public QWidget {
public:
    explicit ServerActivityView(QWidget *parent = nullptr);
    void updateTimes();
    void refresh(bool force = false);
    QToolButton *collapseButton() const;
protected:
    void showEvent(QShowEvent *event) override;
private:
    void reset();
    void fetchPage(int page);
    void render();
    void fillList(QListWidget *list, int limit);
    void showAll();
    void installActions(QListWidget *list);
    void openFile(const SeafEvent& event);
    QString localPath(const SeafEvent& event, bool *available, QString *localRoot = nullptr) const;
    bool currentAccountMatches() const;
    Account account_;
    std::vector<SeafEvent> entries_;
    QPointer<GetEventsRequestV2> request_;
    QElapsedTimer fetched_;
    quint64 generation_ = 0;
    int next_page_ = 1;
    bool unavailable_ = false;
    bool received_ = false;
    QString status_;
    QListWidget *recent_;
    RecentFilesSection *section_;
    QLabel *hint_;
    QLabel *scope_;
    QPushButton *view_all_;
    QPointer<QDialog> dialog_;
    QPointer<QListWidget> full_list_;
    QPointer<QLabel> full_status_;
    QPointer<QPushButton> more_;
};
#endif
