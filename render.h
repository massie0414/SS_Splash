/*
** カメラ、空、球、粒子の描画と、VDP1 の描画命令
*/
#ifndef RENDER_H
#define RENDER_H

#include <jo/jo.h>
#include "internal/vdp1_command_pipeline.h"

#define HORIZON             (64)                /* 水平線の画面上の位置 */
#define FOCAL               (260)               /* 投影面までの距離 (画素) */
#define CAMERA_HEIGHT       (2 * JO_FIXED_1)    /* 水面からの高さ */

/* 描く順番 (大きいほど先に描く = 奥) */
#define KEY_SKY             (3000)
#define KEY_SUN             (2990)
#define KEY_WATER           (2900)              /* 1 段ごとに 8 減る */
#define KEY_SURFACE         (2600)              /* 水面の波紋、泡、球の映り込み */
#define KEY_PARTICLE        (1000)              /* 奥行きを足す */

/* 足し合わせられるように、10 ビットずつに分けて持つ色 (各 0 から 31 が表示の範囲) */
#define LIGHT(R, G, B)      ((unsigned int)(R) << 20 | (unsigned int)(G) << 10 | (unsigned int)(B))
#define LIGHT_R(L)          ((int)((L) >> 20))
#define LIGHT_G(L)          ((int)((L) >> 10 & 1023))
#define LIGHT_B(L)          ((int)((L) & 1023))

/*
** カメラはいつも水平を向き、水平線を画面の上寄りに置く。
** 縦の線が傾かず、画面の 1 行がちょうど 1 つの奥行きになるので、計算が軽い。
*/
typedef struct
{
    jo_fixed                sin_yaw, cos_yaw;
    jo_fixed                distance;           /* 中心までの距離 */
    int                     sun_x, sun_y, sun_z; /* カメラから見た太陽の向き (1 = 4096) */
    int                     time_step;          /* さざ波の進み (16 = 1/60 秒) */
}                           camera;

typedef struct
{
    bool                    water_drops;
    bool                    mist;
    bool                    ripples;            /* 波紋と泡 */
    bool                    backlight;
}                           features;

static __jo_force_inline unsigned short light_to_color(const unsigned int light)
{
    const int               r = LIGHT_R(light), g = LIGHT_G(light), b = LIGHT_B(light);

    return (0x8000 | JO_MIN(b, 31) << 10 | JO_MIN(g, 31) << 5 | JO_MIN(r, 31));
}

/** 四隅の色をなめらかにつないだ四角形。元の色が灰色 (16) なので、グーローの表の色がそのまま出る */
static __jo_force_inline void draw_gouraud_quad(const int xa, const int ya, const int xb, const int yb, const int xc, const int yc,
                                                const int xd, const int yd, const unsigned short table, const int key)
{
    jo_vdp1_command         *cmd = __jo_vdp1_add_command(jo_int2fixed(key));

    if (cmd == JO_NULL)
        return;
    cmd->ctrl = JO_VDP1_CMD_POLYGON;
    cmd->pmod = JO_VDP1_END_CODE_DISABLE | JO_VDP1_TRANSPARENT_PIXEL_DISABLE | JO_VDP1_COLOR_CALC_GOURAUD;
    cmd->colr = JO_NO_GOURAUD_COLOR;
    cmd->xa = xa;
    cmd->ya = ya;
    cmd->xb = xb;
    cmd->yb = yb;
    cmd->xc = xc;
    cmd->yc = yc;
    cmd->xd = xd;
    cmd->yd = yd;
    cmd->grda = table;
}

bool                        render_init(void);
void                        camera_set(camera * const cam, const int yaw, const jo_fixed distance);
/** 見上げる高さ up (0 = 水平、4096 = 真上) の空の色 */
unsigned int                sky_color(const int up);
void                        draw_sky(const camera * const cam);
void                        draw_balls(const camera * const cam);
void                        draw_particles(const camera * const cam, const features * const f);

#endif
