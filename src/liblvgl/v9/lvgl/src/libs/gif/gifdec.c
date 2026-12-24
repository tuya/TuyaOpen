#include "gifdec.h"
#include "gifdec_private.h"
#include "../../misc/lv_log.h"
#include "../../stdlib/lv_mem.h"
#include "../../misc/lv_color.h"
#if LV_USE_GIF

#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#undef  MIN
#define MIN(A, B) ((A) < (B) ? (A) : (B))

#undef  MAX
#define MAX(A, B) ((A) > (B) ? (A) : (B))

typedef struct Entry {
    uint16_t length;
    uint16_t prefix;
    uint8_t  suffix;
} Entry;

typedef struct Table {
    int bulk;
    int nentries;
    Entry * entries;
} Table;

#if LV_GIF_CACHE_DECODE_DATA
#define LZW_MAXBITS                 12
#define LZW_TABLE_SIZE              (1 << LZW_MAXBITS)
#define LZW_CACHE_SIZE              (LZW_TABLE_SIZE * 4)
#endif

static gd_GIF  * gif_open(gd_GIF * gif, const gifdec_canvas_t * external_canvas);
static bool f_gif_open(gd_GIF * gif, const void * path, bool is_file);
static void f_gif_read(gd_GIF * gif, void * buf, size_t len);
static int f_gif_seek(gd_GIF * gif, size_t pos, int k);
static void f_gif_close(gd_GIF * gif);
static void fill_external_canvas(gd_GIF * gif, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                                 const uint8_t * color, uint8_t opacity);

#if LV_USE_DRAW_SW_ASM == LV_DRAW_SW_ASM_HELIUM
    #include "gifdec_mve.h"
#endif

static uint16_t
read_num(gd_GIF * gif)
{
    uint8_t bytes[2];

    f_gif_read(gif, bytes, 2);
    return bytes[0] + (((uint16_t) bytes[1]) << 8);
}

gd_GIF *
gd_open_gif_file(const char * fname)
{
    gd_GIF gif_base;
    memset(&gif_base, 0, sizeof(gif_base));

    bool res = f_gif_open(&gif_base, fname, true);
    if(!res) return NULL;

    return gif_open(&gif_base, NULL);
}

gd_GIF *
gd_open_gif_data(const void * data)
{
    gd_GIF gif_base;
    memset(&gif_base, 0, sizeof(gif_base));

    bool res = f_gif_open(&gif_base, data, false);
    if(!res) return NULL;

    return gif_open(&gif_base, NULL);
}

gd_GIF * gifdec_open_data_with_canvas(const void * data, const gifdec_canvas_t * canvas)
{
    if(data == NULL || canvas == NULL || canvas->data == NULL || canvas->stride == 0U) return NULL;

    gd_GIF gif_base;
    memset(&gif_base, 0, sizeof(gif_base));
    if(!f_gif_open(&gif_base, data, false)) return NULL;

    return gif_open(&gif_base, canvas);
}

gd_GIF * gifdec_open_file_with_canvas(const char * fname, const gifdec_canvas_t * canvas)
{
    if(fname == NULL || canvas == NULL || canvas->data == NULL || canvas->stride == 0U) return NULL;

    gd_GIF gif_base;
    memset(&gif_base, 0, sizeof(gif_base));
    if(!f_gif_open(&gif_base, fname, true)) return NULL;

    return gif_open(&gif_base, canvas);
}

static uint32_t canvas_pixel(const uint8_t * color, uint8_t opacity)
{
    return ((uint32_t)opacity << 24) | ((uint32_t)color[0] << 16) |
           ((uint32_t)color[1] << 8) | color[2];
}

static void fill_external_canvas(gd_GIF * gif, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                                 const uint8_t * color, uint8_t opacity)
{
    volatile uint32_t * canvas = (volatile uint32_t *)gif->canvas;
    const uint32_t pixel = canvas_pixel(color, opacity);

    for(uint32_t row = 0; row < height; ++row) {
        volatile uint32_t * dest = canvas + (y + row) * gif->canvas_stride + x;
        for(uint32_t col = 0; col < width; ++col) dest[col] = pixel;
    }
}

static gd_GIF * gif_open(gd_GIF * gif_base, const gifdec_canvas_t * external_canvas)
{
    uint8_t sigver[3];
    uint16_t width, height, depth;
    uint8_t fdsz, bgidx, aspect;
    uint8_t * bgcolor;
    int gct_sz;
    gd_GIF * gif = NULL;

    /* Header */
    f_gif_read(gif_base, sigver, 3);
    if(memcmp(sigver, "GIF", 3) != 0) {
        LV_LOG_WARN("invalid signature\n");
        goto fail;
    }
    /* Version */
    f_gif_read(gif_base, sigver, 3);
    if(memcmp(sigver, "89a", 3) != 0) {
        LV_LOG_WARN("invalid version\n");
        goto fail;
    }
    /* Width x Height */
    width  = read_num(gif_base);
    height = read_num(gif_base);
    const size_t pixel_count = (size_t)width * height;
    if(width == 0U || height == 0U || pixel_count / width != height) goto fail;
    if(external_canvas != NULL) {
        if(((uintptr_t)external_canvas->data & 3U) != 0U ||
           external_canvas->stride < (uint32_t)width * sizeof(uint32_t) ||
           (external_canvas->stride & 3U) != 0U ||
           external_canvas->stride > external_canvas->size / height) goto fail;
    }
    /* FDSZ */
    f_gif_read(gif_base, &fdsz, 1);
    /* Presence of GCT */
    if(!(fdsz & 0x80)) {
        LV_LOG_WARN("no global color table\n");
        goto fail;
    }
    /* Color Space's Depth */
    depth = ((fdsz >> 4) & 7) + 1;
    /* Ignore Sort Flag. */
    /* GCT Size */
    gct_sz = 1 << ((fdsz & 0x07) + 1);
    /* Background Color Index */
    f_gif_read(gif_base, &bgidx, 1);
    /* Aspect Ratio */
    f_gif_read(gif_base, &aspect, 1);
    /* Keep the original allocation for internal canvases. External canvases only
     * need the frame indices and LZW state in the decoder allocation. */
    size_t available = SIZE_MAX - sizeof(gd_GIF);
#if LV_GIF_CACHE_DECODE_DATA
    available -= LZW_CACHE_SIZE + 1U;
#endif
    if(gif_base->io_error || bgidx >= gct_sz || pixel_count > available / 5U) goto fail;
    size_t extra_size = external_canvas == NULL ? 5U * pixel_count : pixel_count;
#if LV_GIF_CACHE_DECODE_DATA
    if(extra_size & 1U) extra_size++;
    extra_size += LZW_CACHE_SIZE;
#endif
    gif = lv_malloc(sizeof(gd_GIF) + extra_size);
    if(!gif) goto fail;
    memcpy(gif, gif_base, sizeof(gd_GIF));
    gif->width  = width;
    gif->height = height;
    gif->depth  = depth;
    /* Read GCT */
    gif->gct.size = gct_sz;
    f_gif_read(gif, gif->gct.colors, 3 * gif->gct.size);
    gif->palette = &gif->gct;
    gif->bgindex = bgidx;
    gif->frame = (uint8_t *) &gif[1];
    if(external_canvas != NULL) {
        gif->canvas = external_canvas->data;
        gif->canvas_stride = external_canvas->stride / sizeof(uint32_t);
        gif->canvas_external = 1U;
    }
    else {
        gif->canvas = gif->frame;
        gif->frame += 4U * pixel_count;
    }
    if(gif->bgindex) {
        memset(gif->frame, gif->bgindex, gif->width * gif->height);
    }
    bgcolor = &gif->palette->colors[gif->bgindex * 3];
    #if LV_GIF_CACHE_DECODE_DATA
    gif->lzw_cache = (uint8_t *)&gif[1] + extra_size - LZW_CACHE_SIZE;
    #endif

    if(gif->canvas_external) {
        fill_external_canvas(gif, 0, 0, width, height, bgcolor, 0xff);
    }
    else {
#ifdef GIFDEC_FILL_BG
        GIFDEC_FILL_BG(gif->canvas, gif->width * gif->height, 1, gif->width * gif->height, bgcolor, 0xff);
#else
        for(int i = 0; i < gif->width * gif->height; i++) {
            gif->canvas[i * 4 + 0] = *(bgcolor + 2);
            gif->canvas[i * 4 + 1] = *(bgcolor + 1);
            gif->canvas[i * 4 + 2] = *(bgcolor + 0);
            gif->canvas[i * 4 + 3] = 0xff;
        }
#endif
    }
    gif->anim_start = f_gif_seek(gif, 0, LV_FS_SEEK_CUR);
    gif->loop_count = -1;
    if(!gif->io_error) return gif;
    lv_free(gif);
fail:
    f_gif_close(gif_base);
    return NULL;
}

static void
discard_sub_blocks(gd_GIF * gif)
{
    uint8_t size;

    do {
        f_gif_read(gif, &size, 1);
        if(size) f_gif_seek(gif, size, LV_FS_SEEK_CUR);
    } while(size && !gif->io_error);
}

static void
read_plain_text_ext(gd_GIF * gif)
{
    if(gif->plain_text) {
        uint16_t tx, ty, tw, th;
        uint8_t cw, ch, fg, bg;
        size_t sub_block;
        f_gif_seek(gif, 1, LV_FS_SEEK_CUR); /* block size = 12 */
        tx = read_num(gif);
        ty = read_num(gif);
        tw = read_num(gif);
        th = read_num(gif);
        f_gif_read(gif, &cw, 1);
        f_gif_read(gif, &ch, 1);
        f_gif_read(gif, &fg, 1);
        f_gif_read(gif, &bg, 1);
        sub_block = f_gif_seek(gif, 0, LV_FS_SEEK_CUR);
        gif->plain_text(gif, tx, ty, tw, th, cw, ch, fg, bg);
        f_gif_seek(gif, sub_block, LV_FS_SEEK_SET);
    }
    else {
        /* Discard plain text metadata. */
        f_gif_seek(gif, 13, LV_FS_SEEK_CUR);
    }
    /* Discard plain text sub-blocks. */
    discard_sub_blocks(gif);
}

static void
read_graphic_control_ext(gd_GIF * gif)
{
    uint8_t rdit;

    /* Discard block size (always 0x04). */
    f_gif_seek(gif, 1, LV_FS_SEEK_CUR);
    f_gif_read(gif, &rdit, 1);
    gif->gce.disposal = (rdit >> 2) & 3;
    gif->gce.input = rdit & 2;
    gif->gce.transparency = rdit & 1;
    gif->gce.delay = read_num(gif);
    f_gif_read(gif, &gif->gce.tindex, 1);
    /* Skip block terminator. */
    f_gif_seek(gif, 1, LV_FS_SEEK_CUR);
}

static void
read_comment_ext(gd_GIF * gif)
{
    if(gif->comment) {
        size_t sub_block = f_gif_seek(gif, 0, LV_FS_SEEK_CUR);
        gif->comment(gif);
        f_gif_seek(gif, sub_block, LV_FS_SEEK_SET);
    }
    /* Discard comment sub-blocks. */
    discard_sub_blocks(gif);
}

static void
read_application_ext(gd_GIF * gif)
{
    char app_id[8];
    char app_auth_code[3];
    uint16_t loop_count;

    /* Discard block size (always 0x0B). */
    f_gif_seek(gif, 1, LV_FS_SEEK_CUR);
    /* Application Identifier. */
    f_gif_read(gif, app_id, 8);
    /* Application Authentication Code. */
    f_gif_read(gif, app_auth_code, 3);
    if(!strncmp(app_id, "NETSCAPE", sizeof(app_id))) {
        /* Discard block size (0x03) and constant byte (0x01). */
        f_gif_seek(gif, 2, LV_FS_SEEK_CUR);
        loop_count = read_num(gif);
        if(gif->loop_count < 0) {
            if(loop_count == 0) {
                gif->loop_count = 0;
            }
            else {
                gif->loop_count = loop_count + 1;
            }
        }
        /* Skip block terminator. */
        f_gif_seek(gif, 1, LV_FS_SEEK_CUR);
    }
    else if(gif->application) {
        size_t sub_block = f_gif_seek(gif, 0, LV_FS_SEEK_CUR);
        gif->application(gif, app_id, app_auth_code);
        f_gif_seek(gif, sub_block, LV_FS_SEEK_SET);
        discard_sub_blocks(gif);
    }
    else {
        discard_sub_blocks(gif);
    }
}

static void
read_ext(gd_GIF * gif)
{
    uint8_t label;

    f_gif_read(gif, &label, 1);
    switch(label) {
        case 0x01:
            read_plain_text_ext(gif);
            break;
        case 0xF9:
            read_graphic_control_ext(gif);
            break;
        case 0xFE:
            read_comment_ext(gif);
            break;
        case 0xFF:
            read_application_ext(gif);
            break;
        default:
            LV_LOG_WARN("unknown extension: %02X\n", label);
    }
}

#if LV_GIF_CACHE_DECODE_DATA
/* GIF codes can span sub-blocks. Keep the partial code in bits while fetching
 * the next payload. The file cursor is always at the next length byte. */
typedef struct {
    uint32_t bits;
    unsigned available;
    uint8_t payload[255];
    unsigned pos, size;
} lzw_input_t;

static int next_code(gd_GIF * gif, lzw_input_t * input, unsigned width)
{
    while(input->available < width) {
        if(input->pos == input->size) {
            uint8_t size;
            f_gif_read(gif, &size, 1);
            if(!size || gif->io_error) return -1;
            f_gif_read(gif, input->payload, size);
            if(gif->io_error) return -1;
            input->pos = 0;
            input->size = size;
        }
        input->bits |= (uint32_t)input->payload[input->pos++] << input->available;
        input->available += 8;
    }
    int code = input->bits & ((1U << width) - 1U);
    input->bits >>= width;
    input->available -= width;
    return code;
}

static int read_image_data(gd_GIF * gif, int interlace)
{
    uint8_t minimum;
    f_gif_read(gif, &minimum, 1);
    if(gif->io_error || minimum < 2 || minimum > 8) return -1;

    lzw_input_t input = {0};
    const int clear = 1 << minimum;
    const int stop = clear + 1;
    unsigned width = minimum + 1;
    int next = stop + 1, previous = -1;
    uint8_t first = 0;
    uint8_t * stack = gif->lzw_cache;
    uint8_t * suffix = stack + LZW_TABLE_SIZE;
    uint16_t * prefix = (uint16_t *)(suffix + LZW_TABLE_SIZE);
    uint32_t remaining = (uint32_t)gif->fw * gif->fh;
    unsigned x = 0, y = 0, pass = 0;
    uint8_t * base = gif->frame + (size_t)gif->fy * gif->width + gif->fx;
    uint8_t * row = base;

    while(remaining) {
        int code = next_code(gif, &input, width);
        if(code == clear) {
            next = stop + 1;
            width = minimum + 1;
            previous = -1;
            continue;
        }
        if(code < 0 || code == stop || code > next) return -1;
        int key = code;
        unsigned n = 0;
        if(key == next) {
            if(previous < 0) return -1;
            stack[n++] = first;
            key = previous;
        }
        /* Every prefix names an older entry, so chains are strictly decreasing. */
        while(key > stop) {
            stack[n++] = suffix[key];
            key = prefix[key];
        }
        first = (uint8_t)key;
        stack[n++] = first;
        if(n > remaining) return -1;
        if(previous >= 0 && next < LZW_TABLE_SIZE) {
            prefix[next] = (uint16_t)previous;
            suffix[next++] = first;
            if(next == (1 << width) && width < LZW_MAXBITS) ++width;
        }
        previous = code;
        while(n) {
            row[x++] = stack[--n];
            if(--remaining == 0) break;
            if(x != gif->fw) continue;
            x = 0;
            if(interlace) {
                static const unsigned step[] = {8, 8, 4, 2};
                y += step[pass];
                while(y >= gif->fh) {
                    if(pass == 3) return -1;
                    y = 4U >> pass++;
                }
            }
            else ++y;
            row = base + (size_t)y * gif->width;
        }
    }
    /* Skip any payloads after the last pixel, including the zero terminator.
     * Do not pre-scan the frame and seek back through the flash cache. */
    discard_sub_blocks(gif);
    return gif->io_error ? -1 : 0;
}
#else
static uint16_t
get_key(gd_GIF *gif, int key_size, uint8_t *sub_len, uint8_t *shift, uint8_t *byte)
{
    int bits_read;
    int rpad;
    int frag_size;
    uint16_t key;

    key = 0;
    for (bits_read = 0; bits_read < key_size; bits_read += frag_size) {
        rpad = (*shift + bits_read) % 8;
        if (rpad == 0) {
            /* Update byte. */
            if (*sub_len == 0) {
                f_gif_read(gif, sub_len, 1); /* Must be nonzero! */
                if (*sub_len == 0) return 0x1000;
            }
            f_gif_read(gif, byte, 1);
            (*sub_len)--;
        }
        frag_size = MIN(key_size - bits_read, 8 - rpad);
        key |= ((uint16_t) ((*byte) >> rpad)) << bits_read;
    }
    /* Clear extra bits to the left. */
    key &= (1 << key_size) - 1;
    *shift = (*shift + key_size) % 8;
    return key;
}

static Table *
new_table(int key_size)
{
    int key;
    int init_bulk = MAX(1 << (key_size + 1), 0x100);
    Table * table = lv_malloc(sizeof(*table) + sizeof(Entry) * init_bulk);
    if(table) {
        table->bulk = init_bulk;
        table->nentries = (1 << key_size) + 2;
        table->entries = (Entry *) &table[1];
        for(key = 0; key < (1 << key_size); key++)
            table->entries[key] = (Entry) {
            1, 0xFFF, key
        };
    }
    return table;
}

/* Add table entry. Return value:
 *  0 on success
 *  +1 if key size must be incremented after this addition
 *  -1 if could not realloc table */
static int
add_entry(Table ** tablep, uint16_t length, uint16_t prefix, uint8_t suffix)
{
    Table * table = *tablep;
    if(table->nentries == table->bulk) {
        table->bulk *= 2;
        table = lv_realloc(table, sizeof(*table) + sizeof(Entry) * table->bulk);
        if(!table) return -1;
        table->entries = (Entry *) &table[1];
        *tablep = table;
    }
    table->entries[table->nentries] = (Entry) {
        length, prefix, suffix
    };
    table->nentries++;
    if((table->nentries & (table->nentries - 1)) == 0)
        return 1;
    return 0;
}

/* Compute output index of y-th input line, in frame of height h. */
static int
interlaced_line_index(int h, int y)
{
    int p; /* number of lines in current pass */

    p = (h - 1) / 8 + 1;
    if(y < p)  /* pass 1 */
        return y * 8;
    y -= p;
    p = (h - 5) / 8 + 1;
    if(y < p)  /* pass 2 */
        return y * 8 + 4;
    y -= p;
    p = (h - 3) / 4 + 1;
    if(y < p)  /* pass 3 */
        return y * 4 + 2;
    y -= p;
    /* pass 4 */
    return y * 2 + 1;
}

/* Decompress image pixels.
 * Return 0 on success or -1 on out-of-memory (w.r.t. LZW code table). */
static int
read_image_data(gd_GIF * gif, int interlace)
{
    uint8_t sub_len, shift, byte;
    int init_key_size, key_size, table_is_full = 0;
    int frm_off, frm_size, str_len = 0, i, p, x, y;
    uint16_t key, clear, stop;
    int ret;
    Table * table;
    Entry entry = {0};
    size_t start, end;

    f_gif_read(gif, &byte, 1);
    if(gif->io_error || byte < 2 || byte > 8) return -1;
    key_size = (int) byte;
    start = f_gif_seek(gif, 0, LV_FS_SEEK_CUR);
    discard_sub_blocks(gif);
    end = f_gif_seek(gif, 0, LV_FS_SEEK_CUR);
    f_gif_seek(gif, start, LV_FS_SEEK_SET);
    clear = 1 << key_size;
    stop = clear + 1;
    table = new_table(key_size);
    key_size++;
    init_key_size = key_size;
    sub_len = shift = 0;
    key = get_key(gif, key_size, &sub_len, &shift, &byte); /* clear code */
    frm_off = 0;
    ret = 0;
    frm_size = gif->fw * gif->fh;
    while(frm_off < frm_size) {
        if(key == clear) {
            key_size = init_key_size;
            table->nentries = (1 << (key_size - 1)) + 2;
            table_is_full = 0;
        }
        else if(!table_is_full) {
            ret = add_entry(&table, str_len + 1, key, entry.suffix);
            if(ret == -1) {
                lv_free(table);
                return -1;
            }
            if(table->nentries == 0x1000) {
                ret = 0;
                table_is_full = 1;
            }
        }
        key = get_key(gif, key_size, &sub_len, &shift, &byte);
        if(key == clear) continue;
        if(key == stop || key == 0x1000) break;
        if(ret == 1) key_size++;
        entry = table->entries[key];
        str_len = entry.length;
        for(i = 0; i < str_len; i++) {
            p = frm_off + entry.length - 1;
            x = p % gif->fw;
            y = p / gif->fw;
            if(interlace)
                y = interlaced_line_index((int) gif->fh, y);
            gif->frame[(gif->fy + y) * gif->width + gif->fx + x] = entry.suffix;
            if(entry.prefix == 0xFFF)
                break;
            else
                entry = table->entries[entry.prefix];
        }
        frm_off += str_len;
        if(key < table->nentries - 1 && !table_is_full)
            table->entries[table->nentries - 1].suffix = entry.suffix;
    }
    lv_free(table);
    if(key == stop) f_gif_read(gif, &sub_len, 1);  /* Must be zero! */
    f_gif_seek(gif, end, LV_FS_SEEK_SET);
    return 0;
}

#endif

/* Read image.
 * Return 0 on success or -1 on out-of-memory (w.r.t. LZW code table). */
static int
read_image(gd_GIF * gif)
{
    uint8_t fisrz;
    int interlace;

    /* Image Descriptor. */
    gif->fx = read_num(gif);
    gif->fy = read_num(gif);
    gif->fw = read_num(gif);
    gif->fh = read_num(gif);
    if(!gif->fw || !gif->fh || (uint32_t)gif->fx + gif->fw > gif->width ||
       (uint32_t)gif->fy + gif->fh > gif->height) return -1;
    f_gif_read(gif, &fisrz, 1);
    interlace = fisrz & 0x40;
    /* Ignore Sort Flag. */
    /* Local Color Table? */
    if(fisrz & 0x80) {
        /* Read LCT */
        gif->lct.size = 1 << ((fisrz & 0x07) + 1);
        f_gif_read(gif, gif->lct.colors, 3 * gif->lct.size);
        gif->palette = &gif->lct;
    }
    else
        gif->palette = &gif->gct;
    /* Image Data. */
    return read_image_data(gif, interlace);
}

static void
render_frame_rect(gd_GIF * gif, uint8_t * buffer)
{
    if(gif->canvas_external && buffer == gif->canvas) {
        volatile uint32_t * canvas = (volatile uint32_t *)gif->canvas;
        for(uint32_t row = 0; row < gif->fh; ++row) {
            uint32_t y = (uint32_t)gif->fy + row;
            for(uint32_t col = 0; col < gif->fw; ++col) {
                uint32_t x = (uint32_t)gif->fx + col;
                uint8_t index = gif->frame[y * gif->width + x];
                if(!gif->gce.transparency || index != gif->gce.tindex) {
                    const uint8_t * color = &gif->palette->colors[index * 3U];
                    canvas[y * gif->canvas_stride + x] = canvas_pixel(color, 0xff);
                }
            }
        }
        return;
    }

    int i = gif->fy * gif->width + gif->fx;
#ifdef GIFDEC_RENDER_FRAME
    GIFDEC_RENDER_FRAME(&buffer[i * 4], gif->fw, gif->fh, gif->width,
                        &gif->frame[i], gif->palette->colors,
                        gif->gce.transparency ? gif->gce.tindex : 0x100);
#else
    int j, k;
    uint8_t index, * color;

    for(j = 0; j < gif->fh; j++) {
        for(k = 0; k < gif->fw; k++) {
            index = gif->frame[(gif->fy + j) * gif->width + gif->fx + k];
            color = &gif->palette->colors[index * 3];
            if(!gif->gce.transparency || index != gif->gce.tindex) {
                buffer[(i + k) * 4 + 0] = *(color + 2);
                buffer[(i + k) * 4 + 1] = *(color + 1);
                buffer[(i + k) * 4 + 2] = *(color + 0);
                buffer[(i + k) * 4 + 3] = 0xFF;
            }
        }
        i += gif->width;
    }
#endif
}

static void
dispose(gd_GIF * gif)
{
    int i;
    uint8_t * bgcolor;
    switch(gif->gce.disposal) {
        case 2: /* Restore to background color. */
            bgcolor = &gif->palette->colors[gif->bgindex * 3];

            uint8_t opa = 0xff;
            if(gif->gce.transparency) opa = 0x00;

            if(gif->canvas_external) {
                fill_external_canvas(gif, gif->fx, gif->fy, gif->fw, gif->fh, bgcolor, opa);
                break;
            }

            i = gif->fy * gif->width + gif->fx;
#ifdef GIFDEC_FILL_BG
            GIFDEC_FILL_BG(&(gif->canvas[i * 4]), gif->fw, gif->fh, gif->width, bgcolor, opa);
#else
            int j, k;
            for(j = 0; j < gif->fh; j++) {
                for(k = 0; k < gif->fw; k++) {
                    gif->canvas[(i + k) * 4 + 0] = *(bgcolor + 2);
                    gif->canvas[(i + k) * 4 + 1] = *(bgcolor + 1);
                    gif->canvas[(i + k) * 4 + 2] = *(bgcolor + 0);
                    gif->canvas[(i + k) * 4 + 3] = opa;
                }
                i += gif->width;
            }
#endif
            break;
        case 3: /* Restore to previous, i.e., don't update canvas.*/
            break;
        default:
            /* Add frame non-transparent pixels to canvas. */
            render_frame_rect(gif, gif->canvas);
    }
}

/* Return 1 if got a frame; 0 if got GIF trailer; -1 if error. */
int
gd_get_frame(gd_GIF * gif)
{
    char sep;

    dispose(gif);
    f_gif_read(gif, &sep, 1);
    while(sep != ',') {
        if(sep == ';') {
            if(f_gif_seek(gif, gif->anim_start, LV_FS_SEEK_SET) < 0) return -1;
            if(gif->loop_count == 1 || gif->loop_count < 0) {
                return 0;
            }
            else if(gif->loop_count > 1) {
                gif->loop_count--;
            }
        }
        else if(sep == '!')
            read_ext(gif);
        else return -1;
        f_gif_read(gif, &sep, 1);
    }
    if(gif->io_error || read_image(gif) == -1 || gif->io_error)
        return -1;
    return 1;
}

void
gd_render_frame(gd_GIF * gif, uint8_t * buffer)
{
    render_frame_rect(gif, buffer);
}

void
gd_rewind(gd_GIF * gif)
{
    if(gif->canvas_external) {
        const uint8_t * bgcolor = &gif->gct.colors[gif->bgindex * 3U];
        fill_external_canvas(gif, 0, 0, gif->width, gif->height, bgcolor, 0xff);
        gif->fw = gif->fh = 0;
        gif->gce = (gd_GCE){0};
    }
    gif->loop_count = -1;
    f_gif_seek(gif, gif->anim_start, LV_FS_SEEK_SET);
}

void
gd_close_gif(gd_GIF * gif)
{
    f_gif_close(gif);
    lv_free(gif);
}

static bool f_gif_open(gd_GIF * gif, const void * path, bool is_file)
{
    gif->f_rw_p = 0;
    gif->data = NULL;
    gif->is_file = is_file;

    if(is_file) {
        lv_fs_res_t res = lv_fs_open(&gif->fd, path, LV_FS_MODE_RD);
        if(res != LV_FS_RES_OK) return false;
        else return true;
    }
    else {
        gif->data = path;
        return true;
    }
}

static void f_gif_read(gd_GIF * gif, void * buf, size_t len)
{
    if(gif->is_file) {
        uint32_t count = 0;
        if(gif->io_error || lv_fs_read(&gif->fd, buf, len, &count) != LV_FS_RES_OK || count != len) {
            gif->io_error = 1;
            memset(buf, 0, len);
        }
    }
    else {
        memcpy(buf, &gif->data[gif->f_rw_p], len);
        gif->f_rw_p += len;
    }
}

static int f_gif_seek(gd_GIF * gif, size_t pos, int k)
{
    if(gif->is_file) {
        uint32_t x;
        if(gif->io_error || lv_fs_seek(&gif->fd, pos, k) != LV_FS_RES_OK ||
           lv_fs_tell(&gif->fd, &x) != LV_FS_RES_OK) {
            gif->io_error = 1;
            return -1;
        }
        return (int)x;
    }
    else {
        if(k == LV_FS_SEEK_CUR) gif->f_rw_p += pos;
        else if(k == LV_FS_SEEK_SET) gif->f_rw_p = pos;
        return gif->f_rw_p;
    }
}

static void f_gif_close(gd_GIF * gif)
{
    if(gif->is_file) {
        lv_fs_close(&gif->fd);
    }
}

#endif /*LV_USE_GIF*/
