#ifndef SEAFILE_CLIENT_RPC_CLONE_TASK_H
#define SEAFILE_CLIENT_RPC_CLONE_TASK_H

#include <QString>
#include <QMetaType>

struct _GObject;

class CloneTask {
public:
    QString repo_id;
    QString repo_name;
    QString worktree;
    QString state;
    QString rt_state;
    QString error_str;
    int error_code = 0;

    QString state_str;
    qint64 block_done = 0;
    qint64 block_total = 0;

    int fs_objects_done = 0;
    int fs_objects_total = 0;

    int checkout_done = 0;
    int checkout_total = 0;

    static CloneTask fromGObject(_GObject *obj);

    void translateStateInfo();

    bool isCancelable() const;
    bool isRemovable() const;
    bool isDisplayable() const;
    bool isSuccessful() const { return state == "done"; }

    bool isValid() const { return !repo_id.isEmpty(); }

    bool operator==(const CloneTask& rhs) const {
        return repo_id == rhs.repo_id
            && repo_name == rhs.repo_name
            && worktree == rhs.worktree
            && state_str == rhs.state_str
            && error_code == rhs.error_code
            && error_str == rhs.error_str;
    }

    bool operator!=(const CloneTask& rhs) const {
        return !(*this == rhs);
    }

private:
    QString calcProgress(int64_t done, int64_t total);
};

#endif // SEAFILE_CLIENT_RPC_CLONE_TASK_H
