// Copyright 2026, DisplayXR
// SPDX-License-Identifier: Apache-2.0
//
// robust_frame.h contract test: area weighting, outlier rejection, the p75
// screen plane, the per-orientation screen plane (a third of the depth in
// front), transforms, determinism and the RobustFitExtent cap. Pure;
// runs everywhere.

#include "robust_frame.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <vector>

static int g_fail = 0;

#define CHECK(cond)                                                                                \
	do {                                                                                       \
		if (!(cond)) {                                                                     \
			std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                \
			++g_fail;                                                                  \
		}                                                                                  \
	} while (0)

static bool
near(float a, float b, float tol)
{
	return std::fabs(a - b) <= tol;
}

// Unit cube centred at the origin, 12 triangles.
static const float kCube[8][3] = {
    {-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, -0.5f}, {-0.5f, 0.5f, -0.5f},
    {-0.5f, -0.5f, 0.5f},  {0.5f, -0.5f, 0.5f},  {0.5f, 0.5f, 0.5f},  {-0.5f, 0.5f, 0.5f},
};
static const uint32_t kCubeIdx[36] = {
    0, 2, 1, 0, 3, 2, // back  (z = -0.5)
    4, 5, 6, 4, 6, 7, // front (z = +0.5)
    0, 1, 5, 0, 5, 4, // bottom
    3, 7, 6, 3, 6, 2, // top
    0, 4, 7, 0, 7, 3, // left
    1, 2, 6, 1, 6, 5, // right
};

static void
add_cube(dxr::RobustFrameSampler &s, const float *transform = nullptr)
{
	s.addTriangles(&kCube[0][0], sizeof(kCube[0]), 8, kCubeIdx, 36, transform);
}

static void
test_cube()
{
	dxr::RobustFrameSampler s;
	add_cube(s);
	CHECK(s.triangleCount() == 12);
	CHECK(near((float)s.totalArea(), 6.0f, 1e-5f));
	dxr::RobustFrame f;
	CHECK(s.compute(f));
	CHECK(f.valid);
	for (int i = 0; i < 3; ++i) {
		CHECK(near(f.median[i], 0.0f, 0.02f));
		CHECK(near(f.boxMin[i], -0.5f, 1e-6f));
		CHECK(near(f.boxMax[i], 0.5f, 1e-6f));
	}
	// z mass: 1/6 at -0.5 (back), 4/6 uniform on [-0.5, 0.5] (sides), 1/6 at
	// +0.5 (front) -> p75 solves 1/6 + 4/6 (z + 0.5) = 0.75 -> z = 0.375.
	CHECK(near(f.zdpDepth, 0.375f, 0.02f));
	CHECK(f.zdpDepth == f.p75[2]);
	CHECK(f.pivot[0] == f.median[0] && f.pivot[2] == f.median[2]);
	CHECK(f.pivot[1] == 0.0f);
	// Pivot and screen plane are separate: the slide puts p75 on the glass.
	CHECK(near(dxr::RobustScreenPlaneShift(f), f.median[2] - 0.375f, 0.03f));
	CHECK(dxr::RobustScreenPlaneShift(dxr::RobustFrame{}) == 0.0f);
	// The front and back faces put 1/6 of the samples exactly on +-0.5, so the
	// trimmed z extent is the full side.
	CHECK(near(f.trimmedExtent[2], 1.0f, 1e-6f));
}

static void
test_thin_outlier()
{
	// The cube plus a long, thin tail reaching back to z = -5: it moves the box
	// centre by 2.25 in z but carries ~0.2% of the area.
	dxr::RobustFrameSampler s;
	add_cube(s);
	const float a[3] = {-0.005f, 0.0f, -0.5f}, b[3] = {0.005f, 0.0f, -0.5f}, c[3] = {0.0f, 0.0f, -5.0f};
	s.addTriangle(a, b, c);
	dxr::RobustFrame f;
	CHECK(s.compute(f));
	CHECK(near(f.boxMin[2], -5.0f, 1e-6f));
	const float boxCentreZ = 0.5f * (f.boxMin[2] + f.boxMax[2]);
	CHECK(near(boxCentreZ, -2.25f, 1e-6f));
	CHECK(near(f.median[2], 0.0f, 0.03f));
	CHECK(near(f.zdpDepth, 0.375f, 0.03f));
	CHECK(f.trimmedExtent[2] < 1.05f); // the tail is trimmed away

	// Fit extent with the default 0.8 fill: the full box from the robust
	// centre (|-5 - zdp| on the far side) bounds it from below at 0.8 / 0.9.
	// The guard is measured about the PIVOT (median z), not the screen plane.
	float ext[3];
	dxr::RobustFitExtent(f.trimmedExtent, f.boxMin, f.boxMax, f.pivot, 0.8f, ext);
	const float symFullZ = 2.0f * (f.pivot[2] + 5.0f);
	CHECK(near(ext[2], symFullZ * 0.8f / 0.9f, 1e-4f));
	CHECK(ext[2] > f.trimmedExtent[2]);
	// The frame form pins the guard to the pivot and reports it.
	float ext2[3], piv[3];
	dxr::RobustFitExtent(f, f.boxMin, f.boxMax, 0.8f, ext2, piv);
	CHECK(std::memcmp(ext, ext2, sizeof(ext)) == 0);
	CHECK(piv[0] == f.pivot[0] && piv[1] == f.pivot[1] && piv[2] == f.pivot[2]);
	// x/y: the box is symmetric about the (near-zero) centre, so the cap
	// (1.0 * 0.8 / 0.9 < 1) never binds and the trimmed extent wins.
	CHECK(near(ext[0], f.trimmedExtent[0], 1e-6f) || ext[0] >= f.trimmedExtent[0]);
}

static void
test_area_not_vertex_weighting()
{
	// One big triangle at z = 0 and a dense fan of 200 tiny ones at z = 1: by
	// vertex count the fan dominates, by area the big triangle does.
	dxr::RobustFrameSampler s;
	const float a[3] = {-1, -1, 0}, b[3] = {1, -1, 0}, c[3] = {0, 1, 0};
	s.addTriangle(a, b, c);
	for (int k = 0; k < 200; ++k) {
		const float x = 0.001f * (float)k;
		const float p[3] = {x, 0, 1}, q[3] = {x + 0.0005f, 0, 1}, r[3] = {x, 0.0005f, 1};
		s.addTriangle(p, q, r);
	}
	dxr::RobustFrame f;
	CHECK(s.compute(f));
	CHECK(f.median[2] == 0.0f);
	CHECK(f.zdpDepth == 0.0f);
}

static void
test_transform_and_stride()
{
	// Column-major translation by (1, 2, 3) and a vertex stride wider than
	// the position (interleaved vertex layout).
	const float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1};
	struct V
	{
		float pos[3];
		float uv[2];
	} verts[8];
	for (int i = 0; i < 8; ++i) {
		std::memcpy(verts[i].pos, kCube[i], sizeof(verts[i].pos));
		verts[i].uv[0] = verts[i].uv[1] = 99.0f;
	}
	dxr::RobustFrameSampler s;
	s.addTriangles(verts[0].pos, sizeof(V), 8, kCubeIdx, 36, m);
	dxr::RobustFrame f;
	CHECK(s.compute(f));
	CHECK(near(f.pivot[0], 1.0f, 0.02f));
	CHECK(near(f.pivot[1], 2.0f, 1e-6f));
	CHECK(near(f.pivot[2], 3.0f, 0.02f));
	CHECK(near(f.zdpDepth, 3.375f, 0.02f));
	CHECK(near(f.boxMin[0], 0.5f, 1e-6f) && near(f.boxMax[2], 3.5f, 1e-6f));
}

static void
test_determinism_and_degenerate()
{
	dxr::RobustFrameSampler s;
	add_cube(s);
	dxr::RobustFrame f1, f2;
	CHECK(s.compute(f1));
	CHECK(s.compute(f2));
	// Field by field: the struct has padding after `valid`, which memcmp would read.
	CHECK(f1.valid == f2.valid && f1.zdpDepth == f2.zdpDepth);
	CHECK(std::memcmp(f1.median, f2.median, sizeof(f1.median)) == 0);
	CHECK(std::memcmp(f1.p01, f2.p01, sizeof(f1.p01)) == 0);
	CHECK(std::memcmp(f1.p75, f2.p75, sizeof(f1.p75)) == 0);
	CHECK(std::memcmp(f1.p99, f2.p99, sizeof(f1.p99)) == 0);
	CHECK(std::memcmp(f1.pivot, f2.pivot, sizeof(f1.pivot)) == 0);
	CHECK(std::memcmp(f1.trimmedExtent, f2.trimmedExtent, sizeof(f1.trimmedExtent)) == 0);

	// Out-of-range indices, zero-area and non-finite triangles are skipped;
	// nothing usable -> invalid.
	dxr::RobustFrameSampler e;
	const uint32_t bad[3] = {0, 1, 9};
	e.addTriangles(&kCube[0][0], sizeof(kCube[0]), 8, bad, 3);
	const float p[3] = {0, 0, 0}, q[3] = {1, 1, 1}, r[3] = {2, 2, 2};
	e.addTriangle(p, q, r); // collinear
	const float inf = INFINITY;
	const float n0[3] = {inf, 0, 0}, n1[3] = {0, 1, 0}, n2[3] = {0, 0, 1};
	e.addTriangle(n0, n1, n2);
	CHECK(e.triangleCount() == 0);
	dxr::RobustFrame fe;
	CHECK(!e.compute(fe));
	CHECK(!fe.valid);
}

// A unit-radius ball with a long, thick tail toward -z: lopsided in depth, so
// its median is far from the middle of its depth range.
static void
add_tailed_ball(dxr::RobustFrameSampler &s)
{
	const int nLat = 24, nLon = 48;
	const float pi = 3.14159265f;
	auto ball = [&](int i, int j, float o[3]) {
		const float th = pi * (float)i / (float)nLat, ph = 2.0f * pi * (float)j / (float)nLon;
		o[0] = std::sin(th) * std::cos(ph);
		o[1] = std::cos(th);
		o[2] = std::sin(th) * std::sin(ph);
	};
	auto tail = [&](int i, int j, float o[3]) {
		const float t = (float)i / (float)nLat, ph = 2.0f * pi * (float)j / (float)nLon;
		const float rad = 0.35f * (1.0f - 0.8f * t);
		o[0] = rad * std::cos(ph);
		o[1] = rad * std::sin(ph);
		o[2] = -0.9f - 3.0f * t;
	};
	for (int i = 0; i < nLat; ++i) {
		for (int j = 0; j < nLon; ++j) {
			float a[3], b[3], c[3], d[3];
			ball(i, j, a), ball(i + 1, j, b), ball(i + 1, j + 1, c), ball(i, j + 1, d);
			s.addTriangle(a, b, c);
			s.addTriangle(a, c, d);
			tail(i, j, a), tail(i + 1, j, b), tail(i + 1, j + 1, c), tail(i, j + 1, d);
			s.addTriangle(a, b, c);
			s.addTriangle(a, c, d);
		}
	}
}

// The share of the 5th..95th percentile depth range in front of the glass,
// measured independently of the implementation (a full sort of `pts`).
static float
front_share(const std::vector<float> &pts, const float pivot[3], const float d[3], float shift)
{
	std::vector<float> z;
	for (size_t i = 0; i + 2 < pts.size(); i += 3) {
		z.push_back((pts[i] - pivot[0]) * d[0] + (pts[i + 1] - pivot[1]) * d[1] + (pts[i + 2] - pivot[2]) * d[2]);
	}
	std::sort(z.begin(), z.end());
	const float lo = z[(size_t)(0.05f * (float)(z.size() - 1) + 0.5f)];
	const float hi = z[(size_t)(0.95f * (float)(z.size() - 1) + 0.5f)];
	return (hi + shift) / (hi - lo); // a point sits in front of the glass when z + shift > 0
}

static void
test_screen_plane_for_view()
{
	const float deg = 3.14159265f / 180.0f;
	const float front[3] = {0, 0, 1}, back[3] = {0, 0, -1};
	{
		// Symmetric cube: hi = 0.5, lo = -0.5 (1/6 of the area is on each face),
		// so the glass is at 1/6 whichever way round it faces.
		dxr::RobustFrameSampler s;
		add_cube(s);
		dxr::RobustFrame f;
		CHECK(s.compute(f));
		const std::vector<float> pts = s.samplePoints();
		CHECK(pts.size() == dxr::kRobustDepthPoints * 3);
		const float origin[3] = {0, 0, 0};
		const float sf = dxr::RobustScreenPlaneShiftForView(pts.data(), pts.size() / 3, origin, front);
		const float sb = dxr::RobustScreenPlaneShiftForView(pts.data(), pts.size() / 3, origin, back);
		CHECK(near(sf, -1.0f / 6.0f, 1e-5f));
		CHECK(near(sb, -1.0f / 6.0f, 1e-5f));
		// The other fractions: nothing in front, everything in front.
		CHECK(near(dxr::RobustScreenPlaneShiftForView(pts.data(), pts.size() / 3, origin, front, 0.0f), -0.5f, 1e-5f));
		CHECK(near(dxr::RobustScreenPlaneShiftForView(pts.data(), pts.size() / 3, origin, front, 1.0f), 0.5f, 1e-5f));
		// Only the pivot-relative depth counts: moving the pivot moves the slide.
		const float ahead[3] = {0, 0, 0.25f};
		CHECK(near(dxr::RobustScreenPlaneShiftForView(pts.data(), pts.size() / 3, ahead, front), sf + 0.25f, 1e-5f));
		// Points past the first kRobustDepthPoints are not read.
		const std::vector<float> more = s.samplePoints(5000);
		CHECK(std::memcmp(more.data(), pts.data(), pts.size() * sizeof(float)) == 0);
		CHECK(dxr::RobustScreenPlaneShiftForView(more.data(), more.size() / 3, origin, front) == sf);
		CHECK(dxr::RobustScreenPlaneShiftForView(pts.data(), 0, origin, front) == 0.0f);
		CHECK(dxr::RobustScreenPlaneShiftForView(nullptr, 9, origin, front) == 0.0f);
		// One point: it lands on the glass.
		const float one[3] = {0, 0, 0.4f};
		CHECK(near(dxr::RobustScreenPlaneShiftForView(one, 1, origin, front), -0.4f, 1e-6f));
	}
	{
		dxr::RobustFrameSampler s;
		add_tailed_ball(s);
		dxr::RobustFrame f;
		CHECK(s.compute(f));
		// samplePoints is the head of compute()'s own draw: a frame of exactly
		// those samples has the same percentiles.
		const std::vector<float> pts = s.samplePoints();
		dxr::RobustFrame head;
		CHECK(s.compute(head, (int)dxr::kRobustDepthPoints));
		for (int i = 0; i < 3; ++i) {
			std::vector<float> a;
			for (size_t k = 0; k < pts.size(); k += 3) {
				a.push_back(pts[k + (size_t)i]);
			}
			std::sort(a.begin(), a.end());
			CHECK(a[(size_t)(0.5f * (float)(a.size() - 1) + 0.5f)] == head.median[i]);
			CHECK(a[(size_t)(0.99f * (float)(a.size() - 1) + 0.5f)] == head.p99[i]);
		}
		// Lopsided: the pivot is well off the middle of the depth range.
		CHECK(f.pivot[2] - 0.5f * (f.p01[2] + f.p99[2]) > 0.5f);
		// Judged on 65,536 samples, not on the 2048 the rule reads.
		const std::vector<float> all = s.samplePoints((size_t)dxr::kRobustFrameSamples);
		for (float yaw : {0.0f, 180.0f, 90.0f, 37.0f, 215.0f}) {
			const float d[3] = {std::sin(yaw * deg), 0.0f, std::cos(yaw * deg)};
			const float shift = dxr::RobustScreenPlaneShiftForView(pts.data(), pts.size() / 3, f.pivot, d);
			CHECK(near(front_share(pts, f.pivot, d, shift), 1.0f / 3.0f, 1e-4f));
			CHECK(near(front_share(all, f.pivot, d, shift), 1.0f / 3.0f, 0.03f));
		}
		// The rest-pose slide does not hold once turned round: that is the bug.
		CHECK(std::fabs(front_share(all, f.pivot, back, dxr::RobustScreenPlaneShift(f)) - 1.0f / 3.0f) > 0.1f);
	}
	CHECK(dxr::RobustFrameSampler{}.samplePoints().empty());
}

// Parity with the web SDK (displayxr-web test/model-frame.test.mjs): its mesh,
// a bumpy 16x16 grid, a thin tail to z = -3 and one zero-area triangle, and the
// screen-plane depths its port computes. A port must reproduce these.
static void
test_screen_plane_web_parity()
{
	std::vector<float> P;
	std::vector<uint32_t> I;
	for (int i = 0; i <= 16; ++i) {
		for (int j = 0; j <= 16; ++j) {
			P.insert(P.end(), {(float)i / 16.0f - 0.5f, (float)j / 16.0f - 0.5f,
			                   (float)((i * 7 + j * 3) % 11) / 32.0f});
		}
	}
	for (uint32_t i = 0; i < 16; ++i) {
		for (uint32_t j = 0; j < 16; ++j) {
			const uint32_t a = i * 17 + j, b = a + 1, c = a + 17, d = c + 1;
			I.insert(I.end(), {a, c, b, b, c, d});
		}
	}
	const uint32_t n = (uint32_t)(P.size() / 3);
	P.insert(P.end(), {0, 0, 0, 0.0078125f, 0, 0, 0, 0, -3});
	P.insert(P.end(), {0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.5f, 0.5f, 0.5f});
	I.insert(I.end(), {n, n + 1, n + 2, n + 3, n + 4, n + 5});
	dxr::RobustFrameSampler s;
	s.addTriangles(P.data(), 3 * sizeof(float), P.size() / 3, I.data(), I.size());
	CHECK(s.triangleCount() == 513);
	CHECK(std::fabs(s.totalArea() - 3.6731711886823177) < 1e-6);
	const std::vector<float> pts = s.samplePoints();

	// The web's model rotation is Rx(pitch) * Ry(yaw); the view axis is its
	// third row.
	static const struct
	{
		double yaw, pitch, glass;
	} rows[] = {
	    {0, 0, 0.18613117436567944},     {45, 0, 0.22156429290771484},   {90, 0, 0.15554404258728027},
	    {180, 0, -0.12536173065503436},  {270, 0, 0.14139026403427124},  {30, 25, 0.22220892707506817},
	    {200, -40, -0.0025701522827148438},
	};
	const double rad = 3.14159265358979323846 / 180.0;
	const float pivot[3] = {0, 0, 0};
	for (const auto &r : rows) {
		const double y = r.yaw * rad, p = r.pitch * rad;
		const float d[3] = {(float)(-std::cos(p) * std::sin(y)), (float)std::sin(p), (float)(std::cos(p) * std::cos(y))};
		const float glass = -dxr::RobustScreenPlaneShiftForView(pts.data(), pts.size() / 3, pivot, d);
		std::printf("web parity: yaw %g pitch %g glass %.9g (web %.9g, diff %.2g)\n", r.yaw, r.pitch,
		            (double)glass, r.glass, (double)glass - r.glass);
		CHECK(std::fabs((double)glass - r.glass) <= 1e-6);
	}
}

int
main()
{
	test_cube();
	test_thin_outlier();
	test_area_not_vertex_weighting();
	test_transform_and_stride();
	test_determinism_and_degenerate();
	test_screen_plane_for_view();
	test_screen_plane_web_parity();
	if (g_fail != 0) {
		std::printf("robust_frame_test: %d failure(s)\n", g_fail);
		return 1;
	}
	std::printf("robust_frame_test: OK\n");
	return 0;
}
