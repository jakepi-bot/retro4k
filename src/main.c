#include "r4k.h"

extern const R4KGame GAME_DROP;
extern const R4KGame GAME_CAPSULE;
extern const R4KGame GAME_RUNNER;

int main(int argc, char **argv)
{
    const R4KGame *games[] = { &GAME_DROP, &GAME_CAPSULE, &GAME_RUNNER };
    return r4k_main(games, 3, argc, argv);
}
