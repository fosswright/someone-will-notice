/* fbprobe -- establishes U10: framebuffer geometry, bit depth, pixel format,
 * rotation and stride on the target device.
 *
 * This tool ASSUMES NOTHING. It queries the framebuffer and prints what it
 * finds. Its output is recorded verbatim into the project's premises record, and no drawing
 * code may be written until it has been run on the real device.
 *
 * Do not "fix" this file to match an expected 640x480 RGB565 layout. If the
 * output disagrees with the documentation, the output is right.
 *
 * Build (device):
 *   ${CROSS_COMPILE}gcc -std=c99 -Wall -Wextra -Werror ... -o tools/fbprobe tools/fbprobe.c
 * Run (device):
 *   ./fbprobe            # defaults to /dev/fb0
 *   ./fbprobe /dev/fb1
 */

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static void print_bitfield(const char *name, const struct fb_bitfield *bf);
static const char *visual_name(unsigned int visual);
static const char *type_name(unsigned int type);

static void print_bitfield(const char *name, const struct fb_bitfield *bf)
{
    printf("  %-8s offset=%2u length=%2u msb_right=%u\n",
           name, bf->offset, bf->length, bf->msb_right);
}

static const char *visual_name(unsigned int visual)
{
    switch (visual) {
    case FB_VISUAL_MONO01:            return "MONO01";
    case FB_VISUAL_MONO10:            return "MONO10";
    case FB_VISUAL_TRUECOLOR:         return "TRUECOLOR";
    case FB_VISUAL_PSEUDOCOLOR:       return "PSEUDOCOLOR";
    case FB_VISUAL_DIRECTCOLOR:       return "DIRECTCOLOR";
    case FB_VISUAL_STATIC_PSEUDOCOLOR:return "STATIC_PSEUDOCOLOR";
    default:                          return "UNKNOWN";
    }
}

static const char *type_name(unsigned int type)
{
    switch (type) {
    case FB_TYPE_PACKED_PIXELS:      return "PACKED_PIXELS";
    case FB_TYPE_PLANES:             return "PLANES";
    case FB_TYPE_INTERLEAVED_PLANES: return "INTERLEAVED_PLANES";
    case FB_TYPE_TEXT:               return "TEXT";
    case FB_TYPE_VGA_PLANES:         return "VGA_PLANES";
    default:                         return "UNKNOWN";
    }
}

int main(int argc, char **argv)
{
    const char *path = (argc > 1) ? argv[1] : "/dev/fb0";
    struct fb_var_screeninfo vinfo;
    struct fb_fix_screeninfo finfo;
    int fd;

    memset(&vinfo, 0, sizeof vinfo);
    memset(&finfo, 0, sizeof finfo);

    fd = open(path, O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "fbprobe: open(%s) failed: %s\n", path, strerror(errno));
        /* Retry read-only -- tells us the node exists but is not writable,
         * which is a different problem from it not existing at all. */
        fd = open(path, O_RDONLY);
        if (fd < 0) {
            fprintf(stderr, "fbprobe: open(%s, O_RDONLY) also failed: %s\n",
                    path, strerror(errno));
            return 1;
        }
        fprintf(stderr, "fbprobe: NOTE opened read-only; device is not writable\n");
    }

    if (ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) != 0) {
        fprintf(stderr, "fbprobe: FBIOGET_VSCREENINFO failed: %s\n", strerror(errno));
        (void)close(fd);
        return 1;
    }
    if (ioctl(fd, FBIOGET_FSCREENINFO, &finfo) != 0) {
        fprintf(stderr, "fbprobe: FBIOGET_FSCREENINFO failed: %s\n", strerror(errno));
        (void)close(fd);
        return 1;
    }

    printf("device: %s\n", path);
    printf("\n[FBIOGET_FSCREENINFO]\n");
    printf("  id           = \"%.16s\"\n", finfo.id);
    printf("  smem_start   = 0x%lx\n", (unsigned long)finfo.smem_start);
    printf("  smem_len     = %u bytes\n", finfo.smem_len);
    printf("  type         = %u (%s)\n", finfo.type, type_name(finfo.type));
    printf("  visual       = %u (%s)\n", finfo.visual, visual_name(finfo.visual));
    printf("  line_length  = %u bytes\n", finfo.line_length);
    printf("  accel        = %u\n", finfo.accel);

    printf("\n[FBIOGET_VSCREENINFO]\n");
    printf("  xres         = %u\n", vinfo.xres);
    printf("  yres         = %u\n", vinfo.yres);
    printf("  xres_virtual = %u\n", vinfo.xres_virtual);
    printf("  yres_virtual = %u\n", vinfo.yres_virtual);
    printf("  xoffset      = %u\n", vinfo.xoffset);
    printf("  yoffset      = %u\n", vinfo.yoffset);
    printf("  bits_per_pixel = %u\n", vinfo.bits_per_pixel);
    printf("  grayscale    = %u\n", vinfo.grayscale);
    printf("  nonstd       = %u\n", vinfo.nonstd);
    printf("  activate     = %u\n", vinfo.activate);
    printf("  rotate       = %u\n", vinfo.rotate);
    printf("  height       = %d mm\n", (int)vinfo.height);
    printf("  width        = %d mm\n", (int)vinfo.width);

    printf("\n[pixel format]\n");
    print_bitfield("red",    &vinfo.red);
    print_bitfield("green",  &vinfo.green);
    print_bitfield("blue",   &vinfo.blue);
    print_bitfield("transp", &vinfo.transp);

    printf("\n[derived]\n");
    printf("  bytes_per_pixel      = %u\n", vinfo.bits_per_pixel / 8u);
    printf("  stride_px            = %u\n",
           (vinfo.bits_per_pixel != 0u)
               ? finfo.line_length / (vinfo.bits_per_pixel / 8u)
               : 0u);
    printf("  padded               = %s\n",
           ((vinfo.bits_per_pixel != 0u) &&
            (finfo.line_length / (vinfo.bits_per_pixel / 8u) != vinfo.xres))
               ? "YES -- line_length exceeds xres, do NOT assume contiguous rows"
               : "no");
    printf("  visible_bytes        = %u\n",
           finfo.line_length * vinfo.yres);
    printf("  buffers_in_smem      = %.2f\n",
           (finfo.line_length * vinfo.yres != 0u)
               ? (double)finfo.smem_len / (double)(finfo.line_length * vinfo.yres)
               : 0.0);
    printf("  yres_virtual/yres    = %.2f%s\n",
           (vinfo.yres != 0u) ? (double)vinfo.yres_virtual / (double)vinfo.yres : 0.0,
           (vinfo.yres_virtual >= vinfo.yres * 2u)
               ? "  (page flipping available)" : "");

    (void)close(fd);
    return 0;
}
