#include "splash.h"
#include "water.h"
#include "render.h"
#include "texture.h"

#define SKY_COLUMNS         (10)
#define SKY_ROWS            (4)
#define SKY_TABLE_SETS      (3)
#define SUN_HEIGHT          (440)       /* 太陽の高さ (sin、1 = 4096) */
#define SUN_FORWARD         (4072)
#define NEAR_DEPTH          FX(1)

#define SPRITE_MODE         (JO_VDP1_END_CODE_DISABLE | JO_VDP1_COLOR_MODE_16_LOOKUP)
#define MODE_OPAQUE         (SPRITE_MODE | JO_VDP1_COLOR_CALC_REPLACE)
#define MODE_HALF           (SPRITE_MODE | JO_VDP1_COLOR_CALC_HALF_TRANSPARENT)

static unsigned short       sky_tables[SKY_TABLE_SETS];

/*
** カメラ
*/

void                        camera_set(camera * const cam, const int yaw, const jo_fixed distance)
{
    jo_sincos(yaw, &cam->sin_yaw, &cam->cos_yaw);
    cam->distance = distance;
    /* 太陽は世界の +Z の方向の、低い空にある */
    cam->sun_x = -jo_fixed_mult(SUN_FORWARD, cam->sin_yaw);
    cam->sun_y = SUN_HEIGHT;
    cam->sun_z = jo_fixed_mult(SUN_FORWARD, cam->cos_yaw);
}

/** 世界の (x, y, z) を画面へ投影する。scale は 1 m の画素数 (16.16) */
static bool                 project(const camera * const cam, const jo_fixed x, const jo_fixed y, const jo_fixed z,
                                    int * const sx, int * const sy, jo_fixed * const depth, jo_fixed * const scale)
{
    *depth = jo_fixed_mult(x, cam->sin_yaw) + jo_fixed_mult(z, cam->cos_yaw) + cam->distance;
    if (*depth < NEAR_DEPTH)
        return (false);
    *scale = jo_fixed_div(jo_int2fixed(FOCAL), *depth);
    *sx = JO_TV_WIDTH_2 + jo_fixed2int(jo_fixed_mult(jo_fixed_mult(x, cam->cos_yaw) - jo_fixed_mult(z, cam->sin_yaw), *scale));
    *sy = HORIZON + jo_fixed2int(jo_fixed_mult(CAMERA_HEIGHT - y, *scale));
    return (true);
}

/*
** VDP1 の命令
*/

/** 中心と大きさ (画素) を指定して、板を描く。回転しない拡大縮小スプライトは同じ画素を
**  2 度塗らないので、半透明でもむらが出ない (変形スプライトは 2 度塗ることがある) */
static void                 draw_board(const int sprite, const int x, const int y, const int width, const int height,
                                       const unsigned short mode, const int flip, const unsigned short palette, const int key)
{
    const int               left = x - width / 2;
    const int               top = y - height / 2;
    jo_vdp1_command         *cmd;

    if (left >= JO_TV_WIDTH || top >= JO_TV_HEIGHT || left + width <= 0 || top + height <= 0)
        return;
    cmd = __jo_vdp1_add_command(jo_int2fixed(key));
    if (cmd == JO_NULL)
        return;
    cmd->ctrl = JO_VDP1_CMD_SCALED_SPRITE | (flip & 3) << 4;
    cmd->pmod = mode;
    cmd->colr = palette;
    cmd->srca = __jo_sprite_def[sprite].adr;
    cmd->size = __jo_sprite_def[sprite].size;
    cmd->xa = left;
    cmd->ya = top;
    cmd->xc = left + JO_MAX(width, 1) - 1;
    cmd->yc = top + JO_MAX(height, 1) - 1;
}

/*
** 空
*/

unsigned int                sky_color(const int up)
{
    const int               t = JO_MIN(up / 8, 256);    /* 0 = 水平線、256 = 高さ 30 度以上 */

    return (LIGHT(25 - (13 * t >> 8), 18 - (7 * t >> 8), 14 + (3 * t >> 8)));
}

void                        draw_sky(const camera * const cam)
{
    static int              set = 0;
    static unsigned short   colors[SKY_ROWS + 1][SKY_COLUMNS + 1];
    volatile unsigned short *table;
    unsigned short          address;
    int                     r, c, u, v, length, glow;

    for (r = 0; r <= SKY_ROWS; ++r)
        for (c = 0; c <= SKY_COLUMNS; ++c)
        {
            u = c * (JO_TV_WIDTH / SKY_COLUMNS) - JO_TV_WIDTH_2;
            v = HORIZON - r * (HORIZON / SKY_ROWS);
            length = jo_sqrt(u * u + v * v + FOCAL * FOCAL);
            /* 太陽に近い向きほど明るくする */
            glow = (u * cam->sun_x + v * cam->sun_y + FOCAL * cam->sun_z) / length;
            glow = JO_CLAMP(glow - 3072, 0, 1024) >> 4;
            glow = glow * glow >> 6;
            glow = glow * glow >> 6;
            colors[r][c] = light_to_color(sky_color(v * 4096 / length) + LIGHT(glow * 10 >> 6, glow * 9 >> 6, glow * 6 >> 6));
        }
    set = (set + 1) % SKY_TABLE_SETS;
    address = sky_tables[set];
    table = (volatile unsigned short *)(JO_VDP1_VRAM + address * 8);
    for (r = 0; r < SKY_ROWS; ++r)
        for (c = 0; c < SKY_COLUMNS; ++c, table += 4, ++address)
        {
            table[0] = colors[r][c];
            table[1] = colors[r][c + 1];
            table[2] = colors[r + 1][c + 1];
            table[3] = colors[r + 1][c];
            u = c * (JO_TV_WIDTH / SKY_COLUMNS);
            v = r * (HORIZON / SKY_ROWS);
            draw_gouraud_quad(u, v, u + JO_TV_WIDTH / SKY_COLUMNS, v, u + JO_TV_WIDTH / SKY_COLUMNS, v + HORIZON / SKY_ROWS,
                              u, v + HORIZON / SKY_ROWS, address, KEY_SKY);
        }
    if (cam->sun_z > 1024)
        draw_board(textures.sun, JO_TV_WIDTH_2 + FOCAL * cam->sun_x / cam->sun_z, HORIZON - FOCAL * cam->sun_y / cam->sun_z,
                   30, 30, MODE_HALF, 0, __jo_sprite_lut[textures.sun], KEY_SUN);
}

/*
** 球
*/

void                        draw_balls(const camera * const cam)
{
    const ball              *b;
    jo_fixed                depth, scale;
    int                     i, x, y, size;

    for (i = 0; i < MAX_BALLS; ++i)
    {
        b = &balls[i];
        if (!b->active || b->y < -b->radius || !project(cam, b->x, b->y, b->z, &x, &y, &depth, &scale))
            continue;
        size = jo_fixed2int(jo_fixed_mult(b->radius * 2, scale));
        /* 手前の水面の段が後から描かれて、沈んだ部分を隠す */
        draw_board(textures.ball[b->color], x, y, size, size, MODE_OPAQUE, 0, __jo_sprite_lut[textures.ball[b->color]],
                   water_key(depth));
        if (b->y > b->radius)       /* 水面への映り込み */
            draw_board(textures.ball[b->color], x, y + jo_fixed2int(jo_fixed_mult(b->y * 2, scale)), size, size,
                       MODE_HALF, 2, __jo_sprite_lut[textures.ball[b->color]], KEY_SURFACE);
    }
}

/*
** 粒子
*/

/** 太陽に近い方向に見える粒ほど、水を通り抜けた光で明るくなる */
static int                  light_level(const int x, const int sun_x)
{
    return (JO_MAX(LIGHT_LEVELS - 1 - JO_ABS(x - sun_x) / 24, 1));
}

void                        draw_particles(const camera * const cam, const features * const f)
{
    const int               sun_x = cam->sun_z > 1024 ? JO_TV_WIDTH_2 + FOCAL * cam->sun_x / cam->sun_z : 10000;
    const particle          *p;
    jo_fixed                depth, scale, size;
    int                     i, x, y, w, h, stage, key;
    unsigned short          palette;

    for (i = 0, p = particles; i < particle_count; ++i, ++p)
    {
        if (p->type <= PARTICLE_CLUSTER ? !f->water_drops : (p->type == PARTICLE_MIST ? !f->mist : !f->ripples))
            continue;
        if (!project(cam, p->x, p->y, p->z, &x, &y, &depth, &scale))
            continue;
        palette = water_palette(f->backlight ? light_level(x, sun_x) : 0);
        key = KEY_PARTICLE + JO_MIN(depth >> 10, 1500);
        stage = p->t * FADE_STAGES >> 16;
        scale *= 2;                             /* 半径 -> 幅 */
        switch (p->type)
        {
        case PARTICLE_DROP:                     /* 水は、少しずつ小さく薄くなる。速いほど縦に伸びる */
            size = jo_fixed_mult(p->size, scale);
            w = (jo_fixed_mult(size, JO_FIXED_1 - p->t / 2) + JO_FIXED_1_DIV_2) >> 16;
            h = w + (w * JO_MIN(JO_ABS(p->vy) >> 16, 8) >> 3);
            draw_board(textures.drop, x, y, w, h, stage < 2 ? MODE_OPAQUE : MODE_HALF, 0, palette, key);
            break;
        case PARTICLE_CLUSTER:
            size = jo_fixed_mult(p->size, scale);
            w = jo_fixed2int(jo_fixed_mult(size, JO_FIXED_1 - p->t / 3));
            draw_board(textures.cluster[p->variant % CLUSTER_VARIANTS][stage], x, y, w, w, stage < 1 ? MODE_OPAQUE : MODE_HALF,
                       p->variant >> 2, palette, key);
            break;
        case PARTICLE_MIST:                     /* 霧は、広がりながら薄くなる。大きな半透明の板は VDP1 に重いので控えめにする */
            size = jo_fixed_mult(p->size, scale);
            w = jo_fixed2int(jo_fixed_mult(size, JO_FIXED_1 + jo_fixed_mult(p->t, JO_FIXED_1 * 2 - p->t) * 5 / 4));
            draw_board(textures.mist[stage], x, y, w, w, MODE_HALF, p->variant >> 2, palette, key);
            break;
        default:                                /* 波紋と泡は、水面に寝かせて見えるように縦を縮める */
            size = jo_fixed_mult(p->size, scale);
            size = jo_fixed_mult(size, JO_FIXED_1 + (p->type == PARTICLE_RING ? p->t * 3 : p->t));
            w = jo_fixed2int(size);
            h = jo_fixed2int(jo_fixed_mult(size, jo_fixed_div(CAMERA_HEIGHT, depth)));
            y -= jo_fixed2int(jo_fixed_mult(water_height(p->x, p->z), scale / 2));
            draw_board(p->type == PARTICLE_RING ? textures.ring[stage] : textures.foam[stage], x, y, w, h, MODE_HALF,
                       p->variant >> 2, palette, KEY_SURFACE);
            break;
        }
    }
}

bool                        render_init(void)
{
    int                     i;

    if (!textures_init())
        return (false);
    for (i = 0; i < SKY_TABLE_SETS; ++i)
        sky_tables[i] = jo_3d_add_gouraud_tables(JO_NULL, SKY_COLUMNS * SKY_ROWS);
    return (sky_tables[SKY_TABLE_SETS - 1] != 0);
}
