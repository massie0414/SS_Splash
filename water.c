#include "splash.h"
#include "water.h"

/*
** 波の計算
*/

#define GRID                (40)            /* 1 マス 0.2 m で、8 m 四方 */
#define CELLS_PER_METER     (5)
#define HEIGHT_SHIFT        (2)             /* 高さは 1 m = 16384 で持つ (16.16 を 2 ビット下げる) */
#define MAX_HEIGHT          (9000)
#define FULL_DT             (JO_FIXED_1 * JO_FRAMERATE / 60)

static short                height[GRID * GRID];
static short                velocity[GRID * GRID];  /* 1 フレームに動く量 */

void                        water_push(const jo_fixed x, const jo_fixed z, const jo_fixed radius, const jo_fixed speed)
{
    const int               cx = x * CELLS_PER_METER + jo_int2fixed(GRID / 2);
    const int               cz = z * CELLS_PER_METER + jo_int2fixed(GRID / 2);
    const int               r = radius * CELLS_PER_METER;
    const int               r2 = jo_fixed_mult(r, r);
    const int               v = jo_fixed_mult(speed, FULL_DT) >> HEIGHT_SHIFT;
    int                     i, j, dx, dz, weight;

    for (j = JO_MAX(jo_fixed2int(cz - r), 1); j <= JO_MIN(jo_fixed2int(cz + r) + 1, GRID - 2); ++j)
        for (i = JO_MAX(jo_fixed2int(cx - r), 1); i <= JO_MIN(jo_fixed2int(cx + r) + 1, GRID - 2); ++i)
        {
            dx = jo_int2fixed(i) - cx;
            dz = jo_int2fixed(j) - cz;
            weight = r2 - jo_fixed_mult(dx, dx) - jo_fixed_mult(dz, dz);
            if (weight > 0)
                velocity[j * GRID + i] += jo_fixed_mult(v, jo_fixed_div(weight, r2));
        }
}

/** 波動方程式: まわりの平均より低いマスは上へ、高いマスは下へ引かれる */
void                        water_step(const jo_fixed dt)
{
    const int               rate = dt * 256 / FULL_DT;      /* 256 = 標準の速さ */
    short                   *h;
    short                   *v;
    int                     i, j, value;

    for (j = 1; j < GRID - 1; ++j)
    {
        h = &height[j * GRID + 1];
        v = &velocity[j * GRID + 1];
        for (i = 1; i < GRID - 1; ++i, ++h, ++v)
        {
            value = *v;
            value += ((h[-1] + h[1] + h[-GRID] + h[GRID] - 4 * *h) * rate + 1024) >> 11;
            value -= (value * rate + 4096) >> 13;           /* 少しずつ静まる */
            *v = value;
        }
    }
    for (j = 1; j < GRID - 1; ++j)
    {
        h = &height[j * GRID + 1];
        v = &velocity[j * GRID + 1];
        for (i = 1; i < GRID - 1; ++i, ++h, ++v)
        {
            value = *h + ((*v * rate + 128) >> 8);
            if (i < 4 || j < 4 || i > GRID - 5 || j > GRID - 5)
                value -= value >> 3;                        /* 端で波をはね返さない */
            *h = JO_CLAMP(value, -MAX_HEIGHT, MAX_HEIGHT);
        }
    }
}

jo_fixed                    water_height(const jo_fixed x, const jo_fixed z)
{
    const int               i = jo_fixed2int(x * CELLS_PER_METER) + GRID / 2;
    const int               j = jo_fixed2int(z * CELLS_PER_METER) + GRID / 2;

    if (i < 0 || j < 0 || i >= GRID || j >= GRID)
        return (0);
    return (height[j * GRID + i] << HEIGHT_SHIFT);
}

/*
** 描画
**
** 画面を格子に区切り、各頂点を水面へ投影する。1 枚の格子で、足元から水平線までを描ける。
** 頂点ごとに波の傾きから反射の向きを求め、その向きの空の色と太陽の光を頂点の色にする。
** 奥の段から順に描くので、Z バッファがなくても手前の波が奥を隠す。
*/

#define COLUMNS             (20)
#define ROWS                (20)
#define QUADS               (COLUMNS * ROWS)
#define TABLE_SETS          (3)     /* VDP1 が描いている間に、次のフレームの色を書くため */
#define SWELLS              (3)     /* いつもあるさざ波 */
#define UNIT                (4096)  /* 傾きと向きは 1 = 4096 */

typedef struct
{
    short                   x, y;
    unsigned short          color;
}                           vertex;

typedef struct
{
    short                   x, y, z;
}                           ray;

/* 水平線からの距離 (画素) */
static const short          row_offset[ROWS + 1] =
    {0, 3, 7, 12, 18, 25, 32, 40, 48, 56, 64, 73, 82, 91, 100, 110, 120, 131, 144, 160, 190};
static const struct
{
    short                   kx, kz;     /* 1 m あたりの位相 (65536 で 1 周) */
    short                   speed;      /* 1/60 秒あたりの位相 */
    short                   slope;      /* 傾きの大きさ */
}                           swells[SWELLS] = {{9000, 27000, 330, 190}, {-31000, 32000, 560, 170}, {32000, 17000, 460, 150}};

static vertex               vertices[ROWS + 1][COLUMNS + 1];
static ray                  rays[ROWS + 1][COLUMNS + 1];
static jo_fixed             row_depth[ROWS + 1];
static unsigned short       gouraud_tables[TABLE_SETS];
static unsigned int         reflection[64];     /* 反射の向きの高さ -> 水の色 */
static unsigned int         sparkle[64];        /* 反射の向きと太陽の向きの差 -> 光 */
static unsigned int         crest[16];          /* 波の高さ -> 透けた光 */
static unsigned int         swell_time = 0;

int                         water_key(const jo_fixed depth)
{
    int                     row;

    for (row = 0; row < ROWS && row_depth[row + 1] > depth; ++row)
        ;
    return (KEY_WATER - row * 8 - 4);
}

static void                 create_colors(void)
{
    unsigned int            sky;
    int                     i, f;

    for (i = 0; i < 64; ++i)
    {
        /* フレネル反射: 浅い角度ほど空を強く映し、見下ろすほど水の色になる */
        f = 63 - i;
        f = f * f / 63;
        f = 5 + f * f / 63 * 58 / 63;
        sky = sky_color(i * UNIT / 64);
        reflection[i] = LIGHT((LIGHT_R(sky) * f + 2 * (63 - f)) / 63, (LIGHT_G(sky) * f + 6 * (63 - f)) / 63,
                              (LIGHT_B(sky) * f + 10 * (63 - f)) / 63);
        f = 64 - i;
        f = f * f / 64;
        f = f * f / 64;
        f = f * (64 - i) / 64;
        sparkle[i] = LIGHT(f * 24 / 64, f * 19 / 64, f * 11 / 64);
    }
    for (i = 0; i < 16; ++i)
        crest[i] = LIGHT(i / 4, i * 5 / 8, i / 2);
}

bool                        water_init(void)
{
    int                     r, c, u, v, length;

    for (r = 0; r < TABLE_SETS; ++r)
    {
        gouraud_tables[r] = jo_3d_add_gouraud_tables(JO_NULL, QUADS);
        if (gouraud_tables[r] == 0)
            return (false);
    }
    for (r = 0; r <= ROWS; ++r)
    {
        v = JO_MAX(row_offset[r], 1);
        row_depth[r] = jo_fixed_div(CAMERA_HEIGHT * FOCAL, jo_int2fixed(v));
        for (c = 0; c <= COLUMNS; ++c)
        {
            u = c * (JO_TV_WIDTH / COLUMNS) - JO_TV_WIDTH_2;
            length = jo_sqrt(u * u + v * v + FOCAL * FOCAL);
            rays[r][c].x = u * UNIT / length;
            rays[r][c].y = -v * UNIT / length;
            rays[r][c].z = FOCAL * UNIT / length;
            vertices[r][c].x = u + JO_TV_WIDTH_2;
        }
    }
    create_colors();
    return (true);
}

/** 頂点の高さと色を 1 段ぶん求める */
static void                 shade_row(const camera * const cam, const int r, const bool ripples, const bool backlight)
{
    const jo_fixed          depth = row_depth[r];
    const jo_fixed          forward = depth - cam->distance;
    /* 隣の列までの距離 (カメラの右方向) */
    const jo_fixed          step = depth / FOCAL * (JO_TV_WIDTH / COLUMNS);
    const jo_fixed          dx = jo_fixed_mult(step, cam->cos_yaw);
    const jo_fixed          dz = -jo_fixed_mult(step, cam->sin_yaw);
    const int               s = cam->sin_yaw >> 4;
    const int               co = cam->cos_yaw >> 4;
    /* 遠くの細かい波は平らに見える */
    const int               calm = JO_CLAMP(jo_fixed_div(FX(6), depth) >> 8, 50, 256);
    vertex                  *out = vertices[r];
    const ray               *d = rays[r];
    jo_fixed                x = jo_fixed_mult(forward, cam->sin_yaw) - dx * (COLUMNS / 2);
    jo_fixed                z = jo_fixed_mult(forward, cam->cos_yaw) - dz * (COLUMNS / 2);
    const short             *h;
    unsigned int            light;
    int                     phase[SWELLS], phase_step[SWELLS];
    int                     c, k, gx, gz, fx, fz, h0, h1, top, bottom;
    int                     world_x, world_z, slope_x, slope_z, level, facing, up, dot;

    for (k = 0; k < SWELLS; ++k)
    {
        phase[k] = jo_fixed_mult(x, swells[k].kx) + jo_fixed_mult(z, swells[k].kz) + (int)(swell_time * swells[k].speed >> 4);
        phase_step[k] = jo_fixed_mult(dx, swells[k].kx) + jo_fixed_mult(dz, swells[k].kz);
    }
    for (c = 0; c <= COLUMNS; ++c, ++out, ++d, x += dx, z += dz)
    {
        world_x = world_z = level = 0;
        for (k = 0; k < SWELLS; ++k)
        {
            h0 = jo_cos_angle((jo_angle)phase[k]) >> 4;
            h0 = h0 * swells[k].slope >> 12;
            world_x += h0 * (swells[k].kx >> 8) >> 7;
            world_z += h0 * (swells[k].kz >> 8) >> 7;
            phase[k] += phase_step[k];
        }
        world_x = world_x * calm >> 8;
        world_z = world_z * calm >> 8;

        /* しぶきが起こした波を、格子から補間して足す */
        if (ripples && x > FX(-3.9) && x < FX(3.6) && z > FX(-3.9) && z < FX(3.6))
        {
            gx = x * CELLS_PER_METER + jo_int2fixed(GRID / 2);
            gz = z * CELLS_PER_METER + jo_int2fixed(GRID / 2);
            h = &height[(gz >> 16) * GRID + (gx >> 16)];
            fx = (gx & 0xffff) >> 8;
            fz = (gz & 0xffff) >> 8;
            h0 = h[1] - h[0];
            h1 = h[GRID + 1] - h[GRID];
            top = h[0] + (h0 * fx >> 8);
            bottom = h[GRID] + (h1 * fx >> 8);
            level = top + ((bottom - top) * fz >> 8);
            /* 高さは 1 m = 16384、マスは 0.2 m なので、傾き (1 = 4096) は差の 5/4 倍 */
            world_x += (h0 + ((h1 - h0) * fz >> 8)) * 5 >> 2;
            world_z += (bottom - top) * 5 >> 2;
        }
        slope_x = JO_CLAMP((world_x * co - world_z * s) >> 12, -2400, 2400);
        slope_z = JO_CLAMP((world_x * s + world_z * co) >> 12, -2400, 2400);

        /* 視線 d を、法線 (-slope_x, 1, -slope_z) で反射する */
        facing = d->y - ((slope_x * d->x + slope_z * d->z) >> 12);
        facing = JO_MIN(facing, 0);
        up = d->y - 2 * facing;
        dot = ((d->x + (facing * slope_x >> 11)) * cam->sun_x + up * cam->sun_y + (d->z + (facing * slope_z >> 11)) * cam->sun_z) >> 12;

        light = reflection[JO_CLAMP(up >> 6, 0, 63)];
        k = (UNIT - dot) >> 3;
        if (k < 64)
            light += sparkle[JO_MAX(k, 0)];
        if (backlight && level > 0)
            light += crest[JO_MIN(level >> 7, 15)];
        out->color = light_to_color(light);
        out->y = HORIZON + row_offset[r] - (level * row_offset[r] >> (16 - HEIGHT_SHIFT)) * 256 / (CAMERA_HEIGHT >> 8);
    }
}

void                        water_shade(const camera * const cam, const bool ripples, const bool backlight)
{
    int                     r;

    swell_time += cam->time_step;
    for (r = 0; r <= ROWS; ++r)
        shade_row(cam, r, ripples, backlight);
}

void                        water_draw(void)
{
    static int              set = 0;
    volatile unsigned short *table;
    unsigned short          address;
    const vertex            *a;
    const vertex            *b;
    int                     r, c;

    set = (set + 1) % TABLE_SETS;
    address = gouraud_tables[set];
    table = (volatile unsigned short *)(JO_VDP1_VRAM + address * 8);
    for (r = 0; r < ROWS; ++r)
    {
        a = vertices[r];
        b = vertices[r + 1];
        for (c = 0; c < COLUMNS; ++c, ++a, ++b, table += 4, ++address)
        {
            table[0] = a[0].color;
            table[1] = a[1].color;
            table[2] = b[1].color;
            table[3] = b[0].color;
            draw_gouraud_quad(a[0].x, a[0].y, a[1].x, a[1].y, b[1].x, b[1].y, b[0].x, b[0].y, address, KEY_WATER - r * 8);
        }
    }
}
