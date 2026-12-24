/* Optional read-only media inspection for boards with no console attached. */
#include "gd32h77x_config.h"
#if !ENABLE_GD32H77X_SPI_NOR
#error "EXAMPLE_FS_GD32_NOR_PROBE requires SPI NOR in the platform configuration"
#endif
#include "gd32h77x_spi_nor.h"
#include "tal_api.h"
#include <string.h>

static volatile struct {
    uint32_t jedec_id;
    uint32_t capacity;
    uint32_t checked;
    uint32_t last_used_end;
    uint32_t header[4];
    int32_t result;
} nor_probe;

void example_fs_probe_nor(void)
{
    gd32h77x_spi_nor_info_t info;
    static uint32_t buf[1024];
    nor_probe.result = -1;
    if (gd32h77x_spi_nor_get_info(&info) != OPRT_OK || info.size % sizeof(buf)) return;
    nor_probe.jedec_id = info.jedec_id;
    nor_probe.capacity = info.size;
    for (uint32_t pos = 0; pos < info.size; pos += sizeof(buf)) {
        if (gd32h77x_spi_nor_read(pos, buf, sizeof(buf)) != OPRT_OK) {
            PR_ERR("NOR read failed at 0x%08lx", (unsigned long)pos);
            return;
        }
        if (pos == 0) {
            for (unsigned i = 0; i < 4; ++i) nor_probe.header[i] = buf[i];
        }
        for (unsigned i = 0; i < sizeof(buf) / sizeof(buf[0]); ++i) {
            if (buf[i] != UINT32_MAX) {
                nor_probe.last_used_end = pos + sizeof(buf);
                break;
            }
        }
        nor_probe.checked = pos + sizeof(buf);
        if (nor_probe.checked % (256 * 1024) == 0) tal_system_sleep(1);
    }
    nor_probe.result = 0;
    PR_NOTICE("NOR checked %lu bytes, last nonempty 4 KiB block ends at 0x%08lx",
              (unsigned long)nor_probe.checked, (unsigned long)nor_probe.last_used_end);
}
