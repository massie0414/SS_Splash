#include "splash.h"
#include "water.h"

#define GRAVITY             FX(9.8)
#define SURFACE             FX(0.03)

/* しぶきの時間割 (衝突からの秒数) */
#define CROWN_DURATION      FX(0.14)    /* 王冠状に広がるしぶき */
#define JET_START           FX(0.40)    /* 水面のくぼみが戻り、中央から水柱が上がる */
#define JET_DURATION        FX(0.20)
#define JET_END             (JET_START + JET_DURATION)

/* 標準の衝突 (半径 0.32 m、秒速 9 m) で、1 秒あたりに出す粒の数 */
#define CROWN_RATE          FX(300 / 0.14)
#define MIST_RATE           FX(18 / 0.14)
#define JET_RATE            FX(80 / 0.20)

/* 1 回の衝突で起こる一連のしぶき */
typedef struct
{
    jo_fixed                x, z;
    jo_fixed                radius, speed;      /* 球の半径と、ぶつかった速さ */
    jo_fixed                scale;              /* 勢いに応じた粒の数の倍率 */
    jo_fixed                age;
    jo_fixed                crown_carry, mist_carry, jet_carry; /* 1 ステップで出し切れない端数 */
    int                     fingers;            /* 王冠の「指」の数と位置 */
    jo_angle                finger_phase;
    bool                    active;
}                           emitter;

particle                    particles[MAX_PARTICLES];
int                         particle_count = 0;
ball                        balls[MAX_BALLS];
static emitter              emitters[MAX_BALLS];

static unsigned int         random_bits(void)
{
    static unsigned int     seed = 20261230;

    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (seed >> 8);
}

static jo_fixed             rnd(const jo_fixed lo, const jo_fixed hi)
{
    return (lo + jo_fixed_mult(hi - lo, random_bits() & 0xffff));
}

static particle             *spawn(const particle_type type, const jo_fixed x, const jo_fixed y, const jo_fixed z,
                                   const jo_fixed size, const jo_fixed life)
{
    particle                *p;

    if (particle_count >= MAX_PARTICLES)
        return (JO_NULL);
    p = &particles[particle_count++];
    p->x = x;
    p->y = y;
    p->z = z;
    p->vx = p->vy = p->vz = 0;
    p->t = 0;
    p->rate = jo_fixed_div(JO_FIXED_1, life);
    p->size = size;
    p->type = type;
    p->variant = random_bits() & 15;
    p->secondary = false;
    return (p);
}

static void                 set_velocity(particle * const p, const jo_fixed vx, const jo_fixed vy, const jo_fixed vz)
{
    if (p == JO_NULL)
        return;
    p->vx = vx;
    p->vy = vy;
    p->vz = vz;
}

void                        splash_drop_random_ball(const jo_fixed height)
{
    int                     i;

    for (i = 0; i < MAX_BALLS; ++i)
    {
        if (balls[i].active)
            continue;
        balls[i].x = rnd(FX(-1.3), FX(1.3));
        balls[i].y = height;
        balls[i].z = rnd(FX(-0.8), FX(1.2));
        balls[i].radius = rnd(FX(0.26), FX(0.40));
        balls[i].vy = 0;
        balls[i].color = random_bits() & 3;
        balls[i].hit_water = false;
        balls[i].active = true;
        return;
    }
}

/*
** 1. ぶつかった場所と勢いを求める
*/

static void                 start_emitter(const ball * const b, const jo_fixed speed)
{
    emitter                 *e;
    jo_fixed                size;
    int                     i;

    for (i = 0; i < MAX_BALLS && emitters[i].active; ++i)
        ;
    if (i == MAX_BALLS)
        return;
    e = &emitters[i];
    size = jo_fixed_div(b->radius, FX(0.32));
    e->x = b->x;
    e->z = b->z;
    e->radius = b->radius;
    e->speed = speed;
    e->scale = jo_fixed_mult(jo_fixed_mult(size, size), JO_CLAMP(speed / 9, FX(0.2), FX(1.4)));
    e->age = e->crown_carry = e->mist_carry = e->jet_carry = 0;
    e->fingers = 9 + (random_bits() & 3);
    e->finger_phase = (jo_angle)random_bits();
    e->active = true;
}

static void                 step_balls(const jo_fixed dt)
{
    ball                    *b;
    particle                *p;
    int                     i;
    int                     k;

    for (i = 0; i < MAX_BALLS; ++i)
    {
        b = &balls[i];
        if (!b->active)
            continue;
        if (b->hit_water)               /* 水中では浮力で軽くなり、水の抵抗を受ける */
            b->vy -= jo_fixed_mult(GRAVITY / 4 + jo_fixed_mult(b->vy, FX(3.5)), dt);
        else
            b->vy -= jo_fixed_mult(GRAVITY, dt);
        b->y += jo_fixed_mult(b->vy, dt);

        if (!b->hit_water && b->y < water_height(b->x, b->z) + b->radius / 3)
        {
            b->hit_water = true;
            start_emitter(b, -b->vy);
            water_push(b->x, b->z, b->radius + b->radius / 2, b->vy / 2);
            for (k = 0; k < 6; ++k)    /* しばらく残る泡 */
            {
                p = spawn(PARTICLE_FOAM, b->x + rnd(-b->radius, b->radius) * 3 / 2, 0, b->z + rnd(-b->radius, b->radius) * 3 / 2,
                          rnd(FX(0.16), FX(0.34)), rnd(FX(2.0), FX(4.0)));
                if (p != JO_NULL)       /* 中心から外へ、ゆっくり流れる */
                    set_velocity(p, (p->x - b->x) / 3, 0, (p->z - b->z) / 3);
            }
        }
        if (b->y < FX(-1.5))
            b->active = false;          /* 水面は不透明なので、沈んだ球はもう見えない */
    }
}

/*
** 2. 勢いに応じて粒子を飛ばす
*/

/** 毎秒 rate 個のペースで出すとき、このステップで出す数。端数は次へ持ち越す */
static int                  take(jo_fixed * const carry, const jo_fixed rate, const jo_fixed dt)
{
    int                     n;

    *carry += jo_fixed_mult(rate, dt);
    n = jo_fixed2int(*carry);
    *carry -= jo_int2fixed(n);
    return (n);
}

/** 王冠: 輪の上から外側と上へ飛ばす。輪は時間とともに広がり、勢いは弱まる */
static void                 emit_crown(emitter * const e, const jo_fixed dt)
{
    const jo_fixed          t = jo_fixed_div(e->age, CROWN_DURATION);
    const jo_fixed          ring = jo_fixed_mult(e->radius, JO_FIXED_1 + t / 2);
    const jo_fixed          fade = JO_FIXED_1 - t / 2;
    jo_fixed                s, c, wave, power, up, out;
    jo_angle                angle;
    bool                    cluster;
    int                     i;

    for (i = take(&e->crown_carry, jo_fixed_mult(CROWN_RATE, e->scale), dt); i > 0; --i)
    {
        /* 向きごとに勢いと数を変えると、王冠のギザギザ (指) になる */
        angle = (jo_angle)random_bits();
        wave = (JO_FIXED_1 + jo_cos_angle((jo_angle)(angle * e->fingers + e->finger_phase))) / 2;
        if (rnd(0, JO_FIXED_1) > JO_FIXED_1 / 4 + wave * 3 / 4)
            continue;
        jo_sincos_angle(angle, &s, &c);
        power = jo_fixed_sqrt(rnd(FX(0.04), JO_FIXED_1));
        up = jo_fixed_mult(e->speed, FX(0.31) + jo_fixed_mult(FX(0.43), jo_fixed_mult(wave, wave)));
        up = jo_fixed_mult(jo_fixed_mult(up, fade), power);
        out = jo_fixed_mult(e->speed, jo_fixed_mult(rnd(FX(0.16), FX(0.27)), (JO_FIXED_1 + power) / 2));
        cluster = (random_bits() & 7) < 5;
        set_velocity(spawn(cluster ? PARTICLE_CLUSTER : PARTICLE_DROP,
                           e->x + jo_fixed_mult(c, ring), SURFACE, e->z + jo_fixed_mult(s, ring),
                           cluster ? rnd(FX(0.12), FX(0.23)) : rnd(FX(0.020), FX(0.065)), rnd(FX(0.9), FX(1.7))),
                     jo_fixed_mult(c, out), up, jo_fixed_mult(s, out));
    }
    for (i = take(&e->mist_carry, jo_fixed_mult(MIST_RATE, e->scale), dt); i > 0; --i)
    {
        jo_sincos_angle((jo_angle)random_bits(), &s, &c);
        up = jo_fixed_mult(jo_fixed_mult(e->speed, rnd(FX(0.10), FX(0.75))), fade);
        out = jo_fixed_mult(e->speed, rnd(FX(0.05), FX(0.35)));
        set_velocity(spawn(PARTICLE_MIST, e->x + jo_fixed_mult(c, ring), SURFACE, e->z + jo_fixed_mult(s, ring),
                           rnd(FX(0.18), FX(0.30)), rnd(FX(0.7), FX(1.4))),
                     jo_fixed_mult(c, out), up, jo_fixed_mult(s, out));
    }
}

/** 水柱: 中央からまっすぐ上へ。先に出た粒ほど速く細いので、先のとがった柱になる */
static void                 emit_jet(emitter * const e, const jo_fixed dt)
{
    const jo_fixed          t = jo_fixed_div(e->age - JET_START, JET_DURATION);
    const jo_fixed          y = water_height(e->x, e->z) + SURFACE;
    jo_fixed                s, c, r, up, out;
    bool                    cluster;
    int                     i;

    for (i = take(&e->jet_carry, jo_fixed_mult(JET_RATE, e->scale), dt); i > 0; --i)
    {
        jo_sincos_angle((jo_angle)random_bits(), &s, &c);
        r = jo_fixed_mult(jo_fixed_mult(e->radius, FX(0.10) + t / 3), rnd(0, JO_FIXED_1));
        up = jo_fixed_mult(jo_fixed_mult(e->speed, FX(0.68)), JO_FIXED_1 - t * 4 / 5);
        up = jo_fixed_mult(up, rnd(FX(0.72), JO_FIXED_1));
        out = rnd(0, FX(0.12) + t / 3);
        cluster = random_bits() & 1;
        set_velocity(spawn(cluster ? PARTICLE_CLUSTER : PARTICLE_DROP, e->x + jo_fixed_mult(c, r), y, e->z + jo_fixed_mult(s, r),
                           cluster ? rnd(FX(0.09), FX(0.15)) : rnd(FX(0.025), FX(0.065)), rnd(FX(1.0), FX(1.7))),
                     jo_fixed_mult(c, out), up, jo_fixed_mult(s, out));
    }
}

static void                 step_emitters(const jo_fixed dt)
{
    emitter                 *e;
    int                     i;

    for (i = 0; i < MAX_BALLS; ++i)
    {
        e = &emitters[i];
        if (!e->active)
            continue;
        if (e->age < CROWN_DURATION)
            emit_crown(e, dt);
        else if (e->age >= JET_START)
            emit_jet(e, dt);
        e->age += dt;
        e->active = e->age < JET_END;
    }
}

/*
** 3. 重力で落とす
*/

/** 水面に戻った水滴は、小さな波紋を残して消える。大きな粒はもう一度だけ跳ねる */
static void                 land(const particle p)
{
    particle                *drop;
    jo_fixed                mass;

    mass = p.type == PARTICLE_CLUSTER ? p.size / 3 : p.size;
    water_push(p.x, p.z, FX(0.2), jo_fixed_mult(p.vy, mass) / 2);
    if (p.secondary)
        return;
    if (random_bits() % 6 == 0)
        spawn(PARTICLE_RING, p.x, 0, p.z, FX(0.05) + mass, FX(0.7));
    if (mass > FX(0.035) && (random_bits() & 1))
    {
        drop = spawn(PARTICLE_DROP, p.x, SURFACE, p.z, rnd(FX(0.016), FX(0.030)), FX(0.6));
        if (drop == JO_NULL)
            return;
        set_velocity(drop, rnd(FX(-0.6), FX(0.6)), -jo_fixed_mult(p.vy, rnd(FX(0.15), FX(0.35))), rnd(FX(-0.6), FX(0.6)));
        drop->secondary = true;
    }
}

static void                 step_particles(const jo_fixed dt)
{
    /* 霧は軽いので、空気抵抗を強く、重力を弱くして漂わせる */
    const jo_fixed          drop_drag = JO_FIXED_1 - dt / 4;
    const jo_fixed          mist_drag = JO_FIXED_1 - jo_fixed_mult(FX(2.8), dt);
    const jo_fixed          drop_gravity = jo_fixed_mult(GRAVITY, dt);
    const jo_fixed          mist_gravity = drop_gravity / 5;
    particle                *p;
    particle                landed;
    jo_fixed                drag;
    bool                    airborne;
    bool                    dead;
    int                     i;

    for (i = 0; i < particle_count;)
    {
        p = &particles[i];
        airborne = p->type == PARTICLE_DROP || p->type == PARTICLE_CLUSTER;
        if (p->type <= PARTICLE_MIST)
        {
            drag = airborne ? drop_drag : mist_drag;
            p->vx = jo_fixed_mult(p->vx, drag);
            p->vy = jo_fixed_mult(p->vy - (airborne ? drop_gravity : mist_gravity), drag);
            p->vz = jo_fixed_mult(p->vz, drag);
            p->y += jo_fixed_mult(p->vy, dt);
            if (!airborne && p->y < FX(0.1))    /* 霧は水面の上にたまる */
                p->y = FX(0.1);
        }
        p->x += jo_fixed_mult(p->vx, dt);
        p->z += jo_fixed_mult(p->vz, dt);
        p->t += jo_fixed_mult(p->rate, dt);

        dead = p->t >= JO_FIXED_1;
        if (!dead && airborne && p->vy < 0 && p->y < FX(0.5) && p->y < water_height(p->x, p->z))
        {
            landed = *p;
            *p = particles[--particle_count];   /* 先に席を空けてから、波紋や跳ねた粒を足す */
            land(landed);
            continue;
        }
        if (dead)
            *p = particles[--particle_count];   /* 末尾と入れ替えて詰める */
        else
            ++i;
    }
}

void                        splash_step(const jo_fixed dt)
{
    step_balls(dt);
    step_emitters(dt);
    step_particles(dt);
}
