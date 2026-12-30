// The bite the Rifle takes out of an enemy (Allebale, Dec 30: as Brutal Doom's, in 3D): where it goes, from places on the
// enemy's skin as it is posed (actor->mesh_points) and where the shot hit. A hit near its top, or on one that is about one
// round lump: the top blown off with all over it, a bowl torn down into what is left, deeper where the shot went in. A hit
// lower on a tall one (a Pokey): a bite out of it there. Drawn by the game (actor->set_bite).
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <algorithm>
#include <vector>

namespace bite {

struct P3 {
	float x, y, z;
};
// SmsBite of the game's (this mod's SDK is older)
struct Bite {
	float frame[3][4]; // its own space to the world
	P3 at[4];
	float radius[4];
	P3 body, reach; // the part's rough shape, an egg
	float rough, thick, loose;
	uint32_t inside;
};

inline float at(std::vector<float>& v, float part) // the value `part` (0 to 1) of them are under
{
	if (v.empty())
		return 0;
	size_t k = (size_t)(part * (float)(v.size() - 1) + 0.5f);
	std::nth_element(v.begin(), v.begin() + k, v.end());
	return v[k];
}

// `all` the enemy's places, `hit` where the shot reached it, `way` its level way (a unit); from `origin` (its frame is
// only an offset to there)
inline bool make(const P3* all, int count, const P3& hit, const P3& way, const P3& origin, uint32_t inside, Bite& out, bool small = false)
{
	// each place once (its strips of triangles share their corners), at most 450 of them, spread over all of it
	std::vector<P3> once(all, all + (count > 0 ? count : 0));
	const auto less = [](const P3& a, const P3& b) { return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z; };
	std::sort(once.begin(), once.end(), less);
	once.erase(std::unique(once.begin(), once.end(), [](const P3& a, const P3& b) { return fabsf(a.x - b.x) + fabsf(a.y - b.y) + fabsf(a.z - b.z) < 0.05f; }), once.end());
	const size_t step = (once.size() + 449) / 450;
	if (step > 1) {
		size_t k = 0;
		for (size_t i = 0; i < once.size(); i += step)
			once[k++] = once[i];
		once.resize(k);
	}
	const P3* skin = once.data();
	const int n    = (int)once.size();
	if (n < 8)
		return false;
	P3 low = skin[0], high = skin[0];
	for (int i = 1; i < n; i++) {
		low.x = fminf(low.x, skin[i].x), low.y = fminf(low.y, skin[i].y), low.z = fminf(low.z, skin[i].z);
		high.x = fmaxf(high.x, skin[i].x), high.y = fmaxf(high.y, skin[i].y), high.z = fmaxf(high.z, skin[i].z);
	}
	std::vector<float> xs, zs;
	for (int i = 0; i < n; i++)
		xs.push_back(skin[i].x), zs.push_back(skin[i].z);
	const float x0 = at(xs, 0.5f), z0 = at(zs, 0.5f), span = fmaxf(1.0f, fmaxf(high.x - low.x, high.z - low.z) / 2);
	// its solid lumps: places with skin on every side and the most room round them (its body, a Pokey's four balls; not
	// a key, a leaf, a leg, an arm)
	struct Lump {
		P3 at;
		float r, score; // its size, less where its sides are open
	};
	std::vector<Lump> lumps;
	enum { STEPS = 13 };
	float most = 0;
	for (int ix = 0; ix < STEPS; ix++)
		for (int iy = 0; iy < STEPS * 2; iy++)
			for (int iz = 0; iz < STEPS; iz++) {
				Lump l;
				l.at.x = low.x + (high.x - low.x) * ((float)ix + 0.5f) / STEPS, l.at.y = low.y + (high.y - low.y) * ((float)iy + 0.5f) / (STEPS * 2),
				l.at.z = low.z + (high.z - low.z) * ((float)iz + 0.5f) / STEPS;
				float least = 1e30f;
				for (int i = 0; i < n && least > most * most * 0.5f; i++) {
					const float x = skin[i].x - l.at.x, y = skin[i].y - l.at.y, z = skin[i].z - l.at.z;
					least = fminf(least, x * x + y * y + z * z);
				}
				if (least <= most * most * 0.5f || least < 1.0f)
					continue;
				int sides = 0;
				for (int i = 0; i < n; i++) {
					const float x = skin[i].x - l.at.x, y = skin[i].y - l.at.y, z = skin[i].z - l.at.z;
					if (x * x + y * y + z * z > least * 3.2f)
						continue;
					const float ax = fabsf(x), ay = fabsf(y), az = fabsf(z);
					sides |= 1 << (((x > 0) | (y > 0) << 1 | (z > 0) << 2) * 3 + (ax > ay && ax > az ? 0 : ay > az ? 1 : 2));
				}
				int got = 0;
				for (int b = 0; b < 24; b++)
					got += sides >> b & 1;
				if (got < 13)
					continue;
				l.r     = sqrtf(least);
				// (and less off to one side: a space between its legs)
				l.score = l.r * powf((float)got / 24.0f, 1.5f) * (1.0f - 0.45f * fminf(1.0f, hypotf(l.at.x - x0, l.at.z - z0) / span));
				most    = fmaxf(most, l.score);
				lumps.push_back(l);
			}
	if (lumps.empty())
		return false;
	// the highest of the big ones; and the one that was hit
	int top = -1, one = -1;
	float best = 1e30f;
	for (int pass = 0; pass < 2; pass++)
		for (size_t i = 0; i < lumps.size(); i++) {
			const Lump& l = lumps[i];
			if (l.score < most * 0.8f)
				continue;
			if (!pass) {
				if (top < 0 || l.at.y + l.r > lumps[top].at.y + lumps[top].r)
					top = (int)i;
				continue;
			}
			const float x = l.at.x - hit.x, y = l.at.y - hit.y, z = l.at.z - hit.z, d = sqrtf(x * x + y * y + z * z) - l.r;
			if (d < best)
				best = d, one = (int)i;
		}
	const bool head = !small && (hit.y > lumps[top].at.y - lumps[top].r * 0.9f || lumps[one].at.y > lumps[top].at.y - lumps[top].r * 0.7f);
	const Lump& l   = lumps[head ? top : one];
	// its rough shape: how far its skin is each way
	P3 mid = l.at, half;
	float widest = 0;
	{
		std::vector<float> way6[6];
		for (int i = 0; i < n; i++) {
			const float d[3] = {skin[i].x - mid.x, skin[i].y - mid.y, skin[i].z - mid.z}, len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
			if (d[1] > -l.r * 0.6f)
				widest = fmaxf(widest, hypotf(d[0], d[2]));
			if (len > l.r * 2.4f)
				continue;
			for (int a = 0; a < 3; a++)
				if (fabsf(d[a]) > len * 0.72f)
					way6[a * 2 + (d[a] > 0)].push_back(fabsf(d[a]));
		}
		float* m = &mid.x;
		float* h = &half.x;
		for (int a = 0; a < 3; a++) {
			const float lo = way6[a * 2].empty() ? l.r : fminf(at(way6[a * 2], 0.6f), l.r * 1.9f), hi = way6[a * 2 + 1].empty() ? l.r : fminf(at(way6[a * 2 + 1], 0.6f), l.r * 1.9f);
			m[a] += (hi - lo) / 2, h[a] = fmaxf((hi + lo) / 2, l.r) * 1.04f;
		}
	}
	const float wide = (half.x + half.z) / 2, size = fminf(wide, half.y * 1.3f);
	memset(&out, 0, sizeof out);
	for (int i = 0; i < 3; i++)
		out.frame[i][i] = 1;
	out.frame[0][3] = origin.x, out.frame[1][3] = origin.y, out.frame[2][3] = origin.z;
	out.rough = size * 0.14f, out.thick = 3.0f * fmaxf(wide, half.y), out.inside = inside;
	out.body.x = mid.x - origin.x, out.body.y = mid.y - origin.y, out.body.z = mid.z - origin.z;
	out.reach.x = half.x * 1.02f, out.reach.y = half.y * 1.02f, out.reach.z = half.z * 1.02f;
	if (small) { // (its holes by gnaw)
		out.rough = size * 0.10f;
		return true;
	}
	int k = 0;
	const auto ball = [&](float x, float y, float z, float r) {
		out.at[k].x = x - origin.x, out.at[k].y = y - origin.y, out.at[k].z = z - origin.z, out.radius[k++] = r;
	};
	// where the shot went in: on its skin toward the shooter, no higher than the lump
	P3 in = {mid.x - way.x * wide * 0.8f, fminf(fmaxf(hit.y, mid.y - half.y * 0.5f), mid.y + half.y), mid.z - way.z * wide * 0.8f};
	const float flat = hypotf(hit.x - mid.x, hit.z - mid.z);
	if (flat > wide * 0.35f && flat < wide * 2.0f)
		in.x = mid.x + (hit.x - mid.x) * fminf(1.0f, wide * 0.85f / flat), in.z = mid.z + (hit.z - mid.z) * fminf(1.0f, wide * 0.85f / flat);
	if (head) {
		const float level = mid.y + half.y * 0.30f, big = wide * 6.0f;
		ball(mid.x + way.x * wide * 0.2f, level + big, mid.z + way.z * wide * 0.2f, big); // all over it
		ball(mid.x, level + half.y * 0.02f, mid.z, size * 0.70f);                          // the bowl
		ball(in.x, fminf(fmaxf(in.y, mid.y + half.y * 0.1f), level), in.z, size * 0.48f);   // where it went in
		ball(mid.x + way.x * wide * 0.7f, level, mid.z + way.z * wide * 0.7f, size * 0.42f); // and out behind
		// what sticks out beside it goes too (petals, spikes, wings), but not long legs: their feet would stand there alone
		out.loose = widest < wide * 2.3f ? size * 2.5f : 0;
	} else {
		ball(in.x, in.y, in.z, size * 0.62f);
		ball(in.x + way.x * wide * 0.45f, in.y + half.y * 0.1f, in.z + way.z * wide * 0.45f, size * 0.42f);
	}
	return true;
}

// the Submachine gun's: one more little hole in `b` (made with `small`, or the Rifle's), where a shot going `way` (a unit)
// reaches it `across` and `up` of its middle (-1 to 1, its size); `big` its size (about 1). With all four taken the
// nearest one grows. Which one
inline int gnaw(Bite& b, const P3& way, float across, float up, float big)
{
	const float wide = (b.reach.x + b.reach.z) / 2, size = fminf(wide, b.reach.y * 1.3f), r = size * 0.36f * big;
	// on its rough shape as a ball: across and up as seen by the shooter, then out toward him to its skin
	const float flat = hypotf(way.x, way.z);
	const P3 a = flat > 0.05f ? P3{way.z / flat, 0, -way.x / flat} : P3{1, 0, 0};
	const P3 u = {way.y * a.z - way.z * a.y, way.z * a.x - way.x * a.z, way.x * a.y - way.y * a.x};
	const float side = across * 0.8f, high = up * 0.8f, out = sqrtf(fmaxf(0.0f, 1.0f - side * side - high * high));
	P3 at = {a.x * side + u.x * high - way.x * out, a.y * side + u.y * high - way.y * out, a.z * side + u.z * high - way.z * out};
	at.x = b.body.x + at.x * b.reach.x * 0.92f, at.y = b.body.y + at.y * b.reach.y * 0.92f, at.z = b.body.z + at.z * b.reach.z * 0.92f;
	int k = -1;
	float least = 1e30f;
	for (int i = 0; i < 4; i++) {
		if (b.radius[i] <= 0) {
			if (k < 0 || b.radius[k] > 0)
				k = i;
			continue;
		}
		if ((k >= 0 && b.radius[k] <= 0) || b.radius[i] > size * 2) // (a free one is there; the Rifle's great one)
			continue;
		const float x = b.at[i].x - at.x, y = b.at[i].y - at.y, z = b.at[i].z - at.z, d = x * x + y * y + z * z;
		if (d < least)
			least = d, k = i;
	}
	if (k < 0)
		return 0;
	if (b.radius[k] <= 0)
		b.at[k] = at, b.radius[k] = r;
	else { // toward it, and wider
		b.at[k].x += (at.x - b.at[k].x) * 0.35f, b.at[k].y += (at.y - b.at[k].y) * 0.35f, b.at[k].z += (at.z - b.at[k].z) * 0.35f;
		b.radius[k] = fminf(b.radius[k] * 1.15f, fmaxf(b.radius[k], size * 0.62f));
	}
	return k;
}

} // namespace bite
