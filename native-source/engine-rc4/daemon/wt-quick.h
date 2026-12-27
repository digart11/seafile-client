/* Windows single-path scheduling. Queue mutation and epoch checks share
 * q_lock. All file I/O happens after releasing it. */
#ifndef SEAF_WT_QUICK_H
#define SEAF_WT_QUICK_H
#include "wt-stability.h"

#define WT_PROBE_MS 450
#define WT_STEADY_MS 1100
#define WT_BURST_MS 1550
#define WT_MAX_DIRECT_EVENTS 8

typedef struct WtGuard {
    WTStatus *status;
    char *path;
    guint64 epoch;
    gint64 changed_us;
    gint64 sampled_us;
    int quiet_ms;
    WtStableSample first;
    gboolean deferred;
} WtGuard;

static void
wt_guard_free (WtGuard *guard)
{
    if (guard) {
        wt_status_unref (guard->status);
        g_free (guard->path);
        g_free (guard);
    }
}

static WtGuard *
wt_direct_snapshot (WTStatus *status)
{
    WtGuard *g = NULL;
    pthread_mutex_lock (&status->q_lock);
    guint count = g_queue_get_length (status->event_q);
    if (count > 0 && (count <= WT_MAX_DIRECT_EVENTS || status->same_direct_path) &&
        status->change_epoch) {
        WTEvent *first = g_queue_peek_head (status->event_q);
        if (!first->path)
            goto out;
        /* The enqueue path tracks mixed inputs even in a very large burst. */
        for (GList *i = status->event_q->head; i; i = count > WT_MAX_DIRECT_EVENTS ? NULL : i->next) {
            WTEvent *e = i->data;
            if (e->ev_type != WT_EVENT_CREATE_OR_UPDATE || e->remain_files ||
                !e->path || strcmp (e->path, first->path) != 0 ||
                g_ascii_strcasecmp (e->path, "seafile-ignore.txt") == 0)
                goto out;
        }
        g = g_new0 (WtGuard, 1);
        g->status = status;
        wt_status_ref (status);
        g->path = g_strdup (first->path);
        g->epoch = status->change_epoch;
        g->changed_us = status->change_us;
        g->quiet_ms = count > WT_MAX_DIRECT_EVENTS ? 2000 : (count > 2 ? WT_BURST_MS : WT_STEADY_MS);
    }
out:
    pthread_mutex_unlock (&status->q_lock);
    return g;
}

static gboolean
wt_guard_current (WtGuard *guard)
{
    pthread_mutex_lock (&guard->status->q_lock);
    gboolean same = guard->epoch == guard->status->change_epoch;
    pthread_mutex_unlock (&guard->status->q_lock);
    return same;
}

static gboolean
wt_guard_matches (WtGuard *guard, const char *root)
{
    WtStableSample next;
    return wt_stable_sample (root, guard->path, &next) &&
        wt_stable_equal (&guard->first, &next) && wt_guard_current (guard);
}

/* Delay relative to the most recent real queued event, never the first
 * event of a save burst. Repeated events invalidate the first sample. */
static int
wt_remaining_ms (gint64 deadline, gint64 now)
{
    return deadline <= now ? 0 : (int)((deadline - now + 999) / 1000);
}

static int
wt_probe_delay (const WtGuard *g, gint64 now)
{
    if (!g->first.valid)
        return wt_remaining_ms (g->changed_us + WT_PROBE_MS * 1000, now);
    return wt_remaining_ms (MAX (g->changed_us + g->quiet_ms * 1000,
                                  g->sampled_us + 350000), now);
}

/* Restore the original event order if the source moved or changed while
 * indexing. No index or branch has been published at this point. */
static void
wt_defer_input (WtGuard *g, GList **events)
{
    WTStatus *status = g->status;
    pthread_mutex_lock (&status->q_lock);
    if (*events && !g_queue_is_empty (status->event_q)) {
        WTEvent *first = g_queue_peek_head (status->event_q);
        if (first->ev_type != WT_EVENT_CREATE_OR_UPDATE || g_strcmp0 (first->path, g->path))
            status->same_direct_path = FALSE;
    }
    for (GList *i = *events; i; i = i->next)
        g_queue_push_head (status->event_q, i->data);
    ++status->change_epoch;
    status->change_us = g_get_monotonic_time ();
    g_atomic_int_set (&status->last_changed, (gint)time(NULL));
    pthread_mutex_unlock (&status->q_lock);
    g_list_free (*events);
    *events = NULL;
    g->deferred = TRUE;
}
#endif
