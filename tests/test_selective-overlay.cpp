#include "../src/selective-overlay.h"

#include <QCoreApplication>
#include <iostream>

using namespace SelectiveOverlay;

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    auto check = [&failures](bool ok, const char* description) {
        std::cout << (ok ? "PASS " : "FAIL ") << description << '\n';
        if (!ok)
            ++failures;
    };

    const QString root = "C:/Test/Library";
    const QString selected = childPath(root, "/Nested/Selected");
    check(selected == root + "/Nested/Selected", "selected folder path comes from its configured server path");
    check(matchesWorktree(selected, "c:\\TEST\\Library\\Nested\\Selected"),
          "match the registered child using Windows path conventions");
    check(!matchesWorktree(selected, root + "/Nested/Excluded") &&
              !matchesWorktree(selected, root + "-other/Nested/Selected"),
          "ignore excluded folders and registrations at other destinations");
    check(childPath(root, "/../Outside").isEmpty() && childPath(root, "/").isEmpty() &&
              childPath(root, "relative").isEmpty(), "accept only a child strictly below the library root");
    check(acceptsStatusRequest({}, true) && !acceptsStatusRequest({}, false) &&
              !acceptsStatusRequest("/Nested/Selected", true), "aggregate applies to the root directory only");

    const QString account = accountKey("https://example.test", "member");
    check(rootId(account, "library", root) == rootId(account, "library", root.toUpper()),
          "root route is stable across Windows path casing");
    check(rootId(account, "library", root) != rootId(account, "library", root + "New") &&
              rootId(account, "library", root) != rootId(account, "other", root) &&
              rootId(account, "library", root) != rootId(accountKey("https://other.test", "member"), "library", root),
          "a moved root, different library, or different account has a distinct configuration identity");
    check(routeId(root) == routeId(root.toUpper()) && routeId(root) != routeId(root + "New"),
          "one shell route per destination, independent of remembered library ownership");

    check(aggregate(Status::Synced, Status::Synced) == Status::Synced, "all selected jobs synchronized");
    check(aggregate(Status::Synced, Status::Waiting) == Status::Waiting, "waiting job prevents green");
    check(aggregate(Status::Synced, Status::Syncing) == Status::Syncing, "active job prevents green");
    check(aggregate(Status::Synced, Status::Paused) == Status::Paused, "paused job prevents green");
    check(aggregate(Status::Syncing, Status::Error) == Status::Error, "error wins over active work");
    check(aggregate(Status::Synced, Status::Disconnected) == Status::Synced, "disconnected job contributes no status");
    check(applyAvailability(Status::Synced, false) == Status::Offline &&
              applyAvailability(Status::Error, false) == Status::Error &&
              applyAvailability(Status::Disconnected, false) == Status::Disconnected, "offline suppresses stale green");
    check(ipcStatus(Status::Synced) == "synced" && ipcStatus(Status::Waiting) == "none" &&
              ipcStatus(Status::Offline) == "cloud" && ipcStatus(Status::Paused) == "paused" &&
              ipcStatus(Status::Syncing) == "syncing" && ipcStatus(Status::Error) == "error" &&
              ipcStatus(Status::Disconnected) == "none", "use existing shell status tokens");
    return failures ? 1 : 0;
}
