#include "worker.h"
#include "errors.h"
#include "app.h"

#include "backend/pcmanager/priv.h"
#include "backend/pcmanager/pclist.h"

#include <errno.h>

int worker_pairing(worker_context_t *context) {
    pcmanager_t *manager = context->manager;
    pcmanager_lock(manager);
    const pclist_t *node = pcmanager_node(manager, &context->uuid);
    if (!node || !node->server) {
        pcmanager_unlock(manager);
        return ENOENT;
    }
    PSERVER_DATA server = serverdata_clone(node->server);
    pcmanager_unlock(manager);
    GS_CLIENT client = app_gs_client_new(context->app);
    gs_set_timeout(client, 60);
    gs_set_device_name(client, app_gs_device_name(context->app));
    int ret = gs_pair(client, server, context->arg1);
    gs_destroy(client);
    if (ret != GS_OK) {
        const char *gs_error = NULL;
        gs_get_error(&gs_error);
        context->error = gs_error != NULL ? strdup(gs_error) : NULL;
        serverdata_free(server);
        return ret;
    }
    SERVER_STATE state = {.code = SERVER_STATE_AVAILABLE};
    pclist_upsert(manager, &context->uuid, &state, server);
    return GS_OK;
}