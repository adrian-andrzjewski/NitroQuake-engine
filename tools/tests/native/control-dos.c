/* SPDX-License-Identifier: GPL-2.0-or-later
 * Target execution of the existing device model. No real PCI or MMIO adapter.
 */
#ifdef NDEBUG
#error Control observer assertions must remain enabled
#endif
#define main control_model_main
#include "device.c"
#undef main

typedef char control_target32[(sizeof(void *) == 4 && sizeof(uint32_t) == 4) ? 1 : -1];

int main(int argc, char **argv)
{
    int result;
    printf("CONTROL_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE\n");
    if (argc == 2 && !strcmp(argv[1], "--fail-assert")) {
        mock_t board;
        if (!freopen("NEGERR.TXT", "w", stderr) || setvbuf(stderr, NULL, _IONBF, 0)) return 2;
        printf("CONTROL_NEGATIVE=ARMED\n");
        if (fflush(stdout)) return 2;
        reset(&board, NQ_SST_DAC_ICS);
        /* Deliberately violate the model's protected-init permission check. */
        write32(&board, 0x214U, 0);
        printf("CONTROL_NEGATIVE=UNEXPECTED_SUCCESS\n");
        return 0;
    }
    if (argc != 1) return 2;
    result = control_model_main();
    if (result) return result;
    printf("CONTROL_DOS=PASS POST_EFFECT=2055 COMBINED=260 POINTERS=32\n");
    return 0;
}
