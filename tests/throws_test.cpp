// "throw_rest" in a made-up game: g++ -std=c++11 -Isdk/include tests/throws_test.cpp && ./a.out
#include "../src/throws.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
static double clk = 100; static SmsPlayer pl; static uint32_t type = SMS_ACTOR_ENEMY;
static double c_time() { return clk; } static int p_get(SmsPlayer* p) { *p = pl; return 1; } static int p_vel(const SmsVec3* v) { pl.velocity = *v; return 1; }
static int p_fwd(float f) { pl.forward_speed = f; return 1; } static int p_yaw(float y) { pl.yaw = y; return 1; } static uint32_t g_type(SmsObject) { return type; }
static Throws t;
// an enemy's throw as the game does it: its message, the status it asks for, his speed and facing set; its move ends
static bool thrown(SmsObject who, bool burn)
{
	const float v = pl.velocity.y, y = pl.yaw;
	SmsEvHit h = {0, who, burn ? 14u : 7u};
	const bool left = t.hit(h);
	bool sent = false;
	if (!left) { SmsEvPlayerStatus s = {1, burn ? 0x208B7u : 0x208B8u, 0, 0}; sent = !t.status(s); }
	if (!burn || sent) pl.velocity.y = 60, pl.forward_speed = -40, pl.yaw = 77, pl.on_ground = 0;
	t.moved((SmsObject)999), t.moved(who);
	if (!sent) { assert(pl.velocity.y == v && pl.yaw == y && pl.forward_speed == 12); pl.on_ground = 1; }
	return sent;
}
static void pass(double s) { for (int i = 0; i < (int)(s * 30 + 0.5); i++) clk += 1 / 30.0, t.tick(); }
static void land() { pl.on_ground = 1, pl.velocity.y = 0, pl.forward_speed = 12, pl.yaw = 5; t.tick(); }
int main()
{
	static uint64_t mem[3][512]; static SmsApi api; api.size = sizeof api;
	SmsCoreApi* c = (SmsCoreApi*)mem[0]; SmsPlayerApi* p = (SmsPlayerApi*)mem[1]; SmsGameApi* g = (SmsGameApi*)mem[2];
	c->size = sizeof *c, p->size = sizeof *p, g->size = sizeof *g; c->time = c_time, p->get = p_get, p->set_velocity = p_vel, p->set_forward_speed = p_fwd, p->set_yaw = p_yaw, g->object_type = g_type;
	api.core = c, api.player = p, api.game = g, t.api = &api; pl.valid = 1; SmsObject a = (SmsObject)1, b = (SmsObject)2;
	for (int burn = 0; burn < 2; burn++)
		for (int rest = 0; rest <= 10; rest++) {
			t.clear(), t.rest = rest, type = SMS_ACTOR_ENEMY, land(), pass(1);
			assert(thrown(a, burn)); // the first
			pass(1.5); // two more as he flies and as he lands
			if (rest) { pl.velocity.y = 0, pl.forward_speed = 12; assert(!thrown(b, burn)); pl.on_ground = 0; }
			land();
			for (int s = 0; s < rest; s++) assert(!thrown(b, burn)), pass(0.95), assert(!thrown(a, !burn));
			pass(rest * 0.05 + 0.1), land();
			assert(thrown(b, burn)); // and then again
			pass(1), land(), type = SMS_ACTOR_BOSS;
			assert(thrown(b, false)); // a boss's: never left out
			pass(1), land(), type = 0x40000000;
			SmsEvHit h = {0, a, 7}; assert(!t.hit(h)); SmsEvPlayerStatus s = {1, 0x208B8, 0, 0}; assert(!t.status(s)); // a character, a water spout
			SmsEvHit at = {0, a, 14}; type = SMS_ACTOR_ENEMY; assert(!t.hit(at)); SmsEvPlayerStatus d = {1, 0x208B0, 0, 0}; assert(!t.status(d)); // hurt as ever
		}
	// bounces, as the game does them: the enemy takes the stomp, the status asked for, his speed set, the sound, he moves on
	static Bounces q; q.api = &api; pl.object = (SmsObject)50;
	auto stomp = [&](SmsObject o, uint32_t ty, bool sound) { type = ty; pl.velocity.y = -30, pl.forward_speed = 9, pl.on_ground = 0; SmsEvHit h = {o, pl.object, 0}; q.hit(h);
		SmsEvPlayerStatus s = {1, 0x2000890, 0, 0}; const bool no = q.status(s); pl.velocity.y = 42, pl.forward_speed = 7; if (sound) q.back(); clk += 1 / 30.0; const float moved = pl.velocity.y; q.tick();
		assert(no ? pl.velocity.y == -30 && pl.forward_speed == 9 && (!sound || moved == -30) : pl.velocity.y == 42); return !no; };
	auto wait = [&](double s) { for (int i = 0; i < (int)(s * 30 + 0.5); i++) clk += 1 / 30.0, q.tick(); };
	for (int sound = 0; sound < 2; sound++)
		for (int rest = 0; rest <= 10; rest++) {
			q.clear(), q.rest = rest;
			assert(stomp(a, SMS_ACTOR_ENEMY, sound)), wait(1);
			assert(stomp(b, SMS_ACTOR_ENEMY, sound) == !rest); // the next one, still in the air
			if (rest) assert(stomp(b, SMS_ACTOR_ENEMY, sound)), wait(1); // not finished off by it: bounced after all
			pl.on_ground = 1, wait(0.1);
			for (int s = 0; s < rest; s++) assert(!stomp((SmsObject)(size_t)(10 + s), SMS_ACTOR_ENEMY, sound)), pl.on_ground = 1, wait(0.9);
			assert(stomp(a, SMS_ACTOR_BOSS, sound) && stomp(a, 0x04000000, sound)); // a boss, a character: always
			pl.on_ground = 1, wait(rest * 0.1 + 0.2);
			assert(stomp(a, SMS_ACTOR_ENEMY, sound)), pl.on_ground = 1;
			SmsEvHit w = {a, pl.object, 15}; q.hit(w); SmsEvPlayerStatus j = {1, 0x883, 0, 0}; assert(!q.status(j)); // water, and a back jump of his own
			wait(1);
		}
	printf("ok, %d throws and %d bounces left out\n", t.stopped, q.stopped);
}
