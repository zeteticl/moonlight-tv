#pragma once
#include <stdint.h>
#include <string.h>

enum { LAB_SLOTS = 12 };
typedef struct {
    uint32_t host;
    int game, profile;
} lab_slot_t;

// Local lookup key only. No PC name, title, address or credentials in this list.
static inline uint32_t lab_host_key(const char *id) {
    if (!id || !*id) return 0;
    uint32_t n = 2166136261u;
    for (; *id; id++) {
        unsigned char c = (unsigned char)*id;
        if (c >= 'A' && c <= 'Z') c += 'a'-'A';
        n = (n ^ c) * 16777619u;
    }
    return n ? n : 1;
}

static inline int lab_lookup(const lab_slot_t slots[], uint32_t host, int game) {
    for (int i=0; host && i<LAB_SLOTS; ++i)
        if (slots[i].host == host && slots[i].game == game) return slots[i].profile;
    return 0;
}
static inline void lab_remember(lab_slot_t slots[], uint32_t host, int game, int profile) {
    if (!host) return;
    int i=0;
    while (i < LAB_SLOTS-1 && !(slots[i].host == host && slots[i].game == game)) i++;
    memmove(slots+1,slots,i*sizeof(*slots));
    slots[0]=(lab_slot_t){host,game,profile};
}
