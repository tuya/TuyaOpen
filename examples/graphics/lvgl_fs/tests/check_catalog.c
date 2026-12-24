#include "gif_catalog.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    gif_asset_t assets[GIF_LIMIT];
    uint32_t bytes;
    assert(argc == 3);
    unsigned count = gif_catalog_scan(assets, &bytes);
    assert(count == strtoul(argv[1], NULL, 10));
    assert(bytes == strtoul(argv[2], NULL, 10));
    for (unsigned i = 0; i < count; ++i) {
        assert(strncmp(assets[i].path, "F:" GIF_DIRECTORY "/", sizeof("F:" GIF_DIRECTORY "/") - 1) == 0);
        assert(assets[i].width && assets[i].height);
        assert(gif_stride(assets[i].width) * assets[i].height <= bytes);
    }
}
