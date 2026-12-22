/* SPDX-License-Identifier: MPL-2.0 */
/* The mailbox under load: a writer and a reader on two real cores, flat out. Every frame read must be whole (every
 * word the same step's), stay whole while held, and never be older than the one before. */
#include <pthread.h>
#include <stdio.h>
#include "drone_engine.h"
static drone_mailbox_t mb;
static uint32_t stop;
#define WORDS (sizeof(drone_frame_t) / 4u)
static void *writer(void *a)
{
    uint32_t n = 0, i;
    (void)a;
    while (!DRONE_LOAD(&stop)) {
        uint32_t *w = (uint32_t *)drone_mailbox_begin(&mb);
        n++;
        for (i = 0; i < WORDS; i++)
            DRONE_STORE(&w[i], n);
        drone_mailbox_publish(&mb);
    }
    return (void *)(uintptr_t)n;
}
int main(void)
{
    pthread_t t;
    uint32_t last = 0, torn = 0, back = 0, fresh = 0, r, i, pass;
    void *n;
    drone_mailbox_init(&mb);
    pthread_create(&t, 0, writer, 0);
    for (r = 0; r < 2000000u; r++) {
        const uint32_t *w = (const uint32_t *)drone_mailbox_claim(&mb);
        uint32_t v = DRONE_LOAD(&w[0]);
        for (pass = 0; pass < 2u; pass++)
            for (i = 0; i < WORDS; i++)
                torn += DRONE_LOAD(&w[i]) != v;
        back += v < last;
        fresh += v != last;
        last = v;
    }
    DRONE_STORE(&stop, 1u);
    pthread_join(t, &n);
    printf("handoff: %u frames written, %u claims, %u fresh, %u torn words, %u out of order\n", (unsigned)(uintptr_t)n, r, fresh, torn, back);
    return torn || back || fresh < 1000u;
}
