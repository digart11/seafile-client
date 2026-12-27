#include <jansson.h>

#include <vector>

#include "utils/translate-commit-desc.h"


#include "event.h"

#include <QDateTime>

namespace {

QString getStringFromJson(const json_t *json, const char* key)
{
    return QString::fromUtf8(json_string_value(json_object_get(json, key)));
}

// Some API responses serialize byte counts as decimal strings. A missing,
// negative, fractional or overflowing value must not turn into a zero byte file.
qint64 eventFileSize(const json_t *json)
{
    const json_t *size = json_object_get(json, "size");
    if (!size || json_is_null(size)) size = json_object_get(json, "file_size");
    if (json_is_integer(size)) {
        const auto bytes = json_integer_value(size);
        return bytes < 0 ? -1 : bytes;
    }
    if (!json_is_string(size) || json_string_length(size) > 19) return -1;
    const QByteArray decimal(json_string_value(size), int(json_string_length(size)));
    for (char c : decimal)
        if (c < '0' || c > '9') return -1;
    bool valid = false;
    const qint64 bytes = decimal.toLongLong(&valid);
    return valid ? bytes : -1;
}

const char *kEventTypeRepoCreate = "repo-create";
const char *kEventTypeRepoDelete = "repo-delete";

} // namespace


SeafEvent SeafEvent::fromJSON(const json_t *json, json_error_t */* error */)
{
    SeafEvent event;

    event.author = getStringFromJson(json, "author");
    if (event.author.isEmpty()) {
        event.author = "anonymous";
        event.anonymous = true;
    } else {
        event.anonymous = false;
    }

    event.nick = getStringFromJson(json, "nick");
    if (event.nick.isEmpty()) {
        event.nick = "anonymous";
    }

    event.repo_id = getStringFromJson(json, "repo_id");
    event.repo_name = getStringFromJson(json, "repo_name");

    event.commit_id = getStringFromJson(json, "commit_id");
    event.etype = getStringFromJson(json, "etype");
    event.desc = getStringFromJson(json, "desc");

    event.timestamp = json_integer_value(json_object_get(json, "time"));

    if (event.etype == kEventTypeRepoCreate) {
        event.desc = QObject::tr("Created library \"%1\"").arg(event.repo_name);
    } else if (event.etype == kEventTypeRepoDelete) {
        event.desc = QObject::tr("Deleted library \"%1\"").arg(event.repo_name);
    }

    event.desc = translateCommitDesc(event.desc);

    // For testing long lines of event description.
    // event.desc += event.desc + event.desc;

    return event;
}

// parser seafile new file activities json
SeafEvent SeafEvent::fromJSONV2(const json_t *json, json_error_t */* error */)
{
    SeafEvent event;

    event.author = getStringFromJson(json, "author_email");
    if (event.author.isEmpty()) {
        event.author = "anonymous";
        event.anonymous = true;
    } else {
        event.anonymous = false;
    }

    event.nick = getStringFromJson(json, "author_name");
    if (event.nick.isEmpty()) {
        event.nick = "anonymous";
    }

    event.repo_id = getStringFromJson(json, "repo_id");
    event.repo_name = getStringFromJson(json, "repo_name");
    event.commit_id = getStringFromJson(json, "commit_id");
    event.etype = getStringFromJson(json, "op_type");
    event.is_use_new_activities_api = true;

    QString time = getStringFromJson(json, "time");
    const QDateTime occurred = QDateTime::fromString(time, Qt::ISODate);
    // The activity API specifies an offset/UTC time. A naive timestamp cannot
    // safely be interpreted using this PC's timezone.
    event.timestamp = occurred.isValid() && occurred.timeSpec() != Qt::LocalTime ? occurred.toSecsSinceEpoch() : 0;

    QString path = getStringFromJson(json, "path");
    QString file_name = getStringFromJson(json, "name");
    QString obj_type = getStringFromJson(json, "obj_type");
    event.path = path;
    event.file_name = file_name;
    event.object_type = obj_type;
    // The standard endpoint may omit size. Never substitute current local size
    // for the historical size of a server event.
    if (obj_type == "file") event.file_size = eventFileSize(json);
    QString old_name = getStringFromJson(json, "old_name");
    QString old_path = getStringFromJson(json, "old_path");
    QString old_repo_name = getStringFromJson(json, "old_repo_name");
    bool ok;
    int clean_trash_days = getStringFromJson(json, "days").toInt(&ok);

    QString out_obj_desc, out_op_desc;
    translateCommitDescV2(path, file_name, event.repo_name, obj_type,
                          event.etype, old_repo_name, old_path,
                          old_name, clean_trash_days, &out_obj_desc,
                          &out_op_desc);
    event.desc = out_obj_desc;
    event.op_desc = out_op_desc;

    return event;
}

std::vector<SeafEvent> SeafEvent::listFromJSON(const json_t *json, json_error_t *error, bool is_use_new_json_parser)
{
    std::vector<SeafEvent> events;

    for (size_t i = 0; i < json_array_size(json); i++) {
        SeafEvent event;
        if (!is_use_new_json_parser) {
            event = fromJSON(json_array_get(json, i), error);
        } else {
            event = fromJSONV2(json_array_get(json, i), error);
        }

        events.push_back(event);
    }

    return events;
}

QString SeafEvent::toString() const
{
    return QString("type=\"%1\",author=\"%2\",repo_name=\"%3\",desc=\"%4\",commit=\"%5\"")
        .arg(etype).arg(author).arg(repo_name).arg(desc).arg(commit_id);
}

bool SeafEvent::isDetailsDisplayable() const
{
    if (commit_id.isEmpty()) {
        return false;
    }
    // TODO: determine if there are files change in this commit
    return true;
}
