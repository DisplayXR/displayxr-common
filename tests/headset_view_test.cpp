// Copyright 2026, DisplayXR contributors
// SPDX-License-Identifier: Apache-2.0
// headset_view.h contract test: pure math, no runtime, no headset.
#include "headset_view.h"

#include <cstdio>
#include <initializer_list>

using namespace dxr;
using dxr::headset_detail::Conjugate;
using dxr::headset_detail::Multiply;
using dxr::headset_detail::Rotate;

static int g_failures = 0;
#define CHECK(c)                                                                                                       \
	do {                                                                                                           \
		if (!(c)) {                                                                                            \
			std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);                                       \
			g_failures++;                                                                                  \
		}                                                                                                      \
	} while (0)

static bool
Near(float a, float b, float e = 1.0e-4f)
{
	return std::fabs(a - b) <= e;
}
static bool
Near(const XrVector3f &a, const XrVector3f &b, float e = 1.0e-4f)
{
	return Near(a.x, b.x, e) && Near(a.y, b.y, e) && Near(a.z, b.z, e);
}
static XrQuaternionf
AxisAngle(float x, float y, float z, float deg)
{
	const float h = deg * 3.14159265f / 360.0f;
	return {x * std::sin(h), y * std::sin(h), z * std::sin(h), std::cos(h)};
}

static void
TestPlacement()
{
	// Looking down -Z: straight ahead, facing back.
	HeadsetPanel p = PlaceHeadsetPanel({{0, 0, 0, 1}, {0, 1.6f, 0}}, 1.5f, 0.6f, 0.1f);
	CHECK(Near(p.pose.position, {0, 1.5f, -1.5f}));
	CHECK(Near(Rotate(p.pose.orientation, {0, 0, 1}), {0, 0, 1}));

	// Turned 90 degrees left (+Y): the panel is on -X and faces +X.
	p = PlaceHeadsetPanel({AxisAngle(0, 1, 0, 90), {1, 1.6f, 2}}, 1.5f, 0.6f, 0.0f);
	CHECK(Near(p.pose.position, {-0.5f, 1.6f, 2}));
	CHECK(Near(Rotate(p.pose.orientation, {0, 0, 1}), {1, 0, 0}));

	// Pitch and roll never tilt the panel or change its height.
	const XrQuaternionf tilted = Multiply(AxisAngle(0, 1, 0, 30), Multiply(AxisAngle(1, 0, 0, -40), AxisAngle(0, 0, 1, 20)));
	p = PlaceHeadsetPanel({tilted, {0, 1.6f, 0}}, 1.5f, 0.6f, 0.0f);
	CHECK(Near(Rotate(p.pose.orientation, {0, 1, 0}), {0, 1, 0}));
	CHECK(Near(p.pose.position.y, 1.6f));
	CHECK(Near(Rotate(p.pose.orientation, {0, 0, -1}), Rotate(AxisAngle(0, 1, 0, 30), {0, 0, -1})));

	// Straight down and straight up keep the heading.
	for (float pitch : {-90.0f, 90.0f}) {
		const XrQuaternionf q = Multiply(AxisAngle(0, 1, 0, 60), AxisAngle(1, 0, 0, pitch));
		p = PlaceHeadsetPanel({q, {0, 0, 0}}, 1.0f, 0.6f, 0.0f);
		CHECK(Near(Rotate(p.pose.orientation, {0, 0, -1}), Rotate(AxisAngle(0, 1, 0, 60), {0, 0, -1}), 1.0e-3f));
	}
}

static void
TestMapping()
{
	HeadsetPanel panel;
	panel.pose = {AxisAngle(0, 1, 0, 35), {0.4f, 1.2f, -1.1f}};
	panel.heightM = 0.5f;
	const XrPosef rig = {Multiply(AxisAngle(0, 1, 0, -70), AxisAngle(1, 0, 0, 25)), {10, -3, 7}};
	const float vH = 4.0f; // 8 world units per metre

	// The panel is the rig's display: centre to centre, top edge to top edge.
	XrPosef c = HeadsetPoseToRig(panel, rig, vH, panel.pose);
	CHECK(Near(c.position, rig.position));
	CHECK(Near(Rotate(c.orientation, {0, 0, 1}), Rotate(rig.orientation, {0, 0, 1})));
	const XrVector3f upM = Rotate(panel.pose.orientation, {0, 0.25f, 0});
	XrPosef top = panel.pose;
	top.position = {top.position.x + upM.x, top.position.y + upM.y, top.position.z + upM.z};
	const XrVector3f upW = Rotate(rig.orientation, {0, 2.0f, 0});
	CHECK(Near(HeadsetPoseToRig(panel, rig, vH, top).position,
	           {rig.position.x + upW.x, rig.position.y + upW.y, rig.position.z + upW.z}));

	// A point keeps its direction in the eye's own frame, at 8 times the distance.
	XrView eye = {XR_TYPE_VIEW};
	eye.pose = {Multiply(AxisAngle(0, 1, 0, 12), AxisAngle(1, 0, 0, -8)), {0.1f, 1.5f, 0.3f}};
	eye.fov = {-0.9f, 0.7f, 0.8f, -0.85f};
	const XrPosef pointRoom = {{0, 0, 0, 1}, {0.2f, 1.0f, -1.4f}};
	const XrView ew = HeadsetViewToRig(panel, rig, vH, eye);
	const XrPosef pw = HeadsetPoseToRig(panel, rig, vH, pointRoom);
	auto inEye = [](const XrPosef &e, const XrVector3f &p) {
		return Rotate(Conjugate(e.orientation), {p.x - e.position.x, p.y - e.position.y, p.z - e.position.z});
	};
	const XrVector3f a = inEye(eye.pose, pointRoom.position);
	const XrVector3f b = inEye(ew.pose, pw.position);
	CHECK(Near(b, {a.x * 8, a.y * 8, a.z * 8}, 1.0e-3f));
	CHECK(ew.fov.angleLeft == eye.fov.angleLeft && ew.fov.angleRight == eye.fov.angleRight);
	CHECK(ew.fov.angleUp == eye.fov.angleUp && ew.fov.angleDown == eye.fov.angleDown);

	// Round trip.
	const XrPosef back = RigPoseToHeadset(panel, rig, vH, ew.pose);
	CHECK(Near(back.position, eye.pose.position));
	CHECK(Near(Rotate(back.orientation, {0, 0, -1}), Rotate(eye.pose.orientation, {0, 0, -1})));
	CHECK(Near(Rotate(back.orientation, {0, 1, 0}), Rotate(eye.pose.orientation, {0, 1, 0})));
}

static void
TestClipAndGate()
{
	HeadsetPanel panel;
	panel.heightM = 0.5f;
	const HeadsetClip c = HeadsetClipPlanes(panel, 4.0f, 0.05f, 100.0f);
	CHECK(Near(c.nearZ, 0.4f) && Near(c.farZ, 800.0f, 1.0e-2f));
	panel.heightM = 0.0f;
	CHECK(HeadsetWorldScale(panel, 4.0f) == 1.0f);
	panel.heightM = 0.5f;
	CHECK(HeadsetWorldScale(panel, 0.0f) == 1.0f);

	CHECK(UseHeadsetViews(false, false));
	CHECK(!UseHeadsetViews(true, true));
	CHECK(!UseHeadsetViews(true, false)); // an older DisplayXR runtime
	CHECK(!UseHeadsetViews(false, true));
}

static void
TestAtlas()
{
	XrViewConfigurationView v = {XR_TYPE_VIEW_CONFIGURATION_VIEW};
	v.recommendedImageRectWidth = 2064;
	v.recommendedImageRectHeight = 2208;
	HeadsetAtlas a = HeadsetAtlasSize(v, 2, 16384, 16384);
	CHECK(a.viewWidth == 2064 && a.viewHeight == 2208 && a.width == 4128 && a.height == 2208);
	a = HeadsetAtlasSize(v, 2, 0, 0);
	CHECK(a.width == 4128 && a.height == 2208);
	a = HeadsetAtlasSize(v, 2, 2064, 16384); // half the width: half the height too
	CHECK(a.viewWidth == 1032 && a.viewHeight == 1104 && a.width == 2064);
	a = HeadsetAtlasSize(v, 2, 16384, 1104);
	CHECK(a.viewWidth == 1032 && a.viewHeight == 1104);
	a = HeadsetAtlasSize(v, 2, 2064, 552); // height is the tighter limit
	CHECK(a.viewWidth == 516 && a.viewHeight == 552);
}

static void
TestPointToPanel()
{
	// The panel stands to the viewer's right and faces them: its normal is room -X.
	const XrPosef head = {{0.0f, -0.70710678f, 0.0f, 0.70710678f}, {1.0f, 1.6f, 2.0f}}; // looking down +X
	const HeadsetPanel panel = PlaceHeadsetPanel(head);
	const XrVector3f c = HeadsetPointToPanel(panel, panel.pose.position);
	CHECK(std::fabs(c.x) < 1e-4f && std::fabs(c.y) < 1e-4f && std::fabs(c.z) < 1e-4f);
	const XrVector3f o = panel.pose.position;
	// The viewer's right hand side is room +Z; up is up; towards the viewer is +z.
	const XrVector3f r = HeadsetPointToPanel(panel, {o.x, o.y, o.z + 0.2f});
	CHECK(std::fabs(r.x - 0.2f) < 1e-4f && std::fabs(r.y) < 1e-4f && std::fabs(r.z) < 1e-4f);
	const XrVector3f u = HeadsetPointToPanel(panel, {o.x, o.y + 0.3f, o.z});
	CHECK(std::fabs(u.y - 0.3f) < 1e-4f && std::fabs(u.x) < 1e-4f);
	const XrVector3f n = HeadsetPointToPanel(panel, {o.x - 0.4f, o.y, o.z});
	CHECK(std::fabs(n.z - 0.4f) < 1e-4f && std::fabs(n.x) < 1e-4f);
}

int
main()
{
	TestPointToPanel();
	TestPlacement();
	TestMapping();
	TestClipAndGate();
	TestAtlas();
	if (g_failures == 0) {
		std::printf("headset_view_test: all checks passed\n");
	}
	return g_failures == 0 ? 0 : 1;
}
