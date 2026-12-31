#include "worker.h"
#include "app.h"
#include "logging.h"
#include "../pclist.h"
#include "../priv.h"

#include "wol.h"

#include <errno.h>
#include <SDL.h>

int worker_wol(worker_context_t *context) {
    pcmanager_lock(context->manager);
    const pclist_t *node = pcmanager_node(context->manager, &context->uuid);
    if (!node || !node->server || !node->server->mac || !node->server->serverInfo.address) {
        pcmanager_unlock(context->manager);
        return ENOENT;
    }
    // A refresh can replace the host during the initial 15-second probe.
    SERVER_DATA *server = serverdata_clone(node->server);
    pcmanager_unlock(context->manager);
    wol_broadcast(server->mac);
    if (server->serverInfo.address != NULL) {
        wol_unicast(server->mac, server->serverInfo.address);
    }
    Uint32 timeout = SDL_GetTicks() + 15000;
    GS_CLIENT gs = app_gs_client_new(context->app);
    int ret = ETIMEDOUT;
    while (!SDL_TICKS_PASSED(SDL_GetTicks(), timeout)) {
        PSERVER_DATA tmpserver = serverdata_new();
        ret = gs_get_status(gs, tmpserver, strdup(server->serverInfo.address), server->extPort, false);
        serverdata_free(tmpserver);
        commons_log_debug("WoL", "gs_get_status returned %d, errno=%d", (int) ret, errno);
        if (ret == 0 || errno == ECONNREFUSED) {
            break;
        }
        SDL_Delay(3000);
    }
    serverdata_free(server);
    gs_destroy(gs);
    return ret;
}
