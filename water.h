/*
** 水面: 波の計算 (格子の上の波動方程式) と、グーローシェーディングの四角形による描画
*/
#ifndef WATER_H
#define WATER_H

#include <jo/jo.h>
#include "render.h"

bool                        water_init(void);
/** 水面の速さを、(x, z) を中心にした半径 radius の範囲で変える (velocity: m/s、上がプラス) */
void                        water_push(const jo_fixed x, const jo_fixed z, const jo_fixed radius, const jo_fixed velocity);
void                        water_step(const jo_fixed dt);
/** (x, z) での水面の高さ (m) */
jo_fixed                    water_height(const jo_fixed x, const jo_fixed z);
/** 頂点の高さと色を求める (スレーブ SH-2 で動かす) */
void                        water_shade(const camera * const cam, const bool ripples, const bool backlight);
/** water_shade() の結果を描く */
void                        water_draw(void);
/** 奥行き depth にある物を、水面のどの段の後に描くか */
int                         water_key(const jo_fixed depth);

#endif
