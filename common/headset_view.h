// Copyright 2026, DisplayXR contributors
// SPDX-License-Identifier: Apache-2.0
/*!
 * @file
 * @brief Run a display-rig app on a VR headset: the headset as eyes in front of
 *        a virtual display that stands in the room.
 *
 * A DisplayXR app describes its framing with a display rig: a pose in its world
 * plus `virtualDisplayHeight` (`XrDisplayRigDXR`). On a DisplayXR runtime the
 * app chains that rig on `xrLocateViews` and gets render-ready views back. On a
 * headset the active OpenXR runtime is the headset's own. It has no
 * `XR_DXR_*` extension, and it returns the eyes in the room, in metres.
 *
 * This header closes that gap with one idea. Put a panel in the room (a pose
 * and a physical height). The panel is the rig's display. Then
 *
 *     world = rigPose * (virtualDisplayHeight / panelHeight) * inverse(panelPose) * room
 *
 * maps the headset's eyes into the app's world, and the app keeps its rig
 * render path. The panel is a frame of reference, not a window: nothing is
 * cropped to it, and the viewer can walk around the content.
 *
 * Two rules:
 *  - RENDER with the mapped views, SUBMIT the room views. The headset's
 *    compositor reprojects with the submitted pose, so
 *    `XrCompositionLayerProjectionView::pose` / `fov` must be exactly what
 *    `xrLocateViews` returned.
 *  - Use this only when the DisplayXR extensions are absent
 *    (`UseHeadsetViews()`). With them the runtime owns the views.
 *
 * Pure math on core OpenXR types: no OpenXR calls, no state, no logging.
 *
 * Usage, per frame:
 *
 *     if (!placed && poseValid) { panel = dxr::PlaceHeadsetPanel(headPose); placed = true; }
 *     XrView world = dxr::HeadsetViewToRig(panel, rigPose, rigVH, roomViews[eye]);
 *     dxr::HeadsetClip clip = dxr::HeadsetClipPlanes(panel, rigVH);
 *     // render with `world` and `clip`; submit roomViews[eye].pose / .fov
 */
#pragma once

#include <cmath>
#include <cstdint>

#include <openxr/openxr.h>

namespace dxr {

//! The virtual display in the room: @ref pose is its centre, +X right, +Y up,
//! +Z out of the glass toward the viewer (the display-space convention).
struct HeadsetPanel
{
	XrPosef pose = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, -1.5f}};
	float heightM = 0.6f; //!< Physical height in the room, metres.
};

struct HeadsetClip
{
	float nearZ;
	float farZ;
};

//! Swapchain and per-view size for a side-by-side pair in one image.
struct HeadsetAtlas
{
	uint32_t viewWidth;
	uint32_t viewHeight;
	uint32_t width;  //!< viewWidth * viewCount
	uint32_t height; //!< viewHeight
};

namespace headset_detail {

inline XrVector3f
Rotate(const XrQuaternionf &q, const XrVector3f &v)
{
	const float tx = 2.0f * (q.y * v.z - q.z * v.y);
	const float ty = 2.0f * (q.z * v.x - q.x * v.z);
	const float tz = 2.0f * (q.x * v.y - q.y * v.x);
	return {v.x + q.w * tx + (q.y * tz - q.z * ty), //
	        v.y + q.w * ty + (q.z * tx - q.x * tz), //
	        v.z + q.w * tz + (q.x * ty - q.y * tx)};
}

inline XrQuaternionf
Conjugate(const XrQuaternionf &q)
{
	return {-q.x, -q.y, -q.z, q.w};
}

//! a * b: rotate by b, then by a.
inline XrQuaternionf
Multiply(const XrQuaternionf &a, const XrQuaternionf &b)
{
	return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, //
	        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, //
	        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, //
	        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

} // namespace headset_detail

/*!
 * True when the app has to map views itself: the active runtime offers neither
 * `XR_DXR_display_info` nor `XR_DXR_view_rig`. A DisplayXR runtime always
 * offers the first, so an old one without the view rig still takes the app's
 * existing fallback and never this path.
 */
inline bool
UseHeadsetViews(bool hasDisplayInfoExt, bool hasViewRigExt)
{
	return !hasDisplayInfoExt && !hasViewRigExt;
}

//! App-world units per metre in the room. A height that is not positive gives 1.
inline float
HeadsetWorldScale(const HeadsetPanel &panel, float virtualDisplayHeight)
{
	return (panel.heightM > 0.0f && virtualDisplayHeight > 0.0f) ? virtualDisplayHeight / panel.heightM : 1.0f;
}

/*!
 * Stand the panel @p distanceM in front of the viewer, upright, facing them.
 *
 * Only the heading of @p head is used: a panel that tilts with the head would
 * make the room's floor and the content's floor disagree. When the viewer looks
 * almost straight up or down the heading comes from the top of the head.
 *
 * Call it once the first valid head pose arrives and again on a recenter, not
 * per frame: the panel stays where it is while the viewer moves.
 *
 * @param dropM How far the panel's centre sits below the eyes.
 */
inline HeadsetPanel
PlaceHeadsetPanel(const XrPosef &head, float distanceM = 1.5f, float heightM = 0.6f, float dropM = 0.15f)
{
	using namespace headset_detail;
	XrVector3f f = Rotate(head.orientation, {0.0f, 0.0f, -1.0f});
	if (f.x * f.x + f.z * f.z < 0.04f) { // within about 11 degrees of vertical
		const XrVector3f up = Rotate(head.orientation, {0.0f, 1.0f, 0.0f});
		const float s = f.y < 0.0f ? 1.0f : -1.0f;
		f = {s * up.x, 0.0f, s * up.z};
	}
	const float len = std::sqrt(f.x * f.x + f.z * f.z);
	if (len > 1.0e-6f) {
		f = {f.x / len, 0.0f, f.z / len};
	} else {
		f = {0.0f, 0.0f, -1.0f};
	}

	const float yaw = std::atan2(-f.x, -f.z);
	HeadsetPanel panel;
	panel.pose.orientation = {0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f)};
	panel.pose.position = {head.position.x + f.x * distanceM, //
	                       head.position.y - dropM,           //
	                       head.position.z + f.z * distanceM};
	panel.heightM = heightM;
	return panel;
}

//! A pose in the room (eye, controller, hand joint) to the app's world.
inline XrPosef
HeadsetPoseToRig(const HeadsetPanel &panel, const XrPosef &rigPose, float virtualDisplayHeight, const XrPosef &room)
{
	using namespace headset_detail;
	const float s = HeadsetWorldScale(panel, virtualDisplayHeight);
	const XrQuaternionf inv = Conjugate(panel.pose.orientation);
	const XrVector3f d = {room.position.x - panel.pose.position.x, //
	                      room.position.y - panel.pose.position.y, //
	                      room.position.z - panel.pose.position.z};
	const XrVector3f local = Rotate(inv, d);
	const XrVector3f w = Rotate(rigPose.orientation, {local.x * s, local.y * s, local.z * s});
	XrPosef out;
	out.position = {rigPose.position.x + w.x, rigPose.position.y + w.y, rigPose.position.z + w.z};
	out.orientation = Multiply(rigPose.orientation, Multiply(inv, room.orientation));
	return out;
}

//! The inverse, for a layer or a hit point that has to go back to the room.
inline XrPosef
RigPoseToHeadset(const HeadsetPanel &panel, const XrPosef &rigPose, float virtualDisplayHeight, const XrPosef &world)
{
	using namespace headset_detail;
	const float s = HeadsetWorldScale(panel, virtualDisplayHeight);
	const XrQuaternionf inv = Conjugate(rigPose.orientation);
	const XrVector3f d = {world.position.x - rigPose.position.x, //
	                      world.position.y - rigPose.position.y, //
	                      world.position.z - rigPose.position.z};
	const XrVector3f local = Rotate(inv, d);
	const XrVector3f r = Rotate(panel.pose.orientation, {local.x / s, local.y / s, local.z / s});
	XrPosef out;
	out.position = {panel.pose.position.x + r.x, panel.pose.position.y + r.y, panel.pose.position.z + r.z};
	out.orientation = Multiply(panel.pose.orientation, Multiply(inv, world.orientation));
	return out;
}

/*!
 * One located view to the app's world, ready to render. The fov is unchanged:
 * a uniform scale keeps every angle. The same scale applies to the eye
 * separation, which is what makes the content look @ref HeadsetPanel::heightM
 * tall instead of life-size in world units.
 */
inline XrView
HeadsetViewToRig(const HeadsetPanel &panel, const XrPosef &rigPose, float virtualDisplayHeight, const XrView &room)
{
	XrView out = room;
	out.pose = HeadsetPoseToRig(panel, rigPose, virtualDisplayHeight, room.pose);
	return out;
}

/*!
 * A point in the room -> metres in the panel's own axes (x right, y up, z towards
 * the viewer). For gestures: a drag has to be judged against the panel the viewer
 * faces, not against the room's axes.
 */
inline XrVector3f
HeadsetPointToPanel(const HeadsetPanel &panel, const XrVector3f &p)
{
	const XrVector3f d = {p.x - panel.pose.position.x, p.y - panel.pose.position.y, p.z - panel.pose.position.z};
	return headset_detail::Rotate(headset_detail::Conjugate(panel.pose.orientation), d);
}

/*!
 * Near and far in world units, from distances in the room. They do not depend
 * on the panel's plane: a viewer can step through it, so the display rule
 * (`ResolveClipPlanes`, near = eye distance - virtualDisplayHeight) would cut
 * into the content or go negative here.
 */
inline HeadsetClip
HeadsetClipPlanes(const HeadsetPanel &panel, float virtualDisplayHeight, float nearM = 0.05f, float farM = 100.0f)
{
	const float s = HeadsetWorldScale(panel, virtualDisplayHeight);
	return {nearM * s, farM * s};
}

/*!
 * Size the side-by-side image from the headset's recommendation, never from the
 * desktop window. @p maxWidth / @p maxHeight are
 * `XrSystemGraphicsProperties::maxSwapchainImage*` (0 = unknown). When the pair
 * does not fit, both axes shrink by the same factor, so the pixels stay square.
 */
inline HeadsetAtlas
HeadsetAtlasSize(const XrViewConfigurationView &view, uint32_t viewCount, uint32_t maxWidth, uint32_t maxHeight)
{
	if (viewCount == 0) {
		viewCount = 1;
	}
	const double w = view.recommendedImageRectWidth > 0 ? view.recommendedImageRectWidth : 1;
	const double h = view.recommendedImageRectHeight > 0 ? view.recommendedImageRectHeight : 1;
	double k = 1.0;
	if (maxWidth > 0 && w * viewCount * k > maxWidth) {
		k = maxWidth / (w * viewCount);
	}
	if (maxHeight > 0 && h * k > maxHeight) {
		k = maxHeight / h;
	}
	HeadsetAtlas a;
	a.viewWidth = (uint32_t)(w * k + 1.0e-6);
	a.viewHeight = (uint32_t)(h * k + 1.0e-6);
	a.viewWidth = a.viewWidth > 0 ? a.viewWidth : 1;
	a.viewHeight = a.viewHeight > 0 ? a.viewHeight : 1;
	a.width = a.viewWidth * viewCount;
	a.height = a.viewHeight;
	return a;
}

} // namespace dxr
