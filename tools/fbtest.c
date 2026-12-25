/* fbtest -- the first write to this device's display.
 *
 * Writes to whichever of the two virtual buffers is NOT currently being
 * scanned out, then flips to it with FBIOPAN_DISPLAY, holds for a few
 * seconds so a human can look at it, then restores the original yoffset.
 *
 * MainUI is still running and owns the display. This must leave the
 * framebuffer on the buffer and yoffset it started on.
 *
 * Stride comes from finfo.line_length, never from xres * 4. On this device
 * they happen to be equal (2560 == 640 * 4); relying on that is the classic
 * stride bug and it is not relied on here.
 *
 * Pixel values are written as literal ARGB8888 constants rather than being
 * assembled from vinfo's channel offsets. That is deliberate: this run is a
 * TEST of the probed layout, and building the value from vinfo would produce
 * a correct picture even if our understanding of the layout were wrong.
 * The offsets are printed so the record shows both.
 *
 * Usage:  fbtest <solid|alpha0|gradient|quad> [hold_seconds] [rot180]
 */

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define MAX_DIM 4096u   /* sanity bound; makes the fill loops bounded (11.1 rule 2) */

enum { MODE_SOLID = 0, MODE_ALPHA0 = 1, MODE_GRADIENT = 2, MODE_QUAD = 3 };

static int  parse_mode(const char *s, int *out);
static void fill_buffer(uint8_t *base, uint32_t y_base, uint32_t w, uint32_t h,
                        uint32_t stride, int mode, int rot180);
static int  pan_to(int fd, struct fb_var_screeninfo *v, uint32_t yoffset,
                   const char *label);

static int parse_mode(const char *s, int *out)
{
    if (strcmp(s, "solid") == 0)    { *out = MODE_SOLID;    return 0; }
    if (strcmp(s, "alpha0") == 0)   { *out = MODE_ALPHA0;   return 0; }
    if (strcmp(s, "gradient") == 0) { *out = MODE_GRADIENT; return 0; }
    if (strcmp(s, "quad") == 0)     { *out = MODE_QUAD;     return 0; }
    return -1;
}

static void fill_buffer(uint8_t *base, uint32_t y_base, uint32_t w, uint32_t h,
                        uint32_t stride, int mode, int rot180)
{
    uint32_t x;
    uint32_t y;

    /* The panel is mounted 180 degrees rotated. vinfo's rotate field reports 0
     * and is WRONG -- physical mounting is not something a driver can detect.
     *
     * A 180 rotation is a linear index reversal in both axes:
     *
     *     fb[(yres-1-y) * (line_length/4) + (xres-1-x)]
     *
     * which costs nothing beyond the copy plat_present() already performs.
     * In the real platform layer this belongs in plat_present() alone -- game
     * code outside src/platform/ must never know the panel is rotated. */
    for (y = 0u; y < h; ++y) {
        uint32_t  dy        = rot180 ? (h - 1u - y) : y;
        uint8_t  *row_bytes = base + (size_t)(y_base + dy) * (size_t)stride;
        uint32_t *row       = (uint32_t *)(void *)row_bytes;
        uint32_t  g         = (h > 1u) ? ((y * 255u) / (h - 1u)) : 0u;

        for (x = 0u; x < w; ++x) {
            uint32_t dx = rot180 ? (w - 1u - x) : x;
            uint32_t px;
            uint32_t r;

            switch (mode) {
            case MODE_SOLID:
                px = 0xFF0000FFu;   /* A=FF R=00 G=00 B=FF -- opaque blue */
                break;
            case MODE_ALPHA0:
                px = 0x000000FFu;   /* A=00 R=00 G=00 B=FF -- blue, alpha zero */
                break;
            case MODE_QUAD:
                /* Discriminator: black screen, one solid red rectangle in
                 * the TOP-LEFT quadrant. One colour, one asymmetric position.
                 * Distinguishes an R/G channel swap from a 180-degree panel
                 * rotation -- a solid fill cannot separate them, and the
                 * gradient fits both. */
                px = ((x < (w / 2u)) && (y < (h / 2u)))
                       ? 0xFFFF0000u    /* A=FF R=FF G=00 B=00 -- opaque red   */
                       : 0xFF000000u;   /* A=FF R=00 G=00 B=00 -- opaque black */
                break;
            default:
                r  = (w > 1u) ? ((x * 255u) / (w - 1u)) : 0u;
                px = 0xFF000000u | (r << 16) | (g << 8);  /* A=FF, R ramps x, G ramps y, B=0 */
                break;
            }
            row[dx] = px;
        }
    }
}

static int pan_to(int fd, struct fb_var_screeninfo *v, uint32_t yoffset,
                  const char *label)
{
    v->yoffset  = yoffset;
    v->activate = FB_ACTIVATE_VBL;
    if (ioctl(fd, FBIOPAN_DISPLAY, v) != 0) {
        fprintf(stderr, "fbtest: FBIOPAN_DISPLAY(%s, yoffset=%u) failed: %s\n",
                label, yoffset, strerror(errno));
        return -1;
    }
    printf("  panned %s -> yoffset=%u\n", label, yoffset);
    (void)fflush(stdout);
    return 0;
}

int main(int argc, char **argv)
{
    struct fb_var_screeninfo vinfo;
    struct fb_fix_screeninfo finfo;
    const char *path = "/dev/fb0";
    uint8_t  *base;
    uint32_t  orig_yoffset;
    uint32_t  target_yoffset;
    size_t    need;
    int       fd;
    int       mode = MODE_SOLID;
    int       hold = 12;
    int       rot180 = 0;
    int       rc   = 0;

    if (argc < 2 || parse_mode(argv[1], &mode) != 0) {
        fprintf(stderr, "usage: %s <solid|alpha0|gradient|quad> [hold_seconds] [rot180]\n", argv[0]);
        return 2;
    }
    if (argc > 2) {
        hold = atoi(argv[2]);
        if (hold < 1 || hold > 120) { hold = 12; }
    }
    if (argc > 3 && strcmp(argv[3], "rot180") == 0) { rot180 = 1; }

    memset(&vinfo, 0, sizeof vinfo);
    memset(&finfo, 0, sizeof finfo);

    fd = open(path, O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "fbtest: open(%s) failed: %s\n", path, strerror(errno));
        return 1;
    }
    if (ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) != 0) {
        fprintf(stderr, "fbtest: FBIOGET_VSCREENINFO failed: %s\n", strerror(errno));
        (void)close(fd);
        return 1;
    }
    if (ioctl(fd, FBIOGET_FSCREENINFO, &finfo) != 0) {
        fprintf(stderr, "fbtest: FBIOGET_FSCREENINFO failed: %s\n", strerror(errno));
        (void)close(fd);
        return 1;
    }

    if (vinfo.xres == 0u || vinfo.yres == 0u ||
        vinfo.xres > MAX_DIM || vinfo.yres > MAX_DIM ||
        vinfo.bits_per_pixel != 32u || finfo.line_length == 0u) {
        fprintf(stderr, "fbtest: refusing to draw: unexpected geometry "
                        "%ux%u %ubpp line_length=%u\n",
                vinfo.xres, vinfo.yres, vinfo.bits_per_pixel, finfo.line_length);
        (void)close(fd);
        return 1;
    }

    orig_yoffset = vinfo.yoffset;
    /* Write to the buffer that is NOT being scanned out. */
    target_yoffset = (orig_yoffset == 0u) ? vinfo.yres : 0u;

    need = (size_t)(target_yoffset + vinfo.yres) * (size_t)finfo.line_length;
    if (need > (size_t)finfo.smem_len) {
        fprintf(stderr, "fbtest: target buffer would exceed smem_len "
                        "(need %lu, have %u)\n",
                (unsigned long)need, finfo.smem_len);
        (void)close(fd);
        return 1;
    }

    printf("mode           = %s\n", argv[1]);
    printf("geometry       = %ux%u, %u bpp, line_length=%u\n",
           vinfo.xres, vinfo.yres, vinfo.bits_per_pixel, finfo.line_length);
    printf("channel offsets: A@%u R@%u G@%u B@%u\n",
           vinfo.transp.offset, vinfo.red.offset,
           vinfo.green.offset, vinfo.blue.offset);
    printf("orig yoffset   = %u  (buffer on screen now)\n", orig_yoffset);
    printf("target yoffset = %u  (writing here, off screen)\n", target_yoffset);
    printf("hold           = %d s\n", hold);
    printf("rot180         = %s\n", rot180 ? "YES -- present path reverses both axes" : "no");
    (void)fflush(stdout);

    base = (uint8_t *)mmap(NULL, (size_t)finfo.smem_len,
                           PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (base == MAP_FAILED) {
        fprintf(stderr, "fbtest: mmap(%u) failed: %s\n",
                finfo.smem_len, strerror(errno));
        (void)close(fd);
        return 1;
    }

    fill_buffer(base, target_yoffset, vinfo.xres, vinfo.yres,
                finfo.line_length, mode, rot180);
    printf("  filled buffer at yoffset=%u\n", target_yoffset);
    (void)fflush(stdout);

    if (pan_to(fd, &vinfo, target_yoffset, "to test buffer") != 0) {
        rc = 1;
    } else {
        (void)sleep((unsigned int)hold);
    }

    /* Restore whatever MainUI was showing, whether or not the flip worked. */
    if (pan_to(fd, &vinfo, orig_yoffset, "back to original") != 0) {
        rc = 1;
    }

    if (munmap(base, (size_t)finfo.smem_len) != 0) {
        fprintf(stderr, "fbtest: munmap failed: %s\n", strerror(errno));
        rc = 1;
    }
    (void)close(fd);
    printf("done, rc=%d\n", rc);
    return rc;
}
