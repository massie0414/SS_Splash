/*
** しぶきの絵。起動時に計算で作るので、画像ファイルはいらない。
** 16 色 + 色の表 (ルックアップテーブル) の形式なので、半透明とグーローシェーディングが使える。
*/
#ifndef TEXTURE_H
#define TEXTURE_H

#include <stdbool.h>

#define CLUSTER_VARIANTS    (3)
#define FADE_STAGES         (4)     /* VDP1 の半透明は 50% だけなので、画素を間引いた絵で薄くしていく */
#define BALL_COLORS         (4)
#define LIGHT_LEVELS        (8)     /* 水の色の表の数。0 = 逆光なし、大きいほど太陽の光が通る */

typedef struct
{
    int                     drop;
    int                     cluster[CLUSTER_VARIANTS][FADE_STAGES];
    int                     mist[FADE_STAGES];
    int                     ring[FADE_STAGES];
    int                     foam[FADE_STAGES];
    int                     sun;
    int                     ball[BALL_COLORS];
}                           texture_set;

extern texture_set          textures;

/** 逆光の強さに応じた、水の色の表 (描画命令の CMDCOLR に入れる値) */
unsigned short              water_palette(const int level);

bool                        textures_init(void);

#endif
