#include <QDialog>
#include <QUrl>
#include <QString>

#include "account.h"
#include "ui_download-repo-dialog.h"
#include "api/server-repo.h"

class RepoDownloadInfo;
class ApiError;

class DownloadRepoDialog : public QDialog,
                           public Ui::DownloadRepoDialog
{
    Q_OBJECT
public:
    DownloadRepoDialog(const Account& account,
                       const ServerRepo& repo,
                       const QString& password,
                       QWidget *parent=0);

    void setMergeWithExisting(const QString& localPath);
    void setResyncMode();

private slots:
    void onOkBtnClicked();
    void chooseDirAction();
    void onDownloadRepoRequestSuccess(const RepoDownloadInfo& info);
    void onDownloadRepoRequestFailed(const ApiError& error);
    void switchMode();
    void startResync();

private:
    Q_DISABLE_COPY(DownloadRepoDialog);

    bool validateDestination(QString* worktree, QString* error) const;
    bool hasExistingContents(const QString& worktree) const;
    void updateDestinationPreview();
    void setAllInputsEnabled(bool enabled);
    void setDirectoryText(const QString& path);
    void updateSyncMode();

    ServerRepo repo_;
    Account account_;

    bool manual_merge_mode_ = false;
    bool resync_mode_ = false;
    bool merge_confirmed_ = false;
    QString original_worktree_;
    QString previewed_worktree_;
    QString submitted_worktree_;
};
