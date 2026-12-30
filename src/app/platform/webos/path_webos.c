#include "util/path.h"

#include <SDL.h>

#ifdef ML_LAB_MAIN
#define ML_PREF_DIR "conf"
#define ML_CACHE_DIR "cache"
#define ML_TMP_DIR "/tmp/moonlight-tv"
#else
#define ML_PREF_DIR "conf-lab"
#define ML_CACHE_DIR "cache-lab"
#define ML_TMP_DIR "/tmp/moonlight-lab"
#endif

char *path_assets() {
    const char *basedir = SDL_getenv("HOME");
    return path_join(basedir, "assets");
}

char *path_pref(bool *persistent) {
    const char *basedir = SDL_getenv("HOME");
    char *confdir = path_join(basedir, ML_PREF_DIR);
    if (path_dir_ensure(confdir) == -1) {
        free(confdir);
        confdir = strdup(ML_TMP_DIR "/conf");
        path_dir_ensure(confdir);
        *persistent = false;
    } else {
        *persistent = true;
    }
    return confdir;
}

char *path_cache() {
    const char *basedir = SDL_getenv("HOME");
    char *cachedir = path_join(basedir, ML_CACHE_DIR);
    if (path_dir_ensure(cachedir) == -1) {
        free(cachedir);
        cachedir = strdup(ML_TMP_DIR "/cache");
        path_dir_ensure(cachedir);
    }
    return cachedir;
}