/*
** 球の落下と、水しぶきの粒子の動き。描画には依存しない。
** 長さは m、速さは m/s、時間は秒。どれも 16.16 の固定小数点で持つ。
*/
#ifndef SPLASH_H
#define SPLASH_H

#include <jo/jo.h>

#define FX(x)               ((jo_fixed)((x) * 65536.0))     /* 定数専用 (コンパイル時に計算される) */

#define MAX_PARTICLES       (480)       /* VDP1 の描画命令は 1 フレーム約 1000 個。半分は水面と空が使う */
#define MAX_BALLS           (3)

typedef enum
{
    PARTICLE_DROP,          /* 水の塊 */
    PARTICLE_CLUSTER,       /* 細かい水滴の集まり (1 枚の板に何粒も描いた絵) */
    PARTICLE_MIST,          /* 細かい霧 */
    PARTICLE_RING,          /* 水面の小さな波紋 */
    PARTICLE_FOAM,          /* 水面の泡 */
    PARTICLE_TYPE_COUNT
}                           particle_type;

typedef struct
{
    jo_fixed                x, y, z;
    jo_fixed                vx, vy, vz;
    jo_fixed                t;          /* 0 = 生まれた時、JO_FIXED_1 = 寿命 */
    jo_fixed                rate;       /* 1 / 寿命 */
    jo_fixed                size;       /* 半径 */
    unsigned char           type;
    unsigned char           variant;    /* 絵の種類と反転 (0 から 15) */
    bool                    secondary;  /* 水滴が落ちて跳ねた粒 (これ以上は増やさない) */
}                           particle;

typedef struct
{
    jo_fixed                x, y, z;
    jo_fixed                radius;
    jo_fixed                vy;
    int                     color;
    bool                    active;
    bool                    hit_water;
}                           ball;

extern particle             particles[MAX_PARTICLES];       /* 先頭の particle_count 個が生きている */
extern int                  particle_count;
extern ball                 balls[MAX_BALLS];

void                        splash_drop_random_ball(const jo_fixed height);
void                        splash_step(const jo_fixed dt);

#endif
