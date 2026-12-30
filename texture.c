#include <jo/jo.h>
#include "texture.h"

#define MAX_SIZE            (64)
#define NOISE_CELLS         (8)

texture_set                 textures;
static unsigned char        canvas[MAX_SIZE][MAX_SIZE];     /* 0 = 透明、1 から 14 = 明るさ */
static unsigned char        packed[MAX_SIZE * MAX_SIZE / 2];
static unsigned int         seed;
static int                  palettes;       /* 水の色の表を並べたスプライト */

static int                  rnd(const int max)
{
    seed = seed * 1103515245 + 12345;
    return ((seed >> 16) % max);
}

/** 色 1 (暗) から 14 (明) までの表を付けて、絵を VDP1 の VRAM へ送る */
static int                  upload(const int size, const int r0, const int g0, const int b0, const int r1, const int g1, const int b1)
{
    jo_color                lut[16];
    int                     i, x, y;

    lut[0] = JO_COLOR_Transparent;
    for (i = 1; i < 16; ++i)
        lut[i] = JO_COLOR_RGB(r0 + (r1 - r0) * JO_MIN(i - 1, 13) / 13, g0 + (g1 - g0) * JO_MIN(i - 1, 13) / 13,
                              b0 + (b1 - b0) * JO_MIN(i - 1, 13) / 13);
    for (i = 0, y = 0; y < size; ++y)
        for (x = 0; x < size; x += 2)
            packed[i++] = canvas[y][x] << 4 | canvas[y][x + 1];
    return (jo_sprite_add_4bits_lut(packed, size, size, lut));
}

/** 水の絵の表は、描くときに water_palette() で選ぶ */
static int                  upload_water(const int size)
{
    return (upload(size, 0, 0, 0, 255, 255, 255));
}

/** 同じ絵のまま表だけを取り替えて明るさを変える。半透明とグーローシェーディングを同時に使わずに済む */
static int                  create_palettes(void)
{
    static jo_color         colors[LIGHT_LEVELS][16];
    jo_img                  img = {16, LIGHT_LEVELS, &colors[0][0]};
    int                     level, i, t;

    for (level = 0; level < LIGHT_LEVELS; ++level)
        for (i = 1; i < 16; ++i)
        {
            t = JO_MIN(i - 1, 13);
            colors[level][i] = JO_COLOR_RGB(JO_MIN(64 + level * 12 + t * (104 + level * 6) / 13, 255),
                                            JO_MIN(84 + level * 11 + t * (104 + level * 5) / 13, 255),
                                            JO_MIN(108 + level * 6 + t * (108 + level * 4) / 13, 255));
        }
    return (jo_sprite_add(&img));
}

unsigned short              water_palette(const int level)
{
    return (__jo_sprite_def[palettes].adr + level * 4);     /* 表は 32 バイト、アドレスは 8 バイト単位 */
}

/** 画素を間引く順番 (0 から 63)。Bayer 行列なので、間引いても模様が偏らない */
static int                  bayer(const int x, const int y)
{
    int                     value = 0;
    int                     bit;

    for (bit = 0; bit < 3; ++bit)
        value = value << 2 | (((x ^ y) >> bit & 1) << 1) | (y >> bit & 1);
    return (value);
}

/** 光る点のある水滴。座標と半径は 1/16 画素 */
static void                 dot(const int size, const int cx, const int cy, const int radius, const int brightness)
{
    int                     x, y, dx, dy, d, level;

    for (y = JO_MAX((cy - radius) / 16, 0); y <= JO_MIN((cy + radius) / 16, size - 1); ++y)
        for (x = JO_MAX((cx - radius) / 16, 0); x <= JO_MIN((cx + radius) / 16, size - 1); ++x)
        {
            dx = x * 16 + 8 - cx;
            dy = y * 16 + 8 - cy;
            d = dx * dx + dy * dy;
            if (d > radius * radius)
                continue;
            dx += radius / 3;               /* 左上を明るくする */
            dy += radius / 3;
            level = brightness - 9 * (dx * dx + dy * dy) / (2 * radius * radius);
            canvas[y][x] = JO_CLAMP(level, 1, 14);
        }
}

static void                 create_cluster(const int variant, const int stage)
{
    int                     i, a, r, radius;

    jo_memset(canvas, 0, sizeof(canvas));
    seed = 1000 + variant * 77;             /* どの段階でも同じ配置にする */
    for (i = 0; i < 30; ++i)
    {
        a = rnd(360);
        r = 16 * (2 + rnd(12));
        radius = 11 + rnd(12) + (rnd(5) == 0 ? 14 : 0);
        if (i % (FADE_STAGES + 1) < stage)  /* 粒を減らし、残りも小さくする */
            continue;
        dot(32, 16 * 16 + jo_cos_mult(r, a), 16 * 16 + jo_sin_mult(r, a), radius - stage * 2, 15);
    }
    textures.cluster[variant][stage] = upload_water(32);
}

static int                  lattice(const int x, const int y)
{
    unsigned int            n = (x & (NOISE_CELLS - 1)) * 374761393u + (y & (NOISE_CELLS - 1)) * 668265263u;

    n = (n ^ n >> 13) * 1274126177u;
    return (n >> 16 & 255);
}

/** なめらかなノイズ (0 から 255)。cell は模様の細かさ (画素) */
static int                  noise(const int x, const int y, const int cell)
{
    const int               i = x / cell, j = y / cell;
    const int               fx = x % cell * 256 / cell, fy = y % cell * 256 / cell;
    const int               top = lattice(i, j) * (256 - fx) + lattice(i + 1, j) * fx;
    const int               bottom = lattice(i, j + 1) * (256 - fx) + lattice(i + 1, j + 1) * fx;

    return (((top >> 8) * (256 - fy) + (bottom >> 8) * fy) >> 8);
}

/** 中心からの距離 (0 = 中心、256 = 端) */
static int                  radius_of(const int x, const int y, const int size)
{
    const int               dx = x * 2 + 1 - size, dy = y * 2 + 1 - size;

    return (jo_sqrt((dx * dx + dy * dy) * 65536 / (size * size)));
}

static void                 create_soft(const int stage)
{
    int                     x, y, r, density;

    /* 霧: 中心ほど濃い、むらのある点の集まり */
    for (y = 0; y < 64; ++y)
        for (x = 0; x < 64; ++x)
        {
            r = JO_MIN(radius_of(x, y, 64), 256);
            density = (256 - r) * (40 + noise(x, y, 12)) >> 8;
            density = density * (FADE_STAGES - stage) / FADE_STAGES;
            canvas[y][x] = density >> 2 > bayer(x, y) ? 7 + (density >> 5) : 0;
        }
    textures.mist[stage] = upload_water(64);

    /* 波紋: 細い輪 */
    for (y = 0; y < 32; ++y)
        for (x = 0; x < 32; ++x)
        {
            r = JO_ABS(radius_of(x, y, 32) - 216);
            canvas[y][x] = r < 30 && bayer(x, y) < 64 - stage * 15 ? 9 - r / 5 : 0;
        }
    textures.ring[stage] = upload_water(32);

    /* 泡: ノイズの谷に沿った網目。時間とともに細く切れていく */
    for (y = 0; y < 64; ++y)
        for (x = 0; x < 64; ++x)
        {
            r = JO_ABS((noise(x, y, 7) + noise(y + 5, x, 5)) / 2 - 128);
            density = 38 - stage * 7 - (radius_of(x, y, 64) >> 3) - r;
            canvas[y][x] = density > 0 && bayer(x, y) < 60 - stage * 11 ? JO_MIN(6 + density / 2, 14) : 0;
        }
    textures.foam[stage] = upload_water(64);
}

static void                 create_ball(const int color)
{
    static const unsigned char colors[BALL_COLORS][3] = {{232, 72, 48}, {240, 176, 40}, {56, 168, 88}, {216, 88, 152}};
    const unsigned char     *c = colors[color];

    jo_memset(canvas, 0, sizeof(canvas));
    dot(32, 16 * 16, 16 * 16, 16 * 16, 14);
    textures.ball[color] = upload(32, c[0] / 4, c[1] / 4, c[2] / 4 + 16, c[0], c[1], c[2]);
}

bool                        textures_init(void)
{
    int                     i, k, r, x, y;

    palettes = create_palettes();
    for (k = 0; k < FADE_STAGES; ++k)
    {
        for (i = 0; i < CLUSTER_VARIANTS; ++i)
            create_cluster(i, k);
        create_soft(k);
    }
    jo_memset(canvas, 0, sizeof(canvas));
    dot(8, 4 * 16, 4 * 16, 4 * 16, 15);
    textures.drop = upload_water(8);
    for (i = 0; i < BALL_COLORS; ++i)
        create_ball(i);
    for (y = 0; y < 32; ++y)
        for (x = 0; x < 32; ++x)
        {
            r = radius_of(x, y, 32);
            canvas[y][x] = r < 250 ? 14 - JO_MAX(r - 150, 0) / 8 : 0;
        }
    textures.sun = upload(32, 248, 200, 144, 255, 252, 232);
    return (textures.sun >= 0);             /* 途中で失敗すれば、最後も失敗する */
}
