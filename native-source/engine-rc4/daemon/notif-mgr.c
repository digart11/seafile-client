/* -*- Mode: C; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

#include "common.h"
#include <libwebsockets.h>
#include <string.h>
#include <glib.h>

#include "seafile-session.h"
#include "seafile-config.h"
#include "notif-mgr.h"
#include "sync-mgr.h"

#define DEBUG_FLAG SEAFILE_DEBUG_NOTIFICATION
#include "log.h"

#define NOTIF_PORT 8083

#define MAX_RETRY_SECONDS 60
#define STABLE_SECONDS 30
#define MAX_NOTIFICATION_BYTES (256 * 1024)

#define STATUS_DISCONNECTED 0
#define STATUS_CONNECTED    1
#define STATUS_ERROR        2

typedef struct NotifServer {
    struct lws_context *context;
    struct lws_client_connect_info i;
    struct lws		*wsi;

    // status of the notification server.
    int      status;
    gboolean reconnect;

    /* Producers and the worker share subscription and context lifetime.
     * Only the service thread may touch the socket or schedule writability. */
    GMutex lock;
    GCond retry;
    GHashTable *subscriptions; /* value = pending Message, NULL after write */
    GAsyncQueue *messages;
    GByteArray *incoming;
    gint64 connected_since;
    guint64 connection_epoch;
    gboolean sent_subscription;
    gboolean refresh_sent;
    gboolean write_pending;

    gboolean use_ssl;
    char    *server_url;
    char    *addr;
    char    *path;
    int     port;

    gint    refcnt;
} NotifServer;

struct _SeafNotifManagerPriv {
    pthread_mutex_t server_lock;
    GHashTable *servers;
};

// The Message structure is used to send messages to the server.
typedef struct Message {
    void    *payload;
    size_t  len;
    int     type;
    char   *subscribe_id;
} Message;

static Message*
notif_message_new (const char *str, int type)
{
    int len, n;

    len = strlen(str) + 1;
    Message *msg = g_new0 (Message, 1);
    msg->payload = malloc((unsigned int)(LWS_PRE + len));
    if (!msg->payload) {
        g_free (msg);
        return NULL;
    }

    // The libwebsockets library requires the message to be sent with a LWS_PRE header.
    n = lws_snprintf((char *)msg->payload + LWS_PRE, (unsigned int)len, "%s", str);
    msg->len = (unsigned int)n;
    msg->type = type;

    return msg;
}

static void
notif_message_free (Message *msg)
{
    if (!msg)
        return;
    g_free (msg->subscribe_id);
    g_free (msg->payload);
    g_free (msg);
}

SeafNotifManager *
seaf_notif_manager_new (SeafileSession *seaf)
{
    SeafNotifManager *mgr = g_new0 (SeafNotifManager, 1);
    mgr->seaf = seaf;

    mgr->priv = g_new0 (SeafNotifManagerPriv, 1);    
    pthread_mutex_init (&mgr->priv->server_lock, NULL);
    mgr->priv->servers = g_hash_table_new_full (g_str_hash, g_str_equal,
                                                g_free, NULL);

    return mgr;
}

typedef struct URI {
    char *scheme;
    char *host;
    int  port;
} URI;

// Assume that the input url format is http[s]://host:port.
static URI*
parse_notification_url (const char *url)
{
    const char *server = url;
    char *colon;
    char *url_no_port;
    char *scheme = NULL;
    URI *uri = NULL;
    int port;
    

    if (strncmp(url, "https://", 8) == 0) {
        scheme = g_strdup ("https");
        server = url + 8;
        port = 443;
    } else if (strncmp (url, "http://", 7) == 0) {
        scheme = g_strdup ("http");
        server = url + 7;
        port = 80;
    }
    
    if (!server) {
        return NULL;
    }

    uri = g_new0 (URI, 1);
    uri->scheme = scheme;

    colon = strrchr (server, ':');
    if (colon) {
        url_no_port = g_strndup(server, colon - server);
        uri->host = g_strdup (url_no_port);
        if (colon + 1)
            port = atoi (colon + 1);

        uri->host = url_no_port;
        uri->port = port;

        return uri;
    } 

    uri->host = g_strdup (server);
    uri->port = port;

    return uri;
}

static void
notif_server_ref (NotifServer *server);

static struct lws_context *
lws_context_new (gboolean use_ssl);

static void
init_client_connect_info (NotifServer *server);

static gboolean
proxy_has_auth (void)
{
    return seaf->http_proxy_username && seaf->http_proxy_password &&
           seaf->http_proxy_username[0] != '\0' &&
           seaf->http_proxy_password[0] != '\0';
}

static char *
build_proxy_address (int default_port)
{
    char *escaped_user = NULL;
    char *escaped_pass = NULL;
    char *proxy = NULL;
    int port = seaf->http_proxy_port > 0 ? seaf->http_proxy_port : default_port;

    escaped_user = g_uri_escape_string (seaf->http_proxy_username, NULL, FALSE);
    escaped_pass = g_uri_escape_string (seaf->http_proxy_password, NULL, FALSE);
    proxy = g_strdup_printf ("%s:%s@%s:%d",
                             escaped_user,
                             escaped_pass,
                             seaf->http_proxy_addr,
                             port);
    g_free (escaped_user);
    g_free (escaped_pass);

    return proxy;
}

static NotifServer*
notif_new_server (const char *server_url, gboolean use_notif_server_port)
{
    NotifServer *server = NULL;
    URI *uri = NULL;
    int port = NOTIF_PORT;
    gboolean use_ssl = FALSE;

    uri = parse_notification_url (server_url);
    if (!uri) {
        seaf_warning ("Failed to parse notification URL.\n");
        return NULL;
    }

    // If use_notif_server_port is FALSE, the server should be deployed behind Nginx.
    // In this case we'll use the same port as Seafile server.
    if (!use_notif_server_port) {
        port = uri->port;
    }

    if (strncmp(server_url, "https", 5) == 0) {
        use_ssl = TRUE;
    }
    

    server = g_new0 (NotifServer, 1);
    server->messages = g_async_queue_new ();
    server->server_url = g_strdup (server_url);
    server->addr = g_strdup (uri->host);
    server->use_ssl = use_ssl;
    if (use_notif_server_port)
        server->path = g_strdup ("/");
    else
        server->path = g_strdup ("/notification");
    server->port = port;

    g_mutex_init (&server->lock);
    g_cond_init (&server->retry);
    server->subscriptions = g_hash_table_new_full (g_str_hash, g_str_equal,
                                                   g_free, NULL);
    notif_server_ref (server);

    g_free (uri->scheme);
    g_free (uri->host);
    g_free (uri);
    return server;
}

NotifServer*
get_notif_server (SeafNotifManager *mgr, const char *url)
{
    NotifServer *server = NULL;

    if (!url) {
        return NULL;
    }

    pthread_mutex_lock (&mgr->priv->server_lock);
    server = g_hash_table_lookup (mgr->priv->servers, url);
    if (!server) {
        pthread_mutex_unlock (&mgr->priv->server_lock);
        return NULL;
    }
    notif_server_ref (server);
    pthread_mutex_unlock (&mgr->priv->server_lock);

    return server;
}

static void
delete_unsent_messages (NotifServer *server);

static void
notif_server_free (NotifServer *server)
{
    if (!server)
        return;
    if (server->context)
        lws_context_destroy(server->context);
    g_free (server->server_url);
    g_free (server->addr);
    g_free (server->path);
    if (server->subscriptions)
        g_hash_table_destroy (server->subscriptions);

    delete_unsent_messages (server);
    g_async_queue_unref (server->messages);
    g_clear_pointer (&server->incoming, g_byte_array_unref);
    g_cond_clear (&server->retry);
    g_mutex_clear (&server->lock);

    g_free (server);
}

static void
notif_server_ref (NotifServer *server)
{
    g_atomic_int_inc (&server->refcnt);
}

static void
notif_server_unref (NotifServer *server)
{
    if (!server)
        return;
    if (g_atomic_int_dec_and_test (&server->refcnt))
        notif_server_free (server);
}

static void *
notification_worker (void *vdata);

// This function will check whether the notification server has been created,
// if not, it will create a new one, otherwise it will return directly.
// The host is the server's url and use_notif_server_port is used to check whether the server has nginx deployed.
void
seaf_notif_manager_connect_server (SeafNotifManager *mgr, const char *host, gboolean use_notif_server_port)
{
    pthread_t tid;
    int rc;
    NotifServer *existing_server = NULL;
    NotifServer *server = NULL;

    // Don't connect a connected server.
    existing_server = get_notif_server (mgr, host);
    if (existing_server) {
        notif_server_unref (existing_server);
        return;
    }

    server = notif_new_server (host, use_notif_server_port);
    if (!server) {
        return;
    }

    rc = pthread_create (&tid, NULL, notification_worker, server);
    if (rc != 0) {
        seaf_warning ("Failed to create event notification new thread: %s.\n", strerror(rc));
        notif_server_unref (server);
        return;
    }

    pthread_mutex_lock (&mgr->priv->server_lock);
    g_hash_table_insert (mgr->priv->servers, g_strdup (host), server);
    pthread_mutex_unlock (&mgr->priv->server_lock);

    return;
}

void
seaf_notif_manager_reconnect_servers (SeafNotifManager *mgr)
{
    GHashTableIter iter;
    gpointer key, value;

    if (!mgr->priv)
        return;

    pthread_mutex_lock (&mgr->priv->server_lock);
    g_hash_table_iter_init (&iter, mgr->priv->servers);
    while (g_hash_table_iter_next (&iter, &key, &value)) {
        NotifServer *server = value;

        g_mutex_lock (&server->lock);
        g_atomic_int_set (&server->reconnect, TRUE);
        g_cond_signal (&server->retry);
        if (server->context)
            lws_cancel_service (server->context);
        g_mutex_unlock (&server->lock);
    }
    pthread_mutex_unlock (&mgr->priv->server_lock);
}

/* Quiet connections need only a lightweight liveness check. New outbound
 * work wakes the service immediately, independent of the heartbeat. */
static const lws_retry_bo_t ping_policy = {
    .secs_since_valid_ping = 10,
    .secs_since_valid_hangup = 15,
};

static void
init_client_connect_info (NotifServer *server)
{
    struct lws_client_connect_info *i = &server->i;
    memset(i, 0, sizeof(server->i));

    i->context = server->context;
    i->port = server->port;
    i->address = server->addr;
    i->path = server->path;
    i->host = i->address;
    i->origin = i->address;
    if (server->use_ssl) {
        i->ssl_connection = LCCSCF_USE_SSL | LCCSCF_ALLOW_SELFSIGNED;
    }
    i->protocol = "notification.seafile.com";
    i->local_protocol_name = "notification.seafile.com";
    i->pwsi = &server->wsi;
    i->retry_and_idle_policy = &ping_policy;
    i->userdata = server;
}

static void
handle_messages (NotifServer *server, const char *msg, size_t len);

static char *ua = "Seafile/"SEAFILE_CLIENT_VERSION" ("USER_AGENT_OS")";

/* Called only on the service thread. One frame per writable callback. */
static int
request_write (NotifServer *server)
{
    if (server->write_pending || g_async_queue_length (server->messages) <= 0)
        return 0;

    if (!server->wsi || lws_callback_on_writable (server->wsi) < 0)
        return -1;
    server->write_pending = TRUE;
    return 0;
}

static int
receive_notification (NotifServer *server, struct lws *wsi, void *data, size_t len)
{
    gboolean final = lws_is_final_fragment (wsi) && !lws_remaining_packet_payload (wsi);
    size_t buffered = server->incoming ? server->incoming->len : 0;

    if (len > MAX_NOTIFICATION_BYTES - buffered) {
        seaf_warning ("Notification exceeds message limit.\n");
        return -1;
    }
    if (final && !server->incoming) {
        handle_messages (server, data, len);
        return 0;
    }

    if (!server->incoming)
        server->incoming = g_byte_array_new ();
    g_byte_array_append (server->incoming, data, (guint)len);
    if (final) {
        handle_messages (server, (const char *)server->incoming->data, server->incoming->len);
        g_clear_pointer (&server->incoming, g_byte_array_unref);
    }
    return 0;
}

static int
event_callback (struct lws *wsi, enum lws_callback_reasons reason,
                void *user, void *in, size_t len)
{
    NotifServer *server = (NotifServer *)user;
    Message *msg = NULL;
    int m;
    int ret = 0;

    if (!server) {
        return ret;
    }

    seaf_debug ("Notification event: %d\n", reason);

    switch (reason) {
    case LWS_CALLBACK_CLIENT_APPEND_HANDSHAKE_HEADER:
    {
        // this callback happens when a client handshake is being compiled.
        unsigned char **p = (unsigned char **)in, *end = (*p) + len;

        if (lws_add_http_header_by_token(wsi, WSI_TOKEN_HTTP_USER_AGENT,
            (unsigned char *)ua, (int)strlen(ua), p, end))
            return -1;
        break;
    }
    case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
        seaf_debug ("WebSocket connection error.\n");
        goto disconnected;
    case LWS_CALLBACK_CLIENT_RECEIVE:
        if (receive_notification (server, wsi, in, len) < 0)
            goto disconnected;
        break;
    case LWS_CALLBACK_CLIENT_WRITEABLE:
        server->write_pending = FALSE;
        if (g_atomic_int_get (&server->reconnect))
            return -1;
        msg = g_async_queue_try_pop (server->messages);
        if (!msg)
            break;
        m = lws_write (wsi, ((unsigned char *)msg->payload) + LWS_PRE,
                       msg->len, msg->type);
        if (m < (int)msg->len) {
            notif_message_free (msg);
            seaf_warning ("Failed to write notification message.\n");
            goto disconnected;
        }
        if (msg->subscribe_id) {
            g_mutex_lock (&server->lock);
            /* A later unsubscribe or resubscribe supersedes this write. */
            if (g_hash_table_lookup (server->subscriptions, msg->subscribe_id) == msg) {
                g_hash_table_replace (server->subscriptions, g_strdup (msg->subscribe_id), NULL);
                server->sent_subscription = TRUE;
            }
            g_mutex_unlock (&server->lock);
        }
        notif_message_free (msg);
        /* One catch-up per connection, after the initial subscription
         * burst has actually been written. Never block the socket on HTTP. */
        if (server->sent_subscription && !server->refresh_sent &&
            g_async_queue_length (server->messages) == 0) {
            server->refresh_sent = TRUE;
            seaf_sync_manager_refresh_heads (seaf->sync_mgr, server->server_url);
        }
        if (request_write (server) < 0)
            goto disconnected;
        break;
    case LWS_CALLBACK_CLIENT_ESTABLISHED:
        seaf_sync_manager_check_locks_and_folder_perms (seaf->sync_mgr, server->server_url);
        g_mutex_lock (&server->lock);
        server->connected_since = g_get_monotonic_time ();
        server->connection_epoch = server->connected_since;
        server->refresh_sent = FALSE;
        server->sent_subscription = FALSE;
        g_atomic_int_set (&server->status, STATUS_CONNECTED);
        g_mutex_unlock (&server->lock);
        seaf_message ("Connected to notification server.\n");
        break;
    case LWS_CALLBACK_CLIENT_CLOSED:
disconnected:
        g_atomic_int_set (&server->status, STATUS_ERROR);
        server->wsi = NULL;
        if (server->context)
            lws_cancel_service (server->context);
        return -1;
    default:
        break;
    }

    return ret;
}

static gboolean
server_has_subscription (NotifServer *server, const char *repo_id)
{
    gpointer pending = NULL;
    gboolean subscribed;

    g_mutex_lock (&server->lock);
    subscribed = g_atomic_int_get (&server->status) == STATUS_CONNECTED &&
        !g_atomic_int_get (&server->reconnect) &&
        g_hash_table_lookup_extended (server->subscriptions, repo_id, NULL, &pending) && !pending;
    g_mutex_unlock (&server->lock);
    return subscribed;
}

static int
handle_repo_update (NotifServer *server, json_t *content)
{
    const char *repo_id = json_string_value (json_object_get (content, "repo_id"));
    const char *commit_id = json_string_value (json_object_get (content, "commit_id"));
    SeafRepo identity = {0};

    if (!repo_id || strlen (repo_id) != sizeof (identity.id) - 1 || !commit_id) {
        seaf_warning ("Invalid repo update notification.\n");
        return -1;
    }
    if (!server_has_subscription (server, repo_id))
        return -1;

    /* Unsync may free the cache entry while the worker checks the branch.
     * update_repo reads only id and server_url and copies both before return.
     * The connected server owns its immutable URL for this entire callback. */
    memcpy (identity.id, repo_id, sizeof (identity.id));
    identity.server_url = server->server_url;
    seaf_sync_manager_update_repo (seaf->sync_mgr, &identity, commit_id);
    return 0;
}

static int
handle_file_lock (json_t *content)
{
    json_t *member;
    const char *repo_id;
    const char *change_event;
    const char *path;
    const char *lock_user;
    SeafRepo *repo = NULL;

    member = json_object_get (content, "repo_id");
    if (!member) {
        seaf_warning ("Invalid file lock notification: no repo_id.\n");
        return -1;
    }
    repo_id = json_string_value (member);

    repo = seaf_repo_manager_get_repo (seaf->repo_mgr, repo_id);
    if (!repo) {
        return -1;
    }

    if (!seaf_repo_manager_server_is_pro (seaf->repo_mgr, repo->server_url))
        return -1;

    if (!seaf_notif_manager_is_repo_subscribed (seaf->notif_mgr, repo)) {
        return -1;
    }

    member = json_object_get (content, "path");
    if (!member) {
        seaf_warning ("Invalid file lock notification: no path.\n");
        return -1;
    }
    path = json_string_value (member);
    if (!path) {
        seaf_warning ("Invalid repo file lock notification: path is null.\n");
        return -1;
    }

    member = json_object_get (content, "change_event");
    if (!member) {
        seaf_warning ("Invalid file lock notification: no change_event.\n");
        return -1;
    }
    change_event = json_string_value (member);

    if (g_strcmp0 (change_event, "locked") == 0) {
        member = json_object_get (content, "lock_user");
        if (!member) {
            seaf_warning ("Invalid file lock notification: no lock_user.\n");
            return -1;
        }
        lock_user = json_string_value (member);
        // don't need to lock file when file has beed locked.\n
        if (seaf_filelock_manager_get_lock_status (seaf->filelock_mgr, repo_id, path) != FILE_NOT_LOCKED) {
            return 0;
        }

        FileLockType type = LOCKED_OTHERS;
        if (g_strcmp0 (lock_user, repo->email) == 0)
            type = LOCKED_MANUAL;

        seaf_filelock_manager_lock_file (seaf->filelock_mgr, repo_id, path, type);
    } else if (g_strcmp0 (change_event, "unlocked") == 0) {
        if (seaf_filelock_manager_get_lock_status (seaf->filelock_mgr, repo_id, path) == FILE_NOT_LOCKED) {
            return 0;
        }
        seaf_filelock_manager_unlock_file (seaf->filelock_mgr, repo_id, path);
    }

    return 0;
}

static int
handle_folder_perm (json_t *content)
{
    json_t *member;
    const char *repo_id;
    const char *change_event;
    const char *type;
    const char *path;
    const char *permission;
    SeafRepo *repo = NULL;

    member = json_object_get (content, "repo_id");
    if (!member) {
        seaf_warning ("Invalid folder perm notification: no repo_id.\n");
        return -1;
    }
    repo_id = json_string_value (member);

    repo = seaf_repo_manager_get_repo (seaf->repo_mgr, repo_id);
    if (!repo) {
        return -1;
    }

    if (!seaf_repo_manager_server_is_pro (seaf->repo_mgr, repo->server_url))
        return -1;

    if (!seaf_notif_manager_is_repo_subscribed (seaf->notif_mgr, repo)) {
        return -1;
    }

    member = json_object_get (content, "path");
    if (!member) {
        seaf_warning ("Invalid folder perm notification: no path.\n");
        return -1;
    }
    path = json_string_value (member);
    if (!path) {
        seaf_warning ("Invalid repo folder perm notification: path is null.\n");
        return -1;
    }

    member = json_object_get (content, "type");
    if (!member) {
        seaf_warning ("Invalid folder perm notification: no type.\n");
        return -1;
    }
    type = json_string_value (member);

    member = json_object_get (content, "change_event");
    if (!member) {
        seaf_warning ("Invalid folder perm notification: no change_event.\n");
        return -1;
    }
    change_event = json_string_value (member);

    member = json_object_get (content, "perm");
    if (!member) {
        seaf_warning ("Invalid folder perm notification: no perm.\n");
        return -1;
    }
    permission = json_string_value (member);

    FolderPerm *perm = g_new0 (FolderPerm, 1);
    perm->path = g_strdup (path);
    perm->permission = g_strdup (permission);

    if (g_strcmp0 (type, "user") == 0) {
        if (g_strcmp0 (change_event, "add") == 0 || g_strcmp0 (change_event, "modify") == 0)
            seaf_repo_manager_update_folder_perm (seaf->repo_mgr, repo_id,
                                                  FOLDER_PERM_TYPE_USER,
                                                  perm);
        else if (g_strcmp0 (change_event, "del") == 0)
            seaf_repo_manager_delete_folder_perm (seaf->repo_mgr, repo_id,
                                                  FOLDER_PERM_TYPE_USER,
                                                  perm);
    } else if (g_strcmp0 (type, "group") == 0) {
        if (g_strcmp0 (change_event, "add") == 0 || g_strcmp0 (change_event, "modify") == 0)
            seaf_repo_manager_update_folder_perm (seaf->repo_mgr, repo_id,
                                                  FOLDER_PERM_TYPE_GROUP,
                                                  perm);
        else if (g_strcmp0 (change_event, "del") == 0)
            seaf_repo_manager_delete_folder_perm (seaf->repo_mgr, repo_id,
                                                  FOLDER_PERM_TYPE_GROUP,
                                                  perm);
    }
    g_free (perm);

    return 0;
}

static int
handle_jwt_expired (json_t *content)
{
    NotifServer *server = NULL;
    json_t *member;
    const char *repo_id;
    SeafRepo *repo = NULL;
    int ret = 0;

    member = json_object_get (content, "repo_id");
    if (!member) {
        seaf_warning ("Invalid jwt expired notification: no repo_id.\n");
        ret = -1;
        goto out;
    }
    repo_id = json_string_value (member);

    repo = seaf_repo_manager_get_repo (seaf->repo_mgr, repo_id);
    if (!repo) {
        ret = -1;
        goto out;
    }

    if (!seaf_notif_manager_is_repo_subscribed (seaf->notif_mgr, repo)) {
        ret = -1;
        goto out;
    }

    server = get_notif_server (seaf->notif_mgr, repo->server_url);
    if (!server || g_atomic_int_get (&server->status) != STATUS_CONNECTED) {
        ret = -1;
        goto out;
    }

    g_mutex_lock (&server->lock);
    g_hash_table_remove (server->subscriptions, repo->id);
    g_mutex_unlock (&server->lock);

    // Set last_check_jwt_token to 0 to allow the repo to re-acquire a jwt token.
    repo->last_check_jwt_token = 0;
out:
    notif_server_unref (server);

    return ret;
}

static void
handle_messages (NotifServer *server, const char *msg, size_t len)
{
    json_t *object, *content, *member;
    json_error_t jerror;
    const char *type;

    seaf_debug ("Received notification.\n");

    object = json_loadb (msg, len, 0, &jerror);
    if (!object) {
        seaf_warning ("Failed to parse notification.\n");
        return;
    }

    member = json_object_get (object, "type");
    if (!member) {
        seaf_warning ("Invalid notification info: no type.\n");
        goto out;
    }

    type = json_string_value (member);

    content = json_object_get (object, "content");
    if (!content) {
        seaf_warning ("Invalid notification info: no content.\n");
        goto out;
    }

    if (g_strcmp0 (type, "repo-update") == 0) {
        if (handle_repo_update (server, content) < 0) {
            goto out;
        }
    } else if (g_strcmp0 (type, "file-lock-changed") == 0) {
        if (handle_file_lock (content) < 0) {
            goto out;
        }
    } else if (g_strcmp0 (type, "folder-perm-changed") == 0) {
        if (handle_folder_perm (content) < 0) {
            goto out;
        }
    } else if (g_strcmp0 (type, "jwt-expired") == 0) {
        if (handle_jwt_expired (content) < 0) {
            goto out;
        }
    }

out:
    if (object)
        json_decref (object);
}

static const struct lws_protocols protocols[] = {
    { "notification.seafile.com", event_callback, 0, 0, 0, NULL, 0 },
    {NULL, NULL, 0, 0, 0, NULL, 0} 
};

static struct lws_context *
lws_context_new (gboolean use_ssl)
{
    struct lws_context_creation_info info;
    struct lws_context *context = NULL;
    char *http_proxy_addr = NULL;
    char *socks_proxy_addr = NULL;
    gboolean has_auth = proxy_has_auth ();

    memset(&info, 0, sizeof info);
    info.port = CONTEXT_PORT_NO_LISTEN;
    info.protocols = protocols;
    // Since we know this lws context is only ever going to be used with
    // one client wsis / fds / sockets at a time, let lws know it doesn't
    // have to use the default allocations for fd tables up to ulimit -n.
    // It will just allocate for 1 internal and 1 (+ 1 http2 nwsi) that we will use.
    info.fd_limit_per_thread = 1 + 1 + 1;

    if (seaf->use_http_proxy && seaf->http_proxy_type && seaf->http_proxy_addr) {
        if (g_strcmp0 (seaf->http_proxy_type, PROXY_TYPE_HTTP) == 0) {
            http_proxy_addr = has_auth ? build_proxy_address (80) : g_strdup (seaf->http_proxy_addr);
            info.http_proxy_address = http_proxy_addr;
            info.http_proxy_port = has_auth ? 0 :
                                   (seaf->http_proxy_port > 0 ? seaf->http_proxy_port : 80);
        } else if (g_strcmp0 (seaf->http_proxy_type, PROXY_TYPE_SOCKS) == 0) {
            if (seaf->http_proxy_port >= 0) {
                socks_proxy_addr = has_auth ? build_proxy_address (1080) : g_strdup (seaf->http_proxy_addr);
                info.socks_proxy_address = socks_proxy_addr;
                info.socks_proxy_port = has_auth ? 0 :
                                    (seaf->http_proxy_port > 0 ? seaf->http_proxy_port : 1080);
            }
        }
    }

    char *ca_path = g_build_filename (seaf->seaf_dir, "ca-bundle.pem", NULL);
    if (use_ssl) {
         info.options = LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;
         info.client_ssl_ca_filepath = ca_path;
    }

    context = lws_create_context(&info);
    if (!context) {
        g_free (http_proxy_addr);
        g_free (socks_proxy_addr);
        g_free (ca_path);
        seaf_warning ("failed to create libwebsockets context\n");
        return NULL;
    }

    g_free (http_proxy_addr);
    g_free (socks_proxy_addr);
    g_free (ca_path);
    return context;
}

static void
delete_unsent_messages (NotifServer *server)
{
    Message *msg = NULL;

    if (!server->messages)
        return;

    while (1) {
        msg = g_async_queue_try_pop (server->messages);
        if (!msg) {
            break;
        }
        notif_message_free (msg);
    }

    return;
}

static void *
notification_worker (void *vdata)
{
    NotifServer *server = vdata;
    guint delay = 1;

    while (TRUE) {
        struct lws_context *ctx = lws_context_new (server->use_ssl);
        g_mutex_lock (&server->lock);
        server->context = ctx;
        g_mutex_unlock (&server->lock);

        if (ctx && !g_atomic_int_get (&server->reconnect)) {
            init_client_connect_info (server);
            if (lws_client_connect_via_info (&server->i)) {
                while (!g_atomic_int_get (&server->reconnect) &&
                       g_atomic_int_get (&server->status) != STATUS_ERROR) {
                    if (g_atomic_int_get (&server->status) == STATUS_CONNECTED &&
                        request_write (server) < 0)
                        break;
                    /* Producers interrupt this event wait only on new work. */
                    if (lws_service (ctx, 0) < 0)
                        break;
                }
            }
        }

        /* Detach before destruction. No cancellation may race a freed context.
         * Let the existing sync pulse rebuild subscriptions with current JWTs. */
        g_mutex_lock (&server->lock);
        g_atomic_int_set (&server->status, STATUS_DISCONNECTED);
        server->context = NULL;
        g_hash_table_remove_all (server->subscriptions);
        delete_unsent_messages (server);
        g_mutex_unlock (&server->lock);
        if (ctx)
            lws_context_destroy (ctx);
        g_clear_pointer (&server->incoming, g_byte_array_unref);
        server->wsi = NULL;
        server->write_pending = FALSE;
        /* Destroy may have issued a final CLIENT_CLOSED callback. */
        g_atomic_int_set (&server->status, STATUS_DISCONNECTED);

        /* A successful upgrade alone does not reset repeated rapid failures. */
        if (server->connected_since &&
            g_get_monotonic_time () - server->connected_since >= STABLE_SECONDS * G_USEC_PER_SEC)
            delay = 1;
        server->connected_since = 0;
        gint64 deadline = g_get_monotonic_time () + delay * G_USEC_PER_SEC;
        g_mutex_lock (&server->lock);
        while (!g_atomic_int_get (&server->reconnect) &&
               g_cond_wait_until (&server->retry, &server->lock, deadline))
            ;
        delay = g_atomic_int_get (&server->reconnect) ? 1 : MIN (delay * 2, MAX_RETRY_SECONDS);
        g_atomic_int_set (&server->reconnect, FALSE);
        g_mutex_unlock (&server->lock);
    }
    return NULL;
}

static void
queue_subscription (SeafNotifManager *mgr, SeafRepo *repo, gboolean subscribe)
{
    NotifServer *server = get_notif_server (mgr, repo->server_url);
    if (!server)
        return;

    g_mutex_lock (&server->lock);
    if (g_atomic_int_get (&server->status) != STATUS_CONNECTED ||
        g_atomic_int_get (&server->reconnect) ||
        (subscribe && (!repo->jwt_token || !repo->jwt_token[0] ||
                       g_hash_table_contains (server->subscriptions, repo->id))))
        goto out;

    json_t *entry = subscribe
        ? json_pack ("{s:s,s:s}", "id", repo->id, "jwt_token", repo->jwt_token)
        : json_pack ("{s:s}", "id", repo->id);
    if (!entry)
        goto out;
    json_t *json_msg = json_pack ("{s:s,s:{s:[o]}}", "type",
                                  subscribe ? "subscribe" : "unsubscribe",
                                  "content", "repos", entry);
    if (!json_msg)
        goto out;
    char *str = json_dumps (json_msg, JSON_COMPACT);
    json_decref (json_msg);
    if (!str)
        goto out;

    Message *msg = notif_message_new (str, LWS_WRITE_TEXT);
    g_free (str);
    if (!msg)
        goto out;

    if (subscribe) {
        msg->subscribe_id = g_strdup (repo->id);
        g_hash_table_insert (server->subscriptions, g_strdup (repo->id), msg);
    } else {
        g_hash_table_remove (server->subscriptions, repo->id);
    }
    g_async_queue_push (server->messages, msg);
    if (g_async_queue_length (server->messages) == 1)
        lws_cancel_service (server->context);
out:
    g_mutex_unlock (&server->lock);
    notif_server_unref (server);
}

void
seaf_notif_manager_subscribe_repo (SeafNotifManager *mgr, SeafRepo *repo)
{
    queue_subscription (mgr, repo, TRUE);
}

void
seaf_notif_manager_unsubscribe_repo (SeafNotifManager *mgr, SeafRepo *repo)
{
    queue_subscription (mgr, repo, FALSE);
}

/* A queued registration is not coverage. Check the entire library set
 * against one live connection while holding its subscription lock. */
guint64
seaf_notif_manager_subscription_epoch (SeafNotifManager *mgr, const char *url, GList *repo_ids)
{
    NotifServer *server = mgr && repo_ids ? get_notif_server (mgr, url) : NULL;
    if (!server)
        return 0;
    guint64 epoch = 0;
    g_mutex_lock (&server->lock);
    if (g_atomic_int_get (&server->status) == STATUS_CONNECTED &&
        !g_atomic_int_get (&server->reconnect)) {
        epoch = server->connection_epoch;
        for (GList *it = repo_ids; it; it = it->next) {
            gpointer outstanding = NULL;
            if (!g_hash_table_lookup_extended (server->subscriptions, it->data, NULL, &outstanding) ||
                outstanding) {
                epoch = 0;
                break;
            }
        }
    }
    g_mutex_unlock (&server->lock);
    notif_server_unref (server);
    return epoch;
}

gboolean
seaf_notif_manager_is_repo_subscribed (SeafNotifManager *mgr, SeafRepo *repo)
{
    NotifServer *server = get_notif_server (mgr, repo->server_url);
    if (!server)
        return FALSE;

    gboolean subscribed = server_has_subscription (server, repo->id);
    notif_server_unref (server);
    return subscribed;
}
