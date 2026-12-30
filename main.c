/*
** セガサターン 水しぶきサンプル: 入力、時間の進行、表示
*/
#include <jo/jo.h>
#include "splash.h"
#include "water.h"
#include "render.h"

#define FRAME_TIME          (JO_FIXED_1 * JO_FRAMERATE / 60)
#define AUTO_DROP_FRAMES    (60 * 4 / JO_FRAMERATE)     /* 操作がないとき、この間隔で球を落とす */
#define FIRST_DROP_FRAMES   (AUTO_DROP_FRAMES - 60 / JO_FRAMERATE)
#define SLOW_RATE           (5)

static features             enabled = {true, true, true, true};
static bool                 slow = false;
static bool                 show_text = true;
static int                  yaw = 0;
static jo_fixed             distance = FX(5.2);
static jo_fixed             drop_height = FX(4.0);
static int                  idle_frames = FIRST_DROP_FRAMES;

static void                 drop_ball(void)
{
    splash_drop_random_ball(drop_height);
    idle_frames = 0;
}

static void                 read_pad(void)
{
    if (!jo_is_pad1_available())
        return;
    if (jo_is_pad1_key_down(JO_KEY_A))
        drop_ball();
    if (jo_is_pad1_key_down(JO_KEY_B))
        slow = !slow;
    if (jo_is_pad1_key_down(JO_KEY_C))
        enabled.backlight = !enabled.backlight;
    if (jo_is_pad1_key_down(JO_KEY_X))
        enabled.water_drops = !enabled.water_drops;
    if (jo_is_pad1_key_down(JO_KEY_Y))
        enabled.mist = !enabled.mist;
    if (jo_is_pad1_key_down(JO_KEY_Z))
        enabled.ripples = !enabled.ripples;
    if (jo_is_pad1_key_down(JO_KEY_START))
    {
        show_text = !show_text;
        jo_clear_screen();
    }
    if (jo_is_pad1_key_pressed(JO_KEY_LEFT))
        yaw = (yaw + 358) % 360;
    if (jo_is_pad1_key_pressed(JO_KEY_RIGHT))
        yaw = (yaw + 2) % 360;
    if (jo_is_pad1_key_pressed(JO_KEY_UP))
        drop_height = JO_MIN(drop_height + FX(0.05), FX(6.0));
    if (jo_is_pad1_key_pressed(JO_KEY_DOWN))
        drop_height = JO_MAX(drop_height - FX(0.05), FX(1.0));
    if (jo_is_pad1_key_pressed(JO_KEY_L))
        distance = JO_MIN(distance + FX(0.05), FX(8.0));
    if (jo_is_pad1_key_pressed(JO_KEY_R))
        distance = JO_MAX(distance - FX(0.05), FX(3.6));
}

static const char           *on_off(const bool value)
{
    return (value ? "ON " : "OFF");
}

static void                 print_status(void)
{
    const int               height = jo_fixed2int(drop_height * 10 + JO_FIXED_1_DIV_2);

    if (!show_text)
        return;
    jo_printf(1, 1, "WATER SPLASH  HEIGHT %d.%dm  %2dFPS ", height / 10, height % 10, jo_core_get_fps());
    jo_printf(1, 2, "PARTICLES %3d  COMMANDS %3d  %s", particle_count, jo_vdp1_command_count(), slow ? "SLOW" : "    ");
    jo_printf(1, 25, "X:DROPS %s Y:MIST %s Z:RIPPLE %s", on_off(enabled.water_drops), on_off(enabled.mist), on_off(enabled.ripples));
    jo_printf(1, 26, "C:BACKLIGHT %s A:DROP B:SLOW L/R:ZOOM", on_off(enabled.backlight));
}

/*
** 2 つの SH-2 の分担
**
**   マスター | 空、球、粒子を描く       | 水面を描く | 粒子を動かす
**   スレーブ | 水面の頂点の高さと色     | 波を進める | (描画命令の並べ替え: Jo Engine)
**
** スレーブが波の格子を読み書きしている間、マスターは格子に書き込まない。
*/

static camera               cam;
static jo_fixed             dt;

static void                 slave_shade(void)
{
    water_shade(&cam, enabled.ripples, enabled.backlight);
}

static void                 slave_step(void)
{
    water_step(dt);
}

static void                 game_loop(void)
{
    read_pad();
    if (++idle_frames >= AUTO_DROP_FRAMES * (slow ? SLOW_RATE : 1))
        drop_ball();
    dt = slow ? FRAME_TIME / SLOW_RATE : FRAME_TIME;
    camera_set(&cam, yaw, distance);
    cam.time_step = 16 * JO_FRAMERATE / (slow ? SLOW_RATE : 1);

    jo_core_exec_on_slave(slave_shade);
    draw_sky(&cam);
    draw_balls(&cam);
    draw_particles(&cam, &enabled);
    print_status();
    jo_core_wait_for_slave();

    jo_core_exec_on_slave(slave_step);
    water_draw();
    jo_core_wait_for_slave();

    splash_step(dt);
}

void                        jo_main(void)
{
    jo_core_init(JO_COLOR_Black);
    if (!render_init() || !water_init())
    {
        jo_core_error("Out of VDP1 memory");
        return;
    }
    jo_3d_set_frame_clear(false);       /* 空と水面が画面全体を覆うので、消す必要がない */
    jo_core_add_callback(game_loop);
    jo_core_run();
}
