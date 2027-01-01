// Brutal Mario: over-the-top gore.
//
// Enemies hit by Mario bleed: blood spurts away from the hit, falls, and stains the floor or the wall
// it lands on. Defeated ones burst into gibs (lumps of flesh and bone) and a spray of blood; the gibs
// bounce and roll on the ground, leaving a trail, and a pool of blood spreads where each comes to
// rest. Mario bursts the same way when he loses his life (his clothes' scraps among the gibs), and
// is left out of drawing until the stage loads again.
//
// Everything is the mod's own drawing (api->models): the drops as small round pictures turned to the
// view, the stains and pools as pictures laid on the ground or wall, the gibs as low-poly models lit
// as they turn. Drawn in each view (SMS_EV_DRAW_SCENE), so they stay while the game is paused, and
// moved each tick. All cleared when a stage loads.

#include <sms_mod.hpp>
#include "throws.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>
#ifdef _WIN32
#include <io.h>
#else
#include <dirent.h>
#endif
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <map>
#include <vector>

#include "mario_body.h"
#include "psycho_face.h"
#include "bite.h"
#include "enemy_guns.h"

bool decodeMp3(const char* path, std::vector<int16_t>& lr, int& rate); // mp3.cpp
struct Mp3Stream;
Mp3Stream* mp3Open(const char* path, int& rate);
bool mp3Read(Mp3Stream* s, std::vector<int16_t>& lr, size_t frames);
void mp3Close(Mp3Stream* s);

namespace {

const float kPi = 3.14159265f;

struct V {
	float x, y, z;
};
inline V v(float x, float y, float z) { V r = {x, y, z}; return r; }
inline V add(V a, V b) { return v(a.x + b.x, a.y + b.y, a.z + b.z); }
inline V sub(V a, V b) { return v(a.x - b.x, a.y - b.y, a.z - b.z); }
inline V mul(V a, float s) { return v(a.x * s, a.y * s, a.z * s); }
inline float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V cross(V a, V b) { return v(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
inline float len(V a) { return sqrtf(dot(a, a)); }
inline V norm(V a)
{
	const float l = len(a);
	return l > 1e-6f ? mul(a, 1.0f / l) : v(0, 1, 0);
}
inline V of(const SmsVec3& p) { return v(p.x, p.y, p.z); }
inline SmsVec3 to3(V p)
{
	SmsVec3 r = {p.x, p.y, p.z};
	return r;
}

uint32_t gSeed = 0x9E3779B9u;
inline float frand() // 0..1
{
	gSeed ^= gSeed << 13, gSeed ^= gSeed >> 17, gSeed ^= gSeed << 5;
	return (gSeed & 0xFFFFFF) / 16777216.0f;
}
inline float frange(float a, float b) { return a + (b - a) * frand(); }
inline V randDir()
{
	const float z = frange(-1, 1), a = frange(0, 2 * kPi), r = sqrtf(1 - z * z);
	return v(r * cosf(a), z, r * sinf(a));
}

// ------------------------------------------------------------------ what is drawn

struct Drop { // a drop of blood in the air
	V p, vel;
	float size, life;
	V from;      // its way is known clear up to here; looked along from here next
	float clear; // seconds of its fall known clear ahead (what it meets is looked for a stretch at a time)
	float lands; // seconds till it meets the ground or a wall (-1 not known to yet), then where:
	V landAt, landN;
	bool sinks;  // into water, or nowhere: no stain
	int wait;    // ticks till its first look (a burst's drops look on different ticks)
	uint8_t cr, cg, cb; // its colour (the enemy's blood)
	bool offMario;      // dripping off him (does not land on him again)
};

struct Stain { // blood on the ground or a wall
	V p, n, t; // where, its way out, a direction along it
	float size, grow, age, life;
	int tex; // 0..kSplats-1 a splat, kSplats a pool
	float alpha;
	uint8_t cr, cg, cb; // its colour, fresh
	float ground; // (on a floor) the ground's height under it, without goop; it lies on goop's top over that
	bool floor;
	bool cached; // in the settled list (drawn from it, not each frame)
};

struct Tri {
	V a, b, c;
	V na, nb, nc; // each corner's way out (shaded smooth across the lump)
	uint8_t r, g, b2;
};
struct GibShape {
	std::vector<Tri> tris;
};

struct Gib {
	V p, vel, axis;
	V stretch;  // its own proportions (each gib a little different from its shape)
	float tint; // and shade
	float angle, spin, size, life, trail;
	int shape;
	bool resting, pooled;
	float floor;
	int palette;     // its enemy's colour (a palette of models of that colour), -1 the meat's own
	bool stuck;      // on a wall or a ceiling, for a moment
	float stuckFor;  // how much longer it holds there before sliding down (a wall) or dropping (a ceiling)
	V stuckN;        // the way the wall faces
	float slid, streak; // how far it has slid down the wall, and since its last streak
	uint8_t cr, cg, cb; // the blood it leaves
	float ground; // the ground under it, goop left out (it lies on goop's top over that)
	int group, groupMade; // lying still: drawn in this group of them (-1 none; its making: a slot is used again)
	double stillSince;
	bool placed;  // resting: its place below worked out once (not each frame)
	float place[3][4];
};

const int kSplats = 4;
const int kFoot = kSplats + 1, kTexCount = kSplats + 2; // a footprint, after the splats and the pool
const int kTexSize = 64;
const size_t kMaxDrops = 900, kMaxStains = 420, kMaxGibs = 220; // at 100 percent (more costs frames: the oldest make room)
const float kGravity = 2600.0f; // units a second each second (Mario's own fall is about this)

enum {
	SHAPE_FLESH0, SHAPE_FLESH1, SHAPE_FLESH2, SHAPE_BONE, SHAPE_BIT, SHAPE_EYE, SHAPE_BLUE, SHAPE_RED,
	SHAPE_GUTS, SHAPE_RIBS, SHAPE_JAW, SHAPE_MEATBONE, SHAPE_SKULL, SHAPE_ORGAN, SHAPE_SPINE, SHAPE_COUNT
};

// Mario's face hangs on "M_head" (a child of jnt_head, at rest in the same place), which the game turns as he looks
// about. Its rest frame in his model (ma_mdl1, x his left, y up, z forward): where it is, and its x, y, z axes
// (Christmas Additions' kMarioHead).
const char kFaceJoint[] = "M_head";
const V kHeadAt = {0, 97, -3.004f}, kHeadX = {-0.0001f, 0.0002f, 1}, kHeadY = {0, -1, 0.0002f}, kHeadZ = {1, 0, 0.0001f};

struct BrutalMario : sms::Mod {
	using sms::Mod::Mod;

	const SmsPartsApi* parts = nullptr; // api->parts (Allebale's games), found by its magic after `models`
	SmsMesh psychoMesh = 0;

	// ---------------------------------------------------------- the music
	// The player's own MP3s in the mod's music folder, played one after another in every level in place of
	// the game's music (Allebale's game: audio->play_music), in their names' order; the last one started is
	// remembered ("track"), so the next game starts with the one after it. The next is decoded on a thread
	// of its own while one plays.
	std::vector<std::string> tracks;
	bool tracksListed = false;
	int playing = -1;      // the track playing (its index), -1 none
	double played = 0;     // how long it has played (ticks' time: it is held still while paused)
	double length = 0;     // how long it is
	// the next one decoded a little each tick (no thread of its own: a thread crashed the game on Windows)
	Mp3Stream* decoder = nullptr;
	std::vector<int16_t> decodingInto;
	int decodingRate = 0;
	bool decoding = false;
	int nextIndex = -1, readyIndex = -1;
	std::vector<int16_t> ready; // the next one, decoded
	int readyRate = 0;
	std::vector<int16_t> current; // the one playing (kept: played again, it only takes a new volume)
	int currentRate = 0, musicVolume = -1;

	double quietTill = 0; // another mod's music plays till then
	bool canPlayMusic() const
	{
		return api().audio && api().audio->size >= offsetof(SmsAudioApi, play_music) + sizeof(void*) && api().audio->play_music;
	}
	void listTracks()
	{
		tracksListed = true;
		const std::string dir = std::string(core().mod_dir(handle())) + "/music";
		std::vector<std::string> names;
#ifdef _WIN32
		_finddata_t f;
		const intptr_t h = _findfirst((dir + "/*.mp3").c_str(), &f);
		if (h != -1) {
			do
				names.push_back(f.name);
			while (_findnext(h, &f) == 0);
			_findclose(h);
		}
#else
		if (DIR* d = opendir(dir.c_str())) {
			while (dirent* e = readdir(d)) {
				const std::string n = e->d_name;
				if (n.size() > 4 && (n.compare(n.size() - 4, 4, ".mp3") == 0 || n.compare(n.size() - 4, 4, ".MP3") == 0))
					names.push_back(n);
			}
			closedir(d);
		}
#endif
		std::sort(names.begin(), names.end());
		for (size_t i = 0; i < names.size(); i++)
			tracks.push_back(dir + "/" + names[i]);
		info("%d MP3s in its music folder", (int)tracks.size());
	}
	void decodeNext(int index)
	{
		if (decoding || tracks.empty())
			return;
		nextIndex = index;
		decodingInto.clear();
		decoder = mp3Open(tracks[index].c_str(), decodingRate);
		if (!decoder) { // could not be read
			std::vector<int16_t>().swap(ready);
			readyRate = 0, readyIndex = index;
			return;
		}
		decoding = true;
	}
	// some more of the next one: a second of it each tick, four while nothing plays yet
	void decodeSome()
	{
		if (!decoding || !decoder)
			return;
		const size_t frames = (size_t)decodingRate * (playing < 0 ? 4 : 1);
		if (mp3Read(decoder, decodingInto, frames))
			return;
		mp3Close(decoder);
		decoder = nullptr;
		ready.swap(decodingInto), readyRate = decodingRate, readyIndex = nextIndex;
		std::vector<int16_t>().swap(decodingInto);
		decoding = false;
	}
	void musicTick(float dt)
	{
		if (core().time() < quietTill) { // a level's own music plays ("brutal-mario.quiet"): none over it, one of these after
			playing = -1;
			return;
		}
		const bool on = config().get_int(handle(), "music", 1) && canPlayMusic();
		if (!on) {
			if (playing >= 0)
				api().audio->play_music(nullptr, 0, 0, 0, 0);
			playing = -1;
			std::vector<int16_t>().swap(current);
			return;
		}
		if (!tracksListed)
			listTracks();
		if (tracks.empty())
			return;
		if (playing >= 0)
			played += dt;
		decodeSome();
		const int volume = config().get_int(handle(), "music_volume", 0);
		if (playing >= 0 && volume != musicVolume && !current.empty()) { // the volume slider moved: the same music, louder or softer
			musicVolume = volume;
			api().audio->play_music(&current[0], (int)(current.size() / 2), currentRate, 0, volume / 100.0f);
		}
		const int n = (int)tracks.size();
		if (playing < 0 && !decoding && readyIndex < 0) // the first: the one after the last played
			decodeNext((config().get_int(handle(), "track", -1) + 1 + n) % n);
		if (playing >= 0 && played < length - 0.05)
			return;
		// the next one, once it is decoded (till then the one playing goes round again)
		if (readyIndex < 0) {
			if (playing >= 0 && played >= length)
				played -= length; // (gone round)
			return;
		}
		if (ready.empty()) { // could not be read: skip it
			warn("could not read %s", tracks[readyIndex].c_str());
			const int after = (readyIndex + 1) % n;
			readyIndex = -1;
			if (after != playing)
				decodeNext(after);
			return;
		}
		if (api().audio->play_music(&ready[0], (int)(ready.size() / 2), readyRate, 0, volume / 100.0f)) {
			playing = readyIndex, played = 0, length = (double)(ready.size() / 2) / readyRate, musicVolume = volume;
			config().set_int(handle(), "track", playing);
			info("music: %s", tracks[playing].substr(tracks[playing].find_last_of('/') + 1).c_str());
		}
		current.swap(ready), currentRate = readyRate;
		std::vector<int16_t>().swap(ready);
		readyIndex = -1;
		decodeNext((playing + 1) % n);
	}
	~BrutalMario()
	{
		mp3Close(decoder);
	}
	// blood on Mario: spots on points of his body (mario_body.h), moving with his joints
	struct Spot {
		int point, tex;
		float size, angle, age;
		uint8_t cr, cg, cb; // its blood's colour
	};
	std::vector<Spot> spots;
	V marioAt = {0, 0, 0};
	bool marioHere = false;
	// enemies bloodied: their tint redder with each hit
	struct Bloodied {
		SmsObject o;
		float k;
	};
	std::vector<Bloodied> bloodied;
	// enemies watched round Mario: where each was and how fast it went, so one thrown into a wall bleeds on it,
	// and one that dies without the game's defeat event (thrown against a wall) still bursts
	struct Watched {
		SmsObject o;
		V at, vel;
		bool fastKnown, fastClear, fastAir; // the last look on (every other tick): the way clear, in the air
		V lastPush;   // how far the faster push moved it last tick
		int undone;   // ticks the game took the push straight back (it puts it where it wants each tick)
		bool noPush;  // such a one: not pushed (it shook); its animations only, faster
		int kind = -1; // which of kinds() (its speed setting), -1 not known yet
		float fastFloor;                    // and the ground there
		float r, h;
		bool burst, seen;
		double hitWall; // when it last hit a wall hard (core time; 0 never)
		V wallAt;       // where
	};
	// an enemy bursting is torn apart: its pose held, its joints (and the parts on them) gone one after another
	// with a spurt and gibs from each, then its body left out of sight, for a while (then put back as it was:
	// a new one may come in its place)
	struct Torn {
		SmsObject o;
		std::vector<std::string> joints;
		size_t next;
		double nextAt, hideAt, until;
		bool hidden, frozen;
		float r;
	};
	std::vector<Torn> torn;

	// Bullet holes (FLUDD Weapons' shots, fludd-weapons.hit): each on the joint of the enemy nearest where the
	// shot reached it, in that joint's frame, so it moves with it; drawn as a dark hole with a bloody rim
	struct Hole {
		SmsObject o;
		std::string joint; // "" on its place alone (no api->parts)
		V at, out;         // in the joint's frame (or from its place)
		float size, turn;
	};
	std::vector<Hole> holes;
	SmsTexture holeTex = 0;

	// Corpses (the Submachine gun's kills, fludd-weapons.corpse): the enemy itself, its behaviour held
	// (actor->set_still) and its pose (freeze_anim), thrown by the shot, rolling and tumbling (set_model_turn),
	// pushed by shots, Mario and bursts, bleeding, then dissolving into a pool and defeated
	struct Corpse {
		SmsObject o;
		V p, vel;
		float r, h, tx, tz, yaw, spin;
		double dies; // when it starts dissolving
		double shotSince, lastShot; // shot without a pause since (a second of it: it bursts)
		double bursts; // when it bursts by itself (the setting's seconds after it was killed)
		bool frozen, resting, grounded; // grounded: on the ground this tick
		// the Rifle's: a bite out of it (actor->set_bite), from its place, unturned; its middle (its joints', what
		// set_model_turn turns it about) from its place; it bleeds from there till `neck`
		bool topless;
		bool gnawed; // only the Submachine gun's little holes so far (topless too)
		V mid;
		std::vector<V> hull; // its outermost places, from its middle (what it lies on, turned any way)
		float low;           // its lowest place now, over its own (its pose may be held in the middle of a hop)
		std::vector<bite::P3> skin; // places on it as it stood, from its place (none: a game without mesh_points)
		bite::Bite hole;
		double neck;
	};
	std::vector<Corpse> corpses;

	// Ghosts: characters (Piantas, Nokis...) shot dead with FLUDD Weapons (fludd-weapons.npc_hit: one Rifle or
	// Bazooka shot, two from the Submachine gun) burst into gore and stay as ghosts: themselves, see-through
	// and pale (actor->set_model_alpha, game->object_set_tint), what they wear left off (it would not be
	// see-through), wisps of glow round them. They go on as they were, so they can still be talked to.
	struct Ghost {
		SmsObject o;
		int hits;
		double lastHit;
		bool dead;
		float phase;
	};
	std::vector<Ghost> ghosts;
	SmsTexture glowTex = 0;
	bool canGhost() const
	{
		return SMS_API_HAS(&api(), actor) && api().actor->size >= offsetof(SmsActorApi, set_model_alpha) + sizeof(void*) &&
		       api().actor->set_model_alpha;
	}
	Ghost* ghostOf(SmsObject o)
	{
		for (size_t i = 0; i < ghosts.size(); i++)
			if (ghosts[i].o == o)
				return &ghosts[i];
		return nullptr;
	}
	void shootCharacter(SmsObject o, V at, V way, int weapon)
	{
		if (!o || !canGhost() || !config().get_int(handle(), "ghosts", 1))
			return;
		Ghost* g = ghostOf(o);
		if (g && g->dead)
			return; // a ghost already: shots go through
		if (!g) {
			ghosts.push_back({o, 0, 0, false, frange(0, 6.28f)});
			g = &ghosts.back();
		}
		const double now = core().time();
		if (now - g->lastHit > 3.0)
			g->hits = 0;
		g->hits++, g->lastHit = now;
		bulletHole(o, at, way);
		{ // it bleeds where hit, in its own colour
			const PaletteScope pal(*this, o);
			spurt(at, add(norm(v(way.x, 0, way.z)), v(0, 0.4f, 0)), 0.5f, (int)(14 * amount()) + 3, 1000, 7);
		}
		const int toKill = weapon == 4 ? 2 : 1; // (FLUDD Weapons' Submachine gun: two)
		if (g->hits < toKill)
			return;
		g->dead = true;
		float r, h;
		sizeOf(o, r, h);
		SmsVec3 p;
		const V where = game().object_position(o, &p) ? of(p) : at;
		burst(where, r, h, false, o); // (its gibs and blood in its own colours)
		dropHoles(o);
		becomeGhost(*g);
		info("a character shot dead: a ghost now");
	}
	void becomeGhost(const Ghost& g)
	{
		api().actor->set_model_alpha(g.o, 0.35f);
		if (game().size >= offsetof(SmsGameApi, object_set_tint) + sizeof(void*) && game().object_set_tint)
			game().object_set_tint(g.o, 0xD8ECFFB0u); // pale, a little blue
		if (partsHas(offsetof(SmsPartsApi, hide_worn)) && parts->hide_worn)
			for (int k = 0; k < 12; k++)
				parts->hide_worn(g.o, k, 1);
	}
	bool canCorpse() const
	{
		return SMS_API_HAS(&api(), actor) && api().actor->size >= offsetof(SmsActorApi, set_model_turn) + sizeof(void*) &&
		       api().actor->set_still && api().actor->set_model_turn && api().actor->set_position;
	}
	std::vector<Watched> watched;

	std::vector<Drop> drops;
	std::vector<Stain> stains;
	std::vector<Gib> gibs;
	GibShape shapes[SHAPE_COUNT];
	SmsTexture splatTex[kTexCount] = {0, 0, 0, 0, 0, 0};
	SmsTexture dropTex = 0;
	SmsTexture paintTex = 0; // a soft round of paint-thick blood (the soaked layer on Mario)
	bool marioHidden = false;
	uint32_t tick = 0;
	int marioHealth = 8; // (with the most health held: the warning beep only at 1)
	// more enemies: once a stage, a moment after it loads, each of its small enemies may get a copy beside it
	// (actor->copy, Allebale's game)
	int doublingIn = -1; // ticks till then (-1 done)
	uint32_t gunsEvent = 0; // said each tick while "guns" is on: FLUDD Weapons then fires bullets and rockets
	uint32_t burstsEvent = 0; // a corpse bursts now (its coins come with it)
	uint32_t hereEvent = 0; // said each tick: FLUDD Weapons' Rifle and Bazooka then defeat in one hit, with gun sounds
	// the bursts' sounds (mod/sounds/gib1..3.raw: 16-bit mono at 32000 a second, audio->play_clip), one at random
	std::vector<int16_t> gibClips[3];
	void loadGibClips()
	{
		for (int i = 0; i < 3; i++) {
			char name[32];
			snprintf(name, sizeof name, "/sounds/gib%d.raw", i + 1);
			if (FILE* f = fopen((std::string(core().mod_dir(handle())) + name).c_str(), "rb")) {
				fseek(f, 0, SEEK_END);
				const long n = ftell(f);
				fseek(f, 0, SEEK_SET);
				gibClips[i].resize((size_t)(n > 0 ? n / 2 : 0));
				if (!gibClips[i].empty() && fread(&gibClips[i][0], 2, gibClips[i].size(), f) != gibClips[i].size())
					gibClips[i].clear();
				fclose(f);
			}
		}
	}
	double lastGibSound = -1;
	// a sound of the mod's folder (16-bit mono at 32000 a second)
	bool readRaw(const char* name, std::vector<int16_t>& pcm)
	{
		FILE* f = fopen((std::string(core().mod_dir(handle())) + "/" + name).c_str(), "rb");
		if (!f)
			return false;
		fseek(f, 0, SEEK_END);
		const long n = ftell(f);
		fseek(f, 0, SEEK_SET);
		pcm.resize((size_t)(n > 0 ? n / 2 : 0));
		const bool ok = !pcm.empty() && fread(&pcm[0], 2, pcm.size(), f) == pcm.size();
		fclose(f);
		return ok;
	}
	void playPcm(const std::vector<int16_t>& pcm, float vol)
	{
		if (pcm.empty() || !api().audio || api().audio->size < offsetof(SmsAudioApi, play_clip) + sizeof(void*) || !api().audio->play_clip)
			return;
		api().audio->play_clip(&pcm[0], (int)pcm.size(), 32000, vol * config().get_int(handle(), "sound_volume", 40) / 100.0f);
	}
	void gibSound()
	{
		if (!api().audio || api().audio->size < offsetof(SmsAudioApi, play_clip) + sizeof(void*) || !api().audio->play_clip)
			return;
		if (core().time() - lastGibSound < 0.12) // several at once: one sound
			return;
		lastGibSound = core().time();
		const std::vector<int16_t>& c = gibClips[(int)(frand() * 3) % 3];
		if (!c.empty())
			api().audio->play_clip(&c[0], (int)c.size(), 32000, config().get_int(handle(), "sound_volume", 40) / 100.0f);
	}
	struct Recent { // an enemy that bled lately (water's hits come many a second)
		SmsObject o;
		double at;
	};
	std::vector<Recent> recent;

	bool drawable() const
	{
		return SMS_API_HAS(&api(), models) && SMS_API_HAS(api().models, draw_triangles) && SMS_API_HAS(api().models, draw_textured) &&
		       SMS_API_HAS(api().models, texture_create);
	}
	float amount() const
	{
		const int a = config().get_int(handle(), "blood", 2);
		return a <= 0 ? 0.4f : a == 1 ? 1.0f : a == 2 ? 2.0f : rolled;
	}
	// "Random": each hit, burst and hurt rolls Some, Lots or Brutal (roll() at its start)
	float rolled = 1.0f;
	void roll()
	{
		const float t = frand();
		rolled = t < 0.333f ? 0.4f : t < 0.667f ? 1.0f : 2.0f;
	}
	float drawDistance() const
	{
		const int d = config().get_int(handle(), "draw_distance", 1);
		return d <= 0 ? 3000.0f : d == 1 ? 6000.0f : d == 2 ? 10000.0f : d == 3 ? 20000.0f : 1e9f;
	}
	float stainLife() const
	{
		const int s = config().get_int(handle(), "stains_stay", 1);
		return s <= 0 ? 30.0f : s == 1 ? 60.0f : s == 2 ? 180.0f : 1e9f;
	}

	// ---------------------------------------------------------- pictures

	// A splat: a blob with a ragged edge, drops thrown out round it and short streaks; a pool: a
	// rounder blob with a soft rim. White, its alpha the shape (the corners colour it).
	void makeTextures()
	{
		std::vector<uint8_t> px(kTexSize * kTexSize * 4);
		for (int k = 0; k <= kSplats; k++) {
			const bool pool = k == kSplats;
			uint32_t keep = gSeed;
			gSeed = 0x1234567u + 7919u * k;
			// the edge's wobble: a few waves round the middle
			float amp[6], ph[6];
			for (int i = 0; i < 6; i++)
				amp[i] = (pool ? 0.025f : 0.06f) / (1 + i * 0.6f) * frange(0.5f, 1.0f), ph[i] = frange(0, 2 * kPi);
			struct Blob {
				float x, y, r;
			};
			std::vector<Blob> blobs;
			if (!pool) {
				const int n = 8 + (int)(frand() * 8);
				for (int i = 0; i < n; i++) {
					const float a = frange(0, 2 * kPi), d = frange(0.3f, 0.46f), r = frange(0.012f, 0.04f);
					blobs.push_back({0.5f + cosf(a) * d, 0.5f + sinf(a) * d, r});
					// a streak toward the middle
					for (int j = 1; j < 5; j++)
						blobs.push_back({0.5f + cosf(a) * (d - j * 0.025f), 0.5f + sinf(a) * (d - j * 0.025f), r * (0.5f + 0.1f * j)});
				}
			}
			const float base = pool ? 0.42f : 0.3f;
			for (int y = 0; y < kTexSize; y++)
				for (int x = 0; x < kTexSize; x++) {
					const float u = (x + 0.5f) / kTexSize, w = (y + 0.5f) / kTexSize;
					const float dx = u - 0.5f, dy = w - 0.5f, d = sqrtf(dx * dx + dy * dy), a = atan2f(dy, dx);
					float r = base;
					for (int i = 0; i < 6; i++)
						r += amp[i] * sinf(a * (i + 2) + ph[i]);
					float alpha = fminf(1.0f, fmaxf(0.0f, (r - d) * kTexSize * 0.7f));
					for (size_t b = 0; b < blobs.size(); b++) {
						const float bx = u - blobs[b].x, by = w - blobs[b].y;
						alpha = fmaxf(alpha, fminf(1.0f, fmaxf(0.0f, (blobs[b].r - sqrtf(bx * bx + by * by)) * kTexSize * 0.8f)));
					}
					// darker where it is thick (the middle), a little lighter at the rim
					const float shade = pool ? 0.72f + 0.28f * fminf(1.0f, d / base) : 0.8f + 0.2f * frand();
					uint8_t* o = &px[(y * kTexSize + x) * 4];
					o[0] = o[1] = o[2] = (uint8_t)(255 * shade);
					o[3] = (uint8_t)(255 * alpha);
				}
			splatTex[k] = api().models->texture_create(handle(), &px[0], kTexSize, kTexSize);
			gSeed = keep;
		}
		{ // a footprint: a shoe's sole (the toe toward +u) and its heel, mottled
			uint32_t keep = gSeed;
			gSeed = 0xF007u;
			for (int y = 0; y < kTexSize; y++)
				for (int x = 0; x < kTexSize; x++) {
					const float u = (x + 0.5f) / kTexSize, w = (y + 0.5f) / kTexSize;
					// the sole: an egg from u 0.42 to 0.95, wider at the toe; the heel: a round at 0.2
					const float su = (u - 0.68f) / 0.27f, sw = (w - 0.5f) / (0.17f + 0.05f * su);
					const float hu = (u - 0.2f) / 0.13f, hw = (w - 0.5f) / 0.15f;
					const float ds = sqrtf(su * su + sw * sw), dh = sqrtf(hu * hu + hw * hw);
					float a = fmaxf(fminf(1.0f, (1.0f - ds) * 6.0f), fminf(1.0f, (1.0f - dh) * 6.0f));
					a = fmaxf(0.0f, a) * (0.7f + 0.3f * frand()); // patchy: not a full print
					uint8_t* o = &px[(y * kTexSize + x) * 4];
					o[0] = o[1] = o[2] = (uint8_t)(255 * (0.85f + 0.15f * frand()));
					o[3] = (uint8_t)(255 * a);
				}
			splatTex[kFoot] = api().models->texture_create(handle(), &px[0], kTexSize, kTexSize);
			gSeed = keep;
		}
		// a drop: round, its rim soft, a highlight off the middle
		const int ds = 16;
		std::vector<uint8_t> dp(ds * ds * 4);
		for (int y = 0; y < ds; y++)
			for (int x = 0; x < ds; x++) {
				const float dx = (x + 0.5f) / ds - 0.5f, dy = (y + 0.5f) / ds - 0.5f, d = sqrtf(dx * dx + dy * dy);
				const float hx = dx + 0.15f, hy = dy + 0.15f;
				uint8_t* o = &dp[(y * ds + x) * 4];
				const float shine = fmaxf(0.0f, 1.0f - sqrtf(hx * hx + hy * hy) * 8);
				o[0] = o[1] = o[2] = (uint8_t)fminf(255.0f, 200 + 255 * shine);
				o[3] = (uint8_t)(255 * fminf(1.0f, fmaxf(0.0f, (0.47f - d) * ds * 1.2f)));
			}
		dropTex = api().models->texture_create(handle(), &dp[0], ds, ds);
		{ // paint: a soft round, solid in the middle, its edge feathered so the rounds run together
			const int ps = 32;
			std::vector<uint8_t> pp(ps * ps * 4);
			for (int y = 0; y < ps; y++)
				for (int x = 0; x < ps; x++) {
					const float dx = (x + 0.5f) / ps - 0.5f, dy = (y + 0.5f) / ps - 0.5f, d = sqrtf(dx * dx + dy * dy) * 2;
					const float a = d >= 1 ? 0.0f : d < 0.45f ? 1.0f : 1.0f - (d - 0.45f) / 0.55f;
					uint8_t* o = &pp[(y * ps + x) * 4];
					o[0] = o[1] = o[2] = 255;
					o[3] = (uint8_t)(255 * a * a * (3 - 2 * a));
				}
			paintTex = api().models->texture_create(handle(), &pp[0], ps, ps);
		}
		// a bullet hole: black in the middle, dark red round it, a ragged bloody rim fading out
		const int hs = 32;
		std::vector<uint8_t> hp(hs * hs * 4);
		for (int y = 0; y < hs; y++)
			for (int x = 0; x < hs; x++) {
				const float dx = (x + 0.5f) / hs - 0.5f, dy = (y + 0.5f) / hs - 0.5f, d = sqrtf(dx * dx + dy * dy) * 2;
				const float a = atan2f(dy, dx), rag = 0.85f + 0.12f * sinf(a * 7.0f) + 0.06f * sinf(a * 13.0f + 1.0f);
				uint8_t* o = &hp[(y * hs + x) * 4];
				if (d < 0.32f)
					o[0] = 10, o[1] = 2, o[2] = 2, o[3] = 255;
				else if (d < 0.5f)
					o[0] = 70, o[1] = 6, o[2] = 8, o[3] = 255;
				else {
					o[0] = 140, o[1] = 10, o[2] = 14;
					o[3] = (uint8_t)(255 * fmaxf(0.0f, fminf(1.0f, (rag - d) * 6)));
				}
			}
		holeTex = api().models->texture_create(handle(), &hp[0], hs, hs);
		// a ghost's wisp: a soft round glow
		std::vector<uint8_t> gp(hs * hs * 4);
		for (int y = 0; y < hs; y++)
			for (int x = 0; x < hs; x++) {
				const float dx = (x + 0.5f) / hs - 0.5f, dy = (y + 0.5f) / hs - 0.5f, d = sqrtf(dx * dx + dy * dy) * 2;
				const float t = fmaxf(0.0f, 1 - d);
				uint8_t* o = &gp[(y * hs + x) * 4];
				o[0] = o[1] = o[2] = 255;
				o[3] = (uint8_t)(255 * t * t);
			}
		glowTex = api().models->texture_create(handle(), &gp[0], hs, hs);
	}

	// ---------------------------------------------------------- gib models

	// A lump: an octahedron cut finer once, its corners pushed in and out, stretched; coloured by
	// `pick` (each face its own shade of it).
	// A lump: an octahedron cut finer twice (128 faces), its corners pushed in and out a little (smoothly: each
	// point's push the same for every face sharing it), stretched; shaded smooth (each corner's way out from
	// the lump's own), its colour picked by `pick` in patches.
	void lump(GibShape& s, V stretch, float rough, void (*pick)(float t, uint8_t* c), int levels = 2)
	{
		V oct[6] = {v(1, 0, 0), v(-1, 0, 0), v(0, 1, 0), v(0, -1, 0), v(0, 0, 1), v(0, 0, -1)};
		const int faces[8][3] = {{0, 2, 4}, {2, 1, 4}, {1, 3, 4}, {3, 0, 4}, {2, 0, 5}, {1, 2, 5}, {3, 1, 5}, {0, 3, 5}};
		// a soft bumpiness: a few waves over the sphere, so neighbouring points are pushed alike
		V wd[4];
		float wp[4], wa[4];
		for (int i = 0; i < 4; i++)
			wd[i] = randDir(), wp[i] = frange(0, 2 * kPi), wa[i] = rough * frange(0.3f, 0.6f);
		auto push = [&](V d) {
			float k = 1;
			for (int i = 0; i < 4; i++)
				k += wa[i] * sinf(dot(d, wd[i]) * 3.5f + wp[i]);
			return k;
		};
		auto at = [&](V d) {
			d = norm(d);
			const float k = push(d);
			return v(d.x * k * stretch.x, d.y * k * stretch.y, d.z * k * stretch.z);
		};
		auto out = [&](V d) { // the way out of the stretched, pushed surface (near enough: the ellipsoid's)
			d = norm(d);
			return norm(v(d.x / stretch.x, d.y / stretch.y, d.z / stretch.z));
		};
		// colour patches: by direction, so a patch spans neighbouring faces
		V pd[5];
		float pt[5];
		for (int i = 0; i < 5; i++)
			pd[i] = randDir(), pt[i] = frand();
		std::vector<V> tri;
		for (int f = 0; f < 8; f++) {
			tri.push_back(oct[faces[f][0]]), tri.push_back(oct[faces[f][1]]), tri.push_back(oct[faces[f][2]]);
		}
		for (int level = 0; level < levels; level++) {
			std::vector<V> next;
			for (size_t i = 0; i < tri.size(); i += 3) {
				const V a = norm(tri[i]), b = norm(tri[i + 1]), c = norm(tri[i + 2]);
				const V ab = norm(add(a, b)), bc = norm(add(b, c)), ca = norm(add(c, a));
				const V q[12] = {a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca};
				next.insert(next.end(), q, q + 12);
			}
			tri.swap(next);
		}
		for (size_t i = 0; i < tri.size(); i += 3) {
			Tri t;
			t.a = at(tri[i]), t.b = at(tri[i + 1]), t.c = at(tri[i + 2]);
			t.na = out(tri[i]), t.nb = out(tri[i + 1]), t.nc = out(tri[i + 2]);
			const V mid = norm(add(add(tri[i], tri[i + 1]), tri[i + 2]));
			int best = 0;
			for (int k = 1; k < 5; k++)
				if (dot(mid, pd[k]) > dot(mid, pd[best]))
					best = k;
			uint8_t col[3];
			pick(fminf(0.999f, pt[best] * 0.85f + 0.15f * frand()), col);
			t.r = col[0], t.g = col[1], t.b2 = col[2];
			s.tris.push_back(t);
		}
	}
	static void flesh(float t, uint8_t* c)
	{
		if (t < 0.25f) // dark, clotted
			c[0] = 90, c[1] = 6, c[2] = 8;
		else if (t < 0.7f) // raw red
			c[0] = (uint8_t)(150 + 40 * t), c[1] = 18, c[2] = 20;
		else // pink meat, a little fat
			c[0] = 200, c[1] = (uint8_t)(80 + 60 * (t - 0.7f)), c[2] = 80;
	}
	static void gut(float t, uint8_t* c) { c[0] = (uint8_t)(190 + 30 * t), c[1] = (uint8_t)(110 + 30 * t), c[2] = (uint8_t)(115 + 25 * t); }
	static void organ(float t, uint8_t* c) { c[0] = (uint8_t)(105 + 40 * t), c[1] = (uint8_t)(18 + 10 * t), c[2] = (uint8_t)(38 + 15 * t); }
	static void tooth(float t, uint8_t* c) { c[0] = (uint8_t)(235 + 15 * t), c[1] = (uint8_t)(225 + 15 * t), c[2] = (uint8_t)(190 + 20 * t); }
	static void bone(float t, uint8_t* c) { c[0] = (uint8_t)(220 + 20 * t), c[1] = (uint8_t)(210 + 20 * t), c[2] = (uint8_t)(180 + 20 * t); }
	static void blood(float t, uint8_t* c) { c[0] = (uint8_t)(110 + 40 * t), c[1] = 4, c[2] = 6; }
	static void eyeWhite(float t, uint8_t* c) { c[0] = (uint8_t)(235 + 15 * t), c[1] = (uint8_t)(230 + 15 * t), c[2] = (uint8_t)(225 + 15 * t); }
	static void blueCloth(float t, uint8_t* c) { c[0] = (uint8_t)(30 + 20 * t), c[1] = (uint8_t)(45 + 20 * t), c[2] = (uint8_t)(170 + 40 * t); }
	static void redCloth(float t, uint8_t* c) { c[0] = (uint8_t)(200 + 40 * t), c[1] = 20, c[2] = 25; }

	// put another shape's triangles in, moved and scaled
	static void merge(GibShape& into, const GibShape& from, V at, float scale)
	{
		for (size_t i = 0; i < from.tris.size(); i++) {
			Tri t = from.tris[i];
			t.a = add(mul(t.a, scale), at), t.b = add(mul(t.b, scale), at), t.c = add(mul(t.c, scale), at);
			into.tris.push_back(t);
		}
	}

	void makeShapes()
	{
		const uint32_t keep = gSeed;
		gSeed = 0xC0FFEEu;
		lump(shapes[SHAPE_FLESH0], v(1.0f, 0.8f, 0.9f), 0.35f, flesh);
		lump(shapes[SHAPE_FLESH1], v(1.3f, 0.6f, 0.8f), 0.4f, flesh);
		lump(shapes[SHAPE_FLESH2], v(0.9f, 0.9f, 1.1f), 0.3f, flesh);
		{ // a bone: long and pale, a knob at each end with flesh on it
			lump(shapes[SHAPE_BONE], v(1.6f, 0.28f, 0.28f), 0.08f, bone);
			GibShape knob, meat;
			lump(knob, v(0.45f, 0.45f, 0.45f), 0.1f, bone);
			lump(meat, v(0.5f, 0.4f, 0.4f), 0.35f, flesh);
			merge(shapes[SHAPE_BONE], knob, v(1.5f, 0, 0), 1);
			merge(shapes[SHAPE_BONE], knob, v(-1.5f, 0.05f, 0), 1);
			merge(shapes[SHAPE_BONE], meat, v(-1.3f, 0.1f, 0.05f), 1);
		}
		lump(shapes[SHAPE_BIT], v(0.6f, 0.4f, 0.5f), 0.5f, blood);
		{ // an eye: white, a dark pupil on its front, a red string behind
			lump(shapes[SHAPE_EYE], v(0.7f, 0.7f, 0.7f), 0.03f, eyeWhite);
			GibShape pupil, string;
			lump(pupil, v(0.3f, 0.3f, 0.12f), 0.02f, [](float, uint8_t* c) { c[0] = 15, c[1] = 10, c[2] = 10; });
			lump(string, v(0.25f, 0.18f, 0.6f), 0.3f, blood);
			merge(shapes[SHAPE_EYE], pupil, v(0, 0, 0.66f), 1);
			merge(shapes[SHAPE_EYE], string, v(0, 0, -0.8f), 1);
		}
		lump(shapes[SHAPE_BLUE], v(1.1f, 0.25f, 0.9f), 0.25f, blueCloth); // scraps of Mario's overalls and shirt
		lump(shapes[SHAPE_RED], v(1.0f, 0.25f, 1.0f), 0.25f, redCloth);
		{ // guts: a string of sausages along a wiggle, pink-grey, a bloody end
			GibShape bit;
			lump(bit, v(0.42f, 0.3f, 0.3f), 0.15f, gut, 1);
			for (int i = 0; i < 7; i++) {
				const float t = i / 6.0f;
				merge(shapes[SHAPE_GUTS], bit, v(-1.6f + 3.2f * t, 0.35f * sinf(t * 7.0f), 0.3f * cosf(t * 5.0f)), 1.0f - 0.15f * fabsf(t - 0.5f));
			}
			GibShape end;
			lump(end, v(0.35f, 0.35f, 0.35f), 0.4f, blood, 1);
			merge(shapes[SHAPE_GUTS], end, v(1.75f, 0.2f, 0.1f), 1);
		}
		{ // ribs: three curved bones side by side, meat between
			GibShape bit, meat;
			lump(bit, v(0.2f, 0.13f, 0.13f), 0.05f, bone, 1);
			lump(meat, v(0.5f, 0.2f, 0.9f), 0.35f, flesh, 1);
			for (int r = 0; r < 3; r++)
				for (int i = 0; i < 6; i++) {
					const float a = -1.0f + 2.0f * i / 5.0f;
					merge(shapes[SHAPE_RIBS], bit, v(sinf(a) * 1.4f, cosf(a) * 0.9f - 0.7f, -0.6f + 0.6f * r), 1);
				}
			merge(shapes[SHAPE_RIBS], meat, v(0, -0.2f, 0), 1);
		}
		{ // a jaw: a half ring of bone with teeth along it
			GibShape bit, t;
			lump(bit, v(0.28f, 0.2f, 0.2f), 0.05f, bone, 1);
			lump(t, v(0.11f, 0.17f, 0.11f), 0.05f, tooth, 1);
			for (int i = 0; i < 7; i++) {
				const float a = -1.4f + 2.8f * i / 6.0f;
				merge(shapes[SHAPE_JAW], bit, v(sinf(a) * 1.0f, 0, cosf(a) * 1.0f), 1);
				merge(shapes[SHAPE_JAW], t, v(sinf(a) * 0.95f, 0.28f, cosf(a) * 0.95f), 1);
			}
			GibShape meat;
			lump(meat, v(0.4f, 0.3f, 0.3f), 0.4f, flesh, 1);
			merge(shapes[SHAPE_JAW], meat, v(1.05f, -0.1f, -0.3f), 1);
		}
		{ // a lump of meat with a broken bone sticking out
			lump(shapes[SHAPE_MEATBONE], v(1.0f, 0.75f, 0.85f), 0.35f, flesh);
			GibShape b, end;
			lump(b, v(0.95f, 0.17f, 0.17f), 0.05f, bone, 1);
			lump(end, v(0.2f, 0.24f, 0.2f), 0.5f, bone, 1);
			merge(shapes[SHAPE_MEATBONE], b, v(1.3f, 0.2f, 0), 1);
			merge(shapes[SHAPE_MEATBONE], end, v(2.2f, 0.25f, 0), 1);
		}
		{ // a piece of skull: a pale curved plate, raw underneath
			lump(shapes[SHAPE_SKULL], v(1.0f, 0.35f, 0.85f), 0.1f, bone);
			GibShape under;
			lump(under, v(0.85f, 0.25f, 0.7f), 0.3f, blood, 1);
			merge(shapes[SHAPE_SKULL], under, v(0, -0.15f, 0), 1);
		}
		lump(shapes[SHAPE_ORGAN], v(1.0f, 0.6f, 0.75f), 0.18f, organ); // a liver or a kidney: dark and smooth
		{ // a piece of spine: vertebrae in a row, each with knobs to the sides
			GibShape vb, knob;
			lump(vb, v(0.3f, 0.3f, 0.3f), 0.08f, bone, 1);
			lump(knob, v(0.28f, 0.1f, 0.1f), 0.05f, bone, 1);
			for (int i = 0; i < 5; i++) {
				const float x = -1.2f + 0.6f * i;
				merge(shapes[SHAPE_SPINE], vb, v(x, 0.05f * sinf(i * 1.3f), 0), 1);
				merge(shapes[SHAPE_SPINE], knob, v(x, 0, 0.35f), 1);
				merge(shapes[SHAPE_SPINE], knob, v(x, 0, -0.35f), 1);
			}
		}
		gSeed = keep;
	}

	// ---------------------------------------------------------- the ground

	bool groundAt(V p, float& floor, bool* water = nullptr)
	{
		SmsGround g;
		memset(&g, 0, sizeof g);
		g.size = sizeof g;
		SmsVec3 q = to3(add(p, v(0, 40, 0)));
		if (!game().ground || !game().ground(&q, &g))
			return false;
		floor = g.floor;
		if (water)
			*water = g.water != 0 || (g.has_water && g.water_y > g.floor + 1);
		return floor > -1e8f;
	}

	// the ground's slant at p (from the heights round it): its way out
	// Mario quicker on his feet and further in his jumps ("mario_speed", "jump_range", percent): the game's own motion
	// goes on, and he is moved the rest of the way here, kept out of walls. In the air only after a jump of his
	// (not a fall off an edge, nor thrown by a hit); his velocity is units a thirtieth of a second
	bool jumpedOff = false;
	void mobility(const SmsPlayer& m, float dt)
	{
		const bool airborne = (m.status & 0x800) != 0 && !m.in_water;
		if (!airborne)
			jumpedOff = false;
		const bool walks  = m.status == 0x04000440;
		const bool jumps  = airborne && jumpedOff && !(m.status & 0x20000); // (0x20000: hurt)
		int percent = walks ? config().get_int(handle(), "mario_speed", 100) : jumps ? config().get_int(handle(), "jump_range", 100) : 100;
		percent = percent < 90 ? 90 : percent > 130 ? 130 : percent; // (one saved when the settings went further)
		if (percent == 100 || !player().set_position)
			return;
		const float k = (percent - 100) / 100.0f * 30.0f * dt;
		V go          = v(m.velocity.x * k, 0, m.velocity.z * k);
		const float l = len(go);
		if (l < 0.01f || l > 400)
			return;
		const int steps = 1 + (int)(l / 20.0f); // little steps, so no wall is passed through
		go              = mul(go, 1.0f / steps);
		V p             = of(m.position);
		const bool keep = SMS_API_HAS(&game(), out_of_walls) && game().out_of_walls;
		for (int i = 0; i < steps; i++) {
			V to = add(p, go);
			bool wall = false;
			for (int j = 0; j < 2 && keep; j++) { // at his knees and his chest
				const float up = j ? 120.0f : 60.0f;
				SmsVec3 at = {to.x, to.y + up, to.z}, out = at;
				if (game().out_of_walls(&at, 50.0f, &out, nullptr))
					to.x = out.x, to.z = out.z, wall = true;
			}
			SmsGround g = SmsGround();
			g.size      = sizeof g;
			const SmsVec3 q = {to.x, to.y, to.z};
			if (!game().ground || !game().ground(&q, &g) || g.floor > to.y + 60.0f || (!walks && g.roof > to.y && g.roof < to.y + 160.0f))
				break; // off the stage, or into the ground or a roof
			if (walks && fabsf(g.floor - to.y) <= 60.0f)
				to.y = g.floor; // up and down slopes with the ground
			p = to;
			if (wall)
				break;
		}
		const SmsVec3 end = {p.x, p.y, p.z};
		player().set_position(&end);
	}
	V groundNormal(V p, float r)
	{
		float h0, hx, hz;
		if (!groundAt(p, h0) || !groundAt(add(p, v(r, 0, 0)), hx) || !groundAt(add(p, v(0, 0, r)), hz))
			return v(0, 1, 0);
		if (fabsf(hx - h0) > r * 1.5f || fabsf(hz - h0) > r * 1.5f) // an edge between: take it flat
			return v(0, 1, 0);
		return norm(cross(v(0, hz - h0, r), v(r, hx - h0, 0)));
	}

	// ---------------------------------------------------------- making blood

	// a new splat that would lie wholly on a stain as fresh, of its colour (blood on blood): nothing more to see. That
	// stain then stays as long as the new one would have
	int hiddenStains = 0;
	bool hidden(V p, V n, float size, int tex)
	{
		if (tex == kFoot || stains.size() < 2 || !config().get_int(handle(), "skip_hidden", 1))
			return false;
		const V way = norm(n);
		for (size_t i = stains.size(); i-- > 0;) { // (the newest last)
			Stain& s       = stains[i];
			const float dx = p.x - s.p.x, dz = p.z - s.p.z, half = s.size * 0.33f;
			if (dx > half || dx < -half || dz > half || dz < -half)
				continue;
			if (s.age > 5.0f)
				break; // (dried a little: darker, a fresh one shows on it)
			if (s.tex == kFoot || s.size <= size || s.alpha < 0.8f || dot(s.n, way) < 0.97f)
				continue;
			if (abs(s.cr - bloodNow[0]) > 14 || abs(s.cg - bloodNow[1]) > 14 || abs(s.cb - bloodNow[2]) > 14)
				continue;
			const V d       = sub(p, s.p);
			const float off = dot(d, s.n);
			if (fabsf(off) > 6.0f)
				continue;
			const float grown = s.grow > 0 ? fminf(1.0f, sqrtf(s.age / s.grow)) : 1.0f;
			const float solid = s.size * 0.5f * (0.35f + 0.65f * grown) * (s.tex == kSplats ? 0.64f : 0.3f); // (no ragged edge)
			const float room  = solid - size * 0.5f * (tex == kSplats ? 0.94f : 1.0f);
			if (room <= 0 || dot(d, d) - off * off > room * room)
				continue;
			if (s.life < 1e8f)
				s.life = fmaxf(s.life, s.age + stainLife());
			hiddenStains++;
			return true;
		}
		return false;
	}
	void stain(V p, V n, float size, int tex, float grow)
	{
		if (noGore)
			return;
		if (hidden(p, n, size, tex))
			return;
		while (!stains.empty() && stains.size() >= maxStains()) { // the oldest small splat goes (pools stay longer)
			size_t old = 0;
			for (size_t i = 0; i < stains.size(); i++)
				if (stains[i].tex != kSplats && stains[i].size < 150) {
					old = i;
					break;
				}
			stains.erase(stains.begin() + old);
		}
		Stain s;
		s.n = norm(n);
		s.floor = s.n.y > 0.6f, s.ground = p.y, s.cached = false;
		if (s.floor) { // on FLUDD Weapons' goop there: on its top
			float top;
			if (goopTop(p, top) && top > p.y)
				p.y = top;
		}
		s.p = add(p, mul(s.n, 0.8f + 0.02f * (float)(stains.size() % 40))); // a little off it (the newest on top)
		V t = cross(s.n, fabsf(s.n.y) < 0.9f ? v(0, 1, 0) : v(1, 0, 0));
		const float a = frange(0, 2 * kPi);
		const V b = cross(s.n, norm(t));
		s.t = norm(add(mul(norm(t), cosf(a)), mul(b, sinf(a))));
		s.size = size, s.grow = grow, s.age = 0, s.life = stainLife(), s.tex = tex;
		s.alpha = frange(0.82f, 0.95f);
		s.cr = bloodNow[0], s.cg = bloodNow[1], s.cb = bloodNow[2];
		stains.push_back(s);
	}

	// FLUDD Weapons' goop: its top's height over a place there (fludd-weapons.goop_top), for blood and gibs to
	// lie on it rather than under it
	uint32_t goopTopEvent = 0;
	bool goopTop(V at, float& top)
	{
		if (!goopTopEvent)
			return false;
		struct Top {
			SmsVec3 at;
			float top;
			int found;
		} q;
		q.at = to3(at), q.top = 0, q.found = 0;
		core().emit(handle(), goopTopEvent, &q, sizeof q);
		if (!q.found)
			return false;
		top = q.top;
		return true;
	}
	// goop comes and goes: a few of the blood stains and resting gibs each tick lie again on its top (or
	// back on the ground)
	size_t goopSweep = 0;
	void onGoop()
	{
		if (!goopTopEvent)
			return;
		const size_t n = stains.size() + gibs.size();
		for (int k = 0; k < 8 && n; k++) {
			const size_t i = goopSweep++ % n;
			if (i < stains.size()) {
				Stain& st = stains[i];
				if (!st.floor)
					continue;
				float top, want = st.ground;
				if (goopTop(v(st.p.x, st.ground, st.p.z), top) && top > want)
					want = top;
				st.p.y = want + st.n.y * (0.8f + 0.02f * (float)(i % 40));
			} else {
				Gib& g = gibs[i - stains.size()];
				if (!g.resting || g.floor < -1e8f)
					continue;
				float top, want = g.ground;
				if (goopTop(v(g.p.x, g.ground, g.p.z), top) && top > want)
					want = top;
				if (fabsf(g.p.y - (want + g.size * 0.6f)) > 0.01f)
					g.placed = false;
				g.floor = want, g.p.y = want + g.size * 0.6f;
			}
		}
	}

	// the blood and gib limits, by the setting (percent of kMax*)
	float limitScale = 1.0f;
	size_t maxDrops() const { return (size_t)(kMaxDrops * limitScale); }
	size_t maxStains() const { return (size_t)(kMaxStains * limitScale); }
	size_t maxGibs() const { return (size_t)(kMaxGibs * limitScale); }

	void drop(V p, V vel, float size)
	{
		if (noGore)
			return;
		if (drops.size() >= maxDrops()) // the oldest go: new blood always shows
			drops.erase(drops.begin(), drops.begin() + std::min(drops.size(), drops.size() - maxDrops() + maxDrops() / 10 + 1));
		Drop d;
		d.p = p, d.vel = vel, d.size = size, d.life = 4.0f;
		d.cr = bloodNow[0], d.cg = bloodNow[1], d.cb = bloodNow[2];
		d.from = p, d.clear = 0, d.lands = -1, d.sinks = false, d.wait = (int)(drops.size() % 3), d.offMario = false;
		drops.push_back(d);
	}

	// a spurt: `n` drops from p, along `dir` (spread by `cone`, 1 any way), at `speed` or so
	void spurt(V p, V dir, float cone, int n, float speed, float size)
	{
		for (int i = 0; i < n; i++) {
			const V d = norm(add(mul(norm(dir), 1 - cone), mul(randDir(), cone)));
			drop(p, mul(d, speed * frange(0.35f, 1.15f)), size * frange(0.5f, 1.4f));
		}
	}

	void gib(V p, V vel, float size, int shape)
	{
		if (noGore)
			return;
		while (!gibs.empty() && gibs.size() >= maxGibs())
			gibs.erase(gibs.begin());
		Gib g;
		g.p = p, g.vel = vel, g.axis = randDir(), g.angle = frange(0, 2 * kPi), g.spin = frange(-14, 14);
		g.size = size, g.life = stainLife() < 1e8f ? fmaxf(20.0f, stainLife()) : 1e9f, g.trail = 0;
		g.shape = shape, g.resting = false, g.pooled = false, g.floor = -1e9f; g.ground = -1e9f; g.placed = false, g.group = -1, g.groupMade = 0, g.stillSince = 0;
		g.palette = palettePick && !palettePick->empty() && shape != SHAPE_EYE && shape != SHAPE_BLUE && shape != SHAPE_RED
		                ? (*palettePick)[(size_t)(frand() * palettePick->size()) % palettePick->size()]
		                : gibPalette;
		g.stuck = false, g.stuckFor = 0, g.stuckN = V(), g.slid = 0, g.streak = 0;
		g.cr = bloodNow[0], g.cg = bloodNow[1], g.cb = bloodNow[2];
		g.stretch = v(frange(0.75f, 1.3f), frange(0.75f, 1.3f), frange(0.75f, 1.3f)), g.tint = frange(0.78f, 1.12f);
		gibs.push_back(g);
	}

	// how big an actor is (its hit size), else a small enemy's
	void sizeOf(SmsObject o, float& radius, float& height)
	{
		radius = 60, height = 100;
		if (o && SMS_API_HAS(&api(), actor) && api().actor->hit_size) {
			float r = 0, h = 0;
			if (api().actor->hit_size(o, &r, &h) && r > 1) {
				radius = fminf(r, 600.0f);
				height = fminf(fmaxf(h, r), 900.0f);
			}
		}
	}

	// a hit: blood away from the hitter (up from a stomp, back from a punch)
	void bleed(const SmsEvActorDamage& e)
	{
		const PaletteScope pal(*this, e.object); // its blood its colour
		const bool water = e.message == 0xF;
		if (water && !config().get_int(handle(), "water_blood", 1))
			return;
		const double now = core().time();
		for (size_t i = 0; i < recent.size(); i++)
			if (recent[i].o == e.object && now - recent[i].at < (water ? 0.3 : 0.08))
				return;
		recent.push_back({e.object, now});
		roll();
		if (recent.size() > 32)
			recent.erase(recent.begin());
		float r, h;
		sizeOf(e.object, r, h);
		const float k = amount() * fminf(3.0f, fmaxf(0.6f, r / 60.0f));
		V at = of(e.position);
		at.y += h * 0.5f;
		V away = v(0, 1, 0);
		SmsVec3 by;
		if (e.attacker && game().object_position && game().object_position(e.attacker, &by)) {
			away = sub(at, of(by));
			away.y = fmaxf(away.y, 0.0f) + len(away) * 0.6f; // up and away
		}
		if (e.message == 0x0 || e.message == 0x1 || e.message == 0x3) // stomped, ground-pounded: squirts out sideways and up
			spurt(at, v(0, 1, 0), 0.8f, (int)(40 * k), 1500, 9);
		else
			spurt(at, away, water ? 0.45f : 0.55f, (int)((water ? 10 : 34) * k), water ? 900 : 1400, water ? 7 : 9);
		bloody(e.object, water ? 0.03f : 0.18f * fminf(2.0f, amount()));
		if (!water) {
			wallSplats(at, 260 * fminf(2.0f, k), 40, (int)(6 * fminf(2.0f, k)));
			if (marioHere && len(sub(marioAt, at)) < 260)
				splatMario(at, (int)(4 * amount()), 9);
		}
		float fl;
		if (!water && groundAt(of(e.position), fl))
			stain(v(at.x, fl, at.z), groundNormal(v(at.x, fl, at.z), 30), 50 * fminf(2.0f, k), (int)(frand() * kSplats), 0.4f);
	}

	// blood thrown at the walls round a point: rays out every way (level, a little up and down), a splat where
	// each meets a wall within `reach`, bigger the nearer
	void wallSplats(V at, float reach, float size, int rays)
	{
		static const int kMostRays[] = {0, 3, 6, 10, 1000};
		const int pick = config().get_int(handle(), "wall_splats", 4);
		rays = std::min(rays, kMostRays[pick < 0 ? 0 : pick > 4 ? 4 : pick]);
		if (!game().ray || rays <= 0)
			return;
		const float turn0 = frange(0, 2 * kPi);
		for (int i = 0; i < rays; i++) {
			const float a = turn0 + 2 * kPi * i / rays + frange(-0.2f, 0.2f), up = frange(-0.25f, 0.45f);
			const V d = norm(v(cosf(a), up, sinf(a)));
			SmsVec3 p0 = to3(at), p1 = to3(add(at, mul(d, reach))), hit;
			if (!game().ray(&p0, &p1, &hit))
				continue;
			V n = norm(sub(at, of(hit)));
			SmsVec3 wn;
			if (game().wall_at && game().wall_at(&hit, 40.0f, &wn))
				n = norm(v(wn.x, 0, wn.z));
			if (n.y > 0.6f)
				continue; // the floor (it has its own)
			const float closeness = 1 - len(sub(of(hit), at)) / reach;
			stain(of(hit), n, size * (0.5f + closeness) * frange(0.7f, 1.2f), (int)(frand() * kSplats), 0.15f);
		}
	}

	// enemies get bloodier with each hit: drawn more and more blood red (kept till the stage changes)
	void bloody(SmsObject o, float more)
	{
		if (!o || game().size < offsetof(SmsGameApi, object_set_tint) + sizeof(void*) || !game().object_set_tint)
			return;
		Bloodied* b = nullptr;
		for (size_t i = 0; i < bloodied.size(); i++)
			if (bloodied[i].o == o)
				b = &bloodied[i];
		if (!b) {
			if (bloodied.size() > 48)
				bloodied.erase(bloodied.begin());
			bloodied.push_back({o, 0});
			b = &bloodied.back();
		}
		b->k = fminf(0.62f, b->k + more);
		game().object_set_tint(o, 0x8A0A0C00u | (uint32_t)(255 * b->k));
	}

	// ---------------------------------------------------------- blood on Mario

	bool marioJoints(SmsObject& mario)
	{
		mario = parts ? parts->player_part(SMS_PARTS_MARIO) : 0;
		return mario != 0;
	}
	// a body point where it is now: 1 and its place and way out
	// Mario's joints, looked up once a frame (about 20 of them, for up to 389 body points)
	struct JointSeen {
		const char* name;
		float m[3][4];
		bool ok;
	};
	std::vector<JointSeen> jointsSeen;
	unsigned jointsAt = ~0u, jointFrame = 0; // (jointFrame: one more each tick and each drawing)
	SmsObject jointsOf = 0;
	const float (*jointNow(SmsObject mario, const char* name))[4]
	{
		const unsigned now = jointFrame;
		if (now != jointsAt || mario != jointsOf)
			jointsSeen.clear(), jointsAt = now, jointsOf = mario;
		for (size_t k = 0; k < jointsSeen.size(); k++)
			if (jointsSeen[k].name == name || !strcmp(jointsSeen[k].name, name))
				return jointsSeen[k].ok ? jointsSeen[k].m : nullptr;
		JointSeen j;
		j.name = name;
		j.ok   = parts->joint(mario, name, j.m) != 0;
		jointsSeen.push_back(j);
		return j.ok ? jointsSeen.back().m : nullptr;
	}
	bool bodyPoint(SmsObject mario, int i, V& at, V& out)
	{
		const float(*m)[4] = jointNow(mario, kBody[i].joint);
		if (!m)
			return false;
		const float* p = kBody[i].at;
		const float* n = kBody[i].out;
		at  = v(m[0][0] * p[0] + m[0][1] * p[1] + m[0][2] * p[2] + m[0][3], m[1][0] * p[0] + m[1][1] * p[1] + m[1][2] * p[2] + m[1][3],
		        m[2][0] * p[0] + m[2][1] * p[1] + m[2][2] * p[2] + m[2][3]);
		out = norm(v(m[0][0] * n[0] + m[0][1] * n[1] + m[0][2] * n[2], m[1][0] * n[0] + m[1][1] * n[1] + m[1][2] * n[2],
		             m[2][0] * n[0] + m[2][1] * n[1] + m[2][2] * n[2]));
		return true;
	}
	// Thick clumps of blood on Mario (lain in a pool, a big splash): lumps on his body that hold on while he
	// stands, and fall off as he moves about (sooner running and jumping), splatting where they land
	struct Clump {
		int point;
		float size, hold;
		uint8_t cr, cg, cb;
		bool falling;
		V p, vel;
	};
	std::vector<Clump> clumps;
	V clumpMarioWas = {0, 0, 0};
	bool clumpMarioKnown = false;
	void addClumps(int n, const uint8_t* col, V from, bool under)
	{
		SmsObject mario;
		if (!marioJoints(mario) || noGore)
			return;
		const int count = (int)(sizeof(kBody) / sizeof(kBody[0]));
		for (int k = 0, tries = 0; k < n && tries < n * 30; tries++) {
			const int i = (int)(frand() * count) % count;
			V at, out;
			if (!bodyPoint(mario, i, at, out))
				return;
			if (under ? out.y > -0.1f : dot(out, norm(sub(from, at))) < 0.2f)
				continue; // (the side that lay in it, or faced the splash)
			if (strstr(kBody[i].joint, "hand"))
				continue; // (none on his hands: lumps there stick out)
			if (clumps.size() >= 24)
				clumps.erase(clumps.begin());
			Clump c;
			c.point = i, c.size = frange(5.5f, 10.0f), c.hold = frange(250, 1400);
			c.cr = col[0], c.cg = col[1], c.cb = col[2], c.falling = false, c.p = at, c.vel = V();
			clumps.push_back(c);
			k++;
		}
	}
	void clumpsTick(const SmsPlayer& m, bool here, float dt)
	{
		if (clumps.empty())
			return;
		if (here && m.in_water) {
			clumps.clear();
			return;
		}
		SmsObject mario;
		const bool joints = here && marioJoints(mario);
		const V at = here ? of(m.position) : V();
		float moved = 0;
		if (here && clumpMarioKnown)
			moved = len(sub(at, clumpMarioWas));
		clumpMarioWas = at, clumpMarioKnown = here;
		if (moved > 400)
			moved = 0; // (a warp)
		const float shake = here && !m.on_ground ? 1.6f : 1.0f; // jumping and landing shakes them off sooner
		for (size_t i = 0; i < clumps.size();) {
			Clump& c = clumps[i];
			if (!c.falling) {
				V p, out;
				if (!joints || !bodyPoint(mario, c.point, p, out)) {
					i++;
					continue;
				}
				c.p = add(p, mul(out, c.size * 0.3f));
				c.hold -= moved * shake;
				if (c.hold <= 0) { // off it comes
					c.falling = true;
					c.vel = add(mul(of(m.velocity), 60.0f * 0.5f), add(mul(out, 60), v(0, -40, 0)));
				}
				i++;
				continue;
			}
			c.vel.y -= kGravity * dt;
			const V was = c.p;
			c.p = add(c.p, mul(c.vel, dt));
			float fl;
			bool water = false;
			if (groundAt(was, fl, &water) && c.p.y <= fl) {
				if (!water) {
					const BloodScope keep(*this);
					bloodNow[0] = c.cr, bloodNow[1] = c.cg, bloodNow[2] = c.cb;
					const V g = v(c.p.x, fl, c.p.z);
					stain(g, groundNormal(g, 15), c.size * frange(3.5f, 5.0f), (int)(frand() * kSplats), 0.12f);
					if (frand() < 0.5f)
						squelch(g, 300);
				}
				clumps.erase(clumps.begin() + i);
				continue;
			}
			if (c.p.y < at.y - 3000) {
				clumps.erase(clumps.begin() + i);
				continue;
			}
			i++;
		}
	}
	// Paint-thick while soaked (a bucket of it over him): a wet layer of soft round blobs over his body points,
	// a little off his skin, with a shine, thicker over his top (head, shoulders, back), thinner below, and
	// runs down his sides; it thins out as the soak ends (the coat tint stays)
	std::vector<SmsTexCorner> paintCorners;
	float soakedFor = 0; // seconds since the last soak (the runs' length)
	void drawPaint(V eye)
	{
		if (soaked <= 0 || !paintTex || marioHidden || firstPerson())
			return;
		SmsObject mario;
		if (!marioJoints(mario))
			return;
		const float intensity = soakIntensity();
		const float strength = fminf(1.0f, soaked / 3.0f) * fminf(1.0f, intensity); // (full, then thinning over its last three seconds)
		const V light = norm(v(0.35f, 0.85f, 0.4f));
		const int count = (int)(sizeof(kBody) / sizeof(kBody[0]));
		paintCorners.clear();
		for (int i = 0; i < count; i += 3) { // (every third point, the rounds bigger)
			V at, out;
			if (!bodyPoint(mario, i, at, out))
				return;
			// how wet here: more facing up (it was poured over him), each point its own (a hash), less as it ends
			const uint32_t h = (uint32_t)i * 2654435761u;
			const float own = (float)((h >> 8) & 255) / 255.0f;
			const float cover = 0.55f + 0.45f * fmaxf(0.0f, out.y) - 0.25f * fmaxf(0.0f, -out.y);
			if (own > cover * (0.35f + 0.65f * strength) * fmaxf(1.0f, intensity))
				continue;
			const V t = norm(cross(out, fabsf(out.y) < 0.9f ? v(0, 1, 0) : v(1, 0, 0)));
			const V b = cross(out, t);
			// his hands are small (and their model changes as he holds things): smaller rounds, close on, no runs
			const bool hand = strstr(kBody[i].joint, "hand") != nullptr;
			const float r = (hand ? 0.55f : 1.65f) * (6.5f + 3.0f * own) * fminf(1.4f, fmaxf(0.8f, sqrtf(intensity)));
			const float lit = 0.55f + 0.45f * fmaxf(0.0f, dot(out, light));
			const float shine = powf(fmaxf(0.0f, dot(out, norm(add(light, norm(sub(eye, at)))))), 20);
			const uint8_t cr = (uint8_t)fminf(255.0f, coatCol[0] * lit * 0.85f + 120 * shine),
			              cg = (uint8_t)fminf(255.0f, coatCol[1] * lit * 0.85f + 120 * shine),
			              cb = (uint8_t)fminf(255.0f, coatCol[2] * lit * 0.85f + 120 * shine);
			const uint8_t a = (uint8_t)fminf(255.0f, 225 * (0.4f + 0.6f * strength) * fmaxf(1.0f, fminf(1.15f, intensity)));
			quad(paintCorners, add(at, mul(out, hand ? 0.5f : 1.1f)), mul(t, r), mul(b, r), cr, cg, cb, a);
			// a run down his side: from points facing sideways, stretched down along his skin
			if (!hand && own < 0.22f && fabsf(out.y) < 0.6f) {
				V down = sub(v(0, -1, 0), mul(out, -out.y));
				const float dl = len(down);
				if (dl > 0.2f) {
					down = mul(down, 1.0f / dl);
					const float run = fminf(1.0f, soakedFor / 1.5f) * (8.0f + 14.0f * (own / 0.22f)) * fminf(2.0f, intensity);
					const V across = norm(cross(out, down));
					quad(paintCorners, add(add(at, mul(out, 1.0f)), mul(down, run * 0.5f)), mul(across, 2.6f), mul(down, run * 0.5f + 2.0f),
					     cr, cg, cb, a);
				}
			}
		}
		if (!paintCorners.empty())
			api().models->draw_textured(&paintCorners[0], (int)paintCorners.size(), paintTex, SMS_BLEND_ALPHA);
	}

	// drawn as wet lumps: a squashed round, its flat side on him, lit from above with a wet shine
	void drawClumps(V eye)
	{
		if (clumps.empty())
			return;
		SmsObject mario;
		const bool joints = !marioHidden && marioJoints(mario);
		const bool fp = firstPerson();
		const V light = norm(v(0.35f, 0.85f, 0.4f));
		gibCorners.clear();
		const int kAround = 8, kUp = 4;
		for (size_t i = 0; i < clumps.size(); i++) {
			const Clump& c = clumps[i];
			V out = v(0, 1, 0);
			if (!c.falling) {
				if (!joints || fp)
					continue; // (on him: not in first person, the view is inside him)
				V p;
				if (!bodyPoint(mario, c.point, p, out))
					continue;
			} else
				out = norm(add(mul(norm(c.vel), -1.0f), v(0, 0.01f, 0)));
			V t = norm(cross(out, fabsf(out.y) < 0.9f ? v(0, 1, 0) : v(1, 0, 0)));
			const V b = cross(out, t);
			const float r = c.size, h = c.falling ? c.size * 0.8f : c.size * 0.45f;
			// a dome: rings up from its rim on him to its top
			V pts[kUp + 1][kAround], ns[kUp + 1][kAround];
			for (int u = 0; u <= kUp; u++) {
				const float a = (float)u / kUp * kPi * 0.5f, ring = cosf(a), up = sinf(a);
				for (int k = 0; k < kAround; k++) {
					const float w = (float)k / kAround * 2 * kPi + c.size; // (each turned its own way)
					const float wob = 1.0f + 0.12f * sinf(w * 3 + c.size * 7);
					const V dir = add(mul(t, cosf(w) * ring * r * wob), mul(b, sinf(w) * ring * r * wob));
					pts[u][k] = add(add(c.p, dir), mul(out, up * h - (c.falling ? 0 : r * 0.15f)));
					ns[u][k] = norm(add(mul(norm(dir), ring / r), mul(out, up / h)));
				}
			}
			for (int u = 0; u < kUp; u++)
				for (int k = 0; k < kAround; k++) {
					const int k2 = (k + 1) % kAround;
					const V* tri[2][3] = {{&pts[u][k], &pts[u][k2], &pts[u + 1][k2]}, {&pts[u][k], &pts[u + 1][k2], &pts[u + 1][k]}};
					const V* trn[2][3] = {{&ns[u][k], &ns[u][k2], &ns[u + 1][k2]}, {&ns[u][k], &ns[u + 1][k2], &ns[u + 1][k]}};
					for (int q = 0; q < 2; q++)
						for (int e = 0; e < 3; e++) {
							const V n = *trn[q][e], pp = *tri[q][e];
							const float lit = 0.35f + 0.5f * fmaxf(0.0f, dot(n, light));
							const float shine = powf(fmaxf(0.0f, dot(n, norm(add(light, norm(sub(eye, pp)))))), 30);
							SmsCorner k3;
							k3.x = pp.x, k3.y = pp.y, k3.z = pp.z, k3.a = 255;
							k3.r = (uint8_t)fminf(255.0f, c.cr * lit + 200 * shine), k3.g = (uint8_t)fminf(255.0f, c.cg * lit + 200 * shine),
							k3.b = (uint8_t)fminf(255.0f, c.cb * lit + 200 * shine);
							gibCorners.push_back(k3);
						}
				}
		}
		if (!gibCorners.empty())
			api().models->draw_triangles(&gibCorners[0], (int)gibCorners.size());
	}

	// Blood pools under Mario: footprints after he steps in one, and soaked through when he lies in one
	static const size_t kMostSpots = 520;
	float footBlood = 0, feetSpotIn = 0, soakIn = 0, poolFor = 0, poolLookIn = 0;
	bool poolWide = false, poolFeet = false;
	uint8_t poolWideCol[3] = {0, 0, 0}, poolFeetCol[3] = {0, 0, 0};
	bool wasOnGround = true;
	// soaked: his whole model coated in the blood's colour (game->object_set_tint on Mario: his shading kept, as
	// a wet coat), drying darker, then fading; water washes it off
	float coat = 0, coatAge = 0, coatSaid = -1, coatNext = 0;
	float soaked = 0; // seconds left dripping wet from a pool: almost all of him covered, then easing to the coat
	uint8_t coatCol[3] = {140, 8, 12};
	SmsObject marioObj = 0;
	bool coatWorks = true; // (an older game: Mario takes no tint; smears in its place)
	void coatTick(float dt)
	{
		if (coat <= 0 && coatSaid <= 0 && soaked <= 0)
			return;
		coatAge += dt;
		const float life = stainLife();
		if (coatAge > life - 8.0f)
			coat = fmaxf(0.0f, coat - dt / 8.0f); // fading at the end
		const float dry = fminf(1.0f, coatAge / 40.0f), dk = 1.0f - 0.35f * dry;
		// just out of a pool: almost all of him, for a few seconds, then down to his coat over two seconds
		soaked = fmaxf(0.0f, soaked - dt);
		soakedFor += dt;
		const float peak = fminf(1.0f, 0.96f * soakIntensity());
		const float k = fmaxf(coat, soaked > 0 ? peak * fminf(1.0f, soaked / 3.0f) + coat * (1.0f - fminf(1.0f, soaked / 3.0f)) : 0.0f);
		coatNext -= dt;
		if (fabsf(k - coatSaid) < 0.01f && coatNext > 0)
			return; // (said again every second: drying)
		coatSaid = k, coatNext = 1.0f;
		{ // FLUDD Weapons' weapons have it too
			const SmsColor said = k > 0 ? ((SmsColor)(coatCol[0] * dk) << 24) | ((SmsColor)(coatCol[1] * dk) << 16) |
			                                  ((SmsColor)(coatCol[2] * dk) << 8) | (SmsColor)(255 * fminf(1.0f, k))
			                            : 0;
			tellBlood(said);
		}
		if (!marioObj || !game().object_set_tint)
			return;
		const SmsColor c = ((SmsColor)(coatCol[0] * dk) << 24) | ((SmsColor)(coatCol[1] * dk) << 16) |
		                   ((SmsColor)(coatCol[2] * dk) << 8) | (SmsColor)(255 * k);
		// a coat where the game has one (over his gloves and face too), else a tint
		const bool coatApi = game().size >= offsetof(SmsGameApi, object_set_coat) + sizeof(void*) && game().object_set_coat;
		if (!(coatApi ? game().object_set_coat(marioObj, k > 0 ? c : 0) : game().object_set_tint(marioObj, k > 0 ? c : 0)) && k > 0)
			coatWorks = false;
	}
	uint32_t bloodOnEvent = 0;
	void tellBlood(SmsColor c)
	{
		if (!bloodOnEvent)
			bloodOnEvent = core().event_id("brutal-mario.blood_on_mario");
		if (bloodOnEvent)
			core().emit(handle(), bloodOnEvent, &c, sizeof c);
	}
	void washCoat()
	{
		tellBlood(0);
		soaked = 0;
		if (coat > 0 || coatSaid > 0) {
			coat = 0;
			coatSaid = 0;
			if (marioObj && game().size >= offsetof(SmsGameApi, object_set_coat) + sizeof(void*) && game().object_set_coat)
				game().object_set_coat(marioObj, 0);
			else if (marioObj && game().object_set_tint)
				game().object_set_tint(marioObj, 0);
		}
	}
	uint8_t footCol[3] = {140, 8, 12};
	V lastStep = {0, 0, 0};
	bool stepLeft = false, stepKnown = false;
	// the pool (or a big splat) under `at` on the ground: its colour, fresh. 0 none
	bool bloodUnder(V at, uint8_t* col, float within)
	{
		for (size_t i = stains.size(); i-- > 0;) {
			const Stain& s = stains[i];
			if (!s.floor || s.tex == kFoot || (s.tex != kSplats && s.size < 70) || s.life - s.age < 3.0f)
				continue;
			if (fabsf(s.p.y - at.y) > 45)
				continue;
			const float grown = s.grow > 0 ? fminf(1.0f, sqrtf(s.age / s.grow)) : 1.0f;
			const float r = s.size * 0.5f * (0.35f + 0.65f * grown) * within;
			const float dx = s.p.x - at.x, dz = s.p.z - at.z;
			if (dx * dx + dz * dz > r * r)
				continue;
			col[0] = s.cr, col[1] = s.cg, col[2] = s.cb;
			return true;
		}
		return false;
	}
	// spots on the body points of joints whose names hold `part` ("foot"), `n` of them
	void spotsOn(const char* part, int n, float size, const uint8_t* col)
	{
		const int count = (int)(sizeof(kBody) / sizeof(kBody[0]));
		for (int k = 0; k < n; k++)
			for (int tries = 0; tries < 40; tries++) {
				const int i = (int)(frand() * count) % count;
				if (!strstr(kBody[i].joint, part))
					continue;
				if (spots.size() >= kMostSpots)
					spots.erase(spots.begin());
				spots.push_back({i, (int)(frand() * kSplats), size * frange(0.7f, 1.3f), frange(0, 2 * kPi), 0, col[0], col[1], col[2]});
				break;
			}
	}
	// lain in a pool: smears of it on him, most on the side that lay in it (facing down), a few elsewhere
	void soak(const uint8_t* col)
	{
		SmsObject mario;
		if (!marioJoints(mario))
			return;
		const int count = (int)(sizeof(kBody) / sizeof(kBody[0]));
		for (int k = 0, tries = 0; k < 45 && tries < 400; tries++) {
			const int i = (int)(frand() * count) % count;
			V at, out;
			if (!bodyPoint(mario, i, at, out))
				return;
			if (out.y > -0.2f && frand() > 0.15f)
				continue; // (mostly the side he lay on)
			if (spots.size() >= kMostSpots)
				spots.erase(spots.begin());
			spots.push_back({i, (int)(frand() * kSplats), frange(7, 13), frange(0, 2 * kPi), 0, col[0], col[1], col[2]});
			k++;
		}
	}
	// a footprint: a print on the ground the way he goes, as strong as his soles are bloody
	void footprint(V at, V way, float strength)
	{
		if (noGore)
			return;
		while (!stains.empty() && stains.size() >= maxStains())
			stains.erase(stains.begin());
		Stain s;
		s.n = v(0, 1, 0), s.floor = true, s.ground = at.y, s.cached = false;
		float top;
		if (goopTop(at, top) && top > at.y)
			at.y = top;
		s.p = add(at, v(0, 0.9f + 0.02f * (float)(stains.size() % 40), 0));
		s.t = norm(v(way.x, 0, way.z));
		s.size = 85, s.grow = 0, s.age = 0, s.life = stainLife(), s.tex = kFoot;
		s.alpha = 0.35f + 0.6f * strength;
		s.cr = footCol[0], s.cg = footCol[1], s.cb = footCol[2];
		stains.push_back(s);
	}
	// thickly covered (a pool he lay in, an enemy bursting beside him): the coat at its fullest for the
	// setting's seconds, the paint-thick layer, clumps; `under` the clumps on the side that lay in it, else
	// the side facing `from`
	// Sick at it: covered in blood, a chance (setting, percent) he throws up a moment later: a stream of it
	// from his mouth, forward and down, for a second or two, pooling where it lands
	float pukeIn = -1, puking = 0, pukeDropIn = 0, pukeFor = 0;
	std::vector<int16_t> vomitPcm;
	double pukeRolled = -100;
	void maybePuke()
	{
		const int chance = config().get_int(handle(), "puke_chance", 10);
		const double now = core().time();
		if (now - pukeRolled < 8.0) // (one go at it a soaking, not one each splash)
			return;
		pukeRolled = now;
		if (pukeIn < 0 && puking <= 0 && frand() * 100.0f < (float)chance)
			pukeIn = frange(0.8f, 2.2f);
	}
	void pukeTick(float dt)
	{
		if (pukeIn >= 0) {
			pukeIn -= dt;
			if (pukeIn < 0) { // the sound, and the stream with it: a little at the retch, the gush 1.2 to 2.25 s in
				puking = 2.3f, pukeFor = 0, pukeIn = -1;
				playPcm(vomitPcm, 1.0f);
			}
		}
		if (puking <= 0 || marioHidden || noGore)
			return;
		puking -= dt, pukeFor += dt;
		const float rate = pukeFor > 0.08f && pukeFor < 0.3f ? 12.0f : pukeFor > 1.2f && pukeFor < 2.25f ? 50.0f : 0.0f;
		if (rate <= 0) {
			pukeDropIn = 0;
			return;
		}
		SmsObject mario;
		float m[3][4];
		if (!marioJoints(mario) || !parts->joint(mario, kFaceJoint, m))
			return;
		const V mouth = restToWorld(m, v(0, 87.5f, 21.0f));
		const V ahead = norm(sub(restToWorld(m, v(0, 84.0f, 31.0f)), mouth)); // (out of his mouth, a little down)
		pukeDropIn -= dt;
		const BloodScope keep(*this);
		while (pukeDropIn <= 0) {
			pukeDropIn += 1.0f / rate;
			// a sick yellow-green, lumpy (some darker, some paler)
			const float k = frange(0.8f, 1.15f);
			bloodNow[0] = (uint8_t)fminf(255.0f, 165 * k), bloodNow[1] = (uint8_t)fminf(255.0f, 160 * k), bloodNow[2] = (uint8_t)fminf(255.0f, 55 * k);
			const V vel = add(mul(norm(add(ahead, mul(randDir(), 0.18f))), frange(180, 300)), v(0, frange(-40, 20), 0));
			drop(add(mouth, mul(randDir(), 1.5f)), vel, frange(2.5f, 5.0f));
			drops.back().offMario = true;
		}
	}
	// how thickly (setting, percent: 100 as made)
	float soakIntensity() { return (float)config().get_int(handle(), "soak_intensity", 100) / 100.0f; }
	void soakMario(const uint8_t* col, V from, bool under)
	{
		if (coatWorks && marioObj && game().size >= offsetof(SmsGameApi, object_set_tint) + sizeof(void*) && game().object_set_tint) {
			const float had = coat > 0 ? 0.5f : 0.0f; // (mixed with the coat he had)
			for (int q = 0; q < 3; q++)
				coatCol[q] = (uint8_t)(coatCol[q] * had + col[q] * (1.0f - had));
			coat = fminf(0.7f, coat + 0.55f), coatAge = 0, coatSaid = -1, soakedFor = soaked > 0 ? soakedFor : 0;
			soaked = (float)config().get_int(handle(), "soak_seconds", 15);
			coatTick(0);
		}
		if (!coatWorks)
			soak(col);
		addClumps((int)((under ? 8 : 5) * soakIntensity() + 0.5f), col, from, under);
		if (soakIn <= 0)
			maybePuke(); // (once a soaking)
		soakIn = 1.5f;
	}
	// covered, he drips: drops from his lower side (his arms, chin, belly, the hem of his overalls), many while
	// thickly covered, a few as his coat dries; each a small splat where it lands
	float dripIn = 0;
	void drip(float dt)
	{
		if (noGore || marioHidden)
			return;
		const float wet = soaked > 0 ? fminf(1.0f, soaked / 3.0f) * soakIntensity() : 0.0f;
		const float coatWet = coat * fmaxf(0.0f, 1.0f - coatAge / 25.0f); // (drying: fewer)
		const float rate = 9.0f * wet + 2.0f * coatWet; // drops a second
		if (rate < 0.05f)
			return;
		dripIn -= dt;
		if (dripIn > 0)
			return;
		dripIn = frange(0.5f, 1.5f) / rate;
		SmsObject mario;
		if (!marioJoints(mario))
			return;
		const int count = (int)(sizeof(kBody) / sizeof(kBody[0]));
		for (int tries = 0; tries < 30; tries++) {
			const int i = (int)(frand() * count) % count;
			V at, out;
			if (!bodyPoint(mario, i, at, out))
				return;
			if (out.y > -0.25f)
				continue; // (from where it would hang and fall: facing down)
			const BloodScope keep(*this);
			bloodNow[0] = coatCol[0], bloodNow[1] = coatCol[1], bloodNow[2] = coatCol[2];
			drop(add(at, mul(out, 1.5f)), v(frange(-15, 15), frange(-60, -20), frange(-15, 15)), frange(2.2f, 3.6f) * (soaked > 0 ? 1.2f : 1.0f));
			drops.back().offMario = true;
			break;
		}
	}
	void bloodWalk(const SmsPlayer& m, bool here, float dt)
	{
		feetSpotIn -= dt, soakIn -= dt;
		if (here && m.size >= offsetof(SmsPlayer, object) + sizeof(SmsObject))
			marioObj = m.object;
		if (here && m.in_water)
			washCoat();
		else
			coatTick(dt);
		if (!here || m.in_water || marioHidden) {
			footBlood = 0, stepKnown = false;
			return;
		}
		const V at = of(m.position);
		uint8_t col[3];
		// lying in a pool (a belly slide through it, thrown on his back or his behind): soaked
		SmsObject mario;
		// how easily (setting): 0 lying low in a pool, 1 also his belly slides and falls in one (by what he is
		// doing), 2 also landing in one, 3 also walking in one a moment
		const int ease = config().get_int(handle(), "soak_ease", 1);
		const bool landed = m.on_ground && !wasOnGround;
		wasOnGround = m.on_ground;
		const float within = ease == 0 ? 0.45f : ease == 1 ? 0.6f : 0.8f;
		// the pools under him: looked for 7 times a second (every stain on the ground is gone through)
		poolLookIn -= dt;
		if (poolLookIn <= 0) {
			poolLookIn = 0.14f;
			poolWide = m.position.y - m.floor.y < 40 && bloodUnder(v(at.x, m.floor.y, at.z), poolWideCol, within);
			poolFeet = m.on_ground && bloodUnder(v(at.x, m.floor.y, at.z), poolFeetCol, 0.5f);
		}
		bool inPool = soakIn <= 0 && poolWide && marioJoints(mario);
		if (inPool)
			col[0] = poolWideCol[0], col[1] = poolWideCol[1], col[2] = poolWideCol[2];
		poolFor = inPool || (poolFor > 0 && soakIn > 0) ? poolFor + dt : 0;
		if (inPool) {
			float wm[3][4], cm[3][4];
			bool low = (parts->joint(mario, "jnt_waist", wm) && wm[1][3] - m.floor.y < (ease == 0 ? 24 : 30)) ||
			           (parts->joint(mario, "jnt_chest", cm) && cm[1][3] - m.floor.y < (ease == 0 ? 30 : 36));
			const uint32_t st = m.status;
			const bool lying = st == 0x800456 /* belly slide */ || (st >= 0x20460 && st <= 0x20467) /* downs */ ||
			                   (st >= 0x208B0 && st <= 0x208BA) /* thrown, landing on his back */ || st == 0x840452 || st == 0x840453 /* slips */;
			if (ease >= 1 && lying)
				low = true;
			if (ease >= 2 && landed)
				low = true;
			if (ease >= 3 && poolFor > 0.6f)
				low = true;
			if (low) {
				soakMario(col, at, true);
				footCol[0] = col[0], footCol[1] = col[1], footCol[2] = col[2];
				footBlood = 1;
			}
		}
		if (m.on_ground && poolFeet) { // stepped in it: his soles bloody
			col[0] = poolFeetCol[0], col[1] = poolFeetCol[1], col[2] = poolFeetCol[2];
			footBlood = 1;
			footCol[0] = col[0], footCol[1] = col[1], footCol[2] = col[2];
			if (feetSpotIn <= 0 && marioJoints(mario)) {
				spotsOn("foot", 2, 12, col);
				feetSpotIn = 0.25f;
			}
			lastStep = at, stepKnown = true; // (no prints in the pool itself)
			return;
		}
		if (!m.on_ground || !stepKnown) {
			lastStep = at, stepKnown = m.on_ground;
			return;
		}
		const V moved = v(at.x - lastStep.x, 0, at.z - lastStep.z);
		const float d = len(moved);
		if (d < 70)
			return;
		if (footBlood > 0.04f) { // a print, left and right in turn, fainter each step
			const float yaw = m.yaw * kPi / 180.0f;
			const V way = d > 1 ? mul(moved, 1.0f / d) : v(sinf(yaw), 0, cosf(yaw));
			const V side = v(way.z, 0, -way.x);
			footprint(add(v(at.x, m.floor.y, at.z), mul(side, stepLeft ? -14.0f : 14.0f)), way, footBlood);
			stepLeft = !stepLeft;
			footBlood -= 0.065f;
		}
		lastStep = at;
	}

	// blood on him from `from` (a burst, a drop): `n` spots on the side of him facing it
	void splatMario(V from, int n, float size, const uint8_t* col = nullptr)
	{
		if (!col)
			col = bloodNow;
		if (coatWorks && marioObj && game().size >= offsetof(SmsGameApi, object_set_tint) + sizeof(void*) &&
		    game().object_set_tint && n > 0) { // on a game that tints Mario: his coat, wetter (not patches)
			const float add = fminf(0.25f, 0.018f * (float)n * fmaxf(0.5f, size / 10.0f));
			const float share = coat + add > 0 ? add / (coat + add) : 1.0f;
			for (int q = 0; q < 3; q++)
				coatCol[q] = (uint8_t)(coatCol[q] * (1.0f - share) + col[q] * share);
			coat = fminf(coat > 0.55f ? coat : 0.55f, coat + add), coatAge = fminf(coatAge, 2.0f), coatSaid = -1;
			if (n >= 8 && frand() < 0.6f)
				addClumps(1 + (int)(frand() * 2), col, from, false);
			return;
		}
		SmsObject mario;
		if (!marioJoints(mario) || marioHidden)
			return;
		const int count = (int)(sizeof(kBody) / sizeof(kBody[0]));
		for (int k = 0, tries = 0; k < n && tries < n * 6; tries++) {
			const int i = (int)(frand() * count) % count;
			V at, out;
			if (!bodyPoint(mario, i, at, out))
				return;
			if (dot(out, norm(sub(from, at))) < 0.1f && len(sub(from, at)) > 30)
				continue; // the other side of him
			if (spots.size() >= kMostSpots)
				spots.erase(spots.begin());
			spots.push_back({i, (int)(frand() * kSplats), size * frange(0.6f, 1.4f), frange(0, 2 * kPi), 0, col[0], col[1], col[2]});
			k++;
		}
	}

	// a burst: gibs and a great spray, a pool where it was
	std::vector<double> recentBursts; // when the last ones burst (shares of the limits)

	// ---------------------------------------------------------- by weapon (FLUDD Weapons' hits)

	// each enemy's last FLUDD Weapons hit: the weapon (1 Shotgun, 2 Rifle, 3 Bazooka, 4 Submachine gun), where and when
	struct ShotNote {
		SmsObject o;
		int weapon;
		V at, way;
		double t;
	};
	std::vector<ShotNote> notes;
	void noteShot(SmsObject o, int weapon, V at, V way)
	{
		for (size_t i = 0; i < notes.size(); i++)
			if (notes[i].o == o) {
				notes[i].weapon = weapon, notes[i].at = at, notes[i].way = way, notes[i].t = core().time();
				return;
			}
		if (notes.size() >= 64)
			notes.erase(notes.begin());
		notes.push_back({o, weapon, at, way, core().time()});
	}
	const ShotNote* lastShot(SmsObject o, double within)
	{
		for (size_t i = 0; i < notes.size(); i++)
			if (notes[i].o == o && core().time() - notes[i].t <= within)
				return &notes[i];
		return nullptr;
	}
	// the Submachine gun shreds them bit by bit: each hit tears a little piece off, with a spray
	double shredAt = 0;
	void shred(SmsObject o, V at, V way)
	{
		if (!config().get_int(handle(), "gore_by_weapon", 1) || core().time() - shredAt < 0.05)
			return;
		shredAt = core().time();
		const PaletteScope pal(*this, o);
		const V w = norm(v(way.x, 0, way.z));
		const V out = norm(add(mul(w, 0.8f), v(frange(-0.4f, 0.4f), frange(0.3f, 0.8f), frange(-0.4f, 0.4f))));
		gib(add(at, mul(w, 10)), mul(out, frange(350, 700)), frange(3.5f, 6.5f), frand() < 0.6f ? SHAPE_BIT : SHAPE_FLESH2);
		spurt(at, add(w, v(0, 0.3f, 0)), 0.4f, (int)(8 * amount()) + 2, 900, 6);
	}

	// a rifle shot to the head: the corpse's head hidden (its head joint), gibs of it and a fountain from its neck
	struct Headless {
		SmsObject o;
		std::string joint;
		double until;
	};
	std::vector<Headless> headless;
	bool headJoint(SmsObject o, std::string& name, V& at)
	{
		if (!parts || !partsHas(offsetof(SmsPartsApi, hide_joint)) || !parts->joint_count || !parts->joint_name || !parts->joint)
			return false;
		const int n = parts->joint_count(o);
		static const char* const kHead[] = {"head", "Head", "HEAD", "atama", "kao", "face", "Face"};
		int best = -1;
		float top = -1e30f;
		for (int i = 0; i < n && best < 0; i++) { // a joint named as a head
			const char* nm = parts->joint_name(o, i);
			for (size_t k = 0; nm && k < sizeof(kHead) / sizeof(kHead[0]); k++)
				if (strstr(nm, kHead[k]))
					best = i;
		}
		if (best < 0) // else the highest one (not its root)
			for (int i = 1; i < n; i++) {
				float m[3][4];
				const char* nm = parts->joint_name(o, i);
				if (nm && parts->joint(o, nm, m) && m[1][3] > top)
					top = m[1][3], best = i;
			}
		if (best < 0)
			return false;
		name = parts->joint_name(o, best);
		float m[3][4];
		if (!parts->joint(o, name.c_str(), m))
			return false;
		at = v(m[0][3], m[1][3], m[2][3]);
		return true;
	}
	void popHead(SmsObject o, V hitAt, V way)
	{
		std::string joint;
		V head = hitAt;
		const bool hid = headJoint(o, joint, head) && parts->hide_joint(o, joint.c_str(), 1);
		const PaletteScope pal(*this, o);
		roll();
		gibSound();
		const float k = amount();
		const V w = norm(v(way.x, 0, way.z));
		spurt(head, add(w, v(0, 0.6f, 0)), 0.8f, (int)(40 * k) + 6, 1500, 8);
		mistCloud(head, 120, 5);
		static const int kHeadBits[] = {SHAPE_SKULL, SHAPE_JAW, SHAPE_EYE, SHAPE_EYE, SHAPE_BIT, SHAPE_FLESH1, SHAPE_BIT, SHAPE_FLESH2};
		for (int i = 0; i < 8; i++) {
			V d = norm(add(mul(w, 0.7f), randDir()));
			d.y = fabsf(d.y) * 0.8f + 0.3f;
			gib(add(head, mul(randDir(), 10)), mul(d, frange(500, 1000)), frange(5, 9), kHeadBits[i]);
		}
		wallSplats(head, 300, 45, 4);
		if (hid)
			headless.push_back({o, joint, core().time() + 2.5}); // its neck spurts a while
		info("a head shot: its head popped%s", hid ? "" : " (no joints: blood only)");
	}
	void neckTick()
	{
		const double now = core().time();
		for (size_t i = 0; i < headless.size();) {
			Headless& h = headless[i];
			float m[3][4];
			if (now > h.until || !parts->joint(h.o, h.joint.c_str(), m)) {
				headless.erase(headless.begin() + i);
				continue;
			}
			if (tick % 3 == 0) { // pulses from the neck, weaker as it goes
				const float left = (float)((h.until - now) / 2.5);
				spurt(v(m[0][3], m[1][3], m[2][3]), v(m[0][1], m[1][1], m[2][1]), 0.35f, (int)(5 * left * amount()) + 1, 500 + 500 * left, 6);
			}
			i++;
		}
	}

	// a rocket's mist, its enemy's blood's colour: soft clouds that spread and fade
	struct Mist {
		V p, vel;
		float size, grow, life, full;
		uint8_t cr, cg, cb;
	};
	std::vector<Mist> mists;
	void mistCloud(V at, float reach, int count)
	{
		if (!config().get_int(handle(), "gore_by_weapon", 1))
			return;
		for (int i = 0; i < count && mists.size() < 120; i++) {
			Mist m;
			m.p = add(at, mul(randDir(), reach * 0.2f));
			m.vel = mul(randDir(), frange(0.3f, 1.0f) * reach * 1.4f);
			m.vel.y = fabsf(m.vel.y) * 0.4f;
			m.size = frange(0.25f, 0.45f) * reach, m.grow = reach * frange(0.5f, 0.9f), m.full = m.life = frange(0.9f, 1.6f);
			if (config().get_int(handle(), "mist_color", 0) == 1) // red for all (as it was)
				m.cr = 120, m.cg = 8, m.cb = 10;
			else
				m.cr = bloodNow[0], m.cg = bloodNow[1], m.cb = bloodNow[2];
			mists.push_back(m);
		}
	}
	void mistTick(float dt)
	{
		for (size_t i = 0; i < mists.size();) {
			Mist& m = mists[i];
			m.life -= dt;
			if (m.life <= 0) {
				mists.erase(mists.begin() + i);
				continue;
			}
			m.p = add(m.p, mul(m.vel, dt));
			m.vel = mul(m.vel, fmaxf(0.0f, 1 - dt * 3.0f));
			m.vel.y -= 60 * dt;
			m.size += m.grow * dt;
			i++;
		}
	}

	// ---------------------------------------------------------- gibs in their enemy's colours

	// the colour of the blood being made now: red, or (a setting) the enemy's own, a little darker
	uint8_t bloodNow[3] = {150, 6, 10};
	struct BloodScope { // the colour put back after
		BrutalMario& b;
		uint8_t was[3];
		BloodScope(BrutalMario& b_) : b(b_) { memcpy(was, b.bloodNow, 3); }
		~BloodScope() { memcpy(b.bloodNow, was, 3); }
	};
	// the gibs being made now take this palette (PaletteScope sets it round a burst)
	int gibPalette = -1;
	struct Palette {
		uint32_t key;
		V colour;
		SmsMesh mesh[64];
		std::vector<SmsCorner> corners[SHAPE_COUNT]; // (as the models have them, for the groups)
		bool made;
	};
	std::vector<Palette> palettes;
	// the gibs a burst of `who` makes: one of its model's main colours each (actor->colors), drawn as
	// the meat's shapes in that colour
	struct PaletteScope {
		BrutalMario& b;
		int was;
		std::vector<int> pick; // its palettes, as often as its colours cover it
		BloodScope keepBlood;
		PaletteScope(BrutalMario& b_, SmsObject who) : b(b_), was(b_.gibPalette), keepBlood(b_)
		{
			b.gibPalette = -1;
			if (!who || (!b.config().get_int(b.handle(), "gib_colors", 1) && !b.config().get_int(b.handle(), "blood_colors", 1)))
				return;
			if (b.human(who))
				return; // (humans bleed red, as in life: Mario, Toads, Peach)
			// Allebale's colours for each kind (from the Super Mario Wiki's names): blood and gibs that colour
			// its blood: with "Gibs the same colour as the enemy's blood" its gibs too, else they are its model's
			// colours, as for any other
			uint32_t own = 0;
			bool none = false, ownBlood = false;
			if (b.ownColour(who, own, none)) {
				if (none) { // (a Cyclo: wind, nothing in it)
					b.noGore = true;
					return;
				}
				if (b.config().get_int(b.handle(), "blood_colors", 1)) {
					b.bloodNow[0] = (uint8_t)(own >> 16), b.bloodNow[1] = (uint8_t)(own >> 8), b.bloodNow[2] = (uint8_t)own;
					ownBlood = true;
				}
				if (ownBlood && b.config().get_int(b.handle(), "gibs_as_blood", 1)) {
					const int idx = b.config().get_int(b.handle(), "gib_colors", 1) ? b.paletteFor(own << 8 | 255u) : -1;
					if (idx >= 0)
						pick.push_back(idx);
					b.palettePick = &pick;
					return;
				}
				if (!b.config().get_int(b.handle(), "gib_colors", 1))
					return;
			}
			if (!SMS_API_HAS(&b.api(), actor) || b.api().actor->size < offsetof(SmsActorApi, colors) + sizeof(void*) ||
			    !b.api().actor->colors) {
				static bool said = false;
				if (!said)
					said = true, b.info("gib colours: this game has no actor->colors (Update game): red gibs");
				return;
			}
			SmsColor c[4];
			float bestScore = 0.02f;
			const int n = b.api().actor->colors(who, c, 3);
			b.colorsSaid(who, n, c);
			for (int i = 0; i < n; i++) {
				// how much of it the model is, and how colourful and light it is (its eyes' black and white
				// and dark shading count little): the gibs mostly its body's colour
				const float r = ((c[i] >> 24) & 255) / 255.0f, g = ((c[i] >> 16) & 255) / 255.0f, bl = ((c[i] >> 8) & 255) / 255.0f;
				const float hi = fmaxf(r, fmaxf(g, bl)), lo = fminf(r, fminf(g, bl));
				const float sat = hi > 0.01f ? (hi - lo) / hi : 0.0f;
				const float score = ((c[i] & 0xFF) / 255.0f) * (0.15f + sat) * (0.2f + hi);
				if (score > bestScore && !ownBlood && b.config().get_int(b.handle(), "blood_colors", 1)) { // its blood this colour
					bestScore = score;
					b.bloodNow[0] = (uint8_t)(255 * r * 0.72f), b.bloodNow[1] = (uint8_t)(255 * g * 0.72f), b.bloodNow[2] = (uint8_t)(255 * bl * 0.72f);
				}
				const int idx = b.config().get_int(b.handle(), "gib_colors", 1) ? b.paletteFor(c[i]) : -1;
				const int times = (int)(score * 12.0f + 0.5f);
				for (int t = 0; idx >= 0 && t < times; t++)
					pick.push_back(idx);
			}
			if (b.config().get_int(b.handle(), "gibs_as_blood", 1) && !ownBlood && bestScore > 0.021f) { // (a setting) its gibs its blood's colour
				pick.clear();
				const SmsColor bc = ((SmsColor)b.bloodNow[0] << 24) | ((SmsColor)b.bloodNow[1] << 16) | ((SmsColor)b.bloodNow[2] << 8) | 255u;
				const int idx = b.paletteFor(bc);
				if (idx >= 0)
					pick.push_back(idx);
			}
			if (pick.empty() && n > 0 && b.config().get_int(b.handle(), "gib_colors", 1)) { // (all dull: its first, the most of it)
				const int idx = b.paletteFor(c[0]);
				if (idx >= 0)
					pick.push_back(idx);
			}
			b.palettePick = &pick;
		}
		~PaletteScope() { b.gibPalette = was, b.palettePick = nullptr, b.noGore = wasNone; }
		bool wasNone = b.noGore;
	};
	std::vector<int>* palettePick = nullptr;
	bool noGore = false; // (a Cyclo's: no blood, no gibs)
	// the kinds' blood and gib colours, by the game's class (0xRRGGBB; -1 none at all)
	struct OwnColour {
		const char* cls;
		int32_t rgb;
		float minRadius; // (0 any: a bigger one is another kind, the Electro-Koopa King)
	};
	bool ownColour(SmsObject o, uint32_t& rgb, bool& none)
	{
		static const OwnColour k[] = {
		    {"TBee", 0xCC7722, 0},                                   // Bees: yellow ochre
		    {"TBoxTelesa", 0xFFC0CB, 0},                             // Block Boo: pink
		    {"TMameGesso", 0xF5F5DC, 0},                             // Bloopad: beige
		    {"TGesso", 0xD3D3D3, 0}, {"TSurfGesso", 0xD3D3D3, 0}, {"TLandGesso", 0xD3D3D3, 0}, // Blooper: light grey
		    {"TElecNokonoko", 0x006400, 250},                        // Electro-Koopa King: dark green (the big one)
		    {"TElecNokonoko", 0xFFFF23, 0},                          // Electro-Koopas, blue and red
		    {"TBombHei", 0x151515, 0},                               // Bob-omb: black
		    {"TTelesa", 0xC6FFC6, 0}, {"TSeeTelesa", 0xC6FFC6, 0}, {"TLoopTelesa", 0xC6FFC6, 0}, // Boo
		    {"TDebuTelesa", 0xC6FFC6, 0},                            // Sleepy Boo
		    {"TKiller", 0x151515, 0}, {"TCoasterKiller", 0x151515, 0}, // Bullet Bill: black
		    {"TPoiHanaRed", 0xFF0000, 0},                            // Red Cataquack
		    {"TPoiHana", 0x0000FF, 0}, {"TSleepPoiHana", 0x0000FF, 0}, // Blue Cataquack
		    {"TFireWanwan", 0x151515, 0},                            // Chain Chomplet: black
		    {"TTobiPuku", 0xFF0000, 0}, {"TPukuPuku", 0xFF0000, 0}, {"TTabePuku", 0xFF0000, 0}, // Cheep Cheep: red
		    {"TKazekun", -1, 0},                                     // Cyclo: nothing
		    {"TIgaiga", 0xE52117, 0},                                // Glorpedo
		    {"TAmiNoko", 0xFFFF00, 0}, {"TKumokun", 0xFFFF00, 0},    // Klamber: yellow
		    {"TPakkun", 0x6FC436, 0},                                // Piranha Plant
		    {"TGorogoro", 0xFF0000, 0},                              // Piranhabon
		    {"TKukku", 0xFBC472, 0},                                 // Plurp
		    {"TPopo", 0xF4CFBB, 0},                                  // Poink
		    {"THanaSambo", 0xF38A1B, 0}, {"TSamboHead", 0xF38A1B, 0}, // Pokey, Pokey Head
		    {"TChuuHana", 0x003781, 0},                              // Seedy Pod
		    {"TAmenbo", 0x0494E6, 0},                                // Skeeter
		    {"TDoroHaneKuri", 0xFF960F, 0},                          // Swipin' Stu (the big one)
		    {"THaneHamuKuri", 0xC4A484, 0},                          // Blue Swipin' Stu: light brown
		    {"THamuKuri", 0xFF960F, 0}, {"TDangoHamuKuri", 0xFF960F, 0}, // Strollin' Stu
		    {"TFireHamuKuri", 0x8B0000, 0},                          // Smolderin' Stu: dark red
		    {"TTamaNoko", 0xFFFF23, 0},                              // Snooza Koopa
		};
		const char* cls = SMS_API_HAS(&api(), actor) && api().actor->size >= offsetof(SmsActorApi, class_name) + sizeof(void*) &&
		                          api().actor->class_name
		                      ? api().actor->class_name(o)
		                      : nullptr;
		if (!cls || !*cls)
			return false;
		// characters (all TBaseNPC): by their actor type, the game's number for each kind
		if (!strcmp(cls, "TBaseNPC")) {
			const uint32_t t = game().object_type(o);
			if (t >= 0x4000001 && t <= 0x400000D) { // Piantas: blue, red, yellow or orange (the mayor), by their tint
				SmsColor c[1];
				if (!api().actor->colors || api().actor->colors(o, c, 1) < 1)
					return false;
				const float r = (float)((c[0] >> 24) & 255), g = (float)((c[0] >> 16) & 255), bl = (float)((c[0] >> 8) & 255);
				const float hi = fmaxf(r, fmaxf(g, bl)), lo = fminf(r, fminf(g, bl)), d = fmaxf(1.0f, hi - lo);
				float hue = hi == r ? 60.0f * fmodf((g - bl) / d + 6.0f, 6.0f) : hi == g ? 60.0f * ((bl - r) / d + 2.0f) : 60.0f * ((r - g) / d + 4.0f);
				rgb = hue < 24.0f || hue >= 300.0f ? 0xFF0000 // (a pink one, the hotel manager, too)
				      : hue < 40.0f               ? 0xFF8000
				      : hue < 100.0f              ? 0xFFFF00
				                                  : 0x0000FF;
				none = false;
				return true;
			}
			const int32_t kind = t == 0x4000010                    ? 0x844722 // the Noki elder
			                     : t >= 0x400000E && t <= 0x4000015 ? 0xFFFF6D // Nokis
			                     : t == 0x4000019                   ? 0xF78C4B // Raccoon
			                     : t == 0x400001A || t == 0x400001B ? 0xFFFF00 // Sunflower Kids (and their parents)
			                                                        : -2;
			if (kind == -2)
				return false;
			rgb = (uint32_t)kind, none = false;
			return true;
		}
		// Il Piantissimo: a TEMario with colours (his own model's); Shadow Mario has none
		if (!strcmp(cls, "TEMario")) {
			SmsColor c[1];
			if (!api().actor->colors || api().actor->colors(o, c, 1) < 1)
				return false;
			rgb = 0x784335, none = false;
			return true;
		}
		if (!strcmp(cls, "TYoshi")) { // Yoshi: green
			rgb = 0x00B000, none = false;
			return true;
		}
		if (!strcmp(cls, "TNameKuri") || !strcmp(cls, "TDiffusionNameKuri")) { // Goobles: each its own colour
			SmsColor c[1];
			if (!api().actor->colors || api().actor->colors(o, c, 1) < 1)
				return false;
			// the nearest of red, blue, green, orange, yellow and purple
			static const uint32_t kGooble[] = {0xFF0000, 0x0000FF, 0x00B000, 0xFF8000, 0xFFFF00, 0x8000C0};
			const float r = (float)((c[0] >> 24) & 255), g = (float)((c[0] >> 16) & 255), bl = (float)((c[0] >> 8) & 255);
			float best = 1e9f;
			for (size_t i = 0; i < sizeof kGooble / sizeof kGooble[0]; i++) {
				const float dr = r - ((kGooble[i] >> 16) & 255), dg = g - ((kGooble[i] >> 8) & 255), db = bl - (kGooble[i] & 255);
				const float d = dr * dr + dg * dg + db * db;
				if (d < best)
					best = d, rgb = kGooble[i];
			}
			none = false;
			return true;
		}
		float radius = 0, height = 0;
		sizeOf(o, radius, height);
		for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
			if (!strcmp(cls, k[i].cls) && radius >= k[i].minRadius) {
				none = k[i].rgb < 0;
				rgb = none ? 0 : (uint32_t)k[i].rgb;
				return true;
			}
		return false;
	}
	// people (Mario, Toads and old Toads, Peach): red blood and the meat's own gibs, whatever their colours
	bool human(SmsObject o)
	{
		if (parts && parts->player_part && o == parts->player_part(SMS_PARTS_MARIO))
			return true;
		if ((game().object_type(o) & SMS_ACTOR_PLAYER) != 0)
			return true;
		if (!SMS_API_HAS(&api(), actor) || api().actor->size < offsetof(SmsActorApi, manager_class) + sizeof(void*) ||
		    !api().actor->manager_class)
			return false;
		const char* m = api().actor->manager_class(o);
		return m && (!strcmp(m, "TKinopioManager") || !strcmp(m, "TKinojiiManager") || !strcmp(m, "TPeachManager"));
	}
	int colorsLogged = 0;
	void colorsSaid(SmsObject who, int n, const SmsColor* c)
	{
		if (colorsLogged >= 12)
			return;
		colorsLogged++;
		const char* nm = game().object_name ? game().object_name(who) : nullptr;
		if (n <= 0)
			info("gib colours: none found for %s (red gibs)", nm ? nm : "an enemy");
		else
			info("gib colours for %s: %d, the first %02X%02X%02X", nm ? nm : "an enemy", n, (unsigned)(c[0] >> 24) & 255,
			     (unsigned)(c[0] >> 16) & 255, (unsigned)(c[0] >> 8) & 255);
	}
	int paletteFor(SmsColor c)
	{
		const uint32_t key = (c >> 8) & 0xF0F0F0u; // (near colours share one)
		for (size_t i = 0; i < palettes.size(); i++)
			if (palettes[i].key == key)
				return (int)i;
		if (palettes.size() >= 16 || !gibMeshesMade)
			return -1;
		Palette p = Palette();
		p.key = key, p.colour = v((float)((c >> 24) & 0xFF), (float)((c >> 16) & 0xFF), (float)((c >> 8) & 0xFF));
		palettes.push_back(p);
		return (int)palettes.size() - 1;
	}
	// a palette's models, made when first drawn: the meat's shapes, their flesh in the enemy's colour (its
	// lights and shades kept), bones and eyes left white
	bool makePalette(Palette& p)
	{
		p.made = true;
		const size_t shapeCount = sizeof shapes / sizeof shapes[0];
		const V light = norm(v(0.35f, 0.85f, 0.4f));
		std::vector<SmsCorner> c;
		for (size_t sh = 0; sh < shapeCount; sh++) {
			c.clear();
			float mean = 0;
			int meat = 0;
			for (size_t j = 0; j < shapes[sh].tris.size(); j++) { // the shape's meat, how light it is on the whole
				const Tri& tr = shapes[sh].tris[j];
				if (!(tr.r > 170 && tr.g > 150 && tr.b2 > 130))
					mean += tr.r + tr.g + tr.b2, meat++;
			}
			mean = meat ? mean / meat : 1.0f;
			for (size_t j = 0; j < shapes[sh].tris.size(); j++) {
				const Tri& tr = shapes[sh].tris[j];
				const V ps[3] = {tr.a, tr.b, tr.c}, ns[3] = {tr.na, tr.nb, tr.nc};
				const bool pale = tr.r > 170 && tr.g > 150 && tr.b2 > 130; // (bone, an eye's white)
				const float bright = (tr.r + tr.g + tr.b2) / fmaxf(1.0f, mean); // its light and dark round 1
				for (int q = 0; q < 3; q++) {
					const V n = norm(ns[q]);
					const float lit = 0.55f + 0.38f * fmaxf(0.0f, dot(n, light)) + 0.2f * powf(fmaxf(0.0f, dot(n, light)), 24);
					SmsCorner k2;
					k2.x = ps[q].x, k2.y = ps[q].y, k2.z = ps[q].z, k2.a = 255;
					if (pale) {
						k2.r = (uint8_t)fminf(255.0f, tr.r * lit), k2.g = (uint8_t)fminf(255.0f, tr.g * lit), k2.b = (uint8_t)fminf(255.0f, tr.b2 * lit);
					} else { // the enemy's own colour, its shape's light and dark on it
						const float t = lit * fminf(1.35f, fmaxf(0.6f, bright));
						k2.r = (uint8_t)fminf(255.0f, p.colour.x * t);
						k2.g = (uint8_t)fminf(255.0f, p.colour.y * t);
						k2.b = (uint8_t)fminf(255.0f, p.colour.z * t);
					}
					c.push_back(k2);
				}
			}
			p.mesh[sh] = c.empty() ? 0 : api().models->create(handle(), &c[0], (int)c.size());
			p.corners[sh] = c;
			if (!p.mesh[sh]) {
				info("gib colours: the game had no room for more models (red gibs)");
				return false;
			}
		}
		return true;
	}

	// ---------------------------------------------------------- squelches (mod/sounds/squelch*.raw)

	std::vector<std::vector<int16_t> > squelches;
	double squelchAt = 0;
	void loadSquelches()
	{
		for (int i = 1; i <= 12; i++) {
			char name[64];
			snprintf(name, sizeof name, "sounds/squelch%d.raw", i);
			std::vector<int16_t> pcm;
			if (readRaw(name, pcm))
				squelches.push_back(pcm);
		}
		if (!squelches.empty())
			info("%d squelch sounds", (int)squelches.size());
		readRaw("sounds/vomit.raw", vomitPcm); // (Allebale's: a retch, then the gush 1.2 s in)
	}
	// a gib landing or bouncing: one of them, louder the harder and nearer
	void squelch(V at, float hard)
	{
		if (squelches.empty() || !config().get_int(handle(), "gib_sounds", 1) || core().time() - squelchAt < 0.07)
			return;
		const float d = len(sub(at, marioAt));
		const float vol = fminf(1.0f, hard / 900.0f) * fmaxf(0.0f, 1 - d / 3000.0f);
		if (vol < 0.05f)
			return;
		squelchAt = core().time();
		const std::vector<int16_t>& s = squelches[(size_t)(frand() * squelches.size()) % squelches.size()];
		playPcm(s, vol * 0.8f);
	}
	// how it was killed, for its gore: a rocket (fine mist and chunks), or as any other
	enum { GORE_PLAIN, GORE_ROCKET };
	void burst(V at, float radius, float height, bool mario, SmsObject who = 0, int style = GORE_PLAIN)
	{
		roll();
		gibSound();
		const PaletteScope pal(*this, mario ? 0 : who); // its gibs of its own colours
		for (size_t i = 0; i < corpses.size(); i++) { // corpses round it thrown
			const V d = sub(corpses[i].p, at);
			const float l = len(d);
			if (l > 1 && l < 500)
				pushCorpse(corpses[i].o, d, 2.0f * (1 - l / 500));
		}
		const float k = amount();
		const float scale = fminf(4.0f, fmaxf(0.7f, radius / 60.0f));
		const V mid = add(at, v(0, height * 0.5f, 0));
		// many bursting at once (a rocket into a crowd): each gets its share of the limits, so all of them
		// throw gibs and blood, not only the last few (the newest pushing the rest out)
		const double now = core().time();
		recentBursts.push_back(now);
		while (!recentBursts.empty() && now - recentBursts.front() > 1.5)
			recentBursts.erase(recentBursts.begin());
		const float bursting = (float)recentBursts.size();
		const int sprayWant = (int)(70 * k * fminf(2.0f, scale)) + (int)(30 * k);
		const bool share       = config().get_int(handle(), "share_gore", 1) != 0;
		const float sprayShare = share ? fminf(1.0f, (float)maxDrops() / (bursting * (float)sprayWant + 1)) : 1.0f;
		spurt(mid, v(0, 1, 0), 1.0f, (int)(70 * k * fminf(2.0f, scale) * sprayShare) + 4, 1900 * sqrtf(scale), 11 * sqrtf(scale));
		spurt(mid, v(0, 1, 0), 0.35f, (int)(30 * k * sprayShare) + 2, 2500, 10); // a fountain
		int n = (int)((5 + 4 * k) * fminf(2.5f, scale));
		if (style == GORE_ROCKET) { // a rocket: twice the pieces, most of them small, and a mist
			n *= 2;
			spurt(mid, v(0, 1, 0), 1.0f, (int)(60 * k * sprayShare) + 6, 2600 * sqrtf(scale), 5 * sqrtf(scale)); // fine spray
			mistCloud(mid, radius * 2.2f + 120, (int)(10 + 6 * k));
		}
		if (mario)
			n += 6;
		else if (share)
			n = std::max(3, std::min(n, (int)(maxGibs() * 0.8f / bursting)));
		for (int i = 0; i < n; i++) {
			// flesh mostly, then bones, bits, guts, organs, ribs, spine, jaw and skull
			static const struct {
				int shape;
				float weight;
			} kPick[] = {{SHAPE_FLESH0, 12}, {SHAPE_FLESH1, 12}, {SHAPE_FLESH2, 12}, {SHAPE_BIT, 11}, {SHAPE_BONE, 9},
			             {SHAPE_MEATBONE, 9}, {SHAPE_GUTS, 8}, {SHAPE_ORGAN, 7}, {SHAPE_RIBS, 6}, {SHAPE_SPINE, 5},
			             {SHAPE_JAW, 4}, {SHAPE_SKULL, 5}};
			float total = 0;
			for (size_t q = 0; q < sizeof(kPick) / sizeof(kPick[0]); q++)
				total += kPick[q].weight;
			float t = frand() * total;
			int shape = SHAPE_FLESH0;
			for (size_t q = 0; q < sizeof(kPick) / sizeof(kPick[0]); q++) {
				if (t < kPick[q].weight) {
					shape = kPick[q].shape;
					break;
				}
				t -= kPick[q].weight;
			}
			if (i == 0 || (i == 1 && scale > 1.4f))
				shape = SHAPE_EYE;
			if (mario && i >= n - 6)
				shape = i % 2 ? SHAPE_BLUE : SHAPE_RED;
			V d = randDir();
			d.y = fabsf(d.y) * 0.9f + 0.35f;
			float size = frange(8, 13) * scale, speed = frange(450, 1100) * sqrtf(scale);
			if (style == GORE_ROCKET) { // small bits flung far, a few big chunks
				const bool chunk = i % 5 == 0;
				size *= chunk ? 1.35f : 0.45f, speed *= chunk ? 1.1f : 1.6f;
				if (!chunk && shape != SHAPE_EYE)
					shape = i % 2 ? SHAPE_BIT : SHAPE_FLESH2;
			}
			gib(add(mid, mul(randDir(), radius * 0.3f)), mul(norm(d), speed), size, shape);
		}
		wallSplats(mid, 420 * scale, 70 * scale, (int)(10 * fminf(2.0f, k)));
		if (!mario && marioHere && len(sub(marioAt, mid)) < 650 * scale) {
			// standing next to it: thickly covered, as near as the setting says (Hard 150 .. Very easy 600)
			const int ease = config().get_int(handle(), "soak_ease", 1);
			const float reach = (ease == 0 ? 150.0f : ease == 1 ? 280.0f : ease == 2 ? 420.0f : 600.0f) * fmaxf(0.7f, scale);
			if (len(sub(marioAt, mid)) < reach && !noGore)
				soakMario(bloodNow, mid, false);
			else if (len(sub(marioAt, mid)) < 450 * scale)
				splatMario(mid, (int)(14 * k), 11);
		}
		float fl;
		if (groundAt(at, fl)) {
			const V g = v(at.x, fl, at.z);
			stain(g, groundNormal(g, 40), 160 * scale, kSplats, 2.2f); // the pool spreads
			stain(g, groundNormal(g, 40), 220 * scale, (int)(frand() * kSplats), 0.25f);
		}
	}

	// ---------------------------------------------------------- moving

	void landDrop(const Drop& d, V at, V n)
	{
		// a few drops make no stain of their own (the spray's mist), the rest splat
		if (frand() < 0.25f)
			return;
		stain(at, n, d.size * frange(3.0f, 6.0f), (int)(frand() * kSplats), 0.12f);
	}

	// where a drop will be `t` seconds on (as moveDrops moves it, a tick of `dt` at a time)
	static V dropAt(const Drop& d, float t, float dt) { return v(d.p.x + d.vel.x * t, d.p.y + d.vel.y * t - kGravity * t * (t + dt) * 0.5f, d.p.z + d.vel.z * t); }
	// What a drop meets in the next stretch of its fall, looked for once (its way is known: nothing turns it): the
	// ground under the stretch's end, and one look along it for a wall. It then only moves till it lands there
	void lookAhead(Drop& d, float dt)
	{
		const float stretch = frange(0.26f, 0.34f); // (each its own: not all looking on the same tick)
		float end  = stretch;
		bool lands = false, water = false;
		V q        = dropAt(d, end, dt);
		const float over = fmaxf(d.from.y, d.p.y);
		if (d.vel.y - kGravity * end < 0) { // coming down by then: the ground there
			float fl;
			for (int k = 0; k < 4; k++) {
				bool wet = false;
				if (!groundAt(v(q.x, fmaxf(q.y, over), q.z), fl, &wet))
					break;
				if (q.y > fl + 0.5f && !lands)
					break; // still in the air there
				if (lands && fabsf(q.y - fl) < 2.0f) {
					water = wet, q.y = fl;
					break;
				}
				if (lands && q.y > fl + 40) { // off an edge there: on from here
					lands = false;
					break;
				}
				// when it comes down to that height (after its top)
				const float b = d.vel.y - kGravity * dt * 0.5f, under = b * b + 2 * kGravity * (d.p.y - fl);
				float t       = under > 0 ? (b + sqrtf(under)) / kGravity : 0.0f;
				t             = t < 0 ? 0 : t > stretch ? stretch : t;
				lands = true, water = wet, end = t, q = dropAt(d, t, dt);
				if (k == 3)
					q.y = fl;
			}
		}
		d.clear = end;
		V at = q, n = v(0, 1, 0);
		if (game().ray) { // a wall in the way? (to just over the ground: the ground itself is known)
			V to = lands ? add(q, v(0, 4, 0)) : q;
			bool met = false;
			for (int k = 0; k < 3; k++) { // (the game answers with any it meets, not the nearest: looked again up to it)
				SmsVec3 a = to3(d.from), b = to3(to), hit;
				if (len(sub(to, d.from)) < 2 || !game().ray(&a, &b, &hit))
					break;
				met = true, at = of(hit), to = add(at, mul(norm(sub(d.from, at)), 2.0f));
			}
			if (met) {
				SmsVec3 h = to3(at), wn;
				float fl;
				const V back = norm(sub(d.from, at));
				if (game().wall_at && game().wall_at(&h, 40.0f, &wn))
					n = norm(v(wn.x, 0, wn.z));
				else if (groundAt(at, fl) && fabsf(fl - at.y) < 12)
					at.y = fl; // a bump of the ground on the way
				else
					n = back; // a roof
				const V flat = v(d.vel.x, 0, d.vel.z), gone = v(at.x - d.p.x, 0, at.z - d.p.z);
				const float fast = dot(flat, flat);
				float t          = fast > 400 ? dot(gone, flat) / fast : end * 0.5f;
				t                = t < 0 ? 0 : t > end ? end : t;
				if (n.y < 0.1f && n.y > -0.1f && fast > 400) // (on its curve, not on the straight line looked along)
					at.y = dropAt(d, t, dt).y;
				lands = true, water = false, end = t;
			}
		}
		d.from = dropAt(d, end, dt);
		if (lands)
			d.lands = end, d.landAt = at, d.landN = n, d.sinks = water;
	}
	// "blood_60": in a game at 120 a second, blood and gibs are moved every other tick, twice as far; between, they are
	// drawn where they will be by then (`bloodLate` seconds after their last move)
	unsigned bloodStep = 0;
	float bloodLate = 0;
	void bloodTick(float dt)
	{
		bloodLate += dt;
		if (dt < 1.0f / 90 && config().get_int(handle(), "blood_60", 1) && bloodLate < dt * 1.5f)
			return;
		const float step = bloodLate;
		bloodLate = 0, bloodStep++;
		moveDrops(step);
		moveGibs(step);
		ageStains(step);
	}
	void moveDrops(float dt)
	{
		const float reach = drawDistance();
		const bool cull   = viewKnown && core().time() - secondViewAt > 1.0;
		const BloodScope keep(*this);
		for (size_t i = 0; i < drops.size();) {
			Drop& d = drops[i];
			bloodNow[0] = d.cr, bloodNow[1] = d.cg, bloodNow[2] = d.cb; // (its stain its colour)
			d.life -= dt;
			bool gone = d.life <= 0;
			if (!gone && cull && dot(sub(d.p, viewEye), sub(d.p, viewEye)) > reach * reach)
				gone = true; // out of the draw distance: nothing seen of it, nor of its stain
			if (!gone && d.lands < 0 && d.clear < dt && --d.wait < 0)
				lookAhead(d, dt);
			const V was = d.p;
			d.vel.y -= kGravity * dt;
			d.p = add(d.p, mul(d.vel, dt));
			d.clear -= dt;
			if (!gone && !d.offMario && marioHere && d.vel.y < 600 && fabsf(d.p.x - marioAt.x) < 45 && fabsf(d.p.z - marioAt.z) < 45 &&
			    d.p.y > marioAt.y && d.p.y < marioAt.y + 165) { // on Mario
				if (frand() < 0.35f)
				{
					const uint8_t dc[3] = {d.cr, d.cg, d.cb};
					splatMario(was, 1, d.size * 1.3f, dc);
				}
				gone = true;
			}
			if (!gone && d.lands >= 0) {
				d.lands -= dt;
				if (d.lands <= 0) {
					if (!d.sinks)
						landDrop(d, d.landAt, d.landN.y > 0.6f && frand() < 0.1f ? groundNormal(d.landAt, 20) : d.landN);
					gone = true;
				}
			}
			if (gone) {
				drops[i] = drops.back(), drops.pop_back();
				continue;
			}
			i++;
		}
	}

	void moveGibs(float dt)
	{
		const BloodScope keep(*this);
		for (size_t i = 0; i < gibs.size();) {
			Gib& g = gibs[i];
			bloodNow[0] = g.cr, bloodNow[1] = g.cg, bloodNow[2] = g.cb; // (its trail and pools its blood's colour)
			g.life -= dt;
			if (g.life <= 0) {
				gibs.erase(gibs.begin() + i);
				continue;
			}
			if (g.resting) {
				i++;
				continue;
			}
			if (g.stuck) { // on a wall or a ceiling: holding, then sliding down it (a streak behind) or dropping
				g.stuckFor -= dt;
				if (g.stuckFor > 0) {
					i++;
					continue;
				}
				if (g.stuckN.y < -0.5f || g.slid > 220) { // off a ceiling, or slid its way: it drops
					g.stuck = false, g.vel = add(mul(g.stuckN, 40), v(0, -50, 0));
				} else {
					const float step = (40 + 60 * fminf(1.0f, -g.stuckFor)) * dt;
					g.p.y -= step, g.slid += step, g.streak += step;
					if (g.streak > g.size * 1.5f) { // a smear where it slid
						g.streak = 0;
						stain(sub(g.p, mul(g.stuckN, g.size * 0.5f)), g.stuckN, g.size * frange(1.6f, 2.4f), (int)(frand() * kSplats), 0.1f);
					}
					float fl;
					if (groundAt(g.p, fl) && g.p.y < fl + g.size * 0.6f) // down to the floor
						g.stuck = false, g.vel = V();
					else if ((bloodStep + i) % 6 == 0 && game().ray) { // still on its wall?
						SmsVec3 a = to3(add(g.p, mul(g.stuckN, 25))), b = to3(sub(g.p, mul(g.stuckN, 40))), hit;
						if (!game().ray(&a, &b, &hit))
							g.stuck = false, g.vel = mul(g.stuckN, 30);
					}
					if (g.stuck) {
						i++;
						continue;
					}
				}
			}
			const V was = g.p;
			g.vel.y -= kGravity * dt;
			g.p = add(g.p, mul(g.vel, dt));
			g.angle += g.spin * dt;
			// a wall: off it, a splat on it (every other tick, looking that far on)
			if (game().ray && (bloodStep + i) % 2 == 0) {
				SmsVec3 a = to3(was), b = to3(add(add(g.p, mul(g.vel, dt)), mul(norm(g.vel), g.size))), hit;
				if (game().ray(&a, &b, &hit)) {
					V n = v(0, 0, 0);
					SmsVec3 wn;
					if (game().wall_at && game().wall_at(&hit, 50.0f, &wn))
						n = norm(v(wn.x, 0, wn.z));
					else
						n = norm(sub(was, of(hit)));
					const float hitSpeed = len(g.vel);
					if (n.y < 0.6f && hitSpeed > 260 && config().get_int(handle(), "gib_stick", 1) &&
					    frand() < (n.y < -0.5f ? 0.7f : 0.5f)) { // it sticks there (a ceiling's more often)
						g.stuck = true, g.stuckN = n, g.stuckFor = frange(0.4f, 2.6f), g.slid = 0, g.streak = 0;
						g.p = add(of(hit), mul(n, g.size * 0.35f)), g.vel = V(), g.spin = 0;
						stain(of(hit), n, g.size * frange(4.0f, 6.0f), (int)(frand() * kSplats), 0.25f);
						spurt(add(of(hit), mul(n, 5)), n, 0.6f, (int)(5 * amount()), 500, 6);
						squelch(g.p, hitSpeed);
						i++;
						continue;
					}
					if (n.y < 0.6f) {
						const float into = dot(g.vel, n);
						if (fabsf(into) > 250)
							squelch(g.p, fabsf(into) * 0.7f);
						if (into < 0)
							g.vel = sub(g.vel, mul(n, 1.6f * into)), g.vel = mul(g.vel, 0.6f);
						g.p = add(of(hit), mul(n, g.size));
						if (fabsf(into) > 300)
							stain(of(hit), n, g.size * 5, (int)(frand() * kSplats), 0.2f);
					}
				}
			}
			bool water = false;
			if (!groundAt(g.p, g.floor, &water))
				g.floor = -1e9f;
			g.ground = g.floor;
			{ // on goop there: its top
				float top;
				if (g.floor > -1e8f && g.p.y < g.ground + 120 && goopTop(v(g.p.x, g.floor, g.p.z), top) && top > g.floor) // (near the ground only)
					g.floor = top;
			}
			if (water && g.p.y < g.floor) { // sank
				gibs.erase(gibs.begin() + i);
				continue;
			}
			const float bottom = g.floor + g.size * 0.6f;
			const float speed = sqrtf(g.vel.x * g.vel.x + g.vel.z * g.vel.z);
			if (g.p.y <= bottom) {
				g.p.y = bottom;
				const float down = -g.vel.y;
				if (down > 250) { // a bounce: blood splats where it hits
					squelch(g.p, down);
					g.vel.y = down * 0.38f;
					g.vel.x *= 0.72f, g.vel.z *= 0.72f;
					g.spin = (g.spin + frange(-8, 8)) * 0.7f;
					const V at = v(g.p.x, g.ground, g.p.z);
					stain(at, groundNormal(at, 20), g.size * frange(3.5f, 6.0f), (int)(frand() * kSplats), 0.15f);
					spurt(add(at, v(0, 5, 0)), v(0, 1, 0), 0.7f, (int)(4 * amount()), 500, 6);
				} else { // rolling: slowing, turning as it rolls
					g.vel.y = 0;
					const float slow = fmaxf(0.0f, 1 - dt * 2.4f);
					g.vel.x *= slow, g.vel.z *= slow;
					if (speed > 5) {
						const V roll = norm(cross(v(0, 1, 0), v(g.vel.x, 0, g.vel.z)));
						g.axis = norm(add(mul(g.axis, 0.85f), mul(roll, 0.15f)));
						g.spin = speed / fmaxf(1.0f, g.size);
					}
					if (speed < 25) {
						g.resting = true;
						if (!g.pooled) { // a pool where it lies
							g.pooled = true;
							const V at = v(g.p.x, g.ground, g.p.z);
							stain(at, groundNormal(at, 25), g.size * frange(5.0f, 8.0f), kSplats, 1.6f);
						}
					}
				}
			}
			// a trail while it moves
			g.trail -= dt;
			if (g.trail <= 0 && (speed > 80 || fabsf(g.vel.y) > 200)) {
				g.trail = 0.05f / fmaxf(0.4f, amount());
				if (g.p.y <= bottom + 2) {
					const V at = v(g.p.x, g.ground, g.p.z);
					stain(at, v(0, 1, 0), g.size * frange(1.4f, 2.6f), (int)(frand() * kSplats), 0.1f);
				} else
					drop(g.p, add(mul(g.vel, 0.3f), mul(randDir(), 120)), 5);
			}
			i++;
		}
	}

	void ageStains(float dt)
	{
		for (size_t i = 0; i < stains.size();) {
			Stain& s = stains[i];
			s.age += dt;
			if (s.age >= s.life) {
				stains.erase(stains.begin() + i);
				continue;
			}
			i++;
		}
	}

	// ---------------------------------------------------------- drawing

	std::vector<SmsTexCorner> texCorners[kTexCount], settledCorners[kTexCount];
	double settledAt = -1;
	size_t settledCount = 0;
	std::vector<SmsTexCorner> dropCorners;
	std::vector<SmsCorner> gibCorners;

	static void corner(std::vector<SmsTexCorner>& out, V p, float u, float w, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
	{
		SmsTexCorner c;
		c.x = p.x, c.y = p.y, c.z = p.z, c.u = u, c.v = w, c.r = r, c.g = g, c.b = b, c.a = a;
		out.push_back(c);
	}
	static void quad(std::vector<SmsTexCorner>& out, V mid, V ax, V ay, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
	{
		const V p0 = sub(sub(mid, ax), ay), p1 = sub(add(mid, ax), ay), p2 = add(add(mid, ax), ay), p3 = add(sub(mid, ax), ay);
		corner(out, p0, 0, 0, r, g, b, a), corner(out, p1, 1, 0, r, g, b, a), corner(out, p2, 1, 1, r, g, b, a);
		corner(out, p0, 0, 0, r, g, b, a), corner(out, p2, 1, 1, r, g, b, a), corner(out, p3, 0, 1, r, g, b, a);
	}

	// A hellish sky: a dome round the eye, further than the level and nearer than the sky, laid over the sky
	// see-through, crimson overhead, fiery orange-red at the horizon, dark red below it (the level, nearer,
	// is drawn over it)
	std::vector<SmsTexCorner> skyCorners;
	SmsTexture whiteTex = 0;
	void hellSky(const SmsEvDrawScene& e)
	{
		if (!config().get_int(handle(), "hell_sky", 1))
			return;
		if (!whiteTex) {
			const uint8_t white[4 * 4 * 4] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
			                                  255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
			                                  255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
			                                  255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
			whiteTex = api().models->texture_create(handle(), white, 4, 4);
			if (!whiteTex)
				return;
		}
		const V eye = of(e.eye);
		const float radius = 150000.0f;
		const int seg = 24, rings = 10;
		// a ring's height (sine of its angle up, -0.35 under the horizon to 1 overhead) and colour
		auto ringColour = [](float up, uint8_t* c) {
			if (up >= 0.15f) { // crimson, darkening overhead
				const float t = fminf(1.0f, (up - 0.15f) / 0.85f);
				c[0] = (uint8_t)(200 - 120 * t), c[1] = (uint8_t)(30 - 25 * t), c[2] = (uint8_t)(10 - 6 * t), c[3] = (uint8_t)(85 + 25 * t);
			} else if (up >= 0.0f) { // the horizon on fire
				const float t = up / 0.15f;
				c[0] = 255, c[1] = (uint8_t)(110 - 80 * t), c[2] = (uint8_t)(20 - 10 * t), c[3] = (uint8_t)(80 + 5 * t);
			} else { // smoke under it
				const float t = fminf(1.0f, -up / 0.35f);
				c[0] = (uint8_t)(255 - 165 * t), c[1] = (uint8_t)(110 - 100 * t), c[2] = (uint8_t)(20 - 15 * t), c[3] = (uint8_t)(80 + 40 * t);
			}
		};
		skyCorners.clear();
		for (int r = 0; r < rings; r++) {
			const float u0 = -0.35f + 1.35f * r / rings, u1 = -0.35f + 1.35f * (r + 1) / rings;
			const float a0 = asinf(u0), a1 = asinf(fminf(1.0f, u1));
			uint8_t c0[4], c1[4];
			ringColour(u0, c0), ringColour(u1, c1);
			for (int k = 0; k < seg; k++) {
				const float b0 = 2 * kPi * k / seg, b1 = 2 * kPi * (k + 1) / seg;
				const V p00 = add(eye, mul(v(cosf(a0) * cosf(b0), sinf(a0), cosf(a0) * sinf(b0)), radius));
				const V p01 = add(eye, mul(v(cosf(a0) * cosf(b1), sinf(a0), cosf(a0) * sinf(b1)), radius));
				const V p10 = add(eye, mul(v(cosf(a1) * cosf(b0), sinf(a1), cosf(a1) * sinf(b0)), radius));
				const V p11 = add(eye, mul(v(cosf(a1) * cosf(b1), sinf(a1), cosf(a1) * sinf(b1)), radius));
				corner(skyCorners, p00, 0.5f, 0.5f, c0[0], c0[1], c0[2], c0[3]);
				corner(skyCorners, p10, 0.5f, 0.5f, c1[0], c1[1], c1[2], c1[3]);
				corner(skyCorners, p11, 0.5f, 0.5f, c1[0], c1[1], c1[2], c1[3]);
				corner(skyCorners, p00, 0.5f, 0.5f, c0[0], c0[1], c0[2], c0[3]);
				corner(skyCorners, p11, 0.5f, 0.5f, c1[0], c1[1], c1[2], c1[3]);
				corner(skyCorners, p01, 0.5f, 0.5f, c0[0], c0[1], c0[2], c0[3]);
			}
		}
		const size_t n = skyCorners.size(); // each face both ways round (seen from inside, whichever way culls)
		for (size_t i = 0; i < n; i += 3) {
			const SmsTexCorner a = skyCorners[i], b = skyCorners[i + 1], c = skyCorners[i + 2];
			skyCorners.push_back(a), skyCorners.push_back(c), skyCorners.push_back(b);
		}
		api().models->draw_textured(&skyCorners[0], (int)skyCorners.size(), whiteTex, SMS_BLEND_ALPHA);
	}

	// gibs as models of their own, made once: each shape lit from above (its light turning with it), in four
	// shades; each gib one of them, placed, turned, stretched and sunk by its matrix
	static const int kShades = 4;
	SmsMesh gibMesh[64][kShades];
	std::vector<SmsCorner> gibShapeCorners[SHAPE_COUNT][kShades];
	bool gibMeshesMade = false, gibMeshesTried = false;
	V viewEye = V(), viewFwd = V();
	bool viewKnown = false;
	double secondViewAt = -10;
	void makeGibMeshes()
	{
		gibMeshesTried = true;
		const size_t shapeCount = sizeof shapes / sizeof shapes[0];
		if (!SMS_API_HAS(&api(), models) || !api().models->create || shapeCount > 64 || shapes[0].tris.empty())
			return;
		const V light = norm(v(0.35f, 0.85f, 0.4f));
		std::vector<SmsCorner> c;
		for (size_t sh = 0; sh < shapeCount; sh++)
			for (int k = 0; k < kShades; k++) {
				const float tint = 0.8f + 0.3f * k / (kShades - 1); // (a gib's own shade: 0.78 to 1.12)
				c.clear();
				const std::vector<Tri>& tris = shapes[sh].tris;
				for (size_t j = 0; j < tris.size(); j++) {
					const Tri& tr = tris[j];
					const V ps[3] = {tr.a, tr.b, tr.c}, ns[3] = {tr.na, tr.nb, tr.nc};
					for (int q = 0; q < 3; q++) {
						const V n = norm(ns[q]);
						// (its light turns with it: more even than the frame-by-frame light, so no side is left dark)
						const float lit = 0.55f + 0.38f * fmaxf(0.0f, dot(n, light)) + 0.2f * powf(fmaxf(0.0f, dot(n, light)), 24);
						const float t = lit * tint;
						SmsCorner k2;
						k2.x = ps[q].x, k2.y = ps[q].y, k2.z = ps[q].z;
						k2.r = (uint8_t)fminf(255.0f, tr.r * t + 40 * fmaxf(0.0f, lit - 0.9f));
						k2.g = (uint8_t)fminf(255.0f, tr.g * t), k2.b = (uint8_t)fminf(255.0f, tr.b2 * t), k2.a = 255;
						c.push_back(k2);
					}
				}
				gibMesh[sh][k] = c.empty() ? 0 : api().models->create(handle(), &c[0], (int)c.size());
				gibShapeCorners[sh][k] = c;
				if (!gibMesh[sh][k])
					return; // (none then: drawn as triangles each frame, as before)
			}
		gibMeshesMade = true;
	}
	// a gib's model (its colour's, else its shade's), and its corners
	SmsMesh gibModel(const Gib& g, const std::vector<SmsCorner>** corners = nullptr)
	{
		int shade = (int)((g.tint - 0.78f) / 0.34f * kShades);
		shade = shade < 0 ? 0 : shade >= kShades ? kShades - 1 : shade;
		if (corners)
			*corners = &gibShapeCorners[g.shape][shade];
		SmsMesh mesh = gibMesh[g.shape][shade];
		if (g.palette >= 0 && g.palette < (int)palettes.size()) {
			Palette& pp = palettes[g.palette];
			if (!pp.made && !makePalette(pp))
				pp.mesh[0] = 0;
			if (pp.mesh[g.shape]) {
				mesh = pp.mesh[g.shape];
				if (corners)
					*corners = &pp.corners[g.shape];
			}
		}
		return mesh;
	}

	// Gibs lying still near one another are drawn as one model (a group), made once of theirs where they lie: one
	// draw, not one each. One of them moving, washed, sinking or gone, the rest are drawn alone again till regrouped
	struct GibGroup {
		SmsMesh mesh; // 0 a free slot
		int made, members, seen;
		V mid;
		float r;
		bool tiny;
	};
	static const int kGroups = 96;
	GibGroup groups[kGroups] = {};
	int groupsMade = 0;
	void dropGroup(GibGroup& gr)
	{
		if (gr.mesh && api().models->destroy)
			api().models->destroy(handle(), gr.mesh);
		gr.mesh = 0;
	}
	void dropGroups()
	{
		for (int i = 0; i < kGroups; i++)
			dropGroup(groups[i]);
	}
	static bool lying(const Gib& g) { return g.resting && !g.stuck && g.life > 3.0f && g.placed; }
	// a bit so small that it is only a few pixels past 30 metres
	static bool tinyGib(const Gib& g) { return g.size * (g.shape == SHAPE_BIT ? 0.55f : 1.0f) <= 6.0f; }
	std::vector<int> grouping;
	size_t groupFrom = 0, groupNext = 0;
	void groupGibs()
	{
		for (int i = 0; i < kGroups; i++)
			groups[i].seen = 0;
		for (size_t i = 0; i < gibs.size(); i++) {
			Gib& g = gibs[i];
			if (g.group < 0)
				continue;
			GibGroup& gr = groups[g.group];
			if (!gr.mesh || gr.made != g.groupMade || !lying(g))
				g.group = -1;
			else
				gr.seen++;
		}
		for (int i = 0; i < kGroups; i++)
			if (groups[i].mesh && groups[i].seen != groups[i].members)
				dropGroup(groups[i]); // (its others find it gone below)
		if (!api().models->destroy)
			return;
		// one new group a tick at most: the first lying alone a moment, and those alone round it
		const double now = core().time();
		int free = -1;
		for (int i = 0; i < kGroups && free < 0; i++)
			if (!groups[i].mesh)
				free = i;
		if (free < 0 || gibs.empty() || tick % 2)
			return;
		groupFrom = groupNext;
		int tried = 0;
		for (size_t from = 0; from < gibs.size() && tried < 4; from++) {
			const size_t i = (groupFrom + from) % gibs.size(); // (each time from where it left off)
			const Gib& a   = gibs[i];
			if ((a.group >= 0 && groups[a.group].mesh && groups[a.group].made == a.groupMade) || !lying(a) || now - a.stillSince < 0.5)
				continue;
			tried++, groupNext = i + 1;
			const bool tiny = tinyGib(a);
			grouping.clear();
			size_t corners = 0;
			for (size_t j = 0; j < gibs.size() && grouping.size() < 48 && corners < 40000; j++) {
				const Gib& b = gibs[j];
				const GibGroup* bg = b.group >= 0 && groups[b.group].made == b.groupMade && groups[b.group].mesh ? &groups[b.group] : nullptr;
				if ((bg && bg->members > 11) || !lying(b) || now - b.stillSince < 0.5 || tinyGib(b) != tiny) // (small groups grow into one)
					continue;
				const V d = sub(b.p, a.p);
				if (dot(d, d) > 1000.0f * 1000.0f)
					continue;
				const std::vector<SmsCorner>* c;
				gibModel(b, &c);
				corners += c->size();
				grouping.push_back((int)j);
			}
			if (grouping.size() < 2)
				continue;
			gibCorners.clear(), gibCorners.reserve(corners);
			V mid = V();
			for (size_t j = 0; j < grouping.size(); j++)
				mid = add(mid, mul(gibs[grouping[j]].p, 1.0f / grouping.size()));
			float r = 0;
			for (size_t j = 0; j < grouping.size(); j++) {
				const Gib& b = gibs[grouping[j]];
				r = fmaxf(r, len(sub(b.p, mid)) + b.size * 3.5f);
				const std::vector<SmsCorner>* c;
				gibModel(b, &c);
				const float(*m)[4] = b.place;
				for (size_t q = 0; q < c->size(); q++) {
					SmsCorner k   = (*c)[q];
					const float x = k.x, y = k.y, z = k.z;
					k.x = m[0][0] * x + m[0][1] * y + m[0][2] * z + (m[0][3] - mid.x);
					k.y = m[1][0] * x + m[1][1] * y + m[1][2] * z + (m[1][3] - mid.y);
					k.z = m[2][0] * x + m[2][1] * y + m[2][2] * z + (m[2][3] - mid.z);
					gibCorners.push_back(k);
				}
			}
			GibGroup& gr = groups[free];
			gr.mesh      = gibCorners.empty() ? 0 : api().models->create(handle(), &gibCorners[0], (int)gibCorners.size());
			if (!gr.mesh)
				return;
			gr.made = ++groupsMade, gr.members = (int)grouping.size(), gr.mid = mid, gr.r = r, gr.tiny = tiny;
			for (size_t j = 0; j < grouping.size(); j++) {
				Gib& b = gibs[grouping[j]];
				if (b.group >= 0 && groups[b.group].made == b.groupMade)
					dropGroup(groups[b.group]); // (the small one it was in)
				b.group = free, b.groupMade = gr.made;
			}
			return;
		}
	}
	// how far tiny bits are drawn: 30 metres, further through a scope (they are bigger in it)
	float tinyReach()
	{
		float reach = 3000.0f;
		SmsCamera c = SmsCamera();
		c.size      = sizeof c;
		if (SMS_API_HAS(&api(), camera) && api().camera->get && api().camera->get(&c) && c.valid && c.fovy > 1 && c.fovy < 50)
			reach *= tanf(25.0f * kPi / 180) / tanf(c.fovy * 0.5f * kPi / 180);
		return reach;
	}
	void drawGibModels()
	{
		if (!gibMeshesTried && drawable())
			makeGibMeshes();
		if (!gibMeshesMade)
			return;
		groupGibs();
		if (gibs.empty() || !viewKnown)
			return;
		const float kFar = drawDistance(), small = fminf(kFar, tinyReach());
		const bool oneView = core().time() - secondViewAt > 1.0;
		for (int i = 0; i < kGroups; i++) {
			const GibGroup& gr = groups[i];
			if (!gr.mesh)
				continue;
			const V d = sub(gr.mid, viewEye);
			if (len(d) - gr.r > (gr.tiny ? small : kFar) || (oneView && dot(d, viewFwd) < -gr.r))
				continue;
			const float place[3][4] = {{1, 0, 0, gr.mid.x}, {0, 1, 0, gr.mid.y}, {0, 0, 1, gr.mid.z}};
			api().models->draw(gr.mesh, SMS_FRAME_WORLD, 0, place);
		}
		for (size_t i = 0; i < gibs.size(); i++) {
			Gib& g = gibs[i];
			if (g.group >= 0 && groups[g.group].mesh && groups[g.group].made == g.groupMade)
				continue; // (drawn with its group)
			const bool still = g.resting && !g.stuck && g.life > 3.0f;
			if (!still)
				g.placed = false;
			const V d       = sub(g.p, viewEye);
			const float past = tinyGib(g) ? small : kFar;
			const bool seen = dot(d, d) <= past * past && !(oneView && dot(d, viewFwd) < -g.size * 2);
			if (!seen && (!still || g.placed))
				continue;
			if (still && g.placed) { // at rest: where it was worked out
				api().models->draw(gibModel(g), SMS_FRAME_WORLD, 0, g.place);
				continue;
			}
			V p         = g.p;
			float angle = g.angle;
			if (bloodLate > 0 && !g.resting && !g.stuck) { // (on its way, since its last move)
				p = add(p, mul(g.vel, bloodLate)), angle += g.spin * bloodLate;
				p.y = fmaxf(p.y, g.floor + g.size * 0.6f);
			}
			const float c = cosf(angle), sn = sinf(angle), t = 1 - c;
			const V a = g.axis;
			const float m[3][3] = {{t * a.x * a.x + c, t * a.x * a.y - sn * a.z, t * a.x * a.z + sn * a.y},
			                       {t * a.x * a.y + sn * a.z, t * a.y * a.y + c, t * a.y * a.z - sn * a.x},
			                       {t * a.x * a.z - sn * a.y, t * a.y * a.z + sn * a.x, t * a.z * a.z + c}};
			const float fade  = fminf(1.0f, g.life / 3.0f);
			const float st[3] = {g.stretch.x * g.size, g.stretch.y * g.size, g.stretch.z * g.size};
			float place[3][4];
			for (int r = 0; r < 3; r++)
				for (int k = 0; k < 3; k++)
					place[r][k] = m[r][k] * st[k];
			place[0][3] = p.x, place[1][3] = p.y - g.size * 1.2f * (1 - fade), place[2][3] = p.z;
			if (still) {
				memcpy(g.place, place, sizeof place);
				g.placed = true, g.stillSince = core().time();
			}
			if (seen)
				api().models->draw(gibModel(g), SMS_FRAME_WORLD, 0, place);
		}
	}

	void drawScene(const SmsEvDrawScene& e)
	{
		jointFrame++;
		if (drawable())
			hellSky(e);
		if (drawable() && e.view == 0) { // his crazy eyes (the view known first: they look at it)
			viewEye = of(e.eye), viewKnown = true;
			psychoEyes(0, true);
		}
		drawEnemyGuns(e);
		if (!drawable() || (stains.empty() && drops.empty() && gibs.empty() && spots.empty() && holes.empty() && ghosts.empty() && clumps.empty() && soaked <= 0))
			return;
		const V right = v(e.view_mtx[0][0], e.view_mtx[0][1], e.view_mtx[0][2]);
		const V up = v(e.view_mtx[1][0], e.view_mtx[1][1], e.view_mtx[1][2]);
		const V eye = of(e.eye);
		const float kFar = drawDistance();
		// the way the view looks (its matrix's third row is backward): what is behind it is left out
		const V fwd = mul(norm(v(e.view_mtx[2][0], e.view_mtx[2][1], e.view_mtx[2][2])), -1.0f);
		if (e.view == 0)
			viewEye = eye, viewFwd = fwd, viewKnown = true;
		else
			secondViewAt = core().time(); // (co-op split screen: the gibs left in for both views)
		auto unseen = [&](V p, float r) {
			const V d = sub(p, eye);
			return dot(d, d) > kFar * kFar || dot(d, fwd) < -r;
		};
		// stains: wet and dark red, darker and duller as they dry, fading at the end
		// settled stains (grown, not fading) are built into a list of their own twice a second, or when the
		// stains change; only fresh and fading ones each frame
		const double now = core().time();
		if (now - settledAt > 0.5 || stains.size() != settledCount || now < settledAt) {
			settledAt = now, settledCount = stains.size();
			for (int k = 0; k < kTexCount; k++)
				settledCorners[k].clear();
			const float reach = kFar + 1500;
			for (size_t i = 0; i < stains.size(); i++) {
				Stain& s = stains[i];
				const V d = sub(s.p, eye);
				const bool grownUp = s.grow <= 0 || s.age >= s.grow;
				s.cached = grownUp && s.life - s.age > 6.0f && dot(d, d) < reach * reach;
				if (!s.cached)
					continue;
				const float half = s.size * 0.5f;
				const V ax = mul(s.t, half), ay = mul(cross(s.n, s.t), half);
				const float dry = fminf(1.0f, (s.age + 0.25f) / 40.0f), dk = 1.0f - 0.4f * dry;
				quad(settledCorners[s.tex], s.p, ax, ay, (uint8_t)(s.cr * dk), (uint8_t)(s.cg * dk + 4 * dry), (uint8_t)(s.cb * dk + 4 * dry),
				     (uint8_t)(255 * s.alpha));
			}
		}
		for (int k = 0; k < kTexCount; k++)
			if (!settledCorners[k].empty() && splatTex[k])
				api().models->draw_textured(&settledCorners[k][0], (int)settledCorners[k].size(), splatTex[k], SMS_BLEND_ALPHA);
		for (int k = 0; k < kTexCount; k++)
			texCorners[k].clear();
		for (size_t i = 0; i < stains.size(); i++) {
			const Stain& s = stains[i];
			if (s.cached || unseen(s.p, s.size))
				continue;
			const float grown = s.grow > 0 ? fminf(1.0f, sqrtf(s.age / s.grow)) : 1.0f;
			const float half = s.size * 0.5f * (0.35f + 0.65f * grown);
			const V ax = mul(s.t, half), ay = mul(cross(s.n, s.t), half);
			const float dry = fminf(1.0f, s.age / 40.0f);
			const float fade = fminf(1.0f, (s.life - s.age) / 5.0f);
			const float dk = 1.0f - 0.4f * dry; // darker and duller as it dries
			const uint8_t r = (uint8_t)(s.cr * dk), g = (uint8_t)(s.cg * dk + 4 * dry), b = (uint8_t)(s.cb * dk + 4 * dry);
			quad(texCorners[s.tex], s.p, ax, ay, r, g, b, (uint8_t)(255 * s.alpha * fade));
		}
		for (int k = 0; k < kTexCount; k++)
			if (!texCorners[k].empty() && splatTex[k])
				api().models->draw_textured(&texCorners[k][0], (int)texCorners[k].size(), splatTex[k], SMS_BLEND_ALPHA);
		// ghosts' wisps: glows drifting round each, rising and fading
		if (!ghosts.empty() && glowTex) {
			dropCorners.clear();
			const float t = (float)core().time();
			for (size_t i = 0; i < ghosts.size(); i++) {
				const Ghost& g = ghosts[i];
				SmsVec3 p;
				if (!g.dead || !game().object_position(g.o, &p) || unseen(of(p), 300))
					continue;
				float r, h;
				sizeOf(g.o, r, h);
				for (int k = 0; k < 7; k++) {
					const float u = fmodf(t * 0.35f + k / 7.0f + g.phase, 1.0f); // each rising, round and round
					const float a = g.phase + k * 0.9f + t * 0.8f;
					const V c = add(of(p), v(cosf(a) * r * 0.9f, h * (0.1f + 1.1f * u), sinf(a) * r * 0.9f));
					const float s = (10 + 8 * sinf(k + t * 2)) * (1 - u * 0.5f);
					quad(dropCorners, c, mul(right, s), mul(up, s), 200, 225, 255, (uint8_t)(160 * sinf(u * kPi)));
				}
			}
			if (!dropCorners.empty())
				api().models->draw_textured(&dropCorners[0], (int)dropCorners.size(), glowTex, SMS_BLEND_ADD);
		}
		// a rocket's mist: soft clouds, spreading, fading
		if (!mists.empty() && glowTex) {
			dropCorners.clear();
			for (size_t i = 0; i < mists.size(); i++) {
				const Mist& m = mists[i];
				if (unseen(m.p, m.size))
					continue;
				const float t = m.life / m.full; // 1 new, 0 gone
				quad(dropCorners, m.p, mul(right, m.size), mul(up, m.size), m.cr, m.cg, m.cb, (uint8_t)(150 * t * fminf(1.0f, (1 - t) * 8 + 0.3f)));
			}
			if (!dropCorners.empty())
				api().models->draw_textured(&dropCorners[0], (int)dropCorners.size(), glowTex, SMS_BLEND_ALPHA);
		}
		// bullet holes, where their joints are now
		if (!holes.empty() && holeTex) {
			dropCorners.clear();
			for (size_t i = 0; i < holes.size(); i++) {
				const Hole& h = holes[i];
				V at, out;
				if (!holePlace(h, at, out) || unseen(at, 50))
					continue;
				V t = norm(cross(out, fabsf(out.y) < 0.9f ? v(0, 1, 0) : v(1, 0, 0)));
				const V b = cross(out, t);
				const V ax = mul(norm(add(mul(t, cosf(h.turn)), mul(b, sinf(h.turn)))), h.size * 0.5f);
				const V ay = mul(cross(out, norm(ax)), h.size * 0.5f);
				quad(dropCorners, add(at, mul(out, 1.2f)), ax, ay, 255, 255, 255, 255);
			}
			if (!dropCorners.empty())
				api().models->draw_textured(&dropCorners[0], (int)dropCorners.size(), holeTex, SMS_BLEND_ALPHA);
		}
		// blood on Mario: each spot where its body point is now, a little off his skin
		SmsObject mario;
		if (!spots.empty() && !marioHidden && !firstPerson() && marioJoints(mario)) { // (not in first person: on the view)
			for (int k = 0; k <= kSplats; k++)
				texCorners[k].clear();
			for (size_t i = 0; i < spots.size(); i++) {
				const Spot& sp = spots[i];
				V at, out;
				if (!bodyPoint(mario, sp.point, at, out))
					break;
				V t = cross(out, fabsf(out.y) < 0.9f ? v(0, 1, 0) : v(1, 0, 0));
				t = norm(t);
				const V b2 = cross(out, t);
				const V ax = mul(norm(add(mul(t, cosf(sp.angle)), mul(b2, sinf(sp.angle)))), sp.size * 0.5f);
				const V ay = mul(cross(out, norm(ax)), sp.size * 0.5f);
				const float dry = fminf(1.0f, sp.age / 40.0f), fade = fminf(1.0f, (stainLife() - sp.age) / 5.0f);
				const float dk = 1.0f - 0.35f * dry; // darker as it dries
				quad(texCorners[sp.tex], add(at, mul(out, 0.9f)), ax, ay, (uint8_t)(sp.cr * dk), (uint8_t)(sp.cg * dk), (uint8_t)(sp.cb * dk),
				     (uint8_t)(235 * fade));
			}
			for (int k = 0; k < kSplats; k++)
				if (!texCorners[k].empty())
					api().models->draw_textured(&texCorners[k][0], (int)texCorners[k].size(), splatTex[k], SMS_BLEND_ALPHA);
		}
		drawClumps(eye);
		drawPaint(eye);
		// drops: round, turned to the view, stretched a little along their fall
		dropCorners.clear();
		for (size_t i = 0; i < drops.size(); i++) {
			const Drop& d = drops[i];
			if (unseen(d.p, 30))
				continue;
			const V at = bloodLate <= 0 ? d.p : d.lands >= 0 && d.lands <= bloodLate ? d.landAt : dropAt(d, bloodLate, 0);
			const float s = d.size * 0.5f;
			quad(dropCorners, at, mul(right, s), mul(up, s * (1 + fminf(1.5f, fabsf(d.vel.y) / 2000.0f))), d.cr, d.cg, d.cb, 235);
		}
		if (!dropCorners.empty())
			api().models->draw_textured(&dropCorners[0], (int)dropCorners.size(), dropTex, SMS_BLEND_ALPHA);
		// gibs: turned about their axis, lit from above
		gibCorners.clear();
		const V light = norm(v(0.35f, 0.85f, 0.4f));
		for (size_t i = 0; i < gibs.size(); i++) {
			const Gib& g = gibs[i];
			if (gibMeshesMade || unseen(g.p, g.size * 2)) // (drawn as models in the tick when they could be made)
				continue;
			// a rotation about g.axis by g.angle (Rodrigues)
			const float c = cosf(g.angle), s = sinf(g.angle), t = 1 - c;
			const V a = g.axis;
			const float m[3][3] = {{t * a.x * a.x + c, t * a.x * a.y - s * a.z, t * a.x * a.z + s * a.y},
			                       {t * a.x * a.y + s * a.z, t * a.y * a.y + c, t * a.y * a.z - s * a.x},
			                       {t * a.x * a.z - s * a.y, t * a.y * a.z + s * a.x, t * a.z * a.z + c}};
			auto turn = [&](V p) { return v(m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z, m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z,
				                            m[2][0] * p.x + m[2][1] * p.y + m[2][2] * p.z); };
			const float fade = fminf(1.0f, g.life / 3.0f);
			const std::vector<Tri>& tris = shapes[g.shape].tris;
			for (size_t j = 0; j < tris.size(); j++) {
				const Tri& tr = tris[j];
				SmsCorner k;
				k.a = 255;
				const V ps[3] = {tr.a, tr.b, tr.c}, ns[3] = {tr.na, tr.nb, tr.nc};
				for (int q = 0; q < 3; q++) {
					const V n = turn(norm(v(ns[q].x / g.stretch.x, ns[q].y / g.stretch.y, ns[q].z / g.stretch.z)));
					const float lit = 0.38f + 0.52f * fmaxf(0.0f, dot(n, light)) + 0.25f * powf(fmaxf(0.0f, dot(n, norm(add(light, norm(sub(eye, g.p)))))), 24); // wet shine
					const float sh = lit * g.tint;
					k.r = (uint8_t)fminf(255.0f, tr.r * sh + 40 * fmaxf(0.0f, lit - 0.9f)), k.g = (uint8_t)fminf(255.0f, tr.g * sh), k.b = (uint8_t)fminf(255.0f, tr.b2 * sh);
					// a gib fading out sinks into the ground
					const V sp = v(ps[q].x * g.stretch.x, ps[q].y * g.stretch.y, ps[q].z * g.stretch.z);
					const V p = add(add(mul(turn(sp), g.size), g.p), v(0, -g.size * 1.2f * (1 - fade), 0));
					k.x = p.x, k.y = p.y, k.z = p.z;
					gibCorners.push_back(k);
				}
			}
		}
		if (!gibCorners.empty())
			api().models->draw_triangles(&gibCorners[0], (int)gibCorners.size());
	}

	// His psychotic eyes: 3D eyeballs over his own (bulging a little out of them), each a picture turned to where
	// it looks: a pinprick pupil in a pale ring, red veins in from the back. They stare at you (the camera),
	// darting about now and then, trembling, twitching, their pupils shrinking and widening; never blinking.
	struct PsychoEye {
		V c, u, w, n;       // its middle and its socket's axes (across, up, out), in his rest pose's units
		float ru, rw, rn;    // how far each way
		V look;              // where it looks, in the socket's axes (smoothed)
		V dart;              // a dart away from the camera now
		float dartIn, pupil, pupilWant, twitch, twitchIn;
		SmsTexture tex;
		float texPupil;      // the pupil drawn in its picture
	};
	PsychoEye eyes[2];
	bool eyesMade = false;
	std::vector<SmsTexCorner> eyeCorners, glintCorners;
	std::vector<SmsCorner> lidCorners;
	float lid = 0, blinkIn = 3, blinkT = -1; // a blink: how far closed now, till the next, how far into it
	static const int kEyeTexW = 128, kEyeTexH = 64;
	static constexpr float kEyeTexReach = 1.95f; // the picture's rows reach this far round from the pupil (radians)
	void eyePicture(PsychoEye& e, int side)
	{
		std::vector<uint8_t> px(kEyeTexW * kEyeTexH * 4);
		uint32_t keep = gSeed;
		gSeed = side ? 0xE7E1u : 0xE7E2u;
		struct Vein {
			float u, bend, reach, width;
		};
		std::vector<Vein> veins;
		for (int k = 0; k < 18; k++)
			veins.push_back({frand(), frange(-0.06f, 0.06f), frange(0.32f, 0.62f), frange(0.006f, 0.014f)});
		const float pupil = e.pupil;
		for (int y = 0; y < kEyeTexH; y++)
			for (int x = 0; x < kEyeTexW; x++) {
				const float v = (y + 0.5f) / kEyeTexH, u = (x + 0.5f) / kEyeTexW;
				const float th = v * kEyeTexReach; // round from the pupil
				float r, g, b;
				const float iris = 0.30f, limbus = 0.34f;
				if (th < pupil) // the pupil
					r = 5, g = 3, b = 3;
				else if (th < iris) { // a pale, icy grey-green iris, streaked toward the pupil
					const float streak = 0.75f + 0.25f * sinf(u * 2 * kPi * 23 + sinf(u * 2 * kPi * 7) * 2);
					const float t = (th - pupil) / (iris - pupil);
					r = (120 + 50 * t) * streak, g = (140 + 45 * t) * streak, b = (125 + 35 * t) * streak;
					if (t < 0.15f) // a dark ring round the pupil
						r *= 0.6f, g *= 0.6f, b *= 0.6f;
				} else if (th < limbus) // its dark rim
					r = 40, g = 45, b = 40;
				else { // the white: yellowish, pinker and redder toward the back, its veins in from there
					const float t = fminf(1.0f, (th - limbus) / (kEyeTexReach - limbus));
					r = 238 - 10 * t, g = 228 - 90 * t * t, b = 205 - 80 * t * t;
					for (size_t k = 0; k < veins.size(); k++) {
						const Vein& vn = veins[k];
						if (v < vn.reach)
							continue;
						float du = u - (vn.u + vn.bend * (1.0f - v) * 3 + 0.004f * sinf(v * 18 + k * 1.7f));
						du -= floorf(du + 0.5f);
						const float wdt = vn.width * (0.25f + 0.9f * (v - vn.reach) / (1.0f - vn.reach));
						if (fabsf(du) < wdt) {
							const float k2 = 1.0f - fabsf(du) / wdt;
							r = r * (1 - k2) + 175 * k2, g = g * (1 - k2) + 20 * k2, b = b * (1 - k2) + 28 * k2;
						}
					}
				}
				uint8_t* o = &px[(y * kEyeTexW + x) * 4];
				o[0] = (uint8_t)fminf(255.0f, r), o[1] = (uint8_t)fminf(255.0f, g), o[2] = (uint8_t)fminf(255.0f, b), o[3] = 255;
			}
		gSeed = keep;
		if (!e.tex)
			e.tex = api().models->texture_create(handle(), &px[0], kEyeTexW, kEyeTexH);
		else
			api().models->texture_update(handle(), e.tex, &px[0]);
		e.texPupil = pupil;
	}
	void makeEyes()
	{
		eyesMade = true;
		// over his own eyes (ma_mdl1 at rest: their middles and the way they face, worked out by tools/psycho_face.py's
		// look at them), a little bigger than them, bulging out past them
		const float kC[2][3] = {{8.5f, 113.5f, 16.25f}, {-8.5f, 113.5f, 16.28f}};
		const float kN[2][3] = {{0.466f, 0.082f, 0.881f}, {-0.455f, 0.089f, 0.886f}};
		for (int side = 0; side < 2; side++) {
			PsychoEye& e = eyes[side];
			e.n = norm(v(kN[side][0], kN[side][1], kN[side][2]));
			e.u = norm(cross(v(0, 1, 0), e.n));
			e.w = cross(e.n, e.u);
			// (a fifth smaller than his own eyes' ovals, bulging out only a little past them)
			e.ru = 0.8f * 7.6f / fmaxf(0.5f, fabsf(e.u.x)), e.rw = 0.8f * 10.0f, e.rn = 4.2f;
			e.c = sub(v(kC[side][0], kC[side][1], kC[side][2]), mul(e.n, 1.2f));
			e.look = v(0, 0, 1), e.dart = v(0, 0, 0), e.dartIn = 1, e.pupil = 0.07f, e.pupilWant = 0.07f, e.twitch = 0, e.twitchIn = frange(2, 5);
			e.tex = 0;
			eyePicture(e, side);
		}
	}
	// a point of his rest pose into the world, by his face joint's matrix now
	static V restToWorld(const float m[3][4], V p)
	{
		const V rel = sub(p, kHeadAt);
		const V l = v(dot(rel, kHeadX), dot(rel, kHeadY), dot(rel, kHeadZ));
		return v(m[0][0] * l.x + m[0][1] * l.y + m[0][2] * l.z + m[0][3], m[1][0] * l.x + m[1][1] * l.y + m[1][2] * l.z + m[1][3],
		         m[2][0] * l.x + m[2][1] * l.y + m[2][2] * l.z + m[2][3]);
	}
	// a point of the world into his rest pose (the matrix a turn and an even scale)
	static V worldToRest(const float m[3][4], V p)
	{
		const V d = v(p.x - m[0][3], p.y - m[1][3], p.z - m[2][3]);
		const V cx = v(m[0][0], m[1][0], m[2][0]), cy = v(m[0][1], m[1][1], m[2][1]), cz = v(m[0][2], m[1][2], m[2][2]);
		const float sx = dot(cx, cx), sy = dot(cy, cy), sz = dot(cz, cz);
		const V l = v(dot(d, cx) / sx, dot(d, cy) / sy, dot(d, cz) / sz);
		return add(kHeadAt, add(add(mul(kHeadX, l.x), mul(kHeadY, l.y)), mul(kHeadZ, l.z)));
	}
	// (draw: the drawing, in SMS_EV_DRAW_SCENE; else the tick's: where they look, the pupils, the blinks)
	void psychoEyes(float dt, bool draw = false)
	{
		if (!psychoMesh || marioHidden || !config().get_int(handle(), "psycho_face", 1) || firstPerson() || !viewKnown)
			return;
		SmsObject mario = parts->player_part(SMS_PARTS_MARIO);
		float m[3][4];
		if (!mario || !parts->joint(mario, kFaceJoint, m))
			return;
		if (!eyesMade)
			makeEyes();
		const V eyeAt = worldToRest(m, viewEye);
		const V light = norm(v(0.35f, 0.85f, 0.4f));
		eyeCorners.clear();
		glintCorners.clear();
		lidCorners.clear();
		for (int side = 0; side < 2; side++) {
			PsychoEye& e = eyes[side];
			if (!e.tex)
				continue;
			if (!draw) {
			// blinking: both together, quick (now and then twice), a while apart (he stares)
			if (side == 0) {
				blinkIn -= dt;
				if (blinkIn <= 0)
					blinkT = 0, blinkIn = frand() < 0.2f ? 0.35f : frange(2.5f, 7.0f);
				if (blinkT >= 0) {
					blinkT += dt;
					const float k = blinkT / 0.2f;
					lid = k < 0.5f ? k * 2 : k < 1.0f ? (1.0f - k) * 2 : 0.0f;
					if (k >= 1.0f)
						blinkT = -1;
				}
			}
			// where it wants to look: at you, with a dart away now and then, a tremor, a twitch
			e.dartIn -= dt;
			if (e.dartIn <= 0) {
				const bool away = frand() < 0.35f;
				e.dart = away ? v(frange(-0.5f, 0.5f), frange(-0.35f, 0.35f), 0) : v(0, 0, 0);
				e.dartIn = away ? frange(0.25f, 0.7f) : frange(0.6f, 2.2f);
				if (side == 0) // (both together, mostly)
					eyes[1].dart = e.dart, eyes[1].dartIn = e.dartIn + frange(-0.05f, 0.05f);
			}
			e.twitchIn -= dt;
			if (e.twitchIn <= 0)
				e.twitch = 0.35f, e.twitchIn = frange(2.5f, 7.0f);
			e.twitch = fmaxf(0.0f, e.twitch - dt);
			const V to = norm(sub(eyeAt, e.c));
			V want = v(dot(to, e.u), dot(to, e.w), dot(to, e.n));
			if (want.z < 0.2f)
				want.z = 0.2f;
			want = norm(add(norm(want), e.dart));
			const float tremor = 0.012f + (e.twitch > 0 ? 0.09f : 0.0f);
			want = norm(add(want, v(frange(-tremor, tremor), frange(-tremor, tremor), 0)));
			// held within its socket: up to about 40 degrees off straight out
			if (want.z < 0.76f) {
				const float k = sqrtf((1 - 0.76f * 0.76f) / fmaxf(1e-4f, want.x * want.x + want.y * want.y));
				want = v(want.x * k, want.y * k, 0.76f);
			}
			e.look = norm(add(e.look, mul(sub(want, e.look), fminf(1.0f, dt * 22.0f)))); // (quick: darting)
			// its pupil: a pinprick mostly, widening now and then (worse when it twitches)
			if (frand() < dt * 0.6f)
				e.pupilWant = frand() < 0.7f ? frange(0.05f, 0.08f) : frange(0.12f, 0.17f);
			const float pw = e.twitch > 0 ? 0.04f : e.pupilWant;
			e.pupil += (pw - e.pupil) * fminf(1.0f, dt * 6.0f);
			if (fabsf(e.pupil - e.texPupil) > 0.008f)
				eyePicture(e, side);
			continue;
			}
			// the eyeball: rows round from straight out, each corner's picture by how far it is round from where it
			// looks (and which way about it)
			const int kRings = 10, kAround = 20;
			const float maxTh = 1.6f;
			const V lk = e.look;
			const V a1 = norm(cross(fabsf(lk.y) < 0.9f ? v(0, 1, 0) : v(1, 0, 0), lk)), a2 = cross(lk, a1);
			auto corner = [&](int ring, int k, SmsTexCorner& o) {
				const float th = maxTh * ring / kRings, ph = 2 * kPi * k / kAround;
				const V d = v(sinf(th) * cosf(ph), sinf(th) * sinf(ph), cosf(th)); // in the socket's axes
				const V rest = add(e.c, add(add(mul(e.u, d.x * e.ru), mul(e.w, d.y * e.rw)), mul(e.n, d.z * e.rn)));
				const V wp = restToWorld(m, rest);
				const float round = acosf(fmaxf(-1.0f, fminf(1.0f, dot(d, lk))));
				float az = atan2f(dot(d, a2), dot(d, a1)) / (2 * kPi);
				if (az < 0)
					az += 1;
				o.x = wp.x, o.y = wp.y, o.z = wp.z;
				o.u = az, o.v = fminf(0.999f, round / kEyeTexReach);
				// lit: its normal in the world (the rest normal carried by the matrix)
				const V nr = norm(add(add(mul(e.u, d.x / e.ru), mul(e.w, d.y / e.rw)), mul(e.n, d.z / e.rn)));
				const V nw = norm(sub(restToWorld(m, add(rest, nr)), wp));
				const float lit = 0.55f + 0.45f * fmaxf(0.0f, dot(nw, light));
				o.r = o.g = o.b = (uint8_t)(255 * fminf(1.0f, lit));
				o.a = 255;
			};
			for (int ring = 0; ring < kRings; ring++)
				for (int k = 0; k < kAround; k++) {
					SmsTexCorner q[4];
					corner(ring, k, q[0]), corner(ring, k + 1, q[1]), corner(ring + 1, k + 1, q[2]), corner(ring + 1, k, q[3]);
					// the seam where its picture wraps round: the corners on the near side of it
					float lo = 1, hi = 0;
					for (int j = 0; j < 4; j++)
						lo = fminf(lo, q[j].u), hi = fmaxf(hi, q[j].u);
					if (hi - lo > 0.5f)
						for (int j = 0; j < 4; j++)
							if (q[j].u < 0.5f)
								q[j].u += 1;
					const int order[6] = {0, 1, 2, 0, 2, 3};
					for (int j = 0; j < 6; j++)
						eyeCorners.push_back(q[order[j]]);
				}
			if (!eyeCorners.empty())
				api().models->draw_textured(&eyeCorners[0], (int)eyeCorners.size(), e.tex, SMS_BLEND_SOLID);
			eyeCorners.clear();
			// its lid coming down over it (a blink): his skin, a shell over the top of it to the lid's edge, dark
			// lashes along that edge
			if (lid > 0.02f) {
				const int kDown = 8, kAcross = 12;
				const float reach = lid * 3.0f; // (down past its middle: closed)
				auto lidAt = [&](int i, int j, V& wp, float& lit) {
					const float a = reach * i / kDown, b = kPi * j / kAcross;
					const V d = v(sinf(a) * cosf(b), cosf(a), sinf(a) * sinf(b));
					const V rest = add(e.c, add(add(mul(e.u, d.x * e.ru * 1.07f), mul(e.w, d.y * e.rw * 1.07f)), mul(e.n, d.z * e.rn * 1.12f)));
					wp = restToWorld(m, rest);
					const V nr = norm(add(add(mul(e.u, d.x / e.ru), mul(e.w, d.y / e.rw)), mul(e.n, d.z / e.rn)));
					const V nw = norm(sub(restToWorld(m, add(rest, nr)), wp));
					lit = 0.5f + 0.5f * fmaxf(0.0f, dot(nw, light));
				};
				for (int i = 0; i < kDown; i++)
					for (int j = 0; j < kAcross; j++) {
						V q[4];
						float l[4];
						lidAt(i, j, q[0], l[0]), lidAt(i, j + 1, q[1], l[1]), lidAt(i + 1, j + 1, q[2], l[2]), lidAt(i + 1, j, q[3], l[3]);
						const bool edge = i == kDown - 1;
						const int order[6] = {0, 1, 2, 0, 2, 3};
						for (int k = 0; k < 6; k++) {
							const int o = order[k];
							SmsCorner c;
							c.x = q[o].x, c.y = q[o].y, c.z = q[o].z, c.a = 255;
							const bool lash = edge && (o == 2 || o == 3);
							c.r = (uint8_t)((lash ? 50 : 250) * l[o]), c.g = (uint8_t)((lash ? 28 : 190) * l[o]), c.b = (uint8_t)((lash ? 22 : 150) * l[o]);
							lidCorners.push_back(c);
						}
					}
			}
			// a wet glint: where the light would shine back at you
			{
				const V cw = restToWorld(m, e.c);
				const V tow = norm(sub(viewEye, cw));
				const V h = norm(add(tow, light));
				const V gp = add(cw, mul(h, e.rn * 1.05f));
				const V side1 = norm(cross(tow, v(0, 1, 0))), up1 = cross(side1, tow);
				const float gs = 1.1f;
				quad(glintCorners, gp, mul(side1, gs), mul(up1, gs), 255, 255, 255, 230);
			}
		}
		if (!glintCorners.empty() && glowTex && lid < 0.5f)
			api().models->draw_textured(&glintCorners[0], (int)glintCorners.size(), glowTex, SMS_BLEND_ADD);
		if (!lidCorners.empty())
			api().models->draw_triangles(&lidCorners[0], (int)lidCorners.size());
	}

	// his psychotic face over his own, where his face joint is now (not in first person, nor once he has burst)
	void psychoFace()
	{
		if (!psychoMesh || marioHidden || !config().get_int(handle(), "psycho_face", 1) || firstPerson())
			return;
		// (the grin is no more: Allebale wants his own mouth, the eyes alone crazy)
	}
	bool firstPerson()
	{
		if (!SMS_API_HAS(&api(), held_fludd) || api().held_fludd->magic != SMS_HELD_FLUDD_MAGIC ||
		    !SMS_API_HAS(api().held_fludd, get_state))
			return false;
		SmsHeldFluddState st;
		memset(&st, 0, sizeof st);
		st.size = sizeof st;
		return api().held_fludd->get_state(&st) && st.first_person;
	}

	// hurt (any hit: a stomp, water, a shot) or thrown against a wall in the last few seconds
	std::vector<std::pair<SmsObject, double> > hurtTimes;
	void hurt(SmsObject o)
	{
		for (size_t i = 0; i < hurtTimes.size(); i++)
			if (hurtTimes[i].first == o) {
				hurtTimes[i].second = core().time();
				return;
			}
		if (hurtTimes.size() >= 128)
			hurtTimes.erase(hurtTimes.begin());
		hurtTimes.push_back(std::make_pair(o, core().time()));
	}
	bool hurtLately(const Watched& w)
	{
		const double now = core().time();
		if (w.hitWall > 0 && now - w.hitWall < 3.0)
			return true;
		for (size_t i = 0; i < hurtTimes.size(); i++)
			if (hurtTimes[i].first == w.o)
				return now - hurtTimes[i].second < 4.0;
		return false;
	}
	// each kind of enemy's own speed setting (its class, actor->class_name), else the one for all
	struct Kind {
		const char* key;
		const char* name;
		const char* classes[5];
	};
	static const Kind* kinds(int& count)
	{
		static const Kind k[] = {
		    {"speed_stu", "Strollin' Stus", {"THamuKuri", "TDangoHamuKuri", "TFireHamuKuri", "TDoroHamuKuri", nullptr}},
		    {"speed_flying_stu", "Flying Stus", {"THaneHamuKuri", nullptr}},
		    {"speed_swoopin_stu", "Swoopin' Stus", {"TNameKuri", "TDiffusionNameKuri", nullptr}},
		    {"speed_pokey", "Pokeys", {"TSamboHead", "THanaSambo", nullptr}},
		    {"speed_blooper", "Bloopers", {"TGesso", "TSurfGesso", "TLandGesso", "TMameGesso", nullptr}},
		    {"speed_spider", "Spiders", {"TKumokun", nullptr}},
		    {"speed_cataquack", "Cataquacks", {"TPoiHana", "TPoiHanaRed", "TSleepPoiHana", nullptr}},
		    {"speed_electrokoopa", "Electrokoopas", {"TElecNokonoko", nullptr}},
		    {"speed_klamber", "Klambers", {"TAmiNoko", nullptr}},
		    {"speed_pondskater", "Pondskaters", {"TAmenbo", nullptr}},
		    {"speed_boo", "Boos", {"TTelesa", nullptr}},
		    {"speed_bobomb", "Bob-ombs", {"TBombHei", nullptr}},
		    {"speed_piranha", "Piranha Plants", {"TPakkun", nullptr}},
		    {"speed_other", "Other enemies", {nullptr}},
		};
		count = (int)(sizeof k / sizeof k[0]);
		return k;
	}
	std::vector<std::string> classesSaid;
	int kindOf(SmsObject o)
	{
		int n;
		const Kind* k = kinds(n);
		const char* cls = SMS_API_HAS(&api(), actor) && api().actor->size >= offsetof(SmsActorApi, class_name) + sizeof(void*) &&
		                          api().actor->class_name
		                      ? api().actor->class_name(o)
		                      : nullptr;
		int found = n - 1; // (other enemies)
		for (int i = 0; cls && i < n - 1 && found == n - 1; i++)
			for (int c = 0; c < 5 && k[i].classes[c]; c++)
				if (!strcmp(cls, k[i].classes[c]))
					found = i;
		if (cls && *cls && std::find(classesSaid.begin(), classesSaid.end(), std::string(cls)) == classesSaid.end() &&
		    classesSaid.size() < 40) {
			classesSaid.push_back(cls);
			info("an enemy of class %s: its speed setting %s", cls, k[found].name);
		}
		return found;
	}
	// its "move faster" pick: its kind's own, or (that one "As all enemies") the one for all
	int speedOf(Watched& w)
	{
		if (w.kind < 0)
			w.kind = kindOf(w.o);
		int n;
		const Kind* k = kinds(n);
		const int own = config().get_int(handle(), k[w.kind].key, 0);
		return own <= 0 ? config().get_int(handle(), "enemy_speed", 6) : own - 1;
	}
	Watched* watchedOf(SmsObject o)
	{
		for (size_t i = 0; i < watched.size(); i++)
			if (watched[i].o == o)
				return &watched[i];
		return nullptr;
	}
	// a watched enemy dies: it bursts where it is (or where it hit the wall, just now), and its own body (the
	// game's squashed one against a wall) is left out
	void gibWatched(Watched& w, bool hide = false)
	{
		w.burst = true;
		guns.died((uintptr_t)w.o, ev(w.vel));
		info("an enemy burst (%s)", w.hitWall > 0 && core().time() - w.hitWall < 3.0 ? "against a wall"
		                             : hide ? "shot by FLUDD Weapons" : "dead without the game's defeat event");
		const bool wall = w.hitWall > 0 && core().time() - w.hitWall < 3.0;
		const ShotNote* note = lastShot(w.o, 0.8);
		burst(wall ? w.wallAt : w.at, w.r, w.h, false, w.o, note && note->weapon == 3 ? GORE_ROCKET : GORE_PLAIN);
		tearApart(w.o, w.r);
	}
	bool partsHas(size_t at) const { return parts && parts->size >= at + sizeof(void*); }
	void tearApart(SmsObject o, float radius)
	{
		if (!o)
			return;
		dropHoles(o);
		for (size_t i = 0; i < torn.size(); i++)
			if (torn[i].o == o)
				return;
		Torn t = Torn();
		t.o = o, t.r = radius, t.next = 0;
		const double now = core().time();
		if (partsHas(offsetof(SmsPartsApi, hide_joint)) && parts->hide_joint && parts->joint_count && parts->joint_name) {
			const int n = parts->joint_count(o);
			for (int i = 1; i < n; i++) // (not the root: the whole of it)
				if (const char* name = parts->joint_name(o, i))
					t.joints.push_back(name);
			for (size_t i = t.joints.size(); i > 1; i--) // in a random order
				std::swap(t.joints[i - 1], t.joints[(size_t)(frand() * i) % i]);
			if (t.joints.size() > 9)
				t.joints.resize(9);
			if (partsHas(offsetof(SmsPartsApi, freeze_anim)) && parts->freeze_anim)
				t.frozen = parts->freeze_anim(o, 1) != 0;
		}
		t.nextAt = now + 0.03, t.hideAt = now + 0.06 * t.joints.size() + 0.08, t.until = now + 4.0;
		torn.push_back(t);
	}
	void tearTick()
	{
		const double now = core().time();
		for (size_t i = 0; i < torn.size();) {
			Torn& t = torn[i];
			const PaletteScope pal(*this, t.next < t.joints.size() && now >= t.nextAt ? t.o : 0); // (its colours)
			while (t.next < t.joints.size() && now >= t.nextAt) { // the next joint torn off
				float m[3][4];
				const char* name = t.joints[t.next].c_str();
				if (parts->joint(t.o, name, m)) {
					const V at = v(m[0][3], m[1][3], m[2][3]);
					spurt(at, v(0, 1, 0), 0.9f, (int)(10 * amount()), 1100, 8);
					for (int k = 0; k < 2; k++) {
						V d = randDir();
						d.y = fabsf(d.y) + 0.3f;
						gib(at, mul(norm(d), frange(350, 900)), frange(6, 11) * fminf(3.0f, fmaxf(0.7f, t.r / 60.0f)), (int)(frand() * 3));
					}
				}
				parts->hide_joint(t.o, name, 1);
				t.next++, t.nextAt += 0.06;
			}
			if (!t.hidden && now >= t.hideAt) { // what is left out of sight
				t.hidden = true;
				if (api().actor->set_model_scale)
					api().actor->set_model_scale(t.o, 0.001f);
			}
			if (now >= t.until) { // as it was (a new one may come in its place)
				for (size_t k = 0; k < t.joints.size(); k++)
					parts->hide_joint(t.o, t.joints[k].c_str(), 0);
				if (t.frozen)
					parts->freeze_anim(t.o, 0);
				if (setBite())
					setBite()(t.o, nullptr);
				if (api().actor->set_model_scale)
					api().actor->set_model_scale(t.o, 1.0f);
				torn.erase(torn.begin() + i);
				continue;
			}
			i++;
		}
	}
	int alertTick = 0, alertWas = -1, speedWas = -1;
	void watchEnemies(float dt)
	{
		if (!marioHere || !SMS_API_HAS(&api(), actor) || !api().actor->near || !api().actor->flags || !game().object_type)
			return;
		for (size_t i = 0; i < watched.size(); i++)
			watched[i].seen = false;
		static SmsObject found[256];
		SmsVec3 c = to3(marioAt);
		const int n = std::min(256, api().actor->near(&c, 5000.0f, 0, found, 256));
		bossesNow.clear();
		// more alert: each kind's search parameters (once a second; a stage's own ones are new)
		const bool alertNow = ++alertTick % 60 == 1 &&
		                      api().actor->size >= offsetof(SmsActorApi, set_alertness) + sizeof(void*) && api().actor->set_alertness;
		const int alertPick = config().get_int(handle(), "enemy_alert", 3);
		const float alertBy = alertPick == 1 ? 2.0f : alertPick == 2 ? 3.0f : alertPick == 3 ? 5.0f : 1.0f;
		const int speedPick = config().get_int(handle(), "enemy_speed", 6);
		if (alertPick != alertWas || speedPick != speedWas)
			alertWas = alertPick, speedWas = speedPick, alertTick = 0; // (changed: at once)
		for (int i = 0; i < n; i++) {
			if (game().object_type(found[i]) & SMS_ACTOR_BOSS)
				bossesNow.push_back(found[i]);
			if (!(game().object_type(found[i]) & SMS_ACTOR_ENEMY))
				continue;
			if (alertNow && (alertBy != 1.0f || alertPick == 0))
				api().actor->set_alertness(found[i], alertBy);
			// faster: their animations too (the moves that wait for them: a Pokey's jumps, a Blooper's steps)
			if (alertNow && api().actor->size >= offsetof(SmsActorApi, set_anim_speed) + sizeof(void*) &&
			    api().actor->set_anim_speed && !corpseOf(found[i]) && !isTorn(found[i])) {
				static const float kAnim[] = {1.0f, 1.25f, 1.5f, 2.0f, 2.5f, 3.0f, 4.0f};
				Watched* fw = watchedOf(found[i]);
				const int f = fw ? speedOf(*fw) : config().get_int(handle(), "enemy_speed", 6);
				api().actor->set_anim_speed(found[i], kAnim[f < 0 ? 0 : f > 6 ? 6 : f]);
			}
			SmsVec3 p;
			if (!game().object_position(found[i], &p))
				continue;
			Watched* w = watchedOf(found[i]);
			if (!w) {
				Watched nw = Watched();
				nw.o = found[i], nw.at = of(p), nw.vel = v(0, 0, 0), nw.burst = false, nw.seen = true;
				sizeOf(found[i], nw.r, nw.h);
				if (watched.size() >= 400)
					watched.erase(watched.begin());
				watched.push_back(nw);
				continue;
			}
			w->seen = true;
			V now = of(p);
			// faster: on along the way it went since it was last seen, by that much more (not through walls)
			const int fast = speedOf(*w);
			// moved on every tick (smooth), the walls and ground looked for every other tick (half the enemies
			// each tick), looking two ticks ahead; the tick between goes by that look
			const V ownMove = now; // (where the game itself moved it: its speed for the wall hits, not the push)
			const bool fastTick = !config().get_int(handle(), "enemy_speed_half", 1) ||
			                      ((uint32_t)((uintptr_t)w->o >> 3) + (uint32_t)tick) % 2 == 0;
			// the game took last tick's push back (moved it back by about as much): an enemy the game puts in
			// its place each tick (hopping, swaying, a Pokey); pushed it shakes, so after a few such it is left alone
			const V ownStep = v(now.x - w->at.x, 0, now.z - w->at.z);
			const float pushed2 = dot(w->lastPush, w->lastPush);
			if (pushed2 > 1.0f) {
				if (dot(ownStep, w->lastPush) < -0.5f * pushed2) {
					if (++w->undone >= 3 && !w->noPush) {
						w->noPush = true;
						info("an enemy the game holds in place each tick: not pushed faster (its animations only)");
					}
				} else if (w->undone > 0)
					w->undone--;
			}
			w->lastPush = V();
			if (fast > 0 && !w->noPush && api().actor->set_position && !corpseOf(w->o) && !isTorn(w->o)) {
				const V step = v(now.x - w->at.x, now.y - w->at.y, now.z - w->at.z); // (this tick's own move)
				const float l = len(step);
				if (l > 1.0f && l < 600.0f) {
					static const float kMore[] = {0, 0.25f, 0.5f, 1.0f, 1.5f, 2.0f, 3.0f};
					const float more = kMore[fast < 0 ? 0 : fast > 6 ? 6 : fast];
					if (fastTick || !w->fastKnown) {
						float under, fl;
						w->fastAir = groundAt(now, under) && now.y > under + 30; // jumping or flying
						const V ahead = add(now, mul(v(step.x, 0, step.z), more * 2.0f));
						SmsVec3 a = to3(add(now, v(0, w->h * 0.5f, 0))), b = to3(add(ahead, add(v(0, w->h * 0.5f, 0), mul(norm(v(step.x, 0, step.z)), w->r)))), hit;
						w->fastClear = !(game().ray && game().ray(&a, &b, &hit)) && groundAt(ahead, fl) &&
						               (w->fastAir || fabsf(fl - now.y) < 120);
						w->fastFloor = fl;
						w->fastKnown = true;
					}
					if (w->fastClear && !w->fastAir) { // (on the ground only: in the air, or up a wall or a ceiling as
						// the spiders go, the game's own move is left alone; their animations are faster)
						// across only: up and down is left to the game (pushed up and down too, hovering, bobbing
						// and hopping enemies shook; their animations, faster, speed their jumps and hops)
						V to = add(now, mul(v(step.x, 0, step.z), more));
						to.y = now.y;
						SmsVec3 q = to3(to);
						api().actor->set_position(w->o, &q);
						w->lastPush = sub(to, now);
						now = of(q);
					}
				}
			}
			const V vel = w->undone > 0 ? w->vel : mul(sub(ownMove, w->at), 1.0f / dt); // (taken back: not a real move)
			const float was = sqrtf(w->vel.x * w->vel.x + w->vel.z * w->vel.z), is = sqrtf(vel.x * vel.x + vel.z * vel.z);
			if (was > 300 && is < was * 0.4f && game().wall_at) { // flying across, stopped dead: a wall?
				SmsVec3 q = to3(add(now, v(0, w->h * 0.5f, 0))), wn;
				if (game().wall_at(&q, w->r + 80, &wn)) {
					const PaletteScope pal(*this, w->o);
					w->hitWall = core().time(), w->wallAt = now;
					info("an enemy hit a wall at %.0f a second", was);
					const V n = norm(v(wn.x, 0, wn.z));
					const V hit = sub(of(q), mul(n, w->r));
					stain(hit, n, (60 + w->r) * fminf(2.0f, amount()), (int)(frand() * kSplats), 0.2f);
					spurt(of(q), add(n, v(0, 0.6f, 0)), 0.6f, (int)(25 * amount()), 1100, 9);
					bloody(w->o, 0.2f);
				}
			}
			w->at = now, w->vel = vel;
			// dead where it is (squashed on a wall, say): it bursts now, if it was hurt or thrown lately (not
			// one the game puts away by itself: a Pokey's flower as its head hides, one waiting to come back)
			if (!w->burst && (api().actor->flags(w->o) & SMS_ACTOR_FLAG_DEAD) && hurtLately(*w))
				gibWatched(*w);
		}
		// gone from round Mario: dead (no defeat event came for it: burst it now)
		for (size_t i = 0; i < watched.size();) {
			Watched& w = watched[i];
			if (!w.seen && !w.burst && len(sub(w.at, marioAt)) < 5000 &&
			    (((api().actor->flags(w.o) & SMS_ACTOR_FLAG_DEAD) && hurtLately(w)) || (w.hitWall > 0 && core().time() - w.hitWall < 3.0)))
				gibWatched(w); // gone: dead, or gone just after hitting a wall
			if (!w.seen && (w.burst || len(sub(w.at, marioAt)) > 6000)) {
				watched.erase(watched.begin() + i);
				continue;
			}
			i++;
		}
	}

#include "arm_enemies.inc"
	// ---------------------------------------------------------- bullet holes

	// a joint's frame's inverse applied (its 3x3 part may scale: a general inverse)
	static bool inverse3(const float m[3][4], float out[3][3])
	{
		const float a = m[0][0], b = m[0][1], c = m[0][2], d = m[1][0], e = m[1][1], f = m[1][2], g = m[2][0], h = m[2][1], i = m[2][2];
		const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
		if (fabsf(det) < 1e-9f)
			return false;
		const float k = 1.0f / det;
		out[0][0] = (e * i - f * h) * k, out[0][1] = (c * h - b * i) * k, out[0][2] = (b * f - c * e) * k;
		out[1][0] = (f * g - d * i) * k, out[1][1] = (a * i - c * g) * k, out[1][2] = (c * d - a * f) * k;
		out[2][0] = (d * h - e * g) * k, out[2][1] = (b * g - a * h) * k, out[2][2] = (a * e - b * d) * k;
		return true;
	}
	static V apply3(const float m[3][3], V p) { return v(m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z, m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z, m[2][0] * p.x + m[2][1] * p.y + m[2][2] * p.z); }
	static V placeOf(const float m[3][4], V p, float w) { return v(m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z + w * m[0][3], m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z + w * m[1][3], m[2][0] * p.x + m[2][1] * p.y + m[2][2] * p.z + w * m[2][3]); }

	void bulletHole(SmsObject o, V at, V way)
	{
		if (!o)
			return;
		Hole h;
		h.o = o, h.size = frange(7, 11), h.turn = frange(0, 2 * kPi);
		const V facing = norm(sub(v(0, 0, 0), way)); // its way out: back toward the shooter
		bool placed = false;
		if (parts && parts->joint_count && parts->joint_name) { // the nearest joint
			const int n = parts->joint_count(o);
			float best = 1e30f, bm[3][4] = {{0}};
			for (int i = 0; i < n && i < 64; i++) {
				const char* name = parts->joint_name(o, i);
				float m[3][4];
				if (!name || !parts->joint(o, name, m))
					continue;
				const float d = len(sub(at, v(m[0][3], m[1][3], m[2][3])));
				if (d < best)
					best = d, h.joint = name, memcpy(bm, m, sizeof m);
			}
			float inv[3][3];
			if (!h.joint.empty() && inverse3(bm, inv)) {
				h.at  = apply3(inv, sub(at, v(bm[0][3], bm[1][3], bm[2][3])));
				h.out = norm(apply3(inv, facing));
				placed = true;
			}
		}
		if (!placed) { // from its place, as it stands now
			SmsVec3 p;
			if (!game().object_position(o, &p))
				return;
			h.joint.clear(), h.at = sub(at, of(p)), h.out = facing;
		}
		if (holes.size() >= 220)
			holes.erase(holes.begin());
		holes.push_back(h);
		spurt(at, add(facing, v(0, 0.4f, 0)), 0.5f, (int)(6 * amount()), 700, 6); // it bleeds from it
	}
	bool holePlace(const Hole& h, V& at, V& out)
	{
		if (!h.joint.empty()) {
			float m[3][4];
			if (!parts->joint(h.o, h.joint.c_str(), m))
				return false;
			at = placeOf(m, h.at, 1), out = norm(placeOf(m, h.out, 0));
			return true;
		}
		SmsVec3 p;
		if (!game().object_position(h.o, &p))
			return false;
		at = add(of(p), h.at), out = h.out;
		return true;
	}
	void dropHoles(SmsObject o)
	{
		for (size_t i = 0; i < holes.size();)
			if (holes[i].o == o)
				holes.erase(holes.begin() + i);
			else
				i++;
	}

	// ---------------------------------------------------------- corpses

	Corpse* corpseOf(SmsObject o)
	{
		for (size_t i = 0; i < corpses.size(); i++)
			if (corpses[i].o == o)
				return &corpses[i];
		return nullptr;
	}
	bool isTorn(SmsObject o) const
	{
		for (size_t k = 0; k < torn.size(); k++)
			if (torn[k].o == o)
				return true;
		return false;
	}
	void makeCorpse(SmsObject o, V way)
	{
		if (!o || config().get_int(handle(), "corpse_burst", 1) <= 0)
			return; // (corpses off)
		if (corpseOf(o)) { // already one: thrown on
			pushCorpse(o, way, 1.6f);
			return;
		}
		SmsVec3 p = SmsVec3();
		const bool known = game().object_position(o, &p);
		if (!canCorpse() || !known) { // (no game to hold it: it bursts)
			Watched* w = watchedOf(o);
			if (!w) {
				Watched nw = Watched();
				nw.o = o, nw.at = of(p), nw.seen = true;
				sizeOf(o, nw.r, nw.h);
				watched.push_back(nw);
				w = &watched.back();
			}
			if (!w->burst)
				gibWatched(*w, true);
			return;
		}
		const PaletteScope pal(*this, o);
		Corpse c = Corpse();
		c.o = o, c.p = of(p);
		sizeOf(o, c.r, c.h);
		api().actor->set_still(o, 1);
		c.frozen = partsHas(offsetof(SmsPartsApi, freeze_anim)) && parts->freeze_anim && parts->freeze_anim(o, 1);
		const V w = norm(v(way.x, 0, way.z));
		c.vel = add(mul(w, frange(450, 650)), v(0, frange(120, 220), 0)); // knocked over, a little hop
		c.spin = frange(-300, 300);
		c.bursts = core().time() + config().get_int(handle(), "corpse_burst", 1);
		c.dies = c.bursts + 2.0; // (it bursts before it would dissolve)
		learnSkin(c);
		guns.died((uintptr_t)o, ev(c.vel));
		if (Watched* m = watchedOf(o)) // (not taken for one dying unseen)
			m->burst = true;
		corpses.push_back(c);
		roll();
		spurt(add(c.p, v(0, c.h * 0.5f, 0)), add(w, v(0, 0.5f, 0)), 0.6f, (int)(25 * amount()), 1100, 9);
		gibSound();
		info("an enemy made a corpse");
	}
	// set_bite and mesh_points (sms_mod.h of Allebale's game; this mod's SDK is older): after the last it knows and set_cut
	typedef int (*SetBite)(SmsObject, const bite::Bite*);
	typedef int (*MeshPoints)(SmsObject, SmsVec3*, int);
	template <typename F> F afterLast(int k) const
	{
		const size_t at = sizeof(SmsActorApi) + k * sizeof(void*);
		return SMS_API_HAS(&api(), actor) && api().actor->size >= at + sizeof(void*) ? *(const F*)((const char*)api().actor + at) : nullptr;
	}
	SetBite setBite() const { return afterLast<SetBite>(1); }
	MeshPoints meshPoints() const { return afterLast<MeshPoints>(3); } // (2 is joint_box)
	// as set_model_turn turns it: about x, then z, then y (degrees)
	static V turned(V p, float tx, float ty, float tz)
	{
		const float k = kPi / 180;
		float c = cosf(tx * k), s = sinf(tx * k);
		p = v(p.x, c * p.y - s * p.z, s * p.y + c * p.z);
		c = cosf(tz * k), s = sinf(tz * k);
		p = v(c * p.x - s * p.y, s * p.x + c * p.y, p.z);
		c = cosf(ty * k), s = sinf(ty * k);
		return v(c * p.x + s * p.z, p.y, -s * p.x + c * p.z);
	}
	// a place on a corpse as it stood (from its place), as it lies now
	V lying(const Corpse& c, V q) const { return add(add(c.p, c.mid), turned(sub(q, c.mid), c.tx, c.yaw, c.tz)); }
	// and back: a way, or a place, on it as it lies, as it stood (a place from its place)
	static V unturned(const Corpse& c, V d)
	{
		return v(dot(d, turned(v(1, 0, 0), c.tx, c.yaw, c.tz)), dot(d, turned(v(0, 1, 0), c.tx, c.yaw, c.tz)), dot(d, turned(v(0, 0, 1), c.tx, c.yaw, c.tz)));
	}
	V standing(const Corpse& c, V at) const { return add(c.mid, unturned(c, sub(sub(at, c.p), c.mid))); }
	// its outermost places: the furthest each of many ways (what a bite took left out)
	void learnHull(Corpse& c)
	{
		std::vector<V> left;
		left.reserve(c.skin.size());
		for (size_t i = 0; i < c.skin.size(); i++) {
			const V q = v(c.skin[i].x, c.skin[i].y, c.skin[i].z);
			bool gone = false;
			for (int b = 0; b < 4 && c.topless && !gone; b++)
				gone = c.hole.radius[b] > 0 && len(sub(q, v(c.hole.at[b].x, c.hole.at[b].y, c.hole.at[b].z))) < c.hole.radius[b];
			if (!gone)
				left.push_back(sub(q, c.mid));
		}
		if (left.empty())
			return;
		c.hull.clear();
		const int ways = 90; // (evenly over a ball: a spiral)
		for (int k = 0; k < ways; k++) {
			const float y = 1 - 2 * (k + 0.5f) / ways, w = sqrtf(1 - y * y), a = k * 2.399963f;
			const V way   = v(cosf(a) * w, y, sinf(a) * w);
			size_t best   = 0;
			float most    = -1e9f;
			for (size_t i = 0; i < left.size(); i++) {
				const float d = dot(left[i], way);
				if (d > most)
					most = d, best = i;
			}
			c.hull.push_back(left[best]);
		}
	}
	// how high its lowest place is over its own place, as it is turned now (0 when its shape is not known)
	static float lowOf(const Corpse& c)
	{
		if (c.hull.empty())
			return 0;
		const V x = turned(v(1, 0, 0), c.tx, c.yaw, c.tz), y = turned(v(0, 1, 0), c.tx, c.yaw, c.tz), z = turned(v(0, 0, 1), c.tx, c.yaw, c.tz);
		float low = 1e9f;
		for (size_t i = 0; i < c.hull.size(); i++)
			low = fminf(low, x.y * c.hull[i].x + y.y * c.hull[i].y + z.y * c.hull[i].z);
		return c.mid.y + low;
	}
	// under its middle, at its lowest: where it lies
	static V footOf(const Corpse& c) { return c.hull.empty() ? c.p : v(c.p.x + c.mid.x, c.p.y + c.low, c.p.z + c.mid.z); }
	// a new corpse's skin and middle, before it turns
	void learnSkin(Corpse& c)
	{
		c.mid = v(0, c.h * 0.5f, 0);
		if (!setBite() || !meshPoints() || !parts || !parts->joint_count)
			return;
		V sum     = v(0, 0, 0);
		const int n = parts->joint_count(c.o);
		int got   = 0;
		for (int i = 0; i < n; i++) {
			float m[3][4];
			const char* name = parts->joint_name ? parts->joint_name(c.o, i) : nullptr;
			if (name && parts->joint && parts->joint(c.o, name, m)) // its joints' middle
				sum = add(sum, v(m[0][3], m[1][3], m[2][3])), got++;
		}
		if (got)
			c.mid = sub(mul(sum, 1.0f / got), c.p);
		static SmsVec3 at3[4000];
		const int places = meshPoints()(c.o, at3, 4000);
		c.skin.resize(places > 0 ? places : 0);
		for (int i = 0; i < places; i++)
			c.skin[i] = {at3[i].x - c.p.x, at3[i].y - c.p.y, at3[i].z - c.p.z};
		learnHull(c);
		c.low = lowOf(c);
	}
	uint32_t bloodInside() const { return ((uint32_t)bloodNow[0] << 24) | ((uint32_t)bloodNow[1] << 16) | ((uint32_t)bloodNow[2] << 8) | 255u; }
	// the bullet holes in a corpse's bite gone with it
	void dropBitten(const Corpse& c)
	{
		for (size_t i = 0; i < holes.size();) {
			V hp, ho;
			bool in = false;
			if (holes[i].o == c.o && holePlace(holes[i], hp, ho)) {
				const V q = standing(c, hp);
				for (int b = 0; b < 4 && !in; b++)
					in = c.hole.radius[b] > 0 && len(sub(q, v(c.hole.at[b].x, c.hole.at[b].y, c.hole.at[b].z))) < c.hole.radius[b] + 8;
			}
			if (in)
				holes.erase(holes.begin() + i);
			else
				i++;
		}
	}
	bool smallHoles() const { return config().get_int(handle(), "smg_holes", 0) == 1; }
	// the Submachine gun: each bullet tears a little hole of flesh in a corpse (up to four, then they grow)
	void gnawCorpse(SmsObject o, V hitAt, V way)
	{
		Corpse* c = corpseOf(o);
		if (!c || c->skin.empty() || !setBite() || !config().get_int(handle(), "gore_by_weapon", 1))
			return;
		const PaletteScope pal(*this, o);
		const V w = norm(unturned(*c, v(way.x, 0, way.z)));
		if (!c->topless) {
			const V q = standing(*c, hitAt);
			if (!bite::make(&c->skin[0], (int)c->skin.size(), {q.x, q.y, q.z}, {w.x, w.y, w.z}, {0, 0, 0}, bloodInside(), c->hole, true))
				return;
			c->topless = c->gnawed = true, c->neck = core().time() + 1.5;
		}
		const int k = bite::gnaw(c->hole, {w.x, w.y, w.z}, frange(-0.75f, 0.75f), frange(-0.45f, 0.65f), frange(0.8f, 1.2f));
		showTopless(*c);
		dropBitten(*c);
		const V from = v(c->hole.at[k].x, c->hole.at[k].y, c->hole.at[k].z);
		const V out  = turned(norm(sub(from, v(c->hole.body.x, c->hole.body.y, c->hole.body.z))), c->tx, c->yaw, c->tz);
		spurt(lying(*c, from), add(out, v(0, 0.3f, 0)), 0.5f, (int)(8 * amount()) + 2, 700, 6);
	}
	// the middle of a topless corpse's bite, and its way out, as it lies now
	void neckOf(const Corpse& c, V& at, V& out) const
	{
		if (c.gnawed) { // (the first bullet's)
			const V from = v(c.hole.at[0].x, c.hole.at[0].y, c.hole.at[0].z);
			out = turned(norm(sub(from, v(c.hole.body.x, c.hole.body.y, c.hole.body.z))), c.tx, c.yaw, c.tz), at = lying(c, from);
			return;
		}
		out = turned(v(0, 1, 0), c.tx, c.yaw, c.tz);
		at  = lying(c, v(c.hole.at[1].x, c.hole.at[1].y, c.hole.at[1].z));
	}
	// its bite turned with it
	void showTopless(const Corpse& c)
	{
		bite::Bite b = c.hole;
		const V o = lying(c, v(0, 0, 0)), x = turned(v(1, 0, 0), c.tx, c.yaw, c.tz), y = turned(v(0, 1, 0), c.tx, c.yaw, c.tz),
		        z = turned(v(0, 0, 1), c.tx, c.yaw, c.tz);
		const float f[3][4] = {{x.x, y.x, z.x, o.x}, {x.y, y.y, z.y, o.y}, {x.z, y.z, z.z, o.z}};
		memcpy(b.frame, f, sizeof f);
		setBite()(c.o, &b);
	}
	// the Rifle: a bite torn out of a corpse where the shot went in (its top off when that was its head), the rest stays
	// (and rolls, and bursts, as any corpse)
	bool blowTop(SmsObject o, V hitAt, V way)
	{
		Corpse* c = corpseOf(o);
		if (!c || c->skin.empty() || !setBite())
			return false;
		if (c->topless && !c->gnawed)
			return true; // (gone already: the shot only throws it on)
		const PaletteScope pal(*this, o);
		const V w = norm(v(way.x, 0, way.z)), q = standing(*c, hitAt);
		V wq = unturned(*c, w);
		wq   = fabsf(wq.y) > 0.98f ? v(0, 0, 1) : norm(v(wq.x, 0, wq.z));
		const bite::Bite before = c->hole;
		const bool gnawed       = c->gnawed;
		if (!bite::make(&c->skin[0], (int)c->skin.size(), {q.x, q.y, q.z}, {wq.x, 0, wq.z}, {0, 0, 0}, bloodInside(), c->hole))
			return false;
		const int places = (int)c->skin.size();
		for (int i = 0, k = 0; gnawed && i < 4; i++) // (the Submachine gun's holes stay, where there is room)
			if (before.radius[i] > 0) {
				while (k < 4 && c->hole.radius[k] > 0)
					k++;
				if (k < 4)
					c->hole.at[k] = before.at[i], c->hole.radius[k] = before.radius[i];
			}
		c->topless = true, c->gnawed = false, c->neck = core().time() + 2.5;
		learnHull(*c), c->resting = false; // (it lies on what is left of it)
		showTopless(*c);
		V at, out;
		neckOf(*c, at, out);
		dropBitten(*c);
		roll();
		gibSound();
		const float k = amount();
		const V top = add(at, mul(out, c->hole.reach.y * 0.3f));
		spurt(top, add(w, v(0, 0.6f, 0)), 0.8f, (int)(45 * k) + 6, 1500, 8);
		spurt(at, out, 0.4f, (int)(20 * k) + 4, 1000, 8);
		mistCloud(top, fmaxf(120.0f, c->r * 1.5f), 5);
		static const int kBits[] = {SHAPE_SKULL, SHAPE_JAW, SHAPE_EYE, SHAPE_EYE, SHAPE_BIT, SHAPE_FLESH1, SHAPE_BIT, SHAPE_FLESH2, SHAPE_BIT, SHAPE_FLESH1};
		for (int i = 0; i < 10; i++) {
			V d = norm(add(mul(w, 0.7f), randDir()));
			d.y = fabsf(d.y) * 0.8f + 0.3f;
			gib(add(top, mul(randDir(), c->r * 0.3f)), mul(d, frange(500, 1000)), frange(5, 9) * fminf(3.0f, fmaxf(0.8f, c->r / 60.0f)), kBits[i]);
		}
		wallSplats(top, 300, 45, 4);
		info("a shot: a bite out of it (%d places, the lump hit %.0f by %.0f, %.0f up)", places, c->hole.reach.x * 2, c->hole.reach.y * 2, c->hole.body.y);
		return true;
	}
	void pushCorpse(SmsObject o, V way, float k)
	{
		Corpse* c = corpseOf(o);
		if (!c)
			return;
		// pushed along the ground, not lifted (shooting one in the air does not hold it up there)
		const V w = norm(v(way.x, 0, way.z));
		c->vel = add(c->vel, mul(w, (c->grounded ? 260 : 90) * k));
		if (c->grounded && k > 1.5f) // a burst's blast: thrown a little up
			c->vel.y = fmaxf(c->vel.y, 250 * (k - 1.0f));
		c->spin += frange(-120, 120) * k, c->resting = false;
	}
	// a corpse shot on and on (no pause over 0.4 s) for a second bursts
	void corpseShot(SmsObject o)
	{
		Corpse* c = corpseOf(o);
		if (!c)
			return;
		const double now = core().time();
		if (now - c->lastShot > 0.4)
			c->shotSince = now;
		c->lastShot = now;
		if (now - c->shotSince < 1.0)
			return;
		for (size_t i = 0; i < corpses.size(); i++)
			if (corpses[i].o == o) {
				burstCorpse(i);
				break;
			}
		info("a corpse shot to pieces");
	}
	// the Chainsaw's blood (FLUDD Weapons)
	void cutBlood(SmsObject o, V at, V out, V way, int stage)
	{
		for (size_t i = 0; i < corpses.size() && stage < 2; i++)
			if (corpses[i].o == o && corpses[i].topless) { // (cut in two its top would be back: it bursts)
				burstCorpse(i);
				return;
			}
		if (stage == 1) { // cut: a corpse of this mod's is let go (as it lies), and it never bursts
			for (size_t i = 0; i < corpses.size(); i++)
				if (corpses[i].o == o) {
					Corpse c = corpses[i];
					corpses.erase(corpses.begin() + i);
					api().actor->set_model_turn(c.o, 0, 0, 0); // (still and frozen it stays: FLUDD Weapons' now)
					break;
				}
			dropHoles(o);
			Watched* w = watchedOf(o);
			if (!w) {
				Watched nw = Watched();
				nw.o = o, nw.at = at, nw.seen = true;
				sizeOf(o, nw.r, nw.h);
				if (watched.size() >= 400)
					watched.erase(watched.begin());
				watched.push_back(nw);
				w = &watched.back();
			}
			w->burst = true;
		}
		const PaletteScope pal(*this, o);
		roll();
		const V up = v(0, 1, 0);
		if (stage == 0) { // thrown back over him and up by the chain
			spurt(at, add(mul(out, 0.8f), mul(up, 0.8f)), 0.55f, (int)(5 * amount()) + 1, 900, 6);
			if (frand() < 0.25f)
				splatMario(at, 1, 8);
		} else if (stage == 1) {
			float r, h;
			sizeOf(o, r, h);
			const V side = norm(cross(way, up));
			for (int k = 0; k < 3; k++) // out all round the cut
				spurt(at, add(mul(side, k - 1.0f), mul(up, 0.5f)), 0.6f, (int)(22 * amount()), 1000, 8);
			spurt(at, up, 0.35f, (int)(20 * amount()), 1100, 8);
			for (int k = 0; k < (int)(4 * amount()); k++)
				gib(add(at, mul(randDir(), r * 0.4f)), add(mul(randDir(), 220), v(0, 320, 0)), frange(7, 13), (int)(frand() * 3));
			splatMario(at, 4, 11);
			gibSound();
		} else
			spurt(at, add(out, mul(up, 0.2f)), 0.4f, (int)(3 * amount()) + 1, 330, 6);
	}
	void burstCorpse(size_t i)
	{
		Corpse dead = corpses[i];
		corpses.erase(corpses.begin() + i);
		burst(footOf(dead), dead.r, dead.h, false, dead.o);
		api().actor->set_model_scale(dead.o, 0.001f);
		endCorpse(dead, true);
	}
	void endCorpse(Corpse& c, bool defeat)
	{
		if (defeat && burstsEvent) { // (FLUDD Weapons: the coins of one shot through its scope fly to Mario)
			struct Bursts {
				SmsObject enemy;
				SmsVec3 at;
			} b = {c.o, to3(footOf(c))};
			core().emit(handle(), burstsEvent, &b, sizeof b);
		}
		if (!c.hull.empty() && api().actor->set_position) { // its own place on the ground again (its coins come from there)
			c.p = footOf(c);
			const SmsVec3 at = to3(c.p);
			api().actor->set_position(c.o, &at);
		}
		c.tx = c.tz = c.yaw = 0; // (unturned below)
		if (c.topless && defeat) // (out of sight now)
			setBite()(c.o, nullptr);
		else if (c.topless) // (torn apart by a rocket: without its top still, till that is over, tearTick)
			showTopless(c);
		api().actor->set_model_turn(c.o, 0, 0, 0);
		if (c.frozen)
			parts->freeze_anim(c.o, 0);
		api().actor->set_still(c.o, 0);
		if (defeat) {
			api().actor->defeat(c.o);
			tearApart(c.o, c.r); // (its body out of sight a while, then put back as it was)
		}
		dropHoles(c.o);
	}
	void corpseTick(float dt)
	{
		const double now = core().time();
		for (size_t i = 0; i < corpses.size();) {
			Corpse& c = corpses[i];
			const PaletteScope pal(*this, c.o); // its blood its colour
			if (isTorn(c.o)) { // burst meanwhile (the Rifle or the Bazooka): no corpse any more
				endCorpse(c, false);
				corpses.erase(corpses.begin() + i);
				continue;
			}
			if (now >= c.bursts && (c.grounded || c.resting || now >= c.bursts + 1.5)) { // its time: it bursts (still falling: once it is down)
				burstCorpse(i);
				continue;
			}
			const double left = c.dies - now;
			if (left < -1.0) { // dissolved: defeated (its coins), out of sight
				api().actor->set_model_scale(c.o, 0.001f);
				endCorpse(c, true);
				corpses.erase(corpses.begin() + i);
				continue;
			}
			if (left < 0) { // dissolving: shrinking into its pool
				api().actor->set_model_scale(c.o, fmaxf(0.001f, (float)(1.0 + left)));
				if (frand() < 0.5f) {
					float fl;
					const V foot = footOf(c);
					if (groundAt(foot, fl))
						stain(v(foot.x, fl, foot.z), v(0, 1, 0), c.r * frange(1.0f, 2.2f), kSplats, 0.6f);
				}
			}
			if (!c.resting) { // moving: falling, bouncing, sliding, rolling the way it goes
				const V was = c.p, wasFoot = footOf(c);
				c.vel.y -= kGravity * dt;
				c.p = add(c.p, mul(c.vel, dt));
				if (game().ray && (tick + i) % 2 == 0) { // a wall: off it, blood on it (every other tick, looking that far on)
					SmsVec3 a = to3(add(wasFoot, v(0, c.h * 0.5f, 0))), b = to3(add(add(footOf(c), add(mul(c.vel, dt), v(0, c.h * 0.5f, 0))), mul(norm(v(c.vel.x, 0, c.vel.z)), c.r))), hit;
					if (game().ray(&a, &b, &hit)) {
						SmsVec3 wn;
						V n = norm(sub(wasFoot, of(hit)));
						if (game().wall_at && game().wall_at(&hit, c.r + 40, &wn))
							n = norm(v(wn.x, 0, wn.z));
						if (n.y < 0.6f) {
							const float into = dot(c.vel, n);
							if (into < 0) {
								if (into < -300)
									stain(of(hit), n, c.r * 1.5f, (int)(frand() * kSplats), 0.2f);
								c.vel = mul(sub(c.vel, mul(n, 1.6f * into)), 0.6f);
							}
							c.p.x = was.x + n.x * 4, c.p.z = was.z + n.z * 4; // off the wall (still falling: it hung on walls)
						}
					}
				}
				float fl;
				const bool lay = c.grounded;
				c.grounded     = false;
				V foot         = footOf(c);
				// (its lowest place on the ground, not its own; rolling on, it stays down as that changes)
				if (groundAt(v(foot.x, fmaxf(foot.y, wasFoot.y), foot.z), fl) && foot.y <= fl + (lay && c.vel.y <= 0 ? 20.0f : 2.0f)) {
					c.p.y      = c.hull.empty() ? fl : fl - c.low;
					foot.y     = fl;
					c.grounded = true;
					if (-c.vel.y > 250) { // a bounce
						c.vel.y = -c.vel.y * 0.3f;
						c.vel.x *= 0.75f, c.vel.z *= 0.75f;
						c.spin *= 0.6f;
						stain(foot, groundNormal(foot, 25), c.r * frange(1.2f, 2.0f), (int)(frand() * kSplats), 0.2f);
					} else {
						c.vel.y = 0;
						const float slow = fmaxf(0.0f, 1 - dt * 2.0f);
						c.vel.x *= slow, c.vel.z *= slow;
						if (sqrtf(c.vel.x * c.vel.x + c.vel.z * c.vel.z) < 20) {
							c.resting = true;
							stain(foot, groundNormal(foot, 25), c.r * frange(2.0f, 3.0f), kSplats, 1.5f); // a pool under it
						}
					}
				}
				// rolling on the ground only: turned about the level axis across its way, by how far it went
				// (in the air it keeps the turn it had, spinning slowly about its up)
				if (c.grounded) {
					const float rr = fmaxf(10.0f, c.r * 0.6f);
					c.tx += c.vel.z * dt / rr * 57.3f;
					c.tz -= c.vel.x * dt / rr * 57.3f;
					c.yaw += c.spin * dt;
					c.spin *= fmaxf(0.0f, 1 - dt * 1.5f);
				} else
					c.yaw += c.spin * 0.3f * dt;
				c.low = lowOf(c);
				if (c.grounded && !c.hull.empty())
					c.p.y = fl - c.low; // (as it lies turned now)
				if (frand() < 0.3f && len(c.vel) > 120) { // a trail
					float g2;
					foot = footOf(c);
					if (groundAt(foot, g2) && foot.y < g2 + 20)
						stain(v(foot.x, g2, foot.z), v(0, 1, 0), c.r * frange(0.5f, 1.0f), (int)(frand() * kSplats), 0.1f);
				}
			}
			if (marioHere) { // Mario walking into it pushes it
				const V d = sub(footOf(c), marioAt);
				const float flat = sqrtf(d.x * d.x + d.z * d.z);
				if (flat < c.r + 45 && fabsf(d.y) < c.h + 60 && flat > 1) {
					c.vel = add(c.vel, mul(v(d.x / flat, 0, d.z / flat), 900 * dt + 40));
					c.vel.y = fmaxf(c.vel.y, 60.0f);
					c.resting = false;
				}
			}
			SmsVec3 at = to3(c.p);
			api().actor->set_position(c.o, &at);
			api().actor->set_model_turn(c.o, fmodf(c.tx, 360), fmodf(c.yaw, 360), fmodf(c.tz, 360));
			if (c.topless) {
				showTopless(c);
				if (now < c.neck && tick % 3 == 0) { // pulses from the cut, weaker as it goes
					V neck, out;
					neckOf(c, neck, out);
					const float left2 = (float)((c.neck - now) / 2.5);
					spurt(neck, out, 0.35f, (int)(5 * left2 * amount()) + 1, 500 + 500 * left2, 6);
				}
			}
			i++;
		}
	}

	void wash(V at, float r)
	{
		for (size_t i = 0; i < stains.size();) {
			Stain& s = stains[i];
			const float reach = r + s.size * 0.4f;
			const V d = sub(s.p, at);
			if (dot(d, d) < reach * reach) {
				s.alpha -= 0.12f;
				settledAt = -1; // (the settled list made again)
				if (s.alpha <= 0.05f) {
					stains.erase(stains.begin() + i);
					continue;
				}
			}
			i++;
		}
		for (size_t i = 0; i < gibs.size();) {
			Gib& g = gibs[i];
			const V d = sub(g.p, at);
			const float reach = r + g.size;
			if (dot(d, d) < reach * reach) {
				g.resting = false;
				const V push = norm(v(d.x, 0, d.z));
				g.vel = add(g.vel, add(mul(push, 260), v(0, 120, 0)));
				g.trail = 1; // (no more trail of blood)
				g.life = fminf(g.life, 6.0f) - 1.0f; // washed away: gone soon, sinking
				if (g.life <= 0) {
					gibs.erase(gibs.begin() + i);
					continue;
				}
			}
			i++;
		}
		if (marioHere && fabsf(at.x - marioAt.x) < 60 && fabsf(at.z - marioAt.z) < 60 && at.y > marioAt.y - 20 && at.y < marioAt.y + 180)
			spots.clear();
	}

	// "More enemies": 0, 0.25, 0.5, 0.75 (one more, so likely), then 1 to 10 more each
	int moreEach(float& chance)
	{
		const int pick = config().get_int(handle(), "more_enemies_each", 3);
		if (pick <= 0)
			return chance = 0, 0;
		if (pick <= 3)
			return chance = 0.25f * pick, 1;
		chance = 1.0f;
		return pick - 3 > 10 ? 10 : pick - 3;
	}
	void moreEnemies()
	{
		float chance;
		const int each = moreEach(chance);
		if (each <= 0 || !marioHere || !SMS_API_HAS(&api(), actor) ||
		    api().actor->size < offsetof(SmsActorApi, copy) + sizeof(void*) || !api().actor->copy || !api().actor->near)
			return;
		static SmsObject found[256];
		SmsVec3 c = to3(marioAt);
		const int n = api().actor->near(&c, 200000.0f, 0, found, 256);
		int made = 0;
		for (int i = 0; i < n && i < 256; i++) {
			SmsObject o = found[i];
			if (!(game().object_type(o) & SMS_ACTOR_ENEMY) || (api().actor->kind && api().actor->kind(o) != SMS_KIND_SMALL_ENEMY))
				continue;
			SmsVec3 p;
			if (!game().object_position(o, &p))
				continue;
			float r, h;
			sizeOf(o, r, h);
			for (int k = 0; k < each; k++)
			if (chance >= 1.0f || frand() < chance)
			for (int tries = 0; tries < 6; tries++) { // round it, on the ground, nothing in between
				const float a = 2 * kPi * k / each + frange(-0.3f, 0.3f), d = (r * 2.2f + 60) * (1 + 0.5f * (k / 5));
				const V to = add(of(p), v(cosf(a) * d, 0, sinf(a) * d));
				float fl;
				SmsVec3 from = to3(add(of(p), v(0, h * 0.5f, 0))), there = to3(add(to, v(0, h * 0.5f, 0))), hit;
				if (!groundAt(to, fl) || fabsf(fl - p.y) > 100 || (game().ray && game().ray(&from, &there, &hit)))
					continue;
				SmsVec3 at = to3(v(to.x, fl, to.z));
				if (api().actor->copy(o, &at, frange(0, 360)))
					made++;
				break;
			}
		}
		info("%d more enemies (%d beside each)", made, each);
	}

	// enemies coming out during play (out of goo, a Sprout, a generator; or back again): as many more of their
	// kind come out round each (actor->appear: the game's waiting ones of that kind, or new ones)
	std::vector<SmsObject> aliveWas;  // the stage's living enemies at the last look
	std::vector<std::pair<SmsObject, double> > appearedAt; // brought out or doubled lately (not again for 10 s)
	bool aliveKnown = false;
	// respawning: where each of the stage's enemies was at its start (and each new spawn point's), and since
	// when it is dead
	struct Home {
		SmsObject o;
		V at;
		double deadSince; // 0 alive
	};
	std::vector<Home> homes;
	void respawnTick(const std::vector<SmsObject>& alive, double now)
	{
		const int pick = config().get_int(handle(), "respawn", 5);
		if (pick <= 0 || !api().actor->flags)
			return;
		const double wait = pick == 1 ? 10 : pick == 2 ? 30 : pick == 3 ? 60 : pick == 4 ? 120 : 300;
		int back = 0;
		for (size_t i = 0; i < homes.size(); i++) {
			Home& h = homes[i];
			if (std::find(alive.begin(), alive.end(), h.o) != alive.end()) {
				h.deadSince = 0;
				continue;
			}
			if (!(api().actor->flags(h.o) & SMS_ACTOR_FLAG_DEAD) || corpseOf(h.o) || isTorn(h.o))
				continue; // (waiting unseen, or still falling apart)
			if (h.deadSince == 0)
				h.deadSince = now;
			if (now - h.deadSince < wait || len(sub(h.at, marioAt)) < 900)
				continue; // (not on top of Mario)
			SmsVec3 at = to3(h.at);
			if (api().actor->appear(h.o, &at) == h.o) {
				if (api().actor->set_model_scale)
					api().actor->set_model_scale(h.o, 1.0f); // (left out of sight when it burst)
				appearedAt.push_back(std::make_pair(h.o, now)); // (not doubled as one coming out)
				h.deadSince = 0;
				back++;
			}
		}
		if (back)
			info("%d enemies respawned", back);
	}

	// more spawn points: enemies put evenly over the stage (a grid), each a copy of the enemy nearest to its
	// point at about that one's height, where there is none close
	void spawnPoints()
	{
		const int pick = config().get_int(handle(), "spawn_points", 3);
		if (pick <= 0 || !marioHere || !SMS_API_HAS(&api(), actor) || !api().actor->near ||
		    api().actor->size < offsetof(SmsActorApi, copy) + sizeof(void*) || !api().actor->copy)
			return;
		const float step = pick == 1 ? 4000.0f : pick == 2 ? 2600.0f : 1700.0f;
		static SmsObject found[512];
		SmsVec3 c = to3(marioAt);
		const int n = std::min(512, api().actor->near(&c, 200000.0f, 0, found, 512));
		std::vector<SmsObject> enemies;
		std::vector<V> at;
		float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
		for (int i = 0; i < n; i++) {
			SmsVec3 p;
			if (!game().object_position(found[i], &p))
				continue;
			x0 = fminf(x0, p.x), x1 = fmaxf(x1, p.x), z0 = fminf(z0, p.z), z1 = fmaxf(z1, p.z);
			if ((game().object_type(found[i]) & SMS_ACTOR_ENEMY) &&
			    (!api().actor->kind || api().actor->kind(found[i]) == SMS_KIND_SMALL_ENEMY))
				enemies.push_back(found[i]), at.push_back(of(p));
		}
		if (enemies.empty() || x1 <= x0)
			return;
		int made = 0;
		for (float x = x0 + fmodf(x1 - x0, step) * 0.5f; x <= x1; x += step)
			for (float z = z0 + fmodf(z1 - z0, step) * 0.5f; z <= z1; z += step) {
				const V p = v(x, 0, z);
				if (len(v(p.x - marioAt.x, 0, p.z - marioAt.z)) < 1500)
					continue; // (not at Mario's start)
				size_t best = 0;
				float bestD = 1e9f;
				for (size_t k = 0; k < at.size(); k++) {
					const float d = len(v(at[k].x - x, 0, at[k].z - z));
					if (d < bestD)
						bestD = d, best = k;
				}
				if (bestD < step * 0.5f || bestD > step * 3.0f)
					continue; // an enemy there already, or none of the stage's anywhere near
				float fl;
				bool water = false;
				if (!groundAt(v(x, at[best].y + 400, z), fl, &water) || water || fabsf(fl - at[best].y) > 700)
					continue; // nothing to stand on at that one's height (or water)
				SmsVec3 q = to3(v(x, fl, z));
				SmsObject e = api().actor->copy(enemies[best], &q, frange(0, 360));
				if (!e)
					continue;
				Home h = {e, v(x, fl, z), 0};
				homes.push_back(h);
				made++;
			}
		info("%d more spawn points", made);
	}
	bool recentlyAppeared(SmsObject o, double now)
	{
		for (size_t i = 0; i < appearedAt.size(); i++)
			if (appearedAt[i].first == o && now - appearedAt[i].second < 10.0)
				return true;
		return false;
	}
	void appearWatch()
	{
		float chance;
		const int each = moreEach(chance);
		if (!marioHere || !SMS_API_HAS(&api(), actor) || !api().actor->near ||
		    api().actor->size < offsetof(SmsActorApi, appear) + sizeof(void*) || !api().actor->appear)
			return;
		static SmsObject found[256];
		SmsVec3 c = to3(marioAt);
		const int n = std::min(256, api().actor->near(&c, 200000.0f, 0, found, 256));
		std::vector<SmsObject> alive;
		for (int i = 0; i < n; i++)
			if ((game().object_type(found[i]) & SMS_ACTOR_ENEMY) &&
			    (!api().actor->kind || api().actor->kind(found[i]) == SMS_KIND_SMALL_ENEMY))
				alive.push_back(found[i]);
		const double now = core().time();
		for (size_t i = 0; i < appearedAt.size();)
			if (now - appearedAt[i].second >= 10.0)
				appearedAt.erase(appearedAt.begin() + i);
			else
				i++;
		if (aliveKnown && each > 0) {
			int made = 0;
			for (size_t i = 0; i < alive.size(); i++) {
				SmsObject o = alive[i];
				if (std::find(aliveWas.begin(), aliveWas.end(), o) != aliveWas.end() || recentlyAppeared(o, now))
					continue; // (alive before, or one of those brought out)
				appearedAt.push_back(std::make_pair(o, now));
				SmsVec3 p;
				if (!game().object_position(o, &p))
					continue;
				float r, h;
				sizeOf(o, r, h);
				for (int k = 0; k < each; k++)
				if (chance >= 1.0f || frand() < chance)
					for (int tries = 0; tries < 6; tries++) {
						const float a = 2 * kPi * k / each + frange(-0.3f, 0.3f), d = (r * 2.2f + 60) * (1 + 0.5f * (k / 5));
						const V to = add(of(p), v(cosf(a) * d, 0, sinf(a) * d));
						float fl;
						SmsVec3 from = to3(add(of(p), v(0, h * 0.5f, 0))), there = to3(add(to, v(0, h * 0.5f, 0))), hit;
						if (!groundAt(to, fl) || fabsf(fl - p.y) > 150 || (game().ray && game().ray(&from, &there, &hit)))
							continue;
						SmsVec3 at = to3(v(to.x, fl, to.z));
						SmsObject e = api().actor->appear(o, &at);
						if (e) {
							appearedAt.push_back(std::make_pair(e, now));
							alive.push_back(e);
							made++;
						}
						break;
					}
			}
			if (made)
				info("%d more came out beside those coming out", made);
		}
		if (!aliveKnown) // the stage's enemies' homes, for respawning
			for (size_t i = 0; i < alive.size(); i++) {
				SmsVec3 p;
				bool known = false;
				for (size_t k = 0; k < homes.size(); k++)
					known = known || homes[k].o == alive[i];
				if (!known && game().object_position(alive[i], &p)) {
					Home h = {alive[i], of(p), 0};
					homes.push_back(h);
				}
			}
		else
			respawnTick(alive, now);
		aliveWas = alive;
		aliveKnown = true;
	}

	void clear()
	{
		dropGroups();
		drops.clear(), stains.clear(), gibs.clear(), recent.clear(), spots.clear(), bloodied.clear(), watched.clear();
		coat = 0, coatSaid = 0, marioObj = 0, soaked = 0; // (the game drops its tints with the stage)
		tellBlood(0);
		clumps.clear();
		torn.clear(); // (a stage's objects are new)
		holes.clear(), corpses.clear(), ghosts.clear(); // (the stage's characters new: alive again)
		aliveWas.clear(), appearedAt.clear(), aliveKnown = false, homes.clear();
		notes.clear(), headless.clear(), mists.clear();
		guns.clear(), armed.clear(), bossesNow.clear(), shotAt = -100;
		marioHidden = false;
	}

	// ---------------------------------------------------------- the mod

	Throws throws;   // "throw_rest" (throws.h)
	Bounces bounces; // "bounce_rest"
	int load() override
	{
		if (!drawable()) {
			warn("this game has no api->models: nothing is drawn (update the game)");
			return 0;
		}
		const char* const kBlood[] = {"Some", "Lots", "Brutal", "Random"};
		optionChoice("blood", "How much blood and gore", std::vector<const char*>(kBlood, kBlood + 4), 2);
		const char* const kStay[] = {"30 seconds", "1 minute", "3 minutes", "Until leaving the stage"};
		optionChoice("stains_stay", "Blood stains, pools and gibs stay for", std::vector<const char*>(kStay, kStay + 4), 1);
		const char* const kDraw[] = {"Near (30 metres)", "Medium (60 metres)", "Far (100 metres)", "Very far (200 metres)", "Unlimited"};
		const char* const kLimit[] = {"25 percent", "50 percent", "100 percent", "150 percent", "200 percent (slower)", "300 percent (slowest)"};
		optionChoice("gore_limit", "Most blood and gibs at once (less is faster)", std::vector<const char*>(kLimit, kLimit + 6), 5);
		const char* const kWallSplats[] = {"Off", "Few (3)", "Some (6)", "Many (10)", "All (up to 20, slowest)"};
		optionChoice("wall_splats", "Blood splashed on walls round each kill", std::vector<const char*>(kWallSplats, kWallSplats + 5), 4);
		optionBool("gib_stick", "Gibs stick to walls and ceilings, then slide down or drop", true);
		optionBool("gib_colors", "Gibs in the enemy's own colours", true);
		optionBool("blood_colors", "Blood in the enemy's own colour (Off red)", true);
		optionBool("gibs_as_blood", "Gibs the same colour as the enemy's blood", true);
		optionBool("gore_by_weapon", "Gore by weapon (Rifle and Shotgun blow tops off, Bazooka mist, SMG shreds)", true);
		static const char* const kMist[] = {"The enemy's blood colour", "Red"};
		optionChoice("mist_color", "Colour of the blood mist (Bazooka kills)", std::vector<const char*>(kMist, kMist + 2), 0);
		static const char* const kSmgHoles[] = {"Same as the Rifle", "Small, one a bullet"};
		optionChoice("smg_holes", "Holes the Submachine gun tears in enemies", std::vector<const char*>(kSmgHoles, kSmgHoles + 2), 0);
		optionBool("gib_sounds", "Squelches when gibs land and bounce", true);
		optionBool("share_gore", "Enemies bursting together share the blood and gib limit (all leave some)", true);
		optionBool("skip_hidden", "Skip blood stains hidden under other stains (faster)", true);
		optionBool("blood_60", "Blood moves 60 times a second when the game runs at 120 fps (faster)", true);
		optionChoice("draw_distance", "Blood and gore draw distance", std::vector<const char*>(kDraw, kDraw + 5), 1);
		optionBool("hell_sky", "Hellish red sky", true);
		optionBool("ghosts", "Characters shot with FLUDD Weapons die and come back as ghosts", true);
		optionBool("water_blood", "Enemies bleed when sprayed with water", true);
		optionBool("mario_gore", "Mario bursts into gibs when he loses a life", true);
		optionNumber("soak_seconds", "Seconds Mario stays thickly covered after lying in blood", 15, 3, 120, 1);
		optionNumber("soak_intensity", "How thickly Mario is covered (percent)", 100, 10, 200, 10);
		optionNumber("puke_chance", "Chance Mario throws up when covered in blood (percent)", 10, 0, 100, 5);
		const char* const kSoakEase[] = {"Hard (lying low in a pool, enemies bursting very near)",
		                                 "Normal (belly slides and falls in a pool, bursts near)", "Easy (landing in a pool, bursts nearby)",
		                                 "Very easy (walking in a pool, bursts a way off)"};
		optionChoice("soak_ease", "How easily Mario gets thickly covered in blood", std::vector<const char*>(kSoakEase, kSoakEase + 4), 1);
		optionBool("guns", "FLUDD Weapons fire bullets and rockets, not water (needs FLUDD Weapons)", true);
		optionNumber("sound_volume", "Brutal Mario sound volume (gore, and FLUDD Weapons' guns)", 40, 0, 200, 10);
		const char* const kMost[] = {"Off", "1", "2", "3", "4", "5", "6", "7"};
		optionChoice("max_health", "Extreme difficulty, the most health Mario can have", std::vector<const char*>(kMost, kMost + 8), 6);
		const char* const kMoreEach[] = {"0", "0.25", "0.5", "0.75", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10"};
		optionChoice("more_enemies_each", "More enemies, this many beside each enemy (0.25 one in four gets one)",
		             std::vector<const char*>(kMoreEach, kMoreEach + 14), 3);
		const char* const kFaster[] = {"Off", "25 percent", "50 percent", "100 percent", "150 percent", "200 percent", "300 percent"};
		const char* const kRespawn[] = {"Off", "After 10 seconds", "After 30 seconds", "After 1 minute", "After 2 minutes", "After 5 minutes"};
		optionChoice("respawn", "Enemies respawn where they started", std::vector<const char*>(kRespawn, kRespawn + 6), 5);
		const char* const kGunsOn[] = {"Off", "On", "On, bosses too"};
		optionChoice("enemy_guns", "Enemies use FLUDD Weapons", std::vector<const char*>(kGunsOn, kGunsOn + 3), 2);
		const char* const kGunsWhich[] = {"All of them", "Submachine guns", "Shotguns", "Rifles", "Bazookas", "Chainsaws"};
		optionChoice("enemy_gun_which", "Enemies' weapons, which", std::vector<const char*>(kGunsWhich, kGunsWhich + 6), 0);
		const char* const kGunsHurt[] = {"Low (1 each)", "Normal (1, Rifle and Bazooka 2)", "High (twice Normal)"};
		optionChoice("enemy_gun_damage", "Enemies' weapons, health they take", std::vector<const char*>(kGunsHurt, kGunsHurt + 3), 1);
		optionNumber("enemy_gun_often", "Enemies' weapons, how often they shoot (percent)", 100, 25, 300, 25);
		optionNumber("enemy_gun_most", "Enemies' weapons, the most that shoot at once", 4, 1, 16, 1);
		optionNumber("enemy_gun_size", "Enemies' weapons, size (percent)", 100, 50, 200, 10);
		const char* const kPoints[] = {"Off", "A few", "Some", "Many"};
		optionChoice("spawn_points", "More spawn points, enemies spread evenly over the stage", std::vector<const char*>(kPoints, kPoints + 4), 3);
		optionNumber("corpse_burst", "Rolling corpses burst after this many seconds (0 no corpses, they burst)", 1, 0, 5, 1);
		optionChoice("enemy_speed", "Enemies move faster", std::vector<const char*>(kFaster, kFaster + 7), 6);
		{
			const char* const kKindFaster[] = {"As all enemies", "Off", "25 percent", "50 percent", "100 percent", "150 percent", "200 percent", "300 percent"};
			int n;
			const Kind* k = kinds(n);
			static std::string labels[16];
			for (int i = 0; i < n && i < 16; i++) {
				labels[i] = std::string(k[i].name) + " move faster";
				optionChoice(k[i].key, labels[i].c_str(), std::vector<const char*>(kKindFaster, kKindFaster + 8), 0);
			}
		}
		optionBool("enemy_speed_half", "Faster enemies look for walls every other frame (less work, Off every frame)", true);
		const char* const kAlert[] = {"Normal", "2 times as far and quick", "3 times as far and quick", "5 times as far and quick"};
		optionChoice("enemy_alert", "Enemies spot Mario further away and sooner", std::vector<const char*>(kAlert, kAlert + 4), 3);
		optionNumber("mario_speed", "Mario walking speed (percent)", 100, 90, 130, 1);
		optionNumber("jump_range", "Mario jumping range, how far his jumps go (percent)", 100, 90, 130, 1);
		optionBool("fall_damage", "Realistic fall damage (a fall of about 6 metres hurts, 13 or more kills)", false);
		static const char* const kRest[] = {"Off", "1 second", "2 seconds", "3 seconds", "4 seconds", "5 seconds", "6 seconds", "7 seconds", "8 seconds", "9 seconds", "10 seconds"};
		optionChoice("throw_rest", "Once thrown up in the air, no enemy can throw Mario again for", std::vector<const char*>(kRest, kRest + 11), 5);
		optionChoice("bounce_rest", "Once he bounced on an enemy, Mario can not bounce on one again for", std::vector<const char*>(kRest, kRest + 11), 5);
		if (core().event_id) {
			gunsEvent = core().event_id("brutal-mario.guns");
			hereEvent = core().event_id("brutal-mario.here");
			burstsEvent = core().event_id("brutal-mario.corpse_bursts");
			// FLUDD Weapons defeated an enemy (a shot; or thrown against a wall, the game defeating it so): it bursts
			// at once, its own defeat left out of sight
			auto defeated = [this](SmsEvent& e, bool wall) {
				struct Defeat {
					SmsObject enemy;
					SmsVec3 at;
				};
				if (!e.data || e.size < sizeof(Defeat))
					return;
				const Defeat& d = *(const Defeat*)e.data;
				Watched* m = watchedOf(d.enemy);
				if (m && m->burst)
					return;
				if (!m) {
					Watched nw = Watched();
					nw.o = d.enemy, nw.at = of(d.at), nw.seen = true;
					sizeOf(d.enemy, nw.r, nw.h);
					if (watched.size() >= 400)
						watched.erase(watched.begin());
					watched.push_back(nw);
					m = &watched.back();
				}
				m->at = of(d.at);
				if (wall)
					m->hitWall = core().time(), m->wallAt = of(d.at);
				gibWatched(*m, true);
			};
			goopTopEvent = core().event_id("fludd-weapons.goop_top");
			const uint32_t wallDefeat = core().event_id("fludd-weapons.wall_defeat");
			if (wallDefeat)
				on(wallDefeat, [defeated](SmsEvent& e) { defeated(e, true); });
			const uint32_t shotDefeat = core().event_id("fludd-weapons.defeat");
			if (shotDefeat)
				on(shotDefeat, [defeated](SmsEvent& e) { defeated(e, false); });
			struct ShotAt {
				SmsObject enemy;
				SmsVec3 at, way;
				int weapon;
			};
			// Another mod's own creature hit, or torn apart (Hell's Reckoning): its blood, and its gibs
			struct Burst {
				uint32_t size;
				SmsVec3 at, way;
				float radius, height, amount;
				int gibs, taken; // out: done here
				uint8_t r, g, b, a;
			};
			const uint32_t quiet = core().event_id("brutal-mario.quiet");
			if (quiet)
				on(quiet, [this](SmsEvent&) { quietTill = core().time() + 0.6; });
			const uint32_t othersBurst = core().event_id("brutal-mario.burst");
			if (othersBurst)
				on(othersBurst, [this](SmsEvent& e) {
					if (!e.data || e.size < sizeof(Burst))
						return;
					Burst& b = *(Burst*)e.data;
					b.taken  = 1;
					if (b.gibs)
						burst(of(b.at), b.radius, b.height, false);
					else {
						roll();
						const V way = add(of(b.way), v(0, 0.4f, 0));
						spurt(add(of(b.at), v(0, b.height * 0.2f, 0)), len(way) > 0.01f ? way : v(0, 1, 0), 0.55f, (int)(16 * b.amount * amount()), 620, 6);
					}
				});
			const uint32_t shotHit = core().event_id("fludd-weapons.hit");
			if (shotHit)
				on(shotHit, [this](SmsEvent& e) {
					if (e.data && e.size >= sizeof(ShotAt)) {
						const ShotAt& a = *(const ShotAt*)e.data;
						noteShot(a.enemy, a.weapon, of(a.at), of(a.way));
						guns.flinch((uintptr_t)a.enemy);
						hurt(a.enemy);
						bulletHole(a.enemy, of(a.at), of(a.way));
						pushCorpse(a.enemy, of(a.way), 1.0f);
						if (a.weapon == 4) // the Submachine gun: a piece torn off each hit
							{
							shred(a.enemy, of(a.at), of(a.way));
							if (smallHoles())
								gnawCorpse(a.enemy, of(a.at), of(a.way));
						}
						corpseShot(a.enemy);
					}
				});
			// FLUDD Weapons' Chainsaw: blood sprays while it saws, the cut spurts, the halves bleed (its cut enemy
			// never bursts: FLUDD Weapons has it, and defeats it once its halves are gone)
			struct CutAt {
				SmsObject enemy;
				SmsVec3 at, normal, way;
				int stage;  // 0 being sawn, 1 cut in two, 2 a half bleeding
				int theirs; // out: a corpse of this mod's (held still by it)
			};
			const uint32_t sawCut = core().event_id("fludd-weapons.cut");
			if (sawCut)
				on(sawCut, [this](SmsEvent& e) {
					if (e.data && e.size >= sizeof(CutAt)) {
						CutAt& a = *(CutAt*)e.data;
						a.theirs = corpseOf(a.enemy) != nullptr;
						cutBlood(a.enemy, of(a.at), norm(of(a.normal)), norm(of(a.way)), a.stage);
					}
				});
			// FLUDD Weapons' punches and kicks
			struct Blow {
				SmsObject enemy;
				SmsVec3 at, way;
				int kick, corpse;
			};
			const uint32_t blow = core().event_id("fludd-weapons.melee");
			if (blow)
				on(blow, [this](SmsEvent& e) {
					if (e.data && e.size >= sizeof(Blow)) {
						Blow& a = *(Blow*)e.data;
						const V at = of(a.at), way = of(a.way);
						const PaletteScope pal(*this, a.enemy);
						roll();
						spurt(at, add(mul(way, 0.6f), v(0, 0.7f, 0)), 0.6f, (int)((a.kick ? 14 : 8) * amount()), a.kick ? 800 : 600, 6);
						squelch(at, a.kick ? 0.8f : 0.5f);
						if (corpseOf(a.enemy)) {
							a.corpse = 1;
							pushCorpse(a.enemy, way, a.kick ? 2.4f : 1.6f);
						} else
							hurt(a.enemy);
					}
				});
			const uint32_t shotNpc = core().event_id("fludd-weapons.npc_hit");
			if (shotNpc)
				on(shotNpc, [this](SmsEvent& e) {
					if (e.data && e.size >= sizeof(ShotAt)) {
						const ShotAt& a = *(const ShotAt*)e.data;
						shootCharacter(a.enemy, of(a.at), of(a.way), a.weapon);
					}
				});
			const uint32_t shotCorpse = core().event_id("fludd-weapons.corpse");
			if (shotCorpse)
				on(shotCorpse, [this](SmsEvent& e) {
					if (e.data && e.size >= sizeof(ShotAt)) {
						const ShotAt& a = *(const ShotAt*)e.data;
						const bool head = (a.weapon == 2 || a.weapon == 1) && config().get_int(handle(), "gore_by_weapon", 1); // the Rifle's and Shotgun's: its top blown off
						const bool was = corpseOf(a.enemy) != nullptr;
						makeCorpse(a.enemy, of(a.way));
						// the Submachine gun's (a punch's come as its too, but no shot of it reached the enemy just now)
						const ShotNote* note = a.weapon == 4 && !was ? lastShot(a.enemy, 0.05) : nullptr;
						if (note && note->weapon == 4 && config().get_int(handle(), "gore_by_weapon", 1)) {
							if (smallHoles())
								gnawCorpse(a.enemy, of(a.at), of(a.way));
							else if (const Corpse* c = corpseOf(a.enemy)) { // the same as the Rifle's (its top: the gun aims only roughly)
								V at = of(a.at);
								at.y = c->p.y + fmaxf(0.0f, c->low) + c->h * 0.85f;
								blowTop(a.enemy, at, of(a.way));
							}
						}
						if (const Corpse* c = head ? corpseOf(a.enemy) : nullptr) {
							V at = of(a.at);
							if (a.weapon == 1) // (the Shotgun aims only roughly: at its top)
								at.y = c->p.y + fmaxf(0.0f, c->low) + c->h * 0.85f;
							if (!blowTop(a.enemy, at, of(a.way)))
								popHead(a.enemy, at, of(a.way)); // (a game that can't take a bite out of a model)
						}
					}
				});
		}
		loadGibClips();
		loadSquelches();
		optionBool("music", "Play the MP3s in its music folder, one after another, in every level", true);
		optionNumber("music_volume", "Music volume (the MP3s, over the game's own music volume)", 0, 0, 200, 10);
		optionBool("psycho_face", "Mario has a psychotic face (staring bloodshot eyes and a wide grin)", true);
		makeTextures();
		makeShapes();
		// api->parts: right after `models` in Chase's port with it, after reflections and grass in Remastered
		{
			const size_t at = offsetof(SmsApi, models) + sizeof(void*);
			for (int k = 0; k < 3 && !parts; k++) {
				const size_t off = at + k * sizeof(void*);
				if (api().size < off + sizeof(void*))
					break;
				const SmsPartsApi* t = *(const SmsPartsApi* const*)((const char*)&api() + off);
				if (t && t->magic == SMS_PARTS_MAGIC && SMS_API_HAS(t, hide)) // (the first test games' had no player_part)
					parts = t;
			}
		}
		if (parts && api().models->create) { // the face, carried into his face joint's frame
			const int n = (int)(sizeof(kPsychoFace) / sizeof(kPsychoFace[0]));
			std::vector<SmsCorner> c(n);
			for (int i = 0; i < n; i++) {
				const V rel = sub(v(kPsychoFace[i][0], kPsychoFace[i][1], kPsychoFace[i][2]), kHeadAt);
				c[i].x = dot(rel, kHeadX), c[i].y = dot(rel, kHeadY), c[i].z = dot(rel, kHeadZ);
				c[i].r = (uint8_t)kPsychoFace[i][3], c[i].g = (uint8_t)kPsychoFace[i][4], c[i].b = (uint8_t)kPsychoFace[i][5], c[i].a = 255;
			}
			psychoMesh = api().models->create(handle(), &c[0], n);
		}
		if (!parts)
			info("this game has no api->parts: no psychotic face (Allebale's game builds have it)");

		on<SmsEvStage>(SMS_EV_STAGE_LOADED, [this](SmsEvStage&) {
			clear();
			doublingIn = 45;
			throws.clear();
			bounces.clear();
		});
		throws.api = bounces.api = &api();
		on<SmsEvHit>(SMS_EV_OBJECT_HIT, [this](SmsEvHit& e) { bounces.hit(e); });
		on(SMS_EV_SOUND, [this](SmsEvent&) { bounces.back(); });
		on<SmsEvHit>(SMS_EV_PLAYER_HIT, [this](SmsEvHit& e) { return throws.hit(e) ? SMS_CANCEL : SMS_CONTINUE; });
		on<SmsEvPlayerStatus>(SMS_EV_PLAYER_STATUS, [this](SmsEvPlayerStatus& e) { return throws.status(e) || bounces.status(e) ? SMS_CANCEL : SMS_CONTINUE; });
		on<SmsEvObjectMove>(SMS_EV_OBJECT_MOVE, [this](SmsEvObjectMove& e) {
			if (e.after && throws.by)
				throws.moved(e.object);
		});
		on<SmsEvTick>(SMS_EV_TICK, [this](SmsEvTick& t) {
			throws.rest = (float)config().get_int(handle(), "throw_rest", 5);
			throws.tick();
			bounces.rest = (float)config().get_int(handle(), "bounce_rest", 5);
			bounces.tick();
			tick++;
			jointFrame++;
			const float dt = t.dt > 0 && t.dt < 0.1f ? t.dt : 1.0f / 30;
			if (hereEvent) {
				// FLUDD Weapons' guns' sounds take its volume; and its Submachine gun's kills are corpses here
				int said[2] = {config().get_int(handle(), "sound_volume", 40),
				               canCorpse() && config().get_int(handle(), "corpse_burst", 1) > 0 ? 1 : 0}; // (0: no corpses at all)
				core().emit(handle(), hereEvent, said, sizeof said);
			}
			if (gunsEvent && config().get_int(handle(), "guns", 1)) {
				int on = 1;
				core().emit(handle(), gunsEvent, &on, sizeof on);
			}
			const int most = config().get_int(handle(), "max_health", 6);
			if (most > 0 && player().get && player().set_health) { // his health held at most that
				SmsPlayer m = SmsPlayer();
				m.size      = sizeof m;
				if (player().get(&m) && m.valid) {
					marioHealth = m.health;
					if (m.health > most)
						player().set_health(most), marioHealth = most;
				}
			}
			{
				static const float kLimit[] = {0.25f, 0.5f, 1.0f, 1.5f, 2.0f, 3.0f};
				const int pick = config().get_int(handle(), "gore_limit", 5);
				limitScale = kLimit[pick < 0 ? 0 : pick > 5 ? 5 : pick];
			}
			psychoFace();
			psychoEyes(dt);
			drawGibModels();
			neckTick();
			mistTick(dt);
			musicTick(dt);
			if (doublingIn > 0 && --doublingIn == 0) {
				spawnPoints();
				moreEnemies();
			}
			if (doublingIn == 0 && tick % 15 == 0)
				appearWatch();
			if (SMS_API_HAS(&api(), actor)) {
				tearTick();
				corpseTick(dt);
				if (tick % 15 == 0) // ghosts kept so (a character's model may change: its far and close ones)
					for (size_t i = 0; i < ghosts.size(); i++)
						if (ghosts[i].dead)
							becomeGhost(ghosts[i]);
			}
			if (tick % 2 == 0)
				watchEnemies(dt * 2);
			{ // where Mario is (drops landing on him), and the water washing him
				SmsPlayer m = SmsPlayer();
				m.size      = sizeof m;
				marioHere   = player().get && player().get(&m) && m.valid;
				if (marioHere) {
					marioAt = of(m.position);
					if (m.in_water)
						spots.clear();
				}
				bloodWalk(m, marioHere, dt);
				armEnemies(dt, m);
				if (marioHere && !m.in_water)
					drip(dt);
				if (marioHere)
					pukeTick(dt);
				clumpsTick(m, marioHere, dt);
				if (marioHere)
					mobility(m, dt);
				for (size_t i = 0; i < spots.size();) {
					spots[i].age += dt;
					if (spots[i].age > stainLife()) {
						spots.erase(spots.begin() + i);
						continue;
					}
					i++;
				}
			}
			bloodTick(dt);
			onGoop();
		});
		on<SmsEvActorDamage>(SMS_EV_ACTOR_DAMAGE, [this](SmsEvActorDamage& e) {
			hurt(e.object);
			if (e.actor_type & SMS_ACTOR_ENEMY)
				bleed(e);
		});
		on<SmsEvActor>(SMS_EV_ACTOR_DEATH, [this](SmsEvActor& e) {
			if (!(e.actor_type & SMS_ACTOR_ENEMY))
				return;
			Watched* w = watchedOf(e.object);
			guns.died((uintptr_t)e.object, w ? ev(w->vel) : eguns::v(0, 0, 0));
			if (w && w->burst)
				return; // burst already
			if (!w) { // (watched as burst, so its death is not burst again)
				Watched nw = Watched();
				nw.o = e.object, nw.at = of(e.position), nw.seen = true;
				watched.push_back(nw);
				w = &watched.back();
			}
			// the game says "forced" both for a pit's kill and for one thrown against a wall (a Pokey's head, a
			// Strollin' Stu: three coins, after it has lain squashed there a while): that one bursts
			const bool walled = w->hitWall > 0 && core().time() - w->hitWall < 10.0;
			if (e.forced && !walled && !hurtLately(*w)) { // a pit's: out of sight
				w->burst = true;
				return;
			}
			w->burst = true;
			if (walled)
				info("an enemy burst (against a wall: the game's own wall defeat)");
			const PaletteScope pal(*this, e.object);
			float r, h;
			sizeOf(e.object, r, h);
			burst(of(e.position), r, h, false);
			tearApart(e.object, r);
		});
		// Mario hurt by an enemy or a fall: he bleeds too
		on<SmsEvDamage>(SMS_EV_PLAYER_DAMAGE, [this](SmsEvDamage& d) {
			if (d.underwater || d.amount <= 0 || !marioHere)
				return;
			roll();
			const V mid = add(marioAt, v(0, 90, 0));
			spurt(mid, v(0, 1, 0), 0.7f, (int)(18 * d.amount * amount()), 1000, 8);
			splatMario(add(mid, mul(randDir(), 60)), (int)(5 * d.amount * amount()), 10);
		});
		on<SmsEvPlayerDeath>(SMS_EV_PLAYER_DEATH, [this](SmsEvPlayerDeath& e) {
			if (!config().get_int(handle(), "mario_gore", 1))
				return;
			if (e.cause == SMS_DEATH_PIT || e.cause == SMS_DEATH_DROWN || e.cause == SMS_DEATH_GOOP)
				return; // out of sight, under water, sunk
			burst(of(e.position), 70, 160, true);
			marioHidden = true;
		});
		on(SMS_EV_HIDE_PLAYER_MODEL, [this](SmsEvent&) { return marioHidden ? SMS_CANCEL : SMS_CONTINUE; });
		on<SmsEvPlayerJump>(SMS_EV_PLAYER_JUMP, [this](SmsEvPlayerJump&) { jumpedOff = true; });
		// realistic falls: the game's units are about a centimetre (Mario 160 high), so a fall from 6 metres
		// (600) hurts, more the further, and from 13 metres (1300) he is gone; blood where he lands
		on<SmsEvPlayerLand>(SMS_EV_PLAYER_LAND, [this](SmsEvPlayerLand& e) {
			if (!config().get_int(handle(), "fall_damage", 0) || e.fall < 600 ||
			    player().size < offsetof(SmsPlayerApi, hurt) + sizeof(void*) || !player().hurt)
				return;
			const int points = e.fall >= 1300 ? 8 : e.fall >= 1050 ? 4 : e.fall >= 800 ? 2 : 1;
			player().hurt(points);
			const V at = of(e.position);
			spurt(add(at, v(0, 20, 0)), v(0, 1, 0), 0.9f, (int)(12 * points * amount()), 900, 8);
			stain(at, groundNormal(at, 30), 60 + 25 * points, (int)(frand() * kSplats), 0.3f);
			info("a fall of %.0f: %d health", e.fall, points);
		});
		// FLUDD's water washes the blood off: each drop landing fades the stains it reaches, and gibs it hits are
		// pushed and, hit enough, washed away; water reaching Mario washes him
		on<SmsEvWaterLand>(SMS_EV_WATER_LAND, [this](SmsEvWaterLand& e) {
			if (e.tag != 0 || e.player < 0)
				return; // only FLUDD's own water (not a mod's drops: FLUDD Weapons' goop, bullets; nor others' water)
			wash(of(e.position), 45 + e.drop_size * 2);
		});
		// the game's low health beep (MSD_SE_SY_HP_EMPTY: it beeps at 3 and under) only at 1 while the most is held
		on<SmsEvSound>(SMS_EV_SOUND, [this](SmsEvSound& e) {
			if (e.id == 0x4800 && config().get_int(handle(), "max_health", 6) > 0 && marioHealth > 1)
				return SMS_CANCEL;
			return SMS_CONTINUE;
		});
		on<SmsEvDrawScene>(SMS_EV_DRAW_SCENE, [this](SmsEvDrawScene& e) { drawScene(e); });
		info("loaded (build " __DATE__ " " __TIME__ ")");
		return 0;
	}
};

} // namespace

SMS_MOD_CLASS(BrutalMario)
