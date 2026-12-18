/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "identity-read.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct { unsigned calls, fail_at, remapped; } model_t;

static int observe(model_t *m, unsigned pci, uint32_t offset, uint32_t *out)
{
    ++m->calls;
    assert(m->calls <= 4U);
    if (m->calls == 1U) { assert(pci && offset == 8U); *out = 0x04800002U; }
    else if (m->calls == 2U) {
        assert(pci && offset == 0x40U); *out = m->remapped ? 7U : 3U;
    } else if (m->calls == 3U && !m->remapped) {
        assert(!pci && offset == 0x21cU); *out = 0xc0de0600U;
    } else { assert(!pci && offset == 0U); *out = 0x3fU; }
    /* Error after modifying callback output must not publish a partial result. */
    return m->calls == m->fail_at ? -1 : 0;
}
static int mmio(void *p, uint32_t a, uint32_t *v) { return observe(p, 0U, a, v); }
static int pci(void *p, uint32_t a, uint32_t *v) { return observe(p, 1U, a, v); }

int main(void)
{
    unsigned remapped, fault;
    model_t m = {0};
    nq_sst_io_t io = {0};
    nq_identity_observation_t value, before;
    io.context = &m; io.read32 = mmio; io.pci_read32 = pci;
    memset(&before, 0xa5, sizeof(before));
    for (remapped = 0; remapped < 2U; ++remapped) {
        unsigned count = remapped ? 3U : 4U;
        for (fault = 0; fault <= count; ++fault) {
            m = (model_t){0, fault, remapped}; value = before;
            assert(identity_read(&io, &value) == (fault ? NQ_SST_IO_ERROR : NQ_SST_OK));
            assert(m.calls == (fault ? fault : count));
            if (fault) assert(!memcmp(&value, &before, sizeof(value)));
            else {
                assert(value.pci_class_revision == 0x04800002U && value.status == 0x3fU);
                assert(value.init_enable == (remapped ? 7U : 3U));
                assert(value.fbi_init3_valid == !remapped);
                assert(value.fbi_init3 == (remapped ? 0U : 0xc0de0600U));
            }
        }
    }
    m.calls = 0; value = before;
    assert(identity_read(NULL, &value) == NQ_SST_INVALID);
    assert(identity_read(&io, NULL) == NQ_SST_INVALID);
    io.read32 = NULL;
    assert(identity_read(&io, &value) == NQ_SST_INVALID);
    io.read32 = mmio; io.pci_read32 = NULL;
    assert(identity_read(&io, &value) == NQ_SST_INVALID);
    assert(m.calls == 0U && !memcmp(&value, &before, sizeof(value)));
    puts("Identity reader PASS: raw/remapped observations, seven after-effect failures, invalid inputs; no write callbacks.");
    return 0;
}
