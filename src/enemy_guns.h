// FLUDD Weapons in the enemies' hands: the guns held in two arms, aimed at Mario, their bullets, rockets and saws, and the guns falling when
// they die. The mod says each tick where each enemy is (gunner()); everything drawn and shot is here (mod/models/enemy_guns.bin, made by
// tools/enemy-guns/make.py; mod/sounds/gun_*.raw: FLUDD Weapons' own). The same file in Brutal Mario and Hell's Reckoning.
#pragma once
#include <sms_mod.h>

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace eguns {
const float kPi = 3.14159265f;
struct V {
	float x, y, z;
};
inline V v(float x, float y, float z) { V r = {x, y, z}; return r; }
inline V v(const SmsVec3& p) { return v(p.x, p.y, p.z); }
inline V operator+(V a, V b) { return v(a.x + b.x, a.y + b.y, a.z + b.z); }
inline V operator-(V a, V b) { return v(a.x - b.x, a.y - b.y, a.z - b.z); }
inline V operator*(V a, float s) { return v(a.x * s, a.y * s, a.z * s); }
inline float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V cross(V a, V b) { return v(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
inline float len(V a) { return sqrtf(dot(a, a)); }
inline V norm(V a) { const float l = len(a); return l > 1e-5f ? a * (1 / l) : v(0, 0, 1); }
inline SmsVec3 s3(V a) { SmsVec3 r = {a.x, a.y, a.z}; return r; }
inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
inline float ease(float t) { t = clampf(t, 0, 1); return t * t * (3 - 2 * t); }
inline float wrapped(float a) { while (a > kPi) a -= 2 * kPi; while (a < -kPi) a += 2 * kPi; return a; }

enum Weapon { SMG, SHOTGUN, RIFLE, BAZOOKA, SAW, WEAPONS };
enum Part { P_RIFLE, P_SMG, P_BAZOOKA, P_SHOTGUN, P_PUMP, P_SAW, P_CHAIN0, P_CHAIN1, P_UPPER, P_LOWER, P_ROCKET, PARTS };
const char* const kParts[PARTS] = {"rifle", "smg", "bazooka", "shotgun", "pump", "saw_body", "saw_chain0", "saw_chain1", "arm_up", "arm_low", "rocket"};
struct GunOf { // in the guns' own frame: x right, y ahead, z up
	int part;
	float scale;          // times the holder's size
	V trigger, fore;      // where the hands are
	float muzzle, stock;  // its front, its back
	float reach, close;   // shoots from this far, and no closer
	float aim, rest;      // seconds: taking aim, and after
	int shots;            // one after another
	float every, speed, spread;
	int points;
};
const GunOf kGuns[WEAPONS] = {
    {P_SMG, 1.25f, {0, -0.33f, -0.34f}, {0, 0.18f, -0.42f}, 1.21f, -1.15f, 2300, 0, 0.7f, 1.6f, 7, 0.10f, 3000, 0.045f, 1},
    {P_SHOTGUN, 1.0f, {0, -0.62f, -0.12f}, {0, 0.55f, -0.10f}, 2.10f, -1.5f, 1250, 0, 0.65f, 2.0f, 1, 0.5f, 3200, 0.085f, 1},
    {P_RIFLE, 1.0f, {0, -0.48f, -0.34f}, {0, 0.55f, -0.14f}, 2.19f, -1.76f, 4200, 500, 1.5f, 2.8f, 1, 0.5f, 9000, 0.004f, 2},
    {P_BAZOOKA, 0.95f, {0, -0.25f, -0.58f}, {0, 0.55f, -0.5f}, 1.56f, -1.1f, 3200, 550, 1.1f, 3.4f, 1, 0.5f, 1250, 0.012f, 2},
    {P_SAW, 1.0f, {0, -1.08f, -0.02f}, {0, -0.2f, 0.38f}, 1.44f, -1.1f, 900, 0, 0.2f, 0.8f, 0, 0.2f, 0, 0, 1}};

struct M {
	float m[3][4];
};
inline M axes(V at, V x, V y, V z)
{
	M o = {{{x.x, y.x, z.x, at.x}, {x.y, y.y, z.y, at.y}, {x.z, y.z, z.z, at.z}}};
	return o;
}
inline V through(const M& a, V p) { return v(a.m[0][0] * p.x + a.m[0][1] * p.y + a.m[0][2] * p.z + a.m[0][3], a.m[1][0] * p.x + a.m[1][1] * p.y + a.m[1][2] * p.z + a.m[1][3], a.m[2][0] * p.x + a.m[2][1] * p.y + a.m[2][2] * p.z + a.m[2][3]); }

struct Pose { // where a holder is this tick
	V mid;                      // its body's middle
	float yaw, halfW, front, height; // the way it faces (radians), half its width, its middle to its front, how high
	float size;                 // one of the gun's units (a rifle is 4 long)
	uint32_t colour;            // 0xRRGGBB, its arms'
	int weapons;                // which it may hold (1 << Weapon)
	bool arms;                  // drawn here (else the mod draws its own: grips())
	bool boss, asleep;          // asleep: holds it, shoots nothing
};
struct Gunner {
	Pose p;
	int weapon, state; // 0 about, 1 taking aim, 2 shooting
	float t, cool, up, yaw, pitch, kick, pump, sway;
	V aim, muzzleWas;
	int left;
	bool sees;
	double lookAt, heldAt, shownTill, shownAt, flashTill; // flashTill: fire at its muzzle till then
	M gun; // where its gun is
	uint32_t seed;
};
struct Shot {
	V at, way;
	float speed, left, gone, size;
	int weapon, points;
	uintptr_t by;
};
struct Dropped {
	int weapon;
	V at, vel;
	float yaw, pitch, roll, spin, turn, size, floor, life;
	bool lies;
};
struct Puff {
	int kind; // 0 smoke, 1 fire, 2 spark, 3 flash
	V at, vel;
	float size, grow, life, most, turn, shade;
};

class Guns {
public:
	const SmsApi* api = nullptr;
	SmsMod* mod = nullptr;
	// the mod's: Mario hit (from where, where on him, points of health, how hard he is pushed)
	std::function<void(V, V, int, float)> hurt;
	std::function<void(int)> say;
	// settings
	int most = 4;          // taking aim or shooting at once
	float often = 1;       // how often they shoot
	int damage = 1;        // 0 low (1 each), 1 normal, 2 high (twice)
	float volume = 1;
	int only = -1;         // one weapon for all
	float drawDistance = 6000;

	std::map<uintptr_t, Gunner> all;
	std::vector<Shot> shots;
	std::vector<Dropped> dropped;
	std::vector<Puff> puffs;
	double now = 0;
	float dt = 0;
	V mario = v(0, 0, 0), marioVel = v(0, 0, 0); // his feet; units a second
	bool target = false; // he can be shot at now
	int drawnTris = 0;

	void clear() { all.clear(), shots.clear(), dropped.clear(), puffs.clear(), nextSmg = nextSaw = 0; }

	// ---------------------------------------------------------------- each tick: begin, gunner for each, end
	void begin(double time, float step, V marioAt, V marioSpeed, bool canShootHim)
	{
		now = time, dt = clampf(step, 0.001f, 0.1f), mario = marioAt, marioVel = marioSpeed, target = canShootHim;
		busy = 0;
		for (std::map<uintptr_t, Gunner>::iterator i = all.begin(); i != all.end(); ++i)
			busy += i->second.state != 0 && i->second.weapon != SAW;
	}
	int weaponFor(uintptr_t key, const Pose& p) const
	{
		uint32_t h = (uint32_t)(key ^ (key >> 13)) * 2654435761u;
		h ^= h >> 15, h *= 2246822519u, h ^= h >> 13;
		if (only >= 0 && only < WEAPONS && (p.weapons & (1 << only)))
			return only;
		static const int kOften[WEAPONS] = {34, 26, 14, 12, 14};
		int sum = 0;
		for (int i = 0; i < WEAPONS; i++)
			sum += p.weapons & (1 << i) ? kOften[i] : 0;
		if (!sum)
			return SMG;
		int k = (int)(h % (uint32_t)sum);
		for (int i = 0; i < WEAPONS; i++)
			if (p.weapons & (1 << i)) {
				if (k < kOften[i])
					return i;
				k -= kOften[i];
			}
		return SMG;
	}
	Gunner& gunner(uintptr_t key, const Pose& p)
	{
		std::map<uintptr_t, Gunner>::iterator it = all.find(key);
		if (it == all.end()) {
			Gunner g;
			memset(&g, 0, sizeof g);
			g.yaw = p.yaw, g.pitch = -0.5f, g.cool = rnd(0.8f, 2.5f), g.seed = (uint32_t)(key >> 4) * 7919u + 13, g.lookAt = now + rnd(0, 0.3f), g.weapon = weaponFor(key, p);
			it = all.insert(std::make_pair(key, g)).first;
		}
		Gunner& g = it->second;
		const V was = g.p.mid;
		g.p = p, g.heldAt = now;
		if (g.state == 0) // (a setting changed)
			g.weapon = weaponFor(key, p);
		const GunOf& k = kGuns[g.weapon];
		const V chest = mario + v(0, 95, 0), to = chest - p.mid;
		const float d = len(to);
		if (now >= g.lookAt) { // does it see him
			g.lookAt = now + 0.18f + rnd(0, 0.06f);
			g.sees = target && !p.asleep && d < k.reach * 1.15f && clear(p.mid + v(0, p.height * 0.2f, 0), chest);
		}
		g.cool -= dt, g.kick = fmaxf(0, g.kick - dt * 5), g.pump = fmaxf(0, g.pump - dt * 2.2f);
		const float moved = g.sway == 0 ? 0 : len(v(p.mid.x - was.x, 0, p.mid.z - was.z));
		g.sway += dt * 2 + fminf(moved, 60) * 0.02f + 1e-4f;
		const float side = fabsf(wrapped(atan2f(to.x, to.z) - p.yaw));
		const bool may = g.sees && target && !p.asleep && d < k.reach && d > k.close * 0.8f && side < (g.state ? 2.2f : 1.5f);
		if (g.weapon == SAW)
			sawTick(g, d, may && fabsf(to.y) < p.height + 150);
		else if (g.state == 0) {
			if (may && g.cool <= 0 && busy < most && now > restTill)
				g.state = 1, g.t = 0, busy++, g.aim = chest;
		} else if (g.state == 1) {
			g.t += dt;
			// it follows him, the Rifle's holding still the last moment: that is when to get out of its line
			const float hold = g.weapon == RIFLE ? 0.32f : 0.12f;
			if (g.t < k.aim - hold) {
				const float lead = g.weapon == BAZOOKA ? 0.55f : g.weapon == RIFLE ? 0.0f : 0.35f;
				const V want = chest + v(marioVel.x, 0, marioVel.z) * fminf(0.8f, lead * d / k.speed);
				g.aim        = g.aim + (want - g.aim) * fminf(1, dt * 9);
			}
			if (!may && g.t < k.aim - hold)
				g.state = 0, g.cool = rnd(0.3f, 0.8f);
			else if (g.t >= k.aim)
				g.state = 2, g.t = 0, g.left = k.shots;
		} else {
			if (g.weapon == SMG) // the burst follows him, slowly
				g.aim = g.aim + (chest - g.aim) * fminf(1, dt * 2.2f);
			g.t -= dt;
			while (g.t <= 0 && g.left > 0) {
				g.t += k.every, g.left--;
				fire(g, key);
			}
			if (!g.left)
				g.state = 0, g.cool = k.rest * rnd(0.7f, 1.4f) / fmaxf(0.1f, often);
		}
		// where it points: at him, or low while it walks about
		const V at      = g.weapon == SAW ? chest : g.aim;
		const bool aims = g.state != 0 || (g.weapon != SAW && g.sees && g.cool < 0.5f);
		g.up += clampf((aims ? 1.0f : 0.0f) - g.up, -dt * 3.0f, dt * 5.0f);
		const V from = p.mid;
		V way        = (g.state != 0 ? at : chest) - from;
		const float wantYaw = aims ? atan2f(way.x, way.z) : p.yaw + 0.10f * sinf(g.sway * 0.9f), flat = sqrtf(way.x * way.x + way.z * way.z);
		const float wantPitch = aims ? clampf(atan2f(way.y + p.height * 0.08f, flat), -1.1f, 1.1f) : -0.38f + 0.07f * sinf(g.sway * 1.7f);
		g.yaw += wrapped(wantYaw - g.yaw) * fminf(1, dt * (aims ? 12 : 6)), g.yaw = wrapped(g.yaw);
		g.pitch += (wantPitch - g.pitch) * fminf(1, dt * (aims ? 12 : 6));
		place(g);
		return g;
	}
	void place(Gunner& g)
	{
		const Pose& p  = g.p;
		const GunOf& k = kGuns[g.weapon];
		const float s  = p.size * k.scale, turned = g.yaw - p.yaw;
		// its surface that way (its front and its side, an oval)
		const float a = fabsf(cosf(turned)) * p.front, b = fabsf(sinf(turned)) * p.halfW, rim = sqrtf(a * a + b * b);
		const V ahead = v(sinf(g.yaw), 0, cosf(g.yaw)), right = v(-ahead.z, 0, ahead.x), up = v(0, 1, 0);
		const float roll = (1 - ease(g.up)) * 0.35f + (g.weapon == SAW ? 0.0f : 0.0f), kp = g.pitch + 0.13f * g.kick;
		const V y = ahead * cosf(kp) + up * sinf(kp);
		V z       = up * cosf(kp) - ahead * sinf(kp), x = cross(y, z);
		const V x1 = x * cosf(roll) - z * sinf(roll), z1 = z * cosf(roll) + x * sinf(roll);
		x = x1, z = z1;
		// the stock half in against it, to its right side
		const float out  = rim - k.stock * s * (g.weapon == BAZOOKA ? 0.10f : g.weapon == SAW ? 0.95f : 0.42f) - g.kick * s * 0.2f;
		const V o = p.mid + ahead * out + right * (p.halfW * (g.weapon == BAZOOKA ? 0.62f : 0.34f)) + v(0, p.height * (g.weapon == BAZOOKA ? 0.16f : -0.06f) + sinf(g.sway * 2.0f) * p.height * 0.012f, 0) + (g.weapon == SAW ? x * (sinf((float)now * 90) * 0.012f * s) : v(0, 0, 0));
		g.gun = axes(o, x * s, y * s, z * s);
	}
	// where its hands go (a mod drawing its holder's own arms)
	static V trigger(const Gunner& g) { return through(g.gun, kGuns[g.weapon].trigger); }
	static V fore(const Gunner& g)
	{
		V f = kGuns[g.weapon].fore;
		f.y -= g.weapon == SHOTGUN ? pumpBack(g) : 0;
		return through(g.gun, f);
	}
	static float pumpBack(const Gunner& g) { return 0.30f * sinf(clampf((0.8f - g.pump) / 0.6f, 0, 1) * kPi) * (g.pump > 0 ? 1 : 0); }
	V muzzle(const Gunner& g) const { return through(g.gun, v(0, kGuns[g.weapon].muzzle, 0)); }
	void flinch(uintptr_t key) // hurt: what it was doing broken off
	{
		std::map<uintptr_t, Gunner>::iterator i = all.find(key);
		if (i != all.end() && i->second.state)
			i->second.state = 0, i->second.cool = fmaxf(i->second.cool, 0.5f);
	}
	void died(uintptr_t key, V push) // its gun falls
	{
		std::map<uintptr_t, Gunner>::iterator i = all.find(key);
		if (i == all.end())
			return;
		const Gunner& g = i->second;
		if (now - g.heldAt < 1.0) {
			Dropped d;
			d.weapon = g.weapon, d.at = v(g.gun.m[0][3], g.gun.m[1][3], g.gun.m[2][3]), d.vel = push * 0.35f + v(rnd(-120, 120), rnd(320, 520), rnd(-120, 120));
			d.yaw = g.yaw, d.pitch = g.pitch, d.roll = 0, d.spin = rnd(3, 8) * (rnd(0, 1) < 0.5f ? -1 : 1), d.turn = rnd(-4, 4), d.size = g.p.size * kGuns[g.weapon].scale, d.life = 14, d.lies = false;
			d.floor = floorUnder(d.at + v(0, 30, 0));
			if (dropped.size() >= 24)
				dropped.erase(dropped.begin());
			dropped.push_back(d);
		}
		all.erase(i);
	}
	void end()
	{
		for (std::map<uintptr_t, Gunner>::iterator i = all.begin(); i != all.end();)
			if (now - i->second.heldAt > 0.5)
				all.erase(i++);
			else
				++i;
		shotsTick();
		for (size_t i = 0; i < dropped.size();) {
			Dropped& d = dropped[i];
			d.life -= dt;
			if (!d.lies) {
				d.vel.y -= 1700 * dt, d.at = d.at + d.vel * dt, d.pitch += d.spin * dt, d.yaw += d.turn * dt;
				const float rest = d.floor + d.size * 0.14f;
				if (d.at.y < rest && d.vel.y < 0) {
					d.at.y = rest;
					if (d.vel.y < -260)
						d.vel = v(d.vel.x * 0.5f, -d.vel.y * 0.3f, d.vel.z * 0.5f), d.spin *= 0.4f;
					else
						d.lies = true;
				}
			} else // onto its side
				d.pitch -= wrapped(d.pitch) * fminf(1, dt * 14), d.roll += (kPi / 2 - d.roll) * fminf(1, dt * 14);
			if (d.life <= 0) {
				dropped.erase(dropped.begin() + i);
				continue;
			}
			i++;
		}
		for (size_t i = 0; i < puffs.size();) {
			Puff& p = puffs[i];
			p.life -= dt;
			if (p.life <= 0) {
				puffs[i] = puffs.back(), puffs.pop_back();
				continue;
			}
			p.at = p.at + p.vel * dt;
			if (p.kind == 2)
				p.vel.y -= 1800 * dt;
			else if (p.kind < 2)
				p.vel = p.vel * (1 - fminf(1, dt * (p.kind ? 4.0f : 1.8f))), p.vel.y += (p.kind ? 120 : 70) * dt;
			i++;
		}
	}

private:
	int busy = 0;
	double restTill = 0, nextSmg = 0, nextSaw = 0;
	uint32_t seed = 77123;
	float rnd(float a, float b)
	{
		seed = seed * 1664525u + 1013904223u;
		return a + (b - a) * (float)((seed >> 8) & 0xFFFFFF) / 16777216.0f;
	}
	V rndDir() { return norm(v(rnd(-1, 1), rnd(-1, 1), rnd(-1, 1))); }
	bool clear(V a, V b) const
	{
		const SmsVec3 q = s3(a), r = s3(b);
		SmsVec3 h;
		return !api->game->ray || !api->game->ray(&q, &r, &h);
	}
	float floorUnder(V at) const
	{
		const SmsVec3 q = s3(at), r = s3(at - v(0, 4000, 0));
		SmsVec3 h;
		return api->game->ray && api->game->ray(&q, &r, &h) ? h.y : at.y - 100;
	}
	Puff& puff(int kind, V at, V vel, float size, float life, float grow = 1, float shade = 1)
	{
		if (puffs.size() >= 320)
			puffs.erase(puffs.begin(), puffs.begin() + 20);
		Puff p = {kind, at, vel, size, grow, life, life, rnd(0, 2 * kPi), shade};
		puffs.push_back(p);
		return puffs.back();
	}
	void fire(Gunner& g, uintptr_t key)
	{
		const GunOf& k = kGuns[g.weapon];
		place(g);
		const V at = muzzle(g), way = norm(g.aim - at), right = norm(cross(way, v(0, 1, 0))), up = cross(right, way);
		const float s = g.p.size * k.scale;
		const int n   = g.weapon == SHOTGUN ? 7 : 1;
		const float wide = k.spread * (g.p.boss ? 1.3f : 1.0f);
		for (int i = 0; i < n; i++) {
			Shot b;
			b.way = norm(way + right * (rnd(-1, 1) * wide) + up * (rnd(-1, 1) * wide * 0.7f));
			b.at = at, b.speed = k.speed, b.gone = 0, b.weapon = g.weapon, b.points = k.points, b.by = key, b.size = g.weapon == BAZOOKA ? clampf(s * 1.3f, 40, 170) : 1;
			b.left = g.weapon == SHOTGUN ? 1700.0f : 7000.0f;
			if (g.weapon != BAZOOKA) { // where the stage stops it
				const SmsVec3 q = s3(at), r = s3(at + b.way * b.left);
				SmsVec3 h;
				if (api->game->ray && api->game->ray(&q, &r, &h))
					b.left = len(v(h) - at);
			}
			if (shots.size() < 160)
				shots.push_back(b);
		}
		// the kick, the flash, smoke out of it, its sound
		g.kick = 1, g.pump = g.weapon == SHOTGUN ? 1.0f : 0.0f;
		g.flashTill = now + 0.07;
		for (int i = 0; i < (g.weapon == SMG ? 1 : 4); i++)
			puff(0, at, way * rnd(60, 260) + rndDir() * 40.0f, s * rnd(0.25f, 0.4f), rnd(0.4f, 0.9f), 2.6f, 0.8f);
		if (g.weapon == BAZOOKA) // out of its back too
			for (int i = 0; i < 6; i++)
				puff(0, through(g.gun, v(0, -1.5f, 0)), way * rnd(-420, -160) + rndDir() * 60.0f, s * rnd(0.35f, 0.6f), rnd(0.5f, 1.0f), 2.6f, 0.85f);
		if (g.weapon == SMG)
			playSmg(at);
		else
			play(g.weapon == RIFLE ? 0 : g.weapon == SHOTGUN ? 2 : 0, at, g.weapon == BAZOOKA ? 0.35f : 0.8f);
	}
	bool touches(V a, V b, float r, V* where) const // a line and Mario
	{
		const V d = b - a;
		const float px = a.x - mario.x, pz = a.z - mario.z, q = d.x * d.x + d.z * d.z;
		const float t = q > 1e-4f ? clampf(-(px * d.x + pz * d.z) / q, 0, 1) : 0;
		const V c = a + d * t;
		const float x = c.x - mario.x, z = c.z - mario.z;
		if (x * x + z * z > r * r || c.y < mario.y - 5 || c.y > mario.y + 168)
			return false;
		*where = c;
		return true;
	}
	void hit(V from, V at, int points, float push)
	{
		if (!target)
			return;
		if (hurt)
			hurt(from, at, damage == 0 ? 1 : damage == 2 ? points * 2 : points, push);
		restTill = now + 0.7; // a breath for him
	}
	void explode(V at, float size, V from)
	{
		const float k = clampf(size / 60, 0.7f, 2.2f);
		puff(3, at, v(0, 0, 0), 190 * k, 0.12f);
		for (int i = 0; i < 14; i++) {
			const V d = rndDir();
			puff(1, at + d * (25 * k), d * (380 * k * rnd(0.3f, 1.3f)), 75 * k * rnd(0.7f, 1.3f), rnd(0.45f, 0.8f), 2.2f);
		}
		for (int i = 0; i < 16; i++)
			puff(2, at, norm(rndDir() + v(0, 0.5f, 0)) * rnd(700, 1800), rnd(3, 6), rnd(0.5f, 1.0f));
		for (int i = 0; i < 12; i++) {
			const V d = rndDir();
			puff(0, at + d * (40 * k), d * (200 * k * rnd(0.3f, 1.2f)) + v(0, 90, 0), 85 * k * rnd(0.8f, 1.3f), rnd(1.6f, 3.0f), 2.4f, rnd(0.15f, 0.45f));
		}
		play(3, at, 1);
		const V chest = mario + v(0, 80, 0);
		const float d = len(chest - at), r = 250 * k;
		if (d < r && (d < 90 || clear(at + norm(chest - at) * 12.0f, chest)))
			hit(at, chest, d < r * 0.5f ? kGuns[BAZOOKA].points : 1, 30 * (1.2f - d / r));
		(void)from;
	}
	void shotsTick()
	{
		for (size_t i = 0; i < shots.size();) {
			Shot& b = shots[i];
			const float go = fminf(b.speed * dt, b.left);
			V to = b.at + b.way * go, where;
			bool end = false;
			if (b.weapon == BAZOOKA) {
				const V want = norm(mario + v(0, 80, 0) - b.at); // it turns after him, barely
				if (dot(want, b.way) > 0.5f)
					b.way = norm(b.way + (want - b.way) * fminf(1, dt * 0.55f));
				const SmsVec3 q = s3(b.at), r = s3(to);
				SmsVec3 h;
				if (target && touches(b.at, to, 62, &where))
					explode(where, b.size, b.at), end = true;
				else if (api->game->ray && api->game->ray(&q, &r, &h))
					explode(v(h) - b.way * 12.0f, b.size, b.at), end = true;
				if (!end) {
					const V tail = b.at - b.way * (b.size * 0.5f);
					puff(0, tail, rndDir() * 30.0f, b.size * rnd(0.22f, 0.34f), rnd(0.8f, 1.4f), 3.0f, 0.8f);
					puff(1, tail - b.way * (b.size * 0.1f), b.way * -150.0f, b.size * 0.34f, 0.06f);
				}
			} else if (target && touches(b.at, to, 40, &where)) {
				hit(b.at, where, b.points, b.weapon == SHOTGUN ? 14.0f : b.weapon == RIFLE ? 16.0f : 6.0f), end = true;
				for (int k = 0; k < 4; k++)
					puff(2, where, rndDir() * rnd(200, 500), 2, rnd(0.1f, 0.3f));
			}
			b.at = to, b.left -= go, b.gone += go;
			if (!end && b.left <= 0) {
				if (b.weapon != BAZOOKA && len(b.at - mario) < 4000) { // sparks and dust where it struck
					for (int k = 0; k < (b.weapon == SMG ? 4 : 5); k++)
						puff(2, b.at - b.way * 4.0f, norm(b.way * -0.8f + rndDir() * 0.8f) * rnd(300, 1000), rnd(1.5f, 3), rnd(0.12f, 0.35f));
					puff(0, b.at - b.way * 8.0f, b.way * -60.0f + v(0, 30, 0), 15, 0.6f, 2.5f, 0.75f);
				}
				end = true;
			}
			if (end) {
				shots.erase(shots.begin() + i);
				continue;
			}
			i++;
		}
	}
	void sawTick(Gunner& g, float d, bool may)
	{
		const float s = g.p.size;
		if (may && d < 900)
			g.state = 1, g.t = 0.5f;
		else if ((g.t -= dt) <= 0)
			g.state = 0;
		if (g.state && now >= nextSaw && !clip[4].empty()) { // the nearest one is heard
			float close = d;
			for (std::map<uintptr_t, Gunner>::iterator i = all.begin(); i != all.end(); ++i)
				if (i->second.weapon == SAW && i->second.state)
					close = fminf(close, len(i->second.p.mid - mario));
			nextSaw = now + 0.22;
			slice(clip[4], sawAt, 0.22f, 0.55f * heard(close, 1500));
		}
		if (g.state && rnd(0, 1) < dt * 20)
			puff(0, through(g.gun, v(0.25f, -0.5f, 0.05f)), v(rnd(-40, 40), 60, rnd(-40, 40)), s * 0.18f, 0.6f, 2.5f, 0.5f);
		if (!g.state || !target || g.cool > 0)
			return;
		V where;
		const V a = through(g.gun, v(0, 0, 0)), b = through(g.gun, v(0, kGuns[SAW].muzzle, 0));
		if (touches(a, b + norm(b - a) * 14.0f, 52, &where)) {
			hit(g.p.mid, where, kGuns[SAW].points, 24);
			g.cool = 1.1f, g.kick = 0.6f;
			for (int i = 0; i < 10; i++)
				puff(2, where, rndDir() * rnd(300, 900), 2.5f, rnd(0.15f, 0.4f));
		}
	}

	// ---------------------------------------------------------------- sounds
	std::vector<int16_t> clip[5];
	size_t smgAt = 0, sawAt = 0;
	double playedAt[5] = {0, 0, 0, 0, 0};
	float heard(float d, float reach) const { const float k = clampf(1 - d / reach, 0, 1); return k * k; }
	bool canPlay() const { return api->audio && api->audio->size >= offsetof(SmsAudioApi, play_clip) + sizeof(void*) && api->audio->play_clip && volume > 0; }
	void play(int which, V at, float loud)
	{
		const float k = loud * heard(len(at - mario), 5000);
		if (!canPlay() || clip[which].empty() || k < 0.02f || now - playedAt[which] < 0.07)
			return;
		playedAt[which] = now;
		api->audio->play_clip(&clip[which][0], (int)clip[which].size(), 32000, k * volume);
	}
	std::vector<int16_t> part;
	void slice(const std::vector<int16_t>& c, size_t& at, float secs, float loud)
	{
		if (!canPlay() || c.empty() || loud < 0.02f)
			return;
		const size_t n = (size_t)(32000 * secs) + 160;
		part.resize(n);
		for (size_t i = 0; i < n; i++) {
			const float fade = i < 64 ? i / 64.0f : n - i < 160 ? (n - i) / 160.0f : 1.0f;
			part[i] = (int16_t)(c[(at + i) % c.size()] * fade);
		}
		at = (at + n - 160) % c.size();
		api->audio->play_clip(&part[0], (int)n, 32000, loud * volume);
	}
	void playSmg(V at) // (one sound for all that shoot at once)
	{
		if (now < nextSmg - 0.01)
			return;
		if (now > nextSmg + 0.3)
			smgAt = 0;
		nextSmg = now + 0.10;
		slice(clip[1], smgAt, 0.10f, 0.75f * heard(len(at - mario), 4500));
	}

	// ---------------------------------------------------------------- drawing
	SmsMesh mesh[PARTS][2];
	std::vector<SmsCorner> armCorners[2][2];
	std::map<uint32_t, std::vector<SmsMesh> > arms; // by colour
	SmsTexture texSmoke = 0, texGlow = 0, texStar = 0;
	bool made = false;

public:
	bool ready() const { return made && mesh[P_SMG][0] != 0; }
	void load(const SmsApi* a, SmsMod* m)
	{
		api = a, mod = m, made = true;
		memset(mesh, 0, sizeof mesh);
		const std::string dir = api->core->mod_dir(mod);
		FILE* f = fopen((dir + "/models/enemy_guns.bin").c_str(), "rb");
		char magic[4];
		uint32_t n = 0;
		if (f && fread(magic, 1, 4, f) == 4 && !memcmp(magic, "EGUN", 4) && fread(&n, 4, 1, f) == 1)
			for (uint32_t i = 0; i < n && i < 64; i++) {
				char name[17] = {0};
				uint32_t c[2];
				if (fread(name, 1, 16, f) != 16 || fread(c, 4, 2, f) != 2)
					break;
				int p = -1;
				for (int k = 0; k < PARTS; k++)
					if (!strcmp(name, kParts[k]))
						p = k;
				for (int l = 0; l < 2; l++) {
					std::vector<SmsCorner> q(c[l] < 200000 ? c[l] : 0);
					if (q.empty() || fread(&q[0], 16, q.size(), f) != q.size())
						break;
					if (p == P_UPPER || p == P_LOWER)
						armCorners[p - P_UPPER][l] = q;
					else if (p >= 0)
						mesh[p][l] = api->models->create(mod, &q[0], (int)q.size());
				}
			}
		if (f)
			fclose(f);
		if (!mesh[P_SMG][0])
			api->core->log(mod, SMS_LOG_WARN, "models/enemy_guns.bin could not be read: the enemies hold no weapons");
		static const char* const kClips[5] = {"gun_rifle.raw", "gun_smg.raw", "gun_shotgun.raw", "gun_rocket_explosion.raw", "gun_saw_rev.raw"};
		for (int i = 0; i < 5; i++)
			if (FILE* s = fopen((dir + "/sounds/" + kClips[i]).c_str(), "rb")) {
				fseek(s, 0, SEEK_END);
				const long size = ftell(s);
				rewind(s);
				clip[i].resize(size > 0 ? (size_t)size / 2 : 0);
				if (!clip[i].empty() && fread(&clip[i][0], 2, clip[i].size(), s) != clip[i].size())
					clip[i].clear();
				fclose(s);
			}
		pictures();
	}

private:
	static float hash2(int i, int j)
	{
		uint32_t n = (uint32_t)i * 374761393u + (uint32_t)j * 668265263u;
		n          = (n ^ (n >> 13)) * 1274126177u;
		return ((n ^ (n >> 16)) & 0xFFFF) / 65535.0f;
	}
	static float fbm(float x, float y)
	{
		float s = 0, a = 0.5f;
		for (int o = 0; o < 4; o++, x = x * 2.03f + 19, y *= 2.03f, a *= 0.5f) {
			const int i = (int)floorf(x), j = (int)floorf(y);
			const float u = ease(x - i), w = ease(y - j);
			s += a * ((hash2(i, j) * (1 - u) + hash2(i + 1, j) * u) * (1 - w) + (hash2(i, j + 1) * (1 - u) + hash2(i + 1, j + 1) * u) * w);
		}
		return s;
	}
	void pictures()
	{
		if (!api->models->texture_create)
			return;
		std::vector<uint8_t> px(64 * 64 * 4);
		for (int k = 0; k < 3; k++) {
			for (int y = 0; y < 64; y++)
				for (int x = 0; x < 64; x++) {
					const float u = (x + 0.5f) / 32 - 1, w = (y + 0.5f) / 32 - 1, d = sqrtf(u * u + w * w);
					float c = 1, a = 0;
					if (k == 0) {
						const float edge = 0.55f + 0.45f * fbm(u * 2.5f + 7, w * 2.5f + 3);
						a = d < edge && d < 0.98f ? 1 - d / edge : 0, a = ease(a) * (0.6f + 0.5f * fbm(u * 5 + 40, w * 5)), c = 0.8f + 0.2f * (0.5f - w * 0.5f);
					} else if (k == 1)
						a = d < 1 ? (1 - d) * (1 - d) * (1 - d) + (d < 0.25f ? (0.25f - d) * 2 : 0) : 0;
					else {
						const float ang = atan2f(w, u), spike = powf(fabsf(cosf(ang * 3)), 8) * 0.7f + powf(fabsf(cosf(ang * 4 + 0.4f)), 12) * 0.4f, t = d < 1 ? 1 - d : 0;
						a = t * t * (0.5f + spike * 2) + (d < 0.3f ? (0.3f - d) * 3 : 0);
					}
					uint8_t* o = &px[(y * 64 + x) * 4];
					o[0] = o[1] = o[2] = (uint8_t)(255 * clampf(c, 0, 1)), o[3] = (uint8_t)(255 * clampf(a, 0, 1));
				}
			(k == 0 ? texSmoke : k == 1 ? texGlow : texStar) = api->models->texture_create(mod, &px[0], 64, 64);
		}
	}
	// the arms in a colour: made once for each (near ones share)
	const std::vector<SmsMesh>& armsOf(uint32_t rgb)
	{
		uint32_t key = rgb & 0xE0E0E0u;
		std::map<uint32_t, std::vector<SmsMesh> >::iterator i = arms.find(key);
		if (i != arms.end())
			return i->second;
		if (arms.size() >= 14) { // (enough: the nearest)
			float best = 1e9f;
			for (std::map<uint32_t, std::vector<SmsMesh> >::iterator k = arms.begin(); k != arms.end(); ++k) {
				const float r = (float)(k->first >> 16) - (float)(key >> 16), g = (float)((k->first >> 8) & 255) - (float)((key >> 8) & 255), b = (float)(k->first & 255) - (float)(key & 255);
				if (r * r + g * g + b * b < best)
					best = r * r + g * g + b * b, i = k;
			}
			return i->second;
		}
		std::vector<SmsMesh> m;
		for (int p = 0; p < 2; p++)
			for (int l = 0; l < 2; l++) {
				std::vector<SmsCorner> c = armCorners[p][l];
				for (size_t k = 0; k < c.size(); k++)
					if (c[k].a == 254) {
						c[k].r = (uint8_t)fminf(255, c[k].r * (((rgb >> 16) & 255) + 12) / 205.0f), c[k].g = (uint8_t)fminf(255, c[k].g * (((rgb >> 8) & 255) + 12) / 205.0f);
						c[k].b = (uint8_t)fminf(255, c[k].b * ((rgb & 255) + 12) / 205.0f), c[k].a = 255;
					}
				m.push_back(c.empty() ? 0 : api->models->create(mod, &c[0], (int)c.size()));
			}
		return arms.insert(std::make_pair(key, m)).first->second;
	}
	V eye = v(0, 0, 0), right = v(1, 0, 0), upward = v(0, 1, 0), ahead = v(0, 0, 1);
	bool offScreen(V at, float r) const
	{
		const V q     = at - eye;
		const float z = dot(q, ahead);
		return z < -r || fabsf(dot(q, right)) > z * 1.9f + r * 2.2f || fabsf(dot(q, upward)) > z * 1.4f + r * 1.8f;
	}
	void draw(SmsMesh m, const M& f)
	{
		if (m)
			api->models->draw(m, SMS_FRAME_WORLD, 0, f.m);
	}
	void drawGun(int w, const M& f, int light, float pumped, bool runs)
	{
		draw(mesh[kGuns[w].part][light], f);
		if (w == SHOTGUN) {
			M g = f;
			for (int i = 0; i < 3; i++)
				g.m[i][3] -= f.m[i][1] * pumped;
			draw(mesh[P_PUMP][light], g);
		} else if (w == SAW)
			draw(mesh[runs && ((int)(now * 30) & 1) ? P_CHAIN1 : P_CHAIN0][light], f);
	}
	void bone(SmsMesh m, V a, V way, V front, float thick, float length)
	{
		const V y = norm(way) * -1.0f, x = norm(cross(y, front)), z = cross(x, y);
		draw(m, axes(a, x * thick, y * length, z * thick));
	}
	// from its shoulder to a hand's place: two bones, the elbow down and out
	void arm(const std::vector<SmsMesh>& m, V shoulder, V hand, V out, V front, float s, int light)
	{
		V d           = hand - shoulder;
		const float l = fmaxf(1, len(d));
		const float t = fmaxf(s, l * 0.40f), one = clampf(l * 0.52f, t * 0.62f, t * 1.4f), two = one * 1.17f; // (the fist's middle past the wrist)
		const V n     = d * (1 / l);
		const float c = clampf((one * one + l * l - two * two) / (2 * one * l), -1, 1);
		V bend        = out * 0.8f + v(0, -1, 0);
		bend          = norm(bend - n * dot(bend, n));
		const V elbow = shoulder + n * (one * c) + bend * (one * sqrtf(1 - c * c));
		bone(m[0 + light], shoulder, elbow - shoulder, bend * -1.0f + front * 0.01f, t, one);
		bone(m[2 + light], elbow, hand - elbow, front, t, one);
	}

	std::vector<SmsTexCorner> smoke, glow, star;
	static SmsTexCorner corner(V p, float u, float w, int r, int g, int b, int a)
	{
		SmsTexCorner c;
		c.x = p.x, c.y = p.y, c.z = p.z, c.u = u, c.v = w, c.r = (uint8_t)r, c.g = (uint8_t)g, c.b = (uint8_t)b, c.a = (uint8_t)(a < 0 ? 0 : a > 255 ? 255 : a);
		return c;
	}
	void sprite(std::vector<SmsTexCorner>& o, V c, float size, float turn, int r, int g, int b, int a)
	{
		const float cs = cosf(turn) * size * 0.5f, sn = sinf(turn) * size * 0.5f;
		const V x = right * cs + upward * sn, y = upward * cs - right * sn;
		const SmsTexCorner q[4] = {corner(c - x - y, 0, 1, r, g, b, a), corner(c + x - y, 1, 1, r, g, b, a), corner(c + x + y, 1, 0, r, g, b, a), corner(c - x + y, 0, 0, r, g, b, a)};
		static const int k[6] = {0, 1, 2, 0, 2, 3};
		for (int i = 0; i < 6; i++)
			o.push_back(q[k[i]]);
	}
	void streak(V a, V b, float w, int r, int g, int bl, int al)
	{
		const V side = norm(cross(b - a, eye - a)) * w;
		const SmsTexCorner q[4] = {corner(a - side, 0.5f, 0, r, g, bl, al), corner(a + side, 0.5f, 1, r, g, bl, al), corner(b + side, 0.5f, 1, r, g, bl, al), corner(b - side, 0.5f, 0, r, g, bl, al)};
		static const int k[6] = {0, 1, 2, 0, 2, 3};
		for (int i = 0; i < 6; i++)
			glow.push_back(q[k[i]]);
	}

public:
	void drawScene(const SmsEvDrawScene& e)
	{
		if (!ready())
			return;
		eye = v(e.eye), right = v(e.view_mtx[0][0], e.view_mtx[0][1], e.view_mtx[0][2]), upward = v(e.view_mtx[1][0], e.view_mtx[1][1], e.view_mtx[1][2]), ahead = cross(upward, right);
		smoke.clear(), glow.clear(), star.clear();
		std::vector<std::pair<float, Gunner*> > closest;
		for (std::map<uintptr_t, Gunner>::iterator i = all.begin(); i != all.end(); ++i) {
			Gunner& g     = i->second;
			const float d = len(g.p.mid - eye);
			if (d > drawDistance * (g.p.boss ? 2 : 1) || offScreen(g.p.mid, g.p.halfW + g.p.size * 4))
				continue;
			if (d > 700 && now >= g.shownAt) // walls between: looked for now and then
				g.shownAt = now + 0.15 + 0.01 * (g.seed % 7), g.shownTill = clear(eye, g.p.mid + v(0, g.p.height * 0.35f, 0)) ? now + 0.6 : g.shownTill;
			if (d <= 700 || now < g.shownTill)
				closest.push_back(std::make_pair(d, &g));
		}
		std::sort(closest.begin(), closest.end());
		int fine = 0;
		for (size_t i = 0; i < closest.size() && i < 48; i++) {
			Gunner& g       = *closest[i].second;
			const float s   = g.p.size * kGuns[g.weapon].scale;
			const int light = closest[i].first < s * 22 && fine < 4 ? 0 : 1;
			fine += !light;
			drawGun(g.weapon, g.gun, light, pumpBack(g), g.state != 0);
			if (now < g.flashTill) {
				const V m        = through(g.gun, v(0, kGuns[g.weapon].muzzle + 0.12f, 0));
				const float size = s * (g.weapon == SMG ? 1.4f : g.weapon == RIFLE ? 2.0f : 2.7f), k = (float)(g.flashTill - now) / 0.07f;
				sprite(star, m, size, (float)(now * 97), 255, 230, 160, (int)(255 * k)), sprite(glow, m, size * 1.4f, 0, 255, 180, 90, (int)(150 * k));
			}
			if (g.p.arms) {
				const std::vector<SmsMesh>& m = armsOf(g.p.colour);
				const float turn = g.p.yaw + 0.55f * wrapped(g.yaw - g.p.yaw);
				const V f = v(sinf(turn), 0, cosf(turn)), r = v(-f.z, 0, f.x), gunAhead = norm(v(g.gun.m[0][1], g.gun.m[1][1], g.gun.m[2][1])), gunUp = norm(v(g.gun.m[0][2], g.gun.m[1][2], g.gun.m[2][2]));
				const V sh = g.p.mid + v(0, g.p.height * 0.10f, 0) + f * (g.p.front * 0.30f);
				const float t = fminf(s, g.p.size * 1.05f);
				arm(m, sh + r * (g.p.halfW * 0.86f), trigger(g), r, gunAhead, t, light);
				arm(m, sh - r * (g.p.halfW * 0.86f), fore(g), r * -1.0f, g.weapon == SAW ? gunAhead : gunUp, t, light);
			}
			if (g.weapon == RIFLE && g.state == 1) { // its red dot: where it will shoot
				const V a = muzzle(g), way = norm(g.aim - a);
				SmsVec3 h;
				const SmsVec3 q = s3(a), z = s3(a + way * 6000.0f);
				float l = api->game->ray && api->game->ray(&q, &z, &h) ? len(v(h) - a) : 6000;
				l = fminf(l, target ? fmaxf(60, len(g.aim - a)) : l);
				const float k = clampf(g.t / kGuns[RIFLE].aim, 0, 1), blink = g.t > kGuns[RIFLE].aim - 0.32f && ((int)(now * 24) & 1) ? 0.4f : 1.0f;
				streak(a, a + way * l, 1.4f + 1.6f * k, 255, 30, 20, (int)((60 + 150 * k) * blink));
				sprite(glow, a + way * (l - 6), 26 + 20 * k, 0, 255, 50, 30, (int)(255 * blink));
			}
		}
		for (size_t i = 0; i < dropped.size(); i++) {
			const Dropped& d = dropped[i];
			if (offScreen(d.at, d.size * 3) || len(d.at - eye) > 3500)
				continue;
			const float s = d.size * clampf(d.life * 2, 0.01f, 1), cp = cosf(d.pitch), sp = sinf(d.pitch), cr = cosf(d.roll), sr = sinf(d.roll);
			const V a = v(sinf(d.yaw), 0, cosf(d.yaw)), y = a * cp + v(0, sp, 0), z = v(0, cp, 0) - a * sp, x = cross(y, z);
			drawGun(d.weapon, axes(d.at, (x * cr - z * sr) * s, y * s, (z * cr + x * sr) * s), len(d.at - eye) > 600, 0, false);
		}
		for (size_t i = 0; i < shots.size(); i++) {
			const Shot& b = shots[i];
			if (b.weapon == BAZOOKA) {
				const V x = norm(cross(b.way, v(0.01f, 1, 0.02f))), z = cross(x, b.way);
				draw(mesh[P_ROCKET][0], axes(b.at, x * b.size, b.way * b.size, z * b.size));
				sprite(glow, b.at - b.way * (b.size * 0.55f), b.size * 1.5f, 0, 255, 150, 50, 200);
				continue;
			}
			const float back = fminf(b.gone, b.weapon == RIFLE ? 700.0f : b.weapon == SMG ? 260.0f : 150.0f);
			if (back < 2)
				continue;
			const float w = b.weapon == RIFLE ? 5.0f : 3.4f;
			streak(b.at - b.way * back, b.at, w, 255, 170, 70, 235);
			streak(b.at - b.way * (back * 0.35f), b.at, w * 0.45f, 255, 250, 225, 255);
			sprite(glow, b.at, 26, 0, 255, 220, 140, 255);
		}
		std::vector<std::pair<float, const Puff*> > smokes;
		for (size_t i = 0; i < puffs.size(); i++) {
			const Puff& p = puffs[i];
			const float t = 1 - p.life / p.most, size = p.size * (1 + (p.grow - 1) * sqrtf(t));
			if (p.kind == 0)
				smokes.push_back(std::make_pair(-len(p.at - eye), &p));
			else if (p.kind == 1)
				sprite(glow, p.at, size * 1.25f, p.turn, 255, (int)(225 - 170 * t), (int)(130 * (1 - t)), (int)(230 * (1 - t * t)));
			else if (p.kind == 2)
				streak(p.at - p.vel * 0.025f, p.at, p.size, 255, (int)(220 - 120 * t), (int)(120 - 100 * t), (int)(255 * (1 - t)));
			else
				sprite(star, p.at, size * (1.6f + 0.6f * t), p.turn, 255, 230, 160, (int)(255 * (1 - t))), sprite(glow, p.at, size * 2.2f, 0, 255, 180, 90, (int)(150 * (1 - t)));
		}
		std::sort(smokes.begin(), smokes.end());
		for (size_t i = 0; i < smokes.size(); i++) {
			const Puff& p = *smokes[i].second;
			const float t = 1 - p.life / p.most, size = p.size * (1 + (p.grow - 1) * sqrtf(t));
			const int g   = (int)(40 + 170 * (p.shade + (1 - p.shade) * t * 0.6f));
			sprite(smoke, p.at, size, p.turn, g, g, g, (int)(210 * (t < 0.1f ? t / 0.1f : 1) * (1 - t)));
		}
		if (!smoke.empty() && texSmoke)
			api->models->draw_textured(&smoke[0], (int)smoke.size(), texSmoke, SMS_BLEND_ALPHA);
		if (!glow.empty() && texGlow)
			api->models->draw_textured(&glow[0], (int)glow.size(), texGlow, SMS_BLEND_ADD);
		if (!star.empty() && texStar)
			api->models->draw_textured(&star[0], (int)star.size(), texStar, SMS_BLEND_ADD);
	}
};
} // namespace eguns
